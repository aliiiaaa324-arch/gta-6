#pragma once

// Metal compiles in a service outside the app. iOS ends that service when memory is short, and a program can crash it: whatever it was
// compiling then fails, on every thread, whichever program is to blame. A compile that failed this way is asked for again after a pause.
// (How it shows, and that the system ends the service on a phone: BareMetalVI-iOS, crates/baremetal-metal/src/{archive,disk}.rs.)

#include <chrono>
#include <cstdio>
#include <string>
#include <string_view>
#include <thread>

namespace gta6rt::metal {

// Whether Metal's words for a failed compile say that the service went away, and not that the program is wrong.
inline bool compiler_went_away(std::string_view error) {
    return error.find("XPC_ERROR_CONNECTION_INTERRUPTED") != error.npos || error.find("Compiler encountered an internal error") != error.npos;
}

// Set by the threads that only compile: nothing waits for them, so they have more patience than a thread of the title.
inline thread_local bool compile_thread = false;

// make(why) gives what was compiled, or something false and why. pause(ms) waits, now() is a time in seconds.
template <class Make, class Pause, class Now> auto compile_again(Make&& make, Pause&& pause, Now&& now) {
    static constexpr int kPauses[] = {250, 1000, 4000};
    constexpr double kLongest = 20;  // Metal asks the service again by itself too: after this long the program is what it dies of
    const double start = now();
    for (int i = 0;; ++i) {
        std::string why;
        auto made = make(why);
        if (made || i == (compile_thread ? 3 : 2) || !compiler_went_away(why) || now() - start > kLongest) return made;
        std::fprintf(stderr, "[metal] the system ended Metal's compiler, asking again in %d ms: %s\n", kPauses[i], why.substr(0, 200).c_str());
        pause(kPauses[i]);
    }
}

#ifdef __OBJC__
// make(&error) is a call of Metal.
template <class Make> auto compile_again(Make&& make, NSError* __autoreleasing* error) {
    return compile_again(
        [&](std::string& why) {
            NSError* e = nil;
            auto made = make(&e);
            if (!made && e) why = e.localizedDescription.UTF8String;
            if (error) *error = e;
            return made;
        },
        [](int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); },
        [] { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); });
}
#endif

}  // namespace gta6rt::metal
