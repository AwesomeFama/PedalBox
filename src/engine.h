// Reads a pedal file and plays audio through its circuit. No plugin code in here: render.cpp and plugin.cpp both use it.
//
// Every linear part is folded into small matrices once per knob setting (nodal DK method, trapezoidal rule). What is left per
// sample is one voltage per semiconductor junction, solved with Newton's method. The device equations are ngspice's own.
#pragma once
#include "vec.h"
#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace pedal {
using std::string; using std::vector;
constexpr double VT = 8.617333262e-5*300.15, GMIN = 1e-12;
constexpr int MAXP = 32, MAXX = 64, MAXF = 48, MAXITER = 30, TAPS = 32;   // junctions; capacitors and coils; delay lines and oscillators
constexpr double TOL = 1e-3;                                               // Newton stops below 1 mV at a junction (more where volts matter less); the error left is far smaller
struct Error : std::runtime_error { using std::runtime_error::runtime_error; };

// --- The pedal file -------------------------------------------------------------------------------
inline string low(string s) { for (char& c : s) c = (char)tolower((unsigned char)c); return s; }

inline double number(const string& s) {
    size_t n = 0; double v; try { v = std::stod(s, &n); } catch (...) { throw Error("not a number: "+s); }
    const string u = low(s.substr(n)); if (u.empty()) return v;
    if (u.rfind("meg", 0) == 0) return v*1e6;
    switch (u[0]) { case 'f': return v*1e-15; case 'p': return v*1e-12; case 'n': return v*1e-9; case 'u': return v*1e-6; case 'm': return v*1e-3; case 'k': return v*1e3; case 'g': return v*1e9; case 't': return v*1e12; }
    if (u[0] == 'v' || u[0] == 'a' || u[0] == 'h') return v;
    throw Error("unknown unit: "+s);
}

struct Control { string name; double x = 0, y = 0, start = .5; vector<string> positions; bool placed = true; bool isSwitch() const { return !positions.empty(); } };
struct Part { char kind; string name; vector<string> nodes; double value = 0; string model, control, by; vector<double> range, wave; vector<string> coils; char taper = 'B'; double width = 1; vector<int> at; string onlyControl; vector<int> only; };   // model: also the .subckt of an X and the voltage source an F listens to; width: W/L of a MOSFET
                                                                           // coils: what a K couples; by: the voltage source whose current sets a delay; range: shortest and longest delay, lowest and highest frequency; wave: see Wave
struct Block { vector<string> ports; vector<Part> parts; };                // a .subckt
struct Model { string type; std::map<string, double> p; double get(const char* k, double d) const { auto i = p.find(k); return i == p.end() ? d : i->second; } };

struct Pedal {
    string name = "Pedal", version = "1", about, face, in, out, text; double faceW = 56, faceH = 111, volts = 5, voltsOut = 5, ledX = 0, ledY = 0, footX = 0, footY = -45.1; bool led = false;
    vector<Control> controls; vector<Part> parts; const Part* coil(const string& name) const { for (const Part& q : parts) if (q.kind == 'L' && low(q.name) == name) return &q; return nullptr; } std::map<string, Model> models;
    int control(const string& n) const { for (size_t i = 0; i < controls.size(); i++) if (low(controls[i].name) == low(n)) return (int)i; throw Error("no knob or switch called "+n); }
};

inline vector<string> words(const string& line) {
    vector<string> w; string s; bool quoted = false, open = false;
    for (char c : line) {
        if (c == '"') { quoted = !quoted; open = true; continue; }
        if (!quoted && c == ';') break;
        if (!quoted && (isspace((unsigned char)c) || c == '(' || c == ')' || c == ',')) { if (open || !s.empty()) w.push_back(s); s.clear(); open = false; continue; }
        s += c;
    }
    if (quoted) throw Error("missing \"");
    if (open || !s.empty()) w.push_back(s);
    return w;
}

// Puts the parts of a .subckt in the place of every X line. Inner nodes and names get the X's name in front.
inline void unpack(const vector<Part>& from, const std::map<string, Block>& blocks, const string& prefix, const std::map<string, string>& ports, const Part* x, int depth, vector<Part>& to) {
    if (depth > 8) throw Error(x->name+": subcircuits inside each other without end");
    for (Part q : from) {
        if (x) {
            for (string& n : q.nodes) { const string k = low(n); const auto i = ports.find(k); n = i != ports.end() ? i->second : k == "0" || k == "gnd" ? "0" : prefix+n; }
            q.name = prefix+q.name; if (q.kind == 'F') q.model = low(prefix)+q.model; if (!q.by.empty()) q.by = low(prefix)+q.by; for (string& n : q.coils) n = low(prefix)+n;
            if (!x->onlyControl.empty()) { q.onlyControl = x->onlyControl; q.only = x->only; }
        }
        if (q.kind != 'X') { if (to.size() >= 2000) throw Error("too many parts"); to.push_back(q); continue; }
        const auto b = blocks.find(q.model); if (b == blocks.end()) throw Error(q.name+": no .subckt "+q.model);
        if (b->second.ports.size() != q.nodes.size()) throw Error(q.name+": "+q.model+" has "+std::to_string(b->second.ports.size())+" connections");
        std::map<string, string> inside; for (size_t k = 0; k < q.nodes.size(); k++) inside[b->second.ports[k]] = q.nodes[k];
        unpack(b->second.parts, blocks, q.name+".", inside, &q, depth+1, to);
    }
}

