#include <atomic>
#include <mutex>

#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <windows.h>

#include <gta6rt/os.h>
#include <gta6rt/seh.h>

#include "seh_internal.h"

static_assert(sizeof(CONTEXT) == sizeof(gta6rt_x64_context), "CONTEXT layout");
static_assert(sizeof(EXCEPTION_RECORD) == sizeof(gta6rt_x64_exception_record), "EXCEPTION_RECORD layout");
static_assert(sizeof(DISPATCHER_CONTEXT) == sizeof(seh::dispatcher_context), "DISPATCHER_CONTEXT layout");
static_assert(sizeof(KNONVOLATILE_CONTEXT_POINTERS) == sizeof(seh::nonvol_ptrs), "KNONVOLATILE_CONTEXT_POINTERS layout");
static_assert(sizeof(RUNTIME_FUNCTION) == sizeof(gta6rt_runtime_function), "RUNTIME_FUNCTION layout");

namespace {

using seh::ctx_t;
using seh::rec_t;
using seh::rf_t;

std::once_flag g_init_once;

gta6rt_seh_policy env_policy(gta6rt_seh_policy def) {
    const char* e = getenv("GTA6RT_SEH_POLICY");
    if (!e || !*e) return def;
    if (!strcasecmp(e, "dispatch") || !strcmp(e, "1")) return GTA6RT_SEH_DISPATCH;
    if (!strcasecmp(e, "abort") || !strcasecmp(e, "log_and_abort") || !strcmp(e, "0")) return GTA6RT_SEH_LOG_AND_ABORT;
    seh::log("GTA6RT_SEH_POLICY=%s not understood (log_and_abort | dispatch); keeping %s", e,
             def == GTA6RT_SEH_DISPATCH ? "dispatch" : "log_and_abort");
    return def;
}

uint64_t image_base_any(uint64_t addr) {
    if (const uint64_t b = seh::image_base_of(addr)) return b;
    if (gta6rt_module* m = gta6rt_module_find_by_address(addr))
        if (const gta6rt_module_desc* d = gta6rt_module_info(m)) return d->base;
    return 0;
}

void fill_cxx_record(rec_t* r, uint64_t object, uint64_t throw_info, uint64_t address) {
    memset(r, 0, sizeof *r);
    r->code = seh::kCxxExceptionCode;
    r->flags = seh::kNonContinuable;
    r->address = address;
    r->n_params = 4;
    uint32_t attributes = 0;
    if (throw_info) seh::safe_read(throw_info, &attributes, 4);
    r->params[0] = (attributes & 8) ? 0x01994000u : 0x19930520u;
    r->params[1] = object;
    r->params[2] = throw_info;
    r->params[3] = throw_info ? image_base_any(throw_info) : 0;
}

}  // namespace

