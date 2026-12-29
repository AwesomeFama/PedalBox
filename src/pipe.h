// Shared outer oversampling filter and lock-free anti-SMT worker pool for multi-slot 192/384 kHz pipelining.
#pragma once
#include "engine.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <thread>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <pthread/qos.h>
#include <sys/sysctl.h>
#elif defined(__linux__)
#include <pthread.h>
#endif

namespace pipeline {

// Polyphase Kaiser FIR matching Circuit::filters() in src/engine.h bit-for-bit.
// Handles over == 1 (passthrough, 0 latency) and over = 2, 4, 8 (31 host samples latency).
struct OuterFilter {
    static constexpr int TAPS = pedal::TAPS, OVER = pedal::OVER;
    int over = 4;
    alignas(32) double up[OVER][TAPS] = {};
    alignas(32) double down[OVER * TAPS] = {};
    alignas(32) double hist[2][2 * TAPS + 4] = {};
    alignas(32) double lowbuf[2][2 * OVER * TAPS + 4] = {};
    int hp = 0, lp = 0;

    void init(int ov) {
        over = std::clamp(ov, 1, OVER);
        if (over > 1) {
            const int n = TAPS * over;
            std::vector<double> f(n); double sum = 0;
            auto bessel = [](double x) {
                double s = 1, t = 1;
                for (int k = 1; k < 40; k++) { t *= x * x / (4. * k * k); s += t; }
                return s;
            };
            for (int k = 0; k < n; k++) {
                const double t = (k - (n - 1) / 2.) / over * .99, w = 2. * k / (n - 1) - 1, x = 3.14159265358979323846 * t;
                f[k] = (std::abs(x) < 1e-9 ? 1 : std::sin(x) / x) * bessel(8 * std::sqrt(std::max(1 - w * w, 0.)));
                sum += f[k];
            }
            for (double& x : f) x /= sum;
            for (int k = 0; k < n; k++) down[k] = f[n - 1 - k];
            for (int k = 0; k < over; k++) for (int j = 0; j < TAPS; j++) up[k][j] = f[k + (TAPS - 1 - j) * over] * over;
        }
        reset(0, 0);
    }

    int latency() const { return over == 1 ? 0 : TAPS - 1; }

    void reset(double dcL = 0, double dcR = 0) {
        memset(hist, 0, sizeof hist);
        for (int i = 0; i < 2 * OVER * TAPS + 4; i++) { lowbuf[0][i] = dcL; lowbuf[1][i] = dcR; }
        hp = lp = 0;
    }

    static double dot(const double* a, const double* b, int n) {
        pedal::V s, t, u, v;
        for (int k = 0; k < n; k += 16) {
            s = pedal::fma(pedal::V::any(a + k), pedal::V::any(b + k), s);
            t = pedal::fma(pedal::V::any(a + k + 4), pedal::V::any(b + k + 4), t);
            u = pedal::fma(pedal::V::any(a + k + 8), pedal::V::any(b + k + 8), u);
            v = pedal::fma(pedal::V::any(a + k + 12), pedal::V::any(b + k + 12), v);
        }
        return pedal::hsum((s + t) + (u + v));
    }

    static void dot2(const double* a, const double* b0, const double* b1, int n, double& y0, double& y1) {
        pedal::V s0, t0, s1, t1;
        for (int k = 0; k < n; k += 8) {
            const pedal::V f0 = pedal::V::load(a + k), f1 = pedal::V::load(a + k + 4);
            s0 = pedal::fma(f0, pedal::V::any(b0 + k), s0); s1 = pedal::fma(f0, pedal::V::any(b1 + k), s1);
            t0 = pedal::fma(f1, pedal::V::any(b0 + k + 4), t0); t1 = pedal::fma(f1, pedal::V::any(b1 + k + 4), t1);
        }
        y0 = pedal::hsum(s0 + t0); y1 = pedal::hsum(s1 + t1);
    }