// Between ".spice file" and ".endspice" the text is a robine-spice netlist: its own title line, P and .input lines, the rest is SPICE as everywhere.
inline Pedal parse(const string& text) {
    Pedal p; p.text = text; string onlyC, file, input, title, block; vector<int> only; vector<Part> parts; std::map<string, Block> blocks; std::map<string, std::pair<string, bool>> renamed; std::map<string, string> chips; vector<string> output; size_t at = 0; int row = 0, outer = 0; bool spice = false, ended = false, named = false;
    auto place = [&](const string& control, const vector<string>& w, size_t from) {   // switch positions by name
        const Control& c = p.controls[p.control(control)]; vector<int> r;
        for (size_t k = from; k < w.size(); k++) { size_t i = 0; while (i < c.positions.size() && low(c.positions[i]) != low(w[k])) i++; if (i == c.positions.size()) throw Error(control+" has no position "+w[k]); r.push_back((int)i); }
        if (r.empty()) throw Error("which position of "+control+"?");
        return r;
    };
    auto fresh = [&](const Control& c) {                                   // a .knob or .switch line takes over from the knob a netlist asked for
        for (size_t k = 0; k < p.controls.size(); k++) if (low(p.controls[k].name) == low(c.name)) { if (p.controls[k].placed) throw Error("there are two "+c.name); Control n = c; if (std::isnan(n.start)) n.start = p.controls[k].start; p.controls.erase(p.controls.begin()+k); p.controls.push_back(n); return; }
        p.controls.push_back(c);
    };
    auto wants = [&](Part& q, double start) {                              // a netlist asks for a knob
        if (auto n = renamed.find(low(q.control)); n != renamed.end()) { q.control = n->second.first; n->second.second = true; }
        size_t c = 0; while (c < p.controls.size() && low(p.controls[c].name) != low(q.control)) c++;
        if (c == p.controls.size()) p.controls.push_back({q.control, 0, 0, start, {}, false}); else if (std::isnan(p.controls[c].start)) p.controls[c].start = start;
    };
    while (at < text.size()) {
        auto next = [&] { size_t e = text.find('\n', at); if (e == string::npos) e = text.size(); string l = text.substr(at, e-at); at = e+1; if (!l.empty() && l.back() == '\r') l.pop_back(); return l; };
        string line = next(); const int here = ++row;
        while (spice && here > 1 && at < text.size() && text[at] == '+') { line += ' '+next().substr(1); row++; }
        try {
            if (spice && here == 1 && line.rfind(".endspice", 0) != 0) { title = line; continue; }
            const vector<string> w = (line.empty() || line[0] == '*') ? vector<string>() : words(line);
            if (w.empty()) continue;
            auto need = [&](size_t n) { if (w.size() < n) throw Error("too short"); };
            const string k = low(w[0]);
            if (k == ".endspice") { spice = ended = false; file.clear(); row = outer; continue; }
            if (ended) continue;
            if (k[0] == '.') {
                if (k == ".model") {
                    need(3); Model m; m.type = low(w[2]);
                    for (size_t i = 3; i < w.size(); i++) { const size_t q = w[i].find('='); if (q == string::npos) throw Error("write NAME=value: "+w[i]); m.p[low(w[i].substr(0, q))] = number(w[i].substr(q+1)); }
                    p.models[low(w[1])] = m;
                }
                else if (k == ".subckt") { need(3); if (!block.empty()) throw Error("a .subckt inside another"); block = low(w[1]); Block b; for (size_t i = 2; i < w.size(); i++) b.ports.push_back(low(w[i])); blocks[block] = b; }
                else if (k == ".ends") block.clear();
                else if (k == ".end") { if (!spice) break; ended = true; }
                else if (spice && k == ".input") { need(2); input = low(w[1]); }
                else if (spice && k == ".output") { need(2); output.assign(w.begin()+1, w.end()); }
                else if (spice) throw Error("unknown line "+w[0]);
                else if (k == ".spice") { need(2); spice = true; file = w[1]; outer = row; row = 0; }
                else if (k == ".circuit") throw Error("the file "+(w.size() > 1 ? w[1] : string())+" has not been read in");
                else if (k == ".pedal") { need(2); p.name = w[1]; named = true; }
                else if (k == ".version") { need(2); p.version = w[1]; }
                else if (k == ".about") { need(2); p.about = w[1]; }
                else if (k == ".face") { need(4); p.face = w[1]; p.faceW = number(w[2]); p.faceH = number(w[3]); }
                else if (k == ".size") { need(3); p.faceW = number(w[1]); p.faceH = number(w[2]); }
                else if (k == ".volts") { need(2); p.volts = number(w[1]); p.voltsOut = w.size() > 2 ? number(w[2]) : p.volts; if (p.volts <= 0 || p.voltsOut <= 0) throw Error("value must be above zero"); }
                else if (k == ".in") { need(2); p.in = w[1]; }
                else if (k == ".out") { need(2); p.out = w[1]; }
                else if (k == ".led") { need(3); p.led = true; p.ledX = number(w[1]); p.ledY = number(w[2]); }
                else if (k == ".foot") { need(3); p.footX = number(w[1]); p.footY = number(w[2]); }
                else if (k == ".chip") { need(3); chips[low(w[1])] = low(w[2]); }  // .chip ATime MN3005: the ideal delay line of a netlist becomes this .model
                else if (k == ".rename") { need(3); renamed[low(w[1])] = {w[2], false}; }   // .rename R13 Volume: a netlist's own name for a knob, and a better one
                else if (k == ".knob") { need(4); fresh({w[1], number(w[2]), number(w[3]), w.size() > 4 ? std::clamp(number(w[4]), 0., 1.) : NAN, {}}); }
                else if (k == ".switch") {                                 // .switch Mode x y start-position "Mk I" "Mk II" ...
                    need(7); fresh({w[1], number(w[2]), number(w[3]), 0, vector<string>(w.begin()+5, w.end())}); p.controls.back().start = place(w[1], {w[4]}, 0)[0];
                }
                else if (k == ".only") { need(3); onlyC = w[1]; only = place(w[1], w, 2); }
                else if (k == ".always") { onlyC.clear(); only.clear(); }
                else throw Error("unknown line "+w[0]);
                continue;
            }
            Part q; q.kind = (char)toupper(w[0][0]); q.name = w[0]; q.onlyControl = onlyC; q.only = only;
            auto options = [&](size_t from, auto&& each) { for (size_t i = from; i < w.size(); i++) { const size_t e = w[i].find('='); if (e == string::npos) throw Error("write NAME=value: "+w[i]); if (const string key = low(w[i].substr(0, e)); !each(key, w[i].substr(e+1))) throw Error("unknown "+key); } };
            if (const size_t f = w.size() > 4 && low(w[3]) == "dc" ? 5 : 3; q.kind == 'V' && w.size() > f && (low(w[f]) == "sin" || low(w[f]) == "pulse")) {   // V1 a b SIN(offset peak hertz 0 0 degrees), V1 a b PULSE(low high 0 rise fall width period), both with min=hertz max=hertz pos=.5 gang=Speed
                vector<double> x; size_t i = f+1; while (i < w.size() && w[i].find('=') == string::npos) x.push_back(number(w[i++])); double hertz, pos = NAN; string gang;
                q.nodes = {w[1], w[2]}; auto bad = [&](bool b, const char* why) { if (b) throw Error(why); };
                if (low(w[f]) == "sin") { bad(x.size() < 3 || x.size() > 6, "write SIN(offset peak hertz)"); x.resize(6); bad(x[3] != 0 || x[4] != 0, "a sine that starts late or dies away is not possible"); q.wave = {0, x[0], x[1], x[5]/360}; hertz = x[2]; }
                else { bad(x.size() != 7, "write PULSE(low high 0 rise fall width period)"); bad(x[2] != 0, "a pulse that starts late is not possible"); bad(x[6] <= 0 || x[3] < 0 || x[4] < 0 || x[5] < 0 || x[3]+x[4]+x[5] > x[6]*(1+1e-9), "rise, width and fall must fit into the period"); q.wave = {1, x[0], x[1], x[3]/x[6], x[5]/x[6], x[4]/x[6]}; hertz = 1/x[6]; }
                bad(!(hertz > 0), "the frequency must be above zero"); q.range = {hertz, hertz};
                options(i, [&](const string& key, const string& v) { if (key == "min") q.range[0] = number(v); else if (key == "max") q.range[1] = number(v); else if (key == "gang") gang = v; else if (key == "pos") pos = std::clamp(number(v), 0., 1.); else return false; return true; });
                if (q.range[0] != q.range[1]) { bad(!(q.range[0] > 0 && q.range[0] < q.range[1]), "min must be above zero and below max"); q.control = !gang.empty() ? gang : w[0].size() > 1 ? w[0].substr(1) : "Speed"; wants(q, std::isnan(pos) ? std::clamp(std::log(hertz/q.range[0])/std::log(q.range[1]/q.range[0]), 0., 1.) : pos); } else bad(!gang.empty(), "gang= needs min= and max=");
            }
            else if (q.kind == 'A') {                                      // A1 out+ out- in+ in- [chip] delay=.3, or min=30m max=.6 pos=.5 gang=Time sweep=node, or by=V1: a chip whose delay follows a current
                need(6); size_t i = 5; q.nodes = {w[1], w[2], w[3], w[4]}; double fixed = 0, lo = 0, hi = 0, pos = .5; string gang, sweep; if (w[5].find('=') == string::npos) q.model = low(w[i++]);
                options(i, [&](const string& key, const string& v) { if (key == "delay") fixed = number(v); else if (key == "min") lo = number(v); else if (key == "max") hi = number(v); else if (key == "pos") pos = std::clamp(number(v), 0., 1.); else if (key == "gang") gang = v; else if (key == "sweep") sweep = v; else if (key == "by") q.by = low(v); else return false; return true; });
                if (!q.by.empty()) { if (fixed != 0 || lo != 0 || hi != 0 || !gang.empty() || !sweep.empty()) throw Error("by= stands alone"); }
                else if (fixed != 0) { if (fixed < 0 || lo != 0 || hi != 0 || !gang.empty() || !sweep.empty()) throw Error("write delay=seconds, or min= and max="); q.range = {fixed, fixed}; }
                else { if (!(lo > 0 && lo < hi)) throw Error("write delay=seconds, or min= and max="); q.range = {lo, hi}; q.control = !gang.empty() ? gang : w[0].size() > 1 ? w[0].substr(1) : "Time"; wants(q, pos); if (!sweep.empty()) q.nodes.push_back(sweep); }
                if (!q.range.empty() && q.range[1] > 10) throw Error("a delay of more than ten seconds");
            }
            else if (q.kind == 'O') { need(6); q.nodes = {w[1], w[2], w[3], w[4]}; q.model = low(w[5]); }   // O1 anode cathode cell cell model: a light-emitting diode and a photocell
            else if (strchr("RCLVI", q.kind)) {
                if (w.size() != 3 || q.kind != 'V') need(4); if (w.size() > 4 && (low(w[3]) != "dc" || w.size() > 5)) throw Error("only a fixed value is possible");
                q.nodes = {w[1], w[2]}; q.value = w.size() == 3 ? 0 : number(w.back()); if (q.kind != 'V' && q.kind != 'I' && q.value <= 0) throw Error("value must be above zero");
            }
            else if (q.kind == 'D') { need(4); q.nodes = {w[1], w[2]}; q.model = low(w[3]); }
            else if (strchr("QJT", q.kind)) { need(5); q.nodes = {w[1], w[2], w[3]}; q.model = low(w[4]); }
            else if (q.kind == 'U') { need(5); q.nodes.assign(w.begin()+1, w.end()-1); q.model = low(w.back()); }   // U1 plate grid cathode model, U1 plate grid screen cathode model
            else if (q.kind == 'M') {                                      // M1 drain gate source bulk model W=1 L=1
                need(6); q.nodes.assign(w.begin()+1, w.begin()+5); q.model = low(w[5]);
                for (size_t i = 6; i < w.size(); i++) { const string key = low(w[i].substr(0, 2)); if (key != "w=" && key != "l=") throw Error("unknown "+w[i]); const double x = number(w[i].substr(2)); if (x <= 0) throw Error("value must be above zero"); if (key == "w=") q.width *= x/1e-4; else q.width *= 1e-4/x; }
            }
            else if (q.kind == 'K') {                                      // K1 L1 L2 .999 couples coils; K1 L1 L2 .999 model puts them, or a single one, on a core that saturates
                size_t i = 1; while (i < w.size() && tolower((unsigned char)w[i][0]) == 'l') q.coils.push_back(low(w[i++])); if (q.coils.empty() || i == w.size() || w.size() > i+2) throw Error("write K1 L1 L2 coupling, or K1 L1 L2 coupling model");
                q.value = number(w[i]); if (i+1 < w.size()) q.model = low(w[i+1]); if (q.model.empty() && q.coils.size() < 2) throw Error("one coil alone needs the .model of a core");
                if (q.value == 0 || std::abs(q.value) > 1) throw Error("a coupling lies between 0 and 1"); if (q.value < 0 && q.coils.size() != 2) throw Error("swap the two nodes of a coil to turn it round");
                for (size_t a = 0; a < q.coils.size(); a++) for (size_t b = 0; b < a; b++) if (q.coils[a] == q.coils[b]) throw Error(q.coils[a]+" is there twice");
            }
            else if (strchr("EG", q.kind)) { need(6); q.nodes = {w[1], w[2], w[3], w[4]}; q.value = number(w[5]); }   // E1 out+ out- in+ in- gain, G1 the same with siemens
            else if (q.kind == 'F') { need(5); q.nodes = {w[1], w[2]}; q.model = low(w[3]); q.value = number(w[4]); }   // F1 a b V1 gain: gain times the current through V1
            else if (q.kind == 'X') { need(3); q.nodes.assign(w.begin()+1, w.end()-1); q.model = low(w.back()); }
            else if (q.kind == 'P' && spice) {                             // PGain high wiper low 100k taper=log pos=.5 gang=Gain
                need(5); q.nodes = {w[3], w[2], w[1]}; q.value = number(w[4]); q.control = w[0].substr(1); double start = .5;
                for (size_t i = 5; i < w.size(); i++) {
                    const size_t e = w[i].find('='); if (e == string::npos) throw Error("write NAME=value: "+w[i]); const string key = low(w[i].substr(0, e)), v = w[i].substr(e+1), l = low(v);
                    if (key == "gang") q.control = v; else if (key == "pos") start = std::clamp(number(v), 0., 1.);
                    else if (key != "taper") throw Error("unknown "+key); else if (l == "log" || l == "audio" || l == "a") q.taper = 'L'; else if (l == "antilog" || l == "revlog" || l == "c") q.taper = 'M'; else if (l != "lin" && l != "linear" && l != "b") throw Error("unknown taper "+v);
                }
                if (q.control.empty()) q.control = "Knob"; if (q.value <= 0) throw Error("value must be above zero"); wants(q, start);
            }
            else if (q.kind == 'P') {                                      // P2 low wiper high 100k A Level
                need(7); q.nodes = {w[1], w[2], w[3]}; q.value = number(w[4]); q.taper = (char)toupper(w[5][0]); q.control = w[6]; p.control(w[6]);
                if (!strchr("ABC", q.taper)) throw Error("taper is A, B or C");
            }
            else if (q.kind == 'S' && !spice) { need(5); q.nodes = {w[1], w[2]}; q.control = w[3]; q.at = place(w[3], w, 4); }   // closed in the named positions
            else throw Error("unknown part "+w[0]);
            (block.empty() ? parts : blocks[block].parts).push_back(q);
        } catch (const std::exception& x) { throw Error((file.empty() || here == 0 ? "" : file+" ")+"line "+std::to_string(here)+": "+x.what()); }
    }
    if (!title.empty() && !named) { p.name = title; if (const size_t e = low(title).rfind(".schx"); e != string::npos) p.name.resize(e); }
    if (!input.empty()) {                                                  // the source a netlist calls its input becomes the plugin's
        size_t k = 0; while (k < parts.size() && !(parts[k].kind == 'V' && low(parts[k].name) == input)) k++; if (k == parts.size()) throw Error(".input: no voltage source "+input);
        Part& v = parts[k]; const string b = low(v.nodes[1]); if (b == "0" || b == "gnd") { p.in = v.nodes[0]; parts.erase(parts.begin()+k); } else { v.kind = 'E'; v.value = 1; v.nodes.push_back(p.in = ".in"); v.nodes.push_back("0"); }
    }
    if (output.size() > 1) { Part e; e.kind = 'E'; e.name = "E.out"; e.value = 1; e.nodes = {p.out = ".out", "0", output[0], output[1]}; parts.push_back(e); } else if (!output.empty()) p.out = output[0];
    unpack(parts, blocks, "", {}, nullptr, 0, p.parts);
    if (p.in.empty() || p.out.empty()) throw Error(".in and .out are missing");
    for (const auto& [name, chip] : chips) { bool any = false; for (Part& q : p.parts) if (q.kind == 'A' && low(q.name) == name) { q.model = chip; any = true; } if (!any) throw Error("no delay line called "+name); }
    for (const Part& q : p.parts) if (strchr("DQJTUMO", q.kind) || (strchr("AK", q.kind) && !q.model.empty())) {
        auto m = p.models.find(q.model); if (m == p.models.end()) throw Error(q.name+": no .model "+q.model);
        const string& t = m->second.type; const bool ok = q.kind == 'D' ? t == "d" : q.kind == 'Q' ? t == "npn" || t == "pnp" : q.kind == 'J' ? t == "njf" || t == "pjf" : q.kind == 'M' ? t == "nmos" || t == "pmos" : q.kind == 'O' ? t == "opto" : q.kind == 'K' ? t == "core" : q.kind == 'A' ? t == "bbd" || t == "echo" : t == "triode" || t == "dztriode" || t == "cltriode" || (t == "pentode" && q.kind == 'U');
        if (!ok) throw Error(q.name+": wrong kind of .model "+q.model);
        if (q.kind == 'A' && (t == "echo") != !q.by.empty()) throw Error(q.name+": by= goes with a .model of the kind echo");
        if (q.kind == 'M' && m->second.get("level", 1) != 1) throw Error(q.name+": only LEVEL=1 is possible");
        if (q.kind == 'U' && q.nodes.size() != (t == "pentode" ? 4u : 3u)) throw Error(q.name+(t == "pentode" ? ": write plate grid screen cathode" : ": write plate grid cathode"));
    }
    for (const Part& q : p.parts) for (const string& c : q.coils) if (!p.coil(c)) throw Error(q.name+": no coil called "+c);
    for (const Part& q : p.parts) if (q.kind == 'A' && q.model.empty() && !q.by.empty()) throw Error(q.name+": by= needs a chip");
    for (const auto& [from, to] : renamed) if (!to.second) throw Error("no circuit after .rename "+from+" has a knob of that name");
    int loose = 0, k = 0; double y = p.faceH/2-17; for (Control& c : p.controls) { if (std::isnan(c.start)) c.start = .5; if (c.placed) y = std::min(y, c.y-19); else loose++; }
    const int wide = loose == 1 ? 1 : loose <= 4 ? 2 : loose <= 9 ? 3 : 4;  // knobs without a .knob line stand in rows
    for (Control& c : p.controls) if (!c.placed) { const int in = std::min(wide, loose-k/wide*wide); c.x = (k%wide-(in-1)/2.)*(p.faceW-4)/wide; c.y = y-k/wide*19; k++; }
    return p;
}

inline string read(const std::filesystem::path& p) { std::ifstream f(p, std::ios::binary); if (!f) { const auto s = p.filename().u8string(); throw Error("cannot open "+string(s.begin(), s.end())); } string s(std::istreambuf_iterator<char>(f), {}); return s.rfind("\xEF\xBB\xBF", 0) == 0 ? s.substr(3) : s; }

// The text of a pedal with the netlists it names put in their places, so that a saved project holds everything. A netlist alone is a pedal too.
inline string load(const std::filesystem::path& p) {
    auto netlist = [&](const string& name) { string s = read(p.parent_path()/std::filesystem::path(std::u8string(name.begin(), name.end()))); if (s.empty() || s.back() != '\n') s += '\n'; return ".spice \""+name+"\"\n"+s+".endspice\n"; };
    if (p.extension() != ".txt") { const auto n = p.filename().u8string(); return netlist(string(n.begin(), n.end())); }
    const string s = read(p); string r;
    for (size_t at = 0; at < s.size();) {
        size_t e = s.find('\n', at); if (e == string::npos) e = s.size(); const string line = s.substr(at, e-at); at = e+1;
        if (low(line.substr(0, 9)) != ".circuit ") { r += line; if (e < s.size()) r += '\n'; continue; }
        const vector<string> w = words(line[line.size()-1] == '\r' ? line.substr(0, line.size()-1) : line); if (w.size() != 2 || w[1].empty() || w[1].find_first_of("/\\:") != string::npos) throw Error("write .circuit \"file.cir\", a file in the same folder");
        r += netlist(w[1]);
    }
    return r;
}

// Share of the track below the wiper. A and C: 12 % at noon, exponential. L and M: robine-spice's log and antilog, two straight lines that meet at 10 %.
inline double taper(char t, double x) {
    x = std::clamp(x, 0., 1.); if (t == 'B') return x; if (t == 'M') return 1-taper('L', 1-x); if (t == 'L') return x < .5 ? .2*x : 1.8*x-.8;
    const double a = std::pow((1-.12)/.12, 2); auto f = [&](double z) { return (std::pow(a, z)-1)/(a-1); };
    return t == 'A' ? f(x) : 1-f(1-x);
}

// --- Devices --------------------------------------------------------------------------------------
struct Junction {                                                          // charge of one pn junction: depletion, SPICE's formula
    double c0 = 0, vj = 1, m = .5, fc = .5, f1 = 0, f2 = 1, f3 = 0;
    void set(double c, double v, double mm, double f) { c0 = c; vj = v; m = mm; fc = f; f1 = vj*(1-std::pow(1-fc, 1-m))/(1-m); f2 = std::pow(1-fc, 1+m); f3 = 1-fc*(1+m); }
    inline void at(double u, double& q, double& c) const {
        if (c0 == 0) { q = c = 0; return; }
        const double e = fc*vj;
        if (u < e) { const double a = 1-u/vj, s = std::exp(-m*std::log(a)); q = vj*c0*(1-a*s)/(1-m); c = c0*s; }
        else { q = c0*(f1+(f3*(u-e)+m/(2*vj)*(u*u-e*e))/f2); c = c0/f2*(f3+m*u/vj); }
    }
};
// Hysteresis of a core: springs with dry friction side by side (Prandtl and Ishlinskii). Each pushes back with its stiffness times how far the flux has come and slips
// at its limit. From a demagnetised core they push back with share*x^p together, x from LOW to the knee at 1. A loop then costs the energy of Steinmetz' power 1+p,
// small loops close, and no course of the signal gets energy out of the core.
struct Friction {
    static constexpr int COUNT = 16; static constexpr double LOW = 1e-3; alignas(32) double stiff[COUNT], limit[COUNT], push[COUNT] = {}; double share, was = 0;
    Friction(double share, double p) : share(share) {
        double x[COUNT+1] = {}, y[COUNT+2] = {}; for (int k = 0; k < COUNT; k++) { x[k+1] = std::pow(LOW, 1-k/(COUNT-1.)); y[k+1] = share*std::pow(x[k+1], p); }
        auto slope = [&](int k) { return k < COUNT ? (y[k+1]-y[k])/(x[k+1]-x[k]) : 0; }; for (int k = 0; k < COUNT; k++) { stiff[k] = slope(k)-slope(k+1); limit[k] = stiff[k]*x[k+1]; }
    }
    double at(double x, double& slope) const {                             // what they add to a straight line that includes their share
        __m256d sum = _mm256_setzero_pd(), hold = sum; const __m256d d = _mm256_set1_pd(x-was), minus = _mm256_set1_pd(-0.);
        for (int k = 0; k < COUNT; k += 4) {
            const __m256d e = _mm256_load_pd(stiff+k), c = _mm256_load_pd(limit+k), f = _mm256_fmadd_pd(e, d, _mm256_load_pd(push+k)), g = _mm256_max_pd(_mm256_xor_pd(c, minus), _mm256_min_pd(c, f));
            sum = _mm256_add_pd(sum, g); hold = _mm256_add_pd(hold, _mm256_and_pd(e, _mm256_cmp_pd(f, g, _CMP_EQ_OQ)));
        }
        alignas(32) double s[4], h[4]; _mm256_store_pd(s, sum); _mm256_store_pd(h, hold); slope = h[0]+h[1]+h[2]+h[3]-share; return s[0]+s[1]+s[2]+s[3]-share*x;
    }
    void follow(double x) { for (int k = 0; k < COUNT; k++) push[k] = std::clamp(push[k]+stiff[k]*(x-was), -limit[k], limit[k]); was = x; }
    void rest() { std::fill(push, push+COUNT, 0.); was = 0; }
};