extern "C" {

gta6rt_status gta6rt_seh_init(gta6rt_seh_policy policy) {
    if (policy != GTA6RT_SEH_LOG_AND_ABORT && policy != GTA6RT_SEH_DISPATCH) return GTA6RT_E_INVALID_ARG;
    seh::set_policy(env_policy(policy));
    seh::init_blob();
    std::call_once(g_init_once, [] { seh::register_isa_fault_handler(); });
    if (seh::verbose())
        seh::log("init: policy %s", seh::policy() == GTA6RT_SEH_DISPATCH ? "DISPATCH" : "LOG_AND_ABORT");
    return GTA6RT_OK;
}

gta6rt_status gta6rt_seh_set_policy(gta6rt_seh_policy policy) {
    if (policy != GTA6RT_SEH_LOG_AND_ABORT && policy != GTA6RT_SEH_DISPATCH) return GTA6RT_E_INVALID_ARG;
    seh::set_policy(policy);
    return GTA6RT_OK;
}

gta6rt_seh_policy gta6rt_seh_get_policy(void) { return seh::policy(); }

gta6rt_status gta6rt_seh_add_function_table(uint64_t image_base, const gta6rt_runtime_function* table, uint32_t count,
                                            uint64_t image_size) {
    if (!table || !count) return GTA6RT_E_INVALID_ARG;
    seh::init_blob();
    return seh::table_add(image_base, table, count, image_size, image_size != 0) ? GTA6RT_OK : GTA6RT_E_NO_MEMORY;
}

gta6rt_status gta6rt_seh_remove_function_table(const gta6rt_runtime_function* table) {
    return seh::table_remove(table) ? GTA6RT_OK : GTA6RT_E_NOT_FOUND;
}

const gta6rt_runtime_function* gta6rt_seh_lookup(uint64_t pc, uint64_t* out_image_base) {
    uint64_t base = 0;
    const rf_t* f = seh::lookup(pc, &base);
    if (out_image_base) *out_image_base = f ? base : 0;
    return f;
}

gta6rt_status gta6rt_seh_virtual_unwind(uint32_t handler_type, uint64_t image_base, uint64_t pc,
                                        const gta6rt_runtime_function* fn, gta6rt_x64_context* ctx,
                                        void** out_handler_data, uint64_t* out_establisher_frame,
                                        uint64_t* out_handler) {
    if (!fn || !ctx) return GTA6RT_E_INVALID_ARG;
    seh::unwind_out o;
    if (!seh::virtual_unwind(handler_type, image_base, pc, fn, ctx, nullptr, false, &o)) return GTA6RT_E_BAD_FORMAT;
    if (out_handler_data) *out_handler_data = o.handler_data;
    if (out_establisher_frame) *out_establisher_frame = o.establisher;
    if (out_handler) *out_handler = o.handler;
    return GTA6RT_OK;
}

uint32_t gta6rt_seh_backtrace(const gta6rt_x64_context* ctx, uint64_t* pcs, uint32_t max) {
    return seh::backtrace(ctx, pcs, max);
}

gta6rt_status gta6rt_seh_dispatch(gta6rt_x64_exception_record* rec, gta6rt_x64_context* ctx) {
    if (!rec || !ctx) return GTA6RT_E_INVALID_ARG;
    seh::dispatch_exception(rec, ctx);
    return GTA6RT_OK;
}

void gta6rt_seh_raise(const gta6rt_x64_exception_record* rec, const gta6rt_x64_context* caller_ctx) {
    if (!rec || !caller_ctx) seh::fatal("gta6rt_seh_raise needs a record and the caller's context");
    alignas(16) ctx_t c;
    rec_t r;
    memcpy(&c, caller_ctx, sizeof c);
    memcpy(&r, rec, sizeof r);
    if (!r.address) r.address = c.rip;
    seh::dispatch_exception(&r, &c);
    if (r.flags & seh::kNonContinuable)
        seh::fatal_exception(&r, &c, "a noncontinuable exception was continued (STATUS_NONCONTINUABLE_EXCEPTION)", -2);
    seh::restore_context(&c, nullptr);
}

void gta6rt_seh_unwind(uint64_t target_frame, uint64_t target_ip, gta6rt_x64_exception_record* rec,
                       uint64_t return_value, gta6rt_x64_context* ctx) {
    if (!ctx) seh::fatal("gta6rt_seh_unwind needs the guest context to start from");
    alignas(16) ctx_t start;
    memcpy(&start, ctx, sizeof start);
    seh::unwind(target_frame, target_ip, rec, return_value, ctx, nullptr, &start);
}

gta6rt_status gta6rt_seh_add_vectored_handler(int first, gta6rt_gva handler, void** out_cookie) {
    if (!handler) return GTA6RT_E_INVALID_ARG;
    const uint64_t c = seh::add_vectored(false, first != 0, handler);
    if (!c) return GTA6RT_E_NO_MEMORY;
    if (out_cookie) *out_cookie = reinterpret_cast<void*>(c);
    return GTA6RT_OK;
}

gta6rt_status gta6rt_seh_remove_vectored_handler(void* cookie) {
    return seh::remove_vectored(false, reinterpret_cast<uint64_t>(cookie)) ? GTA6RT_OK : GTA6RT_E_NOT_FOUND;
}

gta6rt_gva gta6rt_seh_set_unhandled_filter(gta6rt_gva filter) { return seh::set_top_filter(filter); }

uint64_t gta6rt_seh_image_base_of(uint64_t addr) { return image_base_any(addr); }

// ---- Win32 surface (Windows x64 ABI on x86_64) ------------------------------------------------------------------

BOOLEAN NTAPI RtlAddFunctionTable(PRUNTIME_FUNCTION table, DWORD count, DWORD64 base) {
    seh::init_blob();
    return seh::table_add(base, reinterpret_cast<const rf_t*>(table), count, 0, false) ? TRUE : FALSE;
}

BOOLEAN NTAPI RtlDeleteFunctionTable(PRUNTIME_FUNCTION table) { return seh::table_remove(table) ? TRUE : FALSE; }

BOOLEAN NTAPI RtlInstallFunctionTableCallback(DWORD64 id, DWORD64 base, DWORD length, PGET_RUNTIME_FUNCTION_CALLBACK cb,
                                              PVOID context, PCWSTR) {
    if ((id & 3) != 3) return FALSE;
    return seh::table_add_callback(id, base, length, reinterpret_cast<uint64_t>(cb), reinterpret_cast<uint64_t>(context))
               ? TRUE
               : FALSE;
}

PRUNTIME_FUNCTION NTAPI RtlLookupFunctionEntry(DWORD64 pc, PDWORD64 image_base, PUNWIND_HISTORY_TABLE) {
    uint64_t base = 0;
    const rf_t* f = seh::lookup(pc, &base);
    if (image_base) *image_base = f ? base : 0;
    return reinterpret_cast<PRUNTIME_FUNCTION>(const_cast<rf_t*>(f));
}

PEXCEPTION_ROUTINE NTAPI RtlVirtualUnwind(DWORD type, DWORD64 base, DWORD64 pc, PRUNTIME_FUNCTION fn, PCONTEXT ctx,
                                          PVOID* handler_data, PDWORD64 establisher,
                                          PKNONVOLATILE_CONTEXT_POINTERS ptrs) {
    seh::unwind_out o;
    if (!fn || !ctx) return nullptr;
    if (!seh::virtual_unwind(type, base, pc, reinterpret_cast<const rf_t*>(fn), reinterpret_cast<ctx_t*>(ctx),
                             reinterpret_cast<seh::nonvol_ptrs*>(ptrs), false, &o)) {
        seh::log("RtlVirtualUnwind: bad unwind data for pc 0x%llx (image 0x%llx)", static_cast<unsigned long long>(pc),
                 static_cast<unsigned long long>(base));
        if (establisher) *establisher = o.establisher;
        return nullptr;
    }
    if (establisher) *establisher = o.establisher;
    if (o.handler && handler_data) *handler_data = o.handler_data;
    return reinterpret_cast<PEXCEPTION_ROUTINE>(o.handler);
}

void NTAPI RtlRestoreContext(PCONTEXT ctx, PEXCEPTION_RECORD rec) {
    seh::restore_context(reinterpret_cast<ctx_t*>(ctx), reinterpret_cast<rec_t*>(rec));
}

PVOID NTAPI RtlPcToFileHeader(PVOID pc, PVOID* base) {
    const uint64_t b = image_base_any(reinterpret_cast<uint64_t>(pc));
    if (base) *base = reinterpret_cast<PVOID>(b);
    return reinterpret_cast<PVOID>(b);
}

PVOID WINAPI AddVectoredExceptionHandler(ULONG first, PVECTORED_EXCEPTION_HANDLER handler) {
    return reinterpret_cast<PVOID>(seh::add_vectored(false, first != 0, reinterpret_cast<uint64_t>(handler)));
}

ULONG WINAPI RemoveVectoredExceptionHandler(PVOID cookie) {
    return seh::remove_vectored(false, reinterpret_cast<uint64_t>(cookie)) ? 1 : 0;
}

PVOID WINAPI AddVectoredContinueHandler(ULONG first, PVECTORED_EXCEPTION_HANDLER handler) {
    return reinterpret_cast<PVOID>(seh::add_vectored(true, first != 0, reinterpret_cast<uint64_t>(handler)));
}

ULONG WINAPI RemoveVectoredContinueHandler(PVOID cookie) {
    return seh::remove_vectored(true, reinterpret_cast<uint64_t>(cookie)) ? 1 : 0;
}

LPTOP_LEVEL_EXCEPTION_FILTER WINAPI SetUnhandledExceptionFilter(LPTOP_LEVEL_EXCEPTION_FILTER filter) {
    return reinterpret_cast<LPTOP_LEVEL_EXCEPTION_FILTER>(seh::set_top_filter(reinterpret_cast<uint64_t>(filter)));
}

LONG WINAPI UnhandledExceptionFilter(struct _EXCEPTION_POINTERS* info) {
    return seh::unhandled_exception_filter(info ? reinterpret_cast<rec_t*>(info->ExceptionRecord) : nullptr,
                                           info ? reinterpret_cast<ctx_t*>(info->ContextRecord) : nullptr);
}

}  // extern "C"

