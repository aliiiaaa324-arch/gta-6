#include "PythonCalls.h"

#include <pthread.h>

#include <cstring>
#include <future>
#include <memory>
#include <mutex>

#include "BcpackVotes.h"
#include "PythonHost.h"
#include "SpirvCross.h"
#include "SpirvTools.h"

namespace via {
namespace {
constexpr size_t kStack = size_t(64) << 20;  // address space only

// _via_spirv_cross.run(arguments) -> (exit code, what it printed, what it complained about)
PyObject* run_spirv_cross(PyObject*, PyObject* given) {
    const Ref list(PySequence_Fast(given, "a list of arguments"));
    if (!list) return nullptr;
    std::vector<std::string> arguments;
    for (Py_ssize_t i = 0; i < PySequence_Fast_GET_SIZE(list.get()); ++i) {
        Py_ssize_t size = 0;
        const char* text = PyUnicode_AsUTF8AndSize(PySequence_Fast_GET_ITEM(list.get(), i), &size);
        if (!text) return nullptr;
        arguments.emplace_back(text, size_t(size));
    }
    std::string out, err;
    int code = 0;
    bool failed = false;
    Py_BEGIN_ALLOW_THREADS;
    try {
        code = spirv_cross(arguments, out, err);
    } catch (...) {
        failed = true;
    }
    Py_END_ALLOW_THREADS;
    if (failed) return PyErr_NoMemory();
    return Py_BuildValue("iy#y#", code, out.data(), Py_ssize_t(out.size()), err.data(), Py_ssize_t(err.size()));
}

// _via_spirv_tools.ssa(module) -> the module, .validate(module) -> None (SpirvTools.h). ValueError: what is wrong with it.
PyObject* spirv_tool(PyObject* given, bool (*work)(const std::vector<uint32_t>&, std::vector<uint32_t>&, std::string&), bool gives) {
    Py_buffer module = {};
    if (PyObject_GetBuffer(given, &module, PyBUF_SIMPLE) != 0) return nullptr;
    std::string error;
    std::vector<uint32_t> words, out;
    bool good = false, failed = false;
    Py_BEGIN_ALLOW_THREADS;
    try {
        words.resize(size_t(module.len) / sizeof(uint32_t));
        std::memcpy(words.data(), module.buf, words.size() * sizeof(uint32_t));
        good = work(words, out, error);
    } catch (...) {
        failed = true;
    }
    Py_END_ALLOW_THREADS;
    PyBuffer_Release(&module);
    if (failed) return PyErr_NoMemory();
    if (!good) return PyErr_Format(PyExc_ValueError, "SPIRV-Tools: %s", error.c_str());
    if (!gives) Py_RETURN_NONE;
    return PyBytes_FromStringAndSize(reinterpret_cast<const char*>(out.data()), Py_ssize_t(out.size() * sizeof(uint32_t)));
}

PyObject* run_spirv_ssa(PyObject*, PyObject* module) {
    return spirv_tool(module, [](const auto& words, auto& out, auto& error) { return spirv_ssa(words.data(), words.size(), out, error); }, true);
}

PyObject* run_spirv_valid(PyObject*, PyObject* module) {
    return spirv_tool(module, [](const auto& words, auto&, auto& error) { return spirv_valid(words.data(), words.size(), error); }, false);
}

// _via_bcpack.count(codec, size, packed, votes) -> whether the chunk is sound. votes: array("Q") of kBcpackVotes, added to.
PyObject* count_votes(PyObject*, PyObject* given) {
    unsigned codec = 0;
    Py_ssize_t size = 0;
    Py_buffer packed = {}, votes = {};
    if (!PyArg_ParseTuple(given, "Iny*w*", &codec, &size, &packed, &votes)) return nullptr;
    const bool fits = size_t(votes.len) == kBcpackVotes * sizeof(uint64_t);
    bool sound = false, failed = false;
    if (fits) {
        Py_BEGIN_ALLOW_THREADS;
        try {
            sound = bcpack_votes(codec, size_t(size), {static_cast<const uint8_t*>(packed.buf), size_t(packed.len)}, static_cast<uint64_t*>(votes.buf));
        } catch (...) {
            failed = true;
        }
        Py_END_ALLOW_THREADS;
    }
    PyBuffer_Release(&packed);
    PyBuffer_Release(&votes);
    if (failed) return PyErr_NoMemory();
    if (!fits) return PyErr_Format(PyExc_ValueError, "votes has another size than %zu numbers", kBcpackVotes);
    return PyBool_FromLong(sound);
}

int fill_spirv_cross(PyObject* module) { return PyModule_AddStringConstant(module, "revision", spirv_cross_revision()); }

PyMethodDef spirv_cross_methods[] = {{"run", run_spirv_cross, METH_O, nullptr}, {nullptr, nullptr, 0, nullptr}};
PyMethodDef spirv_tools_methods[] = {{"ssa", run_spirv_ssa, METH_O, nullptr}, {"validate", run_spirv_valid, METH_O, nullptr}, {nullptr, nullptr, 0, nullptr}};
PyMethodDef bcpack_methods[] = {{"count", count_votes, METH_VARARGS, nullptr}, {nullptr, nullptr, 0, nullptr}};
PyModuleDef_Slot spirv_cross_slots[] = {{Py_mod_exec, reinterpret_cast<void*>(fill_spirv_cross)},
                                        {Py_mod_multiple_interpreters, Py_MOD_PER_INTERPRETER_GIL_SUPPORTED},
                                        {0, nullptr}};
PyModuleDef_Slot plain_slots[] = {{Py_mod_multiple_interpreters, Py_MOD_PER_INTERPRETER_GIL_SUPPORTED}, {0, nullptr}};
PyModuleDef spirv_cross_module = {PyModuleDef_HEAD_INIT, "_via_spirv_cross", nullptr, 0, spirv_cross_methods, spirv_cross_slots, nullptr, nullptr, nullptr};
PyModuleDef spirv_tools_module = {PyModuleDef_HEAD_INIT, "_via_spirv_tools", nullptr, 0, spirv_tools_methods, plain_slots, nullptr, nullptr, nullptr};
PyModuleDef bcpack_module = {PyModuleDef_HEAD_INIT, "_via_bcpack", nullptr, 0, bcpack_methods, plain_slots, nullptr, nullptr, nullptr};

std::string start(const PythonSetup& setup) {
    PyImport_AppendInittab("_via_spirv_cross", [] { return PyModuleDef_Init(&spirv_cross_module); });
    PyImport_AppendInittab("_via_spirv_tools", [] { return PyModuleDef_Init(&spirv_tools_module); });
    PyImport_AppendInittab("_via_bcpack", [] { return PyModuleDef_Init(&bcpack_module); });
    PyPreConfig before;
    PyPreConfig_InitIsolatedConfig(&before);
    before.utf8_mode = 1;
    PyStatus status = Py_PreInitialize(&before);
    PyConfig config;
    PyConfig_InitIsolatedConfig(&config);
    config.site_import = 0;
    config.install_signal_handlers = 0;
    config.module_search_paths_set = 1;
    auto set = [&](wchar_t** field, const std::string& text) {
        if (!PyStatus_Exception(status)) status = PyConfig_SetBytesString(&config, field, text.c_str());
    };
    set(&config.executable, setup.executable);
    set(&config.pycache_prefix, setup.cache);
    set(&config.home, setup.paths.empty() ? "" : setup.paths[0]);
    for (const std::string& path : setup.paths) {
        wchar_t* wide = Py_DecodeLocale(path.c_str(), nullptr);
        if (wide && !PyStatus_Exception(status)) status = PyWideStringList_Append(&config.module_search_paths, wide);
        PyMem_RawFree(wide);
    }
    if (!PyStatus_Exception(status)) status = Py_InitializeFromConfig(&config);
    PyConfig_Clear(&config);
    if (PyStatus_Exception(status)) return status.err_msg ? status.err_msg : "Python did not start";
    PyEval_SaveThread();
    return {};
}

}  // namespace

bool python_start(const PythonSetup& setup, std::string& error) {
    static std::once_flag once;
    static std::string trouble;
    std::call_once(once, [&] { trouble = start(setup); });
    error = trouble;
    return trouble.empty();
}

std::string python_error() {
    const Ref raised(PyErr_GetRaisedException());
    if (!raised) return "an error without a name";
    std::string text;
    if (const Ref scripts{PyImport_ImportModule("scripts")}) {
        const Ref told(PyObject_CallMethod(scripts.get(), "tell", "O", raised.get()));
        if (const char* words = told ? PyUnicode_AsUTF8(told.get()) : nullptr) text = words;
    }
    PyErr_Clear();
    return text.empty() ? Py_TYPE(raised.get())->tp_name : text;
}

OwnPython::OwnPython() {
    home_ = PyThreadState_New(PyInterpreterState_Main());
    PyEval_RestoreThread(home_);
    PyInterpreterConfig config = {};
    config.allow_threads = 1;
    config.check_multi_interp_extensions = 1;
    config.gil = PyInterpreterConfig_OWN_GIL;
    const PyStatus status = Py_NewInterpreterFromConfig(&own_, &config);
    if (!PyStatus_Exception(status) && own_) {
        PyEval_SaveThread();
        return;
    }
    own_ = nullptr;
    trouble_ = status.err_msg ? status.err_msg : "no Python interpreter for the shader maker";
    PyThreadState_Clear(home_);
    PyThreadState_DeleteCurrent();
}

OwnPython::~OwnPython() {
    if (!own_) return;
    PyEval_RestoreThread(own_);
    Py_EndInterpreter(own_);
    PyEval_RestoreThread(home_);
    PyThreadState_Clear(home_);
    PyThreadState_DeleteCurrent();
}

void OwnPython::interrupt() {
    if (!own_) return;
    PyThreadState* visitor = PyThreadState_New(PyThreadState_GetInterpreter(own_));
    PyEval_RestoreThread(visitor);  // code that runs gives the lock away many times a second
    if (used_) PyThreadState_SetAsyncExc(own_->thread_id, PyExc_KeyboardInterrupt);
    PyThreadState_Clear(visitor);
    PyThreadState_DeleteCurrent();
}

OwnPython::Use::Use(OwnPython& python) : python_(python) {
    PyEval_RestoreThread(python_.own_);
    python_.used_ = true;
}

OwnPython::Use::~Use() {
    python_.used_ = false;
    PyThreadState_SetAsyncExc(python_.own_->thread_id, nullptr);  // one that came too late
    PyEval_SaveThread();
}

bool python_thread(const char* name, std::function<void()> body) {
    struct Call {
        const char* name;
        std::function<void()> body;
    };
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, kStack);
    pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED);
    auto call = std::make_unique<Call>(Call{name, std::move(body)});
    pthread_t thread;
    const int failed = pthread_create(&thread, &attributes, [](void* p) -> void* {
        const std::unique_ptr<Call> held(static_cast<Call*>(p));
#ifdef __APPLE__
        pthread_setname_np(held->name);
        pthread_set_qos_class_self_np(QOS_CLASS_USER_INITIATED, 0);
#endif
        held->body();
        return nullptr;
    }, call.get());
    pthread_attr_destroy(&attributes);
    if (!failed) static_cast<void>(call.release());
    return !failed;
}

