#import "PerformancePanel.h"

#import <QuartzCore/QuartzCore.h>

#include <gta6rt_hud/stats.h>
#include <mach/mach.h>
#include <mach/mach_time.h>

#include <algorithm>
#include <cmath>

#import "DeviceFacts.h"
#import "DeviceInfo.h"
#import "EngineBridge.h"
#include "PerfMeter.h"
#import "Settings.h"
#import "Theme.h"

using via::app::ns_of;

namespace {

struct Part {
    NSString* name;
    uint64_t bytes;
};

double cpu_seconds() {
    task_absolutetime_info_data_t info;
    mach_msg_type_number_t count = TASK_ABSOLUTETIME_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_ABSOLUTETIME_INFO, reinterpret_cast<task_info_t>(&info), &count) != KERN_SUCCESS) return 0;
    static const mach_timebase_info_data_t base = [] {
        mach_timebase_info_data_t b;
        mach_timebase_info(&b);
        return b;
    }();
    return static_cast<double>(info.total_user + info.total_system) * base.numer / base.denom / 1e9;
}

void phone_ticks(via::app::PerfReading& r) {
    host_cpu_load_info_data_t load;
    mach_msg_type_number_t count = HOST_CPU_LOAD_INFO_COUNT;
    const mach_port_t host = mach_host_self();
    if (host_statistics(host, HOST_CPU_LOAD_INFO, reinterpret_cast<host_info_t>(&load), &count) == KERN_SUCCESS) {
        for (const natural_t ticks : load.cpu_ticks) r.phone_all += ticks;
        r.phone_busy = r.phone_all - load.cpu_ticks[CPU_STATE_IDLE];
    }
    mach_port_deallocate(mach_task_self(), host);
}

double busiest_thread() {
    thread_act_array_t threads = nullptr;
    mach_msg_type_number_t n = 0;
    if (task_threads(mach_task_self(), &threads, &n) != KERN_SUCCESS) return -1;
    integer_t most = 0;
    for (mach_msg_type_number_t i = 0; i < n; ++i) {
        thread_basic_info_data_t info;
        mach_msg_type_number_t count = THREAD_BASIC_INFO_COUNT;
        if (thread_info(threads[i], THREAD_BASIC_INFO, reinterpret_cast<thread_info_t>(&info), &count) == KERN_SUCCESS) most = std::max(most, info.cpu_usage);
        mach_port_deallocate(mach_task_self(), threads[i]);
    }
    vm_deallocate(mach_task_self(), reinterpret_cast<vm_address_t>(threads), n * sizeof *threads);
    return static_cast<double>(most) / TH_USAGE_SCALE;
}

uint64_t footprint() {
    task_vm_info_data_t info;
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    return task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) == KERN_SUCCESS ? info.phys_footprint : 0;
}

NSString* gigabytes(uint64_t bytes) { return [NSString stringWithFormat:@"%.1f", static_cast<double>(bytes) / 1e9]; }
NSString* percent(double part) { return part < 0 ? @"–" : [NSString stringWithFormat:@"%.0f%%", part * 100]; }

}  // namespace

@implementation VIaPerformancePanel {
    via::app::PerfMeter _meter;
    via::app::PerfNumbers _now;
    uint64_t _seen;  // frames taken from the engine's list
    BOOL _full;
    NSTimer* _timer;
    std::vector<Part> _parts;
    uint64_t _gpuBytes, _memory, _memoryLeft, _pipelines;
    int _waiting;
    CGFloat _y;  // while drawing
}

- (instancetype)initWithFrame:(CGRect)frame {
    if ((self = [super initWithFrame:frame])) {
        self.userInteractionEnabled = NO;
        self.opaque = NO;
        self.backgroundColor = UIColor.clearColor;
        self.contentMode = UIViewContentModeRedraw;
        self.hidden = YES;
        self.accessibilityIdentifier = @"performance";
        [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(follow) name:VIaSettingsDidChange object:nil];
    }
    return self;
}

- (void)setShown:(BOOL)shown {
    _shown = shown;
    [self follow];
}

