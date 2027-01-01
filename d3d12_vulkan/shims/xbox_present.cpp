#ifdef __APPLE__
#include <mach/mach.h>
#include <mach/task_policy.h>
extern "C" {
void* objc_getClass(const char*);
void* sel_registerName(const char*);
void objc_msgSend(void);
}
#endif
#include <atomic>
#include "xbox_present.h"

#include "d3d12_trace.h"
#include "d3d12_xs_device.h"

#include "../src/vulkan_present.h"

#include <gta6rt/os.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace rt::d3d12 {

namespace {

using leonida::FramePacer;
namespace hr = leonida::pacer_hr;

HRESULT from_pacer(std::int32_t value) { return HRESULT(value); }

// The fixed text of a log line is printed once per object.
void log_once(bool& done, const char* text) {
    if (done) return;
    done = true;
    std::fprintf(stderr, "[rt] present: %s\n", text);
}

}  // namespace

XboxPresentation::XboxPresentation(std::unique_ptr<WindowPresenter> presenter, leonida::FrameClock* clock,
                                   std::shared_ptr<leonida::FrameTokenSource> tokens, bool current_origin_poll)
    : presenter_(std::move(presenter)),
      own_clock_(clock ? nullptr : std::make_unique<leonida::SteadyFrameClock>()),
      clock_(clock ? *clock : *own_clock_),
      pacer_(clock_, std::move(tokens), current_origin_poll) {
    // A present waiting for a swapchain image gives up once SuspendX has been called.
    presenter_->set_abort([this] { return pacer_.suspended(); });
    // LEONIDA_SDR_EOTF=gamma22 (or 2.2, any case) decodes SDR with a pure power of 2.2 instead of piecewise sRGB; "srgb" or
    // unset keeps the default; anything else (also a value too long for the buffer, ERANGE) is logged once and ignored.
    char eotf[32] = {};
    std::size_t eotf_length = 0;
    const errno_t env = getenv_s(&eotf_length, eotf, "LEONIDA_SDR_EOTF");
    if (env == 0 && eotf_length > 1) {
        if (!_stricmp(eotf, "gamma22") || !_stricmp(eotf, "2.2")) sdr_eotf_ = leonida::PresentPlanes::SdrEotf::gamma22;
        else if (_stricmp(eotf, "srgb") != 0)
            std::fprintf(stderr, "[rt] present: LEONIDA_SDR_EOTF=%s is not srgb, gamma22 or 2.2: piecewise sRGB used\n", eotf);
    } else if (env == ERANGE) {
        std::fprintf(stderr, "[rt] present: LEONIDA_SDR_EOTF is too long to be srgb, gamma22 or 2.2: piecewise sRGB used\n");
    }
    // LEONIDA_PRESENT_UNCAP (any non-empty value other than "0") takes the frame-rate cap off: a WaitFrameEventX
    // hands a token out at once instead of at the next interval origin, and presents go unsynced (MAILBOX or
    // IMMEDIATE, not FIFO), so the frame rate is whatever the title renders. Registration and suspension still
    // apply, so the title keeps its call sequence.
    {
        char* value = nullptr;
        std::size_t length = 0;
        if (_dupenv_s(&value, &length, "LEONIDA_PRESENT_UNCAP") == 0 && value) {
            if (value[0] != '\0' && std::strcmp(value, "0") != 0) {
                pacer_.set_uncapped(true);
                std::fprintf(stderr, "[rt] present: LEONIDA_PRESENT_UNCAP is set: frame events return at once and "
                                     "presents do not wait for vblank\n");
            }
            std::free(value);
        }
    }
    // PORTBETA_TARGET_FPS ("30": a whole number from 15 to 240) is the frame rate limit chosen in the app. It is a floor on the pacer's
    // period: the title keeps asking for its own interval with SetFrameIntervalX, and the waits are released one per 33,333 us at most,
    // so the frame rate cannot go above it. It limits; it does not make a slow frame faster. "steady" holds the title at the highest rate
    // it keeps up with (steady_rate.h), above its own interval too.
    // Anything else is logged once and ignored (the title's interval is used as asked), and LEONIDA_PRESENT_UNCAP above still wins.
    {
        char* value = nullptr;
        std::size_t length = 0;
        if (_dupenv_s(&value, &length, "PORTBETA_TARGET_FPS") == 0 && value) {
            bool ignored = false;
            const bool steady = std::strcmp(value, "steady") == 0;
            const std::uint32_t period = steady ? 0 : leonida::apply_target_fps(pacer_, value, &ignored);
            if (steady && !pacer_.uncapped()) steady_ = true;
            if (period != 0)
                std::fprintf(stderr, "[rt] present: PORTBETA_TARGET_FPS=%s: the frame interval is never shorter than %u us\n", value,
                             static_cast<unsigned>(period));
            else if (ignored)
                std::fprintf(stderr, "[rt] present: PORTBETA_TARGET_FPS=%s is neither steady nor a whole number from 15 to 240: ignored\n", value);
            std::free(value);
        }
    }
    // GTA6RT_PRESENT_AHEAD=1 or 2 ("Button response" in the app): at most so many presented pictures wait for the GPU when the title
    // waits for its next one's turn, so that what is pressed is seen sooner (metal/include/gta6rt_metal/frames_ahead.h). Unset or 0: no limit.
    {
        char* value = nullptr;
        std::size_t length = 0;
        if (_dupenv_s(&value, &length, "GTA6RT_PRESENT_AHEAD") == 0 && value) {
            frames_ahead_at_start_ = std::clamp(std::atoi(value), 0, 3);
            if (frames_ahead_at_start_)
                std::fprintf(stderr, "[rt] present: the title waits while %d of its pictures are still to be drawn\n", frames_ahead_at_start_);
            std::free(value);
        }
    }
#ifdef __APPLE__
    if (const char* way = std::getenv("PROBE_WAIT")) {
        if (*way == 'a') {
            void* info = reinterpret_cast<void* (*)(void*, void*)>(objc_msgSend)(objc_getClass("NSProcessInfo"), sel_registerName("processInfo"));
            void* why = reinterpret_cast<void* (*)(void*, void*, const char*)>(objc_msgSend)(objc_getClass("NSString"), sel_registerName("stringWithUTF8String:"), "a game");
            void* held = reinterpret_cast<void* (*)(void*, void*, std::uint64_t, void*)>(objc_msgSend)(info, sel_registerName("beginActivityWithOptions:reason:"), 0x00FFFFFFull | 0xFF00000000ull, why);
            reinterpret_cast<void* (*)(void*, void*)>(objc_msgSend)(held, sel_registerName("retain"));
            std::fprintf(stderr, "[rt] probe wait: activity %p\n", reinterpret_cast<void*>(held));
        }
        if (*way == 'p') {
            task_qos_policy q = {LATENCY_QOS_TIER_0, THROUGHPUT_QOS_TIER_0};
            const kern_return_t k = task_policy_set(mach_task_self(), TASK_BASE_QOS_POLICY, reinterpret_cast<task_policy_t>(&q), TASK_QOS_POLICY_COUNT);
            std::fprintf(stderr, "[rt] probe wait: tier 0 for the program: %d\n", int(k));
        }
    }
#endif
    display_white_thread_ = std::thread([this] { display_white_worker(); });
}

