// The plugin: finds pedals in a folder, plays one of them and keeps a copy of it in the project.
#define _CRT_SECURE_NO_WARNINGS
#include "clap.h"
#include "box.h"
#include "live.h"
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

using std::string; using std::vector; using box::SLOTS;
enum : uint32_t { ID_OFF = 0, ID_IN = 1, ID_OUT = 2, ID_STEREO = 3, ID_PICKUP = 4, ID_GATE = 5, ID_VOLUME = 6, ID_TONE = 7, ID_TWICE = 8, ID_SLOT = 10 };   // parameter numbers, fixed for good: projects refer to them
constexpr double TRIM = 24;                                                // dB either way
constexpr int GATES = 6;                                                   // off, then five levels under which the input falls silent
static int gateAt(double x) { return (int)std::lround(std::clamp(x, 0., GATES-1.)); }
static int gateLevel(int k) { return -90+10*k; }                           // dB below digital full scale, before the input trim

struct Touch { char kind; uint32_t id; double value; };                    // 'b'egin, 'v'alue, 'e'nd: a hand on a knob in the window, on its way to the host

template<class T, int N> struct Ring {                                     // one thread puts, one takes
    T data[N]; std::atomic<unsigned> in{0}, out{0};
    bool put(const T& x) { const unsigned a = in; if (a-out == N) return false; data[a%N] = x; in = a+1; return true; }
    bool take(T& x) { const unsigned a = out; if (a == in) return false; x = data[a%N]; out = a+1; return true; }
};

class View;
struct Box {
    clap_plugin plugin; const clap_host* host; const clap_host_params* params = nullptr; const clap_host_state* state = nullptr; const clap_host_gui* gui = nullptr; const clap_host_latency* delay = nullptr; const clap_host_posix_fd_support* posixFd = nullptr; const clap_host_timer_support* timer = nullptr;
    // main thread
    pedal::Pedal pedal; box::fs::path file, dir; string problem; bool changed = false; double rate = 48000; bool active = false; int64_t built = 0; int told = -1; View* view = nullptr;   // built: the form of the newest rig; told: the latency the host knows, -1 before it asked
    // shared
    std::atomic<double> value[SLOTS] = {}, in{0}, out{0}, off{0}, stereo{0}, pickup{0}, noise{0}, volume{1}, tone{1}, twice{0}; std::atomic<box::Rig*> pending{nullptr}; Ring<box::Rig*, 16> trash; Ring<Touch, 1024> touches; std::atomic<bool> wanted{false}, offline{false};   // wanted: the switches ask for a circuit that the rig does not have
    std::atomic<uint32_t> line{live::NOTHING}, serial{0}; std::atomic<double> realVolume{1}, realTone{1};   // from the audio thread: what the measuring program says (live::Mode), the guitar it measures if it is to be used, and where its knobs are
    // audio thread
    box::Rig *engine = nullptr, *leaving = nullptr; int swap = 0; double gate = 1, width = 0, gainIn = 1, gainOut = 1, dry[2][64] = {}, peak[2] = {}, door[2] = {1, 1}; bool heard[2] = {}; int dp = 0; bool asleep = false, asked = false; live::Ear ear; live::Nose nose; live::Sieve sieve; double sifted = 0, still = 1; int silent = 0, missing = 0;   // gate: the bypass fade; peak, heard, door: the noise gate of each side, its level, whether it is open and how far; sifted: how much the filter against the measuring tones does; still, silent: the silence while a guitar is measured, and how many samples it still lasts; missing: samples since the main thread was asked for the measured guitar
    double cachedRate = 0, fadeStep = 0, trimCoef = 0, gateFall = 0, gateUp = 0, gateDown = 0, lastInDb = 1e9, inLin = 1, lastOutDb = 1e9, outLin = 1;
    void cacheRate() { if (cachedRate == rate) return; cachedRate = rate; fadeStep = 1/(.01*rate); trimCoef = 1-std::exp(-fadeStep); gateFall = std::exp(-1/(.05*rate)); gateUp = 1/(.001*rate); gateDown = 1/(.1*rate); }

