#pragma once
#include <cstdint>

// The places of the title's threads (gta6rt/thread_rank.h). The title asks for priorities that suit eight equal cores: "highest" for its 13
// job workers, "below normal" for the thread that makes its frames. Here the functions they run decide, where they are known.
namespace host::title {

enum class ThreadRole : std::uint32_t { none, main, render, recorder, streaming, jobs, other };

// `function`: its offset in the image of build 1.0.2.1.
ThreadRole role_of_function(std::uint64_t function);
// The system priority of a thread for which the title asks `asked` (Windows' -15 to 15); 0 for one that is not the title's.
int priority_of(ThreadRole role, int asked);
// Before the title starts, mapped at exe_base.
void rank_threads(std::uint64_t exe_base);

}  // namespace host::title
