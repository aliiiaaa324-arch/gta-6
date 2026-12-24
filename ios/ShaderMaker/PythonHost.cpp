#include "PythonCalls.h"

#include <mutex>

#include "BcpackVotes.h"
#include "PythonHost.h"
#include "SpirvCross.h"

namespace via {
namespace {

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
PyMethodDef bcpack_methods[] = {{"count", count_votes, METH_VARARGS, nullptr}, {nullptr, nullptr, 0, nullptr}};
PyModuleDef_Slot spirv_cross_slots[] = {{Py_mod_exec, reinterpret_cast<void*>(fill_spirv_cross)},
                                        {Py_mod_multiple_interpreters, Py_MOD_PER_INTERPRETER_GIL_SUPPORTED},
                                        {0, nullptr}};
PyModuleDef_Slot bcpack_slots[] = {{Py_mod_multiple_interpreters, Py_MOD_PER_INTERPRETER_GIL_SUPPORTED}, {0, nullptr}};
PyModuleDef spirv_cross_module = {PyModuleDef_HEAD_INIT, "_via_spirv_cross", nullptr, 0, spirv_cross_methods, spirv_cross_slots, nullptr, nullptr, nullptr};
PyModuleDef bcpack_module = {PyModuleDef_HEAD_INIT, "_via_bcpack", nullptr, 0, bcpack_methods, bcpack_slots, nullptr, nullptr, nullptr};

std::string start(const PythonSetup& setup) {
    PyImport_AppendInittab("_via_spirv_cross", [] { return PyModuleDef_Init(&spirv_cross_module); });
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
    if (const Ref traceback{PyImport_ImportModule("traceback")}) {
        if (const Ref lines{PyObject_CallMethod(traceback.get(), "format_exception", "O", raised.get())}) {
            for (Py_ssize_t i = 0; PyList_Check(lines.get()) && i < PyList_GET_SIZE(lines.get()); ++i) {
                if (const char* line = PyUnicode_AsUTF8(PyList_GET_ITEM(lines.get(), i))) text += line;
            }
        }
    }
    PyErr_Clear();
    return text.empty() ? Py_TYPE(raised.get())->tp_name : text;
}

}  // namespace via
