// A pedal ready to play in a plugin: knobs that glide, switches that fade over, and the folder the pedals are read from.
#pragma once
#include "engine.h"
#include <atomic>
#include <memory>
#include <semaphore>
#include <thread>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#elif defined(__APPLE__)
#include <pthread/qos.h>
#elif defined(__linux__)
#include <pthread.h>
#include <sched.h>
#endif

namespace box {
namespace fs = std::filesystem;
using std::string; using std::vector;
constexpr int SLOTS = 32, COMBOS = 128, STEP = 32, UNITS = 3;              // knobs and switches per pedal; circuits behind switches; samples per slice (matches 32-sample pipeline chunk); max chained models
constexpr int KNOBS = SLOTS+2;                                             // with the guitar's own volume and tone, which come after the pedal's
inline int oversample(double sampleRate, bool twice) { return std::clamp((int)std::lround(192000/sampleRate), 1, pedal::OVER/2)*(1+twice); }

inline int position(const pedal::Control& c, double x) { return (int)std::lround(std::clamp(x, 0., 1.)*(c.positions.size()-1)); }
inline double place(const pedal::Control& c, int at) { return c.positions.size() < 2 ? 0 : at/double(c.positions.size()-1); }
inline double startOf(const pedal::Control& c) { return c.isSwitch() ? place(c, (int)c.start) : c.start; }

// The guitars the plugin can put in front of a pedal: typical inductance and resistance, 130 pF of winding and 5 m of cable, pots of 250 k for single coils and 500 k for humbuckers.
// Projects keep the place in this list, so new ones go last.
struct Guitar { const char* name; pedal::Pickup parts; };
inline const Guitar GUITARS[] = {{"Off", {}}, {"Single coil", {2.4, 6e3, 610e-12, 125e3}}, {"Humbucker", {4.4, 8e3, 630e-12, 250e3}}, {"Hot humbucker", {8, 16e3, 650e-12, 250e3}}};
constexpr int PICKUPS = 4;
inline int guitar(double x) { return (int)std::lround(std::clamp(x, 0., PICKUPS-1.)); }

// Every combination of switch positions is its own circuit, all worked out when the pedal is loaded, so nothing is built while audio runs.
// Combinations that connect the same parts share one, like the other channel's switches in an amp.
// With more than COMBOS of them, the rig is only for the present choice in the lists of a .menu, such as an amp's speaker; and if that is still too many, as with a row of DIP switches, for one combination
// of all the switches: when fits() says no, another() makes the next.
// A knob glides, in steps so short that they are not heard. A switch fades over to another circuit, and what that takes to find its resting voltages would hold up the sound, so a thread of the rig's own does it
// while the old circuit plays on. The change comes a fixed time after the switch, whether the thread is quick or slow, so the same moves always give the same sound.
// In stereo a circuit has two sides that share the knobs and whatever swings by itself. twice: they work at double the internal rate.
class Rig {
public:
    // front: the guitar, number `pickup` of the list; or one that is measured live, the one with this serial number.
    // externalOver: when true (multi-slot chain), Circuit runs directly at hz*over with no built-in FIR so Box shares one outer oversampler.
    Rig(const pedal::Pedal& p, const vector<double>& x, double sampleRate, bool two, bool twice, int pickup, const pedal::Pickup& front, uint32_t serial = 0, bool externalOver = false, double supply = 1.0)
        : pedal(p), scaled(pedal::withSupply(p, supply)), front(front), hz(sampleRate), sides(1+two), twice(twice), external(externalOver), ov(externalOver ? oversample(sampleRate, twice) : 1), pickup(pickup), serial(serial), supplyScale(std::clamp(supply, pedal::SUPPLY_MIN, pedal::SUPPLY_MAX)) {
        if (p.controls.size() > SLOTS) throw pedal::Error("too many knobs and switches (limit "+std::to_string(SLOTS)+")");
        for (size_t k = 0; k < p.controls.size(); k++) { at[k] = x[k]; if (p.controls[k].isSwitch()) seat[k] = position(p.controls[k], x[k]); }
        vector<vector<double>> kinds; for (int go = 0; go < 3 && kinds.empty(); go++) { for (size_t k = 0; k < p.controls.size(); k++) fixed[k] = p.controls[k].isSwitch() && (go == 2 || (go == 1 && p.controls[k].listed)); kinds = combine(); }
        at[SLOTS] = front.volume; at[SLOTS+1] = front.tone;
        for (const auto& v : kinds) all.push_back(std::make_unique<pedal::Circuit>(scaled, v, external ? hz*ov : hz, sides, front, external ? false : twice));
        std::copy(at, at+KNOBS, lag); std::copy(at, at+KNOBS, goal); now = chosen(); starvedFlag = supplyScale < 0.999 && pedal::opampStarved(scaled, *now); wait = fade = (int)(.02*hz); lead = (int)(.01*hz); for (int k = 0; k < PACES; k++) glide[k] = 1-std::exp(-(1<<k)/(.01*hz));
        helper = std::thread([this] {
#ifdef _WIN32
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
#elif defined(__APPLE__)
            pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
#endif
            pedal::flushZero();                                            // very small numbers count as zero, as where the sound is made
            for (;;) { go.acquire(); if (quit) return; ready(*job, plan); done.release(); }
        });
    }
    ~Rig() { finish(); quit = true; go.release(); helper.join(); }
    Rig(const Rig&) = delete; Rig& operator=(const Rig&) = delete;
#ifdef __GNUC__
    __attribute__((noinline))                                              // GCC 11 crashes when it puts this into Box::reform
#endif
    static int supplyKey(double s) { return (int)std::lround(std::clamp(s, pedal::SUPPLY_MIN, pedal::SUPPLY_MAX)*1000.); }
    static int64_t form(bool two, bool twice, int pickup, uint32_t serial, bool externalOver = false, double supply = 1.0) { int64_t guitar = pickup; if (serial && pickup) guitar = PICKUPS+int64_t(serial); return int64_t(two)+2*int64_t(twice)+4*int64_t(externalOver)+(int64_t(supplyKey(supply))<<3)+(guitar<<16); }
    int64_t form() const { return form(sides > 1, twice, pickup, serial, external, supplyScale); } uint32_t live() const { return serial; } double supply() const { return supplyScale; } bool starved() const { return starvedFlag; }   // form: what the settings beside the knobs made of it
    bool stereo() const { return sides > 1; } bool externalOver() const { return external; } int over() const { return ov; } int channels() const { return now->channels(); } double restOut(int ch = 0) const { return now->restOut(ch); } double rate() const { return hz; } double volts() const { return pedal.volts; } double voltsOut() const { return pedal.voltsOut; } int latency() const { return all[0]->latency(); }
    bool fits(const double* target) const { for (size_t k = 0; k < pedal.controls.size(); k++) if (fixed[k] && position(pedal.controls[k], target[k]) != seat[k]) return false; return true; }
    std::unique_ptr<Rig> another(const double* target) const { return with(target, front, serial, supplyScale); }
    std::unique_ptr<Rig> listed(const double* target) const { return with(target, GUITARS[pickup].parts, 0, supplyScale); }   // the same, but with the guitar from the list instead of the measured one
    std::unique_ptr<Rig> atSupply(const double* target, double s) const { return with(target, front, serial, s); }
    void jump(const double* target) { finish(); set(target); ready(*now, at); }   // no gliding: nothing is playing
    // While the pedal is bypassed nothing plays, and the thread gets it ready for the moment when it is switched on: it has only to be woken then.
    void keep(const double* target) { if (busy && !done.try_acquire()) return; busy = false; if (played || !std::equal(at, at+KNOBS, target)) { set(target); begin(now, at); } }
    void wake(const double* target) { finish(); const bool fresh = !played; const auto* was = now; if (!fresh || !std::equal(at, at+KNOBS, target)) { set(target); if (fresh && now == was) { tune(*now, at); now->calm(); } else ready(*now, at); } enter(); }
    // The sound is let in slowly, since a circuit at rest answers with a thump. It should not be heard for the first entry() samples.
    void enter() { soft = lead; } bool entering() const { return soft > 0; } int entry() const { return lead; } int fading() const { return fade; } int waiting() const { return wait; }
    static double curve(double x) { return x*x*(3-2*x); }                  // from 0 to 1 without a corner