XboxPresentation::~XboxPresentation() {
    if (presents_.load() > 0) log_pacing_summary();
    {
        std::lock_guard lock(worker_mutex_);
        worker_stop_ = true;
    }
    worker_wake_.notify_all();
    display_white_thread_.join();
    presenter_->set_abort(nullptr);
}

void XboxPresentation::log_pacing_summary() const {
    const leonida::FramePacingSummary s = pacer_.pacing_summary();
    std::fprintf(stderr,
                 "[rt] present: pacing summary frames=%llu samples=%llu target_us=%u mean_us=%.1f drift_us=%+.1f "
                 "p50_us=%llu p95_us=%llu p99_us=%llu latency_samples=%llu latency_p50_us=%llu "
                 "latency_p95_us=%llu latency_p99_us=%llu\n",
                 static_cast<unsigned long long>(s.frames),
                 static_cast<unsigned long long>(s.samples),
                 s.target_interval_us,
                 s.mean_us,
                 s.drift_us,
                 static_cast<unsigned long long>(s.p50_us),
                 static_cast<unsigned long long>(s.p95_us),
                 static_cast<unsigned long long>(s.p99_us),
                 static_cast<unsigned long long>(s.latency_samples),
                 static_cast<unsigned long long>(s.latency_p50_us),
                 static_cast<unsigned long long>(s.latency_p95_us),
                 static_cast<unsigned long long>(s.latency_p99_us));
}

