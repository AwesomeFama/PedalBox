// Four doubles at once (AVX2), with exp and log good to about 1e-13.
#pragma once
#include <immintrin.h>

namespace pedal {
struct V {
    __m256d x; V() : x(_mm256_setzero_pd()) {} V(__m256d a) : x(a) {} V(double a) : x(_mm256_set1_pd(a)) {}
    static V load(const double* p) { return _mm256_load_pd(p); } void store(double* p) const { _mm256_store_pd(p, x); }
};
inline V operator+(V a, V b) { return _mm256_add_pd(a.x, b.x); } inline V operator-(V a, V b) { return _mm256_sub_pd(a.x, b.x); }
inline V operator*(V a, V b) { return _mm256_mul_pd(a.x, b.x); } inline V operator/(V a, V b) { return _mm256_div_pd(a.x, b.x); }
inline V operator-(V a) { return _mm256_xor_pd(a.x, _mm256_set1_pd(-0.)); }
inline V fma(V a, V b, V c) { return _mm256_fmadd_pd(a.x, b.x, c.x); }     // a*b+c
inline V vmin(V a, V b) { return _mm256_min_pd(a.x, b.x); } inline V vmax(V a, V b) { return _mm256_max_pd(a.x, b.x); } inline V vsqrt(V a) { return _mm256_sqrt_pd(a.x); }
inline V less(V a, V b) { return _mm256_cmp_pd(a.x, b.x, _CMP_LT_OQ); } inline V pick(V mask, V yes, V no) { return _mm256_blendv_pd(no.x, yes.x, mask.x); }

inline V vexp(V u) {
    u = vmax(u, -700.); const V n = _mm256_round_pd((u*V(1.4426950408889634)).x, _MM_FROUND_TO_NEAREST_INT|_MM_FROUND_NO_EXC);
    const V r = fma(n, -1.90821492927058770002e-10, fma(n, -6.93147180369123816490e-1, u)), r2 = r*r, r4 = r2*r2;
    const V a = fma(r, 1/6., .5), b = fma(r, 1/120., 1/24.), c = fma(r, 1/5040., 1/720.), d = fma(r, 1/362880., 1/40320.), e = fma(r, 1/39916800., 1/3628800.);
    const V p = fma(fma(fma(e, r2, d), r4, fma(c, r2, b)), r4, fma(a, r2, r+V(1.)));
    return _mm256_castsi256_pd(_mm256_add_epi64(_mm256_castpd_si256(p.x), _mm256_slli_epi64(_mm256_cvtepi32_epi64(_mm256_cvtpd_epi32(n.x)), 52)));
}
inline V vlog(V a) {                                                       // a > 0, not denormal
    const __m256i b = _mm256_castpd_si256(a.x), top = _mm256_set1_epi64x(0x4330000000000000);
    V e = V(_mm256_castsi256_pd(_mm256_or_si256(_mm256_srli_epi64(b, 52), top)))-V(4503599627370496.+1023);
    V m = _mm256_castsi256_pd(_mm256_or_si256(_mm256_and_si256(b, _mm256_set1_epi64x(0xFFFFFFFFFFFFF)), _mm256_set1_epi64x(0x3FF0000000000000)));
    const V big = less(1.4142135623730951, m); m = pick(big, m*V(.5), m); e = pick(big, e+V(1.), e);
    const V s = (m-V(1.))/(m+V(1.)), z = s*s, z2 = z*z, z4 = z2*z2;
    const V p = fma(fma(fma(z, 1/15., 1/13.), z2, fma(z, 1/11., 1/9.)), z4, fma(fma(z, 1/7., 1/5.), z2, fma(z, 1/3., 1.)));
    return fma(e, .6931471805599453, V(2.)*s*p);
}
inline V vatan(V a) {                                                      // a >= 0; the constants are those of the Cephes library
    const V far = less(2.41421356237309505, a), mid = less(.66, a), one = 1., x = pick(far, V(-1.)/vmax(a, .1), pick(mid, (a-one)/(a+one), a)), z = x*x;
    const V p = fma(fma(fma(fma(z, -8.750608600031904122785e-1, -1.615753718733365076637e1), z, -7.500855792314704667340e1), z, -1.228866684490136173410e2), z, -6.485021904942025371773e1);
    const V q = fma(fma(fma(fma(z+V(2.485846490142306297962e1), z, 1.650270098316988542046e2), z, 4.328810604912902668951e2), z, 4.853903996359136964868e2), z, 1.945506571482613964425e2);
    return pick(far, 1.5707963267948966, pick(mid, .7853981633974483, 0.))+fma(x*z, p/q, x);
}
}