#if defined(__x86_64__)

extern "C" {

void gta6rt_seh_CxxThrowException(void* object, void* throw_info);

void seh_raise_entry(uint32_t code, uint32_t flags, uint32_t count, const uint64_t* args, const uint64_t*, ctx_t* ctx) {
    rec_t r;
    memset(&r, 0, sizeof r);
    r.code = code;
    r.flags = flags & seh::kNonContinuable;
    r.address = ctx->rip;
    if (count > GTA6RT_X64_EXCEPTION_MAX_PARAMS) count = GTA6RT_X64_EXCEPTION_MAX_PARAMS;
    if (args && count) {
        r.n_params = count;
        memcpy(r.params, args, count * sizeof(uint64_t));
    }
    seh::set_cxx_fallback(false);
    seh::dispatch_exception(&r, ctx);
    if (r.flags & seh::kNonContinuable)
        seh::fatal_exception(&r, ctx, "a noncontinuable exception was continued (STATUS_NONCONTINUABLE_EXCEPTION)", -2);
}

void seh_rtl_raise_entry(rec_t* rec, ctx_t* ctx) {
    if (!rec) seh::fatal("RtlRaiseException(NULL)");
    rec->address = ctx->rip;
    seh::set_cxx_fallback(false);
    seh::dispatch_exception(rec, ctx);
    if (rec->flags & seh::kNonContinuable)
        seh::fatal_exception(rec, ctx, "a noncontinuable exception was continued (STATUS_NONCONTINUABLE_EXCEPTION)", -2);
}

[[noreturn]] void seh_unwind_ex_entry(uint64_t frame, uint64_t ip, rec_t* rec, uint64_t retval, const uint64_t* entry_rsp,
                                      ctx_t* start) {
    ctx_t* context = reinterpret_cast<ctx_t*>(entry_rsp[5]);
    void* history = reinterpret_cast<void*>(entry_rsp[6]);
    seh::unwind(frame, ip, rec, retval, context, history, start);
}

[[noreturn]] void seh_unwind_entry(uint64_t frame, uint64_t ip, rec_t* rec, uint64_t retval, ctx_t* start) {
    seh::unwind(frame, ip, rec, retval, nullptr, nullptr, start);
}

[[noreturn]] void seh_cxx_throw_entry(uint64_t object, uint64_t throw_info, ctx_t* ctx) {
    rec_t r;
    fill_cxx_record(&r, object, throw_info, ctx->rip);
    seh::set_cxx_fallback(true);
    seh::dispatch_exception(&r, ctx);
    seh::fatal_exception(&r, ctx, "a C++ exception was continued", 0);
}

uint16_t seh_capture_backtrace_entry(uint32_t skip, uint32_t count, void** trace, uint32_t* hash, ctx_t* ctx) {
    uint64_t pcs[128];
    const uint32_t n = seh::backtrace(ctx, pcs, 128);
    uint32_t got = 0, sum = 0;
    for (uint32_t i = skip; i < n && got < count && trace; ++i, ++got) {
        trace[got] = reinterpret_cast<void*>(pcs[i]);
        sum += static_cast<uint32_t>(pcs[i]);
    }
    if (hash) *hash = sum;
    return static_cast<uint16_t>(got);
}

}  // extern "C"