// Windows' SDR white level costs a QueryDisplayConfig and two DisplayConfigGetDeviceInfo calls (measured in
// xbox_present_test, docs section 4.5): too much for the present path, which would hitch once a second and feed the pacer.
// So it is read here, about once a second while an HDR10 swapchain is in use, and PresentX reads the cached value.
void XboxPresentation::display_white_worker() {
    std::unique_lock lock(worker_mutex_);
    while (!worker_stop_) {
        if (white_wanted_.load()) {
            lock.unlock();
            const float nits = presenter_->display_sdr_white_nits();
            if (nits > 0.0f) display_white_ = nits;  // a failed query keeps the last good value
            lock.lock();
        }
        worker_wake_.wait_for(lock, std::chrono::seconds(1), [this] { return worker_stop_; });
    }
}

float XboxPresentation::effective_sdr_white_nits() {
    if (sdr_white_override_ > 0.0f) return sdr_white_override_;
    if (!presenter_->hdr_active()) return 203.0f;  // the Windows setting belongs to HDR mode
    if (!white_wanted_.exchange(true)) {  // first HDR10 present: have it read now
        std::lock_guard lock(worker_mutex_);
        worker_wake_.notify_all();
    }
    const float cached = display_white_;
    return cached > 0.0f ? cached : 203.0f;
}

HRESULT XboxPresentation::SetFrameIntervalX(IUnknown*, UINT interval_period_us, UINT latency, UINT flags) {
    return from_pacer(pacer_.set_frame_interval(interval_period_us, latency, flags));
}

HRESULT XboxPresentation::ScheduleFrameEventX(UINT event, UINT offset_us, UINT flags) {
    return from_pacer(pacer_.schedule_frame_event(event, offset_us, flags));
}

void XboxPresentation::follow_frame_limit() {
    const int fps = gta6rt_frame_limit();
    if (fps < 0 || followed_limit_.exchange(fps) == fps) return;
    const bool steady = fps == GTA6RT_FRAME_LIMIT_STEADY;
    steady_ = steady;
    pacer_.set_uncapped(fps == 0);
    pacer_.set_min_period_us(fps && !steady ? 1000000u / std::uint32_t(fps) : 0u);
    if (steady) std::fprintf(stderr, "[rt] present: a steady frame rate from now on\n");
    else if (fps) std::fprintf(stderr, "[rt] present: the frame rate limit is %d from now on\n", fps);
    else std::fprintf(stderr, "[rt] present: no frame rate limit from now on\n");
}

UINT XboxPresentation::refreshes_a_frame() const {
    const double refreshes = presenter_->display_refresh_hz() * pacer_.period_us() / 1e6;
    return UINT(std::max(1.0, refreshes + 0.1));
}