struct Device {
    // D diode: one port. Q bipolar: base-emitter, base-collector. J JFET: gate-source, gate-drain. M MOSFET: gate-source, source-drain, the way its body diode conducts.
    // T, Z, Y triodes of Koren, Dempwolf-Zoelzer, Child-Langmuir: grid-cathode, plate-cathode. N pentode: grid-cathode, screen-cathode, plate-cathode.
    // O light-emitting diode and photocell: anode-cathode, the cell.
    // C core: its one port listens to the flux, 1 at the knee, and draws the magnetising current beyond the straight line, and that of its hysteresis.
    char kind; int port; int size() const { return kind == 'D' || kind == 'C' ? 1 : kind == 'N' ? 3 : 2; } bool tube() const { return strchr("TZYN", kind) != nullptr; }
    double is = 0, nf = VT, nr = VT, bf = 1, br = 1, ivaf = 0, ivar = 0, ikf = 0, ikr = 0, ise = 0, ne = VT, isc = 0, nc = VT, tf = 0, tr = 0, beta = 0, vto = 0, lambda = 0;
    double mu = 0, ex = 1.5, kg1 = 1, kp = 1, kvb = 1, gg = 0, cg = 1, xg = 1.5, g = 0, c = 1, ig0 = 0, kg2 = 1, rgk = 1, vg = 0, kn = 1;
    double ra = 1, pa = 1, rb = 0, pb = 1, dark = 0; bool held = false;     // a core: pa half its power less one, ra what the air keeps; a cell: g its conductance; held: it stays during a sample and Cell moves it
    Junction ja, jb; const Friction* friction = nullptr;
    double lit(double amps, double& slope) const {                         // conductance after a long time in the light of a steady current
        slope = 0; if (amps <= 0) return dark; const double x = ra*std::pow(amps, -pa), y = rb*std::pow(amps, -pb), c = 1/(x+y); slope = c*c*(pa*x+pb*y)/amps; return dark+c;
    }
};

inline double ex(double u) { return std::exp(std::min(u, 100.)); }   // an LED with a tiny saturation current gets past 60
inline double softplus(double u) { return u > 40 ? u : u < -40 ? std::exp(u) : std::log1p(std::exp(u)); }
inline double sigmoid(double u) { return u > 40 ? 1 : u < -40 ? std::exp(u) : 1/(1+std::exp(-u)); }

inline double raise(double x, double p, double& slope) { if (x <= 0) return slope = 0; const double y = std::pow(x, p); slope = p*y/x; return y; }

// Current into every port, its slopes G = d(i)/d(v) row by row, and the charge on the ports with its slopes H.
inline void device(const Device& d, const double* v, double* i, double* G, double* q, double* H) {
    const int size = d.size(); for (int k = 0; k < size*size; k++) H[k] = 0; for (int k = 1; k < size; k++) q[k] = 0;   // a diode has one port: q[1] belongs to the next device
    if (d.kind == 'C') {                                                   // s^p, and a straight line again where only the air is left
        const double x = v[0]*v[0]; double a = 1; if (const int n = (int)d.pa; n == d.pa) for (int k = 0; k < n; k++) a *= x; else a = std::pow(x, d.pa);
        const double c = 1/(1+d.ra*a); q[0] = 0; i[0] = v[0]*a*c; G[0] = a*(2*d.pa+1+d.ra*a)*c*c;
        if (d.friction) { double s; i[0] += d.friction->at(v[0], s); G[0] += s; }
    } else if (d.kind == 'O') {
        const double e = ex(v[0]/d.nf), a = d.is*(e-1); double s = 0; const double c = d.held ? d.g : d.lit(a, s);
        q[0] = 0; i[0] = a+GMIN*v[0]; G[0] = d.is*e/d.nf+GMIN; G[1] = 0; i[1] = c*v[1]; G[2] = s*G[0]*v[1]; G[3] = c;
    } else if (d.kind == 'Q') {
        const double ef = ex(v[0]/d.nf), er = ex(v[1]/d.nr), f = d.is*(ef-1), r = d.is*(er-1), gf = d.is*ef/d.nf, gr = d.is*er/d.nr;
        const double q1 = 1/(1-v[1]*d.ivaf-v[0]*d.ivar); double qb = q1, da = q1*q1*d.ivar, db = q1*q1*d.ivaf;
        if (d.ikf != 0 || d.ikr != 0) { const double s = std::sqrt(std::max(1+4*(f*d.ikf+r*d.ikr), 1e-12)), h = (1+s)/2; da = da*h+q1*gf*d.ikf/s; db = db*h+q1*gr*d.ikr/s; qb = q1*h; }
        const double t = (f-r)/qb, ta = (gf-t*da)/qb, tb = (-gr-t*db)/qb;
        double be = f/d.bf, gbe = gf/d.bf, bc = r/d.br, gbc = gr/d.br;
        if (d.ise != 0) { const double e = ex(v[0]/d.ne); be += d.ise*(e-1); gbe += d.ise*e/d.ne; }
        if (d.isc != 0) { const double e = ex(v[1]/d.nc); bc += d.isc*(e-1); gbc += d.isc*e/d.nc; }
        i[0] = t+be+GMIN*v[0]; i[1] = -t+bc+GMIN*v[1]; G[0] = ta+gbe+GMIN; G[1] = tb; G[2] = -ta; G[3] = -tb+gbc+GMIN;
        d.ja.at(v[0], q[0], H[0]); d.jb.at(v[1], q[1], H[3]);
        if (d.tf != 0 && v[0] > 0) { q[0] += d.tf*f/qb; H[0] += d.tf*(gf-f*da/qb)/qb; H[1] -= d.tf*f*db/(qb*qb); }
        if (d.tr != 0) { q[1] += d.tr*r; H[3] += d.tr*gr; }
    } else if (d.kind == 'J') {                                            // Shichman-Hodges; drain and source trade places when the voltage reverses
        const double es = ex(v[0]/d.nf), ed = ex(v[1]/d.nf), vds = v[0]-v[1]; const bool fwd = vds >= 0;
        const double vg = (fwd ? v[0] : v[1])-d.vto, u = std::abs(vds); double id = 0, gm = 0, gds = 0;
        if (vg > 0) {
            const double b = d.beta*(1+d.lambda*u);
            if (vg <= u) { id = b*vg*vg; gm = 2*b*vg; gds = d.lambda*d.beta*vg*vg; }
            else { id = b*u*(2*vg-u); gm = 2*b*u; gds = 2*b*(vg-u)+d.lambda*d.beta*u*(2*vg-u); }
        }
        // the drain current enters at the drain: out of the gate-drain port, into the gate-source port
        const double s = fwd ? 1 : -1, a = fwd ? gm+gds : gds, b = fwd ? -gds : -(gm+gds);
        const double gs = d.is*es/d.nf+GMIN, gd = d.is*ed/d.nf+GMIN;
        i[0] = s*id+d.is*(es-1)+GMIN*v[0]; i[1] = -s*id+d.is*(ed-1)+GMIN*v[1]; G[0] = a+gs; G[1] = b; G[2] = -a; G[3] = -b+gd;
        d.ja.at(v[0], q[0], H[0]); d.jb.at(v[1], q[1], H[3]);
    } else if (d.kind == 'M') {                                            // SPICE level 1; drain and source trade places when the voltage reverses
        const bool fwd = v[1] <= 0; const double u = std::abs(v[1]), vg = (fwd ? v[0] : v[0]+v[1])-d.vto; double id = 0, gm = 0, gds = 0;
        if (vg > 0) {
            const double b = d.beta*(1+d.lambda*u);
            if (vg <= u) { id = b*vg*vg; gm = 2*b*vg; gds = d.lambda*d.beta*vg*vg; }
            else { id = b*u*(2*vg-u); gm = 2*b*u; gds = 2*b*(vg-u)+d.lambda*d.beta*u*(2*vg-u); }
        }
        const double e = d.is != 0 ? ex(v[1]/d.nf) : 0; i[0] = GMIN*v[0]; G[0] = GMIN; G[1] = 0; q[0] = 0;
        i[1] = (fwd ? -id : id)+d.is*(e-1)+GMIN*v[1]; G[2] = fwd ? -gm : gm; G[3] = (fwd ? gds : gm+gds)+d.is*e/d.nf+GMIN; d.jb.at(v[1], q[1], H[3]);
    } else if (d.kind == 'Z') {                                            // Dempwolf and Zoelzer, DAFx-11: smoothed power laws for the cathode and the grid
        double sg, sk; const double zg = d.cg*v[0], zk = d.c*(v[1]/d.mu+v[0]), ig = d.gg*raise(softplus(zg)/d.cg, d.xg, sg)+d.ig0, ik = d.g*raise(softplus(zk)/d.c, d.ex, sk); sg *= d.gg*sigmoid(zg); sk *= d.g*sigmoid(zk);
        i[0] = ig+GMIN*v[0]; i[1] = ik-ig+GMIN*v[1]; G[0] = sg+GMIN; G[1] = 0; G[2] = sk-sg; G[3] = sk/d.mu+GMIN; q[0] = 0;
    } else if (d.kind == 'Y') {                                            // Child and Langmuir's 3/2-power law, no grid current
        double s; i[0] = GMIN*v[0]; i[1] = d.g*raise(d.mu*v[0]+v[1], 1.5, s)+GMIN*v[1]; s *= d.g; G[0] = GMIN; G[1] = 0; G[2] = s*d.mu; G[3] = s+GMIN; q[0] = 0;
    } else if (d.kind == 'N') {                                            // Koren's pentode; the grid starts to conduct around vg and then is a resistor
        const double a = v[0]-d.vg, vs = v[1], vp = v[2]; double ig = 0, g = 0, s; if (a > d.kn) { ig = a/d.rgk; g = 1/d.rgk; } else if (a > -d.kn) { ig = (a+d.kn)*(a+d.kn)/(4*d.kn*d.rgk); g = (a+d.kn)/(2*d.kn*d.rgk); }
        const double is = raise(vs/d.mu+v[0], d.ex, s)/d.kg2; s /= d.kg2; double ip = 0, pg = 0, ps = 0, pp = 0;
        if (vs > 0 && vp > 0) {
            const double z = d.kp*(1/d.mu+v[0]/vs), sp = softplus(z), sg = sigmoid(z), x = vp/d.kvb, shape = std::atan(x); double t; const double all = 2/d.kg1*raise(vs/d.kp*sp, d.ex, t); t *= 2/d.kg1*shape;
            ip = all*shape; pg = t*sg; ps = t*(sp/d.kp-sg*v[0]/vs); pp = all/(d.kvb*(1+x*x));
        }
        i[0] = ig+GMIN*v[0]; i[1] = is+GMIN*vs; i[2] = ip+GMIN*vp; G[0] = g+GMIN; G[1] = G[2] = G[5] = 0; G[3] = s; G[4] = s/d.mu+GMIN; G[6] = pg; G[7] = ps; G[8] = pp+GMIN; q[0] = 0;
    } else if (d.kind == 'T') {                                            // Koren's triode, with a smooth 3/2-power grid current
        const double vp = std::max(v[1], 0.), w = std::sqrt(d.kvb+vp*vp), z = d.kp*(1/d.mu+v[0]/w), sp = softplus(z), sg = sigmoid(z);
        const double e1 = vp/d.kp*sp, dg = vp*sg/w, dp = v[1] > 0 ? sp/d.kp-vp*sg*v[0]*vp/(w*w*w) : 0;
        const double pw = e1 > 0 ? std::pow(e1, d.ex-1) : 0, k = 2/d.kg1, ip = k*pw*e1, s = k*d.ex*pw;
        const double c = softplus(d.cg*v[0])/d.cg, pg = std::pow(c, d.xg-1);
        i[0] = d.gg*pg*c+GMIN*v[0]; i[1] = ip+GMIN*v[1]; G[0] = d.gg*d.xg*pg*sigmoid(d.cg*v[0])+GMIN; G[1] = 0; G[2] = s*dg; G[3] = s*dp+GMIN; q[0] = 0;
    } else {
        const double e = ex(v[0]/d.nf); i[0] = d.is*(e-1)+GMIN*v[0]; G[0] = d.is*e/d.nf+GMIN;
        d.ja.at(v[0], q[0], H[0]); if (d.tf != 0) { q[0] += d.tf*d.is*(e-1); H[0] += d.tf*d.is*e/d.nf; }
    }
}

