// The first code that runs when the plugin is loaded on x86-64. The rest is built for AVX2 and would crash the host on a processor without it,
// even while its globals are set up on Windows, so this comes before that and says no: the host then just reports that the plugin did not load.
// build.py builds this file alone without AVX2 flags. Nothing from the standard library here: the linker could pick its AVX2 copy.
#ifdef _WIN32
#include <windows.h>
#include <intrin.h>

extern "C" BOOL WINAPI _DllMainCRTStartup(HINSTANCE, DWORD, LPVOID);

__declspec(noinline) __declspec(safebuffers) static bool able() {          // safebuffers: the stack check is not set up yet
#if defined(PRETEND_OLD)                                                   // for host.py processor
    return false;
#elif defined(_M_ARM64)
    return true;
#else
    int r[4]; __cpuid(r, 0); if (r[0] < 7) return false;
    __cpuid(r, 1); constexpr int NEED = 1<<12|1<<27|1<<28; if ((r[2] & NEED) != NEED) return false;   // FMA, OSXSAVE, AVX
    if ((_xgetbv(0) & 6) != 6) return false;                               // Windows keeps the wide registers
    __cpuidex(r, 7, 0); constexpr int ALSO = 1<<3|1<<5|1<<8; return (r[1] & ALSO) == ALSO;   // BMI1, AVX2, BMI2
#endif
}

extern "C" __declspec(safebuffers) BOOL WINAPI guard(HINSTANCE dll, DWORD why, LPVOID more) {
    if (why == DLL_PROCESS_ATTACH && !able()) return FALSE;
    return _DllMainCRTStartup(dll, why, more);
}
#else
#if defined(__x86_64__)
#include <cpuid.h>
#endif

extern "C" bool pedal_cpu_able() {
#if defined(PRETEND_OLD)
    return false;
#elif defined(__x86_64__)
    unsigned a = 0, b = 0, c = 0, d = 0;
    if (__get_cpuid_max(0, nullptr) < 7) return false;
    __cpuid(1, a, b, c, d); constexpr unsigned NEED = 1u<<12|1u<<27|1u<<28; if ((c & NEED) != NEED) return false;   // FMA, OSXSAVE, AVX
    unsigned xlo = 0, xhi = 0; __asm__ volatile("xgetbv" : "=a"(xlo), "=d"(xhi) : "c"(0));
    if ((xlo & 6u) != 6u) return false;                                    // OS keeps the wide registers
    __cpuid_count(7, 0, a, b, c, d); constexpr unsigned ALSO = 1u<<3|1u<<5|1u<<8; return (b & ALSO) == ALSO;   // BMI1, AVX2, BMI2
#else
    return true;                                                           // ARM64 always has NEON and FP64
#endif
}
#endif
