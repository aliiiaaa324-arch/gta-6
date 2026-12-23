// The MSL text files of a shader store (src/msl_text.h): plain and packed texts, damaged files, the dual-source rewrite. With a
// store's manifest.tsv as argument, also every text it names, found through the catalog as the engine finds them.
#include "msl_text.h"

#include "gta6rt_shaderc_msl/catalog.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

namespace {

namespace text = leonida::msl_text;

int g_checks = 0, g_failed = 0;

void check(bool ok, const std::string& what) {
    ++g_checks;
    if (ok) return;
    ++g_failed;
    std::printf("FAIL %s\n", what.c_str());
}

std::string u32le(std::size_t n) {
    std::string s;
    for (int i = 0; i < 4; ++i) s += char(n >> (8 * i));
    return s;
}

// A zlib stream of stored blocks.
std::string deflated(const std::string& s) {
    std::string out = "\x78\x01";
    std::size_t at = 0;
    do {
        const std::size_t n = std::min<std::size_t>(s.size() - at, 65535);
        out += char(at + n == s.size());
        out += u32le(n | (~n & 0xFFFF) << 16);
        out.append(s, at, n);
        at += n;
    } while (at < s.size());
    std::uint32_t a = 1, b = 0;
    for (const char c : s) {
        a = (a + std::uint8_t(c)) % 65521;
        b = (b + a) % 65521;
    }
    for (const std::uint32_t v : {b >> 8, b, a >> 8, a}) out += char(v);
    return out;
}

void files(const std::filesystem::path& dir) {
    const auto put = [&](const char* name, const std::string& bytes) {
        const std::string path = (dir / name).string();
        std::ofstream(path, std::ios::binary) << bytes;
        return path;
    };
    std::string msl = "#include <metal_stdlib>\n";
    while (msl.size() < 200000) msl += "// " + std::to_string(msl.size()) + "\n";
    std::string got, error;

    const std::string plain = put("a.msl", msl), packed = put("a.mslz", "MSLZ" + u32le(msl.size()) + deflated(msl));
    for (const std::string& p : {plain, packed}) {
        check(text::is_text(p) && text::text_bytes(p, &error) == msl.size(), "size of " + p + " " + error);
        check(text::read(p, got, &error) && got == msl, "text of " + p + " " + error);
    }
    check(!text::is_packed(plain) && text::is_packed(packed), "packed by name");
    check(!text::is_text("cas/ab/abcd.metallib") && !text::is_text("a.msl.part"), "a metallib is not a text");

    const auto refused = [&](const std::string& path, const char* what) {
        got = "left over";
        error.clear();
        check(!text::read(path, got, &error) && !error.empty(), std::string("refused: ") + what);
        check(got != msl, std::string("no text from: ") + what);
    };
    const std::string whole = "MSLZ" + u32le(msl.size()) + deflated(msl);
    refused((dir / "none.mslz").string(), "a missing file");
    refused(put("empty.msl", ""), "an empty text");
    refused(put("empty.mslz", ""), "an empty packed file");
    refused(put("short.mslz", "MSLZ\x01"), "a file shorter than its header");
    refused(put("head.mslz", whole.substr(0, 8)), "a header alone");
    refused(put("magic.mslz", "MSLX" + whole.substr(4)), "another file type");
    refused(put("zero.mslz", "MSLZ" + u32le(0) + deflated("")), "a text of no bytes");
    refused(put("huge.mslz", "MSLZ" + u32le(0xFFFFFFFF) + whole.substr(8)), "an impossible size");
    refused(put("less.mslz", "MSLZ" + u32le(msl.size() - 1) + whole.substr(8)), "a size under the stream's");
    refused(put("more.mslz", "MSLZ" + u32le(msl.size() + 1) + whole.substr(8)), "a size over the stream's");
    refused(put("cut.mslz", whole.substr(0, whole.size() / 2)), "half a file");
    std::string flipped = whole;
    flipped[1000] ^= 1;
    refused(put("flip.mslz", flipped), "a changed byte");
}

void dual_source() {
    const std::string two = "struct other\n{\n    float4 a [[color(1)]];\n};\n\nstruct main0_out\n{\n    float4 o_0 [[color(0)]];\n"
                            "    float4 o_1 [[color(1)]];\n};\n\nfragment main0_out main0()\n";
    std::string t = two;
    check(text::dual_source(t) && t.find("float4 o_1 [[color(0), index(1)]];") != std::string::npos &&
              t.find("float4 o_0 [[color(0)]];") != std::string::npos && t.find("float4 a [[color(1)]];") != std::string::npos,
          "the output at location 1 is blend source 1");
    std::string one = "struct main0_out\n{\n    float4 o_0 [[color(0)]];\n};\nstruct x\n{\n    float4 o_1 [[color(1)]];\n};\n";
    t = one;
    check(text::dual_source(t) && t == one, "a shader with one output is left alone");
    t = "fragment void main0()\n";
    check(!text::dual_source(t), "a shader without outputs has no blend source");
}

void descriptor_hash(const std::filesystem::path& dir) {
    using gta6rt::shaderc_msl::Catalog;
    const auto tag = [&](const std::string& first_line) {
        const std::string path = (dir / "m.tsv").string();
        std::ofstream(path) << first_line << "\n# name\tkey hash=no\nx\tk\tvs\tvertex\tcas/x.mslz\t-\t-\t0\t-\n";
        return Catalog::descriptor_hash(path);
    };
    check(tag("# shaderc_msl manifest v3 hash=fnv1a_fmix32 root=../..") == "fnv1a_fmix32", "the manifest's descriptor hash");
    check(tag("# shaderc_msl manifest v3 root=../..").empty(), "a manifest that does not name one");
    check(Catalog::descriptor_hash((dir / "none.tsv").string()).empty(), "no manifest");
}

void store(const std::string& manifest) {
    gta6rt::shaderc_msl::Catalog catalog;
    std::string error, line;
    check(catalog.load(manifest, &error), "the catalog loads " + manifest + " " + error);
    std::ifstream in(manifest);
    std::size_t rows = 0, texts = 0;
    const auto read = [&](const std::string& name, const std::string& path, const std::string& entry) {
        std::string t;
        ++texts;
        check(text::is_text(path) && text::read(path, t, &error), name + ": " + error);
        check(t.find(entry) != std::string::npos, name + ": no \"" + entry + "\" in " + path);
        return t;
    };
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        const std::string name = line.substr(0, line.find('\t'));
        const auto* e = catalog.find(name);
        check(e != nullptr, name + " is in the catalog");
        if (!e) continue;
        ++rows;
        const std::string entry = e->stage == "vs" ? "vertex main0_out main0(" : e->stage == "ps" ? "fragment main0_out main0("
                                  : e->stage == "cs" ? "kernel void main0(" : "[[mesh]] void main0(";
        const std::string t = read(name, catalog.library_path(*e), entry);
        for (const std::string& pass : e->passes)
            if (pass == "output_variants")
                check(t.find("\nnamespace o") != std::string::npos && t.find("fragment main0_o") != std::string::npos,
                      name + ": its integer-output entry");
        if (!e->split.present) continue;
        read(name, catalog.path(e->split.mesh_metallib), entry);
        read(name, catalog.path(e->split.object_metallib), "[[object");
    }
    check(rows == catalog.size() && rows > 0, "every row was read");
    std::printf("%zu rows, %zu texts, descriptor hash %s\n", rows, texts,
                gta6rt::shaderc_msl::Catalog::descriptor_hash(manifest).c_str());
}

}  // namespace

int main(int argc, char** argv) {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / ("msl_text_test." + std::to_string(::getpid()));
    std::filesystem::create_directories(dir);
    files(dir);
    dual_source();
    descriptor_hash(dir);
    std::filesystem::remove_all(dir);
    if (argc > 1) store(argv[1]);
    std::printf("msl_text_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
