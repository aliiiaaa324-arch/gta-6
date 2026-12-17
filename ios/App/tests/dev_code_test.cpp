// Host test of DevCode.cpp: the hash behind the developer code. SHA-256, HMAC and PBKDF2 are checked against the published test
// vectors (FIPS 180-4, RFC 4231 and the widely used PBKDF2-HMAC-SHA-256 vectors, each also computed with Python's hashlib); the rest checks what the app
// relies on: one form of the typed code, a wrong code or an empty one never matches, and wrong tries cost more and more time.
#include "../DevCode.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace via::app::devcode;

static int g_checks = 0;
static std::vector<std::string> g_failures;
#define CHECK(c) do { ++g_checks; if (!(c)) g_failures.push_back("line " + std::to_string(__LINE__) + ": " #c); } while (0)

static std::string hex(const Digest& d) {
    static const char* digits = "0123456789abcdef";
    std::string s;
    for (uint8_t b : d) {
        s.push_back(digits[b >> 4]);
        s.push_back(digits[b & 15]);
    }
    return s;
}

static Digest sha(const std::string& s) { return sha256(reinterpret_cast<const uint8_t*>(s.data()), s.size()); }

static Digest hmac(const std::string& key, const std::string& data) {
    return hmac_sha256(reinterpret_cast<const uint8_t*>(key.data()), key.size(), reinterpret_cast<const uint8_t*>(data.data()), data.size());
}

static Digest pbkdf2(const std::string& password, const std::string& salt, uint32_t rounds) {
    return pbkdf2_sha256(password, reinterpret_cast<const uint8_t*>(salt.data()), salt.size(), rounds);
}

int main() {
    // ---- SHA-256 (FIPS 180-4 examples, and block-boundary lengths)
    CHECK(hex(sha("")) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(hex(sha("abc")) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(hex(sha("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")) == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    CHECK(hex(sha(std::string(1000000, 'a'))) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    // 55, 56, 63, 64 and 65 bytes straddle the padding rules (the length goes in the last 8 bytes of a block).
    CHECK(hex(sha(std::string(55, 'x'))) == "d5e285683cd4efc02d021a5c62014694958901005d6f71e89e0989fac77e4072");
    CHECK(hex(sha(std::string(56, 'x'))) == "04c26261370ee7541549d16dee320c723e3fd14671e66a099afe0a377c16888e");
    CHECK(hex(sha(std::string(63, 'x'))) == "75220b47218278e656f2013bb8f0c455a25eaf01e86c64924e9d48d89776d6f2");
    CHECK(hex(sha(std::string(64, 'x'))) == "7ce100971f64e7001e8fe5a51973ecdfe1ced42befe7ee8d5fd6219506b5393c");
    CHECK(hex(sha(std::string(65, 'x'))) == "9537c5fdf120482f7d58d25e9ed583f52c02b4e304ea814db1633ad565aed7e9");

    // ---- HMAC-SHA-256 (RFC 4231 cases 1, 2 and 6: a short key, a key shorter than the block, a key longer than the block)
    CHECK(hex(hmac(std::string(20, '\x0b'), "Hi There")) == "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7");
    CHECK(hex(hmac("Jefe", "what do ya want for nothing?")) == "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
    CHECK(hex(hmac(std::string(131, '\xaa'), "Test Using Larger Than Block-Size Key - Hash Key First")) ==
          "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54");

    // ---- PBKDF2-HMAC-SHA-256
    CHECK(hex(pbkdf2("password", "salt", 1)) == "120fb6cffcf8b32c43e7225256c4f837a86548c92ccc35480805987cb70be17b");
    CHECK(hex(pbkdf2("password", "salt", 2)) == "ae4d0c95af6b46d32d0adff928f06dd02a303f8ef3c251dfd6e2d85a95474c43");
    CHECK(hex(pbkdf2("password", "salt", 4096)) == "c5e478d59288c841aa530db6845c4c8d962893a001ce4e11a4963873aa98134a");
    CHECK(hex(pbkdf2("passwordPASSWORDpassword", "saltSALTsaltSALTsaltSALTsaltSALTsalt", 4096)) ==
          "348c89dbcbd32b2f32d814b8116e84cf2b17347ebc1800181c4e2a1fb8dd53e1");

    // ---- the typed code
    CHECK(normalise("k7qm-4vxd") == "K7QM4VXD");
    CHECK(normalise("  K7QM 4VXD\n") == "K7QM4VXD");
    CHECK(normalise("K7QM4VXD") == "K7QM4VXD");
    CHECK(normalise("--- ") == "");
    CHECK(normalise("é") == "");  // a letter outside A-Z is left out, not guessed at

    Salt salt{};
    for (size_t i = 0; i < salt.size(); ++i) salt[i] = static_cast<uint8_t>(i * 17 + 3);
    const Stored stored = make_stored("K7QM-4VXD", salt, 50);
    CHECK(stored.rounds == 50);
    CHECK(stored.salt == salt);
    CHECK(matches("K7QM-4VXD", stored));
    CHECK(matches("k7qm 4vxd", stored));
    CHECK(matches("K7QM4VXD", stored));
    CHECK(!matches("K7QM-4VXE", stored));
    CHECK(!matches("K7QM-4VX", stored));
    CHECK(!matches("K7QM-4VXD-1", stored));
    CHECK(!matches("", stored));
    CHECK(!matches("---", stored));
    // The hash is not the code, and a different salt gives a different hash of the same code.
    CHECK(std::memcmp(stored.hash.data(), "K7QM4VXD", 8) != 0);
    Salt other = salt;
    other[0] ^= 1;
    CHECK(make_stored("K7QM-4VXD", other, 50).hash != stored.hash);
    CHECK(make_stored("K7QM-4VXD", salt, 51).hash != stored.hash);
    CHECK(make_stored("K7QM-4VXD", salt, 50).hash == stored.hash);
    // A stored record that was never filled in matches nothing.
    CHECK(!matches("K7QM-4VXD", Stored{}));

    // ---- what wrong tries cost
    CHECK(wait_after_failures(0) == 0);
    CHECK(wait_after_failures(4) == 0);
    CHECK(wait_after_failures(5) == 30);
    CHECK(wait_after_failures(6) == 60);
    CHECK(wait_after_failures(7) == 120);
    CHECK(wait_after_failures(9) == 480);
    CHECK(wait_after_failures(100) == 3600);
    CHECK(wait_after_failures(-3) == 0);

    for (const std::string& f : g_failures) std::printf("FAIL %s\n", f.c_str());
    std::printf("%d checks, %zu failed\n", g_checks, g_failures.size());
    return g_failures.empty() ? 0 : 1;
}
