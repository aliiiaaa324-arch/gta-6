// The host must never call an object that only the title can call (include/gta6rt/host_object.h).
#define GTA6RT_HOST_OBJECT_CHECK
#include <gta6rt/host_object.h>

#include <cstdio>
#include <cstdlib>
#include <memory>

namespace {
struct Object {
    virtual ~Object() = default;
    virtual int answer() { return 42; }
};
struct Other : Object {
    int answer() override { return 7; }
};
int failed = 0;
void check(bool ok, const char* what) {
    std::printf("%s: %s\n", ok ? "ok" : "FAILED", what);
    failed += !ok;
}
}  // namespace

int main() {
    const auto host = std::make_unique<Object>();
    const auto other = std::make_unique<Other>();
    const auto table = std::make_unique<void*[]>(8);  // as the tables of the title's entries: plain memory
    for (int i = 0; i < 8; ++i) table[i] = table.get();
    const void* title_object[2] = {table.get(), nullptr};
    const void* empty[1] = {nullptr};
    for (int round = 0; round < 3; ++round) {
        check(gta6rt::callable_host_object(host.get()), "a host object");
        check(gta6rt::callable_host_object(other.get()), "one of another class");
        check(!gta6rt::callable_host_object(title_object), "an object of the title");
        check(!gta6rt::callable_host_object(empty), "an object without a table");
        check(!gta6rt::callable_host_object(reinterpret_cast<const void*>(0x1234)), "a number");
    }
    return failed ? 1 : 0;
}