// Four bipolar transistors at a time: the same equations as above, with the charge currents folded in.
struct alignas(32) Pack {
    int n = 0, port[4] = {MAXP, MAXP, MAXP, MAXP}; bool leak = false;      // spare lanes work on a dummy port
    double is[4] = {}, nf[4], nr[4], bf[4], br[4], ivaf[4] = {}, ivar[4] = {}, ikf[4] = {}, ikr[4] = {}, ise[4] = {}, ne[4], isc[4] = {}, nc[4], tf[4] = {}, tr[4] = {};
    struct alignas(32) J { double vj[4], m[4], e[4], q0[4] = {}, c0[4] = {}, a[4] = {}, b[4] = {}, c[4] = {}; } ja, jb;
    Pack() { for (int l = 0; l < 4; l++) { nf[l] = nr[l] = ne[l] = nc[l] = 1/VT; bf[l] = br[l] = 1; for (J* j : {&ja, &jb}) { j->vj[l] = 1; j->m[l] = j->e[l] = .5; } } }
    void add(const Device& d) {
        const int l = n++; port[l] = d.port; is[l] = d.is; nf[l] = 1/d.nf; nr[l] = 1/d.nr; bf[l] = 1/d.bf; br[l] = 1/d.br; ivaf[l] = d.ivaf; ivar[l] = d.ivar; ikf[l] = d.ikf; ikr[l] = d.ikr;
        ise[l] = d.ise; ne[l] = 1/d.ne; isc[l] = d.isc; nc[l] = 1/d.nc; tf[l] = d.tf; tr[l] = d.tr; leak |= d.ise != 0 || d.isc != 0;
        for (auto [j, s] : {std::pair<J*, const Junction*>{&ja, &d.ja}, {&jb, &d.jb}}) {   // above fc*vj the charge is a parabola a+b*u+c*u*u
            const double e = s->fc*s->vj; j->vj[l] = 1/s->vj; j->m[l] = -s->m; j->e[l] = e; j->q0[l] = s->vj*s->c0/(1-s->m); j->c0[l] = s->c0;
            j->a[l] = s->c0*(s->f1-(s->f3*e+s->m/(2*s->vj)*e*e)/s->f2); j->b[l] = s->c0*s->f3/s->f2; j->c[l] = s->c0*s->m/(2*s->vj)/s->f2;
        }
    }
    static inline void junction(const J& j, V u, V& q, V& c) {
        const V a = vmax(V(1.)-u*V::load(j.vj), 1e-3), s = vexp(V::load(j.m)*vlog(a)), low = less(u, V::load(j.e)), b = V::load(j.b), cc = V::load(j.c);
        q = pick(low, V::load(j.q0)*(V(1.)-a*s), fma(fma(cc, u, b), u, V::load(j.a))); c = pick(low, V::load(j.c0)*s, fma(cc+cc, u, b));
    }
    inline void run(const double* v, V* i, V* G, V* q, V* H) const {
        const V v0 = _mm256_setr_pd(v[port[0]], v[port[1]], v[port[2]], v[port[3]]), v1 = _mm256_setr_pd(v[port[0]+1], v[port[1]+1], v[port[2]+1], v[port[3]+1]);
        const V one = 1., Is = V::load(is), kf = V::load(nf), kr = V::load(nr), af = V::load(ivaf), ar = V::load(ivar), hf = V::load(ikf), hr = V::load(ikr);
        const V ef = vexp(vmin(v0*kf, 60.)), er = vexp(vmin(v1*kr, 60.)), f = Is*(ef-one), r = Is*(er-one), gf = Is*ef*kf, gr = Is*er*kr;
        const V q1 = one/(one-v1*af-v0*ar), qq = q1*q1, s = vsqrt(vmax(one+V(4.)*(f*hf+r*hr), 1e-12)), h = (one+s)*V(.5), k = q1/s;
        const V da = qq*ar*h+k*gf*hf, db = qq*af*h+k*gr*hr, iqb = one/(q1*h), t = (f-r)*iqb, ta = (gf-t*da)*iqb, tb = -(gr+t*db)*iqb;
        V be = f*V::load(bf), gbe = gf*V::load(bf), bc = r*V::load(br), gbc = gr*V::load(br); const V g = GMIN;
        if (leak) {
            const V ke = V::load(ne), kc = V::load(nc), a = V::load(ise)*vexp(vmin(v0*ke, 60.)), b = V::load(isc)*vexp(vmin(v1*kc, 60.));
            be = be+a-V::load(ise); gbe = gbe+a*ke; bc = bc+b-V::load(isc); gbc = gbc+b*kc;
        }
        i[0] = t+be+g*v0; i[1] = bc-t+g*v1; G[0] = ta+gbe+g; G[1] = tb; G[2] = -ta; G[3] = gbc-tb+g;
        junction(ja, v0, q[0], H[0]); junction(jb, v1, q[1], H[2]);
        const V T = pick(less(0., v0), V::load(tf), 0.)*iqb, R = V::load(tr);
        q[0] = q[0]+T*f; H[0] = H[0]+T*(gf-f*da*iqb); H[1] = -T*f*db*iqb; q[1] = q[1]+R*r; H[2] = H[2]+R*gr;
    }
};

// Four Dempwolf-Zoelzer triodes at a time.
struct alignas(32) Triodes {
    int n = 0, port[4] = {MAXP, MAXP, MAXP, MAXP}; double cg[4], xg[4], gg[4] = {}, ig0[4] = {}, c[4], ex[4], g[4] = {}, mu[4];
    Triodes() { for (int l = 0; l < 4; l++) cg[l] = xg[l] = c[l] = ex[l] = mu[l] = 1; }
    void add(const Device& d) { const int l = n++; port[l] = d.port; cg[l] = d.cg; xg[l] = d.xg; gg[l] = d.gg; ig0[l] = d.ig0; c[l] = d.c; ex[l] = d.ex; g[l] = d.g; mu[l] = 1/d.mu; }
    static inline V power(V z, V c, V p, V k, V& slope) {                  // k*(log(1+exp(z))/c)^p and its slope against z/c
        const V one = 1., e = vexp(vmin(z, 700.)), x = vmax(pick(less(40., z), z, vlog(one+e)), 1e-30)/c, y = k*vexp(p*vlog(x)); slope = p*y/x*(e/(one+e)); return y;
    }
    inline void run(const double* v, V* i, V* G) const {
        const V v0 = _mm256_setr_pd(v[port[0]], v[port[1]], v[port[2]], v[port[3]]), v1 = _mm256_setr_pd(v[port[0]+1], v[port[1]+1], v[port[2]+1], v[port[3]+1]);
        const V a = V::load(cg), b = V::load(c), m = V::load(mu), leak = GMIN; V sg, sk;
        const V ig = power(a*v0, a, V::load(xg), V::load(gg), sg)+V::load(ig0), ik = power(b*fma(v1, m, v0), b, V::load(ex), V::load(g), sk);
        i[0] = fma(leak, v0, ig); i[1] = fma(leak, v1, ik-ig); G[0] = sg+leak; G[1] = 0.; G[2] = sk-sg; G[3] = fma(sk, m, leak);
    }
};

// Four Koren pentodes at a time.
struct alignas(32) Pentodes {
    int n = 0, port[4] = {MAXP, MAXP, MAXP, MAXP}; double mu[4], ex[4], k1[4] = {}, k2[4] = {}, kp[4], kvb[4], rgk[4] = {}, vg[4] = {}, kn[4];
    Pentodes() { for (int l = 0; l < 4; l++) mu[l] = ex[l] = kp[l] = kvb[l] = kn[l] = 1; }
    void add(const Device& d) { const int l = n++; port[l] = d.port; mu[l] = 1/d.mu; ex[l] = d.ex; k1[l] = 2/d.kg1; k2[l] = 1/d.kg2; kp[l] = d.kp; kvb[l] = 1/d.kvb; rgk[l] = 1/d.rgk; vg[l] = d.vg; kn[l] = d.kn; }
    inline void run(const double* v, V* i, V* G) const {
        V u[3]; for (int e = 0; e < 3; e++) u[e] = _mm256_setr_pd(v[port[0]+e], v[port[1]+e], v[port[2]+e], v[port[3]+e]);
        const V one = 1., none = 0., leak = GMIN, m = V::load(mu), p = V::load(ex), r = V::load(rgk), w = V::load(kn), kinv = one/V::load(kp), bend = V::load(kvb);
        const V a = u[0]-V::load(vg), b = vmax(a+w, 0.), h = V(.5)*b*r/w, on = less(w, a), ig = pick(on, a*r, V(.5)*b*h), gg = pick(on, r, h);
        const V x = fma(u[1], m, u[0]), xs = vmax(x, 1e-30), is = pick(less(none, x), V::load(k2)*vexp(p*vlog(xs)), none), gs = p*is/xs;
        const V vs = vmax(u[1], 1e-9), vp = vmax(u[2], 0.), t = u[0]/vs, z = V::load(kp)*(m+t), e = vexp(vmin(z, 700.)), sp = pick(less(40., z), z, vlog(one+e))*kinv, sg = e/(one+e);
        const V y = vmax(vs*sp, 1e-30), go = pick(less(none, u[1]), pick(less(none, u[2]), V::load(k1), none), none), all = go*vexp(p*vlog(y)), s = vp*bend, shape = vatan(s), g = p*all/y*shape;
        i[0] = fma(leak, u[0], ig); i[1] = fma(leak, u[1], is); i[2] = fma(leak, u[2], all*shape);
        G[0] = gg+leak; G[1] = gs; G[2] = fma(gs, m, leak); G[3] = g*sg; G[4] = g*(sp-sg*t); G[5] = fma(all*bend, one/fma(s, s, one), leak);
    }
};

// --- Delay lines, delay chips and oscillators: voltages known before the circuit is solved ---------
struct Wave {                                                              // SIN: offset, peak, phase. PULSE: low, high, then rise, width and fall as parts of the period
    int source, control; double lo, hi; vector<double> shape; double phase = 0, speed = 0;
    double at(double t) const {
        const double* s = shape.data(); if (s[0] == 0) return s[1]+s[2]*std::sin(6.283185307179586*(t+s[3]));
        return t < s[3] ? s[1]+(s[2]-s[1])*t/s[3] : t < s[3]+s[4] ? s[2] : t < s[3]+s[4]+s[5] ? s[2]-(s[2]-s[1])*(t-s[3]-s[4])/s[5] : s[1];
    }
    double rest() const { return shape[0] == 0 ? at(0) : shape[1]; }
    double next() { const double x = at(phase); phase += speed; phase -= std::floor(phase); return x; }
};

// A delay line, ideal or a chip. The ideal one is robine-spice's: any delay, read between its samples. A chip is a row of cells that hold one sample
// each and move on by one at every tick of a clock, a bucket brigade or the memory of a digital echo chip. The clock sets the delay: slow means long, a
// coarse staircase and mirrored treble, and what is inside comes out at the new speed when it changes.
struct Line {
    static constexpr int TICKS = 32;                                       // most ticks in one step
    int source, tap, sweep = -1, control = -1; bool by = false; double lo = 0, hi = 0;   // tap, sweep: which voltage goes in and which moves the delay; by: tap `sweep` is a current that sets it
    double target = 0, current = 0, bend = 1, stretch = 0, rate = 0; vector<double> ring; size_t mask = 0, at = 0;
    int cells = 0, terms = 1, ticks = 0; double full = 1e9, k2 = 0, k3 = 0, k3s = 0, gain = 1, base = 0, scale = 0, longest = 0, left[12] = {1};
    double phase = 0, held = 0, before = 0, mid = 0, when[TICKS] = {};
    void open(double r) {
        rate = r; size_t n = 1; const double need = cells ? cells+2.*TICKS+12 : std::ceil(hi*rate)+8; while (n < need) n *= 2; ring.assign(n, 0); mask = n-1; stretch = hi > lo ? std::log(hi/lo) : 0; longest = cells ? 1e12 : (double)n-4;
    }
    void chip(const Model& m, const string& name) {
        const bool echo = m.type == "echo"; cells = (int)std::lround(echo ? m.get("cells", 44000) : m.get("stages", 1024)/2); if (cells < 64 || cells > 1<<20) throw Error(name+": 128 to two million stages");   // two buckets per sample
        full = m.get("full", 1e9); k2 = m.get("k2", 0); k3 = m.get("k3", 0); k3s = m.get("k3s", 0); gain = m.get("gain", 1); base = m.get("base", 0); scale = m.get("scale", 0);
        const double a = m.get("smear", 0); if (a < 0 || a > 3) throw Error(name+": smear must be 0 to 3"); double w = std::exp(-a), sum = 0; terms = 0;   // what every bucket leaves behind for the next sample, summed over the chip
        do { left[terms] = w; sum += w; w *= a/++terms; } while (terms < 12 && sum < .9995); for (int k = 0; k < terms; k++) left[k] /= sum;
    }
    void set(double seconds) { target = std::clamp(seconds*rate, std::max(1., cells/(TICKS-1.)), longest); }
    void turn(double knob) { set(control < 0 ? lo : lo*std::exp(stretch*knob)); }
    void swept(double x) { if (by) { set(base+scale/std::max(std::abs(x), 1e-9)); current = target; } else bend = std::exp(stretch*x); }
    void fill(double x) { std::fill(ring.begin(), ring.end(), x); mid = held = before = x; phase = 0; ticks = 0; current = target; }
    double read(double glide) {
        current += glide*(target-current); double d = current; if (bend != 1) d = std::clamp(d*bend, std::max(1., lo*rate), hi*rate);
        if (cells) {                                                       // the staircase, averaged over the step
            const double speed = std::min(cells/d, TICKS-1.), was = phase; double sum = 0, from = 0; phase += speed; ticks = (int)phase; phase -= ticks;
            for (int k = 0; k < ticks; k++) {
                const double t = (k+1-was)/speed; sum += held*(t-from); from = when[k] = t; const size_t j = at+k-cells;
                held = 0; for (int e = 0; e < terms; e++) held += left[e]*ring[(j-e)&mask];
            }
            return sum+held*(1-from);
        }
        const double whole = std::floor(d), f = d-whole; const size_t j = at-(size_t)whole; const double *r = ring.data(), x = r[j&mask]; if (f == 0) return x;
        const double y = r[(j-1)&mask]; if (whole < 2) return x+f*(y-x);
        const double p = 1+f, b = p-2, c = p-3; return -f*b*c/6*r[(j+1)&mask]+p*b*c/2*x-p*f*c/2*y+p*f*b/6*r[(j-2)&mask];   // third order through four samples
    }
    void write(double x) {
        if (!cells) { ring[at++&mask] = x; return; }
        const double k = k3+k3s*current/rate; for (int e = 0; e < ticks; e++) { const double u = std::clamp(before+(x-before)*when[e]-mid, -full, full); ring[at++&mask] = mid+gain*u*(1-u*(k2+u*k)); }
        before = x;
    }
};

// --- One circuit at one position of its switches ---------------------------------------------------
struct alignas(32) Filter { double up[4][TAPS], down[4*TAPS]; };

class Circuit {
public:
    int NP = 0, NX = 0, N = 0, over = 1; double rate = 48000; long long iterations = 0, stuck = 0, steps = 0; int worst = 0;
    vector<string> nodeNames;                                              // for reading the operating point
    vector<double> operating;                                              // node voltages at rest

