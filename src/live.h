// The guitar as the measuring program in impedance/ finds it while it is played: the line between the two programs, and the filter that takes the measuring tones out of the sound.
#pragma once
#include "box.h"                                                           // before windows.h, whose macros it does not survive
#include <atomic>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cstdlib>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace live {
enum Mode : uint32_t { NOTHING, PLAYING, SWEEPING };                       // no program; the guitar can be played and its knobs are followed; loud tones all over, for the calibration

// --- The line -------------------------------------------------------------------------------------
// A small piece of memory that both programs open by name; whichever comes first makes it. impedance/link.py writes the same layout.
struct Block {
    uint32_t version, turn, beat, mode, serial, spare;                     // turn: odd while the numbers change; beat: goes on as long as the program lives; serial: another one for every guitar measured
    double henry, ohms, farads, pots, loss, iron, edge, heardOhms, heardFarads, volume, tone;
};
static_assert(sizeof(Block) == 112);
constexpr uint32_t VERSION = 0x31474250;                                   // "PBG1"

// Open for as long as the plugin is loaded. PEDALBOX_LINK gives it another name, so that a check does not talk to a plugin that somebody plays.
inline const volatile Block* block() {
    static const volatile Block* at = []() -> const volatile Block* {
#ifdef _WIN32
        wchar_t name[128]; const DWORD n = GetEnvironmentVariableW(L"PEDALBOX_LINK", name, 128); const HANDLE h = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, 4096, n && n < 128 ? name : L"Local\\PedalBoxGuitar");
        return h ? (const volatile Block*)MapViewOfFile(h, FILE_MAP_READ, 0, 0, sizeof(Block)) : nullptr;
#else
        const char* env = std::getenv("PEDALBOX_LINK");
        std::string name = env && *env ? env : "/PedalBoxGuitar";
        if (name[0] != '/') name = "/" + name;
        for (char& c : name) if (c == '\\') c = '_';
        const int fd = shm_open(name.c_str(), O_CREAT|O_RDWR, 0600);
        if (fd < 0) return nullptr;
        if (ftruncate(fd, 4096) != 0) { close(fd); return nullptr; }
        void* p = mmap(nullptr, sizeof(Block), PROT_READ, MAP_SHARED, fd, 0);
        close(fd);
        return p == MAP_FAILED ? nullptr : (const volatile Block*)p;
#endif
    }();
    return at;
}
// Never waits. False when nobody has written there, or while somebody writes.
inline bool read(Block& b) {
    const volatile Block* s = block(); if (!s) return false;
    for (int k = 0; k < 4; k++) {
        const uint32_t turn = s->turn; if (turn & 1) continue;
        std::atomic_thread_fence(std::memory_order_acquire);
        for (size_t i = 0; i < sizeof b/8; i++) ((uint64_t*)&b)[i] = ((const volatile uint64_t*)s)[i];
        std::atomic_thread_fence(std::memory_order_acquire);
        if (s->turn == turn) return b.version == VERSION && b.mode <= SWEEPING;
    }
    return false;
}
// A guitar the engine can work with. The limits are those of the program's fit, with some room.
inline bool sound(const Block& b) {
    auto in = [](double x, double low, double high) { return x >= low && x <= high; };   // no number at all is not in either
    return b.serial && in(b.henry, .04, 100) && in(b.ohms, 50, 3e5) && in(b.farads, pedal::Pickup::WINDINGS, 1e-7) && in(b.pots, 1e3, 1e7) && in(b.loss, 0, 1e-3) && in(b.iron, 0, .95) && in(b.edge, 100, 1e6) && in(b.heardOhms, 1e4, 1e8) && in(b.heardFarads, 0, 1e-7) && in(b.volume, 0, 1) && in(b.tone, 0, 1);
}
inline pedal::Pickup guitar(const Block& b) { return {b.henry, b.ohms, b.farads, b.pots, b.volume, b.tone, true, b.loss, b.iron, b.edge, b.heardOhms, b.heardFarads}; }

