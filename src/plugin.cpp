// The plugin: finds pedals in a folder, plays one of them and keeps a copy of it in the project.
#define _CRT_SECURE_NO_WARNINGS
#include "clap.h"
#include "box.h"
#include <cstdio>

using std::string; using std::vector; using box::SLOTS;
enum : uint32_t { ID_OFF = 0, ID_IN = 1, ID_OUT = 2, ID_SLOT = 10 };       // parameter numbers, fixed for good: projects refer to them
constexpr double TRIM = 24;                                                // dB either way

struct Touch { char kind; uint32_t id; double value; };                    // 'b'egin, 'v'alue, 'e'nd: a hand on a knob in the window, on its way to the host

template<class T, int N> struct Ring {                                     // one thread puts, one takes
    T data[N]; std::atomic<unsigned> in{0}, out{0};
    bool put(const T& x) { const unsigned a = in; if (a-out == N) return false; data[a%N] = x; in = a+1; return true; }
    bool take(T& x) { const unsigned a = out; if (a == in) return false; x = data[a%N]; out = a+1; return true; }
};

class View;
struct Box {
    clap_plugin plugin; const clap_host* host; const clap_host_params* params = nullptr; const clap_host_state* state = nullptr; const clap_host_gui* gui = nullptr;
    // main thread
    pedal::Pedal pedal; box::fs::path file, dir; string problem; bool changed = false; double rate = 48000; bool active = false; View* view = nullptr;
    // shared
    std::atomic<double> value[SLOTS] = {}, in{0}, out{0}, off{0}; std::atomic<box::Engine*> pending{nullptr}; Ring<box::Engine*, 16> trash; Ring<Touch, 1024> touches; std::atomic<bool> restart{false};
    // audio thread
    box::Engine *engine = nullptr, *leaving = nullptr; int swap = 0, swapLength = 1; double gate = 1, gainIn = 1, gainOut = 1, dry[64] = {}; int dp = 0; bool asleep = false;

    ~Box() { empty(); delete pending.exchange(nullptr); delete engine; delete leaving; }
    void empty() { box::Engine* e; while (trash.take(e)) delete e; }
    std::atomic<double>* find(uint32_t id) { return id == ID_OFF ? &off : id == ID_IN ? &in : id == ID_OUT ? &out : id >= ID_SLOT && id < ID_SLOT+SLOTS ? &value[id-ID_SLOT] : nullptr; }
    const pedal::Control* control(uint32_t id) const { return id >= ID_SLOT && id-ID_SLOT < pedal.controls.size() ? &pedal.controls[id-ID_SLOT] : nullptr; }
    double startOf(uint32_t id) const { const pedal::Control* c = control(id); return c ? box::startOf(*c) : 0; }

    string text(uint32_t id, double x) const {
        char b[64]; if (id == ID_OFF) return x > .5 ? "Bypassed" : "Playing";
        if (id == ID_IN || id == ID_OUT) { snprintf(b, sizeof b, "%+.1f dB", x); return b; }
        const pedal::Control* c = control(id); if (!c) return "-";
        if (c->isSwitch()) return c->positions[box::position(*c, x)];
        snprintf(b, sizeof b, "%.0f %%", 100*x); return b;
    }

