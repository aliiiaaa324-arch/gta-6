// Performance overlay on iOS: the same public API as hud.mm (gta6rt_hud/hud.h), drawn as a click-through UILabel in the
// render view instead of a child NSPanel. The sampling (stats block + task memory) and the text (hud_model.cpp) are the
// ones the macOS overlay uses; what differs is the window system:
//   - gta6rt_hud_attach takes the render UIView* (the argument is called ns_window for the macOS build);
//   - there is no window title, so GTA6RT_HUD_TITLE shows the minimal overlay;
//   - there is no hardware keyboard shortcut by default: gta6rt_hud_handle_key still honours F1/F2 for a GameController
//     keyboard, and the host can call gta6rt_hud_set_mode from a touch gesture.
// Every call may come from any thread; the UIKit work runs on the main thread.
#import <QuartzCore/QuartzCore.h>
#import <UIKit/UIKit.h>

#include <mach/mach.h>
#include <sys/sysctl.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

#include "gta6rt_hud/hud.h"
#include "hud_model.h"

using gta6rt::hud::Colour;
using gta6rt::hud::FormatOptions;
using gta6rt::hud::Line;
using gta6rt::hud::Metrics;
using gta6rt::hud::Raw;
using gta6rt::hud::Sampler;

namespace {

constexpr double kDefaultRate = 4.0;
constexpr double kDefaultBudgetMs = 33.4;
constexpr CGFloat kFontSize = 10.0;
constexpr CGFloat kPadX = 6.0, kPadY = 3.0, kMargin = 6.0;

std::atomic<int> g_mode{GTA6RT_HUD_OFF};
std::atomic<int> g_last_mode{GTA6RT_HUD_MIN};
std::atomic<double> g_rate{kDefaultRate};
std::atomic<double> g_budget{kDefaultBudgetMs};
std::atomic<int> g_pressure{0};
std::atomic<int> g_disabled{0};
std::atomic<bool> g_atexit{false};
std::atomic<uint64_t (*)(void*)> g_import_fn{nullptr};
std::atomic<void*> g_import_ctx{nullptr};

std::atomic<uint64_t> c_ticks{0}, c_tick_ns{0}, c_tick_max{0}, c_overlay_updates{0}, c_interval_ns{0}, c_interval_max{0},
    c_interval_n{0}, c_last_tick{0};
std::atomic<int> g_attached{0}, g_visible{0}, g_timer{0};
std::mutex g_line_mutex;
char g_line[160];

struct Ui {
    __weak UIView* parent = nil;
    UILabel* label = nil;
    NSTimer* timer = nil;
    dispatch_source_t pressure = nil;
    double timer_rate = 0;
    Sampler sampler;
};

Ui* ui() {
    static Ui* instance = new Ui;
    return instance;
}

uint64_t now_ns() { return gta6rt_hud_now_ns(); }

void log_line(const char* text) { std::fprintf(stderr, "[rt] hud: %s\n", text); }

void raise_max(std::atomic<uint64_t>& a, uint64_t v) {
    uint64_t seen = a.load(std::memory_order_relaxed);
    while (v > seen && !a.compare_exchange_weak(seen, v, std::memory_order_relaxed)) {
    }
}

void on_main(void (^block)(void)) {
    if ([NSThread isMainThread]) block();
    else dispatch_async(dispatch_get_main_queue(), block);
}

uint64_t physical_ram() {
    static const uint64_t ram = [] {
        uint64_t v = 0;
        size_t size = sizeof v;
        if (sysctlbyname("hw.memsize", &v, &size, nullptr, 0) != 0) return uint64_t(0);
        return v;
    }();
    return ram;
}

void read_system(Raw& r) {
    task_vm_info_data_t info;
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) == KERN_SUCCESS) {
        r.footprint = info.phys_footprint;
        r.compressed = info.compressed;
        r.resident = info.resident_size;
    }
    r.ram = physical_ram();
    r.pressure = g_pressure.load(std::memory_order_relaxed);
}