    ~Box() { empty(); delete pending.exchange(nullptr); delete engine; delete leaving; }
    void empty() { box::Rig* e; while (trash.take(e)) delete e; }
    std::atomic<double>* find(uint32_t id) { return id == ID_OFF ? &off : id == ID_IN ? &in : id == ID_OUT ? &out : id == ID_STEREO ? &stereo : id == ID_PICKUP ? &pickup : id == ID_GATE ? &noise : id == ID_VOLUME ? &volume : id == ID_TONE ? &tone : id == ID_TWICE ? &twice : id >= ID_SLOT && id < ID_SLOT+SLOTS ? &value[id-ID_SLOT] : nullptr; }
    const pedal::Control* control(uint32_t id) const { return id >= ID_SLOT && id-ID_SLOT < pedal.controls.size() ? &pedal.controls[id-ID_SLOT] : nullptr; }
    double startOf(uint32_t id) const { const pedal::Control* c = control(id); return c ? box::startOf(*c) : id == ID_VOLUME || id == ID_TONE; }

    string text(uint32_t id, double x) const {
        char b[64]; if (id == ID_OFF) return x > .5 ? "Bypassed" : "Playing"; if (id == ID_STEREO) return x > .5 ? "Stereo" : "Mono"; if (id == ID_TWICE) return x > .5 ? "On" : "Off"; if (id == ID_PICKUP) return box::GUITARS[box::guitar(x)].name; if (id == ID_GATE) return gateAt(x) ? std::to_string(gateLevel(gateAt(x)))+" dB" : "Off";
        if (id == ID_IN || id == ID_OUT) { snprintf(b, sizeof b, "%+.1f dB", x); return b; }
        const pedal::Control* c = control(id); if (!c && id != ID_VOLUME && id != ID_TONE) return "-";
        if (c && c->isSwitch()) return c->positions[box::position(*c, x)];
        snprintf(b, sizeof b, "%.0f %%", 100*x); return b;
    }

    // Main thread: put a pedal on. keep: carry over the knobs that have the same name, else start where the pedal file says.
    bool wear(const string& text, const box::fs::path& from, const vector<std::pair<string, string>>* saved, bool keep) {
        pedal::Pedal p; vector<double> x; std::unique_ptr<box::Rig> e;
        try {
            p = pedal::parse(text);
            for (const pedal::Control& c : p.controls) {
                double v = box::startOf(c);
                if (keep) for (size_t k = 0; k < pedal.controls.size(); k++) if (pedal.controls[k].name == c.name && pedal.controls[k].isSwitch() == c.isSwitch()) v = c.isSwitch() ? named(c, pedal.controls[k].positions[box::position(pedal.controls[k], value[k])], v) : value[k].load();
                if (saved) for (auto& [n, s] : *saved) if (n == c.name) { if (c.isSwitch()) v = named(c, s, v); else v = std::clamp(atof(s.c_str()), 0., 1.); }
                x.push_back(v);
            }
            e = make(p, x);
        } catch (const std::exception& q) { problem = q.what(); return false; }
        pedal = p; file = from; problem.clear(); changed = false; for (int k = 0; k < SLOTS; k++) value[k] = k < (int)x.size() ? x[k] : 0;
        hand(std::move(e));
        if (params) params->rescan(host, CLAP_PARAM_RESCAN_INFO|CLAP_PARAM_RESCAN_VALUES|CLAP_PARAM_RESCAN_TEXT);
        return true;
    }
    void hand(std::unique_ptr<box::Rig> e) {
        const int late = e->latency(); built = e->form(); empty(); delete pending.exchange(active ? e.release() : nullptr); if (!active) { delete engine; delete leaving; leaving = nullptr; engine = e.release(); }
        else if (late != told) host->request_restart(host);                // a plugin that plays may not change it: the host stops it and starts it again
    }
    vector<double> knobs() const { return vector<double>(value, value+pedal.controls.size()); }
    // Main thread: one pedal or two, the internal rate, the guitar in front and the circuit behind many switches, as the settings say. The new ones start afresh and fade in.
    int64_t form() const { return box::Rig::form(stereo > .5, twice > .5, box::guitar(pickup), serial); }
    std::unique_ptr<box::Rig> make(const pedal::Pedal& p, const vector<double>& x) const {
        const int k = box::guitar(pickup); if (live::Block s; k && serial && measured(s)) return std::make_unique<box::Rig>(p, x, rate, stereo > .5, twice > .5, k, live::guitar(s), s.serial);
        pedal::Pickup g = box::GUITARS[k].parts; g.volume = volume; g.tone = tone; return std::make_unique<box::Rig>(p, x, rate, stereo > .5, twice > .5, k, g);
    }
    bool real() const { return serial && pickup > .5; }                     // the guitar in front is the measured one
    static bool measured(live::Block& s) { for (int k = 0; k < 100; k++) { if (live::read(s)) return live::sound(s); std::this_thread::yield(); } return false; }
    void reform() {
        if ((!wanted.exchange(false) && form() == built) || pedal.text.empty()) return;
        try { hand(make(pedal, knobs())); } catch (const std::exception& q) { problem = q.what(); }
    }
    static double named(const pedal::Control& c, const string& position, double otherwise) { for (size_t k = 0; k < c.positions.size(); k++) if (c.positions[k] == position) return box::place(c, (int)k); return otherwise; }
    bool open(const box::fs::path& f, bool keep) {
        string t; try { t = pedal::load(f); } catch (const std::exception& q) { problem = q.what(); return false; }
        if (!wear(t, f, nullptr, keep)) return false;
        if (state) state->mark_dirty(host);
        return true;
    }