    // Main thread: put a pedal on. keep: carry over the knobs that have the same name, else start where the pedal file says.
    bool wear(const string& text, const box::fs::path& from, const vector<std::pair<string, string>>* saved, bool keep) {
        pedal::Pedal p; vector<double> x; std::unique_ptr<box::Engine> e;
        try {
            p = pedal::parse(text);
            for (const pedal::Control& c : p.controls) {
                double v = box::startOf(c);
                if (keep) for (size_t k = 0; k < pedal.controls.size(); k++) if (pedal.controls[k].name == c.name && pedal.controls[k].isSwitch() == c.isSwitch()) v = c.isSwitch() ? named(c, pedal.controls[k].positions[box::position(pedal.controls[k], value[k])], v) : value[k].load();
                if (saved) for (auto& [n, s] : *saved) if (n == c.name) { if (c.isSwitch()) v = named(c, s, v); else v = std::clamp(atof(s.c_str()), 0., 1.); }
                x.push_back(v);
            }
            e = std::make_unique<box::Engine>(p, x, rate);
        } catch (const std::exception& q) { problem = q.what(); return false; }
        pedal = p; file = from; problem.clear(); changed = false; for (int k = 0; k < SLOTS; k++) value[k] = k < (int)x.size() ? x[k] : 0;
        empty(); delete pending.exchange(active ? e.release() : nullptr); if (!active) { delete engine; delete leaving; leaving = nullptr; engine = e.release(); }
        if (params) params->rescan(host, CLAP_PARAM_RESCAN_INFO|CLAP_PARAM_RESCAN_VALUES|CLAP_PARAM_RESCAN_TEXT);
        return true;
    }
    static double named(const pedal::Control& c, const string& position, double otherwise) { for (size_t k = 0; k < c.positions.size(); k++) if (c.positions[k] == position) return box::place(c, (int)k); return otherwise; }
    bool open(const box::fs::path& f, bool keep) {
        string t; try { t = box::read(f); } catch (const std::exception& q) { problem = q.what(); return false; }
        if (!wear(t, f, nullptr, keep)) return false;
        if (state) state->mark_dirty(host);
        return true;
    }

    // A hand in the window. The host hears of it from the audio thread, or from flush() when nothing plays.
    void touch(char kind, uint32_t id, double x = 0) { if (kind == 'v') if (auto* p = find(id)) p->store(x); touches.put({kind, id, x}); if (params) params->request_flush(host); }

    void hear(const clap_event_header* h) {
        if (h->space_id != 0 || h->type != CLAP_EVENT_PARAM_VALUE) return;
        const auto* e = (const clap_event_param_value*)h; const bool db = e->param_id == ID_IN || e->param_id == ID_OUT;
        if (auto* p = find(e->param_id)) if (std::isfinite(e->value)) p->store(std::clamp(e->value, db ? -TRIM : 0., db ? TRIM : 1.));
    }
    void tell(const clap_output_events* o) {
        Touch t; while (touches.take(t)) {
            if (t.kind == 'v') { clap_event_param_value e{{sizeof e, 0, 0, CLAP_EVENT_PARAM_VALUE, 0}, t.id, nullptr, -1, -1, -1, -1, t.value}; o->try_push(o, &e.header); }
            else { clap_event_param_gesture e{{sizeof e, 0, 0, uint16_t(t.kind == 'b' ? CLAP_EVENT_PARAM_GESTURE_BEGIN : CLAP_EVENT_PARAM_GESTURE_END), 0}, t.id}; o->try_push(o, &e.header); }
        }
    }

    // Audio thread: one channel in, one out, n at most box::STEP.
    void play(const double* x, double* y, int n) {
        if (!leaving) if (box::Engine* e = pending.exchange(nullptr)) { leaving = engine; engine = e; swap = swapLength = (int)(.02*rate); }
        const bool on = off < .5; const double step = 1/(.01*rate); const int late = engine ? engine->latency() : 0; double wet[box::STEP] = {}, was[box::STEP] = {}, u[box::STEP];
        if (on && asleep && engine) { engine->jump(value); asleep = false; }
        if (!asleep && engine) {
            const double full = engine->pedal.volts, a = std::pow(10, in/20)*full, b = std::pow(10, out/20)/full, c = 1-std::exp(-1/(.01*rate));
            for (int k = 0; k < n; k++) { gainIn += (a-gainIn)*c; u[k] = x[k]*gainIn; }
            engine->run(u, wet, n, value);
            if (leaving) { leaving->run(u, was, n, nullptr); for (int k = 0; k < n; k++) { const double w = double(std::max(swap, 0))/swapLength; wet[k] += w*(was[k]-wet[k]); swap--; } if (swap <= 0 && trash.put(leaving)) { leaving = nullptr; host->request_callback(host); } }
            for (int k = 0; k < n; k++) { gainOut += (b-gainOut)*c; wet[k] *= gainOut; }
        }
        for (int k = 0; k < n; k++) {
            dry[dp] = x[k]; const double d = dry[(dp-late)&63]; dp = (dp+1)&63; gate = on ? std::min(gate+step, 1.) : std::max(gate-step, 0.); y[k] = d+gate*(wet[k]-d);
        }
        if (!on && gate == 0 && !leaving) asleep = true;                   // switched off and faded out: no need to work
    }
    void settle() { if (engine) { engine->jump(value); const double full = engine->pedal.volts; gainIn = std::pow(10, in/20)*full; gainOut = std::pow(10, out/20)/full; } gate = off < .5; asleep = off >= .5; std::fill(std::begin(dry), std::end(dry), 0.); }
};
static Box& self(const clap_plugin* p) { return *(Box*)p->plugin_data; }
static box::fs::path here;                                                 // where the plugin file is

