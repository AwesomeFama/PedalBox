// The plugin: finds pedals in a folder, plays up to three in a chain, and keeps a copy of them in the project.
#define _CRT_SECURE_NO_WARNINGS
#include "clap.h"
#include "box.h"
#include "live.h"
#include "pipe.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>

#ifdef _WIN32
#define CLAP_EXPORT __declspec(dllexport)
#else
#define CLAP_EXPORT __attribute__((visibility("default")))
extern "C" bool pedal_cpu_able();
#endif

static uint64_t nowMs() {
#ifdef _WIN32
    return GetTickCount64();
#else
    return (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
#endif
}

using std::string; using std::vector; using box::SLOTS; using box::UNITS;
// Parameter numbers, fixed for good: projects refer to them.
// Slot 0 keeps IDs 0..41 unchanged; Slot 1 uses 100..141, Slot 2 uses 200..241.
enum : uint32_t {
    ID_OFF = 0, ID_IN = 1, ID_OUT = 2, ID_STEREO = 3, ID_PICKUP = 4, ID_GATE = 5, ID_VOLUME = 6, ID_TONE = 7, ID_TWICE = 8, ID_MASTER_OFF = 9, ID_SLOT = 10,
    ID_SUPPLY = 42,
    ID_UNIT_STEP = 100
};
static constexpr uint32_t unitOff(int u)        { return u == 0 ? ID_OFF    : uint32_t(u*ID_UNIT_STEP+0); }
static constexpr uint32_t unitIn(int u)         { return u == 0 ? ID_IN     : uint32_t(u*ID_UNIT_STEP+1); }
static constexpr uint32_t unitOut(int u)        { return u == 0 ? ID_OUT    : uint32_t(u*ID_UNIT_STEP+2); }
static constexpr uint32_t unitStereo(int u)     { return u == 0 ? ID_STEREO : uint32_t(u*ID_UNIT_STEP+3); }
static constexpr uint32_t unitSupply(int u)     { return u == 0 ? ID_SUPPLY : uint32_t(u*ID_UNIT_STEP+4); }
static constexpr uint32_t unitSlot(int u, int k){ return u == 0 ? uint32_t(ID_SLOT+k) : uint32_t(u*ID_UNIT_STEP+10+k); }

// Decode a parameter ID into (unit index 0..UNITS-1, kind): kind 0=off, 1=in, 2=out, 3=stereo, 4=supply, 10+k=control k; returns -1 for global/invalid.
static int decodeUnit(uint32_t id, int& kind) {
    if (id == ID_OFF) { kind = 0; return 0; }
    if (id == ID_IN) { kind = 1; return 0; }
    if (id == ID_OUT) { kind = 2; return 0; }
    if (id == ID_STEREO) { kind = 3; return 0; }
    if (id == ID_SUPPLY) { kind = 4; return 0; }
    if (id >= ID_SLOT && id < ID_SLOT+SLOTS) { kind = 10+int(id-ID_SLOT); return 0; }
    for (int u = 1; u < UNITS; u++) {
        const uint32_t base = uint32_t(u*ID_UNIT_STEP);
        if (id >= base && id < base+5) { kind = int(id-base); return u; }
        if (id >= base+10 && id < base+10+SLOTS) { kind = 10+int(id-(base+10)); return u; }
    }
    kind = -1; return -1;
}

constexpr double TRIM = 24;                                                // dB either way
constexpr int GATES = 6;                                                   // off, then five levels under which the input falls silent
constexpr int DRY_LEN = 256;                                               // dry bypass delay ring (power of 2, > 31 + 32*(UNITS-1))
static int gateAt(double x) { return (int)std::lround(std::clamp(x, 0., GATES-1.)); }
static int gateLevel(int k) { return -90+10*k; }                           // dB below digital full scale, before the input trim

struct Touch { char kind; uint32_t id; double value; };                    // 'b'egin, 'v'alue, 'e'nd: a hand on a knob in the window, on its way to the host

template<class T, int N> struct Ring {                                     // one thread puts, one takes
    T data[N]; std::atomic<unsigned> in{0}, out{0};
    bool put(const T& x) { const unsigned a = in; if (a-out == N) return false; data[a%N] = x; in = a+1; return true; }
    bool take(T& x) { const unsigned a = out; if (a == in) return false; x = data[a%N]; out = a+1; return true; }
};

// User preference for multi-core pipelining (shared across instances, persisted in settings.txt by UI).
static std::atomic<bool> multiCorePref{true};

struct ChainPlan {
    int count = 1;
    bool pipelined = false;
    int over = 4;
    box::Rig* rigs[UNITS] = {};
    ~ChainPlan() { for (int u = 0; u < UNITS; u++) delete rigs[u]; }
};

// One model slot in the chain. Audio-thread fields are cache-line aligned so parallel workers never false-share.
struct alignas(64) Unit {
    // main thread
    pedal::Pedal pedal; box::fs::path file; string problem; bool changed = false; int64_t built = 0;
    double supplyNominal = 0; bool supplyStarved = false;
    // shared
    std::atomic<double> value[SLOTS] = {}, in{0}, out{0}, off{0}, stereo{0}, supply{1.0};
    std::atomic<box::Rig*> pending{nullptr};
    std::atomic<bool> wanted{false};
    // audio thread (isolated on its own cache line)
    alignas(64) box::Rig *engine = nullptr, *leaving = nullptr;
    int swap = 0;
    double gate = 1, width = 0, gainIn = 1, gainOut = 1;
    double lastInDb = 1e9, inLin = 1, lastOutDb = 1e9, outLin = 1;
    bool asleep = false, asked = false, dropLeaving = false;

    void clearMain() {
        pedal = {}; file.clear(); problem.clear(); changed = false; built = 0;
        supplyNominal = 0; supplyStarved = false;
        for (int k = 0; k < SLOTS; k++) value[k] = 0;
        in = 0; out = 0; off = 0; stereo = 0; supply = 1.0; wanted = false;
    }
    void copyParamsFrom(const Unit& o) {
        for (int k = 0; k < SLOTS; k++) value[k].store(o.value[k].load());
        in.store(o.in.load()); out.store(o.out.load()); off.store(o.off.load()); stereo.store(o.stereo.load()); supply.store(o.supply.load());
    }
    int early() const { return leaving && engine ? std::max(swap-engine->entry()-engine->fading(), 0) : 0; }
    vector<double> knobs() const { vector<double> r(pedal.controls.size()); for (size_t k = 0; k < r.size(); k++) r[k] = value[k].load(); return r; }
    void aim(double* at, double vol, double ton) const { for (int k = 0; k < SLOTS; k++) at[k] = value[k].load(std::memory_order_relaxed); at[SLOTS] = vol; at[SLOTS+1] = ton; }
};

class View;
struct Box {
    clap_plugin plugin; const clap_host* host; const clap_host_params* params = nullptr; const clap_host_state* state = nullptr; const clap_host_gui* gui = nullptr; const clap_host_latency* delay = nullptr; const clap_host_posix_fd_support* posixFd = nullptr; const clap_host_timer_support* timer = nullptr;

    // main thread
    Unit units[UNITS];
    int unitCount = 1, selected = 0;
    box::fs::path dir;
    double rate = 48000; bool active = false; int told = -1; View* view = nullptr;
    bool builtMultiCore = true;

    // shared globals
    std::atomic<double> pickup{0}, noise{0}, volume{1}, tone{1}, twice{0}, masterOff{0};
    std::atomic<ChainPlan*> pendingPlan{nullptr};
    Ring<box::Rig*, 64> trash;
    Ring<ChainPlan*, 16> trashPlans;
    Ring<Touch, 1024> touches;
    std::atomic<bool> offline{false};
    std::atomic<uint32_t> line{live::NOTHING}, serial{0}; std::atomic<double> realVolume{1}, realTone{1};

    // audio thread
    int audioUnits = 1;
    bool audioPipelined = false;
    int audioOver = 4;
    double masterGate = 1;
    bool masterAsleep = false;
    pipeline::OuterFilter outer;
    static constexpr int MAX_INT = box::STEP * pedal::OVER;                // 32 * 8 = 256 internal samples per slice
    alignas(64) double ringL[UNITS-1][MAX_INT*2] = {}, ringR[UNITS-1][MAX_INT*2] = {};
    int ringPos[UNITS-1] = {};
    alignas(64) double upL[MAX_INT] = {}, upR[MAX_INT] = {}, dnL[MAX_INT] = {}, dnR[MAX_INT] = {};
    alignas(64) double stageOutL[UNITS][MAX_INT] = {}, stageOutR[UNITS][MAX_INT] = {};

    double dry[2][DRY_LEN] = {}, peak[2] = {}, door[2] = {1, 1}; bool heard[2] = {}; int dp = 0;
    live::Ear ear; live::Nose nose; live::Sieve sieve; double sifted = 0, still = 1; int silent = 0, missing = 0;
    double cachedRate = 0, fadeStep = 0, trimCoef = 0, gateFall = 0, gateUp = 0, gateDown = 0;
    void cacheRate() { if (cachedRate == rate) return; cachedRate = rate; fadeStep = 1/(.01*rate); trimCoef = 1-std::exp(-fadeStep); gateFall = std::exp(-1/(.05*rate)); gateUp = 1/(.001*rate); gateDown = 1/(.1*rate); }

    ~Box() {
        empty();
        delete pendingPlan.exchange(nullptr);
        for (int u = 0; u < UNITS; u++) { delete units[u].pending.exchange(nullptr); delete units[u].engine; delete units[u].leaving; }
    }
    void empty() {
        box::Rig* e; while (trash.take(e)) delete e;
        ChainPlan* p; while (trashPlans.take(p)) delete p;
    }

    bool usePipeline(int count) const { return count >= 2 && multiCorePref.load(std::memory_order_relaxed) && pipeline::topology().physCount >= 2; }
    int calcLatency(int count, double sr, bool tw, bool piped) const {
        const int ov = box::oversample(sr, tw);
        const int fir = ov == 1 ? 0 : pedal::TAPS-1;
        return fir + (count >= 2 && piped ? box::STEP*(count-1) : 0);
    }
    int currentLatency() const {
        if (audioUnits == 1) return units[0].engine ? units[0].engine->latency() : (box::oversample(rate, twice > .5) == 1 ? 0 : pedal::TAPS-1);
        return outer.latency() + (audioPipelined ? box::STEP*(audioUnits-1) : 0);
    }

    std::atomic<double>* find(uint32_t id) {
        if (id == ID_PICKUP) return &pickup; if (id == ID_GATE) return &noise; if (id == ID_VOLUME) return &volume; if (id == ID_TONE) return &tone; if (id == ID_TWICE) return &twice; if (id == ID_MASTER_OFF) return &masterOff;
        int kind = -1; const int u = decodeUnit(id, kind); if (u < 0) return nullptr;
        if (kind == 0) return &units[u].off; if (kind == 1) return &units[u].in; if (kind == 2) return &units[u].out; if (kind == 3) return &units[u].stereo; if (kind == 4) return &units[u].supply;
        return kind >= 10 && kind < 10+SLOTS ? &units[u].value[kind-10] : nullptr;
    }
    const pedal::Control* control(uint32_t id) const {
        int kind = -1; const int u = decodeUnit(id, kind);
        if (u < 0 || u >= unitCount || kind < 10) return nullptr;
        const int k = kind-10; return k < (int)units[u].pedal.controls.size() ? &units[u].pedal.controls[k] : nullptr;
    }
    double startOf(uint32_t id) const {
        int kind = -1; if (decodeUnit(id, kind) >= 0 && kind == 4) return 1.0;
        const pedal::Control* c = control(id); return c ? box::startOf(*c) : id == ID_VOLUME || id == ID_TONE;
    }
    static bool isDb(uint32_t id) { int kind = -1; return decodeUnit(id, kind) >= 0 && (kind == 1 || kind == 2); }
    static bool isSupply(uint32_t id) { int kind = -1; return decodeUnit(id, kind) >= 0 && kind == 4; }
    static string formatVolts(double v) {
        char b[32]; snprintf(b, sizeof b, v < 99.95 ? "%.1f V" : "%.0f V", v); return b;
    }

    string text(uint32_t id, double x) const {
        char b[64];
        if (id == ID_MASTER_OFF) return x > .5 ? "Bypassed" : "Playing";
        if (id == ID_TWICE) return x > .5 ? "On" : "Off";
        if (id == ID_PICKUP) return box::GUITARS[box::guitar(x)].name;
        if (id == ID_GATE) return gateAt(x) ? std::to_string(gateLevel(gateAt(x)))+" dB" : "Off";
        int kind = -1; const int u = decodeUnit(id, kind);
        if (u >= 0) {
            if (kind == 0) return x > .5 ? "Bypassed" : "Playing";
            if (kind == 3) return x > .5 ? "Stereo" : "Mono";
            if (kind == 1 || kind == 2) { snprintf(b, sizeof b, "%+.1f dB", x); return b; }
            if (kind == 4) {
                if (u < unitCount && units[u].supplyNominal > 0) snprintf(b, sizeof b, "%.0f %% (%s)", 100*x, formatVolts(units[u].supplyNominal*x).c_str());
                else snprintf(b, sizeof b, "%.0f %%", 100*x);
                return b;
            }
        }
        const pedal::Control* c = control(id); if (!c && id != ID_VOLUME && id != ID_TONE) return "-";
        if (c && c->isSwitch()) return c->positions[box::position(*c, x)];
        snprintf(b, sizeof b, "%.0f %%", 100*x); return b;
    }

    double effectiveSupply(int u) const { return units[u].supplyNominal > 0 ? units[u].supply.load(std::memory_order_relaxed) : 1.0; }
    int64_t formOf(int u, bool externalOver) const {
        const int g = u == 0 ? box::guitar(pickup) : 0;
        const uint32_t ser = u == 0 ? serial.load() : 0;
        return box::Rig::form(units[u].stereo > .5, twice > .5, g, ser, externalOver, effectiveSupply(u));
    }
    std::unique_ptr<box::Rig> makeUnit(int u, const pedal::Pedal& p, const vector<double>& x, bool externalOver, double supplyOverride = -1.) const {
        const int k = u == 0 ? box::guitar(pickup) : 0;
        const uint32_t ser = u == 0 ? serial.load() : 0;
        const double sup = supplyOverride > 0 ? supplyOverride : (pedal::supplyNominal(p) > 0 ? units[u].supply.load(std::memory_order_relaxed) : 1.0);
        if (live::Block s; k && ser && measured(s)) return std::make_unique<box::Rig>(p, x, rate, units[u].stereo > .5, twice > .5, k, live::guitar(s), s.serial, externalOver, sup);
        pedal::Pickup g = box::GUITARS[k].parts; g.volume = volume; g.tone = tone;
        return std::make_unique<box::Rig>(p, x, rate, units[u].stereo > .5, twice > .5, k, g, 0, externalOver, sup);
    }
    bool real() const { return serial && pickup > .5; }
    static bool measured(live::Block& s) { for (int k = 0; k < 100; k++) { if (live::read(s)) return live::sound(s); std::this_thread::yield(); } return false; }
    static double named(const pedal::Control& c, const string& position, double otherwise) { for (size_t k = 0; k < c.positions.size(); k++) if (c.positions[k] == position) return box::place(c, (int)k); return otherwise; }

    // Main thread: install a new single-slot Rig without changing chain count.
    void handUnit(int u, std::unique_ptr<box::Rig> e) {
        const bool piped = usePipeline(unitCount);
        const int late = calcLatency(unitCount, rate, twice > .5, piped);
        units[u].built = e->form(); units[u].supplyStarved = e->starved(); units[u].problem.clear(); empty();
        delete units[u].pending.exchange(active ? e.release() : nullptr);
        if (!active) { delete units[u].engine; delete units[u].leaving; units[u].leaving = nullptr; units[u].engine = e.release(); }
        else if (late != told) host->request_restart(host);
    }

    // Main thread: atomically swap the entire chain layout (unitCount change, reorder, multiCore toggle, or multi-slot state load).
    void handPlan(std::unique_ptr<ChainPlan> plan) {
        const int late = calcLatency(plan->count, rate, twice > .5, plan->pipelined);
        builtMultiCore = multiCorePref.load(std::memory_order_relaxed);
        for (int u = 0; u < plan->count; u++) { units[u].built = plan->rigs[u]->form(); units[u].supplyStarved = plan->rigs[u]->starved(); }
        empty();
        if (!active) {
            delete pendingPlan.exchange(nullptr);
            applyPlan(plan.release());
            if (late != told && told >= 0 && delay) { told = late; delay->changed(host); }
        } else {
            for (int u = 0; u < UNITS; u++) delete units[u].pending.exchange(nullptr);
            delete pendingPlan.exchange(plan.release());
            if (late != told) host->request_restart(host);
        }
    }

    std::unique_ptr<ChainPlan> buildPlan(int count) const {
        auto plan = std::make_unique<ChainPlan>();
        plan->count = count;
        plan->pipelined = usePipeline(count);
        plan->over = box::oversample(rate, twice > .5);
        const bool ext = count >= 2;
        for (int u = 0; u < count; u++) plan->rigs[u] = makeUnit(u, units[u].pedal, units[u].knobs(), ext).release();
        return plan;
    }

    // Main thread: replace the pedal in slot `u` (keeping chain count unchanged).
    bool wearSlot(int u, const string& text, const box::fs::path& from, const vector<std::pair<string, string>>* saved, bool keep) {
        pedal::Pedal p; vector<double> x; std::unique_ptr<box::Rig> e;
        const double sup = keep ? units[u].supply.load() : 1.0;
        double nom = 0;
        try {
            p = pedal::parse(text); nom = pedal::supplyNominal(p);
            for (const pedal::Control& c : p.controls) {
                double v = box::startOf(c);
                if (keep) for (size_t k = 0; k < units[u].pedal.controls.size(); k++) if (units[u].pedal.controls[k].name == c.name && units[u].pedal.controls[k].isSwitch() == c.isSwitch()) v = c.isSwitch() ? named(c, units[u].pedal.controls[k].positions[box::position(units[u].pedal.controls[k], units[u].value[k])], v) : units[u].value[k].load();
                if (saved) for (auto& [n, s] : *saved) if (n == c.name) { if (c.isSwitch()) v = named(c, s, v); else v = std::clamp(atof(s.c_str()), 0., 1.); }
                x.push_back(v);
            }
            e = makeUnit(u, p, x, unitCount >= 2, nom > 0 ? sup : 1.0);
        } catch (const std::exception& q) { units[u].problem = q.what(); return false; }
        units[u].pedal = p; units[u].file = from; units[u].problem.clear(); units[u].changed = false; units[u].supplyNominal = nom; units[u].supply = sup;
        for (int k = 0; k < SLOTS; k++) units[u].value[k] = k < (int)x.size() ? x[k] : 0;
        handUnit(u, std::move(e));
        if (params) params->rescan(host, CLAP_PARAM_RESCAN_INFO|CLAP_PARAM_RESCAN_VALUES|CLAP_PARAM_RESCAN_TEXT);
        return true;
    }

    bool openSlot(int u, const box::fs::path& f, bool keep) {
        string t; try { t = pedal::load(f); } catch (const std::exception& q) { units[u].problem = q.what(); return false; }
        if (!wearSlot(u, t, f, nullptr, keep)) return false;
        if (state) state->mark_dirty(host);
        return true;
    }

    // Main thread: append a new model slot to the chain (up to UNITS).
    bool addSlot(const box::fs::path& f) {
        if (unitCount >= UNITS) return false;
        string t; pedal::Pedal p; vector<double> x;
        try {
            t = pedal::load(f); p = pedal::parse(t);
            for (const pedal::Control& c : p.controls) x.push_back(box::startOf(c));
        } catch (const std::exception& q) { units[selected].problem = q.what(); return false; }
        const int idx = unitCount;
        // Build full ChainPlan for all idx+1 slots before committing
        auto plan = std::make_unique<ChainPlan>();
        plan->count = idx+1; plan->pipelined = usePipeline(idx+1); plan->over = box::oversample(rate, twice > .5);
        try {
            for (int u = 0; u < idx; u++) plan->rigs[u] = makeUnit(u, units[u].pedal, units[u].knobs(), true).release();
            // New slot defaults to mono, 0 dB trims, active
            units[idx].clearMain();
            for (int k = 0; k < SLOTS; k++) units[idx].value[k] = k < (int)x.size() ? x[k] : 0;
            plan->rigs[idx] = makeUnit(idx, p, x, true).release();
        } catch (const std::exception& q) { units[idx].clearMain(); units[selected].problem = q.what(); return false; }
        units[idx].pedal = p; units[idx].file = f; units[idx].problem.clear(); units[idx].changed = false; units[idx].supplyNominal = pedal::supplyNominal(p);
        unitCount = idx+1; selected = idx;
        handPlan(std::move(plan));
        if (params) params->rescan(host, CLAP_PARAM_RESCAN_INFO|CLAP_PARAM_RESCAN_VALUES|CLAP_PARAM_RESCAN_TEXT);
        if (state) state->mark_dirty(host);
        return true;
    }

    // Main thread: remove slot `idx` (requires unitCount > 1).
    bool removeSlot(int idx) {
        if (unitCount <= 1 || idx < 0 || idx >= unitCount) return false;
        // Snapshot the remaining slots cleanly
        struct Snap { pedal::Pedal p; box::fs::path f; bool ch; double val[SLOTS], in, out, off, st, sup, nom; };
        vector<Snap> keep;
        for (int u = 0; u < unitCount; u++) if (u != idx) {
            Snap s{units[u].pedal, units[u].file, units[u].changed, {}, units[u].in, units[u].out, units[u].off, units[u].stereo, units[u].supply, units[u].supplyNominal};
            for (int k = 0; k < SLOTS; k++) s.val[k] = units[u].value[k];
            keep.push_back(std::move(s));
        }
        const int nextCount = (int)keep.size();
        auto plan = std::make_unique<ChainPlan>();
        plan->count = nextCount; plan->pipelined = usePipeline(nextCount); plan->over = box::oversample(rate, twice > .5);
        try {
            const bool ext = nextCount >= 2;
            for (int u = 0; u < nextCount; u++) {
                vector<double> x(keep[u].val, keep[u].val+keep[u].p.controls.size());
                const int g = u == 0 ? box::guitar(pickup) : 0; const uint32_t ser = u == 0 ? serial.load() : 0;
                const double sup = keep[u].nom > 0 ? keep[u].sup : 1.0;
                if (live::Block b; g && ser && measured(b)) plan->rigs[u] = new box::Rig(keep[u].p, x, rate, keep[u].st > .5, twice > .5, g, live::guitar(b), b.serial, ext, sup);
                else { pedal::Pickup pk = box::GUITARS[g].parts; pk.volume = volume; pk.tone = tone; plan->rigs[u] = new box::Rig(keep[u].p, x, rate, keep[u].st > .5, twice > .5, g, pk, 0, ext, sup); }
            }
        } catch (const std::exception& q) { units[selected].problem = q.what(); return false; }
        for (int u = 0; u < nextCount; u++) {
            units[u].pedal = std::move(keep[u].p); units[u].file = std::move(keep[u].f); units[u].changed = keep[u].ch; units[u].problem.clear();
            for (int k = 0; k < SLOTS; k++) units[u].value[k] = keep[u].val[k];
            units[u].in = keep[u].in; units[u].out = keep[u].out; units[u].off = keep[u].off; units[u].stereo = keep[u].st; units[u].supply = keep[u].sup; units[u].supplyNominal = keep[u].nom;
        }
        for (int u = nextCount; u < UNITS; u++) units[u].clearMain();
        unitCount = nextCount; selected = std::min(selected, unitCount-1);
        handPlan(std::move(plan));
        if (params) params->rescan(host, CLAP_PARAM_RESCAN_INFO|CLAP_PARAM_RESCAN_VALUES|CLAP_PARAM_RESCAN_TEXT);
        if (state) state->mark_dirty(host);
        return true;
    }

    // Main thread: swap slot `idx` with `idx + dir` (-1 or +1).
    bool moveSlot(int idx, int dir) {
        const int other = idx+dir;
        if (idx < 0 || idx >= unitCount || other < 0 || other >= unitCount) return false;
        std::swap(units[idx].pedal, units[other].pedal);
        std::swap(units[idx].file, units[other].file);
        std::swap(units[idx].changed, units[other].changed);
        std::swap(units[idx].problem, units[other].problem);
        std::swap(units[idx].supplyNominal, units[other].supplyNominal);
        std::swap(units[idx].supplyStarved, units[other].supplyStarved);
        auto swapA = [](std::atomic<double>& a, std::atomic<double>& b) { const double t = a.load(); a.store(b.load()); b.store(t); };
        for (int k = 0; k < SLOTS; k++) swapA(units[idx].value[k], units[other].value[k]);
        swapA(units[idx].in, units[other].in); swapA(units[idx].out, units[other].out); swapA(units[idx].off, units[other].off); swapA(units[idx].stereo, units[other].stereo); swapA(units[idx].supply, units[other].supply);
        try { handPlan(buildPlan(unitCount)); }
        catch (const std::exception& q) { units[other].problem = q.what(); return false; }
        selected = other;
        if (params) params->rescan(host, CLAP_PARAM_RESCAN_INFO|CLAP_PARAM_RESCAN_VALUES|CLAP_PARAM_RESCAN_TEXT);
        if (state) state->mark_dirty(host);
        return true;
    }

    void reform() {
        const bool mc = multiCorePref.load(std::memory_order_relaxed);
        const bool mcChanged = unitCount >= 2 && mc != builtMultiCore;
        if (mcChanged) {
            try { handPlan(buildPlan(unitCount)); } catch (const std::exception& q) { units[selected].problem = q.what(); }
            return;
        }
        const bool ext = unitCount >= 2;
        // If global 2x changed in multi-slot mode, rebuild the whole chain atomically so outer.over matches all slots.
        if (ext && units[0].engine && units[0].built != formOf(0, true)) {
            const int wantOver = box::oversample(rate, twice > .5);
            if (wantOver != audioOver) {
                try { handPlan(buildPlan(unitCount)); } catch (const std::exception& q) { units[selected].problem = q.what(); }
                return;
            }
        }
        for (int u = 0; u < unitCount; u++) {
            const int64_t want = formOf(u, ext);
            if ((!units[u].wanted.exchange(false) && want == units[u].built) || units[u].pedal.text.empty()) continue;
            try { handUnit(u, makeUnit(u, units[u].pedal, units[u].knobs(), ext)); }
            catch (const std::exception& q) {
                units[u].built = want;
                const double sup = effectiveSupply(u);
                if (std::abs(sup - 1.) > 1e-3) units[u].problem = "Cannot run at " + std::to_string((int)std::lround(100*sup)) + "% supply (" + q.what() + ")";
                else units[u].problem = q.what();
            }
        }
    }

    void touch(char kind, uint32_t id, double x = 0) {
        if (kind == 'v') if (auto* p = find(id)) p->store(x);
        int k = -1; const int u = decodeUnit(id, k);
        if (id == ID_PICKUP || id == ID_TWICE || (u >= 0 && k == 3) || (u >= 0 && k == 4 && kind == 'e')) reform();
        touches.put({kind, id, x});
        if (params) params->request_flush(host);
    }

    void hear(const clap_event_header* h) {
        if (h->space_id != 0 || h->type != CLAP_EVENT_PARAM_VALUE) return;
        const auto* e = (const clap_event_param_value*)h;
        if (!std::isfinite(e->value)) return;
        if (e->param_id == ID_TWICE) { twice = e->value > .5; host->request_callback(host); return; }
        if (e->param_id == ID_PICKUP) { pickup = box::guitar(e->value); host->request_callback(host); return; }
        if (e->param_id == ID_GATE) { noise = gateAt(e->value); return; }
        int kind = -1; const int u = decodeUnit(e->param_id, kind);
        if (u >= 0 && kind == 3) { units[u].stereo = e->value > .5; host->request_callback(host); return; }
        if (u >= 0 && kind == 4) { units[u].supply = std::clamp(e->value, pedal::SUPPLY_MIN, pedal::SUPPLY_MAX); host->request_callback(host); return; }
        if (auto* p = find(e->param_id)) p->store(std::clamp(e->value, isDb(e->param_id) ? -TRIM : 0., isDb(e->param_id) ? TRIM : 1.));
    }
    void tell(const clap_output_events* o) {
        Touch t; while (touches.take(t)) {
            if (t.kind == 'v') { clap_event_param_value e{{sizeof e, 0, 0, CLAP_EVENT_PARAM_VALUE, 0}, t.id, nullptr, -1, -1, -1, -1, t.value}; o->try_push(o, &e.header); }
            else { clap_event_param_gesture e{{sizeof e, 0, 0, uint16_t(t.kind == 'b' ? CLAP_EVENT_PARAM_GESTURE_BEGIN : CLAP_EVENT_PARAM_GESTURE_END), 0}, t.id}; o->try_push(o, &e.header); }
        }
    }

    // Audio thread: install a ChainPlan atomically (either during activate/inactive or mid-stream in play()).
    void applyPlan(ChainPlan* plan, bool fromAudio = false) {
        for (int u = 0; u < UNITS; u++) {
            auto dispose = [&](box::Rig*& r) {
                if (!r) return;
                if (!fromAudio || offline) { delete r; r = nullptr; }
                else if (trash.put(r)) { r = nullptr; host->request_callback(host); }
                else { delete r; r = nullptr; }
            };
            dispose(units[u].engine);
            dispose(units[u].leaving);
            units[u].swap = 0; units[u].asked = false; units[u].dropLeaving = false;
            units[u].engine = u < plan->count ? plan->rigs[u] : nullptr;
            if (u < plan->count) plan->rigs[u] = nullptr;
        }
        audioUnits = plan->count;
        audioPipelined = plan->pipelined;
        audioOver = plan->over;
        if (audioUnits >= 2) outer.init(audioOver);
        memset(ringL, 0, sizeof ringL); memset(ringR, 0, sizeof ringR); memset(ringPos, 0, sizeof ringPos);
        cacheRate();
        for (int u = 0; u < audioUnits; u++) {
            Unit& s = units[u];
            double at[box::KNOBS]; aimUnit(u, at);
            if (s.engine) {
                s.engine->jump(at);
                if (fromAudio) s.engine->enter();
                const double inDb = s.in.load(std::memory_order_relaxed), outDb = s.out.load(std::memory_order_relaxed);
                s.lastInDb = inDb; s.inLin = std::pow(10, inDb/20); s.lastOutDb = outDb; s.outLin = std::pow(10, outDb/20);
                s.gainIn = s.inLin*s.engine->volts(); s.gainOut = s.outLin/s.engine->voltsOut();
                if (u < audioUnits-1) {
                    const double dcL = s.engine->restOut(0)*s.gainOut, dcR = s.engine->restOut(s.engine->channels()-1)*s.gainOut;
                    for (int i = 0; i < MAX_INT*2; i++) { ringL[u][i] = dcL; ringR[u][i] = dcR; }
                }
            }
            s.gate = s.off < .5; s.width = s.engine && s.engine->stereo(); s.asleep = s.off >= .5;
        }
        if (audioUnits >= 2 && units[audioUnits-1].engine) {
            const Unit& last = units[audioUnits-1];
            outer.reset(last.engine->restOut(0)*last.gainOut, last.engine->restOut(last.engine->channels()-1)*last.gainOut);
        }
        if (!fromAudio || offline) delete plan;
        else if (trashPlans.put(plan)) host->request_callback(host);
        else delete plan;
    }

    // Audio thread, once a block: live guitar measuring program (applies to Slot 0).
    void listen(int n) {
        live::Block s; const live::Mode m = offline ? live::NOTHING : ear.hear(s, nowMs()); const bool use = m && box::guitar(pickup); const uint32_t was = serial; line = m;
        auto follow = [](std::atomic<double>& a, double x) { if (std::abs(x-a) > .002 || x == 0 || x == 1) a = x; };
        if (use && m == live::PLAYING) { serial = s.serial; follow(realVolume, s.volume); follow(realTone, s.tone); } else if (!use) serial = 0;
        if (use && m == live::SWEEPING) silent = int(.5*rate)+n;
        missing = units[0].engine && units[0].engine->live() != serial ? missing+n : 0;
        if (missing && (serial != was || missing > 2*rate)) { missing = 0; units[0].wanted = true; host->request_callback(host); }
    }

    void sift(double (*x)[box::STEP], int n) {
        bool anyTwo = false; for (int u = 0; u < audioUnits; u++) if (units[u].engine && units[u].engine->stereo()) anyTwo = true;
        const bool on = box::guitar(pickup) && (line || nose(x, anyTwo ? 2 : 1, n)); if (!on && sifted == 0) return;
        if (sifted == 0) sieve.clear(); const double step = 1/(.02*rate);
        for (int k = 0; k < n; k++) { sifted = std::clamp(sifted+(on ? step : -step), 0., 1.); for (int s = 0; s < 2; s++) x[s][k] += sifted*(sieve(s, x[s][k])-x[s][k]); }
    }

    int early() const {
        int e = 0;
        for (int u = 0; u < audioUnits; u++) {
            const int k = units[u].early();
            if (k > 0) e = e ? std::min(e, k) : k;
        }
        return e;
    }

    void dropUnit(Unit& u) {
        if (!u.leaving) return;
        if (offline) delete u.leaving;
        else if (trash.put(u.leaving)) host->request_callback(host);
        else return;
        u.leaving = nullptr; u.dropLeaving = false;
    }

    void aimUnit(int u, double* at) const { aimUnit(u, at, u == 0 && units[0].engine && units[0].engine->live()); }
    void aimUnit(int u, double* at, bool isReal) const {
        units[u].aim(at, u == 0 ? (isReal ? realVolume.load() : volume.load()) : 1., u == 0 ? (isReal ? realTone.load() : tone.load()) : 1.);
    }

    // Audio thread: check pending/switch-rebuild swaps for unit `u` before DSP execution.
    void prepareUnit(int u, double* at) {
        Unit& s = units[u];
        aimUnit(u, at);
        if (!s.leaving) {
            box::Rig* e = s.pending.exchange(nullptr);
            if (!e && s.engine) {
                if (s.engine->fits(at)) s.asked = false;
                else if (!s.asked) { s.asked = true; if (offline) try { e = s.engine->another(at).release(); } catch (...) {} else { s.wanted = true; host->request_callback(host); } }
            }
            const bool here = e;
            if (!e && offline && u == 0 && s.engine && s.engine->live()) { double plain[box::KNOBS]; aimUnit(0, plain, false); try { e = s.engine->listed(plain).release(); } catch (...) {} }
            if (!e && offline && s.engine && s.supplyNominal > 0) {
                const double wantSup = s.supply.load(std::memory_order_relaxed);
                if (box::Rig::supplyKey(s.engine->supply()) != box::Rig::supplyKey(wantSup)) try { e = s.engine->atSupply(at, wantSup).release(); } catch (...) {}
            }
            if (e) { s.leaving = s.engine; s.engine = e; s.asked = false; s.engine->enter(); s.swap = s.engine->entry()+s.engine->fading()+(here ? s.engine->waiting() : 0); aimUnit(u, at); }
        }
        if (s.leaving && s.asleep) dropUnit(s);
    }

    // Per-slot internal-rate DSP (thread-safe: touches only `u` and its own input/output buffers; no host callbacks or heap frees).
    struct SlotJob {
        Box* box;
        int unitIdx;
        const double *inL, *inR;
        double *outL, *outR;
        int n, ov;
        double at[box::KNOBS];
    };
    static void runSlotJob(void* raw) {
        auto& j = *(SlotJob*)raw;
        j.box->runSlotInternal(j.unitIdx, j.inL, j.inR, j.outL, j.outR, j.n, j.ov, j.at);
    }
    void runSlotInternal(int idx, const double* inL, const double* inR, double* outL, double* outR, int n, int ov, const double* at) {
        Unit& s = units[idx];
        const int M = n*ov;
        const bool on = s.off.load(std::memory_order_relaxed) < .5;
        if (!s.engine) { memcpy(outL, inL, M*sizeof(double)); memcpy(outR, inR, M*sizeof(double)); return; }
        if (s.asleep) {
            if (on) { s.engine->wake(at); s.asleep = false; }
            else { s.engine->keep(at); memcpy(outL, inL, M*sizeof(double)); memcpy(outR, inR, M*sizeof(double)); return; }
        }
        const double inDb = s.in.load(std::memory_order_relaxed), outDb = s.out.load(std::memory_order_relaxed);
        if (inDb != s.lastInDb) { s.lastInDb = inDb; s.inLin = std::pow(10, inDb/20); }
        if (outDb != s.lastOutDb) { s.lastOutDb = outDb; s.outLin = std::pow(10, outDb/20); }
        const double a = s.inLin*s.engine->volts(), b = s.outLin/s.engine->voltsOut(), c = trimCoef, step = fadeStep;
        alignas(32) double drvL[MAX_INT], drvR[MAX_INT], wetL[MAX_INT], wetR[MAX_INT];
        for (int k = 0; k < n; k++) {
            s.gainIn += (a-s.gainIn)*c;
            const int base = k*ov;
            for (int q = 0; q < ov; q++) { drvL[base+q] = inL[base+q]*s.gainIn; drvR[base+q] = inR[base+q]*s.gainIn; }
        }
        if (!s.early()) s.engine->runInternal(drvL, drvR, wetL, wetR, n, at);
        else { memset(wetL, 0, M*sizeof(double)); memset(wetR, 0, M*sizeof(double)); }
        if (s.leaving) {
            alignas(32) double wasL[MAX_INT], wasR[MAX_INT];
            s.leaving->runInternal(drvL, drvR, wasL, wasR, n, nullptr);
            for (int k = 0; k < n; k++) {
                const double w = box::Rig::curve(std::clamp(double(s.swap-1)/s.engine->fading(), 0., 1.));
                const int base = k*ov;
                for (int q = 0; q < ov; q++) { wetL[base+q] += w*(wasL[base+q]-wetL[base+q]); wetR[base+q] += w*(wasR[base+q]-wetR[base+q]); }
                s.swap--;
            }
            if (s.swap <= 0) s.dropLeaving = true;
        }
        if (on && s.gate == 1) {
            for (int k = 0; k < n; k++) {
                s.gainOut += (b-s.gainOut)*c;
                const int base = k*ov;
                for (int q = 0; q < ov; q++) { outL[base+q] = wetL[base+q]*s.gainOut; outR[base+q] = wetR[base+q]*s.gainOut; }
            }
        } else {
            for (int k = 0; k < n; k++) {
                s.gainOut += (b-s.gainOut)*c;
                s.gate = on ? std::min(s.gate+step, 1.) : std::max(s.gate-step, 0.);
                const int base = k*ov;
                for (int q = 0; q < ov; q++) {
                    const double wl = wetL[base+q]*s.gainOut, wr = wetR[base+q]*s.gainOut;
                    outL[base+q] = inL[base+q]+s.gate*(wl-inL[base+q]);
                    outR[base+q] = inR[base+q]+s.gate*(wr-inR[base+q]);
                }
            }
        }
        if (!on && s.gate == 0 && !s.leaving) s.asleep = true;
    }

    // Left and right in and out, n at most box::STEP, and at most early() when it is not 0.
    void play(double (*x)[box::STEP], double (*y)[box::STEP], int n) {
        if (ChainPlan* plan = pendingPlan.exchange(nullptr)) applyPlan(plan, true);
        sift(x, n);
        cacheRate();
        if (audioUnits == 1) { playSingle(x, y, n); return; }
        playMulti(x, y, n);
    }

    // Exact single-slot fast path (identical behavior and zero overhead compared to original Pedal Box).
    void playSingle(double (*x)[box::STEP], double (*y)[box::STEP], int n) {
        Unit& s = units[0];
        double at[box::KNOBS]; prepareUnit(0, at);
        const bool on = masterOff.load(std::memory_order_relaxed) < .5 && s.off.load(std::memory_order_relaxed) < .5, two = s.engine && s.engine->stereo(); const double step = fadeStep; const int late = s.engine ? s.engine->latency() : 0; double wet[2][box::STEP], u[2][box::STEP];
        if (s.asleep && s.engine) { if (on) { s.engine->wake(at); s.asleep = false; } else s.engine->keep(at); }
        if (!s.asleep && s.engine) {
            const double inDb = s.in.load(std::memory_order_relaxed), outDb = s.out.load(std::memory_order_relaxed);
            if (inDb != s.lastInDb) { s.lastInDb = inDb; s.inLin = std::pow(10, inDb/20); }
            if (outDb != s.lastOutDb) { s.lastOutDb = outDb; s.outLin = std::pow(10, outDb/20); }
            const double a = s.inLin*s.engine->volts(), b = s.outLin/s.engine->voltsOut(), c = trimCoef;
            for (int k = 0; k < n; k++) { s.gainIn += (a-s.gainIn)*c; u[0][k] = x[0][k]*s.gainIn; u[1][k] = x[1][k]*s.gainIn; }
            hush(x, u, n);
            if (!s.early()) s.engine->run(u, wet, n, at);
            else { memset(wet, 0, sizeof wet); }
            if (s.leaving) { double was[2][box::STEP]; s.leaving->run(u, was, n, nullptr); for (int k = 0; k < n; k++) { const double w = box::Rig::curve(std::clamp(double(s.swap-1)/s.engine->fading(), 0., 1.)); for (int c2 = 0; c2 < 2; c2++) wet[c2][k] += w*(was[c2][k]-wet[c2][k]); s.swap--; } if (s.swap <= 0) dropUnit(s); }
            for (int k = 0; k < n; k++) { s.gainOut += (b-s.gainOut)*c; wet[0][k] *= s.gainOut; wet[1][k] *= s.gainOut; }
        } else memset(wet, 0, sizeof wet);
        if (on && s.gate == 1 && silent == 0 && still == 1) {
            s.width = two ? std::min(s.width+n*step/2, 1.) : std::max(s.width-n*step/2, 0.);
            for (int k = 0; k < n; k++) { dry[0][dp] = x[0][k]; dry[1][dp] = x[1][k]; dp = (dp+1)&(DRY_LEN-1); y[0][k] = wet[0][k]; y[1][k] = wet[1][k]; }
        } else for (int k = 0; k < n; k++) {
            dry[0][dp] = x[0][k]; dry[1][dp] = x[1][k]; const double l = dry[0][(dp-late)&(DRY_LEN-1)], own = dry[1][(dp-late)&(DRY_LEN-1)]; dp = (dp+1)&(DRY_LEN-1);
            s.gate = on ? std::min(s.gate+step, 1.) : std::max(s.gate-step, 0.); s.width = two ? std::min(s.width+step/2, 1.) : std::max(s.width-step/2, 0.);
            still = silent > 0 ? std::max(still-step, 0.) : std::min(still+step, 1.); if (silent > 0) silent--;
            const double r = s.width == 1 ? own : l+s.width*(own-l); y[0][k] = still*(l+s.gate*(wet[0][k]-l)); y[1][k] = still*(r+s.gate*(wet[1][k]-r));
        }
        if (!on && s.gate == 0 && !s.leaving) s.asleep = true;
    }

    // Multi-slot 192/384 kHz chunked path with optional anti-SMT multi-core pipelining.
    void playMulti(double (*x)[box::STEP], double (*y)[box::STEP], int n) {
        const int U = audioUnits, ov = audioOver, M = n*ov, R = box::STEP*ov;
        const bool masterOn = masterOff.load(std::memory_order_relaxed) < .5;
        const int late = currentLatency();
        const double step = fadeStep;
        SlotJob jobs[UNITS];
        bool anyStereoIn = false, outStereo = false;
        for (int u = 0; u < U; u++) {
            prepareUnit(u, jobs[u].at);
            if (units[u].engine && (units[u].engine->stereo() || units[u].engine->channels() > 1)) { anyStereoIn = true; outStereo = true; }
        }
        if (masterAsleep) {
            if (masterOn) {
                outer.reset(0, 0); memset(ringL, 0, sizeof ringL); memset(ringR, 0, sizeof ringR); memset(ringPos, 0, sizeof ringPos);
                for (int u = 0; u < U; u++) if (units[u].engine) {
                    if (units[u].off.load(std::memory_order_relaxed) < .5) { units[u].engine->wake(jobs[u].at); units[u].asleep = false; }
                    else { units[u].engine->keep(jobs[u].at); units[u].asleep = true; }
                }
                masterAsleep = false;
            } else {
                for (int u = 0; u < U; u++) if (units[u].engine) units[u].engine->keep(jobs[u].at);
                for (int k = 0; k < n; k++) {
                    dry[0][dp] = x[0][k]; dry[1][dp] = x[1][k];
                    const double l = dry[0][(dp-late)&(DRY_LEN-1)], r = dry[1][(dp-late)&(DRY_LEN-1)];
                    dp = (dp+1)&(DRY_LEN-1);
                    still = silent > 0 ? std::max(still-step, 0.) : std::min(still+step, 1.); if (silent > 0) silent--;
                    y[0][k] = still*l; y[1][k] = still*r;
                }
                return;
            }
        }
        double gated[2][box::STEP];
        for (int k = 0; k < n; k++) { gated[0][k] = x[0][k]; gated[1][k] = x[1][k]; }
        hush(x, gated, n);
        outer.upsample(gated[0], gated[1], n, anyStereoIn, upL, upR);

        if (!audioPipelined) {
            const double *curL = upL, *curR = upR;
            for (int u = 0; u < U; u++) {
                double* oL = (u == U-1) ? dnL : stageOutL[u];
                double* oR = (u == U-1) ? dnR : stageOutR[u];
                runSlotInternal(u, curL, curR, oL, oR, n, ov, jobs[u].at);
                if (units[u].dropLeaving) dropUnit(units[u]);
                curL = oL; curR = oR;
            }
        } else {
            // Pipelined: Stage 0 reads upL/upR; Stage u >= 1 reads from ring[u-1] at ringPos[u-1] (32-sample delay).
            pipeline::Pool& pool = pipeline::Pool::global();
            const bool tryPar = !offline && n >= 8 && pool.capacity() > 0;
            pipeline::Pool::Worker* claimed[UNITS] = {};
            int nClaimed = 0;
            if (tryPar) {
                for (int u = 1; u < U; u++) {
                    // Skip waking a worker for a bypassed sleeping slot (pure memcpy takes < 0.2 us inline).
                    if (units[u].asleep && units[u].off.load(std::memory_order_relaxed) >= .5) continue;
                    claimed[u] = pool.tryClaim();
                    if (claimed[u]) nClaimed++;
                }
            }
#ifdef _WIN32
            const DWORD callerCpu = nClaimed ? GetCurrentProcessorNumber() : 0;
#else
            (void)nClaimed;
#endif
            int bucket = 0;
            for (int u = 1; u < U; u++) {
                const int rp = ringPos[u-1];
                jobs[u].box = this; jobs[u].unitIdx = u;
                jobs[u].inL = ringL[u-1]+rp; jobs[u].inR = ringR[u-1]+rp;
                jobs[u].outL = (u == U-1) ? dnL : stageOutL[u];
                jobs[u].outR = (u == U-1) ? dnR : stageOutR[u];
                jobs[u].n = n; jobs[u].ov = ov;
                if (claimed[u]) {
#ifdef _WIN32
                    const uint64_t mask = (uint64_t)pipeline::topology().sliceMask(callerCpu, bucket++, nClaimed);
#else
                    const uint64_t mask = 0; (void)bucket;
#endif
                    claimed[u]->submit(&Box::runSlotJob, &jobs[u], mask);
                }
            }
            // Run Stage 0 (and any unclaimed stages) on the DAW audio thread
            runSlotInternal(0, upL, upR, stageOutL[0], stageOutR[0], n, ov, jobs[0].at);
            for (int u = 1; u < U; u++) if (!claimed[u]) runSlotInternal(u, jobs[u].inL, jobs[u].inR, jobs[u].outL, jobs[u].outR, n, ov, jobs[u].at);
            for (int u = 1; u < U; u++) if (claimed[u]) claimed[u]->finish();
            for (int u = 0; u < U; u++) if (units[u].dropLeaving) dropUnit(units[u]);
            // Advance mirrored R-sample ring buffers with newly produced outputs
            for (int u = 0; u < U-1; u++) {
                int p = ringPos[u];
                for (int k = 0; k < M; k++) {
                    ringL[u][p] = ringL[u][p+R] = stageOutL[u][k];
                    ringR[u][p] = ringR[u][p+R] = stageOutR[u][k];
                    if (++p == R) p = 0;
                }
                ringPos[u] = p;
            }
        }

        double wet[2][box::STEP];
        outer.downsample(dnL, dnR, n, outStereo, wet[0], wet[1]);
        if (masterOn && masterGate == 1 && silent == 0 && still == 1) {
            for (int k = 0; k < n; k++) { dry[0][dp] = x[0][k]; dry[1][dp] = x[1][k]; dp = (dp+1)&(DRY_LEN-1); y[0][k] = wet[0][k]; y[1][k] = wet[1][k]; }
        } else for (int k = 0; k < n; k++) {
            dry[0][dp] = x[0][k]; dry[1][dp] = x[1][k];
            const double l = dry[0][(dp-late)&(DRY_LEN-1)], r = dry[1][(dp-late)&(DRY_LEN-1)];
            dp = (dp+1)&(DRY_LEN-1);
            masterGate = masterOn ? std::min(masterGate+step, 1.) : std::max(masterGate-step, 0.);
            still = silent > 0 ? std::max(still-step, 0.) : std::min(still+step, 1.); if (silent > 0) silent--;
            y[0][k] = still*(l+masterGate*(wet[0][k]-l)); y[1][k] = still*(r+masterGate*(wet[1][k]-r));
        }
        if (!masterOn && masterGate == 0) {
            bool anyLeaving = false; for (int u = 0; u < U; u++) if (units[u].leaving) anyLeaving = true;
            if (!anyLeaving) masterAsleep = true;
        }
    }

    // The noise gate, in front of the chain: opens in 1 ms, closes over 100 ms once 6 dB below threshold.
    void hush(const double (*x)[box::STEP], double (*u)[box::STEP], int n) {
        const int g = gateAt(noise.load(std::memory_order_relaxed));
        if (!g && door[0] == 1 && door[1] == 1) return;
        static const double LEVELS[GATES] = {std::pow(10, gateLevel(0)/20.), std::pow(10, gateLevel(1)/20.), std::pow(10, gateLevel(2)/20.), std::pow(10, gateLevel(3)/20.), std::pow(10, gateLevel(4)/20.), std::pow(10, gateLevel(5)/20.)};
        const double level = LEVELS[g], fall = gateFall, up = gateUp, down = gateDown;
        for (int s = 0; s < 2; s++) for (int k = 0; k < n; k++) {
            peak[s] = std::max(std::abs(x[s][k]), peak[s]*fall); heard[s] = peak[s] > (heard[s] ? level/2 : level);
            door[s] = !g || heard[s] ? std::min(door[s]+up, 1.) : std::max(door[s]-down, 0.); u[s][k] *= door[s];
        }
    }

    void settle() {
        cacheRate();
        if (audioUnits >= 2) {
            outer.init(audioOver);
            memset(ringL, 0, sizeof ringL); memset(ringR, 0, sizeof ringR); memset(ringPos, 0, sizeof ringPos);
        }
        for (int u = 0; u < audioUnits; u++) {
            Unit& s = units[u]; double at[box::KNOBS]; aimUnit(u, at);
            if (s.engine) {
                s.engine->jump(at);
                const double inDb = s.in.load(std::memory_order_relaxed), outDb = s.out.load(std::memory_order_relaxed);
                s.lastInDb = inDb; s.inLin = std::pow(10, inDb/20); s.lastOutDb = outDb; s.outLin = std::pow(10, outDb/20);
                s.gainIn = s.inLin*s.engine->volts(); s.gainOut = s.outLin/s.engine->voltsOut();
                if (audioUnits >= 2 && u < audioUnits-1) {
                    const double dcL = s.engine->restOut(0)*s.gainOut, dcR = s.engine->restOut(s.engine->channels()-1)*s.gainOut;
                    for (int i = 0; i < MAX_INT*2; i++) { ringL[u][i] = dcL; ringR[u][i] = dcR; }
                }
            }
            s.gate = s.off < .5; s.width = s.engine && s.engine->stereo(); s.asleep = s.off >= .5;
        }
        if (audioUnits >= 2 && units[audioUnits-1].engine) {
            const Unit& last = units[audioUnits-1];
            outer.reset(last.engine->restOut(0)*last.gainOut, last.engine->restOut(last.engine->channels()-1)*last.gainOut);
        }
        masterGate = masterOff < .5; masterAsleep = masterOff >= .5;
        if (audioUnits == 1) { units[0].gate = masterOff < .5 && units[0].off < .5; units[0].asleep = !units[0].gate; }
        memset(dry, 0, sizeof dry); sieve.open(rate); nose.open(rate); sifted = line && box::guitar(pickup); still = 1; silent = missing = 0;
        for (int s = 0; s < 2; s++) { peak[s] = 0; heard[s] = false; door[s] = !gateAt(noise); }
    }
};
static Box& self(const clap_plugin* p) { return *(Box*)p->plugin_data; }
static box::fs::path here;                                                 // where the plugin file is

#ifdef _WIN32
#include "ui_win.h"
#endif
#include "ui.h"

#if !defined(_WIN32) && !defined(__APPLE__)
static const clap_plugin_posix_fd_support POSIX_FD = {[](const clap_plugin* p, int fd, uint32_t flags) { if (self(p).view) self(p).view->onFd(fd, flags); }};
static const clap_plugin_timer_support TIMER = {[](const clap_plugin* p, uint32_t id) { if (self(p).view) self(p).view->onHostTimer(id); }};
#endif

// --- Sound ----------------------------------------------------------------------------------------
static bool activate(const clap_plugin* p, double rate, uint32_t, uint32_t) {
    Box& b = self(p); b.rate = rate; b.empty(); if (b.offline) { b.serial = 0; b.line = live::NOTHING; }
    if (ChainPlan* plan = b.pendingPlan.exchange(nullptr)) b.applyPlan(plan, false);
    for (int u = 0; u < UNITS; u++) {
        if (box::Rig* e = b.units[u].pending.exchange(nullptr)) { delete b.units[u].engine; b.units[u].engine = e; }
        delete b.units[u].leaving; b.units[u].leaving = nullptr;
        b.units[u].asked = b.units[u].wanted = b.units[u].dropLeaving = false;
    }
    const bool ext = b.unitCount >= 2;
    const bool wantPipe = b.usePipeline(b.unitCount);
    const int wantOver = box::oversample(rate, b.twice > .5);
    bool needRebuildAll = (b.audioUnits != b.unitCount) || (ext && (b.audioPipelined != wantPipe || b.audioOver != wantOver));
    for (int u = 0; u < b.unitCount && !needRebuildAll; u++) {
        Unit& s = b.units[u];
        if (!s.engine || s.engine->rate() != rate || s.engine->form() != b.formOf(u, ext) || !s.engine->fits(s.knobs().data())) {
            if (ext) needRebuildAll = true;
            else {
                try { auto e = b.makeUnit(0, s.pedal, s.knobs(), false); delete s.engine; s.engine = e.release(); s.built = s.engine->form(); }
                catch (const std::exception& q) { s.problem = q.what(); delete s.engine; s.engine = nullptr; }
            }
        }
    }
    if (needRebuildAll && !b.units[0].pedal.text.empty()) {
        try { auto plan = b.buildPlan(b.unitCount); b.builtMultiCore = multiCorePref.load(std::memory_order_relaxed); for (int u = 0; u < plan->count; u++) b.units[u].built = plan->rigs[u]->form(); b.applyPlan(plan.release(), false); }
        catch (const std::exception& q) { b.units[b.selected].problem = q.what(); }
    }
    if (const int late = b.currentLatency(); late != b.told) { if (b.told >= 0 && b.delay) b.delay->changed(b.host); b.told = late; }
    b.settle(); b.active = true; return true;
}
static int32_t process(const clap_plugin* p, const clap_process* c) {
    Box& b = self(p); const uint64_t mode = pedal::flushZero();
    const clap_input_events* ev = c->in_events; const uint32_t events = ev ? ev->size(ev) : 0, frames = c->frames_count; uint32_t e = 0; b.listen((int)frames);
    const uint32_t channels = c->audio_inputs_count && c->audio_inputs[0].data32 ? c->audio_inputs[0].channel_count : 0; const float* x[2] = {channels ? c->audio_inputs[0].data32[0] : nullptr, channels ? c->audio_inputs[0].data32[channels > 1] : nullptr};
    for (uint32_t at = 0; at < frames;) {
        uint32_t end = std::min(at+box::STEP, frames);
        for (; e < events; e++) { const auto* h = ev->get(ev, e); if (h->time > at) { end = std::min(end, h->time); break; } b.hear(h); }
        if (const int k = b.early()) end = std::min(end, at+k);
        double u[2][box::STEP], y[2][box::STEP]; const int n = int(end-at); for (int s = 0; s < 2; s++) for (int k = 0; k < n; k++) { u[s][k] = x[s] ? x[s][at+k] : 0; if (!std::isfinite(u[s][k])) u[s][k] = 0; }
        b.play(u, y, n);
        for (uint32_t o = 0; o < c->audio_outputs_count; o++) if (c->audio_outputs[o].data32) for (uint32_t q = 0; q < c->audio_outputs[o].channel_count; q++) if (c->audio_outputs[o].data32[q]) for (int k = 0; k < n; k++) { const double v = y[q&1][k]; c->audio_outputs[o].data32[q][at+k] = std::isfinite(v) ? (float)std::clamp(v, -100., 100.) : 0.f; }
        at = end;
    }
    for (; e < events; e++) b.hear(ev->get(ev, e));
    if (c->out_events) b.tell(c->out_events);
    pedal::restoreFloat(mode); return CLAP_PROCESS_CONTINUE;
}

static const clap_plugin_audio_ports PORTS = {
    [](const clap_plugin*, bool) -> uint32_t { return 1; },
    [](const clap_plugin*, uint32_t i, bool input, clap_audio_port_info* o) { if (i) return false; *o = {}; o->id = input ? 0 : 1; strcpy(o->name, input ? "In" : "Out"); o->flags = 1; o->channel_count = 2; o->port_type = "stereo"; o->in_place_pair = input ? 1 : 0; return true; }};
static const clap_plugin_render RENDER = {[](const clap_plugin*) { return false; }, [](const clap_plugin* p, int32_t mode) { self(p).offline = mode == 1; return true; }};
static const clap_plugin_latency LATENCY = {[](const clap_plugin* p) -> uint32_t { return (uint32_t)self(p).currentLatency(); }};

// --- Parameters: Slot 0 keeps its original 41 slots in their exact order; Slots 1 and 2 follow (36 each); plugin-wide Master bypass; per-slot Supply voltages last.
// Slot 0's Bypass (ID_OFF) does NOT carry CLAP_PARAM_IS_BYPASS so bypassing Slot 1 never triggers the DAW's whole-plugin bypass.
constexpr uint32_t OLD = 16, BASE_PARAMS = 9+SLOTS, EXTRA_PER_UNIT = 4+SLOTS, LEGACY_PARAMS = BASE_PARAMS+(UNITS-1)*EXTRA_PER_UNIT+1, TOTAL_PARAMS = LEGACY_PARAMS+UNITS;
static uint32_t idAt(uint32_t i) {
    if (i < BASE_PARAMS) return i < 3 ? i : i < 3+OLD ? ID_SLOT+i-3 : i == 3+OLD ? ID_STEREO : i == 4+OLD ? ID_PICKUP : i == 5+OLD ? ID_GATE : i == 6+OLD ? ID_VOLUME : i == 7+OLD ? ID_TONE : i < 8+SLOTS ? ID_SLOT+i-8 : ID_TWICE;
    if (i == LEGACY_PARAMS-1) return ID_MASTER_OFF;
    if (i >= LEGACY_PARAMS) return unitSupply(int(i-LEGACY_PARAMS));
    const uint32_t rem = i-BASE_PARAMS; const int u = 1+int(rem/EXTRA_PER_UNIT), j = int(rem%EXTRA_PER_UNIT);
    return j < 4 ? uint32_t(u*ID_UNIT_STEP+j) : unitSlot(u, j-4);
}
static const clap_plugin_params PARAMS = {
    [](const clap_plugin*) -> uint32_t { return TOTAL_PARAMS; },
    [](const clap_plugin* p, uint32_t i, clap_param_info* o) {
        if (i >= TOTAL_PARAMS) return false;
        Box& b = self(p); *o = {}; o->id = idAt(i); o->flags = CLAP_PARAM_IS_AUTOMATABLE; o->max_value = 1;
        if (o->id == ID_MASTER_OFF) { o->flags |= CLAP_PARAM_IS_STEPPED|CLAP_PARAM_IS_BYPASS; strcpy(o->name, "Plugin bypass"); return true; }
        if (o->id == ID_TWICE) { o->flags = CLAP_PARAM_IS_STEPPED; strcpy(o->name, "Double rate"); return true; }
        if (o->id == ID_PICKUP) { o->flags = CLAP_PARAM_IS_STEPPED; o->max_value = box::PICKUPS-1; strcpy(o->name, "Pickup loading"); return true; }
        if (o->id == ID_GATE) { o->flags |= CLAP_PARAM_IS_STEPPED; o->max_value = GATES-1; strcpy(o->name, "Input gate"); return true; }
        if (o->id == ID_VOLUME || o->id == ID_TONE) { o->default_value = 1; strcpy(o->name, o->id == ID_VOLUME ? "Guitar volume" : "Guitar tone"); return true; }
        int kind = -1; const int u = decodeUnit(o->id, kind);
        const bool multi = b.unitCount > 1;
        const bool liveUnit = u >= 0 && u < b.unitCount;
        if (multi && liveUnit) snprintf(o->module, sizeof o->module, "Slot %d", u+1);
        auto named = [&](const char* base) {
            if (multi && liveUnit) snprintf(o->name, sizeof o->name, "%d: %s", u+1, base);
            else snprintf(o->name, sizeof o->name, "%s", base);
        };
        if (kind == 0) {
            o->flags |= CLAP_PARAM_IS_STEPPED;
            if (!liveUnit) { snprintf(o->name, sizeof o->name, "(slot %d bypass)", u+1); o->flags |= CLAP_PARAM_IS_HIDDEN; }
            else named("Bypass");
        } else if (kind == 1 || kind == 2) {
            o->min_value = -TRIM; o->max_value = TRIM;
            if (!liveUnit) { snprintf(o->name, sizeof o->name, "(slot %d %s)", u+1, kind == 1 ? "in" : "out"); o->flags |= CLAP_PARAM_IS_HIDDEN; }
            else named(kind == 1 ? "Input trim" : "Output trim");
        } else if (kind == 3) {
            o->flags = CLAP_PARAM_IS_STEPPED;
            if (!liveUnit) { snprintf(o->name, sizeof o->name, "(slot %d stereo)", u+1); o->flags |= CLAP_PARAM_IS_HIDDEN; }
            else named("Stereo");
        } else if (kind == 4) {
            o->min_value = pedal::SUPPLY_MIN; o->max_value = pedal::SUPPLY_MAX; o->default_value = 1.0;
            if (!liveUnit) { snprintf(o->name, sizeof o->name, "(slot %d supply)", u+1); o->flags |= CLAP_PARAM_IS_HIDDEN; }
            else named("Supply voltage");
        } else if (const auto* c = b.control(o->id)) {
            named(c->name.c_str()); o->default_value = box::startOf(*c);
        } else {
            if (u == 0) snprintf(o->name, sizeof o->name, "(unused %d)", kind-10+1);
            else snprintf(o->name, sizeof o->name, "(slot %d unused %d)", u+1, kind-10+1);
            o->flags |= CLAP_PARAM_IS_HIDDEN;
        }
        return true;
    },
    [](const clap_plugin* p, uint32_t id, double* x) { auto* v = self(p).find(id); if (!v) return false; *x = *v; return true; },
    [](const clap_plugin* p, uint32_t id, double x, char* o, uint32_t n) { if (!self(p).find(id)) return false; snprintf(o, n, "%s", self(p).text(id, x).c_str()); return true; },
    [](const clap_plugin* p, uint32_t id, const char* t, double* x) {
        Box& b = self(p); if (!b.find(id)) return false;
        if (id == ID_MASTER_OFF) { const string s = pedal::low(t); *x = s == "bypassed" || s == "on" || s == "1"; return true; }
        if (id == ID_TWICE) { const string s = pedal::low(t); *x = s == "on" || s == "2x" || s == "1"; return true; }
        if (id == ID_PICKUP) { for (int k = 0; k < box::PICKUPS; k++) if (pedal::low(box::GUITARS[k].name) == pedal::low(t) || std::to_string(k) == t) { *x = k; return true; } return false; }
        if (id == ID_GATE) { for (int k = 0; k < GATES; k++) { const string s = pedal::low(b.text(id, k)); if (s == pedal::low(t) || s == pedal::low(t)+" db" || std::to_string(k) == t) { *x = k; return true; } } return false; }
        int kind = -1; const int u = decodeUnit(id, kind);
        if (u >= 0 && kind == 0) { const string s = pedal::low(t); *x = s == "bypassed" || s == "on" || s == "1"; return true; }
        if (u >= 0 && kind == 3) { const string s = pedal::low(t); *x = s == "stereo" || s == "on" || s == "1"; return true; }
        if (u >= 0 && kind == 4) {
            char* e; const double v = strtod(t, &e); if (e == t) return false;
            const string rest = pedal::low(e);
            if (rest.find('v') != string::npos && u < b.unitCount && b.units[u].supplyNominal > 0) *x = std::clamp(v/b.units[u].supplyNominal, pedal::SUPPLY_MIN, pedal::SUPPLY_MAX);
            else *x = std::clamp(v/100., pedal::SUPPLY_MIN, pedal::SUPPLY_MAX);
            return true;
        }
        if (const auto* c = b.control(id); c && c->isSwitch()) { for (size_t k = 0; k < c->positions.size(); k++) if (pedal::low(c->positions[k]) == pedal::low(t)) { *x = box::place(*c, (int)k); return true; } return false; }
        else if (!c && kind >= 10 && string(t) == "-") { *x = 0; return true; }
        char* e; const double v = strtod(t, &e); if (e == t) return false;
        *x = Box::isDb(id) ? std::clamp(v, -TRIM, TRIM) : std::clamp(v/100, 0., 1.); return true;
    },
    [](const clap_plugin* p, const clap_input_events* i, const clap_output_events* o) { Box& b = self(p); if (i) for (uint32_t k = 0, n = i->size(i); k < n; k++) b.hear(i->get(i, k)); if (o) b.tell(o); }};

// --- State: PEDALBOX 1 for single-slot (exact legacy format), PEDALBOX 2 for multi-slot chains.
static const clap_plugin_state STATE = {
    [](const clap_plugin* p, const clap_ostream* s) {
        Box& b = self(p); char n[64]; auto num = [&](double x) { snprintf(n, sizeof n, "%.17g", x); return string(n); };
        string t;
        if (b.unitCount == 1) {
            const Unit& u = b.units[0];
            t = "PEDALBOX 1\nfile "+box::placeOf(b.dir, u.file)+"\nbypass "+num(u.off)+"\ninput "+num(u.in)+"\noutput "+num(u.out)+"\nstereo "+num(u.stereo)+"\npickup "+num(b.pickup)+"\ngate "+num(b.noise)+"\nvolume "+num(b.volume)+"\ntone "+num(b.tone)+"\ndouble "+num(b.twice)+"\n";
            if (std::abs(u.supply - 1.) > 1e-6) t += "voltage "+num(u.supply)+"\n";
            if (b.masterOff > .5) t += "master 1\n";
            for (size_t k = 0; k < u.pedal.controls.size(); k++) { const auto& c = u.pedal.controls[k]; t += "knob "+(c.isSwitch() ? c.positions[box::position(c, u.value[k])] : num(u.value[k]))+"\t"+c.name+"\n"; }
            t += "text\n"+u.pedal.text;
        } else {
            t = "PEDALBOX 2\npickup "+num(b.pickup)+"\ngate "+num(b.noise)+"\nvolume "+num(b.volume)+"\ntone "+num(b.tone)+"\ndouble "+num(b.twice)+"\nmaster "+num(b.masterOff)+"\nslots "+std::to_string(b.unitCount)+"\nselected "+std::to_string(b.selected)+"\n";
            for (int i = 0; i < b.unitCount; i++) {
                const Unit& u = b.units[i];
                t += "slot\nfile "+box::placeOf(b.dir, u.file)+"\nbypass "+num(u.off)+"\ninput "+num(u.in)+"\noutput "+num(u.out)+"\nstereo "+num(u.stereo)+"\n";
                if (std::abs(u.supply - 1.) > 1e-6) t += "voltage "+num(u.supply)+"\n";
                for (size_t k = 0; k < u.pedal.controls.size(); k++) { const auto& c = u.pedal.controls[k]; t += "knob "+(c.isSwitch() ? c.positions[box::position(c, u.value[k])] : num(u.value[k]))+"\t"+c.name+"\n"; }
                t += "text "+std::to_string(u.pedal.text.size())+"\n"+u.pedal.text;
            }
        }
        for (size_t at = 0; at < t.size();) { const int64_t w = s->write(s, t.data()+at, t.size()-at); if (w <= 0) return false; at += (size_t)w; }
        return true;
    },
    [](const clap_plugin* p, const clap_istream* s) {
        Box& b = self(p); string t; char q[4096]; for (int64_t r; (r = s->read(s, q, sizeof q)) != 0;) { if (r < 0 || t.size() > 12000000) return false; t.append(q, (size_t)r); }
        const bool v1 = t.rfind("PEDALBOX 1\n", 0) == 0, v2 = t.rfind("PEDALBOX 2\n", 0) == 0;
        if (!v1 && !v2) return false;
        struct ParsedSlot { string folder, text; vector<std::pair<string, string>> knobs; double off = 0, in = 0, out = 0, stereo = 0, supply = 1.0, nom = 0; box::fs::path file; bool changed = false; pedal::Pedal pedal; vector<double> vals; };
        vector<ParsedSlot> slots;
        double pickup = 0, noise = 0, volume = 1, tone = 1, twice = 0, master = 0; int sel = 0;
        size_t at = 11;
        if (v1) {
            ParsedSlot ps; bool found = false;
            while (at < t.size()) {
                const size_t e = t.find('\n', at); if (e == string::npos) return false; const string l = t.substr(at, e-at); at = e+1; if (l == "text") { found = true; break; }
                const size_t c = l.find(' '); if (c == string::npos) continue; const string k = l.substr(0, c), v = l.substr(c+1);
                if (k == "file") ps.folder = v; else if (k == "bypass") ps.off = atof(v.c_str()); else if (k == "input") ps.in = atof(v.c_str()); else if (k == "output") ps.out = atof(v.c_str()); else if (k == "stereo") ps.stereo = atof(v.c_str()); else if (k == "voltage") ps.supply = atof(v.c_str()); else if (k == "pickup") pickup = atof(v.c_str()); else if (k == "gate") noise = atof(v.c_str()); else if (k == "volume") volume = atof(v.c_str()); else if (k == "tone") tone = atof(v.c_str()); else if (k == "double") twice = atof(v.c_str()); else if (k == "master") master = atof(v.c_str());
                else if (k == "knob") { const size_t m = v.find('\t'); if (m != string::npos) ps.knobs.push_back({v.substr(m+1), v.substr(0, m)}); }
            }
            if (!found) return false;
            ps.text = t.substr(at); slots.push_back(std::move(ps));
        } else {
            int expected = 0;
            while (at < t.size()) {
                const size_t e = t.find('\n', at); if (e == string::npos) return false; const string l = t.substr(at, e-at); at = e+1;
                if (l == "slot") {
                    if ((int)slots.size() >= UNITS) return false;
                    ParsedSlot ps; bool found = false;
                    while (at < t.size()) {
                        const size_t e2 = t.find('\n', at); if (e2 == string::npos) return false; const string l2 = t.substr(at, e2-at); at = e2+1;
                        const size_t c = l2.find(' '); if (c == string::npos) continue; const string k = l2.substr(0, c), v = l2.substr(c+1);
                        if (k == "text") {
                            const size_t len = (size_t)strtoull(v.c_str(), nullptr, 10);
                            if (at+len > t.size()) return false;
                            ps.text = t.substr(at, len); at += len; found = true; break;
                        }
                        if (k == "file") ps.folder = v; else if (k == "bypass") ps.off = atof(v.c_str()); else if (k == "input") ps.in = atof(v.c_str()); else if (k == "output") ps.out = atof(v.c_str()); else if (k == "stereo") ps.stereo = atof(v.c_str()); else if (k == "voltage") ps.supply = atof(v.c_str());
                        else if (k == "knob") { const size_t m = v.find('\t'); if (m != string::npos) ps.knobs.push_back({v.substr(m+1), v.substr(0, m)}); }
                    }
                    if (!found) return false;
                    slots.push_back(std::move(ps));
                } else {
                    const size_t c = l.find(' '); if (c == string::npos) continue; const string k = l.substr(0, c), v = l.substr(c+1);
                    if (k == "pickup") pickup = atof(v.c_str()); else if (k == "gate") noise = atof(v.c_str()); else if (k == "volume") volume = atof(v.c_str()); else if (k == "tone") tone = atof(v.c_str()); else if (k == "double") twice = atof(v.c_str()); else if (k == "master") master = atof(v.c_str()); else if (k == "slots") expected = atoi(v.c_str()); else if (k == "selected") sel = atoi(v.c_str());
                }
            }
            if (slots.empty() || (expected && expected != (int)slots.size())) return false;
        }

        // Parse & build every slot into a ChainPlan before mutating Box (atomic rollback on any error).
        b.dir = box::folder(here);
        const double gPickup = std::isfinite(pickup) ? box::guitar(pickup) : 0;
        const double gNoise  = std::isfinite(noise) ? gateAt(noise) : 0;
        const double gVol    = std::isfinite(volume) ? std::clamp(volume, 0., 1.) : 1;
        const double gTone   = std::isfinite(tone) ? std::clamp(tone, 0., 1.) : 1;
        const bool   gTwice  = twice > .5;
        const int    count   = (int)slots.size();
        const bool   ext     = count >= 2;
        auto plan = std::make_unique<ChainPlan>();
        plan->count = count; plan->pipelined = b.usePipeline(count); plan->over = box::oversample(b.rate, gTwice);
        try {
            for (int u = 0; u < count; u++) {
                auto& ps = slots[u];
                ps.pedal = pedal::parse(ps.text); ps.nom = pedal::supplyNominal(ps.pedal);
                ps.supply = std::isfinite(ps.supply) && ps.supply > 0 ? std::clamp(ps.supply, pedal::SUPPLY_MIN, pedal::SUPPLY_MAX) : 1.0;
                if (const auto f = box::find(b.dir, ps.folder); !f.empty()) { ps.file = f; try { ps.changed = !box::same(pedal::load(f), ps.text); } catch (...) {} }
                for (const pedal::Control& c : ps.pedal.controls) {
                    double v = box::startOf(c);
                    for (auto& [n, sv] : ps.knobs) if (n == c.name) { if (c.isSwitch()) v = Box::named(c, sv, v); else v = std::clamp(atof(sv.c_str()), 0., 1.); }
                    ps.vals.push_back(v);
                }
                const int gk = u == 0 ? (int)gPickup : 0;
                const uint32_t ser = u == 0 ? b.serial.load() : 0;
                const double sup = ps.nom > 0 ? ps.supply : 1.0;
                if (live::Block lb; gk && ser && Box::measured(lb)) plan->rigs[u] = new box::Rig(ps.pedal, ps.vals, b.rate, ps.stereo > .5, gTwice, gk, live::guitar(lb), lb.serial, ext, sup);
                else { pedal::Pickup pk = box::GUITARS[gk].parts; pk.volume = gVol; pk.tone = gTone; plan->rigs[u] = new box::Rig(ps.pedal, ps.vals, b.rate, ps.stereo > .5, gTwice, gk, pk, 0, ext, sup); }
            }
        } catch (...) { return false; }

        // Commit atomically
        b.pickup = gPickup; b.noise = gNoise; b.volume = gVol; b.tone = gTone; b.twice = gTwice; b.masterOff = master > .5;
        const bool sameCount = b.unitCount == count;
        b.unitCount = count; b.selected = std::clamp(sel, 0, count-1);
        for (int u = 0; u < count; u++) {
            auto& ps = slots[u]; Unit& dst = b.units[u];
            dst.pedal = std::move(ps.pedal); dst.file = std::move(ps.file); dst.changed = ps.changed; dst.problem.clear();
            dst.off = ps.off > .5; dst.in = std::clamp(ps.in, -TRIM, TRIM); dst.out = std::clamp(ps.out, -TRIM, TRIM); dst.stereo = ps.stereo > .5; dst.supply = ps.supply; dst.supplyNominal = ps.nom;
            for (int k = 0; k < SLOTS; k++) dst.value[k] = k < (int)ps.vals.size() ? ps.vals[k] : 0;
        }
        for (int u = count; u < UNITS; u++) b.units[u].clearMain();
        if (sameCount && count == 1 && b.active) {
            // Preserve smooth single-slot crossfade when loading another 1-slot pedal while playing (matches host.py test).
            std::unique_ptr<box::Rig> r0(plan->rigs[0]); plan->rigs[0] = nullptr;
            b.handUnit(0, std::move(r0));
        } else {
            b.handPlan(std::move(plan));
        }
        if (b.params) b.params->rescan(b.host, CLAP_PARAM_RESCAN_INFO|CLAP_PARAM_RESCAN_VALUES|CLAP_PARAM_RESCAN_TEXT);
        return true;
    }};

// --- Life and death -------------------------------------------------------------------------------
static const char* FEATURES[] = {"audio-effect", "distortion", "mono", "stereo", nullptr};
static const clap_plugin_descriptor ABOUT = {{1, 2, 0}, "pcbstuff.pedal-box", "Pedal Box", "PCBstuff", "", "", "", "1.0.0-beta.2", "Plays guitar pedals from their schematics", FEATURES};

static const clap_plugin TABLE = {&ABOUT, nullptr,
    [](const clap_plugin* p) {
        Box& b = self(p); b.params = (const clap_host_params*)b.host->get_extension(b.host, "clap.params"); b.state = (const clap_host_state*)b.host->get_extension(b.host, "clap.state"); b.gui = (const clap_host_gui*)b.host->get_extension(b.host, "clap.gui"); b.delay = (const clap_host_latency*)b.host->get_extension(b.host, "clap.latency"); b.posixFd = (const clap_host_posix_fd_support*)b.host->get_extension(b.host, "clap.posix-fd-support"); b.timer = (const clap_host_timer_support*)b.host->get_extension(b.host, "clap.timer-support");
        recall(); b.builtMultiCore = multiCorePref.load(std::memory_order_relaxed);
        live::block(); b.dir = box::folder(here); const clap_host_params* q = b.params; b.params = nullptr;
        for (auto& f : box::scan(b.dir)) if (f.problem.empty() && b.wearSlot(0, pedal::load(f.file), f.file, nullptr, false)) break;
        if (!b.units[0].engine && b.units[0].problem.empty()) b.units[0].problem = "No pedals in "+box::utf8(b.dir);
        b.params = q; return true;
    },
    [](const clap_plugin* p) { Box* b = &self(p); delete b->view; delete b; }, activate, [](const clap_plugin* p) { self(p).active = false; },
    [](const clap_plugin*) { return true; }, [](const clap_plugin*) {}, [](const clap_plugin* p) { self(p).settle(); }, process,
    [](const clap_plugin*, const char* id) -> const void* {
        if (!id) return nullptr;
        const string s = id;
        if (s == "clap.audio-ports") return &PORTS;
        if (s == "clap.params") return &PARAMS;
        if (s == "clap.state") return &STATE;
        if (s == "clap.latency") return &LATENCY;
        if (s == "clap.render") return &RENDER;
        if (s == "clap.gui") return &GUI;
#if !defined(_WIN32) && !defined(__APPLE__)
        if (s == "clap.posix-fd-support") return &POSIX_FD;
        if (s == "clap.timer-support") return &TIMER;
#endif
        return nullptr;
    },
    [](const clap_plugin* p) { self(p).empty(); self(p).reform(); }};

static const clap_plugin_factory FACTORY = {[](const clap_plugin_factory*) -> uint32_t { return 1; }, [](const clap_plugin_factory*, uint32_t i) -> const clap_plugin_descriptor* { return i ? nullptr : &ABOUT; },
    [](const clap_plugin_factory*, const clap_host* h, const char* id) -> const clap_plugin* { if (!id || string(id) != ABOUT.id) return nullptr; Box* b = new Box; b->host = h; b->plugin = TABLE; b->plugin.plugin_data = b; return &b->plugin; }};

extern "C" bool pedal_clap_init(const char* path) {
#ifndef _WIN32
    if (!pedal_cpu_able()) return false;
#endif
    here = path ? box::fs::path(std::u8string(path, path+strlen(path))) : box::fs::path();
    return true;
}
extern "C" void pedal_clap_deinit() {}
extern "C" const void* pedal_clap_get_factory(const char* id) { return id && string(id) == "clap.plugin-factory" ? &FACTORY : nullptr; }

#ifndef PEDALBOX_SPLIT_ENTRY
extern "C" CLAP_EXPORT const clap_plugin_entry clap_entry = {{1, 2, 0}, pedal_clap_init, pedal_clap_deinit, pedal_clap_get_factory};
#endif
