#include "PerfReader.h"

#import <QuartzCore/QuartzCore.h>

#include <gta6rt_hud/stats.h>
#include <mach/mach.h>
#include <mach/mach_time.h>

#include <algorithm>

#import "DeviceInfo.h"

namespace via::app {

static_assert(static_cast<int>(BetweenState::none) == GTA6RT_HUD_BETWEEN_NONE && static_cast<int>(BetweenState::metalfx) == GTA6RT_HUD_BETWEEN_METALFX &&
              static_cast<int>(BetweenState::light) == GTA6RT_HUD_BETWEEN_LIGHT && static_cast<int>(BetweenState::slow) == GTA6RT_HUD_BETWEEN_SLOW &&
              static_cast<int>(BetweenState::hot) == GTA6RT_HUD_BETWEEN_HOT);

namespace {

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

void phone_ticks(PerfReading& r) {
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

uint64_t frames_shown() { return __atomic_load_n(&gta6rt_hud_stats_block()->frame_intervals, __ATOMIC_ACQUIRE); }

}  // namespace

PerfReader::PerfReader() : seen_(frames_shown()) {}

PerfReading PerfReader::read(bool everything) {
    const gta6rt_hud_stats* b = gta6rt_hud_stats_block();
    gta6rt_hud_set_active(1);  // the engine's own overlay is off and switches this off with it when it starts
    PerfReading r;
    r.at = CACurrentMediaTime();
    const uint64_t frames = frames_shown();
    for (uint64_t i = std::max(seen_, frames > GTA6RT_HUD_FRAMES ? frames - GTA6RT_HUD_FRAMES : 0); i < frames; ++i)
        r.frames.push_back(static_cast<float>(__atomic_load_n(&b->frame_us[i % GTA6RT_HUD_FRAMES], __ATOMIC_RELAXED)) / 1000);
    seen_ = frames;
    r.made = __atomic_load_n(&b->made_pictures, __ATOMIC_RELAXED);
    if (!everything) return r;
    r.gpu_ns = __atomic_load_n(&b->gpu_ns, __ATOMIC_RELAXED);
    r.cpu_s = cpu_seconds();
    r.cores = static_cast<int>(VIaDeviceInfo.cpuCores);
    phone_ticks(r);
    r.thread = busiest_thread();
    r.screen_ns = __atomic_load_n(&b->screen_ns_sum, __ATOMIC_RELAXED);
    r.screen_samples = __atomic_load_n(&b->screen_samples, __ATOMIC_RELAXED);
    r.between = static_cast<int>(__atomic_load_n(&b->between_state, __ATOMIC_RELAXED));
    return r;
}

std::uint64_t app_footprint() {
    task_vm_info_data_t info;
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    return task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) == KERN_SUCCESS ? info.phys_footprint : 0;
}

}  // namespace via::app