namespace {

std::atomic<uint32_t> g_fallback_logged{0};

EXCEPTION_DISPOSITION fallback_handler(uint32_t bit, const char* name, rec_t* rec, uint64_t frame) {
    if (!(g_fallback_logged.fetch_or(bit) & bit))
        seh::log("%s stand-in called (packaged vcruntime not mapped): code 0x%08x frame 0x%llx -> ContinueSearch",
                 name, rec ? rec->code : 0, static_cast<unsigned long long>(frame));
    return ExceptionContinueSearch;
}

__attribute__((ms_abi)) EXCEPTION_DISPOSITION fallback_fh3(rec_t* rec, uint64_t frame, void*, void*) {
    return fallback_handler(1, "__CxxFrameHandler3", rec, frame);
}
__attribute__((ms_abi)) EXCEPTION_DISPOSITION fallback_fh4(rec_t* rec, uint64_t frame, void*, void*) {
    return fallback_handler(2, "__CxxFrameHandler4", rec, frame);
}
__attribute__((ms_abi)) EXCEPTION_DISPOSITION fallback_c_specific(rec_t* rec, uint64_t frame, void*, void*) {
    return fallback_handler(4, "__C_specific_handler", rec, frame);
}

struct export_entry {
    const char* name;
    uint64_t addr;
};

uint64_t find_export(const export_entry* t, size_t n, const char* name) {
    if (!name) return 0;
    for (size_t i = 0; i < n; ++i)
        if (!strcmp(t[i].name, name)) return t[i].addr;
    return 0;
}

#define SEH_EXPORT(fn) {#fn, reinterpret_cast<uint64_t>(&fn)}

}  // namespace