    void upsample(const double* inL, const double* inR, int n, bool stereoIn, double* outL, double* outR) {
        if (over == 1) {
            for (int i = 0; i < n; i++) { outL[i] = inL[i]; outR[i] = stereoIn ? inR[i] : inL[i]; }
            return;
        }
        for (int i = 0; i < n; i++) {
            hist[0][hp] = hist[0][hp + TAPS] = inL[i];
            if (stereoIn) hist[1][hp] = hist[1][hp + TAPS] = inR[i];
            hp = (hp + 1) & (TAPS - 1);
            for (int k = 0; k < over; k++) {
                const int idx = i * over + k;
                if (stereoIn) dot2(up[k], hist[0] + hp, hist[1] + hp, TAPS, outL[idx], outR[idx]);
                else { const double v = dot(up[k], hist[0] + hp, TAPS); outL[idx] = outR[idx] = v; }
            }
        }
    }

    void downsample(const double* inL, const double* inR, int n, bool stereoOut, double* outL, double* outR) {
        if (over == 1) {
            for (int i = 0; i < n; i++) { outL[i] = inL[i]; outR[i] = stereoOut ? inR[i] : inL[i]; }
            return;
        }
        const int L = TAPS * over;
        for (int i = 0; i < n; i++) {
            for (int k = 0; k < over; k++) {
                const int idx = i * over + k;
                lowbuf[0][lp] = lowbuf[0][lp + L] = inL[idx];
                if (stereoOut) lowbuf[1][lp] = lowbuf[1][lp + L] = inR[idx];
                if (++lp == L) lp = 0;
            }
            if (stereoOut) {
                dot2(down, lowbuf[0] + lp, lowbuf[1] + lp, L, outL[i], outR[i]);
            } else {
                const double y0 = dot(down, lowbuf[0] + lp, L);
                outL[i] = outR[i] = y0;
            }
        }
    }
};

// CPU physical-core topology for avoiding Windows SMT sibling co-scheduling without pinning the DAW audio thread.
struct Topology {
    int physCount = 1;
#ifdef _WIN32
    DWORD_PTR allMask = 0;
    DWORD_PTR coreMaskOf[64] = {};
    DWORD_PTR physMasks[64] = {};
#endif

    Topology() {
#ifdef _WIN32
        DWORD_PTR sysMask = 0;
        GetProcessAffinityMask(GetCurrentProcess(), &allMask, &sysMask);
        DWORD len = 0;
        GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &len);
        std::vector<char> buf(len);
        int count = 0;
        if (len && GetLogicalProcessorInformationEx(RelationProcessorCore, (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)buf.data(), &len)) {
            for (DWORD off = 0; off < len;) {
                auto* info = (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)(buf.data() + off);
                if (info->Relationship == RelationProcessorCore && info->Processor.GroupCount > 0) {
                    const DWORD_PTR m = (DWORD_PTR)info->Processor.GroupMask[0].Mask & allMask;
                    if (m && count < 64) {
                        physMasks[count++] = m;
                        for (int b = 0; b < 64; b++) if (m & (DWORD_PTR(1) << b)) coreMaskOf[b] = m;
                    }
                }
                off += info->Size;
            }
        }
        physCount = std::max(count, 1);
#elif defined(__APPLE__)
        int n = 0; size_t sz = sizeof n;
        if (sysctlbyname("hw.physicalcpu", &n, &sz, nullptr, 0) == 0 && n > 0) physCount = n;
        else physCount = std::max(1, (int)std::thread::hardware_concurrency());
#else
        const int hw = (int)std::thread::hardware_concurrency();
        physCount = std::max(1, hw >= 4 ? hw / 2 : hw);
#endif
    }

#ifdef _WIN32
    // Partition physical cores other than the caller's physical core into `buckets` disjoint non-empty affinity masks.
    // Guarantees neither worker collides with the DAW audio thread's physical core OR with another worker's physical core.
    DWORD_PTR sliceMask(DWORD callerCpu, int bucket, int buckets) const {
        const DWORD_PTR callerCore = coreMaskOf[callerCpu & 63];
        if (physCount <= 1 || !allMask) return allMask;
        DWORD_PTR out = 0;
        int idx = 0;
        for (int i = 0; i < physCount; i++) {
            if (physMasks[i] == callerCore) continue;
            if ((idx % std::max(buckets, 1)) == bucket) out |= physMasks[i];
            idx++;
        }
        return out ? out : ((allMask & ~callerCore) ? (allMask & ~callerCore) : allMask);
    }
#endif
};

inline const Topology& topology() {
    static const Topology t;
    return t;
}

