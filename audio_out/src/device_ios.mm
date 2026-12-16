#include "device.h"

#import <AVFoundation/AVFoundation.h>
#include <AudioToolbox/AudioToolbox.h>
#include <mach/mach_time.h>

#include <cstdio>
#include <cstring>

namespace gta6rt::audio_out {

uint64_t host_now_ns() {
    static mach_timebase_info_data_t tb = [] {
        mach_timebase_info_data_t t;
        mach_timebase_info(&t);
        return t;
    }();
    const uint64_t t = mach_absolute_time();
    return tb.numer == tb.denom ? t : static_cast<uint64_t>(static_cast<__uint128_t>(t) * tb.numer / tb.denom);
}

namespace {

uint32_t session_channels(AVAudioSession* s) {
    const NSInteger n = s.outputNumberOfChannels;
    if (n < 1) return 2;
    return n < static_cast<NSInteger>(kMaxChannels) ? static_cast<uint32_t>(n) : kMaxChannels;
}

Layout session_layout(uint32_t channels) {
    if (channels == 1) return layout_from_mask(0x4, 1);
    if (channels == 2) return layout_from_mask(0x3, 2);
    Layout out;
    out.channels = channels;
    out.speaker[0] = kFL;
    out.speaker[1] = kFR;
    return out;
}

}  // namespace

struct Device::Impl {
    AudioUnit unit = nullptr;
    RenderFn render = nullptr;
    void* ctx = nullptr;
    ChangeFn changed = nullptr;
    void* change_ctx = nullptr;
    uint32_t channels = 0;
    id route_observer = nil;
    id interruption_observer = nil;

    static OSStatus render_cb(void* ref, AudioUnitRenderActionFlags* flags, const AudioTimeStamp*, UInt32, UInt32 frames,
                              AudioBufferList* io) {
        auto* d = static_cast<Impl*>(ref);
        if (io && io->mNumberBuffers == 1 && io->mBuffers[0].mNumberChannels == d->channels &&
            io->mBuffers[0].mDataByteSize >= frames * d->channels * sizeof(float)) {
            d->render(d->ctx, static_cast<float*>(io->mBuffers[0].mData), frames, d->channels);
            return noErr;
        }
        if (io)
            for (UInt32 b = 0; b < io->mNumberBuffers; ++b) std::memset(io->mBuffers[b].mData, 0, io->mBuffers[b].mDataByteSize);
        *flags |= kAudioUnitRenderAction_OutputIsSilence;
        return noErr;
    }