extern "C" uint64_t gta6rt_seh_native_export(const char* name) {
    static const export_entry table[] = {
        SEH_EXPORT(RtlCaptureContext),
        SEH_EXPORT(RtlLookupFunctionEntry),
        SEH_EXPORT(RtlVirtualUnwind),
        SEH_EXPORT(RtlUnwindEx),
        SEH_EXPORT(RtlUnwind),
        SEH_EXPORT(RtlPcToFileHeader),
        SEH_EXPORT(RtlAddFunctionTable),
        SEH_EXPORT(RtlDeleteFunctionTable),
        SEH_EXPORT(RtlInstallFunctionTableCallback),
        SEH_EXPORT(RtlRestoreContext),
        SEH_EXPORT(RtlRaiseException),
        SEH_EXPORT(RtlCaptureStackBackTrace),
        SEH_EXPORT(RaiseException),
        SEH_EXPORT(AddVectoredExceptionHandler),
        SEH_EXPORT(RemoveVectoredExceptionHandler),
        SEH_EXPORT(AddVectoredContinueHandler),
        SEH_EXPORT(RemoveVectoredContinueHandler),
        SEH_EXPORT(SetUnhandledExceptionFilter),
        SEH_EXPORT(UnhandledExceptionFilter),
    };
    return find_export(table, sizeof table / sizeof table[0], name);
}

extern "C" uint64_t gta6rt_seh_vcruntime_fallback(const char* name) {
    static const export_entry table[] = {
        {"_CxxThrowException", reinterpret_cast<uint64_t>(&gta6rt_seh_CxxThrowException)},
        {"__CxxFrameHandler3", reinterpret_cast<uint64_t>(&fallback_fh3)},
        {"__CxxFrameHandler4", reinterpret_cast<uint64_t>(&fallback_fh4)},
        {"__C_specific_handler", reinterpret_cast<uint64_t>(&fallback_c_specific)},
    };
    return find_export(table, sizeof table / sizeof table[0], name);
}

extern "C" uint32_t gta6rt_seh_frame_exports(const gta6rt_seh_frame_export** out) {
    if (out) *out = nullptr;
    return 0;
}

#else

// ---- arm64: the same exports as FRAME thunk handlers --------------------------------------------------------------
// The guest is x86-64 code under the ISA, so these cannot be bound as native Win64 functions. A handler reads the Win64
// arguments from the thunk frame (rcx, rdx, r8, r9, then the stack at rsp + 0x28) and gets the caller's guest context
// from gta6rt_isa_capture_guest_context, which is what RtlCaptureContext reports for the caller.

extern "C" uint64_t gta6rt_seh_native_export(const char*) { return 0; }
extern "C" uint64_t gta6rt_seh_vcruntime_fallback(const char*) { return 0; }