// The title waits for the flip before each present (and only asks for the origin), other titles for the origin before each frame, and a
// present waits when the display has not given a picture back: all are waits for the frame's turn.
static std::uint64_t probe_in_present_ = 0;
void XboxPresentation::keep_steady() {
    const std::uint64_t display = presenter_->display_wait_us(), waited = waited_us_.exchange(0) + display - std::exchange(display_wait_us_, display);
    const std::uint64_t now = clock_.now_us();
    const std::uint64_t interval = last_present_us_ ? now - last_present_us_ : 0;
    last_present_us_ = now;
    {
        static std::uint64_t n = 0, all = 0, turn = 0, disp = 0, in = 0, from = 0;
        ++n, all += interval, turn += waited, disp = display, in += probe_in_present_;
        if (now > from + 5000000) {
            static std::uint64_t disp0 = 0;
            std::fprintf(stderr, "[rt] probe pace: %llu frames, %.1f ms apart, %.1f waiting for the turn or the display (%.1f of it the display), %.1f inside the present call, refresh %.1f Hz, period %u\n",
                         (unsigned long long)n, all / 1e3 / n, turn / 1e3 / n, (disp - disp0) / 1e3 / n, in / 1e3 / n, presenter_->display_refresh_hz(), pacer_.period_us());
            disp0 = disp, n = all = turn = in = 0, from = now;
        }
    }
    if (interval && scene_load_.frame(interval, waited)) gta6rt_scene_step_set(scene_load_.step());
    static const bool old_way = std::getenv("PROBE_OLD_TURNS") != nullptr;
    if (const double hz = presenter_->display_refresh_hz(); hz >= 1 && !old_way) pacer_.set_refresh_us(std::uint32_t(1e6 / hz + 0.5));
    if (steady_) {
        steady_rate_.set_refresh(presenter_->display_refresh_hz());
        if (interval) steady_rate_.frame(interval, waited);
    }
    const std::uint32_t period = steady_ ? steady_rate_.period_us() : 0;
    if (period == steady_period_us_) return;
    pacer_.set_chosen_period_us(steady_period_us_ = period);
    if (period)
        std::fprintf(stderr, "[rt] present: steady at %.1f frames a second, each shown for %u refreshes of %.0f Hz\n", steady_rate_.rate(),
                     static_cast<unsigned>(steady_rate_.refreshes()), steady_rate_.refresh_hz());
}

HRESULT XboxPresentation::WaitFrameEventX(UINT event, DWORD timeout_ms, UINT flags, std::uint64_t* token) {
    follow_frame_limit();
    // Before the time below is taken: waiting for the GPU is its load, not time that the title could have used.
    if (event == xbox_frame_event_origin && timeout_ms != 0) {
        const int set = gta6rt_frames_ahead();
        if (const int most = set >= 0 ? set : frames_ahead_at_start_; most > 0)
            presenter_->wait_frames_below(std::uint32_t(most), std::uint32_t(std::min<DWORD>(timeout_ms, 100)));
    }
    const std::uint64_t called = clock_.now_us();
    const HRESULT result = from_pacer(pacer_.wait_frame_event(event, timeout_ms, flags, token));
    if (event != xbox_frame_event_vblank) waited_us_ += clock_.now_us() - called;
    if (event == xbox_frame_event_origin && SUCCEEDED(result) && token) presenter_->frame_started(*token);
    return result;
}

HRESULT XboxPresentation::GetFrameStatisticsX(std::uint64_t token, UINT type_mask, UINT* count,
                                              leonida::FrameStatistic* out) {
    return from_pacer(pacer_.get_frame_statistics(token, type_mask, count, out));
}

HRESULT XboxPresentation::PresentX(UINT plane_count, const XboxPresentPlaneParameters* planes,
                                   const XboxPresentParameters* params, ID3D12CommandQueue* queue) {
    // One trace line per present, whatever path the call takes out of present_x: the queue proxy's PresentX slot is
    // past the PC chain, so nothing else records it, and a frame loop's presents could not be counted from a trace.
    return d3d12_trace::result("XboxPresentation::PresentX", present_x(plane_count, planes, params, queue));
}

// LOCAL DIAGNOSTIC (LEONIDA_LOCAL_DIAGNOSTICS=1): which check refuses PresentX, with its HRESULT.
static HRESULT present_diag(int line, HRESULT hr) {
    static std::atomic<int> logged{0};
    if (FAILED(hr) && leonida::local_diagnostics() && logged.fetch_add(1) < 40)
        std::fprintf(stderr, "[rt] PresentX diag: refused at line %d hr 0x%08lx\n", line, static_cast<unsigned long>(hr));
    return hr;
}

