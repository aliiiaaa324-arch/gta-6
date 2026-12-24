#include "PythonCalls.h"

#include "ShaderMaker.h"

#include <pthread.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace via {
namespace {
constexpr size_t kStack = size_t(64) << 20;  // address space only: Python's and SPIRV-Cross's recursion can go deep
constexpr std::chrono::seconds kIdle{20};

struct Job {
    std::string name;
    bool done = false;
    MadeShader result;
};

// What the scripts call while they work.
struct Ears {
    std::function<void(const char* step, long long done, long long total)> progress;
    Stop stop;
};

class Interpreter;

// prepare() or textures(), for one of the workers.
struct Errand {
    const bool alone;  // nobody else works meanwhile, because it changes what the others read
    const Stop& stop;
    const std::function<std::string(Interpreter&, const Ears&)> run;  // the error, or nothing
    std::string error;
    bool taken = false, done = false;
};

bool start_thread(std::function<void()> body) {
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, kStack);
    pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED);
    auto* call = new std::function<void()>(std::move(body));
    pthread_t thread;
    const int failed = pthread_create(&thread, &attributes, [](void* p) -> void* {
        const std::unique_ptr<std::function<void()>> held(static_cast<std::function<void()>*>(p));
#ifdef __APPLE__
        pthread_setname_np("shader maker");
        pthread_set_qos_class_self_np(QOS_CLASS_USER_INITIATED, 0);
#endif
        (*held)();
        return nullptr;
    }, call);
    pthread_attr_destroy(&attributes);
    if (failed) delete call;
    return !failed;
}

}  // namespace

struct ShaderMaker::State {
    const std::string store;
    mutable std::mutex mutex;
    std::condition_variable work, finished;
    std::deque<std::shared_ptr<Job>> wanted;                     // by the game, first come first served
    std::unordered_map<std::string, std::shared_ptr<Job>> open;  // wanted or being made
    std::vector<std::string> rest;                               // the names make_rest() goes through, the next one last
    std::unordered_set<std::string> settled;                     // made on demand, also in `rest`
    Errand* errand = nullptr;
    // A worker that ends counts as a thread until its Python is gone, but no longer as a worker: nobody may wait for it.
    int limit, workers = 0, threads = 0, busy = 0, generation = 0;
    std::vector<bool> numbers;                                   // of the threads
    bool quit = false;
    MakerStatus status;
    std::vector<std::string> refusals;

    State(std::string folder, int workers) : store(std::move(folder)), limit(std::max(1, workers)) {}

    // ---- with the mutex held
    bool errand_waits() const { return errand && !errand->taken && !(errand->alone && busy); }
    bool nobody_else() const { return errand && errand->alone; }
    bool something_to_do() const { return errand_waits() || (!nobody_else() && (!wanted.empty() || (status.making && !rest.empty()))); }

    void start_workers(const std::shared_ptr<State>& self) {
        const size_t waiting = (errand && !errand->taken) + (nobody_else() ? 0 : wanted.size() + (status.making ? rest.size() : 0));
        const int needed = int(std::min<size_t>(size_t(limit), size_t(busy) + waiting));
        while (workers < needed) {
            size_t number = size_t(std::find(numbers.begin(), numbers.end(), false) - numbers.begin());
            if (number == numbers.size()) numbers.push_back(false);
            if (!start_thread([self, number] { self->run(int(number)); })) {
                if (workers == 0) fail_all("no thread for the shader maker");
                return;
            }
            numbers[number] = true;
            ++workers, ++threads;
        }
    }

    void fail_all(const std::string& why) {
        for (const auto& job : wanted) finish(job, {"stopped", {}, {}, why});
        wanted.clear();
        if (errand && !errand->taken) {
            errand->error = why;
            errand->taken = errand->done = true;
        }
        status.making = false;
        status.error = why;
        finished.notify_all();
    }