    // n is at most STEP. target: where the KNOBS should be, or null to leave them where they were to go. In mono the pedal hears the left channel and plays on both, or its two outputs left and right.
    void run(const double (*in)[STEP], double (*out)[STEP], int n, const double* target) {
        played = true; const int dials = (int)pedal.controls.size();
        if (target) {
            bool same = false; for (int k = 0; k < dials; k++) if (!pedal.controls[k].isSwitch()) aim(k, target[k]); else if (at[k] != target[k] && !change && !fixed[k]) { at[k] = lag[k] = goal[k] = target[k]; same = true; }
            if (pickup) for (int g = SLOTS; g < KNOBS; g++) aim(g, target[g]);
            if (same) { if (next = chosen(); next != now) { change = wait+lead+fade; begin(next, goal); } else { tune(*now, at); if (!gliding) now->calm(); } }
        }
        const int many = now->channels(); for (int k = 0; k < n; k++) {
            if (change && change == lead+fade) { finish(); old = now; now = next; soft = lead; tune(*now, at); if (!gliding) now->calm(); }
            if (gliding && due-- <= 0) move();
            const double w = soft ? curve(1-double(soft--)/lead) : 1, u[2] = {in[0][k], in[1][k]}, v[2] = {w*u[0], w*u[1]}; double y[2], z[2]; now->sample(v, y);
            if (change && change-- <= lead+fade) { old->sample(u, z); const double q = curve(std::min(1., double(change)/fade)); for (int s = 0; s < many; s++) y[s] += q*(z[s]-y[s]); if (!change) old = nullptr; }
            out[0][k] = y[0]; out[1][k] = y[many-1];
        }
    }