- (void)setAmongButtons:(BOOL)among {
    _amongButtons = among;
    [self setNeedsLayout];
}

- (void)follow {
    const std::string mode = [VIaSettings.shared valueOf:"hud"];
    const BOOL on = _shown && mode != "off";
    _full = mode == "full";
    if (on != (_timer != nil)) {
        [_timer invalidate];
        _timer = on ? [NSTimer timerWithTimeInterval:0.5 target:self selector:@selector(measure) userInfo:nil repeats:YES] : nil;
        if (on) [NSRunLoop.mainRunLoop addTimer:_timer forMode:NSRunLoopCommonModes];
    }
    self.hidden = !on;
    if (!on) return gta6rt_hud_set_active(0);
    _seen = __atomic_load_n(&gta6rt_hud_stats_block()->frame_intervals, __ATOMIC_RELAXED);
    [self measure];
}

- (void)willMoveToWindow:(UIWindow*)window {
    [super willMoveToWindow:window];
    if (!window) self.shown = NO;
}

- (void)measure {
    gta6rt_hud_stats* b = gta6rt_hud_stats_block();
    gta6rt_hud_set_active(1);  // the engine's own overlay is off and switches this off with it when it starts
    via::app::PerfReading r;
    r.at = CACurrentMediaTime();
    const uint64_t frames = __atomic_load_n(&b->frame_intervals, __ATOMIC_ACQUIRE);
    for (uint64_t i = std::max(_seen, frames > GTA6RT_HUD_FRAMES ? frames - GTA6RT_HUD_FRAMES : 0); i < frames; ++i)
        r.frames.push_back(static_cast<float>(__atomic_load_n(&b->frame_us[i % GTA6RT_HUD_FRAMES], __ATOMIC_RELAXED)) / 1000);
    _seen = frames;
    if (_full) {
        r.gpu_ns = __atomic_load_n(&b->gpu_ns, __ATOMIC_RELAXED);
        r.cpu_s = cpu_seconds();
        r.cores = static_cast<int>(VIaDeviceInfo.cpuCores);
        phone_ticks(r);
        r.thread = busiest_thread();
        _memory = footprint();
        _memoryLeft = VIaDeviceInfo.availableMemory;
        _pipelines = __atomic_load_n(&b->pipelines_built, __ATOMIC_RELAXED);
        _waiting = gta6rt_d3d12_metal_shaders_waiting ? gta6rt_d3d12_metal_shaders_waiting() : 0;
        uint64_t split[GTA6RT_METAL_MEMORY_PARTS] = {};
        _gpuBytes = gta6rt_d3d12_metal_memory_split ? gta6rt_d3d12_metal_memory_split(split) : 0;
        NSString* const names[GTA6RT_METAL_MEMORY_PARTS] = {@"Textures", @"Targets", @"Geometry", @"Tables", @"Copies", @"Other"};
        _parts.clear();
        for (int i = 0; i < GTA6RT_METAL_MEMORY_PARTS; ++i) _parts.push_back({names[i], split[i]});
        std::stable_sort(_parts.begin(), _parts.end(), [](const Part& x, const Part& y) { return x.bytes > y.bytes; });
    }
    _meter.add(r);
    _now = _meter.numbers();
    [self place];
    [self setNeedsDisplay];
}

- (void)layoutSubviews {
    [super layoutSubviews];
    [self place];
}

- (void)place {
    UIView* over = self.superview;
    if (!over) return;
    const CGFloat u = VIaTheme.unit;
    const UIEdgeInsets safe = over.safeAreaInsets;
    const CGSize size = _full ? CGSizeMake(184 * u, 356 * u) : CGSizeMake(104 * u, 25 * u);
    const BOOL right = [VIaSettings.shared valueOf:"hud_side"] == "right";
    const CGFloat side = std::max<CGFloat>(right ? safe.right : safe.left, 10) + 4;
    const CGFloat w = over.bounds.size.width, h = over.bounds.size.height;
    CGFloat x = right ? w - side - size.width : side, y = 10 * u, scale = 1;
    if (_full && _amongButtons) {
        y = 52 * u;  // under their upper row
        scale = std::min<CGFloat>(1, (h - y - 6 * u) / size.height);
        x = right ? w * 0.66 - size.width * scale : w * 0.305;
    }
    self.transform = CGAffineTransformMakeScale(scale, scale);
    self.bounds = CGRectMake(0, 0, size.width, size.height);
    self.center = CGPointMake(x + size.width * scale / 2, y + size.height * scale / 2);
}