#include "window.h"

// --- Sound ----------------------------------------------------------------------------------------
static bool activate(const clap_plugin* p, double rate, uint32_t, uint32_t) {
    Box& b = self(p); const bool other = rate != b.rate; b.rate = rate; b.empty();
    if (box::Engine* e = b.pending.exchange(nullptr)) { delete b.engine; b.engine = e; }
    delete b.leaving; b.leaving = nullptr;
    if (b.engine && (other || b.engine->rate != rate)) { vector<double> x(b.value, b.value+b.pedal.controls.size()); try { auto* e = new box::Engine(b.pedal, x, rate); delete b.engine; b.engine = e; } catch (const std::exception& q) { b.problem = q.what(); delete b.engine; b.engine = nullptr; } }
    b.settle(); b.active = true; return true;
}
static int32_t process(const clap_plugin* p, const clap_process* c) {
    Box& b = self(p); const unsigned mode = _mm_getcsr(); _mm_setcsr(mode|0x8040);   // very small numbers count as zero
    const clap_input_events* ev = c->in_events; const uint32_t events = ev ? ev->size(ev) : 0, frames = c->frames_count; uint32_t e = 0;
    const float* x = c->audio_inputs_count && c->audio_inputs[0].channel_count ? c->audio_inputs[0].data32[0] : nullptr;   // a pedal is mono: it hears the left channel
    for (uint32_t at = 0; at < frames;) {
        uint32_t end = std::min(at+box::STEP, frames);
        for (; e < events; e++) { const auto* h = ev->get(ev, e); if (h->time > at) { end = std::min(end, h->time); break; } b.hear(h); }
        double u[box::STEP], y[box::STEP]; const int n = int(end-at); for (int k = 0; k < n; k++) { u[k] = x ? x[at+k] : 0; if (!std::isfinite(u[k])) u[k] = 0; }
        b.play(u, y, n);
        for (uint32_t o = 0; o < c->audio_outputs_count; o++) for (uint32_t q = 0; q < c->audio_outputs[o].channel_count; q++) for (int k = 0; k < n; k++) c->audio_outputs[o].data32[q][at+k] = (float)y[k];
        at = end;
    }
    for (; e < events; e++) b.hear(ev->get(ev, e));
    if (c->out_events) b.tell(c->out_events);
    _mm_setcsr(mode); return CLAP_PROCESS_CONTINUE;
}

static const clap_plugin_audio_ports PORTS = {
    [](const clap_plugin*, bool) -> uint32_t { return 1; },
    [](const clap_plugin*, uint32_t i, bool input, clap_audio_port_info* o) { if (i) return false; *o = {}; o->id = input ? 0 : 1; strcpy(o->name, input ? "In" : "Out"); o->flags = 1; o->channel_count = 2; o->port_type = "stereo"; o->in_place_pair = input ? 1 : 0; return true; }};
static const clap_plugin_latency LATENCY = {[](const clap_plugin* p) -> uint32_t { return self(p).engine ? self(p).engine->latency() : 31; }};

