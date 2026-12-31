#include <metal_stdlib>
using namespace metal;
// What the translator leaves to Apple's GPU in f16 and f32 arithmetic (rdna2spirv.py Gen.apple_math), against the integer forms it has for
// others: half_test.mm plays each kernel over 2^32 numbers. `wrong` counts what differs, a word a kind; `first` keeps examples. The kinds are
// named in half_test.mm.
struct Out { atomic_uint wrong[16]; atomic_uint seen; uint first[64]; };
static void bad(device Out& o, uint kind, uint a, uint b, uint c, uint got, uint want)
{
    atomic_fetch_add_explicit(&o.wrong[kind], 1u, memory_order_relaxed);
    uint n = atomic_fetch_add_explicit(&o.seen, 1u, memory_order_relaxed);
    if (n < 10u) { o.first[n * 6u] = kind; o.first[n * 6u + 1u] = a; o.first[n * 6u + 2u] = b; o.first[n * 6u + 3u] = c; o.first[n * 6u + 4u] = got; o.first[n * 6u + 5u] = want; }
}
// f16_bits, f16_in_bits and fma_f16_odd of rdna2spirv.py.
static uint narrow_int(uint x, bool rtz)
{
    uint sg = (x >> 16) & 0x8000u, a = x & 0x7FFFFFFFu, m = a - 0x38000000u;
    uint nh = rtz ? m >> 13 : (m + ((m >> 13) & 1u) + 0xFFFu) >> 13;
    uint man = 0x800000u | (a & 0x7FFFFFu), sh = 126u - (a >> 23), shc = sh < 25u ? sh : 25u, sub = man >> shc;
    if (!rtz) sub = (man + ((1u << shc) >> 1) - 1u + (sub & 1u)) >> shc;
    uint r = a >= 0x38800000u ? nh : sub;
    if (rtz) { r = a >= 0x47800000u ? 0x7BFFu : r; r = a == 0x7F800000u ? 0x7C00u : r; } else r = a >= 0x477FF000u ? 0x7C00u : r;
    r = a > 0x7F800000u ? (((a >> 13) & 0x3FFu) | 0x7E00u) : r;
    return r | sg;
}
static uint widen_int(uint h)          // the f32 bits, by integers alone
{
    uint sg = (h & 0x8000u) << 16, e = (h >> 10) & 31u, m = h & 0x3FFu;
    if (e == 31u) return sg | 0x7F800000u | (m << 13);
    if (e) return sg | ((e + 112u) << 23) | (m << 13);
    if (!m) return sg;
    uint z = clz(m) - 21u; return sg | ((113u - z) << 23) | (((m << z) & 0x3FFu) << 13);
}
static uint narrow(float f) { return as_type<uint>(half2(half(f), half(0.0))); }
static float widen(uint h) { return float(as_type<half2>(h).x); }
static uint narrow_z(float f) { uint h = narrow(f); return h - uint(abs(widen(h)) > abs(f)); }
static bool nan16(uint h) { return (h & 0x7FFFu) > 0x7C00u; }
static bool same16(uint a, uint b) { return a == b || (nan16(a) && nan16(b)); }

