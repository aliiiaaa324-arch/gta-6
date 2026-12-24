// The host program of build_dstorage_history.py around bcpack_history_train.h.
#include "../runtime/src/bcpack.h"
#include "../runtime/src/bcpack_stream.h"
#include "bcpack_history_train.h"
#include <cstdio>
#include <vector>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace {
using leonida::bcpack::training::Evidence;

// The binary protocol is private to build_dstorage_history.py. Stream one bounded
// chunk at a time.
int run() {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    auto evidence = std::make_unique<std::array<Evidence, 2>>();
    unsigned accepted = 0, rejected = 0;
    uint32_t header[3];
    size_t n;
    while ((n = std::fread(header, 1, sizeof header, stdin)) != 0) {
        const auto [codec, size, packed] = header;
        if (n != sizeof header || (codec != 6 && codec != 7) || !size || size%16 ||
            size > 32u<<20 || !packed || packed > 32u<<20) return 2;
        std::vector<uint8_t> bytes(packed);
        if (std::fread(bytes.data(), 1, packed, stdin) != packed) return 3;
        ++(leonida::bcpack::training::add_chunk(codec, bytes, size, (*evidence)[codec-6]) ? accepted : rejected);
    }
    if (std::ferror(stdin)) return 4;
    std::fprintf(stderr, "BPTC constraint pass: %u valid streams, %u unsupported or malformed\n", accepted, rejected);
    for (const auto& e : *evidence) {
        if (std::fwrite(e.indices, 1, sizeof e.indices, stdout) != sizeof e.indices ||
            std::fwrite(e.parity, 1, sizeof e.parity, stdout) != sizeof e.parity) return 5;
    }
    return std::fflush(stdout) ? 5 : 0;
}
}
int main() { return run(); }