    void finish(const std::shared_ptr<Job>& job, MadeShader result) {
        if (result.ok()) ++status.made;
        else if (result.status != "stopped") {
            ++status.refused;
            refusals.push_back(job->name + ": " + result.error);
        } else {
            status.error = result.error;
            status.making = false;
        }
        job->result = std::move(result);
        job->done = true;
        open.erase(job->name);
        if (!rest.empty()) settled.insert(job->name);
        finished.notify_all();
    }

    std::shared_ptr<Job> next() {
        if (!wanted.empty()) {
            auto job = wanted.front();
            wanted.pop_front();
            return job;
        }
        while (!rest.empty()) {
            auto job = std::make_shared<Job>();
            job->name = std::move(rest.back());
            rest.pop_back();
            if (!settled.count(job->name) && open.try_emplace(job->name, job).second) return job;
        }
        return nullptr;
    }

    void run(int number);
    void run(Errand& mine, Interpreter& python);
    std::string wait_for(const std::shared_ptr<State>& self, const char* step, Errand mine);
};

namespace {

// A worker's own Python, from its birth to its end on one thread.
class Interpreter {
public:
    explicit Interpreter(const std::string& store, int number) : store_(store), number_(number) {
        home_ = PyThreadState_New(PyInterpreterState_Main());
        PyEval_RestoreThread(home_);
        PyInterpreterConfig config = {};
        config.allow_threads = 1;
        config.check_multi_interp_extensions = 1;
        config.gil = PyInterpreterConfig_OWN_GIL;
        const PyStatus status = Py_NewInterpreterFromConfig(&own_, &config);
        if (PyStatus_Exception(status) || !own_) {
            own_ = nullptr;
            trouble_ = status.err_msg ? status.err_msg : "no Python interpreter for the shader maker";
            PyThreadState_Clear(home_);
            PyThreadState_DeleteCurrent();
            return;
        }
        // The first one compiles the scripts for all of them (PythonSetup::cache).
        static std::mutex first;
        static bool compiled = false;
        std::unique_lock lock(first);
        if (compiled) lock.unlock();
        module_ = Ref(PyImport_ImportModule("maker"));
        if (!module_) trouble_ = python_error();
        else if (lock.owns_lock()) compiled = true;
    }

    ~Interpreter() {
        if (!own_) return;
        maker_ = Ref();
        module_ = Ref();
        Py_EndInterpreter(own_);
        PyEval_RestoreThread(home_);
        PyThreadState_Clear(home_);
        PyThreadState_DeleteCurrent();
    }

    Interpreter(const Interpreter&) = delete;
    Interpreter& operator=(const Interpreter&) = delete;

    const std::string& trouble() const { return trouble_; }

    MadeShader make(const std::string& name, int generation) {
        if (!maker_ || generation != generation_) {
            maker_ = Ref(PyObject_CallMethod(module_.get(), "Maker", "si", store_.c_str(), number_));
            generation_ = generation;
        }
        const Ref made(maker_ ? PyObject_CallMethod(maker_.get(), "make", "s", name.c_str()) : nullptr);
        if (!made) return {"stopped", {}, {}, python_error()};
        auto text = [&](const char* key) {
            PyObject* value = PyDict_GetItemString(made.get(), key);
            const char* words = value ? PyUnicode_AsUTF8(value) : nullptr;
            return std::string(words ? words : "");
        };
        return {text("status"), text("line"), text("row"), text("error")};
    }