    // A hand in the window. The host hears of it from the audio thread, or from flush() when nothing plays.
    void touch(char kind, uint32_t id, double x = 0) { if (kind == 'v') if (auto* p = find(id)) p->store(x); if (id == ID_STEREO || id == ID_PICKUP || id == ID_TWICE) reform(); touches.put({kind, id, x}); if (params) params->request_flush(host); }

    void hear(const clap_event_header* h) {
        if (h->space_id != 0 || h->type != CLAP_EVENT_PARAM_VALUE) return;
        const auto* e = (const clap_event_param_value*)h; const bool db = e->param_id == ID_IN || e->param_id == ID_OUT;
        if (!std::isfinite(e->value)) return;
        if (e->param_id == ID_STEREO || e->param_id == ID_PICKUP || e->param_id == ID_TWICE) { if (e->param_id == ID_STEREO) stereo = e->value > .5; else if (e->param_id == ID_TWICE) twice = e->value > .5; else pickup = box::guitar(e->value); host->request_callback(host); return; }   // the main thread builds the new circuits
        if (e->param_id == ID_GATE) { noise = gateAt(e->value); return; }
        if (auto* p = find(e->param_id)) p->store(std::clamp(e->value, db ? -TRIM : 0., db ? TRIM : 1.));
    }
    void tell(const clap_output_events* o) {
        Touch t; while (touches.take(t)) {
            if (t.kind == 'v') { clap_event_param_value e{{sizeof e, 0, 0, CLAP_EVENT_PARAM_VALUE, 0}, t.id, nullptr, -1, -1, -1, -1, t.value}; o->try_push(o, &e.header); }
            else { clap_event_param_gesture e{{sizeof e, 0, 0, uint16_t(t.kind == 'b' ? CLAP_EVENT_PARAM_GESTURE_BEGIN : CLAP_EVENT_PARAM_GESTURE_END), 0}, t.id}; o->try_push(o, &e.header); }
        }
    }