// Listens to the line. A program that ended without a word leaves its last ones there, so only a beat that moves counts, and for a second at most.
class Ear {
public:
    // What is on the line now; milliseconds by any clock. NOTHING also for a guitar that makes no sense.
    Mode hear(Block& b, uint64_t now) {
        if (Block n; read(n)) { if (!known || n.beat != beat) { alive = known; since = now; } known = true; beat = n.beat; last = n; }
        b = last; return !alive || now-since > 1000 ? alive = false, NOTHING : b.mode == PLAYING && !sound(b) ? NOTHING : (Mode)b.mode;
    }
private:
    Block last = {}; uint32_t beat = 0; uint64_t since = 0; bool known = false, alive = false;
};

// --- The nose -------------------------------------------------------------------------------------
// Finds the tones in the sound itself: a recorded guitar still has them when it is played back or rendered, long after the program that made them has ended.
// Two of the high tones have to stand far above what is around them, twice in a row. A guitar has next to nothing up there, and noise is as loud beside them.
// A recording made at 88 kHz or more and rendered at less has lost one of the two, and is not recognized.
class Nose {
public:
    void open(double rate) {
        static const double AT[2][6] = {{17000, 19500, 17500, 18250, 18750, 20250}, {21000, 27000, 22000, 24000, 25500, 28500}};   // two tones, and four places beside them; the second row is for 88 kHz and up
        n = int(std::lround(.02*rate)); sets = rate >= 88000 ? 2 : rate > 42000 ? 1 : 0; turn.assign(size_t(n)*sets*12, 0.f); const double circle = 6.283185307179586;
        for (int i = 0; i < n; i++) for (int k = 0; k < sets*6; k++) { const double w = (1-std::cos(circle*(i+.5)/n))/n, a = circle*AT[k/6][k%6]*i/rate; turn[(size_t(i)*sets*6+k)*2] = float(w*std::cos(a)); turn[(size_t(i)*sets*6+k)*2+1] = float(w*std::sin(a)); }
        lasts = int(5*rate); clear();
    }
    void clear() { memset(sum, 0, sizeof sum); at = left = 0; for (int s = 0; s < 2; s++) for (int q = 0; q < 2; q++) row[s][q] = 0; }
    // Whether the tones are there, or were a moment ago. x: up to two sides, `sides` of which count.
    bool operator()(const double (*x)[box::STEP], int sides, int count) {
        if (!sets) return false; left = std::max(left-count, 0);
        for (int k = 0; k < count; k++) {
            const float* t = &turn[size_t(at)*sets*12]; for (int s = 0; s < sides; s++) { const float v = (float)x[s][k]; for (int i = 0; i < sets*12; i++) sum[s][i] += v*t[i]; }
            if (++at < n) continue;
            for (int s = 0; s < 2; s++) for (int q = 0; q < sets; q++) {
                double p[6]; for (int i = 0; i < 6; i++) { const double a = sum[s][q*12+2*i], b = sum[s][q*12+2*i+1]; p[i] = a*a+b*b; }
                row[s][q] = std::min(p[0], p[1]) > 5*(p[2]+p[3]+p[4]+p[5])+1e-13 ? row[s][q]+1 : 0; if (row[s][q] >= 2) left = lasts;
            }
            memset(sum, 0, sizeof sum); at = 0;
        }
        return left > 0;
    }
private:
    std::vector<float> turn; float sum[2][24] = {}; int n = 0, sets = 0, at = 0, left = 0, lasts = 0, row[2][2] = {};   // row: how many times in a row the tones were found; left: samples until they count as gone
};