// ---- drawing, in units of the theme

- (void)text:(NSString*)text at:(CGPoint)p font:(UIFont*)font color:(UIColor*)color right:(BOOL)right {
    NSDictionary* a = @{NSFontAttributeName : font, NSForegroundColorAttributeName : color};
    const CGFloat u = VIaTheme.unit;
    const CGFloat width = right ? [text sizeWithAttributes:a].width : 0;
    [text drawAtPoint:CGPointMake(p.x * u - width, p.y * u) withAttributes:a];
}

- (void)row:(NSString*)name value:(NSString*)value part:(double)part {
    const CGFloat u = VIaTheme.unit;
    const BOOL high = part >= 0.9;
    [self text:name at:CGPointMake(9, _y) font:[VIaTheme font:9.2 * u weight:UIFontWeightRegular] color:VIaTheme.textLight right:NO];
    if (part >= 0) {
        const CGRect line = CGRectMake(78 * u, (_y + 5) * u, 52 * u, 3 * u);
        [[UIColor colorWithWhite:1 alpha:0.16] setFill];
        [[UIBezierPath bezierPathWithRoundedRect:line cornerRadius:1.5 * u] fill];
        [(high ? VIaTheme.accentA : VIaTheme.textPrimary) setFill];
        [[UIBezierPath bezierPathWithRoundedRect:CGRectMake(line.origin.x, line.origin.y, std::max<CGFloat>(line.size.width * std::min(part, 1.0), 3 * u), line.size.height)
                                    cornerRadius:1.5 * u] fill];
    }
    [self text:value at:CGPointMake(175, _y) font:[VIaTheme font:9.2 * u weight:UIFontWeightSemibold] color:high ? VIaTheme.accentB : VIaTheme.textPrimary right:YES];
    _y += 13;
}

- (void)band:(CGFloat)height {
    const CGFloat u = VIaTheme.unit;
    [[UIColor colorWithWhite:1 alpha:0.06] setFill];
    UIRectFill(CGRectMake(0, _y * u, self.bounds.size.width, height * u));
}

- (void)graphIn:(CGRect)r {
    if (_now.graph.size() < 2) return;
    const float longest = *std::max_element(_now.graph.begin(), _now.graph.end());
    const CGFloat top = std::clamp<CGFloat>(longest * 1.1f, 20, std::max<CGFloat>(_now.ms * 3, 50));  // one long frame does not flatten the rest
    UIBezierPath* line = [UIBezierPath new];
    const CGFloat step = r.size.width / (via::app::PerfMeter::kGraph - 1);
    const CGFloat first = CGRectGetMaxX(r) - step * static_cast<CGFloat>(_now.graph.size() - 1);
    for (size_t i = 0; i < _now.graph.size(); ++i) {
        const CGPoint p = CGPointMake(first + step * static_cast<CGFloat>(i), CGRectGetMaxY(r) - r.size.height * std::min<CGFloat>(_now.graph[i] / top, 1));
        if (i) [line addLineToPoint:p];
        else [line moveToPoint:p];
    }
    UIBezierPath* under = [line copy];
    [under addLineToPoint:CGPointMake(CGRectGetMaxX(r), CGRectGetMaxY(r))];
    [under addLineToPoint:CGPointMake(first, CGRectGetMaxY(r))];
    [[VIaTheme.accentA colorWithAlphaComponent:0.28] setFill];
    [under fill];
    [VIaTheme.accentA setStroke];
    line.lineWidth = 1.3 * VIaTheme.unit;
    line.lineJoinStyle = kCGLineJoinRound;
    [line stroke];
}