    // knobs: 0..1 per control, for switches the position number
    Circuit(const Pedal& p, const vector<double>& knobs, double sampleRate) {
        if (knobs.size() != p.controls.size()) throw Error("wrong number of knobs");
        over = std::clamp((int)std::lround(192000/sampleRate), 1, 4); rate = sampleRate*over;
        auto on = [&](const string& c, const vector<int>& at) { return std::find(at.begin(), at.end(), (int)std::lround(knobs[p.control(c)])) != at.end(); };
        vector<const Part*> parts; for (const Part& q : p.parts) if (q.onlyControl.empty() || on(q.onlyControl, q.only)) parts.push_back(&q);
        std::map<string, string> alias;                                    // closed switch contacts join their nodes
        auto real = [&](string n) { n = ground(low(n)); for (auto i = alias.find(n); i != alias.end(); i = alias.find(n)) n = i->second; return n; };
        for (const Part* q : parts) if (q->kind == 'S' && on(q->control, q->at)) { string a = real(q->nodes[0]), b = real(q->nodes[1]); if (a != b) { if (b == "0") std::swap(a, b); alias[b] = a; } }
        std::map<string, int> index;
        auto node = [&](const string& s) { const string n = real(s); if (n == "0") return -1; auto i = index.find(n); if (i != index.end()) return i->second; const int k = (int)index.size(); index[n] = k; nodeNames.push_back(low(s) == n ? s : n); return k; };
        auto inner = [&](const string& s) { index[s] = (int)index.size(); nodeNames.push_back(s); return index[s]; };
        auto cap = [&](int a, int b, double c) { if (a != b && c > 0) { caps.push_back({a, b, c}); coil.push_back(-1); } };
        std::map<string, int> wound; for (const Part* q : parts) for (const string& c : q->coils) wound[c] = -1;   // coils that share a core
        vector<Source> sources; vector<Link> currents, taps; vector<string> setters; vector<Controlled> controlled; std::map<string, int> named;
        for (const Part* q : parts) {
            if (q->kind == 'S' || q->kind == 'K') continue;
            int n[5]; for (size_t k = 0; k < q->nodes.size(); k++) n[k] = node(q->nodes[k]);
            if (q->kind == 'R') { if (n[0] != n[1]) fixed.push_back({n[0], n[1], 1/std::max(q->value, .001)}); }
            else if (q->kind == 'C') cap(n[0], n[1], q->value);
            else if (q->kind == 'L') { const auto w = wound.find(low(q->name)); if (w != wound.end()) w->second = (int)caps.size(); if (n[0] != n[1] || w != wound.end()) { caps.push_back({n[0], n[1], q->value}); coil.push_back(coils++); } }
            else if (q->kind == 'V') { named[low(q->name)] = (int)sources.size(); sources.push_back({n[0], n[1], q->value, false}); if (!q->wave.empty()) waves.push_back({named[low(q->name)], q->control.empty() ? -1 : p.control(q->control), q->range[0], q->range[1], q->wave}); }
            else if (q->kind == 'A') {
                Line l; l.source = (int)sources.size(); named[low(q->name)] = l.source; sources.push_back({n[0], n[1], 0, false}); l.tap = (int)taps.size(); taps.push_back({n[2], n[3], 0}); if (!q->control.empty()) l.control = p.control(q->control);
                if (!q->range.empty()) { l.lo = q->range[0]; l.hi = q->range[1]; } if (!q->model.empty()) l.chip(p.models.at(q->model), q->name);
                if (q->nodes.size() > 4) { l.sweep = (int)taps.size(); taps.push_back({n[4], -1, 0}); } else if (!q->by.empty()) { l.by = true; l.sweep = (int)taps.size(); taps.push_back({-1, -1, 0}); }
                setters.resize(taps.size()); setters.back() = q->by; l.open(rate); lines.push_back(std::move(l));
            }
            else if (q->kind == 'E') { controlled.push_back({'E', (int)sources.size(), 0, n[2], n[3], q->value, ""}); named[low(q->name)] = (int)sources.size(); sources.push_back({n[0], n[1], 0, false}); }
            else if (q->kind == 'G') controlled.push_back({'G', n[0], n[1], n[2], n[3], q->value, ""});
            else if (q->kind == 'F') controlled.push_back({'F', n[0], n[1], 0, 0, q->value, q->model});
            else if (q->kind == 'I') currents.push_back({n[0], n[1], q->value});
            else if (q->kind == 'P') { const int c = p.control(q->control); pots.push_back({n[0], n[1], n[2], q->value, q->taper, c, p.controls[c].isSwitch() ? 1/std::max(p.controls[c].positions.size()-1., 1.) : 1.}); }
            else device(p, *q, n, inner, cap);
        }
        couple(p, parts, wound, inner); sources.push_back({node(p.in), -1, 0, true}); const int o = node(p.out);
        nodes = (int)index.size(); N = nodes+(int)sources.size()+coils; NX = (int)caps.size(); NP = (int)ports.size(); NF = (int)(lines.size()+waves.size()); NT = (int)taps.size();
        if (NP > MAXP) throw Error("too many transistors, tubes and diodes at once ("+std::to_string(NP)+" junctions, limit "+std::to_string(MAXP)+")");
        if (NX > MAXX) throw Error("too many capacitors and coils at once"); if (NF > MAXF) throw Error("too many delay lines and oscillators at once"); if (N > 400) throw Error("too many nodes at once");
        S0.assign(N*N, 0); b0.assign(N, 0); bu.assign(N, 0); outNode = o; if (o < 0) throw Error("the output is grounded");
        for (const Link& r : fixed) stamp(S0, r.a, r.b, r.v);
        for (size_t k = 0; k < sources.size(); k++) {
            const int r = nodes+(int)k; if (sources[k].a >= 0) { S0[r*N+sources[k].a] += 1; S0[sources[k].a*N+r] += 1; } if (sources[k].b >= 0) { S0[r*N+sources[k].b] -= 1; S0[sources[k].b*N+r] -= 1; }
            if (sources[k].input) bu[r] = 1; else b0[r] = sources[k].v;
        }
        auto put = [&](int r, int c, double x) { if (r >= 0 && c >= 0) S0[r*N+c] += x; };
        for (const Controlled& c : controlled) {
            if (c.kind == 'E') { const int r = nodes+c.a; put(r, c.c, -c.v); put(r, c.d, c.v); }
            else if (c.kind == 'G') { put(c.a, c.c, c.v); put(c.a, c.d, -c.v); put(c.b, c.c, -c.v); put(c.b, c.d, c.v); }
            else { const auto s = named.find(c.source); if (s == named.end()) throw Error("no voltage source called "+c.source); put(c.a, nodes+s->second, c.v); put(c.b, nodes+s->second, -c.v); }
        }
        for (int k = 0; k < NT; k++) if (!setters[k].empty()) { const auto e = named.find(setters[k]); if (e == named.end()) throw Error("no voltage source called "+setters[k]); taps[k].a = nodes+e->second; }
        this->taps = taps;
        for (const Link& c : currents) { if (c.a >= 0) b0[c.a] -= c.v; if (c.b >= 0) b0[c.b] += c.v; }
        for (int k = 0; k < NX; k++) {                                     // a coil has a row of its own, for its current; at rest it is a wire
            if (int& r = coil[k]; r >= 0) { r += N-coils; gc.push_back(windings[k].z.empty() ? 1/(2*rate*caps[k].v) : 1); put(r, windings[k].core, -windings[k].n); put(windings[k].core, r, -windings[k].n); put(caps[k].a, r, 1); put(caps[k].b, r, -1); put(r, caps[k].a, 1); put(r, caps[k].b, -1); put(r, r, -1e-9); }
            else gc.push_back(2*rate*caps[k].v);
        }
        for (const auto& [port, k] : cores) ports[port].a = coil[k];
        rowsA = NP+NX+1+NT; strideA = (rowsA+3)&~3; colsA = NX+2+NF; rowsB = NX+1+NT; strideB = (rowsB+3)&~3; strideP = (NP+3)&~3;
        A.resize(strideA*colsA+4); B.resize(strideB*NP+4); K.resize(strideP*NP+4); work.resize(N*N); rhs.resize(N*(NX+NP+2+NF)); state.resize(NX+2+NF+4);
        for (const Device& d : devices) {                                  // top: where a volt more starts to matter more than the circuit around it
            for (int r = d.port; r < d.port+d.size(); r++) {
                const bool pn = !d.tube() && (d.kind != 'M' || (r > d.port && d.is != 0));
                tol[r] = !d.tube() ? TOL : r == d.port ? .02 : .4; lead[r] = !d.tube() ? .05 : r == d.port ? .5 : 20; off[r] = d.kind == 'D' || d.kind == 'Q';
                top[r] = !pn ? 1e9 : strchr("DM", d.kind) ? d.nf*std::max(16., std::log(d.nf/(1.4*d.is))) : 16*d.nf; tight[r] = 2.4*d.nf; far[r] = d.tube() ? 200 : 1e9; first[r] = d.tube() ? 20 : pn ? 3.2*d.nf : 1;
            }
            if (d.kind == 'O') { const int r = d.port; off[r] = true; top[r] = d.nf*std::max(16., std::log(d.nf/(1.4*d.is))); tol[r+1] = 1; lead[r+1] = first[r+1] = 20; top[r+1] = 1e9; }   // the cell is a resistor
            if (d.kind == 'C') { const int r = d.port; lead[r] = .5; first[r] = far[r] = 1; tight[r] = 1e9; }
            if (d.kind == 'N') plates.push_back(d.port+2);
        }
        for (const Device& d : devices) if (d.kind == 'Q') { if (packs.empty() || packs.back().n == 4) packs.emplace_back(); packs.back().add(d); }
            else if (d.kind == 'Z') { if (triodes.empty() || triodes.back().n == 4) triodes.emplace_back(); triodes.back().add(d); }
            else if (d.kind == 'N') { if (pentodes.empty() || pentodes.back().n == 4) pentodes.emplace_back(); pentodes.back().add(d); } else { for (Cell& c : cells) if (d.kind == 'O' && devices[c.other].port == d.port) c.other = (int)others.size(); others.push_back(d); others.back().held = d.kind == 'O'; }
        double answer = 0; for (const Device& d : devices) answer += d.kind == 'D' ? .5 : (d.tube() && d.kind != 'N') || d.kind == 'C' ? 1 : 2;   // about how many currents answer to their voltages
        fewer = answer < .8*NP || NP > 14;
        filters(); choose(std::make_integer_sequence<int, 25>()); sizes(std::make_integer_sequence<int, MAXP>()); values = knobs; fold(values); rest();
    }

    void turn(int control, double value) { values[control] = value; }      // then fold()
    void fold() { fold(values); }

    // Start from the resting voltages, as if the pedal had been on for a while.
    // warm: search from the last resting point. Allocates nothing after the first time, so the audio thread may call it.
    void rest(bool warm = false) {
        for (auto& [port, f] : frictions) f->rest();
        if (!warm || !dc(true)) if (!dc(false)) throw Error("no resting point found");
        for (int k = 0; k < NX; k++) {
            state[2+k] = coil[k] < 0 ? gc[k]*across(operating, caps[k].a, caps[k].b) : -operating[coil[k]];
            if (const auto& z = windings[k].z; !z.empty()) { double x = 0; for (const auto& [j, h] : z) x -= h*operating[coil[j]]; state[2+k] = x; }
        }
        state[0] = 1; state[1] = 0; memset(q1, 0, sizeof q1); memset(iq, 0, sizeof iq);
        double g[9], h[9]; for (const Device& d : devices) pedal::device(d, v+d.port, i+d.port, g, q1+d.port, h);
        for (Cell& c : cells) { Device& d = others[c.other]; double s; d.g = d.lit(i[d.port], s); c.light = c.loss(d.g); }
        for (auto& [port, f] : frictions) f->follow(v[port]);
        for (Line& l : lines) { if (l.sweep >= 0) l.swept(across(operating, taps[l.sweep].a, taps[l.sweep].b)); l.fill(across(operating, taps[l.tap].a, taps[l.tap].b)); }
        for (Wave& w : waves) w.phase = 0;
        memcpy(vold, v, sizeof v); memset(dold, 0, sizeof dold); memset(hist, 0, sizeof hist); hp = 0; std::fill(std::begin(lowbuf), std::end(lowbuf), operating[outNode]); lp = 0;
    }

    double sample(double u) {                                              // one sample in volts, oversampled inside
        if (over == 1) return guard((this->*run)(u));
        hist[hp] = hist[hp+TAPS] = u; hp = (hp+1)%TAPS; const double* h = hist+hp; const int L = TAPS*over;
        for (int k = 0; k < over; k++) { lowbuf[lp] = lowbuf[lp+L] = guard((this->*run)(dot(filter.up[k], h, TAPS))); lp = (lp+1)%L; }
        return dot(filter.down, lowbuf+lp, L);
    }
    int latency() const { return over == 1 ? 0 : TAPS-1; }

private:
    struct Link { int a, b; double v; };
    struct Source { int a, b; double v; bool input; };
    struct Controlled { char kind; int a, b, c, d; double v; string source; };   // E: a is its source; G and F: current out of a into b
    // How a photocell follows its light. Free charges make it conduct; few of them find each other slowly, so the resistance climbs by `rise` ohms a step in the dark; many vanish in `tau` steps.
    struct Cell { int other; double tau, rise, lag, light; double loss(double g) const { return rise*g*g/(1+rise*tau*g); } void follow(Device& d, double amps) { double s; light += lag*(loss(d.lit(amps, s))-light); d.g += light-loss(d.g); } };
    vector<std::pair<int, std::unique_ptr<Friction>>> frictions;           // by port
    vector<Cell> cells; vector<Line> lines; vector<Wave> waves; vector<Link> taps; int NF = 0, NT = 0;   // known voltages: lines, then waves; taps: what goes into the lines, read after every step
    // A coil that shares a core. Its state is a voltage: v - z*i of all coils it feels, which holds up when they are coupled completely. n: its turns on a core that saturates.
    struct Winding { int core = -1; double n = 0; vector<std::pair<int, double>> z; };
    vector<Winding> windings; vector<std::pair<int, int>> cores;            // for every capacitor and coil; the port of a core and the coil that carries its flux
    struct Pot { int a, w, b; double r; char taper; int control; double scale; };
    vector<Link> fixed, caps, ports, into; vector<int> coil, plates; int coils = 0;   // coil: its row, -1 for a capacitor
    vector<Pot> pots; vector<Device> devices, others; vector<Pack> packs; vector<Triodes> triodes; vector<Pentodes> pentodes; double (Circuit::*run)(double) = nullptr; vector<double> S0, b0, bu, gc, K, work, rhs, values;
    std::vector<double> A, B, state; int nodes = 0, outNode = 0, rowsA, strideA, colsA, rowsB, strideB, strideP;
    alignas(32) double v[MAXP+4] = {}, vold[MAXP+4] = {}, q1[MAXP+4] = {}, iq[MAXP+4] = {}, i[MAXP+4] = {}, q[MAXP+4] = {}, G[MAXP][9] = {}, H[MAXP][9] = {}, J[MAXP+1][MAXP+4] = {}, hist[2*TAPS+4] = {}, lowbuf[8*TAPS+4] = {};
    Filter filter; int hp = 0, lp = 0;

    static string ground(const string& n) { return n == "gnd" ? "0" : n; }
    static double across(const vector<double>& x, int a, int b) { return (a >= 0 ? x[a] : 0)-(b >= 0 ? x[b] : 0); }
    void stamp(vector<double>& S, int a, int b, double g) const { if (a == b) return; if (a >= 0) S[a*N+a] += g; if (b >= 0) S[b*N+b] += g; if (a >= 0 && b >= 0) { S[a*N+b] -= g; S[b*N+a] -= g; } }