// --- The filter -----------------------------------------------------------------------------------
// The tones are at 21.9 and 34.4 Hz and above 17 kHz. Above 14 kHz everything goes, 60 dB down from 16.4 kHz on at any rate.
// Below, two notches of 3 Hz leave the guitar alone, bass and phase. But a knob that is turned makes the low tones swell in an instant, up to twenty times, and notches as narrow let that through:
// then a steep high-pass at 60 Hz takes over. Something below 36 Hz gives it away once it reaches a third of the rest; the attack of a played note stays below that, or little above.
class Sieve {
public:
    void open(double rate) {
        const double pi = 3.14159265358979323846; auto bend = [&](double hertz) { return 1/std::tan(pi*hertz/rate); };
        static const double TOP[4][3] = {{4.57463, .851911, .271991}, {1.75412, .519715, .618618}, {1.30959, .22817, .909255}, {1.19144, .0606531, 1.03652}}, BOTTOM[2][3] = {{.41484, 1.09406, 1.30557}, {.624354, .203578, .867571}}, UNDER[2][3] = {{4.72519, 1.34612, .74691}, {2.06621, .424844, 1.29098}};   // elliptic, for 1 rad/s: the zero's place, and s and 1 of the poles
        for (int k = 0; k < 4; k++) top[k] = Stage(bend(14000), 1, 0, TOP[k][0]*TOP[k][0], TOP[k][1], TOP[k][2]).level(k ? 1 : .98855309465693884, 1);
        for (int k = 0; k < 2; k++) { const double f = k ? 34.375 : 21.875; notch[k] = Stage(bend(f), 1, 0, 1, 3/f, 1); bottom[k] = Stage(bend(60), 1, 0, BOTTOM[k][0]*BOTTOM[k][0], BOTTOM[k][1], BOTTOM[k][2]).level(1, -1); under[k] = Stage(bend(36), 1, 0, UNDER[k][0]*UNDER[k][0], UNDER[k][1], UNDER[k][2]).level(1, 1); }
        bottom[2] = Stage::first(bend(60), 1.55927); fall = std::exp(-1/(.1*rate)); fast = 1-std::exp(-1/(.003*rate)); slow = 1-std::exp(-1/(.1*rate)); clear();
    }
    void clear() { memset(kept, 0, sizeof kept); for (int s = 0; s < 2; s++) loud[s] = low[s] = turning[s] = 0; }
    double operator()(int side, double x) {
        double (*z)[2] = kept[side]; for (int k = 0; k < 4; k++) x = top[k](x, z[k]);
        double a = x, b = x; for (int k = 0; k < 2; k++) a = notch[k](a, z[4+k]); for (int k = 0; k < 3; k++) b = bottom[k](b, z[6+k]);
        const double u = under[1](under[0](a, z[9]), z[10]); loud[side] = std::max(std::abs(a), loud[side]*fall); low[side] = std::max(std::abs(u), low[side]*fall);
        const double want = std::clamp((low[side]/(loud[side]+1e-5)-.3)/.3, 0., 1.); double& w = turning[side]; w += (want-w)*(want > w ? fast : slow); return a+w*(b-a);
    }
private:
    struct Stage {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0; Stage() {}
        Stage(double c, double n2, double n1, double n0, double d1, double d0) { const double g = c*c+d1*c+d0; b0 = (n2*c*c+n1*c+n0)/g; b1 = 2*(n0-n2*c*c)/g; b2 = (n2*c*c-n1*c+n0)/g; a1 = 2*(d0-c*c)/g; a2 = (c*c-d1*c+d0)/g; }   // (n2 s²+n1 s+n0)/(s²+d1 s+d0) by the bilinear rule
        Stage level(double to, double z) const { Stage r = *this; const double h = (b0+b1*z+b2)/(1+a1*z+a2), q = to/h; r.b0 *= q; r.b1 *= q; r.b2 *= q; return r; }   // z = 1: at 0 Hz, -1: at the top
        static Stage first(double c, double d0) { Stage r; r.b0 = c/(c+d0); r.b1 = -r.b0; r.a1 = (d0-c)/(c+d0); return r; }   // s/(s+d0)
        double operator()(double x, double* z) const { const double y = b0*x+z[0]; z[0] = b1*x-a1*y+z[1]; z[1] = b2*x-a2*y; return y; }
    };
    Stage top[4], notch[2], bottom[3], under[2]; double kept[2][11][2] = {}, loud[2] = {}, low[2] = {}, turning[2] = {}, fall = 0, fast = 0, slow = 0;   // turning: how far the high-pass has taken over
};
}