namespace {

using frame = gta6rt_guest_frame;

struct exception_pointers_view {
    rec_t* rec;
    ctx_t* ctx;
};

inline const uint64_t* stack_args(const frame* f) { return reinterpret_cast<const uint64_t*>(f->rsp + 0x28); }

void capture(ctx_t* c, const char* who) {
    if (gta6rt_isa_capture_guest_context(c) != GTA6RT_OK) seh::fatal("%s: not called from a guest thunk", who);
}

// An exception that a handler continued: resume the caller with the (possibly modified) context.
[[noreturn]] void continue_after(rec_t* r, ctx_t* c) {
    if (r->flags & seh::kNonContinuable)
        seh::fatal_exception(r, c, "a noncontinuable exception was continued (STATUS_NONCONTINUABLE_EXCEPTION)", -2);
    seh::restore_context(c, nullptr);
}

void x_capture_context(frame* f, void*) {
    if (auto* c = reinterpret_cast<ctx_t*>(f->rcx)) capture(c, "RtlCaptureContext");
}

void x_lookup_function_entry(frame* f, void*) {
    uint64_t base = 0;
    const rf_t* fn = seh::lookup(f->rcx, &base);
    if (f->rdx) memcpy(reinterpret_cast<void*>(f->rdx), fn ? &base : reinterpret_cast<const uint64_t*>(&fn), 8);
    f->rax = reinterpret_cast<uint64_t>(fn);
}

void x_virtual_unwind(frame* f, void*) {
    const uint64_t* st = stack_args(f);
    auto* ctx = reinterpret_cast<ctx_t*>(st[0]);
    auto* handler_data = reinterpret_cast<void**>(st[1]);
    auto* establisher = reinterpret_cast<uint64_t*>(st[2]);
    auto* ptrs = reinterpret_cast<seh::nonvol_ptrs*>(st[3]);
    const auto* fn = reinterpret_cast<const rf_t*>(f->r9);
    f->rax = 0;
    if (!fn || !ctx) return;
    seh::unwind_out o;
    const bool ok = seh::virtual_unwind(static_cast<uint32_t>(f->rcx), f->rdx, f->r8, fn, ctx, ptrs, false, &o);
    if (!ok)
        seh::log("RtlVirtualUnwind: bad unwind data for pc 0x%llx (image 0x%llx)", static_cast<unsigned long long>(f->r8),
                 static_cast<unsigned long long>(f->rdx));
    if (establisher) *establisher = o.establisher;
    if (!ok) return;
    if (o.handler && handler_data) *handler_data = o.handler_data;
    f->rax = o.handler;
}

void x_unwind_ex(frame* f, void*) {
    const uint64_t* st = stack_args(f);
    alignas(16) ctx_t start;
    capture(&start, "RtlUnwindEx");
    seh::unwind(f->rcx, f->rdx, reinterpret_cast<rec_t*>(f->r8), f->r9, reinterpret_cast<ctx_t*>(st[0]),
                reinterpret_cast<void*>(st[1]), &start);
}

void x_unwind(frame* f, void*) {
    alignas(16) ctx_t start;
    capture(&start, "RtlUnwind");
    seh::unwind(f->rcx, f->rdx, reinterpret_cast<rec_t*>(f->r8), f->r9, nullptr, nullptr, &start);
}

void x_restore_context(frame* f, void*) {
    seh::restore_context(reinterpret_cast<ctx_t*>(f->rcx), reinterpret_cast<rec_t*>(f->rdx));
}

void x_raise_exception(frame* f, void*) {
    alignas(16) ctx_t c;
    capture(&c, "RaiseException");
    rec_t r;
    memset(&r, 0, sizeof r);
    r.code = static_cast<uint32_t>(f->rcx);
    r.flags = static_cast<uint32_t>(f->rdx) & seh::kNonContinuable;
    r.address = c.rip;
    uint32_t count = static_cast<uint32_t>(f->r8);
    if (count > GTA6RT_X64_EXCEPTION_MAX_PARAMS) count = GTA6RT_X64_EXCEPTION_MAX_PARAMS;
    const auto* args = reinterpret_cast<const uint64_t*>(f->r9);
    if (args && count) {
        r.n_params = count;
        memcpy(r.params, args, count * sizeof(uint64_t));
    }
    seh::set_cxx_fallback(false);
    seh::dispatch_exception(&r, &c);
    continue_after(&r, &c);
}

void x_rtl_raise_exception(frame* f, void*) {
    auto* rec = reinterpret_cast<rec_t*>(f->rcx);
    if (!rec) seh::fatal("RtlRaiseException(NULL)");
    alignas(16) ctx_t c;
    capture(&c, "RtlRaiseException");
    rec->address = c.rip;
    seh::set_cxx_fallback(false);
    seh::dispatch_exception(rec, &c);
    continue_after(rec, &c);
}

void x_cxx_throw_exception(frame* f, void*) {
    alignas(16) ctx_t c;
    capture(&c, "_CxxThrowException");
    rec_t r;
    fill_cxx_record(&r, f->rcx, f->rdx, c.rip);
    seh::set_cxx_fallback(true);
    seh::dispatch_exception(&r, &c);
    seh::fatal_exception(&r, &c, "a C++ exception was continued", 0);
}

void x_capture_stack_back_trace(frame* f, void*) {
    alignas(16) ctx_t c;
    capture(&c, "RtlCaptureStackBackTrace");
    uint64_t pcs[128];
    const uint32_t n = seh::backtrace(&c, pcs, 128);
    const uint32_t skip = static_cast<uint32_t>(f->rcx), count = static_cast<uint32_t>(f->rdx);
    auto* trace = reinterpret_cast<uint64_t*>(f->r8);
    uint32_t got = 0, sum = 0;
    for (uint32_t i = skip; i < n && got < count && trace; ++i, ++got) {
        trace[got] = pcs[i];
        sum += static_cast<uint32_t>(pcs[i]);
    }
    if (f->r9) *reinterpret_cast<uint32_t*>(f->r9) = sum;
    f->rax = got;
}

void x_pc_to_file_header(frame* f, void*) {
    const uint64_t b = image_base_any(f->rcx);
    if (f->rdx) memcpy(reinterpret_cast<void*>(f->rdx), &b, 8);
    f->rax = b;
}

void x_add_function_table(frame* f, void*) {
    seh::init_blob();
    f->rax = seh::table_add(f->r8, reinterpret_cast<const rf_t*>(f->rcx), static_cast<uint32_t>(f->rdx), 0, false) ? 1 : 0;
}

void x_delete_function_table(frame* f, void*) {
    f->rax = seh::table_remove(reinterpret_cast<const void*>(f->rcx)) ? 1 : 0;
}

void x_install_function_table_callback(frame* f, void*) {
    const uint64_t* st = stack_args(f);
    f->rax = ((f->rcx & 3) == 3 && seh::table_add_callback(f->rcx, f->rdx, static_cast<uint32_t>(f->r8), f->r9, st[0])) ? 1 : 0;
}

void x_add_vectored_exception_handler(frame* f, void*) { f->rax = seh::add_vectored(false, f->rcx != 0, f->rdx); }
void x_remove_vectored_exception_handler(frame* f, void*) { f->rax = seh::remove_vectored(false, f->rcx) ? 1 : 0; }
void x_add_vectored_continue_handler(frame* f, void*) { f->rax = seh::add_vectored(true, f->rcx != 0, f->rdx); }
void x_remove_vectored_continue_handler(frame* f, void*) { f->rax = seh::remove_vectored(true, f->rcx) ? 1 : 0; }
void x_set_unhandled_exception_filter(frame* f, void*) { f->rax = seh::set_top_filter(f->rcx); }

void x_unhandled_exception_filter(frame* f, void*) {
    const auto* info = reinterpret_cast<const exception_pointers_view*>(f->rcx);
    f->rax = static_cast<uint32_t>(seh::unhandled_exception_filter(info ? info->rec : nullptr, info ? info->ctx : nullptr));
}

// Step-1 stand-ins for vcruntime140: the C++ language handlers decline everything.
std::atomic<uint32_t> g_fallback_logged{0};

void fallback_handler(frame* f, uint32_t bit, const char* name) {
    if (!(g_fallback_logged.fetch_or(bit) & bit))
        seh::log("%s stand-in called (packaged vcruntime not mapped): code 0x%08x frame 0x%llx -> ContinueSearch", name,
                 f->rcx ? reinterpret_cast<const rec_t*>(f->rcx)->code : 0, static_cast<unsigned long long>(f->rdx));
    f->rax = ExceptionContinueSearch;
}
void x_fallback_fh3(frame* f, void*) { fallback_handler(f, 1, "__CxxFrameHandler3"); }
void x_fallback_fh4(frame* f, void*) { fallback_handler(f, 2, "__CxxFrameHandler4"); }

// The language data of __try in C, as RVAs. target 0: a __finally, `handler` is its function. Otherwise `handler` is the filter, or 1 for
// __except (EXCEPTION_EXECUTE_HANDLER).
struct scope_record {
    uint32_t begin, end, handler, target;
};

// __C_specific_handler. Nothing of it needs the packaged vcruntime: this one is complete.
void x_c_specific_handler(frame* f, void*) {
    auto* rec = reinterpret_cast<rec_t*>(f->rcx);
    auto* raised = reinterpret_cast<ctx_t*>(f->r8);
    auto* d = reinterpret_cast<seh::dispatcher_context*>(f->r9);
    uint32_t count;
    memcpy(&count, d->handler_data, sizeof count);
    const auto* scopes = reinterpret_cast<const scope_record*>(static_cast<const uint8_t*>(d->handler_data) + sizeof count);
    const uint64_t pc = d->control_pc - d->image_base, target = d->target_ip - d->image_base;
    const auto covers = [](const scope_record& s, uint64_t at) { return at >= s.begin && at < s.end; };
    f->rax = seh::kDispContinueSearch;
    for (uint32_t i = d->scope_index; i < count; ++i) {
        const scope_record& s = scopes[i];
        if (!covers(s, pc)) continue;
        if (!(rec->flags & seh::kUnwindMask)) {
            if (!s.target) continue;
            int32_t answer = 1;
            if (s.handler != 1) {
                exception_pointers_view info{rec, raised};
                const uint64_t a[4] = {reinterpret_cast<uint64_t>(&info), d->establisher_frame, 0, 0};
                answer = static_cast<int32_t>(seh::call_guest_handler(d->image_base + s.handler, a, seh::kCallException, raised, d));
            }
            if (answer < 0) {
                f->rax = seh::kDispContinueExecution;
                return;
            }
            if (answer > 0) seh::unwind(d->establisher_frame, d->image_base + s.target, rec, rec->code, d->context_record, d->history_table, raised);
            continue;
        }
        if (rec->flags & seh::kTargetUnwind) {
            // The unwind ends in this function: a scope that the target lies in is not left.
            bool stays = s.target && target == s.target;
            for (uint32_t k = 0; k < count && !stays; ++k)
                stays = covers(scopes[k], target) && scopes[k].target == s.target && scopes[k].handler == s.handler;
            if (stays) return;
        }
        if (s.target) continue;
        d->scope_index = i + 1;  // an exception inside the __finally goes on behind it
        const uint64_t a[4] = {1, d->establisher_frame, 0, 0};
        seh::call_guest_handler(d->image_base + s.handler, a, seh::kCallUnwind, d->context_record, d);
    }
}

const gta6rt_seh_frame_export kFrameExports[] = {
    {"RtlCaptureContext", &x_capture_context, 0},
    {"RtlLookupFunctionEntry", &x_lookup_function_entry, 0},
    {"RtlVirtualUnwind", &x_virtual_unwind, 0},
    {"RtlUnwindEx", &x_unwind_ex, 0},
    {"RtlUnwind", &x_unwind, 0},
    {"RtlPcToFileHeader", &x_pc_to_file_header, 0},
    {"RtlAddFunctionTable", &x_add_function_table, 0},
    {"RtlDeleteFunctionTable", &x_delete_function_table, 0},
    {"RtlInstallFunctionTableCallback", &x_install_function_table_callback, 0},
    {"RtlRestoreContext", &x_restore_context, 0},
    {"RtlRaiseException", &x_rtl_raise_exception, 0},
    {"RtlCaptureStackBackTrace", &x_capture_stack_back_trace, 0},
    {"RaiseException", &x_raise_exception, 0},
    {"AddVectoredExceptionHandler", &x_add_vectored_exception_handler, 0},
    {"RemoveVectoredExceptionHandler", &x_remove_vectored_exception_handler, 0},
    {"AddVectoredContinueHandler", &x_add_vectored_continue_handler, 0},
    {"RemoveVectoredContinueHandler", &x_remove_vectored_continue_handler, 0},
    {"SetUnhandledExceptionFilter", &x_set_unhandled_exception_filter, 0},
    {"UnhandledExceptionFilter", &x_unhandled_exception_filter, 0},
    {"_CxxThrowException", &x_cxx_throw_exception, 1},
    {"__CxxFrameHandler3", &x_fallback_fh3, 1},
    {"__CxxFrameHandler4", &x_fallback_fh4, 1},
    {"__C_specific_handler", &x_c_specific_handler, 1},
};

}  // namespace

extern "C" uint32_t gta6rt_seh_frame_exports(const gta6rt_seh_frame_export** out) {
    if (out) *out = kFrameExports;
    return sizeof kFrameExports / sizeof kFrameExports[0];
}

#endif