// The same field-by-field read of the stats block as hud.mm's read_raw (kept in step with it by hand).
Raw read_raw() {
    gta6rt_hud_stats* b = gta6rt_hud_stats_block();
    Raw r;
    r.t_s = double(now_ns()) * 1e-9;
    r.have = __atomic_load_n(&b->have, __ATOMIC_RELAXED);
    r.presents = __atomic_load_n(&b->presents, __ATOMIC_RELAXED);
    r.frame_intervals = __atomic_load_n(&b->frame_intervals, __ATOMIC_RELAXED);
    r.frame_ns_sum = __atomic_load_n(&b->frame_ns_sum, __ATOMIC_RELAXED);
    r.frame_ns_max = __atomic_exchange_n(&b->frame_ns_max, 0, __ATOMIC_RELAXED);
    r.draws = __atomic_load_n(&b->draws, __ATOMIC_RELAXED);
    r.dispatches = __atomic_load_n(&b->dispatches, __ATOMIC_RELAXED);
    r.submissions = __atomic_load_n(&b->submissions, __ATOMIC_RELAXED);
    r.exec_cpu_ns = __atomic_load_n(&b->exec_cpu_ns, __ATOMIC_RELAXED);
    r.gpu_ns = __atomic_load_n(&b->gpu_ns, __ATOMIC_RELAXED);
    r.gpu_samples = __atomic_load_n(&b->gpu_samples, __ATOMIC_RELAXED);
    r.latency_ns_sum = __atomic_load_n(&b->latency_ns_sum, __ATOMIC_RELAXED);
    r.latency_samples = __atomic_load_n(&b->latency_samples, __ATOMIC_RELAXED);
    r.latency_ns_max = __atomic_load_n(&b->latency_ns_max, __ATOMIC_RELAXED);
    r.pipelines_built = __atomic_load_n(&b->pipelines_built, __ATOMIC_RELAXED);
    r.pipelines_pending = __atomic_load_n(&b->pipelines_pending, __ATOMIC_RELAXED);
    r.cache_hits = __atomic_load_n(&b->pipeline_cache_hits, __ATOMIC_RELAXED);
    r.pso_failures = __atomic_load_n(&b->pso_failures, __ATOMIC_RELAXED);
    r.textures_waiting = __atomic_load_n(&b->textures_waiting, __ATOMIC_RELAXED);
    const uint64_t last_present = __atomic_load_n(&b->last_present_ns, __ATOMIC_RELAXED);
    const uint64_t now = now_ns();
    r.since_present_s = last_present && now > last_present ? double(now - last_present) * 1e-9 : 0.0;
    r.imports = __atomic_load_n(&b->guest_imports, __ATOMIC_RELAXED);
    r.imports_valid = (r.have & GTA6RT_HUD_HAVE_IMPORTS) != 0;
    if (auto fn = g_import_fn.load(std::memory_order_acquire)) {
        r.imports = fn(g_import_ctx.load(std::memory_order_relaxed));
        r.imports_valid = true;
    }
    char text[GTA6RT_HUD_STRING_LEN];
    if (gta6rt_hud_get_string(&b->state, text)) r.state = text;
    if (gta6rt_hud_get_string(&b->driver, text)) r.driver = text;
    if (gta6rt_hud_get_string(&b->profile, text)) r.profile = text;
    r.have_memory = (r.have & GTA6RT_HUD_HAVE_MEMORY) != 0;
    r.budget = __atomic_load_n(&b->mem_budget, __ATOMIC_RELAXED);
    r.gpu_bytes = __atomic_load_n(&b->gpu_bytes, __ATOMIC_RELAXED);
    r.gpu_limit = __atomic_load_n(&b->gpu_limit, __ATOMIC_RELAXED);
    r.governor_level = __atomic_load_n(&b->governor_level, __ATOMIC_RELAXED);
    r.mem_warning = __atomic_load_n(&b->mem_warning, __ATOMIC_RELAXED);
    if (gta6rt_hud_get_string(&b->mem_note, text)) r.mem_note = text;
    read_system(r);
    return r;
}

UIFont* hud_font() { return [UIFont monospacedSystemFontOfSize:kFontSize weight:UIFontWeightMedium]; }

UIColor* colour_for(Colour c) {
    switch (c) {
        case Colour::amber: return [UIColor colorWithRed:1.0 green:0.78 blue:0.2 alpha:1.0];
        case Colour::red: return [UIColor colorWithRed:1.0 green:0.35 blue:0.3 alpha:1.0];
        default: return [UIColor colorWithWhite:1.0 alpha:0.95];
    }
}

NSAttributedString* build_text(const std::vector<Line>& lines) {
    NSDictionary* base = @{NSFontAttributeName : hud_font(), NSForegroundColorAttributeName : colour_for(Colour::normal)};
    NSMutableAttributedString* out = [NSMutableAttributedString new];
    NSUInteger offset = 0;
    for (size_t i = 0; i < lines.size(); ++i) {
        std::string text = lines[i].text;
        if (i + 1 < lines.size()) text += "\n";
        NSString* s = [NSString stringWithUTF8String:text.c_str()] ?: @"";
        [out appendAttributedString:[[NSAttributedString alloc] initWithString:s attributes:base]];
        for (const auto& span : lines[i].spans) {
            if (offset + span.begin + span.length > out.length) continue;
            [out addAttribute:NSForegroundColorAttributeName
                        value:colour_for(span.colour)
                        range:NSMakeRange(offset + span.begin, span.length)];
        }
        offset += s.length;
    }
    return out;
}