// --- Parameters: sixteen slots that take the names of the pedal's knobs and switches --------------
static const clap_plugin_params PARAMS = {
    [](const clap_plugin*) -> uint32_t { return 3+SLOTS; },
    [](const clap_plugin* p, uint32_t i, clap_param_info* o) {
        if (i >= 3+SLOTS) return false;
        Box& b = self(p); *o = {}; o->id = i < 3 ? i : ID_SLOT+i-3; o->flags = CLAP_PARAM_IS_AUTOMATABLE; o->max_value = 1;
        if (i == 0) { o->flags |= CLAP_PARAM_IS_STEPPED|CLAP_PARAM_IS_BYPASS; strcpy(o->name, "Bypass"); }
        else if (i < 3) { strcpy(o->name, i == 1 ? "Input trim" : "Output trim"); o->min_value = -TRIM; o->max_value = TRIM; }
        else if (const auto* c = b.control(o->id)) { snprintf(o->name, sizeof o->name, "%s", c->name.c_str()); o->default_value = box::startOf(*c); }
        else { snprintf(o->name, sizeof o->name, "(unused %u)", i-2); o->flags |= CLAP_PARAM_IS_HIDDEN; }
        return true;
    },
    [](const clap_plugin* p, uint32_t id, double* x) { auto* v = self(p).find(id); if (!v) return false; *x = *v; return true; },
    [](const clap_plugin* p, uint32_t id, double x, char* o, uint32_t n) { if (!self(p).find(id)) return false; snprintf(o, n, "%s", self(p).text(id, x).c_str()); return true; },
    [](const clap_plugin* p, uint32_t id, const char* t, double* x) {
        Box& b = self(p); if (!b.find(id)) return false;
        if (id == ID_OFF) { const string s = pedal::low(t); *x = s == "bypassed" || s == "on" || s == "1"; return true; }
        if (const auto* c = b.control(id); c && c->isSwitch()) { for (size_t k = 0; k < c->positions.size(); k++) if (pedal::low(c->positions[k]) == pedal::low(t)) { *x = box::place(*c, (int)k); return true; } return false; }
        char* e; const double v = strtod(t, &e); if (e == t) return false;
        *x = id < ID_SLOT ? std::clamp(v, -TRIM, TRIM) : std::clamp(v/100, 0., 1.); return true;
    },
    [](const clap_plugin* p, const clap_input_events* i, const clap_output_events* o) { Box& b = self(p); if (i) for (uint32_t k = 0, n = i->size(i); k < n; k++) b.hear(i->get(i, k)); if (o) b.tell(o); }};

// --- What a project keeps: knobs by name and the whole pedal file, so it plays the same even when the file changes or goes missing
static const clap_plugin_state STATE = {
    [](const clap_plugin* p, const clap_ostream* s) {
        Box& b = self(p); char n[64]; auto num = [&](double x) { snprintf(n, sizeof n, "%.17g", x); return string(n); };
        string t = "PEDALBOX 1\nfile "+box::utf8(b.file.parent_path().filename())+"\nbypass "+num(b.off)+"\ninput "+num(b.in)+"\noutput "+num(b.out)+"\n";
        for (size_t k = 0; k < b.pedal.controls.size(); k++) { const auto& c = b.pedal.controls[k]; t += "knob "+(c.isSwitch() ? c.positions[box::position(c, b.value[k])] : num(b.value[k]))+"\t"+c.name+"\n"; }
        t += "text\n"+b.pedal.text;
        for (size_t at = 0; at < t.size();) { const int64_t w = s->write(s, t.data()+at, t.size()-at); if (w <= 0) return false; at += (size_t)w; }
        return true;
    },
    [](const clap_plugin* p, const clap_istream* s) {
        Box& b = self(p); string t; char q[4096]; for (int64_t r; (r = s->read(s, q, sizeof q)) != 0;) { if (r < 0 || t.size() > 4000000) return false; t.append(q, (size_t)r); }
        if (t.rfind("PEDALBOX 1\n", 0) != 0) return false;
        vector<std::pair<string, string>> knobs; string folder; double off = 0, in = 0, out = 0; size_t at = 11; bool found = false;
        while (at < t.size()) {
            const size_t e = t.find('\n', at); if (e == string::npos) return false; const string l = t.substr(at, e-at); at = e+1; if (l == "text") { found = true; break; }
            const size_t c = l.find(' '); if (c == string::npos) continue; const string k = l.substr(0, c), v = l.substr(c+1);
            if (k == "file") folder = v; else if (k == "bypass") off = atof(v.c_str()); else if (k == "input") in = atof(v.c_str()); else if (k == "output") out = atof(v.c_str());
            else if (k == "knob") { const size_t m = v.find('\t'); if (m != string::npos) knobs.push_back({v.substr(m+1), v.substr(0, m)}); }
        }
        if (!found) return false;
        const string text = t.substr(at); b.dir = box::folder(here); box::fs::path file; bool changed = false;
        if (!folder.empty() && folder != ".." && folder.find_first_of("/\\:") == string::npos) { std::error_code x; const auto f = b.dir/box::fs::path(std::u8string(folder.begin(), folder.end()))/"pedal.txt"; if (box::fs::is_regular_file(f, x)) { file = f; try { changed = box::read(f) != text; } catch (...) {} } }
        b.off = off > .5; b.in = std::clamp(in, -TRIM, TRIM); b.out = std::clamp(out, -TRIM, TRIM);
        if (!b.wear(text, file, &knobs, false)) return false;
        b.changed = changed; return true;
    }};