HRESULT XboxPresentation::present_x(UINT plane_count, const XboxPresentPlaneParameters* planes,
                                    const XboxPresentParameters* params, ID3D12CommandQueue* queue) {
    std::lock_guard serialise(present_mutex_);
    struct OfQueue {
        WindowPresenter& presenter;
        OfQueue(WindowPresenter& p, ID3D12CommandQueue* q) : presenter(p) { presenter.set_queue(q); }
        ~OfQueue() { presenter.set_queue(nullptr); }
    } of_queue(*presenter_, queue);
    follow_frame_limit();
    if (leonida::local_diagnostics()) {
        static std::atomic<int> dumped{0};
        if (dumped.fetch_add(1) < 6) {
            std::fprintf(stderr, "[rt] PresentX diag: planes %u params %p suspended %d registered %d\n", plane_count,
                         static_cast<const void*>(params), int(pacer_.suspended()), int(pacer_.registered()));
            for (UINT i = 0; planes && i < plane_count && i < 2; ++i)
                std::fprintf(stderr, "[rt] PresentX diag:  plane %u token 0x%llx count %u res %p res0 %p\n", i,
                             static_cast<unsigned long long>(planes[i].Token), planes[i].ResourceCount,
                             static_cast<const void*>(planes[i].ppResources),
                             planes[i].ppResources ? static_cast<const void*>(planes[i].ppResources[0]) : nullptr);
        }
    }
    if (plane_count > 2 || (plane_count && !planes)) return present_diag(117, E_INVALIDARG);
    if (pacer_.suspended()) return present_diag(118, from_pacer(hr::invalid_state));
    // A zero, negative or NaN threshold never tears; an uncapped frame is never late for anything either.
    const float threshold = params ? params->ImmediateThresholdPercent : 0.0f;
    const bool wants_tear = threshold > 0.0f && !pacer_.uncapped();
    if (wants_tear && !presenter_->tear_supported())
        log_once(logged_threshold_,
                 "ImmediateThresholdPercent has no effect on this swapchain (tearing disabled by LEONIDA_PRESENT_NO_TEAR, "
                 "no VK_KHR/EXT_swapchain_maintenance1, or no IMMEDIATE/FIFO_RELAXED mode the surface can switch to): "
                 "a late frame waits for the next vblank");

    // Unpaced (no interval registered, or uncapped): do not hold the queue for vblanks. Paced: the frame before stays up for its whole
    // interval, so that one that is ready early does not cut it short (Metal; the Vulkan presenter only looks for a zero).
    const UINT sync_interval = pacer_.registered() && !pacer_.uncapped() ? refreshes_a_frame() : 0;

    if (plane_count == 0) {
        const HRESULT result = presenter_->present_blank(sync_interval);
        if (SUCCEEDED(result)) {
            pacer_.note_untokened_present();
            ++presents_;
        }
        return present_diag(__LINE__, result);
    }

    // All planes carry the token of one frame.
    const std::uint64_t token = planes[0].Token;
    for (UINT i = 0; i < plane_count; ++i) {
        const XboxPresentPlaneParameters& plane = planes[i];
        if (plane.Token != token || plane.ResourceCount == 0 || !plane.ppResources || !plane.ppResources[0])
            return present_diag(145, E_INVALIDARG);
        // Both paths read ppResources[0] only: a plane with several resources would silently lose the others and could show
        // the wrong frame, so it is refused (before anything is presented) until it is modelled. What the console does
        // with ResourceCount above 1 (views? stereo?) is unmeasured.
        if (plane.ResourceCount != 1) {
            log_once(logged_resource_count_, "PresentX plane with ResourceCount other than 1: not implemented, refused");
            return present_diag(__LINE__, DXGI_ERROR_UNSUPPORTED);
        }
    }
    // port/: the size of each plane, for the 4K-target question (r7 memory): logged for the first presents and when
    // a plane's size changes.
    {
        static std::atomic<std::uint64_t> last[2]{};
        for (UINT i = 0; i < plane_count && i < 2; ++i) {
            const D3D12_RESOURCE_DESC d = planes[i].ppResources[0]->GetDesc();
            const std::uint64_t key = (d.Width << 32) ^ (std::uint64_t(d.Height) << 8) ^ std::uint64_t(d.Format);
            if (last[i].exchange(key) == key) continue;
            const D3D12_RECT* r = planes[i].pSrcViewRects;
            std::fprintf(stderr, "[rt] present: plane %u is %llux%u DXGI %d, source rect %s%ld,%ld-%ld,%ld, placement %s\n",
                         i, static_cast<unsigned long long>(d.Width), d.Height, int(d.Format), r ? "" : "(none) ",
                         r ? long(r->left) : 0l, r ? long(r->top) : 0l, r ? long(r->right) : 0l,
                         r ? long(r->bottom) : 0l, planes[i].pDestPlacementBase ? "set" : "whole output");
        }
    }
    // Only a token that was never handed out is refused. Null, stale and repeated tokens are presented anyway (what the
    // console does with them is unmeasured, and a title that does it must not freeze); each kind is logged once.
    FramePacer::TokenIssue issue{};
    if (const std::int32_t checked = pacer_.check_present_token(token, &issue); checked != hr::ok)
        return present_diag(158, from_pacer(checked));
    switch (issue) {
    case FramePacer::TokenIssue::null_token:
        log_once(logged_null_token_, "PresentX with the null token: presented anyway (real behaviour unmeasured)");
        break;
    case FramePacer::TokenIssue::stale:
        log_once(logged_stale_token_, "PresentX with a token older than the last presented: presented anyway");
        break;
    case FramePacer::TokenIssue::repeated:
        log_once(logged_repeated_token_, "PresentX with the token of the last present again: presented anyway");
        break;
    case FramePacer::TokenIssue::none:
        break;
    }

    // What each plane asks for. Colour spaces other than HDR10 are composed as the SDR default (logged once).
    const auto is_hdr10 = [&](const XboxPresentPlaneParameters& p) {
        if (p.ColorSpace != xbox_color_space_g22_p709 && p.ColorSpace != xbox_color_space_g2084_p2020)
            log_once(logged_color_space_, "a present plane's DXGI colour space is neither G22/P709 nor G2084/P2020: composed as SDR G22/P709");
        return p.ColorSpace == xbox_color_space_g2084_p2020;
    };
    // The extra fields are unmeasured, so they are read defensively: a placement that is not a sane sub-rectangle of the output
    // (also NaN) counts as none, an unknown filter as the default, unknown flag bits are ignored, extended descriptors are
    // not read; each is logged once and the frame is shown anyway (a title must not freeze on a field we misread).
    const auto placement = [&](const XboxPresentPlaneParameters& p) -> const XboxViewRect* {
        const XboxViewRect* r = p.pDestPlacementBase;
        if (!r) return nullptr;
        if (!(r->left >= 0.0f && r->left < r->right && r->right <= 1.0f && r->top >= 0.0f && r->top < r->bottom &&
              r->bottom <= 1.0f)) {
            log_once(logged_extras_, "a present plane's pDestPlacementBase is not a sub-rectangle of 0..1: ignored (whole output)");
            return nullptr;
        }
        return (r->left == 0.0f && r->top == 0.0f && r->right == 1.0f && r->bottom == 1.0f) ? nullptr : r;
    };
    const auto filter_of = [&](const XboxPresentPlaneParameters& p) {
        if (p.ScaleFilter == xbox_scale_filter_point || p.ScaleFilter == xbox_scale_filter_linear) return p.ScaleFilter;
        if (p.ScaleFilter != xbox_scale_filter_default)
            log_once(logged_extras_, "a present plane's ScaleFilter is not a known value: default filter");
        return int(xbox_scale_filter_default);
    };
    for (UINT i = 0; i < plane_count; ++i)
        if (planes[i].ExtendedDescCount)
            log_once(logged_extras_, "a present plane has extended descriptors: ignored");
    const bool hdr0 = is_hdr10(planes[0]);
    // Plane 1 is composed over plane 0 only when flagged an overlay (hypothesis). Otherwise it is not shown, as before: in
    // the public HDR sample it is the GameDVR copy of the frame, and blending a plane we cannot tell apart from it risks
    // drawing the frame twice with an alpha that was never meant to be blended.
    // The retail title (GTA VI) presents two planes with Flags 0 on both: plane 0 is the scene, plane 1 is the target
    // its front end draws on (loading screen, prompts, UI), cleared to transparent every frame, and its own
    // UI-over-scene composite is skipped in that mode, so the display blends plane 1 over plane 0 (read from the
    // title's code: docs/re/notes/firstframe.md, F14). So a second plane is composed over the first whether or
    // not it carries the overlay flag. LEONIDA_PRESENT_PLANE1=0 shows plane 0 alone, as before.
    static const bool plane1_always = [] {
        wchar_t value[2]{};
        return !(GetEnvironmentVariableW(L"LEONIDA_PRESENT_PLANE1", value, 2) == 1 && value[0] == L'0');
    }();
    const bool overlay = plane_count == 2 && (plane1_always || (planes[1].Flags & xbox_plane_flag_overlay) != 0);
    if (plane_count == 2 && !overlay)
        log_once(logged_planes_, "PresentX with 2 planes and no overlay flag on plane 1: only plane 0 is shown (plane 1 is taken "
                                 "as the GameDVR copy of the frame)");
    else if (plane_count == 2)
        log_once(logged_planes_, "PresentX with 2 planes: plane 1 is blended over plane 0");
    const bool compose = hdr0 || placement(planes[0]) || filter_of(planes[0]) != xbox_scale_filter_default || overlay;

    if (compose) {
        // Every shown plane: a 2D texture, a source rectangle inside it, a placement inside the output.
        leonida::PresentPlanes composed;
        composed.count = overlay ? 2 : 1;
        composed.sdr_white_nits = effective_sdr_white_nits();
        composed.sdr_eotf = sdr_eotf_;
        composed.hdr_peak_nits = hdr_peak_nits_;
        for (UINT i = 0; i < composed.count; ++i) {
            const XboxPresentPlaneParameters& p = planes[i];
            ID3D12Resource* source = p.ppResources[0];
            const D3D12_RESOURCE_DESC source_desc = source->GetDesc();
            if (source_desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D) return present_diag(222, E_INVALIDARG);
            const D3D12_RECT* source_rect = p.pSrcViewRects;
            if (source_rect && (source_rect->left < 0 || source_rect->top < 0 || source_rect->left >= source_rect->right ||
                                source_rect->top >= source_rect->bottom || UINT64(source_rect->right) > source_desc.Width ||
                                UINT(source_rect->bottom) > source_desc.Height))
                return present_diag(227, E_INVALIDARG);
            const XboxViewRect* place = placement(p);
            leonida::PresentPlane& out = composed.plane[i];
            out.source = resource_id(source);
            if (source_rect) {
                out.source_rect = {source_rect->left, source_rect->top, source_rect->right, source_rect->bottom};
                out.has_source_rect = true;
            }
            if (place) {
                out.dest[0] = place->left;
                out.dest[1] = place->top;
                out.dest[2] = place->right;
                out.dest[3] = place->bottom;
            }
            out.point_filter = filter_of(p) == xbox_scale_filter_point;
            out.hdr10 = is_hdr10(p);
            out.straight_alpha = (p.Flags & xbox_plane_flag_straight_alpha) != 0;
        }
        bool tear = false;
        if (wants_tear && sync_interval > 0 && presenter_->tear_supported()) {
            const FramePacer::PresentTiming timing = pacer_.present_timing(token);
            tear = leonida::decide_present_sync(timing.late_us, timing.period_us, threshold) == leonida::PresentSync::immediate;
        }
        presenter_->presenting(token);
        const HRESULT result = presenter_->present_planes(composed, sync_interval, tear);
        if (FAILED(result)) return present_diag(251, pacer_.suspended() ? from_pacer(hr::invalid_state) : result);
        pacer_.commit_present_token(token, plane_count,
                                    tear && presenter_->last_present_tore() ? leonida::PresentSync::immediate
                                                                            : leonida::PresentSync::vblank);
        keep_steady();
        ++presents_;
        return S_OK;
    }

    const XboxPresentPlaneParameters& plane = planes[0];
    ID3D12Resource* resource = plane.ppResources[0];
    const D3D12_RESOURCE_DESC desc = resource->GetDesc();
    if (desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D) return present_diag(262, E_INVALIDARG);
    D3D12_HEAP_PROPERTIES heap{};
    D3D12_HEAP_FLAGS heap_flags = D3D12_HEAP_FLAG_NONE;
    if (SUCCEEDED(resource->GetHeapProperties(&heap, &heap_flags)) && !(heap_flags & D3D12_HEAP_FLAG_ALLOW_DISPLAY))
        log_once(logged_display_, "a present plane's resource was created without D3D12_HEAP_FLAG_ALLOW_DISPLAY; presenting it anyway");

    const D3D12_RECT* rect = plane.pSrcViewRects;
    if (rect && (rect->left < 0 || rect->top < 0 || rect->left >= rect->right || rect->top >= rect->bottom ||
                 UINT64(rect->right) > desc.Width || UINT(rect->bottom) > desc.Height))
        return present_diag(271, E_INVALIDARG);

    // How late the frame is, now that everything that can refuse it has: past the vblank it was due at, by what part of
    // the interval the scan has moved on. The presenter says whether it really queued it as a tear.
    FramePacer::PresentTiming timing;
    bool tear = false;
    if (wants_tear && sync_interval > 0 && presenter_->tear_supported()) {
        timing = pacer_.present_timing(token);
        tear = leonida::decide_present_sync(timing.late_us, timing.period_us, threshold) == leonida::PresentSync::immediate;
    }
    presenter_->presenting(token);
    const std::uint64_t probe_at = clock_.now_us();
    static const bool one = std::getenv("PROBE_ONE_REFRESH") != nullptr;
    const HRESULT result = presenter_->present(resource, one && sync_interval ? 1 : sync_interval, rect, tear);
    probe_in_present_ = clock_.now_us() - probe_at;
    if (FAILED(result)) return present_diag(282, pacer_.suspended() ? from_pacer(hr::invalid_state) : result);
    pacer_.commit_present_token(token, plane_count,
                                tear && presenter_->last_present_tore() ? leonida::PresentSync::immediate
                                                                        : leonida::PresentSync::vblank);
    keep_steady();
    ++presents_;
    return S_OK;
}