void create_label(Ui* u) {
    UIView* parent = u->parent;
    if (!parent || u->label) return;
    UILabel* l = [[UILabel alloc] initWithFrame:CGRectMake(0, 0, 200, 20)];
    l.numberOfLines = 0;
    l.lineBreakMode = NSLineBreakByClipping;
    l.userInteractionEnabled = NO;  // click-through: touches reach the game's controls
    l.backgroundColor = [UIColor colorWithWhite:0.0 alpha:0.42];
    l.layer.cornerRadius = 4.0;
    l.layer.masksToBounds = YES;
    [parent addSubview:l];
    u->label = l;
}

void destroy_label(Ui* u) {
    [u->label removeFromSuperview];
    u->label = nil;
    g_visible.store(0);
}

void update_label(Ui* u, const std::vector<Line>& lines) {
    UIView* parent = u->parent;
    if (!parent || !u->label) return;
    u->label.attributedText = build_text(lines);
    CGSize size = [u->label sizeThatFits:CGSizeMake(CGFLOAT_MAX, CGFLOAT_MAX)];
    const UIEdgeInsets safe = parent.safeAreaInsets;
    const CGFloat maxw = std::max<CGFloat>(40.0, parent.bounds.size.width - safe.left - safe.right - 2 * kMargin);
    size.width = std::min<CGFloat>(std::ceil(size.width) + 2 * kPadX, maxw);
    size.height = std::ceil(size.height) + 2 * kPadY;
    u->label.frame = CGRectMake(safe.left + kMargin, safe.top + kMargin, size.width, size.height);
    [parent bringSubviewToFront:u->label];
    g_visible.store(1);
    c_overlay_updates.fetch_add(1, std::memory_order_relaxed);
}

void tick();

void stop_timer(Ui* u) {
    [u->timer invalidate];
    u->timer = nil;
    u->timer_rate = 0;
    g_timer.store(0);
}

// Runs on the main thread: makes the label and the timer match the mode, the rate and the attached view.
void apply() {
    Ui* u = ui();
    const int mode = g_mode.load();
    const bool want = mode != GTA6RT_HUD_OFF && !g_disabled.load() && u->parent != nil;
    if (!want) {
        stop_timer(u);
        destroy_label(u);
        u->sampler.reset();
        return;
    }
    create_label(u);
    const double rate = g_rate.load();
    if (!u->timer || u->timer_rate != rate) {
        stop_timer(u);
        u->timer = [NSTimer timerWithTimeInterval:1.0 / rate repeats:YES block:^(NSTimer*) { tick(); }];
        [NSRunLoop.mainRunLoop addTimer:u->timer forMode:NSRunLoopCommonModes];
        u->timer_rate = rate;
        g_timer.store(1);
    }
    tick();
}

void tick() {
    Ui* u = ui();
    if (!u->label) return;
    const uint64_t t0 = now_ns();
    @try {
        const Raw raw = read_raw();
        const Metrics m = u->sampler.update(raw);
        FormatOptions opt;
        // iOS has no window title: the title mode shows the minimal overlay.
        opt.mode = g_mode.load() == GTA6RT_HUD_TITLE ? GTA6RT_HUD_MIN : static_cast<gta6rt_hud_mode>(g_mode.load());
        opt.budget_ms = g_budget.load();
        const std::vector<Line> lines = gta6rt::hud::format_lines(m, opt);
        update_label(u, lines);
        std::lock_guard lock(g_line_mutex);
        std::snprintf(g_line, sizeof g_line, "%s", lines.empty() ? "" : lines[0].text.c_str());
    } @catch (NSException* e) {
        log_line(e.reason.UTF8String ? e.reason.UTF8String : "exception");
        g_disabled.store(1);
        gta6rt_hud_set_active(0);
        stop_timer(u);
        destroy_label(u);
    }
    const uint64_t d = now_ns() - t0;
    const uint64_t last = c_last_tick.exchange(t0, std::memory_order_relaxed);
    if (last && t0 > last && t0 - last < 5000000000ull) {
        c_interval_ns.fetch_add(t0 - last, std::memory_order_relaxed);
        c_interval_n.fetch_add(1, std::memory_order_relaxed);
        raise_max(c_interval_max, t0 - last);
    }
    c_ticks.fetch_add(1, std::memory_order_relaxed);
    c_tick_ns.fetch_add(d, std::memory_order_relaxed);
    raise_max(c_tick_max, d);
}

