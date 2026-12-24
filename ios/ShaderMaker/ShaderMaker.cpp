#include "PythonCalls.h"

#include "ShaderMaker.h"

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

struct Listed {
    int shaders = 0, made = 0, refused = 0;
    std::vector<std::string> rest, first, refusals;  // State::rest, what gets another try, refusals()
};

// prepare() or textures(), for one of the workers.
struct Errand {
    const bool alone;  // nobody else works meanwhile, because it changes what the others read
    const Stop& stop;
    const std::function<std::string(Interpreter&, const Ears&)> run;  // the error, or nothing
    std::string error;
    bool taken = false, done = false;
};

// One thread and the Python that only it uses.
struct Worker {
    explicit Worker(int n) : number(n) {}
    const int number;
    int edition = -1;   // of the scripts in its Python
    bool busy = false;  // it runs them
    std::mutex life;    // of `python`: held when that is set and by whoever interrupts it
    std::shared_ptr<Interpreter> python;

    void set(std::shared_ptr<Interpreter> other) {
        const std::lock_guard held(life);
        python.swap(other);
    }
    void interrupt();
};

}  // namespace

struct ShaderMaker::State {
    const std::string store;
    mutable std::mutex mutex;
    std::condition_variable work, finished;
    std::deque<std::shared_ptr<Job>> wanted;                     // by the game, first come first served
    std::unordered_map<std::string, std::shared_ptr<Job>> open;  // wanted or being made
    std::vector<std::string> rest;                               // the names make_rest() goes through, the next one last
    std::unordered_set<std::string> settled;                     // made on demand, also in `rest`
    std::unordered_set<std::string> trying;                      // MakerStatus::trying
    Errand* errand = nullptr;
    // A worker that ends counts as a thread until its Python is gone, but no longer as a worker: nobody may wait for it.
    int limit, workers = 0, threads = 0, busy = 0, generation = 0;
    std::vector<std::shared_ptr<Worker>> numbers;                // of the threads; none: the number is free
    std::string scripts;                                         // the file that names the changed ones, or nothing
    int edition = 0, loaded = -1;                                // of the scripts, and the last one that a worker has loaded
    bool compiling = false;                                      // one worker does it for all (PythonSetup::cache)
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
            const size_t number = size_t(std::find(numbers.begin(), numbers.end(), nullptr) - numbers.begin());
            if (number == numbers.size()) numbers.emplace_back();
            const auto worker = std::make_shared<Worker>(int(number));
            if (!python_thread("shader maker", [self, worker] { self->run(*worker); })) {
                if (workers == 0) fail_all("no thread for the shader maker");
                return;
            }
            numbers[number] = worker;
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
        if (result.status != "stopped" && trying.erase(job->name)) ++(result.ok() ? status.tried_made : status.tried_refused);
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

    void run(Worker& me);
    void run(Errand& mine, Interpreter& python);
    bool start_python(Worker& me, std::unique_lock<std::mutex>& lock);
    std::string wait_for(const std::shared_ptr<State>& self, const char* step, Errand mine);
};

namespace {

// The scripts in a Python of their own, from its birth to its end on one thread.
class Interpreter {
public:
    Interpreter(const std::string& store, int number) : store_(store), number_(number), trouble_(python_.trouble()) {}
    ~Interpreter() {
        if (!python_.trouble().empty()) return;
        const OwnPython::Use inside(python_);
        maker_ = Ref();
        module_ = Ref();
    }
    Interpreter(const Interpreter&) = delete;
    Interpreter& operator=(const Interpreter&) = delete;

    const std::string& trouble() const { return trouble_; }
    void interrupt() { python_.interrupt(); }

    // `changed`: ShaderMaker::scripts.
    void load(const std::string& changed) {
        if (!trouble_.empty()) return;
        const OwnPython::Use inside(python_);
        const Ref scripts(PyImport_ImportModule("scripts"));
        const Ref used(scripts && !changed.empty() ? PyObject_CallMethod(scripts.get(), "use", "s", changed.c_str()) : nullptr);
        if (!PyErr_Occurred()) module_ = Ref(PyImport_ImportModule("maker"));
        if (!module_) trouble_ = python_error();
    }

