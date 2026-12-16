// iOS: the audio session the RemoteIO output needs before it runs. macOS has no AVAudioSession; the CoreAudio output
// (audio_output_coreaudio.cpp) asks the HAL for its buffer size and latency there, and asks this file here.
#import <AVFoundation/AVFoundation.h>
#import <Foundation/Foundation.h>

#include <cmath>
#include <cstdint>
#include <cstdio>

#include "audio_session_ios.h"

extern "C" int rt_xa2_ios_activate_session(double rate, uint32_t quantum_frames, rt_xa2_ios_session* out) {
    @autoreleasepool {
        AVAudioSession* session = AVAudioSession.sharedInstance;
        NSError* error = nil;
        // Playback: the title's sound plays with the silent switch on and keeps going with the screen locked.
        if (![session setCategory:AVAudioSessionCategoryPlayback mode:AVAudioSessionModeDefault options:0 error:&error]) {
            std::fprintf(stderr, "[rt] xaudio2: AVAudioSession setCategory failed: %s\n", error.localizedDescription.UTF8String);
            return 0;
        }
        [session setPreferredSampleRate:rate error:nil];
        if (quantum_frames > 0 && rate > 0) [session setPreferredIOBufferDuration:quantum_frames / rate error:nil];
        error = nil;
        if (![session setActive:YES error:&error]) {
            std::fprintf(stderr, "[rt] xaudio2: AVAudioSession setActive failed: %s\n", error.localizedDescription.UTF8String);
            return 0;
        }
        if (out) {
            out->device_rate = session.sampleRate;
            out->io_buffer_frames = static_cast<uint32_t>(std::lround(session.IOBufferDuration * session.sampleRate));
            out->latency_frames = static_cast<uint32_t>(std::lround(session.outputLatency * session.sampleRate));
        }
        return 1;
    }
}