    template<class Inner, class Cap> void device(const Pedal& p, const Part& q, const int* n, Inner inner, Cap cap) {
        const Model& m = p.models.at(q.model); Device d{q.kind, (int)ports.size()}; if (d.kind == 'U') d.kind = 'T'; if (d.tube()) d.kind = m.type == "triode" ? 'T' : m.type == "dztriode" ? 'Z' : m.type == "cltriode" ? 'Y' : 'N';
        auto series = [&](int a, const char* key) { const double r = m.get(key, 0); if (r <= 0) return a; const int k = inner(q.name+"."+key); fixed.push_back({a, k, 1/r}); return k; };
        auto inverse = [&](const char* k) { const double x = m.get(k, 0); return x > 0 ? 1/x : 0.; };
        const double fc = m.get("fc", .5);
        if (q.kind == 'Q') {                                               // collector base emitter; a PNP is an NPN with every port turned round
            const int c = series(n[0], "rc"), b = series(n[1], "rb"), e = series(n[2], "re"); const bool pnp = m.type == "pnp";
            ports.push_back(pnp ? Link{e, b, 0} : Link{b, e, 0}); ports.push_back(pnp ? Link{c, b, 0} : Link{b, c, 0});
            d.is = m.get("is", 1e-16); d.nf = VT*m.get("nf", 1); d.nr = VT*m.get("nr", 1); d.bf = m.get("bf", 100); d.br = m.get("br", 1); d.ivaf = inverse("vaf"); d.ivar = inverse("var"); d.ikf = inverse("ikf"); d.ikr = inverse("ikr");
            d.ise = m.get("ise", 0); d.ne = VT*m.get("ne", 1.5); d.isc = m.get("isc", 0); d.nc = VT*m.get("nc", 2); d.tf = m.get("tf", 0); d.tr = m.get("tr", 0);
            d.ja.set(m.get("cje", 0), m.get("vje", .75), m.get("mje", .33), fc); d.jb.set(m.get("cjc", 0), m.get("vjc", .75), m.get("mjc", .33), fc);
        } else if (q.kind == 'J') {                                        // drain gate source
            const int dr = series(n[0], "rd"), s = series(n[2], "rs"); const bool pch = m.type == "pjf";
            ports.push_back(pch ? Link{s, n[1], 0} : Link{n[1], s, 0}); ports.push_back(pch ? Link{dr, n[1], 0} : Link{n[1], dr, 0});
            d.is = m.get("is", 1e-14); d.nf = VT*m.get("n", 1); d.beta = m.get("beta", 1e-4); d.vto = m.get("vto", -2); d.lambda = m.get("lambda", 0);
            d.ja.set(m.get("cgs", 0), m.get("pb", 1), .5, fc); d.jb.set(m.get("cgd", 0), m.get("pb", 1), .5, fc);
        } else if (q.kind == 'M') {                                        // drain gate source bulk
            const double rs = m.get("rs", 0); const int dr = series(n[0], "rd"), s = series(n[2], "rs"), g = n[1], b = n[3]; const bool pch = m.type == "pmos", body = b == n[2] && rs <= 0;
            const double w = q.width; auto pn = [&](int a, int c) { return pch ? Link{c, a, 0} : Link{a, c, 0}; };
            ports.push_back(pn(g, s)); ports.push_back(pn(s, dr)); d.nf = VT; d.vto = (pch ? -1 : 1)*m.get("vto", 0); d.beta = m.get("kp", 2e-5)*w/2; d.lambda = m.get("lambda", 0);
            cap(g, s, m.get("cgso", 0)*w*1e-4); cap(g, dr, m.get("cgdo", 0)*w*1e-4); const double is = m.get("is", 1e-14), pb = m.get("pb", .8), mj = m.get("mj", .5);
            if (body) { d.is = is; d.jb.set(m.get("cbd", 0), pb, mj, fc); }
            else { devices.push_back(d); for (auto [to, c] : {std::pair{s, "cbs"}, {dr, "cbd"}}) if (to != b) { Device e{'D', (int)ports.size()}; ports.push_back(pn(b, to)); e.is = is; e.ja.set(m.get(c, 0), pb, mj, fc); devices.push_back(e); } return; }
        } else if (d.kind == 'N') {                                        // plate grid screen cathode
            for (int k : {1, 2, 0}) ports.push_back({n[k], n[3], 0});
            d.mu = m.get("mu", 10.7); d.ex = m.get("ex", 1.31); d.kg1 = m.get("kg1", 1672); d.kg2 = m.get("kg2", 4500); d.kp = m.get("kp", 41.16); d.kvb = m.get("kvb", 12.7); d.rgk = m.get("rgk", 2e4); d.vg = m.get("vg", 13); d.kn = m.get("kn", 3);
            cap(n[1], n[3], m.get("cgk", 0)); cap(n[1], n[0], m.get("cgp", 0)); cap(n[0], n[3], m.get("cpk", 0));
        } else if (d.kind == 'Z' || d.kind == 'Y') {                       // plate grid cathode; without numbers Dempwolf and Zoelzer's 12AX7
            ports.push_back({n[1], n[2], 0}); ports.push_back({n[0], n[2], 0});
            if (d.kind == 'Y') { d.mu = m.get("mu", 100); d.g = m.get("k", 1.73e-6); }
            else { d.g = m.get("g", 2.242e-3); d.mu = m.get("mu", 103.2); d.ex = m.get("gamma", 1.26); d.c = m.get("c", 3.4); d.gg = m.get("gg", 6.177e-4); d.xg = m.get("xi", 1.314); d.cg = m.get("cg", 9.901); d.ig0 = std::max(m.get("ig0", 8.025e-8), 0.); }
            cap(n[1], n[2], m.get("cgk", 0)); cap(n[1], n[0], m.get("cgp", 0)); cap(n[0], n[2], m.get("cpk", 0));
        } else if (d.kind == 'T') {                                        // plate grid cathode
            ports.push_back({n[1], n[2], 0}); ports.push_back({n[0], n[2], 0});
            d.mu = m.get("mu", 100); d.ex = m.get("ex", 1.4); d.kg1 = m.get("kg1", 1060); d.kp = m.get("kp", 600); d.kvb = m.get("kvb", 300); d.gg = m.get("gg", 6e-4); d.cg = m.get("cg", 10); d.xg = m.get("xg", 1.3);
            cap(n[1], n[2], m.get("cgk", 0)); cap(n[1], n[0], m.get("cgp", 0)); cap(n[0], n[2], m.get("cpk", 0));
        } else if (d.kind == 'O') {                                        // anode cathode cell cell; without numbers a VTL5C3 after PerkinElmer's curves
            const int k = series(n[1], "rs"); ports.push_back({n[0], k, 0}); ports.push_back({n[2], n[3], 0}); d.is = m.get("is", 1.5e-28); d.nf = VT*m.get("n", 1);
            d.pa = m.get("pa", 1.673); d.pb = m.get("pb", .723); d.ra = m.get("ra", 17740)*std::pow(1e-3, d.pa); d.rb = m.get("rb", 12540)*std::pow(1e-3, d.pb); d.dark = 1/m.get("dark", 1e7);
            cells.push_back({(int)devices.size(), rate*m.get("tau", .0024), m.get("rise", 1.18e7)/rate, 1/(rate*m.get("lag", .00165)), 0});
        } else {
            const int k = series(n[1], "rs"); ports.push_back({n[0], k, 0});
            d.is = m.get("is", 1e-14); d.nf = VT*m.get("n", 1); d.tf = m.get("tt", 0); d.ja.set(m.get("cjo", 0), m.get("vj", 1), m.get("m", .5), fc);
        }
        devices.push_back(d);
    }

    // K lines. Coupled coils feel each other's current. On a core that saturates every winding is a perfect transformer behind its leakage, to a node that stands for
    // the core, counted in turns of which one ampere reaches the knee. There the magnetising coil carries the flux, and the core draws what it takes beyond the knee.
    template<class Inner> void couple(const Pedal& p, const vector<const Part*>& parts, const std::map<string, int>& wound, Inner inner) {
        into = ports; windings.resize(caps.size()); vector<int> all; for (const auto& [name, k] : wound) if (k >= 0) { all.push_back(k); windings[k].z.push_back({k, 2*rate*caps[k].v}); }
        for (const Part* q : parts) if (q->kind == 'K') {
            const double k = std::abs(q->value), side = q->value < 0 ? -1 : 1; vector<int> c; for (const string& n : q->coils) if (const int x = wound.at(n); x >= 0) c.push_back(x);
            for (int x : c) if (windings[x].core >= 0 || (!q->model.empty() && windings[x].z.size() > 1)) throw Error(q->name+": a coil on a core that saturates belongs to one K only");
            if (q->model.empty()) {
                for (int a : c) for (int b : c) if (a != b) { for (const auto& e : windings[a].z) if (e.first == b) throw Error(q->name+": these coils are coupled already"); windings[a].z.push_back({b, side*k*2*rate*std::sqrt(caps[a].v*caps[b].v)}); }
                continue;
            }
            const Model& m = p.models.at(q->model); const double first = p.coil(q->coils[0])->value, volts = m.get("volts", 0), hertz = m.get("hertz", 0), flux = volts > 0 && hertz > 0 ? volts*std::sqrt(.5)/(3.14159265358979323846*hertz) : m.get("flux", 0), power = m.get("power", 7), air = m.get("air", .001), hyst = m.get("hyst", 0), steinmetz = m.get("steinmetz", 1.6);
            if (!(flux > 0)) throw Error(q->name+": the core needs VOLTS and HERTZ, or FLUX"); if (!(power > 1 && power < 100) || !(air >= 0 && air <= 1)) throw Error(q->name+": POWER lies above 1, AIR between 0 and 1");
            if (!(hyst >= 0 && hyst <= .95) || !(steinmetz >= 1.2 && steinmetz <= 2)) throw Error(q->name+": HYST lies between 0 and .95, STEINMETZ between 1.2 and 2");
            const double knee = flux/(k*first); const int core = inner(q->name+".core");
            for (size_t j = 0; j < q->coils.size(); j++) if (const int x = wound.at(q->coils[j]); x >= 0) { Winding& w = windings[x]; w.core = core; w.n = (j ? side : 1)*std::sqrt(caps[x].v/first)/knee; w.z[0].second *= 1-k; }
            Device d{'C', (int)ports.size()}; d.pa = (power-1)/2; d.ra = air; if (hyst > 0) { frictions.emplace_back(d.port, std::make_unique<Friction>(hyst, steinmetz-1)); d.friction = frictions.back().second.get(); }
            cores.push_back({d.port, (int)caps.size()}); caps.push_back({core, -1, flux*knee}); coil.push_back(coils++); windings.emplace_back();
            devices.push_back(d); ports.push_back({-1, -1, 0}); into.push_back({core, -1, 0});
        }
        const int n = (int)all.size(); vector<double> M(n*n); for (int a = 0; a < n; a++) { M[a*n+a] = 1; if (windings[all[a]].core < 0) for (const auto& [j, z] : windings[all[a]].z) for (int b = 0; b < n; b++) if (b != a && all[b] == j) M[a*n+b] = z/(2*rate*std::sqrt(caps[all[a]].v*caps[j].v)); }
        for (int c = 0; c < n; c++) {                                      // couplings that contradict each other would make energy from nothing
            const double d = M[c*n+c]; bool bad = d < -1e-9; for (int r = c+1; r < n; r++) { if (d < 1e-9) { bad |= std::abs(M[r*n+c]) > 1e-6; continue; } const double h = M[r*n+c]/d; for (int k = c+1; k < n; k++) M[r*n+k] -= h*M[c*n+k]; }
            if (bad) throw Error("the couplings of the coils contradict each other: write all coils of a transformer in one K line");
        }
    }

    void filters() {
        const int n = TAPS*over; vector<double> f(n); double sum = 0;
        auto bessel = [](double x) { double s = 1, t = 1; for (int k = 1; k < 40; k++) { t *= x*x/(4.*k*k); s += t; } return s; };
        for (int k = 0; k < n; k++) { const double t = (k-(n-1)/2.)/over*.99, w = 2.*k/(n-1)-1, x = 3.14159265358979323846*t; f[k] = (std::abs(x) < 1e-9 ? 1 : std::sin(x)/x)*bessel(8*std::sqrt(std::max(1-w*w, 0.))); sum += f[k]; }
        for (double& x : f) x /= sum;
        for (int k = 0; k < n; k++) filter.down[k] = f[n-1-k];
        for (int k = 0; k < over; k++) for (int j = 0; j < TAPS; j++) filter.up[k][j] = f[k+(TAPS-1-j)*over]*over;
    }

    void withPots(vector<double>& S, const vector<double>& knobs) const {
        for (const Pot& p : pots) { const double t = pedal::taper(p.taper, knobs[p.control]*p.scale); stamp(S, p.a, p.w, 1/std::max(p.r*t, .02)); stamp(S, p.w, p.b, 1/std::max(p.r*(1-t), .02)); }
    }

    // Solves S*X = R for m right-hand sides stored row by row. Destroys S.
    static void solve(vector<double>& S, vector<double>& R, int n, int m) {
        for (int c = 0; c < n; c++) {
            int b = c; for (int r = c+1; r < n; r++) if (std::abs(S[r*n+c]) > std::abs(S[b*n+c])) b = r;
            if (std::abs(S[b*n+c]) < 1e-30) throw Error("the circuit has a part that is not connected");
            if (b != c) { for (int k = c; k < n; k++) std::swap(S[c*n+k], S[b*n+k]); for (int k = 0; k < m; k++) std::swap(R[c*m+k], R[b*m+k]); }
            const double d = 1/S[c*n+c];
            for (int r = c+1; r < n; r++) { const double h = S[r*n+c]*d; if (h == 0) continue; for (int k = c+1; k < n; k++) S[r*n+k] -= h*S[c*n+k]; for (int k = 0; k < m; k++) R[r*m+k] -= h*R[c*m+k]; }
        }
        for (int r = n-1; r >= 0; r--) {
            for (int k = r+1; k < n; k++) { const double h = S[r*n+k]; if (h != 0) for (int j = 0; j < m; j++) R[r*m+j] -= h*R[k*m+j]; }
            const double d = 1/S[r*n+r]; for (int j = 0; j < m; j++) R[r*m+j] *= d;
        }
    }

    double sign(int k) const { return coil[k] < 0 ? 1 : -1; }

