// bcpack_history_train.h as a function: what textures.py learns from the packed BC6H and BC7 blocks themselves.
#pragma once
#include <cstddef>
#include <cstdint>
#include <span>

namespace via {

constexpr size_t kBcpackVotes = 2 * 256 * (32 + 3) * 16;  // the tables of build_dstorage_history.py, collect()

// Adds the votes of one chunk to the tables. codec: 6 (BC6H) or 7 (BC7); size: of the blocks in memory. False: the chunk is damaged, and
// nothing is added.
bool bcpack_votes(unsigned codec, size_t size, std::span<const uint8_t> packed, uint64_t* votes);

}  // namespace via
