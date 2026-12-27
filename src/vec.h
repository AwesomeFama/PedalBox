// Four doubles at once (AVX2 on x86-64, 2x NEON on ARM64), with exp and log good to about 1e-13.
#pragma once
#include <cstdint>

#if defined(_MSC_VER)
#define PEDAL_INLINE __forceinline
#else
#define PEDAL_INLINE __attribute__((always_inline)) inline
#endif

#if defined(__AVX2__)
#include <immintrin.h>
#elif defined(__aarch64__) || defined(_M_ARM64)
#if defined(_MSC_VER)
#include <arm64_neon.h>
#include <intrin.h>
#else
#include <arm_neon.h>
#endif
#else
#error "Pedal Box requires AVX2 (x86-64) or NEON (ARM64)."
#endif

namespace pedal {

#if defined(__AVX2__)

inline uint64_t flushZero() { const unsigned m = _mm_getcsr(); _mm_setcsr(m|0x8040); return m; }
inline void restoreFloat(uint64_t m) { _mm_setcsr((unsigned)m); }

struct V {
    __m256d x; V() : x(_mm256_setzero_pd()) {} V(__m256d a) : x(a) {} V(double a) : x(_mm256_set1_pd(a)) {}
    static V load(const double* p) { return _mm256_load_pd(p); } void store(double* p) const { _mm256_store_pd(p, x); }
    static V any(const double* p) { return _mm256_loadu_pd(p); } void put(double* p) const { _mm256_storeu_pd(p, x); }   // wherever p points
};
inline V operator+(V a, V b) { return _mm256_add_pd(a.x, b.x); } inline V operator-(V a, V b) { return _mm256_sub_pd(a.x, b.x); }
inline V operator*(V a, V b) { return _mm256_mul_pd(a.x, b.x); } inline V operator/(V a, V b) { return _mm256_div_pd(a.x, b.x); }
inline V operator-(V a) { return _mm256_xor_pd(a.x, _mm256_set1_pd(-0.)); }
inline V fma(V a, V b, V c) { return _mm256_fmadd_pd(a.x, b.x, c.x); }     // a*b+c
inline V fnma(V a, V b, V c) { return _mm256_fnmadd_pd(a.x, b.x, c.x); }   // c-a*b
inline V vmin(V a, V b) { return _mm256_min_pd(a.x, b.x); } inline V vmax(V a, V b) { return _mm256_max_pd(a.x, b.x); } inline V vsqrt(V a) { return _mm256_sqrt_pd(a.x); } inline V vfloor(V a) { return _mm256_floor_pd(a.x); }
using Index = __m128i;
PEDAL_INLINE Index toIndex(V a) { return _mm256_cvttpd_epi32(a.x); }
PEDAL_INLINE V gather(const double* t, Index i) { return _mm256_i32gather_pd(t, i, 8); }
inline V less(V a, V b) { return _mm256_cmp_pd(a.x, b.x, _CMP_LT_OQ); }
inline V equal(V a, V b) { return _mm256_cmp_pd(a.x, b.x, _CMP_EQ_OQ); }
inline V pick(V mask, V yes, V no) { return _mm256_blendv_pd(no.x, yes.x, mask.x); }
inline V operator&(V a, V b) { return _mm256_and_pd(a.x, b.x); } inline V operator|(V a, V b) { return _mm256_or_pd(a.x, b.x); } inline V operator^(V a, V b) { return _mm256_xor_pd(a.x, b.x); }
inline V vabs(V a) { return _mm256_andnot_pd(_mm256_set1_pd(-0.), a.x); } inline int bits(V mask) { return _mm256_movemask_pd(mask.x); }

// Masks for every choice of the four numbers, and the shuffles that move the chosen ones to the front.
struct Masks { alignas(32) unsigned long long keep[16][4]; alignas(32) int front[16][8]; };
inline constexpr Masks masks = [] {
    Masks t{}; for (int m = 0; m < 16; m++) { int to = 0; for (int chosen = 1; chosen >= 0; chosen--) for (int l = 0; l < 4; l++) if ((m>>l&1) == chosen) { t.front[m][2*to] = 2*l; t.front[m][2*to+1] = 2*l+1; to++; } for (int l = 0; l < 4; l++) t.keep[m][l] = m>>l&1 ? ~0ull : 0; }
    return t;
}();
inline V mask(int m) { return V::load((const double*)masks.keep[m]); }
using Front = __m256i;
inline Front front(int m) { return _mm256_load_si256((const __m256i*)masks.front[m]); }
PEDAL_INLINE V compress(V t, Front sh) { return _mm256_castsi256_pd(_mm256_permutevar8x32_epi32(_mm256_castpd_si256(t.x), sh)); }

// One number of each of C sides, filled into a vector; and the left and the right sides' numbers laid out in turn.
template<int C> PEDAL_INLINE V wide(const double* p) { if constexpr (C == 1) return _mm256_broadcast_sd(p); else return _mm256_broadcast_pd((const __m128d*)p); }
PEDAL_INLINE void weave(V a, V b, double* y) { const __m256d l = _mm256_unpacklo_pd(a.x, b.x), h = _mm256_unpackhi_pd(a.x, b.x); _mm256_storeu_pd(y, _mm256_permute2f128_pd(l, h, 0x20)); _mm256_storeu_pd(y+4, _mm256_permute2f128_pd(l, h, 0x31)); }
PEDAL_INLINE void weaveAdd(V a, V b, const double* base, double* y) { const __m256d l = _mm256_unpacklo_pd(a.x, b.x), h = _mm256_unpackhi_pd(a.x, b.x); _mm256_storeu_pd(y, _mm256_add_pd(_mm256_permute2f128_pd(l, h, 0x20), _mm256_loadu_pd(base))); _mm256_storeu_pd(y+4, _mm256_add_pd(_mm256_permute2f128_pd(l, h, 0x31), _mm256_loadu_pd(base+4))); }
template<int C> PEDAL_INLINE void storeLow(double* p, V t) { if constexpr (C == 1) _mm_store_sd(p, _mm256_castpd256_pd128(t.x)); else _mm_store_pd(p, _mm256_castpd256_pd128(t.x)); }
PEDAL_INLINE void store1(double* p, V t) { _mm_store_sd(p, _mm256_castpd256_pd128(t.x)); }
PEDAL_INLINE void storeLo2(double* p, V t) { _mm_storeu_pd(p, _mm256_castpd256_pd128(t.x)); }
PEDAL_INLINE void storeHi2(double* p, V t) { _mm_storeu_pd(p, _mm256_extractf128_pd(t.x, 1)); }
PEDAL_INLINE void store3(double* p, V t) { _mm_storeu_pd(p, _mm256_castpd256_pd128(t.x)); _mm_store_sd(p+2, _mm256_extractf128_pd(t.x, 1)); }
PEDAL_INLINE V invDet2(const double* a, const double* b, const double* d, const double* e) {
    const __m128d a2 = _mm_loadu_pd(a), b2 = _mm_loadu_pd(b), d2 = _mm_loadu_pd(d), e2 = _mm_loadu_pd(e);
    const __m128d m2 = _mm_div_pd(_mm_set1_pd(1.), _mm_fmsub_pd(a2, e2, _mm_mul_pd(b2, d2))); return _mm256_set_m128d(m2, m2);
}
PEDAL_INLINE V divPair(const double* a, const double* b) { const __m128d t2 = _mm_div_pd(_mm_loadu_pd(a), _mm_loadu_pd(b)); return _mm256_set_m128d(t2, t2); }

inline double hsum(V a) { const __m128d s = _mm_add_pd(_mm256_castpd256_pd128(a.x), _mm256_extractf128_pd(a.x, 1)); return _mm_cvtsd_f64(_mm_add_sd(s, _mm_unpackhi_pd(s, s))); }
inline double hmax(V a) { const __m128d s = _mm_max_pd(_mm256_castpd256_pd128(a.x), _mm256_extractf128_pd(a.x, 1)); return _mm_cvtsd_f64(_mm_max_sd(s, _mm_unpackhi_pd(s, s))); }

inline V expScale(V p, V z) { return _mm256_castsi256_pd(_mm256_add_epi64(_mm256_castpd_si256(p.x), _mm256_slli_epi64(_mm256_castpd_si256(z.x), 52))); }
inline void logSplit(V a, V& e, V& m) {
    const __m256i b = _mm256_castpd_si256(a.x), sh = _mm256_add_epi64(b, _mm256_set1_epi64x(0x00095F619980C433));
    e = V(_mm256_castsi256_pd(_mm256_or_si256(_mm256_srli_epi64(sh, 52), _mm256_set1_epi64x(0x4330000000000000))))-V(4503599627370496.+1023);
    m = _mm256_castsi256_pd(_mm256_sub_epi64(_mm256_add_epi64(b, _mm256_set1_epi64x(0x3FF0000000000000)), _mm256_and_si256(sh, _mm256_set1_epi64x(0xFFF0000000000000))));
}

#else   // ARM64 NEON: two 128-bit double pairs

inline uint64_t flushZero() {
#if defined(_MSC_VER)
    const uint64_t m = (uint64_t)_ReadStatusReg(ARM64_FPCR); _WriteStatusReg(ARM64_FPCR, (__int64)(m|(1ull<<24))); return m;
#else
    uint64_t m; __asm__ volatile("mrs %0, fpcr" : "=r"(m)); __asm__ volatile("msr fpcr, %0" :: "r"(m|(1ull<<24))); return m;
#endif
}
inline void restoreFloat(uint64_t m) {
#if defined(_MSC_VER)
    _WriteStatusReg(ARM64_FPCR, (__int64)m);
#else
    __asm__ volatile("msr fpcr, %0" :: "r"(m));
#endif
}

struct alignas(32) V {
    float64x2_t lo, hi;
    V() : lo(vdupq_n_f64(0.)), hi(vdupq_n_f64(0.)) {}
    V(float64x2_t a, float64x2_t b) : lo(a), hi(b) {}
    V(double a) : lo(vdupq_n_f64(a)), hi(vdupq_n_f64(a)) {}
    static V load(const double* p) { return {vld1q_f64(p), vld1q_f64(p+2)}; } void store(double* p) const { vst1q_f64(p, lo); vst1q_f64(p+2, hi); }
    static V any(const double* p) { return {vld1q_f64(p), vld1q_f64(p+2)}; } void put(double* p) const { vst1q_f64(p, lo); vst1q_f64(p+2, hi); }
};
inline V operator+(V a, V b) { return {vaddq_f64(a.lo, b.lo), vaddq_f64(a.hi, b.hi)}; }
inline V operator-(V a, V b) { return {vsubq_f64(a.lo, b.lo), vsubq_f64(a.hi, b.hi)}; }
inline V operator*(V a, V b) { return {vmulq_f64(a.lo, b.lo), vmulq_f64(a.hi, b.hi)}; }
inline V operator/(V a, V b) { return {vdivq_f64(a.lo, b.lo), vdivq_f64(a.hi, b.hi)}; }
inline V operator-(V a) { return {vnegq_f64(a.lo), vnegq_f64(a.hi)}; }
inline V fma(V a, V b, V c) { return {vfmaq_f64(c.lo, a.lo, b.lo), vfmaq_f64(c.hi, a.hi, b.hi)}; }
inline V fnma(V a, V b, V c) { return {vfmsq_f64(c.lo, a.lo, b.lo), vfmsq_f64(c.hi, a.hi, b.hi)}; }
inline V vmin(V a, V b) { return {vminq_f64(a.lo, b.lo), vminq_f64(a.hi, b.hi)}; }
inline V vmax(V a, V b) { return {vmaxq_f64(a.lo, b.lo), vmaxq_f64(a.hi, b.hi)}; }
inline V vsqrt(V a) { return {vsqrtq_f64(a.lo), vsqrtq_f64(a.hi)}; }
inline V vfloor(V a) { return {vrndmq_f64(a.lo), vrndmq_f64(a.hi)}; }
struct Index { int64_t x[4]; };
PEDAL_INLINE Index toIndex(V a) {
    const int64x2_t l = vcvtq_s64_f64(a.lo), h = vcvtq_s64_f64(a.hi);
    return {{vgetq_lane_s64(l, 0), vgetq_lane_s64(l, 1), vgetq_lane_s64(h, 0), vgetq_lane_s64(h, 1)}};
}
PEDAL_INLINE V gather(const double* t, const Index& i) { const double r[4] = {t[i.x[0]], t[i.x[1]], t[i.x[2]], t[i.x[3]]}; return V::load(r); }
inline V less(V a, V b) { return {vreinterpretq_f64_u64(vcltq_f64(a.lo, b.lo)), vreinterpretq_f64_u64(vcltq_f64(a.hi, b.hi))}; }
inline V equal(V a, V b) { return {vreinterpretq_f64_u64(vceqq_f64(a.lo, b.lo)), vreinterpretq_f64_u64(vceqq_f64(a.hi, b.hi))}; }
inline V pick(V mask, V yes, V no) { return {vbslq_f64(vreinterpretq_u64_f64(mask.lo), yes.lo, no.lo), vbslq_f64(vreinterpretq_u64_f64(mask.hi), yes.hi, no.hi)}; }
inline V operator&(V a, V b) { return {vreinterpretq_f64_u64(vandq_u64(vreinterpretq_u64_f64(a.lo), vreinterpretq_u64_f64(b.lo))), vreinterpretq_f64_u64(vandq_u64(vreinterpretq_u64_f64(a.hi), vreinterpretq_u64_f64(b.hi)))}; }
inline V operator|(V a, V b) { return {vreinterpretq_f64_u64(vorrq_u64(vreinterpretq_u64_f64(a.lo), vreinterpretq_u64_f64(b.lo))), vreinterpretq_f64_u64(vorrq_u64(vreinterpretq_u64_f64(a.hi), vreinterpretq_u64_f64(b.hi)))}; }
inline V operator^(V a, V b) { return {vreinterpretq_f64_u64(veorq_u64(vreinterpretq_u64_f64(a.lo), vreinterpretq_u64_f64(b.lo))), vreinterpretq_f64_u64(veorq_u64(vreinterpretq_u64_f64(a.hi), vreinterpretq_u64_f64(b.hi)))}; }
inline V vabs(V a) { return {vabsq_f64(a.lo), vabsq_f64(a.hi)}; }
inline int bits(V m) {
    const uint64x2_t a = vshrq_n_u64(vreinterpretq_u64_f64(m.lo), 63), b = vshrq_n_u64(vreinterpretq_u64_f64(m.hi), 63);
    return int(vgetq_lane_u64(a, 0) | (vgetq_lane_u64(a, 1) << 1) | (vgetq_lane_u64(b, 0) << 2) | (vgetq_lane_u64(b, 1) << 3));
}

struct Masks { alignas(32) unsigned long long keep[16][4]; alignas(32) uint8_t front[16][32]; };
inline constexpr Masks masks = [] {
    Masks t{};
    for (int m = 0; m < 16; m++) {
        int to = 0;
        for (int chosen = 1; chosen >= 0; chosen--) for (int l = 0; l < 4; l++) if ((m>>l&1) == chosen) {
            for (int b = 0; b < 8; b++) t.front[m][8*to+b] = (uint8_t)(8*l+b);
            to++;
        }
        for (int l = 0; l < 4; l++) t.keep[m][l] = m>>l&1 ? ~0ull : 0;
    }
    return t;
}();
inline V mask(int m) { return V::load((const double*)masks.keep[m]); }
struct Front { uint8x16_t lo, hi; };
inline Front front(int m) { return {vld1q_u8(masks.front[m]), vld1q_u8(masks.front[m]+16)}; }
PEDAL_INLINE V compress(V t, Front sh) {
    const uint8x16x2_t pair = {{vreinterpretq_u8_f64(t.lo), vreinterpretq_u8_f64(t.hi)}};
    return {vreinterpretq_f64_u8(vqtbl2q_u8(pair, sh.lo)), vreinterpretq_f64_u8(vqtbl2q_u8(pair, sh.hi))};
}

template<int C> PEDAL_INLINE V wide(const double* p) { if constexpr (C == 1) return V(*p); else { const float64x2_t q = vld1q_f64(p); return {q, q}; } }
PEDAL_INLINE void weave(V a, V b, double* y) { vst1q_f64(y, vzip1q_f64(a.lo, b.lo)); vst1q_f64(y+2, vzip2q_f64(a.lo, b.lo)); vst1q_f64(y+4, vzip1q_f64(a.hi, b.hi)); vst1q_f64(y+6, vzip2q_f64(a.hi, b.hi)); }
PEDAL_INLINE void weaveAdd(V a, V b, const double* base, double* y) { vst1q_f64(y, vaddq_f64(vzip1q_f64(a.lo, b.lo), vld1q_f64(base))); vst1q_f64(y+2, vaddq_f64(vzip2q_f64(a.lo, b.lo), vld1q_f64(base+2))); vst1q_f64(y+4, vaddq_f64(vzip1q_f64(a.hi, b.hi), vld1q_f64(base+4))); vst1q_f64(y+6, vaddq_f64(vzip2q_f64(a.hi, b.hi), vld1q_f64(base+6))); }
template<int C> PEDAL_INLINE void storeLow(double* p, V t) { if constexpr (C == 1) *p = vgetq_lane_f64(t.lo, 0); else vst1q_f64(p, t.lo); }
PEDAL_INLINE void store1(double* p, V t) { *p = vgetq_lane_f64(t.lo, 0); }
PEDAL_INLINE void storeLo2(double* p, V t) { vst1q_f64(p, t.lo); }
PEDAL_INLINE void storeHi2(double* p, V t) { vst1q_f64(p, t.hi); }
PEDAL_INLINE void store3(double* p, V t) { vst1q_f64(p, t.lo); p[2] = vgetq_lane_f64(t.hi, 0); }
PEDAL_INLINE V invDet2(const double* a, const double* b, const double* d, const double* e) {
    const float64x2_t a2 = vld1q_f64(a), b2 = vld1q_f64(b), d2 = vld1q_f64(d), e2 = vld1q_f64(e);
    const float64x2_t m2 = vdivq_f64(vdupq_n_f64(1.), vfmsq_f64(vmulq_f64(a2, e2), b2, d2)); return {m2, m2};
}
PEDAL_INLINE V divPair(const double* a, const double* b) { const float64x2_t t2 = vdivq_f64(vld1q_f64(a), vld1q_f64(b)); return {t2, t2}; }

inline double hsum(V a) { return vaddvq_f64(vaddq_f64(a.lo, a.hi)); }
inline double hmax(V a) { return vmaxvq_f64(vmaxq_f64(a.lo, a.hi)); }

inline V expScale(V p, V z) {
    return {vreinterpretq_f64_u64(vaddq_u64(vreinterpretq_u64_f64(p.lo), vshlq_n_u64(vreinterpretq_u64_f64(z.lo), 52))),
            vreinterpretq_f64_u64(vaddq_u64(vreinterpretq_u64_f64(p.hi), vshlq_n_u64(vreinterpretq_u64_f64(z.hi), 52)))};
}
inline void logSplit(V a, V& e, V& m) {
    const uint64x2_t off = vdupq_n_u64(0x00095F619980C433ull), expBias = vdupq_n_u64(0x4330000000000000ull), one = vdupq_n_u64(0x3FF0000000000000ull), hiMask = vdupq_n_u64(0xFFF0000000000000ull);
    const uint64x2_t bl = vreinterpretq_u64_f64(a.lo), bh = vreinterpretq_u64_f64(a.hi), shl = vaddq_u64(bl, off), shh = vaddq_u64(bh, off);
    e = V(vreinterpretq_f64_u64(vorrq_u64(vshrq_n_u64(shl, 52), expBias)), vreinterpretq_f64_u64(vorrq_u64(vshrq_n_u64(shh, 52), expBias)))-V(4503599627370496.+1023);
    m = {vreinterpretq_f64_u64(vsubq_u64(vaddq_u64(bl, one), vandq_u64(shl, hiMask))), vreinterpretq_f64_u64(vsubq_u64(vaddq_u64(bh, one), vandq_u64(shh, hiMask)))};
}

#endif

inline V vexp(V u) {
    u = vmax(u, -700.); const V magic = 6755399441055744., z = fma(u, 1.4426950408889634, magic), n = z-magic;
    const V r = fma(n, -1.90821492927058770002e-10, fma(n, -6.93147180369123816490e-1, u)), r2 = r*r, r4 = r2*r2;
    const V a = fma(r, 1.66666666666475782e-1, 4.99999999999545419e-1), b = fma(r, 8.33333335398467670e-3, 4.16666667865713269e-2);
    const V c = fma(r, 1.98412084047246780e-4, 1.38888390641519663e-3), d = fma(r, 2.76252441211290638e-6, 2.48678918795697714e-5);
    const V p = fma(fma(d, r4, fma(c, r2, b)), r4, fma(a, r2, r+V(1.)));
    return expScale(p, z);
}
inline V vlog(V a) {                                                       // a > 0, not denormal
    V e, m; logSplit(a, e, m);
    const V s = (m-V(1.))/(m+V(1.)), z = s*s, z2 = z*z;
    const V hi = fma(z, fma(z, 9.68172352989221663e-2, 1.10956770944680302e-1), 1.42858776963315198e-1);
    const V lo = fma(z, fma(z, 1.99999993961489653e-1, 3.33333333336898796e-1), 1.);
    return fma(e, .6931471805599453, V(2.)*s*fma(hi, z*z2, lo));
}
inline V vatan(V a) {                                                      // a >= 0; the constants are those of the Cephes library
    const V far = less(2.41421356237309505, a), mid = less(.66, a), one = 1.;
    const V x = pick(far, -one, pick(mid, a-one, a))/pick(far, a, pick(mid, a+one, one)), z = x*x;
    const V p = fma(fma(fma(fma(z, -8.750608600031904122785e-1, -1.615753718733365076637e1), z, -7.500855792314704667340e1), z, -1.228866684490136173410e2), z, -6.485021904942025371773e1);
    const V q = fma(fma(fma(fma(z+V(2.485846490142306297962e1), z, 1.650270098316988542046e2), z, 4.328810604942025371773e2), z, 4.853903996359136964868e2), z, 1.945506571482613964425e2);
    return pick(far, 1.5707963267948966, pick(mid, .7853981633974483, 0.))+fma(x*z, p/q, x);
}
}