void start_pressure_source() {
    on_main(^{
        Ui* u = ui();
        if (u->pressure) return;
        dispatch_source_t src = dispatch_source_create(
            DISPATCH_SOURCE_TYPE_MEMORYPRESSURE, 0,
            DISPATCH_MEMORYPRESSURE_WARN | DISPATCH_MEMORYPRESSURE_CRITICAL | DISPATCH_MEMORYPRESSURE_NORMAL,
            dispatch_get_main_queue());
        if (!src) return;
        dispatch_source_set_event_handler(src, ^{
            const unsigned long d = dispatch_source_get_data(src);
            if (d & DISPATCH_MEMORYPRESSURE_CRITICAL) g_pressure.store(2);
            else if (d & DISPATCH_MEMORYPRESSURE_WARN) g_pressure.store(1);
            else if (d & DISPATCH_MEMORYPRESSURE_NORMAL) g_pressure.store(0);
        });
        dispatch_resume(src);
        u->pressure = src;
    });
}

void teardown() {
    Ui* u = ui();
    stop_timer(u);
    destroy_label(u);
    u->parent = nil;
    g_attached.store(0);
    if (u->pressure) {
        dispatch_source_cancel(u->pressure);
        u->pressure = nil;
    }
    g_pressure.store(0);
}

void atexit_teardown() {
    g_mode.store(GTA6RT_HUD_OFF);
    gta6rt_hud_set_active(0);
    if ([NSThread isMainThread]) teardown();
}

void ensure_atexit() {
    if (!g_atexit.exchange(true)) std::atexit(atexit_teardown);
}

double clamp_rate(double hz) {
    if (!(hz > 0) || !std::isfinite(hz)) return kDefaultRate;
    return hz < 0.5 ? 0.5 : hz > 30.0 ? 30.0 : hz;
}

double env_double(const char* name, double fallback) {
    const char* v = std::getenv(name);
    if (!v || !*v) return fallback;
    char* end = nullptr;
    const double d = std::strtod(v, &end);
    if (end == v || *end || !(d > 0)) {
        char buf[160];
        std::snprintf(buf, sizeof buf, "%s=%s is not a positive number; ignored", name, v);
        log_line(buf);
        return fallback;
    }
    return d;
}

void set_mode_internal(gta6rt_hud_mode mode) {
    g_mode.store(mode);
    if (mode != GTA6RT_HUD_OFF) g_last_mode.store(mode);
    gta6rt_hud_set_active(mode != GTA6RT_HUD_OFF && !g_disabled.load());
    on_main(^{ apply(); });
}

}  // namespace