// SuspendX and ResumeX do not take present_mutex_: a PresentX stuck waiting for a swapchain image must not hold them
// (it polls the suspended state and gives up). A present that was already past that point finishes normally.
HRESULT XboxPresentation::SuspendX(UINT) {
    pacer_.suspend();
    return S_OK;
}

HRESULT XboxPresentation::ResumeX() {
    pacer_.resume();
    return S_OK;
}

bool attach_xbox_presentation(void* device_proxy, XboxPresentation* presentation) {
    if (!presentation) return rt::d3d12_xs::set_presentation_handler(device_proxy, nullptr);
    rt::d3d12_xs::PresentationHandler handler{};
    handler.context = presentation;
    handler.set_frame_interval = [](void* ctx, IUnknown* output, UINT interval_us, UINT latency, UINT flags) {
        return static_cast<XboxPresentation*>(ctx)->SetFrameIntervalX(output, interval_us, latency, flags);
    };
    handler.schedule_frame_event = [](void* ctx, UINT event, UINT offset_us, UINT flags) {
        return static_cast<XboxPresentation*>(ctx)->ScheduleFrameEventX(event, offset_us, flags);
    };
    handler.wait_frame_event = [](void* ctx, UINT event, DWORD timeout_ms, UINT flags, std::uint64_t* token) {
        return static_cast<XboxPresentation*>(ctx)->WaitFrameEventX(event, timeout_ms, flags, token);
    };
    handler.get_frame_statistics = [](void* ctx, std::uint64_t token, UINT type_mask, UINT* count, void* out) {
        return static_cast<XboxPresentation*>(ctx)->GetFrameStatisticsX(
            token, type_mask, count, static_cast<leonida::FrameStatistic*>(out));
    };
    handler.present_x = [](void* ctx, UINT plane_count, const void* planes, const void* params) {
        return static_cast<XboxPresentation*>(ctx)->PresentX(
            plane_count, static_cast<const XboxPresentPlaneParameters*>(planes),
            static_cast<const XboxPresentParameters*>(params));
    };
    handler.suspend_x = [](void* ctx, UINT flags) {
        return static_cast<XboxPresentation*>(ctx)->SuspendX(flags);
    };
    handler.resume_x = [](void* ctx) {
        return static_cast<XboxPresentation*>(ctx)->ResumeX();
    };
    return rt::d3d12_xs::set_presentation_handler(device_proxy, &handler);
}

bool detach_xbox_presentation(void* device_proxy) {
    return rt::d3d12_xs::set_presentation_handler(device_proxy, nullptr);
}

}  // namespace rt::d3d12