// --- Life and death -------------------------------------------------------------------------------
static const char* FEATURES[] = {"audio-effect", "distortion", "mono", nullptr};
static const clap_plugin_descriptor ABOUT = {{1, 2, 0}, "pcbstuff.pedal-box", "Pedal Box", "PCBstuff", "", "", "", "1.0.0", "Plays guitar pedals from their schematics", FEATURES};

static const clap_plugin TABLE = {&ABOUT, nullptr,
    [](const clap_plugin* p) {
        Box& b = self(p); b.params = (const clap_host_params*)b.host->get_extension(b.host, "clap.params"); b.state = (const clap_host_state*)b.host->get_extension(b.host, "clap.state"); b.gui = (const clap_host_gui*)b.host->get_extension(b.host, "clap.gui");
        b.dir = box::folder(here); const clap_host_params* q = b.params; b.params = nullptr;   // nothing to rescan yet
        for (auto& f : box::scan(b.dir)) if (f.problem.empty() && b.wear(box::read(f.file), f.file, nullptr, false)) break;
        if (!b.engine && b.problem.empty()) b.problem = "No pedals in "+box::utf8(b.dir);
        b.params = q; return true;
    },
    [](const clap_plugin* p) { Box* b = &self(p); delete b->view; delete b; }, activate, [](const clap_plugin* p) { self(p).active = false; },
    [](const clap_plugin*) { return true; }, [](const clap_plugin*) {}, [](const clap_plugin* p) { self(p).settle(); }, process,
    [](const clap_plugin*, const char* id) -> const void* {
        const string s = id; return s == "clap.audio-ports" ? (const void*)&PORTS : s == "clap.params" ? (const void*)&PARAMS : s == "clap.state" ? (const void*)&STATE : s == "clap.latency" ? (const void*)&LATENCY : s == "clap.gui" ? (const void*)&GUI : nullptr;
    },
    [](const clap_plugin* p) { self(p).empty(); }};

static const clap_plugin_factory FACTORY = {[](const clap_plugin_factory*) -> uint32_t { return 1; }, [](const clap_plugin_factory*, uint32_t i) -> const clap_plugin_descriptor* { return i ? nullptr : &ABOUT; },
    [](const clap_plugin_factory*, const clap_host* h, const char* id) -> const clap_plugin* { if (string(id) != ABOUT.id) return nullptr; Box* b = new Box; b->host = h; b->plugin = TABLE; b->plugin.plugin_data = b; return &b->plugin; }};

extern "C" __declspec(dllexport) const clap_plugin_entry clap_entry = {{1, 2, 0}, [](const char* path) { here = box::fs::path(std::u8string(path, path+strlen(path))); return true; }, [] {}, [](const char* id) -> const void* { return string(id) == "clap.plugin-factory" ? &FACTORY : nullptr; }};