    void listen(bool on) {
        NSNotificationCenter* nc = NSNotificationCenter.defaultCenter;
        if (on) {
            if (!route_observer) {
                route_observer = [nc addObserverForName:AVAudioSessionRouteChangeNotification
                                                 object:nil
                                                  queue:nil
                                             usingBlock:^(NSNotification*) {
                                                 if (changed) changed(change_ctx);
                                             }];
            }
            if (!interruption_observer) {
                interruption_observer = [nc addObserverForName:AVAudioSessionInterruptionNotification
                                                        object:nil
                                                         queue:nil
                                                    usingBlock:^(NSNotification*) {
                                                        if (changed) changed(change_ctx);
                                                    }];
            }
        } else {
            if (route_observer) [nc removeObserver:route_observer];
            if (interruption_observer) [nc removeObserver:interruption_observer];
            route_observer = nil;
            interruption_observer = nil;
        }
    }
};

Device::Device() : impl_(new Impl) {}

Device::~Device() {
    close();
    delete impl_;
}

bool Device::open() const { return impl_->unit != nullptr; }

bool Device::query_default(uint32_t* id, uint32_t* channels, uint32_t* rate) {
    AVAudioSession* s = AVAudioSession.sharedInstance;
    const bool has_output = s.currentRoute.outputs.count > 0;
    *id = has_output ? 1 : 0;
    *channels = session_channels(s);
    *rate = static_cast<uint32_t>(s.sampleRate + 0.5);
    return true;
}

bool Device::prepare(uint32_t client_rate, RenderFn render, void* ctx, ChangeFn changed, void* change_ctx,
                     DeviceInfo* info, std::string* error) {
    close();
    Impl& d = *impl_;
    d.render = render;
    d.ctx = ctx;
    d.changed = changed;
    d.change_ctx = change_ctx;
    char msg[160];
    auto fail = [&](const char* step, long st) {
        std::snprintf(msg, sizeof msg, "%s: status %ld", step, st);
        *error = msg;
        if (d.unit) {
            AudioComponentInstanceDispose(d.unit);
            d.unit = nullptr;
        }
        d.listen(true);
        return false;
    };

    AVAudioSession* s = AVAudioSession.sharedInstance;
    NSError* err = nil;
    if (![s setCategory:AVAudioSessionCategoryPlayback mode:AVAudioSessionModeDefault options:0 error:&err])
        return fail("AVAudioSession setCategory", err ? err.code : -1);
    [s setPreferredSampleRate:static_cast<double>(client_rate) error:nil];
    err = nil;
    if (![s setActive:YES error:&err]) return fail("AVAudioSession setActive", err ? err.code : -1);

    const uint32_t channels = session_channels(s);

    AudioComponentDescription desc{kAudioUnitType_Output, kAudioUnitSubType_RemoteIO, kAudioUnitManufacturer_Apple, 0, 0};
    AudioComponent comp = AudioComponentFindNext(nullptr, &desc);
    if (!comp) return fail("RemoteIO unit not found", -1);
    OSStatus st = AudioComponentInstanceNew(comp, &d.unit);
    if (st != noErr) return fail("AudioComponentInstanceNew", st);

    AudioStreamBasicDescription f{};
    f.mSampleRate = client_rate;
    f.mFormatID = kAudioFormatLinearPCM;
    f.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
    f.mChannelsPerFrame = channels;
    f.mBitsPerChannel = 32;
    f.mFramesPerPacket = 1;
    f.mBytesPerFrame = 4 * channels;
    f.mBytesPerPacket = f.mBytesPerFrame;
    st = AudioUnitSetProperty(d.unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &f, sizeof f);
    if (st != noErr) return fail("set client StreamFormat", st);

    AURenderCallbackStruct cb{&Impl::render_cb, &d};
    st = AudioUnitSetProperty(d.unit, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &cb, sizeof cb);
    if (st != noErr) return fail("set render callback", st);
    UInt32 max_frames = 0, size = sizeof max_frames;
    AudioUnitGetProperty(d.unit, kAudioUnitProperty_MaximumFramesPerSlice, kAudioUnitScope_Global, 0, &max_frames, &size);
    st = AudioUnitInitialize(d.unit);
    if (st != noErr) return fail("AudioUnitInitialize", st);

    const double rate = s.sampleRate > 0 ? s.sampleRate : static_cast<double>(client_rate);
    const uint32_t io = static_cast<uint32_t>(s.IOBufferDuration * rate + 0.5);
    const uint32_t lat = static_cast<uint32_t>(s.outputLatency * rate + 0.5);

    d.channels = channels;
    info->id = 1;
    info->channels = channels;
    info->rate = static_cast<uint32_t>(rate + 0.5);
    info->io_frames = io;
    info->latency_frames = lat + io;
    info->max_frames = max_frames;
    info->layout = session_layout(channels);
    NSString* name = s.currentRoute.outputs.firstObject.portName;
    info->name = name ? name.UTF8String : "iOS audio output";
    d.listen(true);
    return true;
}

bool Device::start(std::string* error) {
    if (!impl_->unit) return false;
    const OSStatus st = AudioOutputUnitStart(impl_->unit);
    if (st != noErr) {
        char msg[64];
        std::snprintf(msg, sizeof msg, "AudioOutputUnitStart: OSStatus %d", static_cast<int>(st));
        *error = msg;
        return false;
    }
    return true;
}

void Device::close() {
    Impl& d = *impl_;
    d.listen(false);
    if (!d.unit) return;
    AudioOutputUnitStop(d.unit);
    AudioUnitUninitialize(d.unit);
    AudioComponentInstanceDispose(d.unit);
    d.unit = nullptr;
}

}  // namespace gta6rt::audio_out