    // Audio thread, once a block: what the program says that measures the guitar. It is used where Pickup loading is on, and never in an offline render: nobody plays then.
    void listen(int n) {
        live::Block s; const live::Mode m = offline ? live::NOTHING : ear.hear(s, nowMs()); const bool use = m && box::guitar(pickup); const uint32_t was = serial; line = m;
        auto follow = [](std::atomic<double>& a, double x) { if (std::abs(x-a) > .002 || x == 0 || x == 1) a = x; };   // the last digits tremble, and every move costs time
        if (use && m == live::PLAYING) { serial = s.serial; follow(realVolume, s.volume); follow(realTone, s.tone); } else if (!use) serial = 0;
        if (use && m == live::SWEEPING) silent = int(.5*rate)+n;           // the last tones have to ring out too
        missing = engine && engine->live() != serial ? missing+n : 0; if (missing && (serial != was || missing > 2*rate)) { missing = 0; wanted = true; host->request_callback(host); }   // the main thread builds it; and once more if it could not
    }
    // Takes the measuring tones out of what comes in: while the program runs, and wherever a recording still has them.
    void sift(double (*x)[box::STEP], int n) {
        const bool on = box::guitar(pickup) && (line || nose(x, engine && engine->stereo() ? 2 : 1, n)); if (!on && sifted == 0) return;
        if (sifted == 0) sieve.clear(); const double step = 1/(.02*rate);
        for (int k = 0; k < n; k++) { sifted = std::clamp(sifted+(on ? step : -step), 0., 1.); for (int s = 0; s < 2; s++) x[s][k] += sifted*(sieve(s, x[s][k])-x[s][k]); }
    }
    int early() const { return leaving && engine ? std::max(swap-engine->entry()-engine->fading(), 0) : 0; }   // samples until the new rig starts
    // Left and right in and out, n at most box::STEP, and at most early() when it is not 0.
    void play(double (*x)[box::STEP], double (*y)[box::STEP], int n) {
        sift(x, n); double at[box::KNOBS]; aim(at);
        if (!leaving) {
            box::Rig* e = pending.exchange(nullptr);
            if (!e && engine) { if (engine->fits(at)) asked = false; else if (!asked) { asked = true; if (offline) try { e = engine->another(at).release(); } catch (...) {} else { wanted = true; host->request_callback(host); } } }   // the main thread builds it; an offline render has the time to do it here, and then it changes at the right sample
            const bool here = e;                                           // offline it waits as long as a switch does that needs no building
            if (!e && offline && engine && engine->live()) { double plain[box::KNOBS]; aim(plain, false); try { e = engine->listed(plain).release(); } catch (...) {} }
            if (e) { leaving = engine; engine = e; asked = false; engine->enter(); swap = engine->entry()+engine->fading()+(here ? engine->waiting() : 0); aim(at); }
        }
        if (leaving && asleep) drop();                                     // bypassed: nothing to fade
        cacheRate();
        const bool on = off < .5, two = engine && engine->stereo(); const double step = fadeStep; const int late = engine ? engine->latency() : 0; double wet[2][box::STEP], u[2][box::STEP];
        if (asleep && engine) { if (on) { engine->wake(at); asleep = false; } else engine->keep(at); }
        if (!asleep && engine) {
            const double inDb = in.load(std::memory_order_relaxed), outDb = out.load(std::memory_order_relaxed);
            if (inDb != lastInDb) { lastInDb = inDb; inLin = std::pow(10, inDb/20); }
            if (outDb != lastOutDb) { lastOutDb = outDb; outLin = std::pow(10, outDb/20); }
            const double a = inLin*engine->volts(), b = outLin/engine->voltsOut(), c = trimCoef;
            for (int k = 0; k < n; k++) { gainIn += (a-gainIn)*c; u[0][k] = x[0][k]*gainIn; u[1][k] = x[1][k]*gainIn; }
            hush(x, u, n);
            if (!early()) engine->run(u, wet, n, at);
            else { memset(wet, 0, sizeof wet); }
            if (leaving) { double was[2][box::STEP]; leaving->run(u, was, n, nullptr); for (int k = 0; k < n; k++) { const double w = box::Rig::curve(std::clamp(double(swap-1)/engine->fading(), 0., 1.)); for (int s = 0; s < 2; s++) wet[s][k] += w*(was[s][k]-wet[s][k]); swap--; } if (swap <= 0) drop(); }
            for (int k = 0; k < n; k++) { gainOut += (b-gainOut)*c; wet[0][k] *= gainOut; wet[1][k] *= gainOut; }
        } else memset(wet, 0, sizeof wet);
        if (on && gate == 1 && silent == 0 && still == 1) {
            width = two ? std::min(width+n*step/2, 1.) : std::max(width-n*step/2, 0.);
            for (int k = 0; k < n; k++) { dry[0][dp] = x[0][k]; dry[1][dp] = x[1][k]; dp = (dp+1)&63; y[0][k] = wet[0][k]; y[1][k] = wet[1][k]; }
        } else for (int k = 0; k < n; k++) {
            dry[0][dp] = x[0][k]; dry[1][dp] = x[1][k]; const double l = dry[0][(dp-late)&63], own = dry[1][(dp-late)&63]; dp = (dp+1)&63;
            gate = on ? std::min(gate+step, 1.) : std::max(gate-step, 0.); width = two ? std::min(width+step/2, 1.) : std::max(width-step/2, 0.);
            still = silent > 0 ? std::max(still-step, 0.) : std::min(still+step, 1.); if (silent > 0) silent--;
            const double r = width == 1 ? own : l+width*(own-l); y[0][k] = still*(l+gate*(wet[0][k]-l)); y[1][k] = still*(r+gate*(wet[1][k]-r));   // bypassed, the right channel is the left one in mono
        }
        if (!on && gate == 0 && !leaving) asleep = true;                   // switched off and faded out: no need to work
    }
    void drop() { if (offline) delete leaving; else if (trash.put(leaving)) host->request_callback(host); else return; leaving = nullptr; }
    // The noise gate, in front of the pedal: opens in 1 ms, and closes over 100 ms once the level is 6 dB below where it opens. Off, it changes nothing.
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
    void aim(double* at) const { aim(at, engine && engine->live()); }
    void aim(double* at, bool real) const { for (int k = 0; k < SLOTS; k++) at[k] = value[k].load(std::memory_order_relaxed); at[SLOTS] = real ? realVolume : volume; at[SLOTS+1] = real ? realTone : tone; }   // where the knobs should be, the same for both channels. real: the guitar's own, on the one that is measured
    void settle() { cacheRate(); double at[box::KNOBS]; aim(at); if (engine) { engine->jump(at); const double inDb = in.load(std::memory_order_relaxed), outDb = out.load(std::memory_order_relaxed); lastInDb = inDb; inLin = std::pow(10, inDb/20); lastOutDb = outDb; outLin = std::pow(10, outDb/20); gainIn = inLin*engine->volts(); gainOut = outLin/engine->voltsOut(); } gate = off < .5; width = engine && engine->stereo(); asleep = off >= .5; memset(dry, 0, sizeof dry); sieve.open(rate); nose.open(rate); sifted = line && box::guitar(pickup); still = 1; silent = missing = 0; for (int s = 0; s < 2; s++) { peak[s] = 0; heard[s] = false; door[s] = !gateAt(noise); } }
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
    if (box::Rig* e = b.pending.exchange(nullptr)) { delete b.engine; b.engine = e; }
    delete b.leaving; b.leaving = nullptr;
    b.asked = b.wanted = false; if (b.engine && (b.engine->rate() != rate || b.engine->form() != b.form() || !b.engine->fits(b.knobs().data()))) { try { auto e = b.make(b.pedal, b.knobs()); delete b.engine; b.engine = e.release(); b.built = b.engine->form(); } catch (const std::exception& q) { b.problem = q.what(); delete b.engine; b.engine = nullptr; } }
    if (const int late = b.engine ? b.engine->latency() : 31; late != b.told) { if (b.told >= 0 && b.delay) b.delay->changed(b.host); b.told = late; }
    b.settle(); b.active = true; return true;
}
static int32_t process(const clap_plugin* p, const clap_process* c) {
    Box& b = self(p); const uint64_t mode = pedal::flushZero();            // very small numbers count as zero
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
static const clap_plugin_latency LATENCY = {[](const clap_plugin* p) -> uint32_t { return self(p).engine ? self(p).engine->latency() : 31; }};

// --- Parameters: slots that take the names of the pedal's knobs and switches. New ones go last, so the old ones keep their places: first there were sixteen, then came stereo, the pickup and the gate, then the other slots, then the double rate
constexpr uint32_t OLD = 16;
static uint32_t idAt(uint32_t i) { return i < 3 ? i : i < 3+OLD ? ID_SLOT+i-3 : i == 3+OLD ? ID_STEREO : i == 4+OLD ? ID_PICKUP : i == 5+OLD ? ID_GATE : i == 6+OLD ? ID_VOLUME : i == 7+OLD ? ID_TONE : i < 8+SLOTS ? ID_SLOT+i-8 : ID_TWICE; }
static const clap_plugin_params PARAMS = {
    [](const clap_plugin*) -> uint32_t { return 9+SLOTS; },
    [](const clap_plugin* p, uint32_t i, clap_param_info* o) {
        if (i >= 9+SLOTS) return false;
        Box& b = self(p); *o = {}; o->id = idAt(i); o->flags = CLAP_PARAM_IS_AUTOMATABLE; o->max_value = 1;
        if (i == 0) { o->flags |= CLAP_PARAM_IS_STEPPED|CLAP_PARAM_IS_BYPASS; strcpy(o->name, "Bypass"); }
        else if (i < 3) { strcpy(o->name, i == 1 ? "Input trim" : "Output trim"); o->min_value = -TRIM; o->max_value = TRIM; }
        else if (o->id == ID_STEREO) { o->flags = CLAP_PARAM_IS_STEPPED; strcpy(o->name, "Stereo"); }
        else if (o->id == ID_TWICE) { o->flags = CLAP_PARAM_IS_STEPPED; strcpy(o->name, "Double rate"); }
        else if (o->id == ID_PICKUP) { o->flags = CLAP_PARAM_IS_STEPPED; o->max_value = box::PICKUPS-1; strcpy(o->name, "Pickup loading"); }
        else if (o->id == ID_GATE) { o->flags |= CLAP_PARAM_IS_STEPPED; o->max_value = GATES-1; strcpy(o->name, "Input gate"); }
        else if (o->id == ID_VOLUME || o->id == ID_TONE) { o->default_value = 1; strcpy(o->name, o->id == ID_VOLUME ? "Guitar volume" : "Guitar tone"); }
        else if (const auto* c = b.control(o->id)) { snprintf(o->name, sizeof o->name, "%s", c->name.c_str()); o->default_value = box::startOf(*c); }
        else { snprintf(o->name, sizeof o->name, "(unused %u)", o->id-ID_SLOT+1); o->flags |= CLAP_PARAM_IS_HIDDEN; }
        return true;
    },
    [](const clap_plugin* p, uint32_t id, double* x) { auto* v = self(p).find(id); if (!v) return false; *x = *v; return true; },
    [](const clap_plugin* p, uint32_t id, double x, char* o, uint32_t n) { if (!self(p).find(id)) return false; snprintf(o, n, "%s", self(p).text(id, x).c_str()); return true; },
    [](const clap_plugin* p, uint32_t id, const char* t, double* x) {
        Box& b = self(p); if (!b.find(id)) return false;
        if (id == ID_OFF) { const string s = pedal::low(t); *x = s == "bypassed" || s == "on" || s == "1"; return true; }
        if (id == ID_STEREO) { const string s = pedal::low(t); *x = s == "stereo" || s == "on" || s == "1"; return true; }
        if (id == ID_TWICE) { const string s = pedal::low(t); *x = s == "on" || s == "2x" || s == "1"; return true; }
        if (id == ID_PICKUP) { for (int k = 0; k < box::PICKUPS; k++) if (pedal::low(box::GUITARS[k].name) == pedal::low(t) || std::to_string(k) == t) { *x = k; return true; } return false; }
        if (id == ID_GATE) { for (int k = 0; k < GATES; k++) { const string s = pedal::low(b.text(id, k)); if (s == pedal::low(t) || s == pedal::low(t)+" db" || std::to_string(k) == t) { *x = k; return true; } } return false; }
        if (const auto* c = b.control(id); c && c->isSwitch()) { for (size_t k = 0; k < c->positions.size(); k++) if (pedal::low(c->positions[k]) == pedal::low(t)) { *x = box::place(*c, (int)k); return true; } return false; }
        else if (!c && id >= ID_SLOT && string(t) == "-") { *x = 0; return true; }
        char* e; const double v = strtod(t, &e); if (e == t) return false;
        *x = id == ID_IN || id == ID_OUT ? std::clamp(v, -TRIM, TRIM) : std::clamp(v/100, 0., 1.); return true;
    },
    [](const clap_plugin* p, const clap_input_events* i, const clap_output_events* o) { Box& b = self(p); if (i) for (uint32_t k = 0, n = i->size(i); k < n; k++) b.hear(i->get(i, k)); if (o) b.tell(o); }};

// --- What a project keeps: knobs by name and the whole pedal file, so it plays the same even when the file changes or goes missing
static const clap_plugin_state STATE = {
    [](const clap_plugin* p, const clap_ostream* s) {
        Box& b = self(p); char n[64]; auto num = [&](double x) { snprintf(n, sizeof n, "%.17g", x); return string(n); };
        string t = "PEDALBOX 1\nfile "+box::placeOf(b.dir, b.file)+"\nbypass "+num(b.off)+"\ninput "+num(b.in)+"\noutput "+num(b.out)+"\nstereo "+num(b.stereo)+"\npickup "+num(b.pickup)+"\ngate "+num(b.noise)+"\nvolume "+num(b.volume)+"\ntone "+num(b.tone)+"\ndouble "+num(b.twice)+"\n";
        for (size_t k = 0; k < b.pedal.controls.size(); k++) { const auto& c = b.pedal.controls[k]; t += "knob "+(c.isSwitch() ? c.positions[box::position(c, b.value[k])] : num(b.value[k]))+"\t"+c.name+"\n"; }
        t += "text\n"+b.pedal.text;
        for (size_t at = 0; at < t.size();) { const int64_t w = s->write(s, t.data()+at, t.size()-at); if (w <= 0) return false; at += (size_t)w; }
        return true;
    },
    [](const clap_plugin* p, const clap_istream* s) {
        Box& b = self(p); string t; char q[4096]; for (int64_t r; (r = s->read(s, q, sizeof q)) != 0;) { if (r < 0 || t.size() > 4000000) return false; t.append(q, (size_t)r); }
        if (t.rfind("PEDALBOX 1\n", 0) != 0) return false;
        vector<std::pair<string, string>> knobs; string folder; double off = 0, in = 0, out = 0, stereo = 0, pickup = 0, noise = 0, volume = 1, tone = 1, twice = 0; size_t at = 11; bool found = false;
        while (at < t.size()) {
            const size_t e = t.find('\n', at); if (e == string::npos) return false; const string l = t.substr(at, e-at); at = e+1; if (l == "text") { found = true; break; }
            const size_t c = l.find(' '); if (c == string::npos) continue; const string k = l.substr(0, c), v = l.substr(c+1);
            if (k == "file") folder = v; else if (k == "bypass") off = atof(v.c_str()); else if (k == "input") in = atof(v.c_str()); else if (k == "output") out = atof(v.c_str()); else if (k == "stereo") stereo = atof(v.c_str()); else if (k == "pickup") pickup = atof(v.c_str()); else if (k == "gate") noise = atof(v.c_str()); else if (k == "volume") volume = atof(v.c_str()); else if (k == "tone") tone = atof(v.c_str()); else if (k == "double") twice = atof(v.c_str());   // older projects lack the last ones
            else if (k == "knob") { const size_t m = v.find('\t'); if (m != string::npos) knobs.push_back({v.substr(m+1), v.substr(0, m)}); }
        }
        if (!found) return false;
        const string text = t.substr(at); b.dir = box::folder(here); box::fs::path file; bool changed = false;
        if (const auto f = box::find(b.dir, folder); !f.empty()) { file = f; try { changed = !box::same(pedal::load(f), text); } catch (...) {} }
        const double was[] = {b.off, b.in, b.out, b.stereo, b.pickup, b.noise, b.volume, b.tone, b.twice}; b.off = off > .5; b.in = std::clamp(in, -TRIM, TRIM); b.out = std::clamp(out, -TRIM, TRIM); b.stereo = stereo > .5; b.pickup = std::isfinite(pickup) ? box::guitar(pickup) : 0; b.noise = std::isfinite(noise) ? gateAt(noise) : 0; b.volume = std::isfinite(volume) ? std::clamp(volume, 0., 1.) : 1; b.tone = std::isfinite(tone) ? std::clamp(tone, 0., 1.) : 1; b.twice = twice > .5;
        if (!b.wear(text, file, &knobs, false)) { b.off = was[0]; b.in = was[1]; b.out = was[2]; b.stereo = was[3]; b.pickup = was[4]; b.noise = was[5]; b.volume = was[6]; b.tone = was[7]; b.twice = was[8]; return false; }
        b.changed = changed; return true;
    }};

// --- Life and death -------------------------------------------------------------------------------
static const char* FEATURES[] = {"audio-effect", "distortion", "mono", "stereo", nullptr};
static const clap_plugin_descriptor ABOUT = {{1, 2, 0}, "pcbstuff.pedal-box", "Pedal Box", "PCBstuff", "", "", "", "1.0.0-beta.1", "Plays guitar pedals from their schematics", FEATURES};

static const clap_plugin TABLE = {&ABOUT, nullptr,
    [](const clap_plugin* p) {
        Box& b = self(p); b.params = (const clap_host_params*)b.host->get_extension(b.host, "clap.params"); b.state = (const clap_host_state*)b.host->get_extension(b.host, "clap.state"); b.gui = (const clap_host_gui*)b.host->get_extension(b.host, "clap.gui"); b.delay = (const clap_host_latency*)b.host->get_extension(b.host, "clap.latency"); b.posixFd = (const clap_host_posix_fd_support*)b.host->get_extension(b.host, "clap.posix-fd-support"); b.timer = (const clap_host_timer_support*)b.host->get_extension(b.host, "clap.timer-support");
        live::block(); b.dir = box::folder(here); const clap_host_params* q = b.params; b.params = nullptr;   // nothing to rescan yet
        for (auto& f : box::scan(b.dir)) if (f.problem.empty() && b.wear(pedal::load(f.file), f.file, nullptr, false)) break;
        if (!b.engine && b.problem.empty()) b.problem = "No pedals in "+box::utf8(b.dir);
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