    // The error, or nothing.
    std::string prepare(const std::string& package, const std::string& exe, const Ears& ears, MakerStatus& found, std::vector<std::string>& rest) {
        const Functions call(ears);
        const Ref result(PyObject_CallMethod(module_.get(), "prepare", "sssOO", package.c_str(), exe.c_str(), store_.c_str(),
                                             call.progress.get(), call.stop.get()));
        const Ref names(result ? PyObject_CallMethod(module_.get(), "remaining", "s", store_.c_str()) : nullptr);
        if (!names) return python_error();
        auto number = [&](const char* key) {
            PyObject* value = PyDict_GetItemString(result.get(), key);
            return value ? int(PyLong_AsLong(value)) : 0;
        };
        found.shaders = number("shaders"), found.made = number("made"), found.refused = number("refused");
        for (Py_ssize_t i = PyList_Size(names.get()); i-- > 0;) {
            if (const char* name = PyUnicode_AsUTF8(PyList_GET_ITEM(names.get(), i))) rest.emplace_back(name);
        }
        return PyErr_Occurred() ? python_error() : std::string();
    }

    std::string textures(const std::string& package, const Ears& ears, int& pools) {
        const Functions call(ears);
        const Ref module(PyImport_ImportModule("textures"));
        const Ref result(module ? PyObject_CallMethod(module.get(), "prepare", "ssOO", package.c_str(), store_.c_str(),
                                                      call.progress.get(), call.stop.get()) : nullptr);
        if (!result) return python_error();
        pools = int(PyLong_AsLong(result.get()));
        return {};
    }

private:
    // The ears as Python functions.
    struct Functions {
        explicit Functions(const Ears& ears) : capsule(PyCapsule_New(const_cast<Ears*>(&ears), nullptr, nullptr)) {
            static PyMethodDef hear = {"progress", [](PyObject* self, PyObject* arguments) -> PyObject* {
                const char* step = nullptr;
                long long done = 0, total = 0;
                if (!PyArg_ParseTuple(arguments, "sLL", &step, &done, &total)) return nullptr;
                static_cast<Ears*>(PyCapsule_GetPointer(self, nullptr))->progress(step, done, total);
                Py_RETURN_NONE;
            }, METH_VARARGS, nullptr};
            static PyMethodDef ask = {"stop", [](PyObject* self, PyObject*) -> PyObject* {
                return PyBool_FromLong(static_cast<Ears*>(PyCapsule_GetPointer(self, nullptr))->stop());
            }, METH_NOARGS, nullptr};
            progress = Ref(PyCFunction_New(&hear, capsule.get()));
            stop = Ref(PyCFunction_New(&ask, capsule.get()));
        }
        Ref capsule, progress, stop;
    };

    const std::string store_;
    const int number_;
    int generation_ = -1;
    PyThreadState *home_ = nullptr, *own_ = nullptr;
    Ref module_, maker_;
    std::string trouble_;
};

}  // namespace

void ShaderMaker::State::run(Errand& mine, Interpreter& python) {
    bool stopped = false;
    const Ears ears{[this](const char* step, long long done, long long total) {
        const std::lock_guard held(mutex);
        status.step = step, status.done = done, status.total = total;
    }, [&] {
        const bool said = mine.stop();
        const std::lock_guard held(mutex);
        return stopped = stopped || said || quit;
    }};
    mine.error = mine.run(python, ears);
    if (stopped && !mine.error.empty()) mine.error = "stopped";
}

void ShaderMaker::State::run(int number) {
    auto python = std::make_unique<Interpreter>(store, number);
    std::unique_lock lock(mutex);
    for (;;) {
        if (!python->trouble().empty()) {  // no memory for one more, most likely
            if (workers == 1) fail_all(python->trouble());
            else limit = workers - 1;
            break;
        }
        const bool woken = work.wait_for(lock, kIdle, [&] { return quit || workers > limit || something_to_do(); });
        if (!woken || quit || workers > limit) break;
        const bool waits = errand_waits();
        ++busy;
        if (waits) {
            Errand& mine = *errand;
            mine.taken = true;
            lock.unlock();
            run(mine, *python);
            lock.lock();
            mine.done = true;
            finished.notify_all();
        } else if (const std::shared_ptr<Job> job = next()) {
            const int current = generation;
            lock.unlock();
            MadeShader result = python->make(job->name, current);
            lock.lock();
            finish(job, std::move(result));
        }
        if (rest.empty()) status.making = false;
        --busy;
        work.notify_all();
    }
    --workers;
    lock.unlock();
    python.reset();
    lock.lock();
    numbers[size_t(number)] = false;
    --threads;
    finished.notify_all();
}

