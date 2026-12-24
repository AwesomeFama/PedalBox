// A pedal ready to play in a plugin: knobs that glide, switches that fade over, and the folder the pedals are read from.
#pragma once
#include "engine.h"
#include <atomic>
#include <memory>

namespace box {
namespace fs = std::filesystem;
using std::string; using std::vector;
constexpr int SLOTS = 16, COMBOS = 128, STEP = 16;                         // knobs and switches per pedal; positions of all switches together; samples between knob moves

inline int position(const pedal::Control& c, double x) { return (int)std::lround(std::clamp(x, 0., 1.)*(c.positions.size()-1)); }
inline double place(const pedal::Control& c, int at) { return c.positions.size() < 2 ? 0 : at/double(c.positions.size()-1); }
inline double startOf(const pedal::Control& c) { return c.isSwitch() ? place(c, (int)c.start) : c.start; }

// Every combination of switch positions is its own circuit, all worked out when the pedal is loaded, so nothing is built while audio runs.
class Engine {
public:
    pedal::Pedal pedal; double rate;
    Engine(const pedal::Pedal& p, const vector<double>& x, double sampleRate) : pedal(p), rate(sampleRate) {
        if (p.controls.size() > SLOTS) throw pedal::Error("too many knobs and switches (limit "+std::to_string(SLOTS)+")");
        size_t n = 1; for (auto& c : p.controls) if (c.isSwitch()) n *= c.positions.size();
        if (n > COMBOS) throw pedal::Error("too many switch positions together (limit "+std::to_string(COMBOS)+")");
        for (size_t k = 0; k < p.controls.size(); k++) at[k] = x[k];
        for (size_t s = 0; s < n; s++) {
            vector<double> v(at, at+p.controls.size()); size_t rest = s;
            for (size_t k = 0; k < v.size(); k++) if (p.controls[k].isSwitch()) { v[k] = double(rest%p.controls[k].positions.size()); rest /= p.controls[k].positions.size(); }
            all.push_back(std::make_unique<pedal::Circuit>(p, v, rate));
        }
        now = all[which()].get(); length = (int)(.02*rate); glide = 1-std::exp(-STEP/(.02*rate));
    }
    int latency() const { return all[0]->latency(); }
    void jump(const std::atomic<double>* target) { for (size_t k = 0; k < pedal.controls.size(); k++) at[k] = target[k]; now = all[which()].get(); wake(); }   // no gliding: nothing is playing
    void wake() { fade = 0; tune(*now); try { now->rest(true); } catch (...) {} }

    // n is at most STEP. target: where the knobs should be, or null to leave them.
    void run(const double* in, double* out, int n, const std::atomic<double>* target) {
        if (target) {
            bool moved = false, flipped = false;
            for (size_t k = 0; k < pedal.controls.size(); k++) {
                const double t = target[k].load(std::memory_order_relaxed); if (at[k] == t) continue;
                if (pedal.controls[k].isSwitch()) { if (!fade) { at[k] = t; flipped = true; } continue; }
                at[k] += (t-at[k])*glide; if (std::abs(t-at[k]) < 1e-4) at[k] = t;
                now->turn((int)k, at[k]); moved = true;
            }
            if (moved) now->fold();
            if (flipped) { pedal::Circuit* next = all[which()].get(); if (next != now) { old = now; now = next; wake(); fade = length; } }
        }
        for (int k = 0; k < n; k++) out[k] = now->sample(in[k]);
        if (fade) for (int k = 0; k < n && fade; k++, fade--) { const double w = double(fade)/length; out[k] += w*(old->sample(in[k])-out[k]); }
    }

private:
    vector<std::unique_ptr<pedal::Circuit>> all; pedal::Circuit *now, *old = nullptr; double at[SLOTS] = {}, glide; int fade = 0, length;
    size_t which() const { size_t s = 0, m = 1; for (size_t k = 0; k < pedal.controls.size(); k++) if (pedal.controls[k].isSwitch()) { s += m*position(pedal.controls[k], at[k]); m *= pedal.controls[k].positions.size(); } return s; }
    void tune(pedal::Circuit& c) { for (size_t k = 0; k < pedal.controls.size(); k++) if (!pedal.controls[k].isSwitch()) c.turn((int)k, at[k]); c.fold(); }
};

// --- The folder -----------------------------------------------------------------------------------
struct Found { string name; fs::path file; string problem; };              // problem: why the file cannot be played

inline string utf8(const fs::path& p) { const auto s = p.u8string(); return string(s.begin(), s.end()); }

// "pedals" beside the plugin or one level up; or the folder written in "Pedal Box folder.txt" beside the plugin.
inline fs::path folder(const fs::path& plugin) {
    std::error_code e; const fs::path here = plugin.parent_path();
    if (std::ifstream f(here/"Pedal Box folder.txt"); f) { string l; std::getline(f, l); while (!l.empty() && isspace((unsigned char)l.back())) l.pop_back(); const fs::path p(std::u8string(l.begin(), l.end())); if (fs::is_directory(p, e)) return p; }
    for (const fs::path& p : {here/"pedals", here.parent_path()/"pedals"}) if (fs::is_directory(p, e)) return p;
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
    for (fs::directory_iterator i(dir, e), end; !e && i != end; i.increment(e)) {
        const fs::path f = fileIn(i->path()); if (f.empty()) continue;
        try { r.push_back({pedal::parse(pedal::load(f)).name, f, ""}); } catch (const std::exception& q) { r.push_back({utf8(i->path().filename()), f, q.what()}); }
    }
    std::sort(r.begin(), r.end(), [](const Found& a, const Found& b) { return pedal::low(a.name) < pedal::low(b.name); }); return r;
}
}
