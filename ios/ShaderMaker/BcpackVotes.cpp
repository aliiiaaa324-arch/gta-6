#include "BcpackVotes.h"

#include "bcpack.h"
#include "bcpack_stream.h"
#include "bcpack_history_train.h"

namespace via {

bool bcpack_votes(unsigned codec, size_t size, std::span<const uint8_t> packed, uint64_t* votes) {
    using leonida::bcpack::training::Evidence;
    static_assert(2 * sizeof(Evidence) == kBcpackVotes * sizeof(uint64_t));
    if ((codec != 6 && codec != 7) || !size || size % 16 || packed.empty()) return false;
    return leonida::bcpack::training::add_chunk(codec, packed, size, reinterpret_cast<Evidence*>(votes)[codec - 6]);
}

}  // namespace via