    // Everything that depends on the knobs. No memory is allocated, so the audio thread may call it.
    void fold(const vector<double>& knobs) {
        work = S0; withPots(work, knobs); for (int k = 0; k < nodes; k++) work[k*N+k] += 1e-13;
        for (int k = 0; k < NX; k++) {
            if (coil[k] < 0) { stamp(work, caps[k].a, caps[k].b, gc[k]); continue; }
            double* r = &work[coil[k]*N]; if (const auto& z = windings[k].z; !z.empty()) { for (const auto& [j, h] : z) r[coil[j]] = -h; continue; }
            if (caps[k].a >= 0) r[caps[k].a] = gc[k]; if (caps[k].b >= 0) r[caps[k].b] = -gc[k]; r[coil[k]] = -1;
        }
        const int m = NX+NP+2+NF; std::fill(rhs.begin(), rhs.end(), 0);   // columns: constant, input, capacitors, ports, delay lines and oscillators
        for (int k = 0; k < NF; k++) rhs[(nodes+(k < (int)lines.size() ? lines[k].source : waves[k-lines.size()].source))*m+2+NX+NP+k] = 1;
        for (Line& l : lines) if (!l.by) l.turn(l.control < 0 ? 0 : knobs[l.control]);
        for (Wave& w : waves) w.speed = (w.control < 0 ? w.lo : w.lo*std::pow(w.hi/w.lo, knobs[w.control]))/rate;
        for (int r = 0; r < N; r++) { rhs[r*m] = b0[r]; rhs[r*m+1] = bu[r]; }
        for (int k = 0; k < NX; k++) if (coil[k] >= 0) rhs[coil[k]*m+2+k] = 1; else { if (caps[k].a >= 0) rhs[caps[k].a*m+2+k] += 1; if (caps[k].b >= 0) rhs[caps[k].b*m+2+k] -= 1; }
        for (int k = 0; k < NP; k++) { if (into[k].a >= 0) rhs[into[k].a*m+2+NX+k] -= 1; if (into[k].b >= 0) rhs[into[k].b*m+2+NX+k] += 1; }
        solve(work, rhs, N, m);
        auto pick = [&](const Link& l, int c) { return (l.a >= 0 ? rhs[l.a*m+c] : 0)-(l.b >= 0 ? rhs[l.b*m+c] : 0); };
        auto volt = [&](int k, int c) { const Winding& w = windings[k]; const double x = pick(caps[k], c); return w.core < 0 ? x : x-w.n*rhs[w.core*m+c]; };
        for (int col = 0; col < colsA; col++) {
            double* a = A.data()+col*strideA; const int c = col < NX+2 ? col : col+NP;
            for (int r = 0; r < NP; r++) a[r] = pick(ports[r], c);
            for (int r = 0; r < NX; r++) a[NP+r] = sign(r)*(2*gc[r]*volt(r, c)-(c == 2+r ? 1 : 0));   // next state of capacitor r; a coil's runs the other way
            a[NP+NX] = rhs[outNode*m+c]; for (int r = 0; r < NT; r++) a[NP+NX+1+r] = pick(taps[r], c);
        }
        for (int c = 0; c < NP; c++) {
            double* b = B.data()+c*strideB; for (int r = 0; r < NX; r++) b[r] = sign(r)*2*gc[r]*volt(r, 2+NX+c);
            b[NX] = rhs[outNode*m+2+NX+c]; for (int r = 0; r < NT; r++) b[NX+1+r] = pick(taps[r], 2+NX+c); for (int r = 0; r < NP; r++) K[c*strideP+r] = pick(ports[r], 2+NX+c);
            reach[c] = 0; for (int r = 0; r < NP; r++) reach[c] = std::max(reach[c], std::abs(K[c*strideP+r]));
        }
    }

    static bool finite(double x) { return (std::bit_cast<unsigned long long>(x)>>52&2047) != 2047; }   // std::isfinite may be left out under /fp:fast
    static double dot(const double* a, const double* b, int n) {
        __m256d s = _mm256_setzero_pd(), t = s; for (int k = 0; k < n; k += 8) { s = _mm256_fmadd_pd(_mm256_loadu_pd(a+k), _mm256_loadu_pd(b+k), s); t = _mm256_fmadd_pd(_mm256_loadu_pd(a+k+4), _mm256_loadu_pd(b+k+4), t); }
        s = _mm256_add_pd(s, t); alignas(32) double x[4]; _mm256_store_pd(x, s); return x[0]+x[1]+x[2]+x[3];
    }
    static void mul(const double* M, int stride, int cols, const double* x, double* y) {
        auto at = [](const double* m) { return _mm256_loadu_pd(m); }; int r = 0;
        for (; r+16 <= stride; r += 16) {                                  // sixteen rows at a time keep the processor busy
            __m256d s0 = _mm256_setzero_pd(), s1 = s0, s2 = s0, s3 = s0; const double* m = M+r;
            for (int c = 0; c < cols; c++, m += stride) { const __m256d h = _mm256_broadcast_sd(x+c); s0 = _mm256_fmadd_pd(at(m), h, s0); s1 = _mm256_fmadd_pd(at(m+4), h, s1); s2 = _mm256_fmadd_pd(at(m+8), h, s2); s3 = _mm256_fmadd_pd(at(m+12), h, s3); }
            _mm256_storeu_pd(y+r, s0); _mm256_storeu_pd(y+r+4, s1); _mm256_storeu_pd(y+r+8, s2); _mm256_storeu_pd(y+r+12, s3);
        }
        for (; r+8 <= stride; r += 8) {
            __m256d s0 = _mm256_setzero_pd(), s1 = s0; const double* m = M+r;
            for (int c = 0; c < cols; c++, m += stride) { const __m256d h = _mm256_broadcast_sd(x+c); s0 = _mm256_fmadd_pd(at(m), h, s0); s1 = _mm256_fmadd_pd(at(m+4), h, s1); }
            _mm256_storeu_pd(y+r, s0); _mm256_storeu_pd(y+r+4, s1);
        }
        for (; r < stride; r += 4) { __m256d s = _mm256_setzero_pd(); const double* m = M+r; for (int c = 0; c < cols; c++, m += stride) s = _mm256_fmadd_pd(at(m), _mm256_broadcast_sd(x+c), s); _mm256_storeu_pd(y+r, s); }
    }

    double guard(double y) { if (finite(y) && std::abs(y) < 1e4) return y; stuck++; try { rest(true); } catch (...) {} return operating[outNode]; }

    template<int... M> void choose(std::integer_sequence<int, M...>) { ((NP == M ? run = &Circuit::step<M> : run), ...); if (!run) run = &Circuit::step<0>; }

    // Everything the junctions do at voltages v: i and its slopes include the charging currents.
    void junctions(double kq) {
        int k = 0;
        for (const Pack& p : packs) {
            V I[2], g[4], Q[2], h[3]; p.run(v, I, g, Q, h); const V K = kq; alignas(32) double o[11][4];
            I[0].store(o[0]); I[1].store(o[1]); Q[0].store(o[2]); Q[1].store(o[3]); (g[0]+K*h[0]).store(o[4]); (g[1]+K*h[1]).store(o[5]); g[2].store(o[6]); (g[3]+K*h[2]).store(o[7]); h[0].store(o[8]); h[1].store(o[9]); h[2].store(o[10]);
            for (int l = 0; l < p.n; l++, k++) {
                const int a = p.port[l]; q[a] = o[2][l]; q[a+1] = o[3][l]; i[a] = o[0][l]+kq*(q[a]-q1[a])-iq[a]; i[a+1] = o[1][l]+kq*(q[a+1]-q1[a+1])-iq[a+1];
                for (int e = 0; e < 4; e++) G[k][e] = o[4+e][l]; H[k][0] = o[8][l]; H[k][1] = o[9][l]; H[k][2] = 0; H[k][3] = o[10][l]; at[k] = a; size[k] = 2;
            }
        }
        for (const Triodes& t : triodes) {                                 // no charges: the capacitances of a tube are ordinary capacitors
            V I[2], g[4]; t.run(v, I, g); alignas(32) double o[6][4]; I[0].store(o[0]); I[1].store(o[1]); for (int e = 0; e < 4; e++) g[e].store(o[2+e]);
            for (int l = 0; l < t.n; l++, k++) { const int a = t.port[l]; i[a] = o[0][l]; i[a+1] = o[1][l]; for (int e = 0; e < 4; e++) G[k][e] = o[2+e][l]; at[k] = a; size[k] = 2; }
        }
        for (const Pentodes& t : pentodes) {
            V I[3], g[6]; t.run(v, I, g); alignas(32) double o[9][4]; for (int e = 0; e < 3; e++) I[e].store(o[e]); for (int e = 0; e < 6; e++) g[e].store(o[3+e]);
            for (int l = 0; l < t.n; l++, k++) {
                const int a = t.port[l]; double* g = G[k]; for (int e = 0; e < 3; e++) i[a+e] = o[e][l];
                g[0] = o[3][l]; g[3] = o[4][l]; g[4] = o[5][l]; g[6] = o[6][l]; g[7] = o[7][l]; g[8] = o[8][l]; at[k] = a; size[k] = 3;
            }
        }
        for (const Device& d : others) {
            const int a = d.port; double *g = G[k], *h = H[k]; pedal::device(d, v+a, i+a, g, q+a, h); at[k] = a; size[k] = d.size(); k++; if (d.tube()) continue;
            i[a] += kq*(q[a]-q1[a])-iq[a]; g[0] += kq*h[0];
            if (d.size() == 2) { i[a+1] += kq*(q[a+1]-q1[a+1])-iq[a+1]; g[1] += kq*h[1]; g[2] += kq*h[2]; g[3] += kq*h[3]; }
        }
    }
    int at[MAXP] = {}, size[MAXP] = {}; double top[MAXP] = {}, tight[MAXP] = {}, far[MAXP] = {}, first[MAXP] = {};   // how far a voltage may go in one step
    double tol[MAXP] = {}, lead[MAXP] = {}, dold[MAXP] = {}; bool off[MAXP] = {};   // when a voltage is good enough, how far the first guess may go, the last change, whether the part does nothing below 0 V

    template<int M> double step(double u) {                                // M: number of junctions, 0 when only known at run time
        const int np = M ? M : NP, w = (np+3)&~3, nd = (int)devices.size(); const double kq = 2*rate;
        alignas(32) double p[MAXP+MAXX+2*MAXF+8], y[MAXX+2*MAXF+8], dv[MAXP+4], leap[MAXP]; int n = 0; bool done = false;
        if (NF) { double* x = &state[2+NX]; const double glide = 1/(.05*rate); for (Line& l : lines) *x++ = l.read(glide); for (Wave& w : waves) *x++ = w.next(); }
        state[1] = u; mul(A.data(), strideA, colsA, state.data(), p);
        for (int r = 0; r < np; r++) {                                     // start from the trend, bent like the last change where the trend is steady
            const double d = v[r]-vold[r], bend = d-dold[r]; vold[r] = v[r]; dold[r] = d; const bool free = off[r] && v[r] < 0;
            v[r] += std::clamp(lead[r] > .1 || std::abs(bend) < .5*std::abs(d) ? d+bend : d, free ? -1 : -lead[r], free ? std::max(lead[r], -.5*v[r]) : lead[r]);
        }
        while (!done && n < MAXITER) {
            n++; junctions(kq);
            if (fewer) reduced(p, dv, n > 5 ? 1e-6 : 1e-2); else {
                double* f = J[np]; for (int r = 0; r < w; r += 4) _mm256_store_pd(f+r, _mm256_sub_pd(_mm256_load_pd(p+r), _mm256_load_pd(v+r)));
                for (int d = 0; d < nd; d++) {                                 // f = p-v+K*i and J = 1-K*G, column by column
                    const int a = at[d]; const double *g = G[d], *k = K.data()+a*w; double* j = J[a]; auto all = [](double x) { return _mm256_set1_pd(x); };
                    if (size[d] == 2) {
                        const __m256d i0 = all(i[a]), i1 = all(i[a+1]), g0 = all(-g[0]), g1 = all(-g[1]), g2 = all(-g[2]), g3 = all(-g[3]);
                        for (int r = 0; r < w; r += 4) {
                            const __m256d x = _mm256_loadu_pd(k+r), y = _mm256_loadu_pd(k+w+r); _mm256_store_pd(f+r, _mm256_fmadd_pd(x, i0, _mm256_fmadd_pd(y, i1, _mm256_load_pd(f+r))));
                            _mm256_store_pd(j+r, _mm256_fmadd_pd(x, g0, _mm256_mul_pd(y, g2))); _mm256_store_pd(j+MAXP+4+r, _mm256_fmadd_pd(x, g1, _mm256_mul_pd(y, g3)));
                        }
                    } else if (size[d] == 1) {
                        const __m256d i0 = all(i[a]), g0 = all(-g[0]);
                        for (int r = 0; r < w; r += 4) { const __m256d x = _mm256_loadu_pd(k+r); _mm256_store_pd(f+r, _mm256_fmadd_pd(x, i0, _mm256_load_pd(f+r))); _mm256_store_pd(j+r, _mm256_mul_pd(x, g0)); }
                    } else {                                                   // a pentode: G[1], G[2] and G[5] are zero
                        const __m256d i0 = all(i[a]), i1 = all(i[a+1]), i2 = all(i[a+2]), g0 = all(-g[0]), g3 = all(-g[3]), g4 = all(-g[4]), g6 = all(-g[6]), g7 = all(-g[7]), g8 = all(-g[8]);
                        for (int r = 0; r < w; r += 4) {
                            const __m256d x = _mm256_loadu_pd(k+r), y = _mm256_loadu_pd(k+w+r), z = _mm256_loadu_pd(k+2*w+r);
                            _mm256_store_pd(f+r, _mm256_fmadd_pd(x, i0, _mm256_fmadd_pd(y, i1, _mm256_fmadd_pd(z, i2, _mm256_load_pd(f+r)))));
                            _mm256_store_pd(j+r, _mm256_fmadd_pd(x, g0, _mm256_fmadd_pd(y, g3, _mm256_mul_pd(z, g6)))); _mm256_store_pd(j+MAXP+4+r, _mm256_fmadd_pd(y, g4, _mm256_mul_pd(z, g7))); _mm256_store_pd(j+2*(MAXP+4)+r, _mm256_mul_pd(z, g8));
                        }
                    }
                }
                for (int r = 0; r < np; r++) J[r][r] += 1;
                gauss<M>(J, dv);
            }
            double big = 0, sum = 0; for (int r = 0; r < np; r++) sum += dv[r];
            if (!finite(sum)) { memcpy(v, vold, sizeof v); memset(dv, 0, sizeof dv); junctions(kq); n = MAXITER; break; }   // no solution: stay where we were
            for (int r = 0; r < np; r++) {                                 // limit steps that would blow up an exponential
                double e = dv[r]; big = std::max(big, std::abs(e)/tol[r]); if (v[r]+e > top[r] && e > tight[r]) e = v[r] > top[r] ? tight[r] : std::max(top[r]-v[r], tight[r]);
                if (n > 3) {                                               // rare: a signal far beyond a guitar's
                    const double t = tight[r]/2.4; double& m = leap[r]; if (n == 4) m = 1;
                    if (e < -.9*t && e > -1.1*t) e *= m *= 2;              // on its way down an exponential one step only gets one thermal voltage further
                    else if (m > 1 && e > 0) { m /= 2; e = std::min(e, m*t); }
                    const double reach = far[r]*(1 << std::min(n-3, 6)); e = std::clamp(e, -reach, reach);
                } else e = std::clamp(e, -far[r], far[r]);
                v[r] += e; dv[r] = e;
            }
            for (int r : plates) { double& x = v[r]; const double was = x-dv[r]; x = corner(was, x); dv[r] = x-was; }
            done = big < 1;
        }
        steps++; iterations += n; worst = std::max(worst, n); stuck += !done;
        for (int d = 0; d < nd; d++) {                                     // the last step was tiny: carry currents and charges along their slopes
            const int a = at[d]; const double *g = G[d], *h = H[d];
            if (size[d] == 3) { i[a] += g[0]*dv[a]; i[a+1] += g[3]*dv[a]+g[4]*dv[a+1]; i[a+2] += g[6]*dv[a]+g[7]*dv[a+1]+g[8]*dv[a+2]; }
            else if (size[d] == 2) { i[a] += g[0]*dv[a]+g[1]*dv[a+1]; i[a+1] += g[2]*dv[a]+g[3]*dv[a+1]; q[a] += h[0]*dv[a]+h[1]*dv[a+1]; q[a+1] += h[2]*dv[a]+h[3]*dv[a+1]; }
            else { i[a] += g[0]*dv[a]; q[a] += h[0]*dv[a]; }
        }
        mul(B.data(), strideB, np, i, y);
        const double out = p[np+NX]+y[NX]; for (int r = 0; r < NX; r++) state[2+r] = p[np+r]+y[r];
        for (int r = 0; r < np; r++) { iq[r] = kq*(q[r]-q1[r])-iq[r]; q1[r] = q[r]; }
        for (Cell& c : cells) { Device& d = others[c.other]; c.follow(d, i[d.port]); }
        for (auto& [port, f] : frictions) f->follow(v[port]);
        for (Line& l : lines) { auto tap = [&](int t) { return p[np+NX+1+t]+y[NX+1+t]; }; l.write(tap(l.tap)); if (l.sweep >= 0) l.swept(tap(l.sweep)); }
        return out;
    }

