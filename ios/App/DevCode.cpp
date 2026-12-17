#include "DevCode.h"

#include <algorithm>
#include <cstring>
#include <vector>

namespace via::app::devcode {
namespace {

constexpr uint32_t kRoundConstants[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
    0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
    0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
    0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
    0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
    0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

inline uint32_t rotr(uint32_t x, unsigned n) { return (x >> n) | (x << (32 - n)); }

// A running SHA-256. Copyable, so that HMAC can keep the state after its padded key block and start every round from it.
class Sha256 {
public:
    Sha256() { reset(); }

    void update(const uint8_t* data, size_t size) {
        total_ += size;
        while (size) {
            const size_t take = std::min(size, sizeof(buffer_) - used_);
            std::memcpy(buffer_ + used_, data, take);
            used_ += take;
            data += take;
            size -= take;
            if (used_ == sizeof(buffer_)) {
                compress(buffer_);
                used_ = 0;
            }
        }
    }

    Digest finish() {
        const uint64_t bits = total_ * 8;
        const uint8_t one = 0x80;
        update(&one, 1);
        const uint8_t zero = 0;
        while (used_ != 56) update(&zero, 1);
        uint8_t length[8];
        for (int i = 0; i < 8; ++i) length[i] = static_cast<uint8_t>(bits >> (56 - 8 * i));
        update(length, 8);
        Digest out;
        for (int i = 0; i < 8; ++i)
            for (int b = 0; b < 4; ++b) out[static_cast<size_t>(i * 4 + b)] = static_cast<uint8_t>(state_[i] >> (24 - 8 * b));
        return out;
    }

private:
    void reset() {
        static constexpr uint32_t kStart[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
        std::memcpy(state_, kStart, sizeof(state_));
        used_ = 0;
        total_ = 0;
    }

    void compress(const uint8_t* block) {
        uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = (uint32_t(block[i * 4]) << 24) | (uint32_t(block[i * 4 + 1]) << 16) | (uint32_t(block[i * 4 + 2]) << 8) | uint32_t(block[i * 4 + 3]);
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = state_[0], b = state_[1], c = state_[2], d = state_[3], e = state_[4], f = state_[5], g = state_[6], h = state_[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const uint32_t ch = (e & f) ^ (~e & g);
            const uint32_t t1 = h + S1 + ch + kRoundConstants[i] + w[i];
            const uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t t2 = S0 + maj;
            h = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = b;
            b = a;
            a = t1 + t2;
        }
        state_[0] += a;
        state_[1] += b;
        state_[2] += c;
        state_[3] += d;
        state_[4] += e;
        state_[5] += f;
        state_[6] += g;
        state_[7] += h;
    }

    uint32_t state_[8];
    uint8_t buffer_[64];
    size_t used_ = 0;
    uint64_t total_ = 0;
};

// HMAC-SHA-256 with the two padded-key blocks already absorbed: each call then costs two compressions for a 32-byte message.
class Hmac {
public:
    Hmac(const uint8_t* key, size_t key_size) {
        uint8_t block[64] = {0};
        if (key_size > sizeof(block)) {
            const Digest hashed = sha256(key, key_size);
            std::memcpy(block, hashed.data(), hashed.size());
        } else if (key_size) {
            std::memcpy(block, key, key_size);
        }
        uint8_t pad[64];
        for (size_t i = 0; i < sizeof(pad); ++i) pad[i] = block[i] ^ 0x36;
        inner_.update(pad, sizeof(pad));
        for (size_t i = 0; i < sizeof(pad); ++i) pad[i] = block[i] ^ 0x5c;
        outer_.update(pad, sizeof(pad));
    }

    Digest mac(const uint8_t* data, size_t size) const {
        Sha256 inner = inner_;
        inner.update(data, size);
        const Digest first = inner.finish();
        Sha256 outer = outer_;
        outer.update(first.data(), first.size());
        return outer.finish();
    }

private:
    Sha256 inner_, outer_;
};

}  // namespace

Digest sha256(const uint8_t* data, size_t size) {
    Sha256 s;
    s.update(data, size);
    return s.finish();
}

Digest hmac_sha256(const uint8_t* key, size_t key_size, const uint8_t* data, size_t size) { return Hmac(key, key_size).mac(data, size); }

Digest pbkdf2_sha256(const std::string& password, const uint8_t* salt, size_t salt_size, uint32_t rounds) {
    const Hmac prf(reinterpret_cast<const uint8_t*>(password.data()), password.size());
    std::vector<uint8_t> first(salt, salt + salt_size);
    first.insert(first.end(), {0, 0, 0, 1});  // INT(1): the only block of a 32-byte result
    Digest u = prf.mac(first.data(), first.size());
    Digest t = u;
    for (uint32_t i = 1; i < rounds; ++i) {
        u = prf.mac(u.data(), u.size());
        for (size_t b = 0; b < t.size(); ++b) t[b] = static_cast<uint8_t>(t[b] ^ u[b]);
    }
    return t;
}

std::string normalise(const std::string& typed) {
    std::string out;
    for (char c : typed) {
        if (c >= 'a' && c <= 'z') out.push_back(static_cast<char>(c - 'a' + 'A'));
        else if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) out.push_back(c);
    }
    return out;
}

Stored make_stored(const std::string& code, const Salt& salt, uint32_t rounds) {
    Stored s;
    s.salt = salt;
    s.rounds = rounds;
    s.hash = pbkdf2_sha256(normalise(code), salt.data(), salt.size(), rounds);
    return s;
}

bool matches(const std::string& typed, const Stored& stored) {
    const std::string code = normalise(typed);
    if (code.empty() || stored.rounds == 0) return false;
    const Digest got = pbkdf2_sha256(code, stored.salt.data(), stored.salt.size(), stored.rounds);
    uint8_t difference = 0;
    for (size_t i = 0; i < got.size(); ++i) difference = static_cast<uint8_t>(difference | (got[i] ^ stored.hash[i]));
    return difference == 0;
}

double wait_after_failures(int failures) {
    if (failures < 5) return 0;
    double wait = 30;
    for (int i = 5; i < failures && wait < 3600; ++i) wait *= 2;
    return std::min(wait, 3600.0);
}

}  // namespace via::app::devcode
