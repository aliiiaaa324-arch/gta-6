#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct rt_xa2_ios_session {
    double device_rate;
    uint32_t io_buffer_frames;
    uint32_t latency_frames;
} rt_xa2_ios_session;

/* Sets the Playback category, asks for `rate` and a `quantum_frames` IO buffer, activates the session and reports what
 * the system granted. 0 when the session cannot be activated (the caller falls back to the silent output). */
int rt_xa2_ios_activate_session(double rate, uint32_t quantum_frames, rt_xa2_ios_session* out);

#ifdef __cplusplus
}
#endif