kernel void floats(device Out& o [[buffer(0)]], constant uint& base [[buffer(1)]], uint i [[thread_position_in_grid]])
{
    uint x = base + i; float f = as_type<float>(x); uint a = x & 0x7FFFFFFFu; bool nan = a > 0x7F800000u;
    uint got = narrow(f), want = narrow_int(x, false);
    if (got != want) bad(o, nan ? (nan16(got) ? 0u : 1u) : (a < 0x00800000u ? 2u : a < 0x38800000u ? 3u : 4u), x, 0, 0, got, want);
    got = narrow_z(f); want = narrow_int(x, true);
    if (got != want) bad(o, nan ? (nan16(got) ? 5u : 6u) : (a < 0x00800000u ? 7u : a < 0x38800000u ? 8u : 9u), x, 0, 0, got, want);
    // back again at once: the rounding must not be taken out
    got = as_type<uint>(widen(narrow(f))); want = widen_int(narrow_int(x, false));
    if (got != want && !nan) bad(o, 10u, x, 0, 0, got, want);
    if (i < 65536u && base == 0u) { got = as_type<uint>(widen(i)); want = widen_int(i); if (got != want) bad(o, nan16(i) ? 11u : 12u, i, 0, 0, got, want); }
    // the pair as one word
    got = as_type<uint>(half2(float2(f, as_type<float>(x ^ 0x80012345u)))); want = narrow_int(x, false) | narrow_int(x ^ 0x80012345u, false) << 16;
    if (!same16(got & 0xFFFFu, want & 0xFFFFu) || !same16(got >> 16, want >> 16)) bad(o, 13u, x, 0, 0, got, want);
}
[[clang::optnone]] static float precise_add(float a, float b) { return a + b; }
[[clang::optnone]] static float precise_mul(float a, float b) { return a * b; }
[[clang::optnone]] static float precise_sub(float a, float b) { return a - b; }
kernel void pairs(device Out& o [[buffer(0)]], constant uint& base [[buffer(1)]], uint i [[thread_position_in_grid]])
{
    uint x = base + i, a = x & 0xFFFFu, b = x >> 16; float fa = as_type<float>(widen_int(a)), fb = as_type<float>(widen_int(b));
    uint got = narrow(fa + fb), want = narrow_int(as_type<uint>(precise_add(fa, fb)), false); if (!same16(got, want)) bad(o, 0u, a, b, 0, got, want);
    got = narrow(fa * fb); want = narrow_int(as_type<uint>(precise_mul(fa, fb)), false); if (!same16(got, want)) bad(o, 1u, a, b, 0, got, want);
    half ha = as_type<half2>(a).x, hb = as_type<half2>(b).x;
    got = as_type<uint>(half2(ha + hb, 0.0h)); want = narrow_int(as_type<uint>(precise_add(fa, fb)), false); if (!same16(got, want)) bad(o, 2u, a, b, 0, got, want);
    got = as_type<uint>(half2(ha * hb, 0.0h)); want = narrow_int(as_type<uint>(precise_mul(fa, fb)), false); if (!same16(got, want)) bad(o, 3u, a, b, 0, got, want);
}
static uint mix(uint h) { h ^= h >> 16; h *= 0x85EBCA6Bu; h ^= h >> 13; h *= 0xC2B2AE35u; return h ^ h >> 16; }
static uint fma_odd(uint a, uint b, uint c)
{
    float x = as_type<float>(widen_int(a)), y = as_type<float>(widen_int(b)), z = as_type<float>(widen_int(c));
    float p = precise_mul(x, y), s = precise_add(p, z), bb = precise_sub(s, p), sb = precise_sub(s, bb), da = precise_sub(p, sb), db = precise_sub(z, bb), e = precise_add(da, db);
    uint sbits = as_type<uint>(s), ebits = as_type<uint>(e); bool enan = (ebits & 0x7FFFFFFFu) > 0x7F800000u;
    bool need = !(sbits & 1u) && (ebits & 0x7FFFFFFFu) != 0u && !enan;
    return narrow_int(need ? ((sbits ^ ebits) < 0x80000000u ? sbits + 1u : sbits - 1u) : sbits, false);
}
kernel void triples(device Out& o [[buffer(0)]], constant uint& base [[buffer(1)]], uint i [[thread_position_in_grid]])
{
    uint r = mix(base + i), q = mix(r + 0x9E3779B9u + i), a = r & 0xFFFFu, b = r >> 16, c = q & 0xFFFFu;
    if (q & 0x10000u) { b = (b & 0x83FFu) | 0x3C00u; }                                  // near 1
    if (q & 0x20000u) { uint p = narrow_int(as_type<uint>(as_type<float>(widen_int(a)) * as_type<float>(widen_int(b))), false); c = (p ^ 0x8000u) + ((q >> 18) & 3u); }   // almost all cancels
    if (q & 0x100000u) { a = (a & 0x83FFu) | ((q >> 21 & 3u) << 10); }                  // tiny
    half ha = as_type<half2>(a).x, hb = as_type<half2>(b).x, hc = as_type<half2>(c).x;
    uint got = as_type<uint>(half2(fma(ha, hb, hc), 0.0h)), want = fma_odd(a, b, c); if (!same16(got, want)) bad(o, 0u, a, b, c, got, want);
    got = as_type<uint>(half2(half(fma(float(ha), float(hb), float(hc))), 0.0h)); if (!same16(got, want)) bad(o, 1u, a, b, c, got, want);
    half2 v = fma(half2(ha, hb), half2(hb, ha), half2(hc)); got = as_type<uint>(v); if (!same16(got & 0xFFFFu, want) || !same16(got >> 16, want)) bad(o, 2u, a, b, c, got, want);
}
static uint flushed(uint x) { return (x & 0x7F800000u) ? x : x & 0x80000000u; }
static bool same32(uint a, uint b) { return a == b || ((a & 0x7FFFFFFFu) > 0x7F800000u && (b & 0x7FFFFFFFu) > 0x7F800000u); }
// Does the GPU read a denormal float as zero, and write zero for one, as flush_f32 does by hand?
kernel void denormals(device Out& o [[buffer(0)]], constant uint& base [[buffer(1)]], uint i [[thread_position_in_grid]])
{
    uint a = mix(base + i), b = mix(a + 0x9E3779B9u + i), c = mix(b ^ 0x5BD1E995u), k = mix(c);
    if (k & 1u) a &= 0x807FFFFFu; if (k & 2u) b = (b & 0x80FFFFFFu) | ((k >> 8 & 63u) << 23); if (k & 4u) c &= 0x807FFFFFu; if (k & 8u) a = (a & 0x807FFFFFu) | ((k >> 14 & 127u) << 23); if (k & 16u) c = (c & 0x807FFFFFu) | ((k >> 21 & 3u) << 23);
    float x = as_type<float>(a), y = as_type<float>(b), z = as_type<float>(c), fx = as_type<float>(flushed(a)), fy = as_type<float>(flushed(b)), fz = as_type<float>(flushed(c));
    uint got = as_type<uint>(x * y), want = flushed(as_type<uint>(precise_mul(fx, fy))); if (!same32(got, want)) bad(o, 0u, a, b, c, got, want);
    got = as_type<uint>(x + y); want = flushed(as_type<uint>(precise_add(fx, fy))); if (!same32(got, want)) bad(o, 1u, a, b, c, got, want);
    got = as_type<uint>(fma(x, y, z)); want = flushed(as_type<uint>(fma(fx, fy, fz))); if (!same32(got, want)) bad(o, 2u, a, b, c, got, want);
    got = as_type<uint>(min(x, y)); want = flushed(got); if (got != want) bad(o, 3u, a, b, c, got, want);
    got = as_type<uint>(x); if (got != a) bad(o, 4u, a, b, c, got, a);
    got = as_type<uint>(precise_add(precise_mul(x, y), z)); want = flushed(as_type<uint>(precise_add(as_type<float>(flushed(as_type<uint>(precise_mul(fx, fy)))), fz))); if (!same32(got, want)) bad(o, 5u, a, b, c, got, want);
}
[[clang::optnone]] static float precise_floor(float a) { return floor(a); }
[[clang::optnone]] static float precise_ceil(float a) { return ceil(a); }
// Rounding and the conversions to whole numbers, against round_f32_flushed and v_cvt_{u32,i32}_f32.
kernel void rounds(device Out& o [[buffer(0)]], constant uint& base [[buffer(1)]], uint i [[thread_position_in_grid]])
{
    uint x = base + i, a = x & 0x7FFFFFFFu, z = flushed(x); float f = as_type<float>(x), g = as_type<float>(z); bool nan = a > 0x7F800000u;
    uint got = as_type<uint>(floor(f)), want = as_type<uint>(precise_floor(g)); if (!same32(got, want)) bad(o, nan ? 0u : z != x ? 1u : 2u, x, 0, 0, got, want);
    got = as_type<uint>(ceil(f)); want = as_type<uint>(precise_ceil(g)); if (!same32(got, want)) bad(o, nan ? 0u : z != x ? 3u : 4u, x, 0, 0, got, want);
    float q = fract(f); got = as_type<uint>(select(q, 0x1.fffffep-1f, q == 1.0)); float r = precise_sub(g, precise_floor(g)); want = r == 1.0 ? 0x3F7FFFFFu : as_type<uint>(r); if (a >= 0x7F800000u) want = 0xFFC00000u;
    if (!same32(got, want) && ((got | want) & 0x7FFFFFFFu)) bad(o, a >= 0x7F800000u ? 5u : z != x ? 6u : 7u, x, 0, 0, got, want);
    bool in = a < 0x4F000000u, neg = x != a; want = in ? as_type<uint>(int(as_type<float>(in ? x : 0u))) : nan ? 0u : neg ? 0x80000000u : 0x7FFFFFFFu; got = as_type<uint>(int(f)); if (got != want) bad(o, nan ? 8u : 9u, x, 0, 0, got, want);
    in = x < 0x4F800000u; want = in ? uint(as_type<float>(in ? x : 0u)) : nan || neg ? 0u : 0xFFFFFFFFu; got = uint(f); if (got != want) bad(o, nan ? 10u : 11u, x, 0, 0, got, want);
}