    MadeShader make(const std::string& name, int generation) {
        const OwnPython::Use inside(python_);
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
    std::string prepare(const std::string& package, const std::string& exe, bool again, const Ears& ears, Listed& found) {
        const OwnPython::Use inside(python_);
        const Functions call(ears);
        const Ref result(PyObject_CallMethod(module_.get(), "prepare", "sssOOO", package.c_str(), exe.c_str(), store_.c_str(),
                                             call.progress.get(), call.stop.get(), again ? Py_True : Py_False));
        PyObject* const first = result ? PyDict_GetItemString(result.get(), "first") : nullptr;
        const Ref names(first ? PyObject_CallMethod(module_.get(), "remaining", "sO", store_.c_str(), first) : nullptr);
        const Ref known(names ? PyObject_CallMethod(module_.get(), "refusals", "s", store_.c_str()) : nullptr);
        if (!known) return python_error();
        auto number = [&](const char* key) {
            PyObject* value = PyDict_GetItemString(result.get(), key);
            return value ? int(PyLong_AsLong(value)) : 0;
        };
        const auto texts = [](PyObject* list, std::vector<std::string>& out) {
            for (Py_ssize_t i = 0; i < PyList_Size(list); ++i)
                if (const char* text = PyUnicode_AsUTF8(PyList_GET_ITEM(list, i))) out.emplace_back(text);
        };
        found.shaders = number("shaders"), found.made = number("made"), found.refused = number("refused");
        texts(names.get(), found.rest);
        texts(first, found.first);
        texts(known.get(), found.refusals);
        std::reverse(found.rest.begin(), found.rest.end());
        return PyErr_Occurred() ? python_error() : std::string();
    }

    std::string textures(const std::string& package, const Ears& ears, int& pools) {
        const OwnPython::Use inside(python_);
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

    OwnPython python_;
    const std::string store_;
    const int number_;
    int generation_ = -1;
    Ref module_, maker_;
    std::string trouble_;
};

void Worker::interrupt() {
    const std::lock_guard held(life);
    if (python) python->interrupt();
}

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

// With the scripts as they are now. False: they or it cannot run, and this worker ends.
bool ShaderMaker::State::start_python(Worker& me, std::unique_lock<std::mutex>& lock) {
    while (me.edition != edition) {
        finished.wait(lock, [&] { return !compiling; });
        const bool first = loaded != edition;
        const std::string changed = scripts;
        me.edition = edition;
        me.busy = true;
        compiling = first;
        lock.unlock();
        me.set(nullptr);
        const auto python = std::make_shared<Interpreter>(store, me.number);
        me.set(python);  // before load(), which runs scripts
        python->load(changed);
        lock.lock();
        me.busy = false;
        if (first) compiling = false;
        if (python->trouble().empty()) loaded = me.edition;
        finished.notify_all();
    }
    const std::string& trouble = me.python->trouble();
    if (trouble.empty()) return true;
    if (workers > 1 && (loaded == edition || scripts.empty())) limit = workers - 1;  // no memory for one more, most likely
    else fail_all(trouble);
    return false;
}

void ShaderMaker::State::run(Worker& me) {
    std::unique_lock lock(mutex);
    while (start_python(me, lock)) {
        const bool woken = work.wait_for(lock, kIdle, [&] { return quit || workers > limit || something_to_do(); });
        if (!woken || quit || workers > limit) break;
        if (me.edition != edition) continue;
        const bool waits = errand_waits();
        ++busy;
        me.busy = true;
        // What scripts() interrupted is done once more.
        if (waits) {
            Errand& mine = *errand;
            mine.taken = true;
            lock.unlock();
            run(mine, *me.python);
            lock.lock();
            if (me.edition != edition && !mine.error.empty()) mine.taken = false;
            else mine.done = true;
        } else if (const std::shared_ptr<Job> job = next()) {
            const int current = generation;
            lock.unlock();
            MadeShader result = me.python->make(job->name, current);
            lock.lock();
            if (me.edition != edition && result.status == "stopped") wanted.push_front(job);
            else finish(job, std::move(result));
        }
        if (rest.empty() && open.empty()) status.making = false;
        --busy;
        me.busy = false;
        work.notify_all();
        finished.notify_all();
    }
    --workers;
    lock.unlock();
    me.set(nullptr);
    lock.lock();
    numbers[size_t(me.number)] = nullptr;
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

bool ShaderMaker::prepare(const std::string& package, const std::string& exe, const Stop& stop, std::string& error, bool again) {
    State& s = *state_;
    error = s.wait_for(state_, "list", {true, stop, [&](Interpreter& python, const Ears& ears) {
        Listed found;
        std::string why = python.prepare(package, exe, again, ears, found);
        if (!why.empty()) return why;
        const std::lock_guard lock(s.mutex);
        s.status.shaders = found.shaders, s.status.made = found.made, s.status.refused = found.refused;
        s.status.tried_made = s.status.tried_refused = 0;
        s.trying = {found.first.begin(), found.first.end()};
        s.rest = std::move(found.rest);
        s.refusals = std::move(found.refusals);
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

void ShaderMaker::scripts(const std::string& changed) {
    State& s = *state_;
    std::unique_lock lock(s.mutex);
    s.scripts = changed;
    ++s.edition;
    for (;;) {
        std::vector<std::shared_ptr<Worker>> old;
        for (const auto& worker : s.numbers)
            if (worker && worker->busy && worker->edition != s.edition) old.push_back(worker);
        if (old.empty()) return;
        lock.unlock();
        for (const auto& worker : old) worker->interrupt();
        lock.lock();
        s.finished.wait_for(lock, std::chrono::milliseconds(50));  // then again: a script can take an interrupt for an error of its own
    }
}

MakerStatus ShaderMaker::status() const {
    const std::lock_guard lock(state_->mutex);
    MakerStatus now = state_->status;
    now.workers = state_->workers;
    now.trying = int(state_->trying.size());
    return now;
}

std::vector<std::string> ShaderMaker::refusals() {
    const std::lock_guard lock(state_->mutex);
    return std::exchange(state_->refusals, {});
}

}  // namespace via
