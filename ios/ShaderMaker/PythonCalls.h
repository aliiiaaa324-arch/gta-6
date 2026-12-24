// For the files that call Python's own functions.
#pragma once
#define PY_SSIZE_T_CLEAN
#include <Python.h>

#include <functional>
#include <string>

namespace via {

// A reference that is given back.
class Ref {
public:
    explicit Ref(PyObject* object = nullptr) : object_(object) {}
    Ref(Ref&& other) noexcept : object_(other.object_) { other.object_ = nullptr; }
    Ref& operator=(Ref&& other) noexcept {
        PyObject* old = object_;
        object_ = other.object_;
        other.object_ = nullptr;
        Py_XDECREF(old);
        return *this;
    }
    ~Ref() { Py_XDECREF(object_); }
    PyObject* get() const { return object_; }
    explicit operator bool() const { return object_ != nullptr; }

private:
    PyObject* object_;
};

// The raised exception as Python prints it, files and lines included; it is no longer raised.
std::string python_error();

// An interpreter with a lock of its own, so that several really run side by side. It ends on the thread that made it, after every Ref that
// came from it. python_start() comes first.
class OwnPython {
public:
    OwnPython();
    ~OwnPython();
    OwnPython(const OwnPython&) = delete;
    OwnPython& operator=(const OwnPython&) = delete;
    const std::string& trouble() const { return trouble_; }  // why there is none, or ""
    // From another thread: what it runs at the moment ends with a KeyboardInterrupt.
    void interrupt();

    // While one lives, its thread is inside the interpreter.
    class Use {
    public:
        explicit Use(OwnPython& python);
        ~Use();
        Use(const Use&) = delete;
        Use& operator=(const Use&) = delete;

    private:
        OwnPython& python_;
    };

private:
    PyThreadState *home_ = nullptr, *own_ = nullptr;
    bool used_ = false;  // with its lock held
    std::string trouble_;
};

// Runs `body` on a thread of its own, with the stack that Python's and SPIRV-Cross's recursion can need. False: there is none to be had.
bool python_thread(const char* name, std::function<void()> body);

}  // namespace via