// Lock-free process-wide worker pool.
// Never spawns more than min(physCores - 1, MAX_WORKERS) threads across all plugin instances in the DAW.
// If all workers are busy (heavy multi-track mix), tryClaim() returns nullptr and the caller runs inline without blocking.
class Pool {
public:
    static constexpr int MAX_WORKERS = 4;

    struct Worker {
        alignas(64) std::atomic<bool> claimed{false};
        alignas(64) std::atomic<uint64_t> jobSeq{0};
        alignas(64) std::atomic<uint64_t> doneSeq{0};
        std::atomic<bool> started{false}, quit{false};

        alignas(64) void (*fn)(void*) = nullptr;
        void* ctx = nullptr;
        uint64_t pendingSeq = 0;
#ifdef _WIN32
        DWORD_PTR activeMask = 0;
#endif
        std::thread th;

        void ensureStarted() {
            if (started.load(std::memory_order_acquire)) return;
            // Only called while `claimed` is held exclusively by this caller.
            started.store(true, std::memory_order_release);
            th = std::thread([this] { loop(); });
        }

        void submit(void (*f)(void*), void* c, uint64_t affinityMask = 0) {
            ensureStarted();
            fn = f; ctx = c;
#ifdef _WIN32
            if (affinityMask && (DWORD_PTR)affinityMask != activeMask) {
                activeMask = (DWORD_PTR)affinityMask;
                SetThreadAffinityMask(th.native_handle(), activeMask);
            }
#else
            (void)affinityMask;
#endif
            pendingSeq = jobSeq.load(std::memory_order_relaxed) + 1;
            jobSeq.store(pendingSeq, std::memory_order_release);
            jobSeq.notify_one();
        }

        void finish() {
            for (;;) {
                const uint64_t cur = doneSeq.load(std::memory_order_acquire);
                if (cur >= pendingSeq) break;
                doneSeq.wait(cur, std::memory_order_acquire);
            }
            claimed.store(false, std::memory_order_release);
        }

        void stop() {
            if (!started.load(std::memory_order_acquire)) return;
            quit.store(true, std::memory_order_release);
            jobSeq.fetch_add(1, std::memory_order_release);
            jobSeq.notify_one();
            if (th.joinable()) th.join();
        }

    private:
        void loop() {
#ifdef _WIN32
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
            using SetFn = HANDLE(WINAPI*)(LPCWSTR, LPDWORD);
            using RevFn = BOOL(WINAPI*)(HANDLE);
            static HMODULE mod = LoadLibraryW(L"avrt.dll");
            HANDLE mmcss = nullptr; RevFn rev = nullptr;
            if (mod) {
                if (auto setFn = (SetFn)GetProcAddress(mod, "AvSetMmThreadCharacteristicsW")) {
                    DWORD idx = 0; mmcss = setFn(L"Pro Audio", &idx);
                }
                rev = (RevFn)GetProcAddress(mod, "AvRevertMmThreadCharacteristics");
            }
#elif defined(__APPLE__)
            pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
#endif
            pedal::flushZero();
            uint64_t seen = 0;
            for (;;) {
                while (jobSeq.load(std::memory_order_acquire) == seen) {
                    if (quit.load(std::memory_order_acquire)) goto bye;
                    jobSeq.wait(seen, std::memory_order_acquire);
                }
                if (quit.load(std::memory_order_acquire)) break;
                seen = jobSeq.load(std::memory_order_acquire);
                if (fn) fn(ctx);
                doneSeq.store(seen, std::memory_order_release);
                doneSeq.notify_one();
            }
        bye:
#ifdef _WIN32
            if (mmcss && rev) rev(mmcss);
#endif
            return;
        }
    };

    static Pool& global() {
        static Pool p;
        return p;
    }

    int capacity() const { return count; }

    Worker* tryClaim() {
        for (int i = 0; i < count; i++) {
            bool expected = false;
            if (workers[i].claimed.compare_exchange_strong(expected, true, std::memory_order_acquire, std::memory_order_relaxed))
                return &workers[i];
        }
        return nullptr;
    }

    void releaseUnstarted(Worker* w) {
        if (w) w->claimed.store(false, std::memory_order_release);
    }

private:
    int count = 0;
    Worker workers[MAX_WORKERS];

    Pool() {
        count = std::clamp(topology().physCount - 1, 0, MAX_WORKERS);
    }
    ~Pool() {
        for (int i = 0; i < count; i++) workers[i].stop();
    }
};

} // namespace pipeline
