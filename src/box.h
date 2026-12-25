// A pedal ready to play in a plugin: knobs that glide, switches that fade over, and the folder the pedals are read from.
#pragma once
#include "engine.h"
#include <atomic>
#include <memory>

namespace box {
namespace fs = std::filesystem;
using std::string; using std::vector;
constexpr int SLOTS = 32, COMBOS = 128, STEP = 16;                         // knobs and switches per pedal; different circuits behind the switches; samples between knob moves
constexpr int KNOBS = SLOTS+2;                                             // with the guitar's own volume and tone, which come after the pedal's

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
// A pedal with more than COMBOS of them, such as one with a row of DIP switches, has a rig for one combination at a time: when fits() says no, another() makes the next.
// In stereo a circuit has two sides that share the knobs and whatever swings by itself. twice: they work at double the internal rate.
class Rig {
public:
    // front: the guitar, number `pickup` of the list; or one that is measured live, the one with this serial number.
    Rig(const pedal::Pedal& p, const vector<double>& x, double sampleRate, bool two, bool twice, int pickup, const pedal::Pickup& front, uint32_t serial = 0) : pedal(p), front(front), hz(sampleRate), sides(1+two), twice(twice), pickup(pickup), serial(serial) {
        if (p.controls.size() > SLOTS) throw pedal::Error("too many knobs and switches (limit "+std::to_string(SLOTS)+")");
        constexpr size_t MANY = 65536; size_t n = 1; for (auto& c : p.controls) if (c.isSwitch()) n = std::min(n*c.positions.size(), MANY+1);
        std::map<string, size_t> known; vector<vector<double>> kinds; one = n > MANY;
        for (size_t k = 0; k < p.controls.size(); k++) { at[k] = x[k]; if (p.controls[k].isSwitch()) seat[k] = position(p.controls[k], x[k]); }
        for (size_t s = 0; s < n && !one; s++) {
            vector<double> v(at, at+p.controls.size()); size_t rest = s;
            for (size_t k = 0; k < v.size(); k++) if (p.controls[k].isSwitch()) { v[k] = double(rest%p.controls[k].positions.size()); rest /= p.controls[k].positions.size(); }
            const auto [i, fresh] = known.try_emplace(wiring(v), kinds.size()); circuit.push_back(i->second); if (fresh) kinds.push_back(v);
            one = kinds.size() > COMBOS;
        }
        at[SLOTS] = front.volume; at[SLOTS+1] = front.tone;
        if (one) { vector<double> v(at, at+p.controls.size()); for (size_t k = 0; k < v.size(); k++) if (p.controls[k].isSwitch()) v[k] = seat[k]; kinds = {v}; }
        for (const auto& v : kinds) all.push_back(std::make_unique<pedal::Circuit>(p, v, hz, sides, front, twice));
        now = chosen(); length = (int)(.02*hz); glide = 1-std::exp(-STEP/(.02*hz));
    }
    static int64_t form(bool two, bool twice, int pickup, uint32_t serial) { return two+2*twice+4*(serial && pickup ? PICKUPS+int64_t(serial) : pickup); }
    int64_t form() const { return form(sides > 1, twice, pickup, serial); } uint32_t live() const { return serial; }   // form: what the settings beside the knobs made of it
    bool stereo() const { return sides > 1; } double rate() const { return hz; } double volts() const { return pedal.volts; } double voltsOut() const { return pedal.voltsOut; } int latency() const { return all[0]->latency(); }
    bool fits(const double* target) const { if (one) for (size_t k = 0; k < pedal.controls.size(); k++) if (pedal.controls[k].isSwitch() && position(pedal.controls[k], target[k]) != seat[k]) return false; return true; }
    std::unique_ptr<Rig> another(const double* target) const { return with(target, front, serial); }
    std::unique_ptr<Rig> listed(const double* target) const { return with(target, GUITARS[pickup].parts, 0); }   // the same, but with the guitar from the list instead of the measured one
    void jump(const double* target) { std::copy(target, target+KNOBS, at); now = chosen(); wake(); }   // no gliding: nothing is playing
    void wake() { fade = 0; tune(*now); try { now->rest(true); } catch (...) {} }

