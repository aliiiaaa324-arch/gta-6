#pragma once

// The code that switches developer options on (UI/DeveloperMode.h). The code is known to the person who built the app and nobody else:
// the source holds only a salted, slow hash of it (UI/DevCode.inc, written by tools/ios/make_developer_code.py), so reading the
// repository, or the app, does not give it away, and every guess costs a few hundred thousand hash rounds.
//
// Plain C++ (no Foundation, no UIKit), tested on a host (tests/dev_code_test.cpp). SHA-256 (FIPS 180-4), HMAC (RFC 2104) and PBKDF2
// (RFC 8018) are written out here so that the Simulator, a phone and a Linux box all compute the same thing.

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace via::app::devcode {

using Digest = std::array<uint8_t, 32>;
using Salt = std::array<uint8_t, 16>;

Digest sha256(const uint8_t* data, size_t size);
Digest hmac_sha256(const uint8_t* key, size_t key_size, const uint8_t* data, size_t size);
// PBKDF2-HMAC-SHA-256 with a 32-byte result (one block). `rounds` of at least 1.
Digest pbkdf2_sha256(const std::string& password, const uint8_t* salt, size_t salt_size, uint32_t rounds);

// What is typed is compared in one form: letters upper case, everything that is not a letter or a digit left out, so that
// "k7qm 4vxd", "K7QM-4VXD" and "K7QM4VXD" are one code.
std::string normalise(const std::string& typed);

struct Stored {
    Salt salt{};
    uint32_t rounds = 0;
    Digest hash{};
};

Stored make_stored(const std::string& code, const Salt& salt, uint32_t rounds);
// Whether `typed` is the code behind `stored`. An empty entry never matches; the comparison of the two hashes takes the same time
// wherever they differ.
bool matches(const std::string& typed, const Stored& stored);

// Wrong tries and what they cost: the first four are free; the fifth waits 30 seconds, and each one after it doubles the wait, up
// to an hour. `failures` counts the tries since the last right code.
double wait_after_failures(int failures);

}  // namespace via::app::devcode