- (void)drawRect:(CGRect)rect {
    const CGFloat u = VIaTheme.unit, wide = 175;
    UIBezierPath* shape = [UIBezierPath bezierPathWithRoundedRect:self.bounds cornerRadius:7 * u];
    [[VIaTheme.background colorWithAlphaComponent:0.84] setFill];
    [shape fill];
    [shape addClip];
    UIFont* const small = [VIaTheme font:8.6 * u weight:UIFontWeightRegular];
    UIFont* const strong = [VIaTheme font:9.4 * u weight:UIFontWeightSemibold];
    NSString* const fps = _now.fps > 0 ? [NSString stringWithFormat:_now.fps < 9.95 ? @"%.1f" : @"%.0f", _now.fps] : @"–";
    NSString* const ms = _now.fps > 0 ? [NSString stringWithFormat:@"%.1f ms", _now.ms] : @"–";
    if (!_full) {
        [self text:fps at:CGPointMake(8, 1.5) font:[VIaTheme display:14.5 * u] color:VIaTheme.textPrimary right:NO];
        [self text:@"FPS" at:CGPointMake(38, 7.5) font:small color:VIaTheme.textSecondary right:NO];
        [self text:ms at:CGPointMake(97, 7) font:strong color:VIaTheme.accentA right:YES];
        return;
    }

    [[VIaTheme accentA] setFill];
    [[UIBezierPath bezierPathWithRoundedRect:CGRectMake(9 * u, 9 * u, 12 * u, 12 * u) cornerRadius:3 * u] fill];
    [self text:@"VI" at:CGPointMake(11.4, 8.6) font:[VIaTheme display:8 * u] color:VIaTheme.ink right:NO];
    [self text:@"POCKET VI" at:CGPointMake(25, 6.2) font:[VIaTheme display:11.5 * u] color:VIaTheme.textPrimary right:NO];
    [self text:@"by osama" at:CGPointMake(wide, 9.5) font:small color:VIaTheme.textSecondary right:YES];
    UIFont* const large = [VIaTheme display:31 * u];
    [self text:fps at:CGPointMake(9, 19) font:large color:VIaTheme.textPrimary right:NO];
    const CGFloat after = 9 + [fps sizeWithAttributes:@{NSFontAttributeName : large}].width / u + 6;
    [self text:@"FPS" at:CGPointMake(after, 40) font:[VIaTheme display:11.5 * u] color:VIaTheme.textSecondary right:NO];

    int width = 0, height = 0;
    if (gta6rt_title_drawn_size) gta6rt_title_drawn_size(&width, &height);
    const CGSize shown = self.surface.drawableSize;
    NSString* const screen = [NSString stringWithFormat:@"%.0f×%.0f", shown.width, shown.height];
    [self text:width > 0 ? [NSString stringWithFormat:@"%d×%d to %@", width, height, screen] : screen at:CGPointMake(9, 63) font:small color:VIaTheme.textLight right:NO];

    _y = 78;
    [self band:55];
    [self text:@"Frame time" at:CGPointMake(9, 82) font:small color:VIaTheme.textLight right:NO];
    [self text:ms at:CGPointMake(wide, 81.5) font:strong color:VIaTheme.textPrimary right:YES];
    [self graphIn:CGRectMake(9 * u, 97 * u, (wide - 9) * u, 32 * u)];

    const auto lows = [&](NSString* name, double value, NSString* format, CGFloat x) {
        [self text:name at:CGPointMake(x, 138) font:[VIaTheme font:8 * u weight:UIFontWeightRegular] color:VIaTheme.textSecondary right:NO];
        [self text:value > 0 ? [NSString stringWithFormat:format, value] : @"–" at:CGPointMake(x, 148) font:[VIaTheme font:10.4 * u weight:UIFontWeightBold] color:VIaTheme.textPrimary right:NO];
    };
    lows(@"1% low", _now.low1, @"%.0f", 9);
    lows(@"0.1% low", _now.low01, @"%.0f", 50);
    lows(@"Longest, last minute", _now.longest_ms, @"%.1f ms", 97);

    _y = 165;
    [self band:28];
    const auto [limit, about] = via::app::limit_words([VIaSettings.shared valueOf:"fps"], [VIaSettings.shared valueOf:"boost"] == "on");
    [self text:ns_of(limit) at:CGPointMake(9, 167) font:[VIaTheme font:9.8 * u weight:UIFontWeightBold] color:VIaTheme.textPrimary right:NO];
    [self text:ns_of(about) at:CGPointMake(9, 179.5) font:[VIaTheme font:8.2 * u weight:UIFontWeightRegular] color:VIaTheme.textSecondary right:NO];

    _y = 197;
    [self row:@"GPU" value:percent(_now.gpu) part:_now.gpu];
    [self row:@"CPU" value:percent(_now.cpu) part:_now.cpu];
    [self row:@"Whole iPhone" value:percent(_now.phone) part:_now.phone];
    [self row:@"Busiest thread" value:percent(_now.thread) part:_now.thread];
    const uint64_t limitBytes = _memory + _memoryLeft;
    [self row:@"Memory" value:[NSString stringWithFormat:_memoryLeft ? @"%@ of %@" : @"%@ GB", gigabytes(_memory), gigabytes(limitBytes)]
         part:_memoryLeft ? static_cast<double>(_memory) / static_cast<double>(limitBytes) : -1];

    _y += 4;
    [self text:@"Graphics memory" at:CGPointMake(9, _y) font:[VIaTheme font:9.2 * u weight:UIFontWeightRegular] color:VIaTheme.textLight right:NO];
    [self text:_gpuBytes ? [NSString stringWithFormat:@"%@ GB", gigabytes(_gpuBytes)] : @"–" at:CGPointMake(wide, _y) font:strong color:VIaTheme.textPrimary right:YES];
    _y += 14;
    const CGRect bar = CGRectMake(9 * u, _y * u, (wide - 9) * u, 5 * u);
    [[UIColor colorWithWhite:1 alpha:0.16] setFill];
    UIRectFill(bar);
    CGFloat x = bar.origin.x;
    for (size_t i = 0; i < _parts.size(); ++i) {
        UIColor* color = [VIaTheme.textPrimary colorWithAlphaComponent:1 - 0.15 * static_cast<CGFloat>(i)];
        [color setFill];
        if (_gpuBytes) {
            const CGFloat w = bar.size.width * static_cast<CGFloat>(static_cast<double>(_parts[i].bytes) / static_cast<double>(_gpuBytes));
            UIRectFill(CGRectMake(x, bar.origin.y, std::max<CGFloat>(w - 0.7, 0), bar.size.height));
            x += w;
        }
        const CGFloat left = i % 2 ? 97 : 9, top = _y + 9 + 11 * static_cast<CGFloat>(i / 2);
        UIRectFill(CGRectMake(left * u, (top + 3) * u, 5 * u, 5 * u));
        [self text:_parts[i].name at:CGPointMake(left + 9, top) font:small color:VIaTheme.textLight right:NO];
        [self text:_gpuBytes ? gigabytes(_parts[i].bytes) : @"–" at:CGPointMake(i % 2 ? wide : 87, top) font:[VIaTheme font:8.6 * u weight:UIFontWeightSemibold] color:VIaTheme.textPrimary right:YES];
    }
    _y += 46;
    NSString* const ready = [ns_of(via::app::with_commas(_pipelines)) stringByAppendingString:@" ready"];
    [self row:@"Shaders" value:_waiting ? [NSString stringWithFormat:@"%d being made", _waiting] : _pipelines ? ready : @"–" part:-1];
    [self row:@"Heat" value:[VIaDeviceInfo lowPowerMode] ? [VIaDeviceInfo.thermalStateName stringByAppendingString:@", low power"] : VIaDeviceInfo.thermalStateName part:-1];
}

@end