namespace {
std::string check_script(const std::string& text, const std::string& name, std::vector<ScriptNote>& notes) {
    const Ref module(PyImport_ImportModule("scripts"));
    const Ref found(module ? PyObject_CallMethod(module.get(), "check", "s#s", text.data(), Py_ssize_t(text.size()), name.c_str()) : nullptr);
    if (!found) return python_error();
    for (Py_ssize_t i = 0; i < PyList_Size(found.get()); ++i) {
        Py_ssize_t line = 0, column = 0;
        int error = 0;
        const char* words = nullptr;
        if (!PyArg_ParseTuple(PyList_GET_ITEM(found.get(), i), "nnps", &line, &column, &error, &words)) break;
        notes.push_back({size_t(line), size_t(column), error != 0, words});
    }
    return PyErr_Occurred() ? python_error() : std::string();
}
}  // namespace

bool python_check(const std::string& text, const std::string& name, std::vector<ScriptNote>& notes, std::string& error) {
    notes.clear();
    const auto answer = std::make_shared<std::promise<std::string>>();
    const bool began = python_thread("script check", [&, answer] {
        std::string trouble;
        {
            OwnPython python;
            trouble = python.trouble();
            if (trouble.empty()) {
                const OwnPython::Use inside(python);
                trouble = check_script(text, name, notes);
            }
        }
        answer->set_value(trouble);
    });
    error = began ? answer->get_future().get() : "no thread for Python";
    return error.empty();
}

}  // namespace via