    // A pentode's plate current has a corner where the plate meets the cathode. A step across it stops just behind, or Newton's method jumps to and fro.
    static double corner(double was, double x) { const double e = 1e-7; if ((was > 2*e && x <= 0) || (was <= 0 && x > e)) return e; return was > 0 && x <= 0 ? -e : x; }

    // The same Newton step from a smaller system. A device often has fewer currents that answer to its voltages than it has junctions: a tube
    // without grid current has one, a diode that blocks none. Its slopes are then G = U*W with a narrow U, and (1-W*K*U)*y = W*f, dv = f+K*U*y
    // needs one unknown per answering current. Slopes too small to move any junction by more than `small` are left out: that only
    // makes the step a little less direct, since f = p-v+K*i is exact.
    double reach[MAXP] = {};                                               // the most a junction's current moves any junction
    alignas(32) double KU[MAXP][MAXP+4] = {}; bool fewer = false;          // fewer: whether this pays, which it does not for a few transistors
    void reduced(const double* p, double* dv, double small) {
        struct Row { int at; double w0, w1; const double* ku; } rows[MAXP]; struct { int row; double w; } third[MAXP];   // a row of W and its column of K*U; third: a pentode's plate also answers to a third voltage
        const int w = strideP; int n = 0, plates = 0; alignas(32) double y[MAXP+4]; double* f = dv; auto all = [](double x) { return _mm256_set1_pd(x); }; auto at4 = [](const double* x) { return _mm256_loadu_pd(x); };
        auto add4 = [&](const double* const* k, const double* x) { const __m256d a = all(x[0]), b = all(x[1]), c = all(x[2]), d = all(x[3]); for (int r = 0; r < w; r += 4) _mm256_store_pd(f+r, _mm256_fmadd_pd(at4(k[0]+r), a, _mm256_fmadd_pd(at4(k[1]+r), b, _mm256_fmadd_pd(at4(k[2]+r), c, _mm256_fmadd_pd(at4(k[3]+r), d, at4(f+r)))))); };
        auto add1 = [&](const double* k, double x) { const __m256d a = all(x); for (int r = 0; r < w; r += 4) _mm256_store_pd(f+r, _mm256_fmadd_pd(at4(k+r), a, at4(f+r))); };
        for (int r = 0; r < w; r += 4) _mm256_store_pd(f+r, _mm256_sub_pd(at4(p+r), at4(v+r))); f[w] = 0;
        int c = 0; for (const double* k = K.data(); c+4 <= NP; c += 4) { const double* four[] = {k+c*w, k+(c+1)*w, k+(c+2)*w, k+(c+3)*w}; add4(four, i+c); }
        for (; c < NP; c++) add1(K.data()+c*w, i[c]);
        auto both = [&](const double* k, double x, const double* l, double y) { double* o = KU[n]; const __m256d a = all(x), b = all(y); for (int r = 0; r < w; r += 4) _mm256_store_pd(o+r, _mm256_fmadd_pd(at4(k+r), a, _mm256_mul_pd(at4(l+r), b))); return o; };
        for (int d = 0; d < (int)devices.size(); d++) {
            const int a = at[d]; const double *g = G[d], *k = K.data()+a*w; const bool one = (std::abs(g[0])+(size[d] == 2 ? std::abs(g[1]) : 0))*reach[a] > small;
            if (size[d] == 1) { if (one) rows[n++] = {a, g[0], 0, k}; continue; }
            if (size[d] == 3) { if (one) rows[n++] = {a, g[0], 0, k}; rows[n++] = {a, g[3], g[4], k+w}; third[plates++] = {n, g[8]}; rows[n++] = {a, g[6], g[7], k+2*w}; continue; }
            const bool two = (std::abs(g[2])+std::abs(g[3]))*reach[a+1] > small;
            if (one && two) {                                              // one row will do if the two currents answer in proportion
                if (std::abs(g[0]) >= std::abs(g[3])) { const double h = g[2]/g[0]; if (std::abs(g[3]-g[1]*h)*reach[a+1] < small) { const double* ku = both(k, 1, k+w, h); rows[n++] = {a, g[0], g[1], ku}; continue; } }
                else { const double h = g[1]/g[3]; if (std::abs(g[0]-g[2]*h)*reach[a] < small) { const double* ku = both(k, h, k+w, 1); rows[n++] = {a, g[2], g[3], ku}; continue; } }
            }
            if (one) rows[n++] = {a, g[0], g[1], k};
            if (two) rows[n++] = {a, g[2], g[3], k+w};
        }
        if (!n) return;
        auto times = [&](const double* x, double* to, double sign) {       // to = sign*W*x
            for (int r = 0; r < n; r++) to[r] = sign*(rows[r].w0*x[rows[r].at]+rows[r].w1*x[rows[r].at+1]);
            for (int e = 0; e < plates; e++) to[third[e].row] += sign*third[e].w*x[rows[third[e].row].at+2];
            for (int r = n; r&3; r++) to[r] = 0;
        };
        for (int c = 0; c < n; c++) { times(rows[c].ku, J[c], -1); J[c][c] += 1; }
        times(f, J[n], 1); (this->*eliminate[n])(J, y);
        for (c = 0; c+4 <= n; c += 4) { const double* four[] = {rows[c].ku, rows[c+1].ku, rows[c+2].ku, rows[c+3].ku}; add4(four, y+c); }
        for (; c < n; c++) add1(rows[c].ku, y[c]);
    }
    void (Circuit::*eliminate[MAXP+1])(double (*)[MAXP+4], double*) = {};  // gauss for every size
    template<int... M> void sizes(std::integer_sequence<int, M...>) { ((eliminate[M+1] = &Circuit::gauss<M+1>), ...); }

    // Gaussian elimination on J, stored column by column with the right-hand side last, two columns at a time and four rows at a time.
    // Rows trade places only when the diagonal is far too small; the entries beyond the last row are zero.
    template<int M> void gauss(double (*J)[MAXP+4], double* dv) {
        const int n = M ? M : NP, w = (n+3)&~3; alignas(32) double l[2][MAXP+4]; const __m256d plain = _mm256_castsi256_pd(_mm256_set1_epi64x(0x7fffffffffffffff));
        auto pivot = [&](int c, double* other) {
            double* t = J[c]; const double small = 1000*std::abs(t[c]); const __m256d limit = _mm256_set1_pd(small); int hit = 0, from = c&~3;
            for (int r = from; r < w; r += 4) { int k = _mm256_movemask_pd(_mm256_cmp_pd(_mm256_and_pd(_mm256_load_pd(t+r), plain), limit, _CMP_GT_OQ)); if (r == from) k &= 15<<(c&3); hit |= k; }
            if (!hit) return;
            int m = c; for (int r = c+1; r < n; r++) if (std::abs(t[r]) > std::abs(t[m])) m = r;
            for (int k = c; k <= n; k++) std::swap(J[k][c], J[k][m]); if (other) std::swap(other[c], other[m]);
        };
        auto factors = [&](int c, double* l) { const double *t = J[c]; const __m256d d = _mm256_set1_pd(1/t[c]); for (int r = c&~3; r < w; r += 4) _mm256_store_pd(l+r, _mm256_mul_pd(d, _mm256_load_pd(t+r))); for (int r = c&~3; r <= c; r++) l[r] = 0; };
        for (int c = 0; c+1 < n; c += 2) {
            const int from = c&~3; pivot(c, nullptr); factors(c, l[0]);
            { double* q = J[c+1]; const __m256d h = _mm256_set1_pd(q[c]); for (int r = from; r < w; r += 4) _mm256_store_pd(q+r, _mm256_fnmadd_pd(h, _mm256_load_pd(l[0]+r), _mm256_load_pd(q+r))); }
            pivot(c+1, l[0]); factors(c+1, l[1]);
            for (int k = c+2; k <= n; k++) {
                double* q = J[k]; const double a = q[c], b = q[c+1]-l[0][c+1]*a; const __m256d h = _mm256_set1_pd(a), g = _mm256_set1_pd(b);
                for (int r = from; r < w; r += 4) _mm256_store_pd(q+r, _mm256_fnmadd_pd(g, _mm256_load_pd(l[1]+r), _mm256_fnmadd_pd(h, _mm256_load_pd(l[0]+r), _mm256_load_pd(q+r))));
            }
        }
        double* b = J[n];
        for (int k = n-1; k >= 0; k--) { const double x = dv[k] = b[k]/J[k][k]; const __m256d h = _mm256_set1_pd(x); for (int r = 0; r < k; r += 4) _mm256_store_pd(b+r, _mm256_fnmadd_pd(h, _mm256_load_pd(J[k]+r), _mm256_load_pd(b+r))); }
    }

    // Resting point: the supply is turned up in 20 steps so that Newton's method never has to jump.
    double vrest[MAXP+4] = {};
    vector<double> dcS, dcR;
    void still(vector<double>& S) const { S = S0; withPots(S, values); for (int k = 0; k < nodes; k++) S[k*N+k] += 1e-13; for (const Line& l : lines) { const int r = nodes+l.source; const Link& t = taps[l.tap]; if (t.a >= 0) S[r*N+t.a] -= 1; if (t.b >= 0) S[r*N+t.b] += 1; } }   // at rest a delay line gives what it gets
    double supply(int r) const { for (const Wave& w : waves) if (r == nodes+w.source) return w.rest(); return b0[r]; }
    bool dc(bool warm) {
        vector<double> &S = dcS, &R = dcR; still(S); R.assign(N*(NP+1), 0); const int m = NP+1;
        for (int r = 0; r < N; r++) R[r*m] = supply(r);
        for (int k = 0; k < NP; k++) { if (into[k].a >= 0) R[into[k].a*m+1+k] -= 1; if (into[k].b >= 0) R[into[k].b*m+1+k] += 1; }
        solve(S, R, N, m);
        auto pick = [&](const Link& l, int c) { return (l.a >= 0 ? R[l.a*m+c] : 0)-(l.b >= 0 ? R[l.b*m+c] : 0); };
        double H[9], dv[MAXP+4]; if (warm) memcpy(v, vrest, sizeof v); else memset(v, 0, sizeof v);
        for (int s = warm ? 20 : 1; s <= 20; s++) {                         // the supply comes up in twenty steps
            bool done = false;
            for (int t = 0; t < 2000 && !done; t++) {
                for (size_t k = 0; k < devices.size(); k++) pedal::device(devices[k], v+devices[k].port, i+devices[k].port, G[k], q+devices[k].port, H);
                for (int r = 0; r < NP; r++) {
                    double f = pick(ports[r], 0)*s/20-v[r]; for (int c = 0; c <= NP; c++) J[c][r] = 0;
                    for (size_t j = 0; j < devices.size(); j++) {
                        const int a = devices[j].port, w = devices[j].size(); const double* g = G[j];
                        for (int e = 0; e < w; e++) { const double k = pick(ports[r], 1+a+e); f += k*i[a+e]; for (int c = 0; c < w; c++) J[a+c][r] -= k*g[e*w+c]; }
                    }
                    J[r][r] += 1; J[NP][r] = f;
                }
                gauss<0>(J, dv); double big = 0;
                for (int r = 0; r < NP; r++) { big = std::max(big, std::abs(dv[r])); dv[r] = std::clamp(dv[r], -std::max(first[r], 1.), first[r]); }
                for (int r : plates) dv[r] = corner(v[r], v[r]+dv[r])-v[r]; for (int r = 0; r < NP; r++) v[r] += dv[r];
                done = big < 1e-7; if (!finite(big)) return false;
            }
            if (!done) return false;
        }
        // The node voltages come from a last solution with the devices inside it. A node that only devices and capacitors reach
        // would otherwise be off by volts from the last nanoampere.
        double big = 0;
        for (int t = 0; t < 8; t++) {
            still(S); operating.resize(N); for (int r = 0; r < N; r++) operating[r] = supply(r); big = 0;
            for (size_t k = 0; k < devices.size(); k++) {
                const int p = devices[k].port, w = devices[k].size(); const double* g = G[k]; pedal::device(devices[k], v+p, i+p, G[k], q+p, H);
                for (int r = 0; r < w; r++) {
                    double j = i[p+r]; const Link& l = into[p+r];
                    for (int c = 0; c < w; c++) {
                        const Link& o = ports[p+c]; const double x = g[w*r+c]; j -= x*v[p+c];
                        if (l.a >= 0 && o.a >= 0) S[l.a*N+o.a] += x; if (l.a >= 0 && o.b >= 0) S[l.a*N+o.b] -= x; if (l.b >= 0 && o.a >= 0) S[l.b*N+o.a] -= x; if (l.b >= 0 && o.b >= 0) S[l.b*N+o.b] += x;
                    }
                    if (l.a >= 0) operating[l.a] -= j; if (l.b >= 0) operating[l.b] += j;
                }
            }
            solve(S, operating, N, 1);
            for (int r = 0; r < NP; r++) { const double x = across(operating, ports[r].a, ports[r].b); big = std::max(big, std::abs(x-v[r])); v[r] = x; }
            if (!finite(big)) return false; if (big < 1e-11) break;
        }
        if (big > 1e-6) return false;
        memcpy(vrest, v, sizeof v); return true;
    }
};
}