// Returns the error, or nothing, when a worker has done it.
std::string ShaderMaker::State::wait_for(const std::shared_ptr<State>& self, const char* step, Errand mine) {
    std::unique_lock lock(mutex);
    finished.wait(lock, [&] { return !errand; });
    errand = &mine;
    status.step = step, status.done = 0, status.total = 1;
    start_workers(self);
    work.notify_all();
    finished.wait(lock, [&] { return mine.done || (quit && threads == 0); });
    errand = nullptr;
    status.step.clear();
    start_workers(self);
    work.notify_all();
    finished.notify_all();
    return mine.done ? mine.error : "the shader maker ended";
}

ShaderMaker::ShaderMaker(std::string store, int workers) : state_(std::make_shared<State>(std::move(store), workers)) {}

ShaderMaker::~ShaderMaker() {
    std::unique_lock lock(state_->mutex);
    state_->quit = true;
    state_->work.notify_all();
    state_->finished.wait(lock, [&] { return state_->threads == 0; });
    state_->fail_all("the shader maker ended");
}

bool ShaderMaker::prepare(const std::string& package, const std::string& exe, const Stop& stop, std::string& error) {
    State& s = *state_;
    error = s.wait_for(state_, "list", {true, stop, [&](Interpreter& python, const Ears& ears) {
        MakerStatus found;
        std::vector<std::string> names;
        std::string why = python.prepare(package, exe, ears, found, names);
        if (!why.empty()) return why;
        const std::lock_guard lock(s.mutex);
        s.status.shaders = found.shaders, s.status.made = found.made, s.status.refused = found.refused;
        s.rest = std::move(names);
        s.settled.clear();
        ++s.generation;
        return why;
    }, {}});
    const std::lock_guard lock(s.mutex);
    s.status.error = error;
    return error.empty();
}

bool ShaderMaker::textures(const std::string& package, const Stop& stop, int& pools, std::string& error) {
    error = state_->wait_for(state_, "textures", {false, stop, [&](Interpreter& python, const Ears& ears) { return python.textures(package, ears, pools); }, {}});
    return error.empty();
}

MadeShader ShaderMaker::make(const std::string& name) {
    State& s = *state_;
    std::unique_lock lock(s.mutex);
    if (s.quit) return {"stopped", {}, {}, "the shader maker ended"};
    std::shared_ptr<Job>& known = s.open[name];
    if (!known) {
        known = std::make_shared<Job>();
        known->name = name;
        s.wanted.push_back(known);
    }
    const std::shared_ptr<Job> job = known;
    s.start_workers(state_);
    s.work.notify_all();
    s.finished.wait(lock, [&] { return job->done; });
    return job->result;
}

void ShaderMaker::make_rest(bool on) {
    State& s = *state_;
    const std::lock_guard lock(s.mutex);
    s.status.making = on && !s.rest.empty();
    if (on) s.status.error.clear();
    s.start_workers(state_);
    s.work.notify_all();
}

void ShaderMaker::limit(int workers) {
    State& s = *state_;
    const std::lock_guard lock(s.mutex);
    s.limit = std::max(1, workers);
    s.start_workers(state_);
    s.work.notify_all();
}

MakerStatus ShaderMaker::status() const {
    const std::lock_guard lock(state_->mutex);
    MakerStatus now = state_->status;
    now.workers = state_->workers;
    return now;
}

std::vector<std::string> ShaderMaker::refusals() {
    const std::lock_guard lock(state_->mutex);
    return std::exchange(state_->refusals, {});
}

}  // namespace via
