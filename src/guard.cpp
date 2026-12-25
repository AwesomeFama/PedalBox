// The first code that runs when the plugin is loaded. The rest is built for AVX2 and would crash the host on a processor without it,
// even while its globals are set up, so this comes before that and says no: the host then just reports that the plugin did not load.
// build.py builds this file alone without /arch:AVX2. Nothing from the standard library here: the linker could pick its AVX2 copy.
#include <windows.h>
#include <intrin.h>

extern "C" BOOL WINAPI _DllMainCRTStartup(HINSTANCE, DWORD, LPVOID);

__declspec(noinline) __declspec(safebuffers) static bool able() {          // safebuffers: the stack check is not set up yet
#ifdef PRETEND_OLD                                                         // for host.py processor
    return false;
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
