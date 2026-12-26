// Four doubles at once (AVX2), with exp and log good to about 1e-13.
#pragma once
#include <immintrin.h>

namespace pedal {
struct V {
    __m256d x; V() : x(_mm256_setzero_pd()) {} V(__m256d a) : x(a) {} V(double a) : x(_mm256_set1_pd(a)) {}
    static V load(const double* p) { return _mm256_load_pd(p); } void store(double* p) const { _mm256_store_pd(p, x); }
    static V any(const double* p) { return _mm256_loadu_pd(p); } void put(double* p) const { _mm256_storeu_pd(p, x); }   // wherever p points
};
inline V operator+(V a, V b) { return _mm256_add_pd(a.x, b.x); } inline V operator-(V a, V b) { return _mm256_sub_pd(a.x, b.x); }
inline V operator*(V a, V b) { return _mm256_mul_pd(a.x, b.x); } inline V operator/(V a, V b) { return _mm256_div_pd(a.x, b.x); }
inline V operator-(V a) { return _mm256_xor_pd(a.x, _mm256_set1_pd(-0.)); }
inline V fma(V a, V b, V c) { return _mm256_fmadd_pd(a.x, b.x, c.x); }     // a*b+c
inline V vmin(V a, V b) { return _mm256_min_pd(a.x, b.x); } inline V vmax(V a, V b) { return _mm256_max_pd(a.x, b.x); } inline V vsqrt(V a) { return _mm256_sqrt_pd(a.x); }
inline V less(V a, V b) { return _mm256_cmp_pd(a.x, b.x, _CMP_LT_OQ); } inline V pick(V mask, V yes, V no) { return _mm256_blendv_pd(no.x, yes.x, mask.x); }
inline V operator&(V a, V b) { return _mm256_and_pd(a.x, b.x); } inline V operator|(V a, V b) { return _mm256_or_pd(a.x, b.x); } inline V operator^(V a, V b) { return _mm256_xor_pd(a.x, b.x); }
inline V fnma(V a, V b, V c) { return _mm256_fnmadd_pd(a.x, b.x, c.x); }   // c-a*b
inline V vabs(V a) { return _mm256_andnot_pd(_mm256_set1_pd(-0.), a.x); } inline int bits(V mask) { return _mm256_movemask_pd(mask.x); }

// Masks for every choice of the four numbers, and the shuffles that move the chosen ones to the front.
struct Masks { alignas(32) unsigned long long keep[16][4]; alignas(32) int front[16][8]; };
inline constexpr Masks masks = [] {
    Masks t{}; for (int m = 0; m < 16; m++) { int to = 0; for (int chosen = 1; chosen >= 0; chosen--) for (int l = 0; l < 4; l++) if ((m>>l&1) == chosen) { t.front[m][2*to] = 2*l; t.front[m][2*to+1] = 2*l+1; to++; } for (int l = 0; l < 4; l++) t.keep[m][l] = m>>l&1 ? ~0ull : 0; }
    return t;
}();
inline V mask(int m) { return V::load((const double*)masks.keep[m]); }
inline __m256i front(int m) { return _mm256_load_si256((const __m256i*)masks.front[m]); }

// One number of each of C sides, filled into a vector; and the left and the right sides' numbers laid out in turn.
template<int C> __forceinline V wide(const double* p) { if constexpr (C == 1) return _mm256_broadcast_sd(p); else return _mm256_broadcast_pd((const __m128d*)p); }
__forceinline void weave(V a, V b, double* y) { const __m256d l = _mm256_unpacklo_pd(a.x, b.x), h = _mm256_unpackhi_pd(a.x, b.x); _mm256_storeu_pd(y, _mm256_permute2f128_pd(l, h, 0x20)); _mm256_storeu_pd(y+4, _mm256_permute2f128_pd(l, h, 0x31)); }

inline double hsum(V a) { const __m128d s = _mm_add_pd(_mm256_castpd256_pd128(a.x), _mm256_extractf128_pd(a.x, 1)); return _mm_cvtsd_f64(_mm_add_sd(s, _mm_unpackhi_pd(s, s))); }
inline double hmax(V a) { const __m128d s = _mm_max_pd(_mm256_castpd256_pd128(a.x), _mm256_extractf128_pd(a.x, 1)); return _mm_cvtsd_f64(_mm_max_sd(s, _mm_unpackhi_pd(s, s))); }

inline V vexp(V u) {
    u = vmax(u, -700.); const V magic = 6755399441055744., z = fma(u, 1.4426950408889634, magic), n = z-magic;
    const V r = fma(n, -1.90821492927058770002e-10, fma(n, -6.93147180369123816490e-1, u)), r2 = r*r, r4 = r2*r2;
    const V a = fma(r, 1.66666666666475782e-1, 4.99999999999545419e-1), b = fma(r, 8.33333335398467670e-3, 4.16666667865713269e-2);
    const V c = fma(r, 1.98412084047246780e-4, 1.38888390641519663e-3), d = fma(r, 2.76252441211290638e-6, 2.48678918795697714e-5);
    const V p = fma(fma(d, r4, fma(c, r2, b)), r4, fma(a, r2, r+V(1.)));
    return _mm256_castsi256_pd(_mm256_add_epi64(_mm256_castpd_si256(p.x), _mm256_slli_epi64(_mm256_castpd_si256(z.x), 52)));
}
inline V vlog(V a) {                                                       // a > 0, not denormal
    const __m256i b = _mm256_castpd_si256(a.x), sh = _mm256_add_epi64(b, _mm256_set1_epi64x(0x00095F619980C433));
    const V e = V(_mm256_castsi256_pd(_mm256_or_si256(_mm256_srli_epi64(sh, 52), _mm256_set1_epi64x(0x4330000000000000))))-V(4503599627370496.+1023);
    const V m = _mm256_castsi256_pd(_mm256_sub_epi64(_mm256_add_epi64(b, _mm256_set1_epi64x(0x3FF0000000000000)), _mm256_and_si256(sh, _mm256_set1_epi64x(0xFFF0000000000000))));
    const V s = (m-V(1.))/(m+V(1.)), z = s*s, z2 = z*z;
    const V hi = fma(z, fma(z, 9.68172352989221663e-2, 1.10956770944680302e-1), 1.42858776963315198e-1);
    const V lo = fma(z, fma(z, 1.99999993961489653e-1, 3.33333333336898796e-1), 1.);
    return fma(e, .6931471805599453, V(2.)*s*fma(hi, z*z2, lo));
}
inline V vatan(V a) {                                                      // a >= 0; the constants are those of the Cephes library
    const V far = less(2.41421356237309505, a), mid = less(.66, a), one = 1.;
    const V x = pick(far, -one, pick(mid, a-one, a))/pick(far, a, pick(mid, a+one, one)), z = x*x;
    const V p = fma(fma(fma(fma(z, -8.750608600031904122785e-1, -1.615753718733365076637e1), z, -7.500855792314704667340e1), z, -1.228866684490136173410e2), z, -6.485021904942025371773e1);
    const V q = fma(fma(fma(fma(z+V(2.485846490142306297962e1), z, 1.650270098316988542046e2), z, 4.328810604912902668951e2), z, 4.853903996359136964868e2), z, 1.945506571482613964425e2);
    return pick(far, 1.5707963267948966, pick(mid, .7853981633974483, 0.))+fma(x*z, p/q, x);
}
}