    // Internal-rate stepping for multi-slot chains (externalOver == true): inL/inR/outL/outR hold n*ov internal samples.
    // Knob glides, switch fades, and entry fades advance once per host sample, matching single-slot timing identically.
    void runInternal(const double* inL, const double* inR, double* outL, double* outR, int n, const double* target) {
        played = true; const int dials = (int)pedal.controls.size();
        if (target) {
            bool same = false; for (int k = 0; k < dials; k++) if (!pedal.controls[k].isSwitch()) aim(k, target[k]); else if (at[k] != target[k] && !change && !fixed[k]) { at[k] = lag[k] = goal[k] = target[k]; same = true; }
            if (pickup) for (int g = SLOTS; g < KNOBS; g++) aim(g, target[g]);
            if (same) { if (next = chosen(); next != now) { change = wait+lead+fade; begin(next, goal); } else { tune(*now, at); if (!gliding) now->calm(); } }
        }
        const int many = now->channels();
        for (int k = 0; k < n; k++) {
            if (change && change == lead+fade) { finish(); old = now; now = next; soft = lead; tune(*now, at); if (!gliding) now->calm(); }
            if (gliding && due-- <= 0) move();
            const double w = soft ? curve(1-double(soft--)/lead) : 1;
            const bool xfade = change && change-- <= lead+fade;
            const double q = xfade ? curve(std::min(1., double(change)/fade)) : 0;
            const int base = k*ov;
            for (int j = 0; j < ov; j++) {
                const double u[2] = {inL[base+j], inR[base+j]}, v[2] = {w*u[0], w*u[1]}; double y[2], z[2];
                now->sample(v, y);
                if (xfade) { old->sample(u, z); for (int s = 0; s < many; s++) y[s] += q*(z[s]-y[s]); }
                outL[base+j] = y[0]; outR[base+j] = y[many-1];
            }
            if (xfade && !change) old = nullptr;
        }
    }

private:
    pedal::Pedal pedal, scaled; pedal::Pickup front; double hz; int sides; bool twice, external; int ov; int pickup; uint32_t serial; double supplyScale; bool starvedFlag = false; vector<std::unique_ptr<pedal::Circuit>> all; vector<size_t> circuit; int seat[SLOTS] = {}; bool fixed[SLOTS] = {};   // fixed: switches that this rig has only in one position, the one in seat
    // at: where the knobs are. Each follows lag, which follows goal, so it starts and stops without a jerk. A step is 1, 2, 4... samples, as many as the circuit needs to keep up
    static constexpr int PACES = 7; double at[KNOBS] = {}, lag[KNOBS] = {}, goal[KNOBS] = {}, glide[PACES]; int pace = 0, due = 0; bool gliding = false, played = false;   // played: not at rest any more
    pedal::Circuit *now, *old = nullptr, *next = nullptr; int wait, lead, fade, change = 0, soft = 0;   // samples until a switch is heard, for the new circuit to get going, and to fade over; what is left of all three; of the slow start
    std::thread helper; std::binary_semaphore go{0}, done{0}; pedal::Circuit* job = nullptr; double plan[KNOBS] = {}; bool busy = false, quit = false;   // the thread touches nothing but job and plan
    void begin(pedal::Circuit* c, const double* x) { job = c; std::copy(x, x+KNOBS, plan); busy = true; go.release(); }
    void finish() { if (busy) done.acquire(); busy = false; }
    void set(const double* x) { std::copy(x, x+KNOBS, at); std::copy(x, x+KNOBS, lag); std::copy(x, x+KNOBS, goal); gliding = played = false; change = soft = due = 0; old = nullptr; now = chosen(); }
    void ready(pedal::Circuit& c, const double* x) const { tune(c, x); c.calm(); try { c.rest(true); } catch (...) {} }
    void aim(int k, double x) { if (goal[k] == x) return; goal[k] = x; if (!gliding) due = 0; gliding = true; }
    void move() {
        const double g = glide[pace]; const int dials = (int)pedal.controls.size(); gliding = false;
        for (int k = 0; k < KNOBS; k++) {
            if (at[k] == goal[k] && lag[k] == goal[k]) continue; lag[k] += (goal[k]-lag[k])*g; at[k] += (lag[k]-at[k])*g;
            if (std::max(std::abs(goal[k]-lag[k]), std::abs(goal[k]-at[k])) < 1e-5) at[k] = lag[k] = goal[k]; else gliding = true;
            const int knob = k < SLOTS ? k : dials+k-SLOTS; now->turn(knob, at[k]); if (old) old->turn(knob, at[k]);
        }
        for (pedal::Circuit* c : {now, old}) if (c) { c->fold(); if (!gliding) c->calm(); }
        const double most = 1e-8*hz*now->effort()/3*(1+!!old); for (pace = 0; pace < PACES-1 && (1<<pace) < most; pace++) {} due = (1<<pace)-1;
    }
    pedal::Circuit* chosen() const { size_t s = 0, m = 1; for (size_t k = 0; k < pedal.controls.size(); k++) if (pedal.controls[k].isSwitch() && !fixed[k]) { s += m*position(pedal.controls[k], at[k]); m *= pedal.controls[k].positions.size(); } return all[circuit[s]].get(); }
    std::unique_ptr<Rig> with(const double* target, pedal::Pickup guitar, uint32_t number, double supply) const { guitar.volume = target[SLOTS]; guitar.tone = target[SLOTS+1]; return std::make_unique<Rig>(pedal, vector<double>(target, target+pedal.controls.size()), hz, sides > 1, twice, pickup, guitar, number, external, supply); }
    // The switches that are not fixed, in every combination: which circuit each one takes, and the positions of each circuit. Nothing if there are more than COMBOS circuits.
    vector<vector<double>> combine() {
        constexpr size_t MANY = 65536; const auto& c = pedal.controls; size_t n = 1; for (size_t k = 0; k < c.size(); k++) if (c[k].isSwitch() && !fixed[k]) n = std::min(n*c[k].positions.size(), MANY+1);
        std::map<string, size_t> known; vector<vector<double>> kinds; circuit.clear(); if (n > MANY) return {};
        for (size_t s = 0; s < n; s++) {
            vector<double> v(at, at+c.size()); size_t rest = s;
            for (size_t k = 0; k < v.size(); k++) if (fixed[k]) v[k] = seat[k]; else if (c[k].isSwitch()) { v[k] = double(rest%c[k].positions.size()); rest /= c[k].positions.size(); }
            const auto [i, fresh] = known.try_emplace(wiring(v), kinds.size()); circuit.push_back(i->second); if (fresh) kinds.push_back(v);
            if (kinds.size() > COMBOS) return {};
        }
        return kinds;
    }
    string wiring(const vector<double>& v) const {                         // what the switches connect: the parts in use, the closed contacts, and the position where a part turns with a switch, but for a counter, which follows it while it runs
        auto on = [&](const string& c, const vector<int>& at) { return std::find(at.begin(), at.end(), (int)v[pedal.control(c)]) != at.end(); };
        string r; for (const pedal::Part& q : pedal.parts) {
            const bool in = (q.onlyControl.empty() || on(q.onlyControl, q.only)) && (q.kind != 'S' || on(q.control, q.at)); r += in ? '1' : '0';
            if (in && !strchr("SN", q.kind) && !q.control.empty()) if (const int c = pedal.control(q.control); pedal.controls[c].isSwitch()) r += char('A'+(int)v[c]);
        }
        return r;
    }
    void tune(pedal::Circuit& c, const double* x) const { for (size_t k = 0; k < pedal.controls.size(); k++) c.turn((int)k, !pedal.controls[k].isSwitch() ? x[k] : fixed[k] ? seat[k] : position(pedal.controls[k], x[k])); if (pickup) for (int g = 0; g < 2; g++) c.turn((int)pedal.controls.size()+g, x[SLOTS+g]); c.fold(); }
};

// --- The folder -----------------------------------------------------------------------------------
// A folder in it is a pedal, or a category with pedals of its own.
struct Found { string name; fs::path file; string problem, group; };       // problem: why the file cannot be played; group: the category's name

inline string utf8(const fs::path& p) { const auto s = p.u8string(); return string(s.begin(), s.end()); }

// "pedals" beside the plugin (or its .clap/.vst3 bundle), inside Contents/Resources, or one level up; or the folder written in "Pedal Box folder.txt" beside it.
inline fs::path folder(const fs::path& plugin) {
    std::error_code e;
    const fs::path dir = plugin.parent_path();
    const fs::path bundle = dir.parent_path().filename() == "Contents" ? dir.parent_path().parent_path() : plugin;
    const fs::path here = bundle.parent_path();
    for (const fs::path& base : {here, dir}) {
        if (std::ifstream f(base/"Pedal Box folder.txt"); f) {
            string l; std::getline(f, l); while (!l.empty() && isspace((unsigned char)l.back())) l.pop_back();
            const fs::path p(std::u8string(l.begin(), l.end())); if (fs::is_directory(p, e)) return p;
        }
    }
    for (const fs::path& p : {here/"pedals", bundle/"Contents"/"Resources"/"pedals", here.parent_path()/"pedals"}) if (fs::is_directory(p, e)) return p;
    return here/"pedals";
}
// The file that makes a folder a pedal: pedal.txt, or else its only netlist.
inline fs::path fileIn(const fs::path& dir) {
    std::error_code e; if (const fs::path f = dir/"pedal.txt"; fs::is_regular_file(f, e)) return f;
    fs::path r; int n = 0; for (fs::directory_iterator i(dir, e), end; !e && i != end; i.increment(e)) if (std::error_code x; pedal::low(utf8(i->path().extension())) == ".cir" && i->is_regular_file(x)) { r = i->path(); n++; }
    return n == 1 ? r : fs::path();
}
inline vector<Found> scan(const fs::path& dir) {
    vector<Found> r; std::error_code e;
    auto add = [&](const fs::path& at, const string& group) {
        const fs::path f = fileIn(at); if (f.empty()) return false;
        try { r.push_back({pedal::parse(pedal::load(f)).name, f, "", group}); } catch (const std::exception& q) { r.push_back({utf8(at.filename()), f, q.what(), group}); }
        return true;
    };
    for (fs::directory_iterator i(dir, e), end; !e && i != end; i.increment(e)) if (!add(i->path(), ""))
        { std::error_code x; for (fs::directory_iterator k(i->path(), x), stop; !x && k != stop; k.increment(x)) add(k->path(), utf8(i->path().filename())); }
    std::sort(r.begin(), r.end(), [](const Found& a, const Found& b) { return pedal::low(a.name) < pedal::low(b.name); }); return r;
}
// What a project remembers of a pedal's place: "Category/Pedal", or just "Pedal".
inline string placeOf(const fs::path& dir, const fs::path& file) {
    if (file.empty()) return ""; const fs::path at = file.parent_path(), up = at.parent_path(); std::error_code e;
    return (up.empty() || fs::equivalent(up, dir, e) ? "" : utf8(up.filename())+"/")+utf8(at.filename());
}
// And back. A pedal that has moved to another category since is found by its own folder's name.
inline fs::path find(const fs::path& dir, const string& place) {
    const size_t cut = place.find('/'); const string group = cut == string::npos ? "" : place.substr(0, cut), name = cut == string::npos ? place : place.substr(cut+1);
    auto bad = [](const string& s) { return s.empty() || s.find_first_not_of(". ") == string::npos || s.find_first_of("/\\:") != string::npos; }; if (bad(name) || (cut != string::npos && bad(group))) return {};
    auto in = [&](const fs::path& d) { return fileIn(d/fs::path(std::u8string(name.begin(), name.end()))); }; std::error_code e;
    if (!group.empty()) if (const fs::path f = in(dir/fs::path(std::u8string(group.begin(), group.end()))); !f.empty()) return f;
    if (const fs::path f = in(dir); !f.empty()) return f;
    for (fs::directory_iterator i(dir, e), end; !e && i != end; i.increment(e)) if (fileIn(i->path()).empty()) if (const fs::path f = in(i->path()); !f.empty()) return f;
    return {};
}
// Whether two pedal files say the same: comments do not count.
inline bool same(const string& a, const string& b) {
    auto bare = [](const string& s) { string r; for (size_t at = 0; at < s.size();) { const size_t e = std::min(s.find('\n', at), s.size()), w = s.find_first_not_of(" \t", at); if (w >= e || s[w] != '*') { r.append(s, at, e-at); r += '\n'; } at = e+1; } return r; };
    return a == b || bare(a) == bare(b);
}
}