    // n is at most STEP. target: where the KNOBS should be, or null to leave them. In mono the pedal hears the left channel and plays on both, or its two outputs left and right.
    void run(const double (*in)[STEP], double (*out)[STEP], int n, const double* target) {
        if (target) {
            bool moved = false, flipped = false;
            auto slide = [&](size_t k, int knob) { const double t = target[k]; if (at[k] == t) return; at[k] += (t-at[k])*glide; if (std::abs(t-at[k]) < 1e-4) at[k] = t; now->turn(knob, at[k]); moved = true; };
            for (size_t k = 0; k < pedal.controls.size(); k++) if (!pedal.controls[k].isSwitch()) slide(k, (int)k); else if (at[k] != target[k] && !fade) { at[k] = target[k]; flipped = true; }
            if (pickup) for (int g = 0; g < 2; g++) slide(SLOTS+g, (int)pedal.controls.size()+g);
            if (moved) now->fold();
            if (flipped) { pedal::Circuit* next = chosen(); if (next != now) { old = now; now = next; wake(); fade = length; } else if (!one) tune(*now); }
        }
        const int many = now->channels(); for (int k = 0; k < n; k++) {
            const double u[2] = {in[0][k], in[1][k]}; double y[2], z[2]; now->sample(u, y);
            if (fade) { const double w = double(fade--)/length; old->sample(u, z); for (int s = 0; s < many; s++) y[s] += w*(z[s]-y[s]); }
            out[0][k] = y[0]; out[1][k] = y[many-1];
        }
    }

private:
    pedal::Pedal pedal; pedal::Pickup front; double hz; int sides; bool twice; int pickup; uint32_t serial; vector<std::unique_ptr<pedal::Circuit>> all; vector<size_t> circuit; pedal::Circuit *now, *old = nullptr; double at[KNOBS] = {}, glide; int fade = 0, length, seat[SLOTS] = {}; bool one = false;   // one: a single circuit, for the switch positions in seat
    pedal::Circuit* chosen() const { if (one) return all[0].get(); size_t s = 0, m = 1; for (size_t k = 0; k < pedal.controls.size(); k++) if (pedal.controls[k].isSwitch()) { s += m*position(pedal.controls[k], at[k]); m *= pedal.controls[k].positions.size(); } return all[circuit[s]].get(); }
    std::unique_ptr<Rig> with(const double* target, pedal::Pickup guitar, uint32_t number) const { guitar.volume = target[SLOTS]; guitar.tone = target[SLOTS+1]; return std::make_unique<Rig>(pedal, vector<double>(target, target+pedal.controls.size()), hz, sides > 1, twice, pickup, guitar, number); }
    string wiring(const vector<double>& v) const {                         // what the switches connect: the parts in use, the closed contacts, and the position where a part turns with a switch, but for a counter, which follows it while it runs
        auto on = [&](const string& c, const vector<int>& at) { return std::find(at.begin(), at.end(), (int)v[pedal.control(c)]) != at.end(); };
        string r; for (const pedal::Part& q : pedal.parts) {
            const bool in = (q.onlyControl.empty() || on(q.onlyControl, q.only)) && (q.kind != 'S' || on(q.control, q.at)); r += in ? '1' : '0';
            if (in && !strchr("SN", q.kind) && !q.control.empty()) if (const int c = pedal.control(q.control); pedal.controls[c].isSwitch()) r += char('A'+(int)v[c]);
        }
        return r;
    }
    void tune(pedal::Circuit& c) { for (size_t k = 0; k < pedal.controls.size(); k++) c.turn((int)k, !pedal.controls[k].isSwitch() ? at[k] : one ? seat[k] : position(pedal.controls[k], at[k])); if (pickup) for (int g = 0; g < 2; g++) c.turn((int)pedal.controls.size()+g, at[SLOTS+g]); c.fold(); }
};

// --- The folder -----------------------------------------------------------------------------------
// A folder in it is a pedal, or a category with pedals of its own.
struct Found { string name; fs::path file; string problem, group; };       // problem: why the file cannot be played; group: the category's name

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