extern "C" {

int gta6rt_hud_parse_mode(const char* text, gta6rt_hud_mode* out) {
    if (!text || !out) return 0;
    std::string s(text);
    for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    if (s == "off" || s == "0" || s == "none" || s.empty()) *out = GTA6RT_HUD_OFF;
    else if (s == "min" || s == "minimal" || s == "on" || s == "1") *out = GTA6RT_HUD_MIN;
    else if (s == "full" || s == "2") *out = GTA6RT_HUD_FULL;
    else if (s == "title") *out = GTA6RT_HUD_TITLE;
    else return 0;
    return 1;
}

const char* gta6rt_hud_mode_name(gta6rt_hud_mode mode) {
    switch (mode) {
        case GTA6RT_HUD_OFF: return "off";
        case GTA6RT_HUD_MIN: return "min";
        case GTA6RT_HUD_FULL: return "full";
        case GTA6RT_HUD_TITLE: return "title";
    }
    return "off";
}

void gta6rt_hud_init(const gta6rt_hud_config* config) {
    ensure_atexit();
    g_rate.store(clamp_rate(config && config->rate_hz > 0 ? config->rate_hz : env_double("GTA6RT_HUD_RATE", kDefaultRate)));
    g_budget.store(config && config->budget_ms > 0 ? config->budget_ms : env_double("GTA6RT_HUD_BUDGET_MS", kDefaultBudgetMs));
    g_disabled.store(0);
    set_mode_internal(config ? config->mode : GTA6RT_HUD_OFF);
    start_pressure_source();
}

void gta6rt_hud_init_from_env(void) {
    gta6rt_hud_config config{};
    const char* v = std::getenv("GTA6RT_HUD");
    if (v && *v) {
        if (!gta6rt_hud_parse_mode(v, &config.mode)) {
            char buf[160];
            std::snprintf(buf, sizeof buf, "GTA6RT_HUD=%s is not off|min|full|title; overlay stays off", v);
            log_line(buf);
            config.mode = GTA6RT_HUD_OFF;
        }
    }
    gta6rt_hud_init(&config);
}

// `view` is the render UIView* on iOS (the parameter keeps the macOS name).
int gta6rt_hud_attach(void* view) {
    if (!view) {
        if (g_mode.load() != GTA6RT_HUD_OFF) log_line("no view to attach to (layer-only or hidden window)");
        return 0;
    }
    UIView* v = (__bridge UIView*)view;
    on_main(^{
        Ui* u = ui();
        if (![v isKindOfClass:UIView.class]) {
            log_line("not a UIView");
            return;
        }
        if (u->parent == v) return;
        if (u->parent) {
            stop_timer(u);
            destroy_label(u);
        }
        u->parent = v;
        g_disabled.store(0);
        g_attached.store(1);
        gta6rt_hud_set_active(g_mode.load() != GTA6RT_HUD_OFF);
        apply();
    });
    return 1;
}

void gta6rt_hud_detach(void* view) {
    UIView* v = (__bridge UIView*)view;
    on_main(^{
        Ui* u = ui();
        if (u->parent == v || !u->parent) {
            stop_timer(u);
            destroy_label(u);
            u->parent = nil;
            g_attached.store(0);
        }
    });
}

void gta6rt_hud_set_mode(gta6rt_hud_mode mode) {
    if (mode < GTA6RT_HUD_OFF || mode > GTA6RT_HUD_TITLE) return;
    set_mode_internal(mode);
}

gta6rt_hud_mode gta6rt_hud_get_mode(void) { return static_cast<gta6rt_hud_mode>(g_mode.load()); }

void gta6rt_hud_set_rate(double hz) {
    g_rate.store(clamp_rate(hz));
    on_main(^{ apply(); });
}

void gta6rt_hud_set_import_counter(uint64_t (*fn)(void*), void* ctx) {
    g_import_ctx.store(ctx);
    g_import_fn.store(fn, std::memory_order_release);
}

// F1 cycles off, min, full, title; F2 toggles off and the last mode shown (a GameController keyboard). Any modifier
// flag means the key is not the HUD's.
int gta6rt_hud_handle_key(unsigned short keycode, unsigned long flags, int is_repeat) {
    if (keycode != GTA6RT_HUD_KEY_F1 && keycode != GTA6RT_HUD_KEY_F2) return 0;
    if (flags != 0) return 0;
    if (is_repeat) return 1;
    const int mode = g_mode.load();
    if (keycode == GTA6RT_HUD_KEY_F1) {
        set_mode_internal(static_cast<gta6rt_hud_mode>((mode + 1) % 4));
    } else if (mode != GTA6RT_HUD_OFF) {
        set_mode_internal(GTA6RT_HUD_OFF);
    } else {
        set_mode_internal(static_cast<gta6rt_hud_mode>(g_last_mode.load()));
    }
    return 1;
}

void gta6rt_hud_get_info(gta6rt_hud_info* out) {
    if (!out) return;
    std::memset(out, 0, sizeof *out);
    out->mode = static_cast<gta6rt_hud_mode>(g_mode.load());
    out->attached = g_attached.load();
    out->overlay_visible = g_visible.load();
    out->timer_running = g_timer.load();
    out->disabled = g_disabled.load();
    out->rate_hz = g_rate.load();
    out->ticks = c_ticks.load();
    out->tick_ns_total = c_tick_ns.load();
    out->tick_ns_max = c_tick_max.load();
    out->overlay_updates = c_overlay_updates.load();
    out->tick_interval_ns_total = c_interval_ns.load();
    out->tick_interval_ns_max = c_interval_max.load();
    out->tick_interval_count = c_interval_n.load();
    out->memory_pressure = g_pressure.load();
    std::lock_guard lock(g_line_mutex);
    std::snprintf(out->line, sizeof out->line, "%s", g_line);
}

void gta6rt_hud_shutdown(void) {
    g_mode.store(GTA6RT_HUD_OFF);
    gta6rt_hud_set_active(0);
    on_main(^{ teardown(); });
}

void gta6rt_hud_test_set_pressure(int level) { g_pressure.store(level); }

void gta6rt_hud_test_reset_counters(void) {
    c_ticks = 0;
    c_tick_ns = 0;
    c_tick_max = 0;
    c_overlay_updates = 0;
    c_interval_ns = 0;
    c_interval_max = 0;
    c_interval_n = 0;
    c_last_tick = 0;
}

}  // extern "C"
