// Reads a pedal file and plays audio through its circuit. No plugin code in here: render.cpp and plugin.cpp both use it.
//
// Every linear part is folded into small matrices once per knob setting (nodal DK method, trapezoidal rule). What is left per
// sample is one voltage per semiconductor junction, solved with Newton's method. The device equations are ngspice's own.
#pragma once
#include "vec.h"
#include <array>
#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <complex>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <list>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace pedal {
using std::string; using std::vector;
constexpr double VT = 8.617333262e-5*300.15, GMIN = 1e-12;
constexpr int MAXP = 48, MAXX = 96, MAXF = 48, MAXITER = 60, TAPS = 32, OVER = 8;   // junctions; capacitors and coils; delay lines, oscillators and logic
constexpr double TOL = 1e-3;                                               // Newton stops below 1 mV at a junction (more where volts matter less); the error left is far smaller
struct Error : std::runtime_error { using std::runtime_error::runtime_error; };

// --- The pedal file -------------------------------------------------------------------------------
inline string low(string s) { for (char& c : s) c = (char)tolower((unsigned char)c); return s; }

inline double number(const string& s) {
    size_t n = 0; double v; try { v = std::stod(s, &n); } catch (...) { throw Error("not a number: "+s); }
    const string u = low(s.substr(n)); if (u.empty()) return v;
    if (u.rfind("meg", 0) == 0) return v*1e6;
    if (u.rfind("\xc2\xb5", 0) == 0 || u.rfind("\xce\xbc", 0) == 0) return v*1e-6;   // Unicode micro / Greek mu (LTspice)
    switch (u[0]) { case 'f': return v*1e-15; case 'p': return v*1e-12; case 'n': return v*1e-9; case 'u': return v*1e-6; case 'm': return v*1e-3; case 'k': return v*1e3; case 'g': return v*1e9; case 't': return v*1e12; }
    if (u[0] == 'v' || u[0] == 'a' || u[0] == 'h' || u == "ohm" || u == "ohms" || u == "\xce\xa9") return v;
    throw Error("unknown unit: "+s);
}

struct Control { string name; double x = 0, y = 0, start = .5; vector<string> positions; bool placed = true, dip = false, listed = false, declared = false; bool isSwitch() const { return !positions.empty(); } };
struct Menu { string name; double x = 0, y = 0; vector<string> switches; bool placed = true; };  // a button on the face that opens the lists of these switches; they are `listed` and have no lever of their own
struct Part { char kind; string name; vector<string> nodes; double value = 0; string model, control, by; vector<double> range, wave; vector<string> coils; char taper = 'B'; double width = 1; vector<int> at; string onlyControl; vector<int> only; int many = 1; };   // model: also the .subckt of an X and the voltage source an F listens to; width: W/L of a MOSFET
                                                                           // coils: what a K couples; by: the voltage source whose current sets a delay or a frequency; range: shortest and longest delay, lowest and highest frequency; wave: see Wave
struct Block { vector<string> ports; vector<Part> parts; };                // a .subckt
struct Model { string type; std::map<string, double> p; double get(const char* k, double d) const { auto i = p.find(k); return i == p.end() ? d : i->second; } };

struct Pedal {                                                             // right: the second output, if there is one
    string name = "Pedal", version = "1", about, face, in, out, right, text; double faceW = 56, faceH = 111, volts = 5, voltsOut = 5, ledX = 0, ledY = 0, footX = 0, footY = -45.1; bool led = false;
    vector<Control> controls; vector<Menu> menus; vector<Part> parts; const Part* coil(const string& name) const { for (const Part& q : parts) if (q.kind == 'L' && low(q.name) == name) return &q; return nullptr; } std::map<string, Model> models;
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
    Pedal p; p.text = text; string onlyC, file, input, title, block; vector<int> only; vector<Part> parts; std::map<string, Block> blocks; std::map<string, std::pair<string, bool>> renamed; std::map<string, string> chips; vector<string> output; vector<std::pair<string, int>> inc; size_t at = 0; int row = 0, outer = 0; bool spice = false, ended = false, named = false;
    auto place = [&](const string& control, const vector<string>& w, size_t from) {   // switch positions by name
        const Control& c = p.controls[p.control(control)]; vector<int> r;
        for (size_t k = from; k < w.size(); k++) { size_t i = 0; while (i < c.positions.size() && low(c.positions[i]) != low(w[k])) i++; if (i == c.positions.size()) throw Error(control+" has no position "+w[k]); r.push_back((int)i); }
        if (r.empty()) throw Error("which position of "+control+"?");
        return r;
    };
    auto isNum = [](const string& s) { try { number(s); return true; } catch (...) { return false; } };
    auto fresh = [&](Control c) {                                          // a .knob or .switch line takes over from the knob a netlist asked for
        c.declared = true;
        for (size_t k = 0; k < p.controls.size(); k++) if (low(p.controls[k].name) == low(c.name)) { if (p.controls[k].declared) throw Error("there are two "+c.name); if (std::isnan(c.start)) c.start = p.controls[k].start; p.controls.erase(p.controls.begin()+k); p.controls.push_back(c); return; }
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
        while ((!spice || here > 1) && !line.empty() && line[0] != '*' && at < text.size() && text[at] == '+') { line += ' '+next().substr(1); row++; }
        try {
            if (spice && here == 1 && line.rfind(".endspice", 0) != 0) { title = line; continue; }
            const vector<string> w = (line.empty() || line[0] == '*') ? vector<string>() : words(line);
            if (w.empty()) continue;
            auto need = [&](size_t n) { if (w.size() < n) throw Error("too short"); };
            const string k = low(w[0]);
            if (k == ".endspice") { spice = ended = false; file.clear(); row = outer; continue; }
            if (k == ".incbegin") { need(2); inc.push_back({file, row}); file = w[1]; row = 0; continue; }
            if (k == ".incend") { if (!inc.empty()) { file = inc.back().first; row = inc.back().second; inc.pop_back(); } continue; }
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
                else if (k == ".circuit" || k == ".include" || k == ".inc") throw Error("the file "+(w.size() > 1 ? w[1] : string())+" has not been read in");
                else if (k == ".pedal") { need(2); p.name = w[1]; named = true; }
                else if (k == ".version") { need(2); p.version = w[1]; }
                else if (k == ".about") { need(2); p.about = w[1]; }
                else if (k == ".face") { need(4); p.face = w[1]; p.faceW = number(w[2]); p.faceH = number(w[3]); }
                else if (k == ".size") { need(3); p.faceW = number(w[1]); p.faceH = number(w[2]); }
                else if (k == ".volts") { need(2); p.volts = number(w[1]); p.voltsOut = w.size() > 2 ? number(w[2]) : p.volts; if (p.volts <= 0 || p.voltsOut <= 0) throw Error("value must be above zero"); }
                else if (k == ".in") { need(2); p.in = w[1]; }
                else if (k == ".out") { need(2); p.out = w[1]; if (w.size() > 2) p.right = w[2]; }
                else if (k == ".led") { need(3); p.led = true; p.ledX = number(w[1]); p.ledY = number(w[2]); }
                else if (k == ".foot") { need(3); p.footX = number(w[1]); p.footY = number(w[2]); }
                else if (k == ".chip") { need(3); chips[low(w[1])] = low(w[2]); }  // .chip ATime MN3005: the ideal delay line of a netlist becomes this .model
                else if (k == ".rename") { need(3); renamed[low(w[1])] = {w[2], false}; }   // .rename R13 Volume: a netlist's own name for a knob, and a better one
                else if (k == ".knob") {                                   // .knob Name [x y] [start]
                    need(2); if (w.size() > 5) throw Error("write .knob Name [x y] [start]");
                    if (w.size() >= 4) fresh({w[1], number(w[2]), number(w[3]), w.size() > 4 ? std::clamp(number(w[4]), 0., 1.) : NAN, {}});
                    else fresh({w[1], 0, 0, w.size() > 2 ? std::clamp(number(w[2]), 0., 1.) : NAN, {}, false});
                }
                else if (k == ".switch") {                                 // .switch Mode [x y] start-position "Mk I" "Mk II" ...
                    auto hasPos = [&](size_t s) { for (size_t j = s+1; j < w.size(); j++) if (low(w[j]) == low(w[s])) return true; return false; };
                    const bool xy = w.size() >= 7 && isNum(w[2]) && isNum(w[3]) && (hasPos(4) || !hasPos(2));
                    need(xy ? 7 : 5); const size_t s = xy ? 4 : 2;
                    fresh({w[1], xy ? number(w[2]) : 0, xy ? number(w[3]) : 0, 0, vector<string>(w.begin()+s+1, w.end()), xy}); p.controls.back().start = place(w[1], {w[s]}, 0)[0];
                }
                else if (k == ".dip") {                                    // .dip Name [x y] [start-position]: one lever of a DIP switch
                    need(2); if (w.size() == 4 || w.size() > 5) throw Error("write .dip Name [x y] [start]");
                    const bool xy = w.size() == 5; const string st = w.size() == 2 ? "Off" : w[xy ? 4 : 2];
                    fresh({w[1], xy ? number(w[2]) : 0, xy ? number(w[3]) : 0, 0, {"Off", "On"}, xy, true}); p.controls.back().start = place(w[1], {st}, 0)[0];
                }
                else if (k == ".menu") {                                   // .menu Speaker [x y] Load Cabinet: one button for these switches
                    const bool xy = w.size() >= 5 && isNum(w[2]) && isNum(w[3]);
                    need(xy ? 5 : 3); const size_t s = xy ? 4 : 2;
                    p.menus.push_back({w[1], xy ? number(w[2]) : 0, xy ? number(w[3]) : 0, vector<string>(w.begin()+s, w.end()), xy});
                }
                else if (k == ".only") { need(3); onlyC = w[1]; only = place(w[1], w, 2); }
                else if (k == ".always") { onlyC.clear(); only.clear(); }
                else throw Error("unknown line "+w[0]);
                continue;
            }
            Part q; q.kind = (char)toupper(w[0][0]); q.name = w[0]; q.onlyControl = onlyC; q.only = only;
            auto options = [&](size_t from, auto&& each) { for (size_t i = from; i < w.size(); i++) { const size_t e = w[i].find('='); if (e == string::npos) throw Error("write NAME=value: "+w[i]); if (const string key = low(w[i].substr(0, e)); !each(key, w[i].substr(e+1))) throw Error("unknown "+key); } };
            if (const size_t f = w.size() > 4 && low(w[3]) == "dc" ? 5 : 3; q.kind == 'V' && w.size() > f && (low(w[f]) == "sin" || low(w[f]) == "sine" || low(w[f]) == "pulse")) {   // V1 a b SIN(offset peak hertz 0 0 degrees), V1 a b PULSE(low high 0 rise fall width period), both with min=hertz max=hertz pos=.5 gang=Speed, or by=V2: an oscillator that follows a current, with the hertz for one ampere
                vector<double> x; size_t i = f+1; while (i < w.size() && w[i].find('=') == string::npos) x.push_back(number(w[i++])); double hertz, pos = NAN; string gang;
                q.nodes = {w[1], w[2]}; auto bad = [&](bool b, const char* why) { if (b) throw Error(why); };
                if (low(w[f]) == "sin" || low(w[f]) == "sine") { bad(x.size() < 3 || x.size() > 6, "write SIN(offset peak hertz)"); x.resize(6); bad(x[3] != 0 || x[4] != 0, "a sine that starts late or dies away is not possible"); q.wave = {0, x[0], x[1], x[5]/360}; hertz = x[2]; }
                else { bad(x.size() != 7, "write PULSE(low high 0 rise fall width period)"); bad(x[2] != 0, "a pulse that starts late is not possible"); bad(x[6] <= 0 || x[3] < 0 || x[4] < 0 || x[5] < 0 || x[3]+x[4]+x[5] > x[6]*(1+1e-9), "rise, width and fall must fit into the period"); q.wave = {1, x[0], x[1], x[3]/x[6], x[5]/x[6], x[4]/x[6]}; hertz = 1/x[6]; }
                bad(!(hertz > 0), "the frequency must be above zero"); q.range = {hertz, hertz};
                options(i, [&](const string& key, const string& v) { if (key == "min") q.range[0] = number(v); else if (key == "max") q.range[1] = number(v); else if (key == "gang") gang = v; else if (key == "pos") pos = std::clamp(number(v), 0., 1.); else if (key == "by") q.by = low(v); else return false; return true; });
                if (!q.by.empty()) bad(q.range[0] != hertz || q.range[1] != hertz || !gang.empty() || !std::isnan(pos), "by= stands alone");
                if (q.range[0] != q.range[1]) { bad(!(q.range[0] > 0 && q.range[0] < q.range[1]), "min must be above zero and below max"); q.control = !gang.empty() ? gang : w[0].size() > 1 ? w[0].substr(1) : "Speed"; wants(q, std::isnan(pos) ? std::clamp(std::log(hertz/q.range[0])/std::log(q.range[1]/q.range[0]), 0., 1.) : pos); } else bad(!gang.empty(), "gang= needs min= and max=");
            }
            else if (q.kind == 'A') {                                      // A1 out+ out- in+ in- [chip] delay=.3, or min=30m max=.6 pos=.5 gang=Time sweep=node, or by=V1: a chip whose delay follows a current; or A1 out+ out- in+ in- springModel
                need(6); size_t i = 5; q.nodes = {w[1], w[2], w[3], w[4]}; double fixed = 0, lo = 0, hi = 0, pos = .5; string gang, sweep; if (w[5].find('=') == string::npos) q.model = low(w[i++]);
                options(i, [&](const string& key, const string& v) { if (key == "delay") fixed = number(v); else if (key == "min") lo = number(v); else if (key == "max") hi = number(v); else if (key == "pos") pos = std::clamp(number(v), 0., 1.); else if (key == "gang") gang = v; else if (key == "sweep") sweep = v; else if (key == "by") q.by = low(v); else return false; return true; });
                if (!q.by.empty()) { if (fixed != 0 || lo != 0 || hi != 0 || !gang.empty() || !sweep.empty()) throw Error("by= stands alone"); }
                else if (fixed != 0) { if (fixed < 0 || lo != 0 || hi != 0 || !gang.empty() || !sweep.empty()) throw Error("write delay=seconds, or min= and max="); q.range = {fixed, fixed}; }
                else if (lo != 0 || hi != 0 || q.model.empty()) { if (!(lo > 0 && lo < hi)) throw Error("write delay=seconds, or min= and max="); q.range = {lo, hi}; q.control = !gang.empty() ? gang : w[0].size() > 1 ? w[0].substr(1) : "Time"; wants(q, pos); if (!sweep.empty()) q.nodes.push_back(sweep); }
                else if (!gang.empty() || !sweep.empty()) throw Error("write delay=seconds, or min= and max=");
                if (!q.range.empty() && q.range[1] > 10) throw Error("a delay of more than ten seconds");
            }
            else if (q.kind == 'O') { need(6); if (w.size()%2 || w.size() > 20) throw Error("write O1 lamp lamp cell cell model, with two nodes for every photocell"); q.nodes.assign(w.begin()+1, w.end()-1); q.model = low(w.back()); }   // O1 anode cathode cell cell cell cell model: a light-emitting diode or a filament lamp, and its photocells
            else if (q.kind == 'N') {                                      // N1 out clock reset V+ V- model [Switch]: a counter. N1 out control r1 V+ V- model: an oscillator. N1 out signal compare V+ V- model: a phase comparator. N1 out in in V+ V- model: a NAND gate with Schmitt trigger inputs
                need(7); if (w.size() > 8) throw Error("write N1 out in in V+ V- model, and for a counter perhaps the switch that moves its output"); q.nodes.assign(w.begin()+1, w.begin()+6); q.model = low(w[6]); if (w.size() == 8) { q.control = w[7]; p.control(w[7]); }
            }
            else if (q.kind == 'Y') {                                      // Y1 out in+ in- bias V+ V- [diodes] model: a transconductance amplifier. Y2 in out V+ model: its Darlington buffer
                if (w.size() != 5 && w.size() != 8 && w.size() != 9) throw Error("write Y1 out in+ in- bias V+ V- [diodes] model, or for a buffer Y1 in out V+ model"); q.nodes.assign(w.begin()+1, w.end()-1); q.model = low(w.back());
            }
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
                need(7); q.nodes = {w[1], w[2], w[3]}; q.value = number(w[4]); const string t = low(w[5]); q.taper = t == "15a" ? 'a' : t == "15c" ? 'c' : t.size() == 1 ? (char)toupper(t[0]) : '?'; q.control = w[6]; p.control(w[6]);
                if (!strchr("ABCac", q.taper)) throw Error("taper is A, B, C, 15A or 15C");
            }
            else if (q.kind == 'S' && !spice) { need(5); q.nodes = {w[1], w[2]}; q.control = w[3]; q.at = place(w[3], w, 4); }   // closed in the named positions
            else throw Error("unknown part "+w[0]);
            (block.empty() ? parts : blocks[block].parts).push_back(q);
        } catch (const std::exception& x) { throw Error((file.empty() || here == 0 ? "" : file+" ")+"line "+std::to_string(here)+": "+x.what()); }
    }
    if (!title.empty() && !named) { p.name = title; if (const size_t e = low(title).rfind(".schx"); e != string::npos) p.name.resize(e); }
    if (!input.empty()) {                                                  // the source a netlist calls its input becomes the plugin's
        size_t k = 0; while (k < parts.size() && !(parts[k].kind == 'V' && low(parts[k].name) == input)) k++; if (k == parts.size()) throw Error(".input: no voltage source "+input);
        Part& v = parts[k]; const string b = low(v.nodes[1]); const bool own = !p.in.empty();   // a .in of its own puts parts of pedal.txt in front of the netlist
        if (b == "0" || b == "gnd") { if (!own) p.in = v.nodes[0]; parts.erase(parts.begin()+k); } else { v.kind = 'E'; v.value = 1; if (!own) p.in = ".in"; v.nodes.push_back(p.in); v.nodes.push_back("0"); }
    }
    if (output.size() > 1) { Part e; e.kind = 'E'; e.name = "E.out"; e.value = 1; e.nodes = {p.out = ".out", "0", output[0], output[1]}; parts.push_back(e); } else if (!output.empty()) p.out = output[0];
    unpack(parts, blocks, "", {}, nullptr, 0, p.parts);
    if (p.in.empty() || p.out.empty()) throw Error(".in and .out are missing");
    for (const auto& [name, chip] : chips) { bool any = false; for (Part& q : p.parts) if (q.kind == 'A' && low(q.name) == name) { q.model = chip; any = true; } if (!any) throw Error("no delay line called "+name); }
    for (const Part& q : p.parts) if (strchr("DQJTUMOYN", q.kind) || (strchr("AK", q.kind) && !q.model.empty())) {
        auto m = p.models.find(q.model); if (m == p.models.end()) throw Error(q.name+": no .model "+q.model);
        const string& t = m->second.type; const bool ok = q.kind == 'D' ? t == "d" : q.kind == 'Q' ? t == "npn" || t == "pnp" : q.kind == 'J' ? t == "njf" || t == "pjf" : q.kind == 'M' ? t == "nmos" || t == "pmos" : q.kind == 'O' ? t == "opto" || t == "lamp" : q.kind == 'Y' ? t == "ota" : q.kind == 'N' ? t == "counter" || t == "vco" || t == "phase" || t == "nand" : q.kind == 'K' ? t == "core" : q.kind == 'A' ? t == "bbd" || t == "echo" || t == "spring" : t == "triode" || t == "dztriode" || t == "cltriode" || (t == "pentode" && q.kind == 'U');
        if (!ok) throw Error(q.name+": wrong kind of .model "+q.model);
        if (q.kind == 'A' && t == "spring" && (!q.range.empty() || !q.by.empty())) throw Error(q.name+": a spring tank takes its times from its .model");
        if (q.kind == 'A' && t != "spring" && q.range.empty() && q.by.empty()) throw Error(q.name+": write delay=seconds, or min= and max=");
        if (q.kind == 'A' && t == "echo" && q.by.empty()) throw Error(q.name+": an echo needs by=");
        if (q.kind == 'A' && !q.by.empty() && !(m->second.get("scale", 0) > 0)) throw Error(q.name+": by= needs SCALE= in .model "+q.model);
        if (q.kind == 'N' && !q.control.empty() && (t != "counter" || !p.controls[p.control(q.control)].isSwitch())) throw Error(q.name+": only a counter follows a control, and that must be a switch");
        if (q.kind == 'M' && m->second.get("level", 1) != 1) throw Error(q.name+": only LEVEL=1 is possible");
        if (q.kind == 'U' && q.nodes.size() != (t == "pentode" ? 4u : 3u)) throw Error(q.name+(t == "pentode" ? ": write plate grid screen cathode" : ": write plate grid cathode"));
    }
    for (const Part& q : p.parts) for (const string& c : q.coils) if (!p.coil(c)) throw Error(q.name+": no coil called "+c);
    for (const Part& q : p.parts) if (q.kind == 'A' && q.model.empty() && !q.by.empty()) throw Error(q.name+": by= needs a chip");
    for (const auto& [from, to] : renamed) if (!to.second) throw Error("no circuit after .rename "+from+" has a knob of that name");
    for (const Menu& m : p.menus) for (const string& n : m.switches) { Control& c = p.controls[p.control(n)]; if (!c.isSwitch() || c.dip) throw Error("only a .switch can be in a .menu: "+n); if (c.listed) throw Error(n+" is in two menus"); c.listed = true; }
    int loose = 0, k = 0; double y = p.faceH/2-17;
    for (Control& c : p.controls) { if (std::isnan(c.start)) c.start = .5; if (c.listed) continue; if (c.placed) y = std::min(y, c.y-19); else loose++; }
    for (const Menu& m : p.menus) { if (m.placed) y = std::min(y, m.y-19); else loose++; }
    const int wide = loose == 1 ? 1 : loose <= 4 ? 2 : loose <= 9 ? 3 : 4;  // controls without coordinates stand in rows
    auto put = [&](double& cx, double& cy) { const int in = std::min(wide, loose-k/wide*wide); cx = (k%wide-(in-1)/2.)*(p.faceW-4)/wide; cy = y-k/wide*19; k++; };
    for (Control& c : p.controls) if (!c.listed && !c.placed) put(c.x, c.y);
    for (Menu& m : p.menus) { if (!m.placed) put(m.x, m.y); for (const string& n : m.switches) { Control& c = p.controls[p.control(n)]; c.x = m.x; c.y = m.y; } }
    return p;
}

constexpr double SUPPLY_MIN = 0.33, SUPPLY_MAX = 2.0;

// Inspects a parsed Pedal's top-level DC voltage sources to find its nominal supply rail (0 if passive/no supply)
// and returns a copy with supply rails scaled by `scale` in [SUPPLY_MIN, SUPPLY_MAX].
// Subcircuit internal headroom/offset sources, floating drops (<100 V), 0 V current-sense sources, and waveforms are untouched.
// Zener and regulated 5 V rails hold their regulated voltage above dropout and only sag if the scaled main rail drops below them.
inline double supplyAnalyze(const Pedal& p, std::set<string>& sensed, std::set<string>& diodeOnly, double& maxRail) {
    auto gnd = [](const string& n) { const string s = low(n); return s == "0" || s == "gnd"; };
    sensed.clear(); diodeOnly.clear(); maxRail = 0;
    std::map<string, int> touches, diodeTouches;
    for (const Part& q : p.parts) {
        if (q.kind == 'F') sensed.insert(low(q.model));
        if ((q.kind == 'V' || q.kind == 'A') && !q.by.empty()) sensed.insert(low(q.by));
        if (q.kind == 'V' || q.kind == 'K') continue;
        for (const string& n : q.nodes) { const string s = low(n); if (s != "0" && s != "gnd") { touches[s]++; if (q.kind == 'D') diodeTouches[s]++; } }
    }
    for (const auto& [n, c] : touches) if (c > 0 && c == diodeTouches[n]) diodeOnly.insert(n);
    double named9 = 0;
    for (const Part& q : p.parts) {
        if (q.kind != 'V' || !q.wave.empty() || !q.by.empty() || q.value == 0 || q.name.find('.') != string::npos || sensed.count(low(q.name))) continue;
        const bool g0 = gnd(q.nodes[0]), g1 = gnd(q.nodes[1]);
        if (g0 == g1) continue;
        const string other = low(g0 ? q.nodes[1] : q.nodes[0]);
        const double av = std::abs(q.value);
        if (av <= 2.5 && diodeOnly.count(other)) continue;
        maxRail = std::max(maxRail, av);
        const string nm = low(q.name);
        if (nm == "v9" || nm == "vsupply") named9 = av;
    }
    if (maxRail < 4.0) { maxRail = 0; return 0; }
    return named9 > 0 ? named9 : maxRail;
}

inline double supplyNominal(const Pedal& p) {
    std::set<string> sensed, diodeOnly; double maxRail = 0;
    return supplyAnalyze(p, sensed, diodeOnly, maxRail);
}

inline Pedal withSupply(const Pedal& p, double scale) {
    scale = std::clamp(scale, SUPPLY_MIN, SUPPLY_MAX);
    if (std::abs(scale - 1.0) < 1e-9) return p;
    std::set<string> sensed, diodeOnly; double maxRail = 0;
    if (supplyAnalyze(p, sensed, diodeOnly, maxRail) <= 0) return p;
    auto gnd = [](const string& n) { const string s = low(n); return s == "0" || s == "gnd"; };
    Pedal out = p;
    for (Part& q : out.parts) {
        if (q.kind != 'V' || !q.wave.empty() || !q.by.empty() || q.value == 0 || q.name.find('.') != string::npos || sensed.count(low(q.name))) continue;
        const bool g0 = gnd(q.nodes[0]), g1 = gnd(q.nodes[1]);
        const double av = std::abs(q.value);
        if (g0 == g1) {
            if (!g0 && av >= 100.) q.value *= scale;                       // stacked HV supply (e.g. DR201 VHI)
            continue;
        }
        const string other = low(g0 ? q.nodes[1] : q.nodes[0]), nm = low(q.name);
        if (av <= 2.5 && diodeOnly.count(other)) continue;                 // fixed low-voltage clamp offset
        const bool isZener = maxRail >= 8.0 && av < 0.85 * maxRail && (nm.rfind("vz", 0) == 0 || (nm.rfind("vd", 0) == 0 && nm != "vdd") || nm == "vref");
        const bool isReg5 = maxRail >= 8.0 && av <= 6.0 && (other == "v5" || other == "vd" || other == "half" || other == "vpin" || other == "trim" || other == "x7");
        if (isZener) q.value *= std::min(1.0, scale * maxRail / av);
        else if (isReg5) q.value *= std::min(1.0, scale * maxRail / ((other == "v5" || other == "vd") ? av + 1.5 : 6.5));
        else q.value *= scale;
    }
    return out;
}

inline string read(const std::filesystem::path& p) { std::ifstream f(p, std::ios::binary); if (!f) { const auto s = p.filename().u8string(); throw Error("cannot open "+string(s.begin(), s.end())); } string s(std::istreambuf_iterator<char>(f), {}); return s.rfind("\xEF\xBB\xBF", 0) == 0 ? s.substr(3) : s; }

// Finds an .include target: beside the current file first, then in a library/ folder up the tree (e.g. pedals/library/).
inline std::filesystem::path findInclude(const std::filesystem::path& from, const string& name) {
    if (name.empty() || name.find("..") != string::npos || name.find(':') != string::npos || name[0] == '/' || name[0] == '\\')
        throw Error("bad .include path: "+name);
    namespace fs = std::filesystem; std::error_code e;
    const fs::path rel(std::u8string(name.begin(), name.end())), relTxt(std::u8string(name.begin(), name.end())+u8".txt");
    auto pick = [&](const fs::path& dir) -> fs::path {
        if (fs::is_regular_file(dir/rel, e)) return dir/rel;
        if (!rel.has_extension() && fs::is_regular_file(dir/relTxt, e)) return dir/relTxt;
        return {};
    };
    const fs::path base = from.parent_path();
    if (auto f = pick(base); !f.empty()) return f;
    fs::path cur = base;
    for (int up = 0; up < 4; up++) {
        if (auto f = pick(cur/"library"); !f.empty()) return f;
        if (auto f = pick(cur/"pedals"/"library"); !f.empty()) return f;
        const fs::path parent = cur.parent_path(); if (parent == cur) break; cur = parent;
    }
    throw Error("cannot open .include "+name);
}

inline string loadTxt(const std::filesystem::path& p, std::set<string>& seen, int depth) {
    if (depth > 8) throw Error("too many nested .include files");
    namespace fs = std::filesystem; std::error_code e;
    const fs::path norm = fs::weakly_canonical(p, e);
    const auto u8 = (e ? p : norm).u8string();
    seen.insert(low(string(u8.begin(), u8.end())));
    auto netlist = [&](const string& name) { string s = read(p.parent_path()/fs::path(std::u8string(name.begin(), name.end()))); if (s.empty() || s.back() != '\n') s += '\n'; return ".spice \""+name+"\"\n"+s+".endspice\n"; };
    const string s = read(p); string r;
    for (size_t at = 0; at < s.size();) {
        size_t nl = s.find('\n', at); if (nl == string::npos) nl = s.size();
        const string line = s.substr(at, nl-at); at = nl+1;
        const string clean = !line.empty() && line.back() == '\r' ? line.substr(0, line.size()-1) : line;
        const size_t first = clean.find_first_not_of(" \t");
        if (first != string::npos && clean[first] == '.') {
            const string head = low(clean.substr(first, 9));
            if (head == ".circuit ") {
                const vector<string> w = words(clean); if (w.size() != 2 || w[1].empty() || w[1].find_first_of("/\\:") != string::npos) throw Error("write .circuit \"file.cir\", a file in the same folder");
                r += netlist(w[1]); continue;
            }
            if (head == ".include " || head.rfind(".inc ", 0) == 0) {
                const vector<string> w = words(clean); if (w.size() != 2 || w[1].empty()) throw Error("write .include \"file\"");
                const fs::path target = findInclude(p, w[1]);
                const fs::path tn = fs::weakly_canonical(target, e);
                const auto tu8 = (e ? target : tn).u8string();
                const string key = low(string(tu8.begin(), tu8.end()));
                if (seen.count(key)) { r += "* (already included)\n"; continue; }
                const auto fname = target.filename().u8string();
                string inc = loadTxt(target, seen, depth+1); if (!inc.empty() && inc.back() != '\n') inc += '\n';
                r += ".incbegin \""+string(fname.begin(), fname.end())+"\"\n"+inc+".incend\n"; continue;
            }
        }
        r += line; if (nl < s.size()) r += '\n';
    }
    return r;
}

// The text of a pedal with its .circuit and .include files put in their places, so that a saved project holds everything. A netlist alone is a pedal too.
inline string load(const std::filesystem::path& p) {
    if (p.extension() != ".txt") { const auto n = p.filename().u8string(); string s = read(p); if (s.empty() || s.back() != '\n') s += '\n'; return ".spice \""+string(n.begin(), n.end())+"\"\n"+s+".endspice\n"; }
    std::set<string> seen; return loadTxt(p, seen, 0);
}

// Share of the track below the wiper. A and C: 12 % at noon, exponential. L and M: robine-spice's log and antilog, two straight lines that meet at 10 %.
// a and c: 15A and 15C, read off a pot maker's chart (cdn.sparkfun.com/datasheets/Components/General/TAPER.pdf). Nothing changes in the first and last 5 % of the turn.
inline double taper(char t, double x) {
    if (t == 'c') return 1-taper('a', 1-x);
    if (t == 'a') {
        static const double at[][2] = {{.05, 0}, {.178, .022}, {.22, .035}, {.6, .225}, {.644, .271}, {.681, .323}, {.71, .38}, {.9, .95}, {.92, .98}, {.95, 1}};
        if (x <= at[0][0]) return 0; for (int i = 1; i < 10; i++) if (x < at[i][0]) return at[i-1][1]+(at[i][1]-at[i-1][1])*(x-at[i-1][0])/(at[i][0]-at[i-1][0]);
        return 1;
    }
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
        V sum, hold; const V d(x-was);
        for (int k = 0; k < COUNT; k += 4) {
            const V e = V::load(stiff+k), c = V::load(limit+k), f = fma(e, d, V::load(push+k)), g = vmax(-c, vmin(c, f));
            sum = sum+g; hold = hold+(e&equal(f, g));
        }
        slope = hsum(hold)-share; return hsum(sum)-share*x;
    }
    void follow(double x) { for (int k = 0; k < COUNT; k++) push[k] = std::clamp(push[k]+stiff[k]*(x-was), -limit[k], limit[k]); was = x; }
    void rest() { std::fill(push, push+COUNT, 0.); was = 0; }
};

struct Device {
    // D diode: one port. Q bipolar: base-emitter, base-collector. J JFET: gate-source, gate-drain. M MOSFET: gate-source, source-drain, the way its body diode conducts.
    // T, Z, Y triodes of Koren, Dempwolf-Zoelzer, Child-Langmuir: grid-cathode, plate-cathode. N pentode: grid-cathode, screen-cathode, plate-cathode.
    // O light-emitting diode and photocell: anode-cathode, the cell.
    // A transconductance amplifier (OTA): bias pin-negative supply, input-input. The second current is that of the output, which flows elsewhere.
    // R filament or photocell of a lamp: a conductance g that stays during a sample. The least of it, c, is a resistor in the circuit, or a transistor with only a lamp above it would hang in the air.
    // C core: its one port listens to the flux, 1 at the knee, and draws the magnetising current beyond the straight line, and that of its hysteresis.
    char kind; int port; int size() const { return kind == 'D' || kind == 'C' || kind == 'R' ? 1 : kind == 'N' ? 3 : 2; } bool tube() const { return strchr("TZYN", kind) != nullptr; } bool plain() const { return ja.c0 == 0 && tf == 0; }
    double is = 0, nf = VT, nr = VT, bf = 1, br = 1, ivaf = 0, ivar = 0, ikf = 0, ikr = 0, ise = 0, ne = VT, isc = 0, nc = VT, tf = 0, tr = 0, beta = 0, vto = 0, lambda = 0;
    double mu = 0, ex = 1.5, kg1 = 1, kp = 1, kvb = 1, gg = 0, cg = 1, xg = 1.5, g = 0, c = 1, ig0 = 0, kg2 = 1, rgk = 1, vg = 0, kn = 1;
    double turned = 0, near1 = 0, near2 = 0;                               // a pentode: pi/2 if its screen takes what the plate turns away, and how fast that falls with the plate voltage and its square
    // Koren's formula has a pentode's current start all at once at a screen of 0 V if the grid is positive. A tube wired as a triode, whose screen goes down with the plate, then has no solution there. Below SPACE volts the current falls to nothing with the screen instead.
    static constexpr double SPACE = 5;
    double blunt = 1;                                                      // how many times wider than it is a transconductance amplifier is taken, on the way to the resting point
    double spare = GMIN;                                                   // a diode: the conductance across it that keeps the sums finite, less what the circuit has there in its place
    double ra = 1, pa = 1, rb = 0, pb = 1, dark = 0; bool held = false;     // a core: pa half its power less one, ra what the air keeps; a cell: g its conductance; held: it stays during a sample and Cell moves it
    Junction ja, jb; const Friction* friction = nullptr; bool twin = false; // twin: a diode with another just like it across it, the other way round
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
    if (d.kind == 'R') { q[0] = 0; G[0] = d.g-d.c; i[0] = G[0]*v[0]; }
    else if (d.kind == 'C') {                                              // s^p, and a straight line again where only the air is left
        const double x = v[0]*v[0]; double a = 1; if (const int n = (int)d.pa; n == d.pa) for (int k = 0; k < n; k++) a *= x; else a = std::pow(x, d.pa);
        const double c = 1/(1+d.ra*a); q[0] = 0; i[0] = v[0]*a*c; G[0] = a*(2*d.pa+1+d.ra*a)*c*c;
        if (d.friction) { double s; i[0] += d.friction->at(v[0], s); G[0] += s; }
    } else if (d.kind == 'O') {
        const double e = ex(v[0]/d.nf), a = d.is*(e-1); double s = 0; const double c = d.held ? d.g : d.lit(a, s);
        q[0] = 0; i[0] = a+GMIN*v[0]; G[0] = d.is*e/d.nf+GMIN; G[1] = 0; i[1] = c*v[1]; G[2] = s*G[0]*v[1]; G[3] = c;
    } else if (d.kind == 'A') {                                            // a differential pair shares the bias current out: tanh
        const double e = ex(v[0]/d.nf), a = d.is*(e-1), g = d.is*e/d.nf, w = d.blunt*2*VT, t = std::tanh(v[1]/w);
        q[0] = 0; i[0] = a+GMIN*v[0]; G[0] = g+GMIN; G[1] = 0; i[1] = a*t; G[2] = g*t; G[3] = a*(1-t*t)/w;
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
    } else if (d.kind == 'N') {                                            // Koren's pentode; the grid starts to conduct around vg and then is a resistor. Near the cathode's voltage the plate turns electrons away, and the screen takes them
        const double a = v[0]-d.vg, vs = v[1], vp = v[2]; double ig = 0, g = 0, s; if (a > d.kn) { ig = a/d.rgk; g = 1/d.rgk; } else if (a > -d.kn) { ig = (a+d.kn)*(a+d.kn)/(4*d.kn*d.rgk); g = (a+d.kn)/(2*d.kn*d.rgk); }
        const double is = raise(vs/d.mu+v[0], d.ex, s)/d.kg2; s /= d.kg2; double ip = 0, pg = 0, ps = 0, pp = 0, it = 0, tg = 0, ts = 0, tp = 0;
        if (vs > 0) {
            const double vb = std::max(vs, d.SPACE), z = d.kp*(1/d.mu+v[0]/vb), sp = softplus(z), sg = sigmoid(z), low = std::max(vp, 0.), x = low/d.kvb, shape = std::atan(x), f = 1/(1+low*(d.near1+low*d.near2)), share = d.turned*f; double t; const double all = 2/d.kg1*raise(vs/d.kp*sp, d.ex, t); t *= 2/d.kg1;
            pg = t*sg*(vs/vb); ps = t*(sp/d.kp-(vs > d.SPACE ? sg*v[0]/vs : 0)); it = all*share; tg = pg*share; ts = ps*share; ip = all*shape; pg *= shape; ps *= shape; if (vp > 0) { pp = all/(d.kvb*(1+x*x)); tp = -it*f*(d.near1+2*low*d.near2); }
        }
        i[0] = ig+GMIN*v[0]; i[1] = is+it+GMIN*vs; i[2] = ip+GMIN*vp; G[0] = g+GMIN; G[1] = G[2] = 0; G[3] = s+tg; G[4] = s/d.mu+ts+GMIN; G[5] = tp; G[6] = pg; G[7] = ps; G[8] = pp+GMIN; q[0] = 0;
    } else if (d.kind == 'T') {                                            // Koren's triode, with a smooth 3/2-power grid current
        const double vp = std::max(v[1], 0.), w = std::sqrt(d.kvb+vp*vp), z = d.kp*(1/d.mu+v[0]/w), sp = softplus(z), sg = sigmoid(z);
        const double e1 = vp/d.kp*sp, dg = vp*sg/w, dp = v[1] > 0 ? sp/d.kp-vp*sg*v[0]*vp/(w*w*w) : 0;
        const double pw = e1 > 0 ? std::pow(e1, d.ex-1) : 0, k = 2/d.kg1, ip = k*pw*e1, s = k*d.ex*pw;
        const double c = softplus(d.cg*v[0])/d.cg, pg = std::pow(c, d.xg-1);
        i[0] = d.gg*pg*c+GMIN*v[0]; i[1] = ip+GMIN*v[1]; G[0] = d.gg*d.xg*pg*sigmoid(d.cg*v[0])+GMIN; G[1] = 0; G[2] = s*dg; G[3] = s*dp+GMIN; q[0] = 0;
    } else {
        const double e = ex(v[0]/d.nf), f = d.twin ? ex(-v[0]/d.nf) : 1, g = d.is*(d.twin ? e+f : e)/d.nf, leak = d.twin ? d.spare+GMIN : d.spare; i[0] = d.is*(e-f)+leak*v[0]; G[0] = g+leak;
        d.ja.at(v[0], q[0], H[0]); if (d.twin) { double p, c; d.ja.at(-v[0], p, c); q[0] -= p; H[0] += c; } if (d.tf != 0) { q[0] += d.tf*d.is*(e-f); H[0] += d.tf*g; }
    }
}

// --- Parts four at a time -------------------------------------------------------------------------
// A V holds the same junction of four equal parts, or in stereo of two of them on the left and on the right. A pack has one vector for every junction of its part,
// from vector `at` on; a spare place holds a part that does nothing. The equations are those of device() above, but a charge counts as the current that builds
// it up within a step, and is in i and G already: i = current(v)+q(v)-past, with what `past` keeps of the steps before.
struct alignas(32) Quad { double x[4]; Quad(double a = 0) : x{a, a, a, a} {} operator V() const { return V::load(x); } void set(int l, int sides, double a) { for (int s = 0; s < sides; s++) x[l*sides+s] = a; } };

struct Depletion {                                                         // the charge of four pn junctions; above fc*vj it is a parabola a+b*u+c*u*u
    Quad vj = 1, m = -.5, e = .5, q0, c0, a, b, c; bool any = false, half = true;
    void set(int l, int n, const Junction& s, double kq) {
        if (s.c0 == 0) return; any = true; half &= s.m == .5;
        const double x = s.fc*s.vj, k = kq*s.c0; vj.set(l, n, 1/s.vj); m.set(l, n, -s.m); e.set(l, n, x); q0.set(l, n, s.vj*k/(1-s.m)); c0.set(l, n, k);
        a.set(l, n, k*(s.f1-(s.f3*x+s.m/(2*s.vj)*x*x)/s.f2)); b.set(l, n, k*s.f3/s.f2); c.set(l, n, k*s.m/(2*s.vj)/s.f2);
    }
    PEDAL_INLINE void at(V u, V& q, V& dq) const {
        if (!any) { q = dq = 0.; return; }
        const V x = vmax(V(1.)-u*vj, 1e-3), s = half ? V(1.)/vsqrt(x) : vexp(m*vlog(x)), low = less(u, e);
        q = pick(low, q0*(V(1.)-x*s), fma(fma(c, u, b), u, a)); dq = pick(low, c0*s, fma(V(c)+c, u, b));
    }
};

// What answers to the junction voltages: w[0..count) are the slopes of one current against the voltages from vector `from` on. The current flows in junction `drive`,
// and h times as much in the next one.
struct Pack { int at = 0, n = 0, active = 0; template<class F> PEDAL_INLINE void twos(F&&) const {} };

struct alignas(32) Diodes : Pack {
    Quad is, k = 1/VT, tt, leak = GMIN; Depletion c; V G, H; bool plain = true;           // plain: no charges, as in the limits of an op-amp
    void add(const Device& d, int l, int n, double kq) { plain &= d.plain(); is.set(l, n, d.is); leak.set(l, n, d.twin ? d.spare+GMIN : d.spare); k.set(l, n, 1/d.nf); tt.set(l, n, kq*d.tf); c.set(l, n, d.ja, kq); }
    void run(const V* v, const V* past, V* i, V* q) {
        const V u = v[at]; if (plain && !(bits(less(-45., u*k)) & active)) { i[at] = fma(leak, u, -V(is)); G = leak; return; }   // far from conducting
        const V e = V(is)*vexp(vmin(u*k, 100.)), f = e-is, g = e*k; if (plain) { i[at] = fma(leak, u, f); G = g+leak; return; } V Q, D; c.at(u, Q, D); H = fma(tt, g, D); q[at] = Q = fma(tt, f, Q); i[at] = fma(leak, u, f)+Q-past[at]; G = g+leak+H;
    }
    PEDAL_INLINE void carry(const V* dv, V* i, V* q) const { i[at] = fma(G, dv[at], i[at]); q[at] = fma(H, dv[at], q[at]); }
    PEDAL_INLINE void slope(const V* dv, V* o) const { o[at] = G*dv[at]; }
    template<class F> PEDAL_INLINE void ones(F&& f) const { f(&G, std::integral_constant<int, 1>{}, at, at, nullptr); }
};

struct alignas(32) Twins : Diodes {                                        // two equal diodes back to back, as in a clipper
    void run(const V* v, const V* past, V* i, V* q) {
        const V u = v[at], e = vexp(vmax(vmin(u*k, 100.), -100.)), b = V(1.)/e, f = V(is)*(e-b), g = V(is)*k*(e+b); if (plain) { i[at] = fma(leak, u, f); G = g+leak; return; } V Q, D, P, E; c.at(u, Q, D); c.at(-u, P, E);
        H = fma(tt, g, D+E); q[at] = Q = fma(tt, f, Q-P); i[at] = fma(leak, u, f)+Q-past[at]; G = g+leak+H;
    }
};

// Two junctions that feel each other: G = (1 h)'*(G0 G1)+(0 1)'*(0 s). The second current of its own is only there when both junctions conduct.
struct alignas(32) Coupled : Pack {
    V G[4], H[3], h, s;
    PEDAL_INLINE void split() { h = G[2]/G[0]; s = G[3]-G[1]*h; }
    PEDAL_INLINE void carry(const V* dv, V* i, V* q) const {
        const V a = dv[at], b = dv[at+1]; i[at] = i[at]+G[0]*a+G[1]*b; i[at+1] = i[at+1]+G[2]*a+G[3]*b; q[at] = q[at]+H[0]*a+H[1]*b; q[at+1] = q[at+1]+H[2]*b;
    }
    PEDAL_INLINE void slope(const V* dv, V* o) const { const V a = dv[at], b = dv[at+1]; o[at] = fma(G[0], a, G[1]*b); o[at+1] = fma(G[2], a, G[3]*b); }
    template<class F> PEDAL_INLINE void ones(F&& f) const { f(&s, std::integral_constant<int, 1>{}, at+1, at+1, nullptr); }
    template<class F> PEDAL_INLINE void twos(F&& f) const { f(G, std::integral_constant<int, 2>{}, at, at, &h); }
};

struct alignas(32) Bipolars : Coupled {
    Quad is, nf = 1/VT, nr = 1/VT, bf = 1, br = 1, ivaf, ivar, ikf, ikr, ise, ne = 1/VT, isc, nc = 1/VT, tf, tr; Depletion ja, jb; bool leak = false;
    void add(const Device& d, int l, int n, double kq) {
        is.set(l, n, d.is); nf.set(l, n, 1/d.nf); nr.set(l, n, 1/d.nr); bf.set(l, n, 1/d.bf); br.set(l, n, 1/d.br); ivaf.set(l, n, d.ivaf); ivar.set(l, n, d.ivar); ikf.set(l, n, d.ikf); ikr.set(l, n, d.ikr);
        ise.set(l, n, d.ise); ne.set(l, n, 1/d.ne); isc.set(l, n, d.isc); nc.set(l, n, 1/d.nc); tf.set(l, n, kq*d.tf); tr.set(l, n, kq*d.tr); leak |= d.ise != 0 || d.isc != 0; ja.set(l, n, d.ja, kq); jb.set(l, n, d.jb, kq);
    }
    void run(const V* v, const V* past, V* i, V* q) {
        const V v0 = v[at], v1 = v[at+1], one = 1., g = GMIN, Is = is, kf = nf, kr = nr, u1 = v1*kr;
        const V ef = vexp(vmin(v0*kf, 60.)), er = (bits(less(-45., u1)) & active) ? vexp(vmin(u1, 60.)) : V(0.);
        const V f = Is*(ef-one), r = Is*(er-one), gf = Is*ef*kf, gr = Is*er*kr;
        const V inv_q1 = one-v1*ivaf-v0*ivar, q1 = one/inv_q1, qq = q1*q1, w = vsqrt(vmax(one+V(4.)*(f*ikf+r*ikr), 1e-12)), y = (one+w)*V(.5), k = q1/w;
        const V da = qq*ivar*y+k*gf*ikf, db = qq*ivaf*y+k*gr*ikr, iqb = inv_q1/y, t = (f-r)*iqb, ta = (gf-t*da)*iqb, tb = -(gr+t*db)*iqb;
        V be = f*bf, gbe = gf*bf, bc = r*br, gbc = gr*br;
        if (leak) { const V a = V(ise)*vexp(vmin(v0*ne, 60.)), b = V(isc)*vexp(vmin(v1*nc, 60.)); be = be+a-ise; gbe = gbe+a*ne; bc = bc+b-isc; gbc = gbc+b*nc; }
        V Q[2], C[2]; ja.at(v0, Q[0], C[0]); jb.at(v1, Q[1], C[1]); const V T = pick(less(0., v0), tf, 0.)*iqb;
        Q[0] = fma(T, f, Q[0]); Q[1] = fma(tr, r, Q[1]); H[0] = fma(T, fnma(f*da, iqb, gf), C[0]); H[1] = -T*f*db*iqb; H[2] = fma(tr, gr, C[1]); q[at] = Q[0]; q[at+1] = Q[1];
        i[at] = t+be+g*v0+Q[0]-past[at]; i[at+1] = bc-t+g*v1+Q[1]-past[at+1]; G[0] = ta+gbe+g+H[0]; G[1] = tb+H[1]; G[2] = -ta; G[3] = gbc-tb+g+H[2]; split();
    }
};

struct alignas(32) Jfets : Coupled {
    Quad is, k = 1/VT, beta, vto, lambda; Depletion ja, jb;
    void add(const Device& d, int l, int n, double kq) { is.set(l, n, d.is); k.set(l, n, 1/d.nf); beta.set(l, n, d.beta); vto.set(l, n, d.vto); lambda.set(l, n, d.lambda); ja.set(l, n, d.ja, kq); jb.set(l, n, d.jb, kq); }
    void run(const V* v, const V* past, V* i, V* q) {
        const V v0 = v[at], v1 = v[at+1], g = GMIN, u0 = v0*k, u1 = v1*k, back = less(v0, v1);
        const V es = (bits(less(-45., u0)) & active) ? V(is)*vexp(vmin(u0, 100.)) : V(0.), ed = (bits(less(-45., u1)) & active) ? V(is)*vexp(vmin(u1, 100.)) : V(0.);
        const V u = vabs(v0-v1), x = vmax(vmax(v0, v1)-vto, 0.), y = vmin(x, u), b = V(beta)*fma(lambda, u, 1.), z = y*(x+x-y), gm = V(2.)*b*y, gds = V(2.)*b*(x-y)+V(lambda)*beta*z, id = b*z, all = gm+gds;
        const V a = pick(back, gds, all), c = pick(back, all, gds), s = pick(back, -id, id); V Q[2]; ja.at(v0, Q[0], H[0]); jb.at(v1, Q[1], H[2]); H[1] = 0.; q[at] = Q[0]; q[at+1] = Q[1];
        i[at] = s+es-is+g*v0+Q[0]-past[at]; i[at+1] = ed-is-s+g*v1+Q[1]-past[at+1]; G[0] = a+es*k+g+H[0]; G[1] = -c; G[2] = -a; G[3] = c+ed*k+g+H[2]; split();
    }
};

struct alignas(32) Mosfets : Pack {                                        // SPICE level 1; drain and source trade places when the voltage reverses
    Quad is, k = 1/VT, beta, vto, lambda; Depletion jb; V G[3], H; bool body = false;
    void add(const Device& d, int l, int n, double kq) { is.set(l, n, d.is); k.set(l, n, 1/d.nf); beta.set(l, n, d.beta); vto.set(l, n, d.vto); lambda.set(l, n, d.lambda); body |= d.is != 0; jb.set(l, n, d.jb, kq); }
    void run(const V* v, const V* past, V* i, V* q) {
        const V v0 = v[at], v1 = v[at+1], g = GMIN, none = 0., rev = less(none, v1), u = vabs(v1);
        const V x = vmax(pick(rev, v0+v1, v0)-vto, none), y = vmin(x, u), b = V(beta)*fma(lambda, u, 1.), z = y*(x+x-y);
        const V gm = V(2.)*b*y, gds = V(2.)*b*(x-y)+V(lambda)*beta*z, id = b*z;
        const V u1 = v1*k, e = body && (bits(less(-45., u1)) & active) ? V(is)*vexp(vmin(u1, 100.)) : none;
        V Q; jb.at(v1, Q, H); q[at+1] = Q;
        i[at] = g*v0; G[0] = g; i[at+1] = pick(rev, id, -id)+e-is+g*v1+Q-past[at+1]; G[1] = pick(rev, gm, -gm); G[2] = pick(rev, gm+gds, gds)+e*k+g+H;
    }
    PEDAL_INLINE void carry(const V* dv, V* i, V* q) const { const V a = dv[at], b = dv[at+1]; i[at] = i[at]+G[0]*a; i[at+1] = i[at+1]+G[1]*a+G[2]*b; q[at+1] = q[at+1]+H*b; }
    PEDAL_INLINE void slope(const V* dv, V* o) const { const V a = dv[at], b = dv[at+1]; o[at] = G[0]*a; o[at+1] = fma(G[1], a, G[2]*b); }
    template<class F> PEDAL_INLINE void ones(F&& f) const { f(G, std::integral_constant<int, 1>{}, at, at, nullptr); }
    template<class F> PEDAL_INLINE void twos(F&& f) const { f(G+1, std::integral_constant<int, 2>{}, at, at+1, nullptr); }
};

// Cubic Hermite table for f(z) = (log(1+exp(z)))^p and its derivative on [ZLO, ZHI], shared across triode packs with the same exponent p.
struct alignas(32) PowTab {
    static constexpr int N = 256;
    static constexpr double ZLO = -18., ZHI = 38., H = (ZHI-ZLO)/N, INVH = N/(ZHI-ZLO);
    alignas(32) double a0[N+1], a1[N+1], a2[N+1], a3[N+1]; double p = 0;
    explicit PowTab(double ex) : p(ex) {
        auto eval = [&](double z, double& f, double& df) {
            const double e = z > 40 ? 0 : std::exp(z), sp = z > 40 ? z : std::log1p(e), sg = z > 40 ? 1 : e/(1+e);
            if (sp < 1e-30) { f = df = 0; return; }
            const double pm = std::pow(sp, p-1); f = pm*sp; df = p*pm*sg;
        };
        for (int k = 0; k <= N; k++) {
            double f0, d0, f1, d1; eval(ZLO+k*H, f0, d0); eval(ZLO+(k+1)*H, f1, d1); d0 *= H; d1 *= H;
            a0[k] = f0; a1[k] = d0; a2[k] = 3*(f1-f0)-2*d0-d1; a3[k] = 2*(f0-f1)+d0+d1;
        }
    }
    PEDAL_INLINE V run(V z, V c, V k, V& slope) const {
        const V u = vmin(vmax((z-V(ZLO))*V(INVH), 0.), double(N)-1e-9), iu = vfloor(u), t = u-iu;
        const Index idx = toIndex(iu);
        const V c0 = gather(a0, idx), c1 = gather(a1, idx), c2 = gather(a2, idx), c3 = gather(a3, idx);
        slope = k*c*fma(fma(V(3.)*c3, t, V(2.)*c2), t, c1)*V(INVH);
        return k*fma(fma(fma(c3, t, c2), t, c1), t, c0);
    }
};

// Triodes of Dempwolf and Zoelzer. No charges: the capacitances of a tube are ordinary capacitors.
struct alignas(32) Triodes : Pack {
    Quad cg = 1, xg = 1, xgm1, gg, ig0, c = 1, ex = 1, exm1, g, mu = 1; V G[3];   // the grid against itself; the plate against the grid and itself
    const PowTab *tabK = nullptr, *tabG = nullptr; double pK = 0, pG = 0; bool sameK = true, sameG = true;
    void add(const Device& d, int l, int n, double) {
        cg.set(l, n, d.cg); xg.set(l, n, d.xg); xgm1.set(l, n, d.xg-1); gg.set(l, n, d.gg/std::pow(d.cg, d.xg)); ig0.set(l, n, d.ig0);
        c.set(l, n, d.c); ex.set(l, n, d.ex); exm1.set(l, n, d.ex-1); g.set(l, n, d.g/std::pow(d.c, d.ex)); mu.set(l, n, 1/d.mu);
        if (l == 0) { pK = d.ex; pG = d.xg; } else { sameK &= pK == d.ex; sameG &= pG == d.xg; }
    }
    static PEDAL_INLINE V power(V z, V c, V pm1, V p, V k, V& slope) {    // k*(log(1+exp(z)))^p (with k already divided by c^p) and its slope against z/c
        const V one = 1., e = vexp(vmin(z, 40.)), sp = vmax(pick(less(40., z), z, vlog(one+e)), 1e-30), pm = k*vexp(pm1*vlog(sp)); slope = (p*c*pm*e)/(one+e); return pm*sp;
    }
    void run(const V* v, const V*, V* i, V*) {
        const V v0 = v[at], v1 = v[at+1], leak = GMIN, zg = v0*cg, zk = V(c)*fma(v1, mu, v0); V sg = 0., sk = 0.;
        V ig;
        if (!(bits(less(PowTab::ZLO, zg)) & active)) ig = ig0;
        else if (tabG && bits(less(zg, V(PowTab::ZHI-.1))) == 15) ig = tabG->run(zg, cg, gg, sg)+ig0;
        else ig = power(zg, cg, xgm1, xg, gg, sg)+ig0;
        V ik;
        if (!(bits(less(PowTab::ZLO, zk)) & active)) ik = 0.;
        else if (tabK && bits(less(zk, V(PowTab::ZHI-.1))) == 15) ik = tabK->run(zk, c, g, sk);
        else ik = power(zk, c, exm1, ex, g, sk);
        i[at] = fma(leak, v0, ig); i[at+1] = fma(leak, v1, ik-ig); G[0] = sg+leak; G[1] = sk-sg; G[2] = fma(sk, mu, leak);
    }
    PEDAL_INLINE void carry(const V* dv, V* i, V*) const { const V a = dv[at], b = dv[at+1]; i[at] = i[at]+G[0]*a; i[at+1] = i[at+1]+G[1]*a+G[2]*b; }
    PEDAL_INLINE void slope(const V* dv, V* o) const { const V a = dv[at], b = dv[at+1]; o[at] = G[0]*a; o[at+1] = fma(G[1], a, G[2]*b); }
    template<class F> PEDAL_INLINE void ones(F&& f) const { f(G, std::integral_constant<int, 1>{}, at, at, nullptr); }
    template<class F> PEDAL_INLINE void twos(F&& f) const { f(G+1, std::integral_constant<int, 2>{}, at, at+1, nullptr); }
};

struct alignas(32) Korens : Triodes {                                      // Koren's: c is his kp, g is 2/kg1
    Quad kvb = 1, ic = 1;
    void add(const Device& d, int l, int n, double) { cg.set(l, n, d.cg); xg.set(l, n, d.xg); xgm1.set(l, n, d.xg-1); gg.set(l, n, d.gg/std::pow(d.cg, d.xg)); c.set(l, n, d.kp); ic.set(l, n, 1/d.kp); ex.set(l, n, d.ex); exm1.set(l, n, d.ex-1); g.set(l, n, 2/d.kg1); mu.set(l, n, 1/d.mu); kvb.set(l, n, d.kvb); }
    void run(const V* v, const V*, V* i, V*) {
        const V v0 = v[at], v1 = v[at+1], one = 1., none = 0., leak = GMIN, vp = vmax(v1, 0.), w = one/vsqrt(fma(vp, vp, kvb)), t = v0*w, z = V(c)*(t+mu), zg = v0*cg;
        V sg = 0.; const V ig = (bits(less(-18., zg)) & active) ? power(zg, cg, xgm1, xg, gg, sg) : V(0.);
        const V e = vexp(vmin(z, 40.)), sp = pick(less(40., z), z, vlog(one+e))*ic, on = e/(one+e)*vp*w, y = vmax(vp*sp, 1e-30);
        const V pm = pick(less(none, v1), V(g)*vexp(V(exm1)*vlog(y)), none), ip = pm*y, s = V(ex)*pm;
        i[at] = fma(leak, v0, ig); i[at+1] = fma(leak, v1, ip); G[0] = sg+leak; G[1] = s*on; G[2] = fma(s, sp-on*t*vp*w, leak);
    }
};

struct alignas(32) Pentodes : Pack {                                       // Koren's, with a screen that takes what the plate turns away
    Quad mu = 1, ex = 1, exm1, k1, k2, kp = 1, ikp = 1, kvb = 1, rgk, vg, kn = 1, r2w, turned, near1, near2; V G[7];   // the grid; the screen against grid, screen and plate; the plate against the same
    void add(const Device& d, int l, int n, double) { mu.set(l, n, 1/d.mu); ex.set(l, n, d.ex); exm1.set(l, n, d.ex-1); k1.set(l, n, 2/d.kg1); k2.set(l, n, 1/d.kg2); kp.set(l, n, d.kp); ikp.set(l, n, 1/d.kp); kvb.set(l, n, 1/d.kvb); rgk.set(l, n, 1/d.rgk); vg.set(l, n, d.vg); kn.set(l, n, d.kn); r2w.set(l, n, .5/(d.rgk*d.kn)); turned.set(l, n, d.turned); near1.set(l, n, d.near1); near2.set(l, n, d.near2); }
    void run(const V* v, const V*, V* i, V*) {
        const V u0 = v[at], u1 = v[at+1], u2 = v[at+2], one = 1., none = 0., leak = GMIN, m = mu, p = ex, pm1 = exm1, r = rgk, w = kn;
        const V a = u0-vg, b = vmax(a+w, 0.), h = b*r2w, on = less(w, a), ig = pick(on, a*r, V(.5)*b*h), gg = pick(on, r, h);
        const V x = fma(u1, m, u0); V is = 0., gs = 0.;
        if (bits(less(none, x)) & active) { const V xs = vmax(x, 1e-30), pm = pick(less(none, x), V(k2)*vexp(pm1*vlog(xs)), none); is = pm*xs; gs = p*pm; }
        const V vs = vmax(u1, 0.), vb = vmax(u1, Device::SPACE), vp = vmax(u2, 0.), t = u0/vb, z = V(kp)*(m+t), e = vexp(vmin(z, 40.)), sp = pick(less(40., z), z, vlog(one+e))*ikp, sg = e/(one+e);
        const V y = vmax(vs*sp, 1e-30), pm = pick(less(none, u1), k1, none)*vexp(pm1*vlog(y)), all = pm*y, s = vp*kvb, shape = vatan(s), high = less(none, u2);
        const V f = one/fma(fma(near2, vp, near1), vp, one), share = f*turned, it = all*share, dg = p*pm*sg*(vs/vb), ds = p*pm*(sp-pick(less(Device::SPACE, u1), sg*t, none));
        i[at] = fma(leak, u0, ig); i[at+1] = fma(leak, u1, is+it); i[at+2] = fma(leak, u2, all*shape);
        G[0] = gg+leak; G[1] = fma(dg, share, gs); G[2] = fma(gs, m, leak)+ds*share; G[3] = pick(high, -it*f*fma(V(near2)+near2, vp, near1), none); G[4] = dg*shape; G[5] = ds*shape; G[6] = pick(high, all*kvb/fma(s, s, one), none)+leak;
    }
    PEDAL_INLINE void carry(const V* dv, V* i, V*) const { const V a = dv[at], b = dv[at+1], c = dv[at+2]; i[at] = i[at]+G[0]*a; i[at+1] = i[at+1]+G[1]*a+G[2]*b+G[3]*c; i[at+2] = i[at+2]+G[4]*a+G[5]*b+G[6]*c; }
    PEDAL_INLINE void slope(const V* dv, V* o) const { const V a = dv[at], b = dv[at+1], c = dv[at+2]; o[at] = G[0]*a; o[at+1] = fma(G[1], a, fma(G[2], b, G[3]*c)); o[at+2] = fma(G[4], a, fma(G[5], b, G[6]*c)); }
    template<class F> PEDAL_INLINE void ones(F&& f) const { f(G, std::integral_constant<int, 1>{}, at, at, nullptr); }
    template<class F> PEDAL_INLINE void threes(F&& f) const { for (int k : {1, 2}) f(G+3*k-2, std::integral_constant<int, 3>{}, at, at+k, nullptr); }
};

struct alignas(32) Amplifiers : Pack {                                     // transconductance amplifiers: the bias pin; the output against the bias and the inputs
    Quad is, k = 1/(2*VT); V G[3];
    void add(const Device& d, int l, int n, double) { is.set(l, n, d.is); k.set(l, n, 1/d.nf); }
    void run(const V* v, const V*, V* i, V*) {
        const V v0 = v[at], one = 1., w = 1/(2*VT), e = V(is)*vexp(vmin(v0*k, 100.)), a = e-is, g = e*k, y = vexp(vmax(vmin(v[at+1]*(w+w), 100.), -100.)), t = (y-one)/(y+one);
        i[at] = fma(GMIN, v0, a); i[at+1] = a*t; G[0] = g+V(GMIN); G[1] = g*t; G[2] = a*w*(one-t*t);
    }
    PEDAL_INLINE void carry(const V* dv, V* i, V*) const { const V a = dv[at], b = dv[at+1]; i[at] = i[at]+G[0]*a; i[at+1] = i[at+1]+G[1]*a+G[2]*b; }
    PEDAL_INLINE void slope(const V* dv, V* o) const { const V a = dv[at], b = dv[at+1]; o[at] = G[0]*a; o[at+1] = fma(G[1], a, G[2]*b); }
    template<class F> PEDAL_INLINE void ones(F&& f) const { f(G, std::integral_constant<int, 1>{}, at, at, nullptr); }
    template<class F> PEDAL_INLINE void twos(F&& f) const { f(G+1, std::integral_constant<int, 2>{}, at, at+1, nullptr); }
};

// Whatever is rare is worked out one by one: cores, filaments and their photocells, or else Child and Langmuir's triodes and photocells, whose first current does not mind the second voltage.
struct alignas(32) Others : Pack {
    Device d[4] = {}; int size = 0; double kq = 0; V G[3] = {}, H = 0.; bool resistors = true;
    void add(const Device& x, int l, int n, double k) { size = x.size(); kq = k; resistors &= x.kind == 'R'; for (int s = 0; s < n; s++) { d[l*n+s] = x; d[l*n+s].held = x.kind == 'O'; } }
    void run(const V* v, const V* past, V* i, V* q) {
        if (resistors) { Quad g; for (int l = 0; l < 4; l++) g.x[l] = d[l].kind ? d[l].g-d[l].c : 0.; G[0] = g; i[at] = G[0]*v[at]; return; }
        const double *a = (const double*)(v+at), *b = a+4; Quad I[2], Q, g[3], h;
        for (int l = 0; l < 4; l++) if (d[l].kind) {
            const double u[2] = {a[l], size > 1 ? b[l] : 0}; double j[2] = {}, G[4] = {}, c[2] = {}, H[4] = {}; pedal::device(d[l], u, j, G, c, H);
            I[0].x[l] = j[0]; g[0].x[l] = G[0]; if (size > 1) { Q.x[l] = kq*c[1]; h.x[l] = kq*H[3]; I[1].x[l] = j[1]+Q.x[l]; g[1].x[l] = G[2]; g[2].x[l] = G[3]+h.x[l]; }
        }
        i[at] = I[0]; G[0] = g[0]; if (size > 1) { i[at+1] = V(I[1])-past[at+1]; q[at+1] = Q; G[1] = g[1]; G[2] = g[2]; H = h; }
    }
    PEDAL_INLINE void carry(const V* dv, V* i, V* q) const { i[at] = i[at]+G[0]*dv[at]; if (size > 1) { i[at+1] = i[at+1]+G[1]*dv[at]+G[2]*dv[at+1]; q[at+1] = q[at+1]+H*dv[at+1]; } }
    PEDAL_INLINE void slope(const V* dv, V* o) const { o[at] = G[0]*dv[at]; if (size > 1) o[at+1] = fma(G[1], dv[at], G[2]*dv[at+1]); }
    template<class F> PEDAL_INLINE void ones(F&& f) const { f(G, std::integral_constant<int, 1>{}, at, at, nullptr); }
    template<class F> PEDAL_INLINE void twos(F&& f) const { if (size > 1) f(G+1, std::integral_constant<int, 2>{}, at, at+1, nullptr); }
};

// --- Delay lines, delay chips and oscillators: voltages known before the circuit is solved ---------
struct Wave {                                                              // SIN: offset, peak, phase. PULSE: low, high, then rise, width and fall as parts of the period
    int source, control; double lo, hi; vector<double> shape; double phase = 0, speed = 0, rate = 0; int tap = -1;   // tap: the current that sets the frequency, lo hertz for one ampere
    double at(double t) const {
        const double* s = shape.data(); if (s[0] == 0) return s[1]+s[2]*std::sin(6.283185307179586*(t+s[3]));
        return t < s[3] ? s[1]+(s[2]-s[1])*t/s[3] : t < s[3]+s[4] ? s[2] : t < s[3]+s[4]+s[5] ? s[2]-(s[2]-s[1])*(t-s[3]-s[4])/s[5] : s[1];
    }
    void swept(double x) { speed = std::min(lo*std::abs(x)/rate, .5); }
    double rest() const { return shape[0] == 0 ? at(0) : shape[1]; }
    double next() { const double x = at(phase); phase += speed; phase -= std::floor(phase); return x; }
};

// A delay line, ideal or a chip. The ideal one is robine-spice's: any delay, read between its samples. A chip is a row of cells that hold one sample
// each and move on by one at every tick of a clock, a bucket brigade or the memory of a digital echo chip. The clock sets the delay: slow means long, a
// coarse staircase and mirrored treble, and what is inside comes out at the new speed when it changes.
struct Line {
    static constexpr int TICKS = 32;                                       // most ticks in one step
    int source, tap, sweep = -1, control = -1; bool by = false, oneway = false; double lo = 0, hi = 0;   // tap, sweep: which voltage goes in and which moves the delay; by: tap `sweep` is a current that sets it; oneway: only one that the chip gives counts, and pushed back it stops the clock
    double target = 0, current = 0, bend = 1, stretch = 0, rate = 0; vector<double> ring; size_t mask = 0, at = 0;
    int cells = 0, terms = 1, ticks = 0; double full = 1e9, k2 = 0, k3 = 0, k3s = 0, gain = 1, base = 0, scale = 0, longest = 0, left[12] = {1};
    double phase = 0, held = 0, before = 0, mid = 0, when[TICKS] = {}; double fixed = -1, share[4] = {}; size_t back = 0;   // the delay that share and back are for: what each of four samples counts, and where they start
    void open(double r) {
        rate = r; size_t n = 1; const double need = cells ? cells+2.*TICKS+12 : std::ceil(hi*rate)+8; while (n < need) n *= 2; ring.assign(n+3, 0); mask = n-1; fixed = -1;   // the first three once more at the end, so that four in a row can be read anywhere
        stretch = hi > lo ? std::log(hi/lo) : 0; longest = cells ? 1e12 : (double)n-4;
    }
    void chip(const Model& m, const string& name) {
        const bool echo = m.type == "echo"; oneway = echo; cells = (int)std::lround(echo ? m.get("cells", 44000) : m.get("stages", 1024)/2); if (cells < 64 || cells > 1<<20) throw Error(name+": 128 to two million stages");   // two buckets per sample
        full = m.get("full", 1e9); k2 = m.get("k2", 0); k3 = m.get("k3", 0); k3s = m.get("k3s", 0); gain = m.get("gain", 1); base = m.get("base", 0); scale = m.get("scale", 0);
        const double a = m.get("smear", 0); if (a < 0 || a > 3) throw Error(name+": smear must be 0 to 3"); double w = std::exp(-a), sum = 0; terms = 0;   // what every bucket leaves behind for the next sample, summed over the chip
        do { left[terms] = w; sum += w; w *= a/++terms; } while (terms < 12 && sum < .9995); for (int k = 0; k < terms; k++) left[k] /= sum;
    }
    void set(double seconds) { target = std::clamp(seconds*rate, std::max(1., cells/(TICKS-1.)), longest); }
    void turn(double knob) { set(control < 0 ? lo : lo*std::exp(stretch*knob)); }
    void swept(double x) { if (by) { set(base+scale/std::max(oneway ? -x : std::abs(x), 1e-9)); current = target; } else bend = std::exp(stretch*x); }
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
        if (d != fixed) {                                                  // third order through four samples, or a straight line where the next sample is not there yet
            fixed = d; const double whole = std::floor(d), f = d-whole, p = 1+f, b = p-2, c = p-3; back = (size_t)whole+2;
            if (whole < 2) { share[0] = 0; share[1] = f; share[2] = 1-f; share[3] = 0; } else { share[0] = p*f*b/6; share[1] = -p*f*c/2; share[2] = p*b*c/2; share[3] = -f*b*c/6; }
        }
        return hsum(V::any(share)*V::any(ring.data()+(at-back&mask)));
    }
    void write(double x) {
        if (!cells) { const size_t k = at++&mask; ring[k] = x; if (k < 3) ring[k+mask+1] = x; return; }
        const double k = k3+k3s*current/rate; for (int e = 0; e < ticks; e++) { const double u = std::clamp(before+(x-before)*when[e]-mid, -full, full); ring[at++&mask] = mid+gain*u*(1-u*(k2+u*k)); }
        before = x;
    }
};

// A spring reverb tank: two helical springs in parallel, packed four-wide with both stereo sides in one V (lanes 0,1 left; 2,3 right).
// Follows Valimaki, Parker and Abel (JAES 2010): each spring passes through a DC blocker, loop damping, M nested interpolated stretched allpass sections (ISAF, exact unity magnitude),
// one-way/return delay with allpass ripple/pre-echo diffusion, and a 4th-order Butterworth lowpass above the transition frequency FC, plus an optional high-frequency metallic chirp.
// Runs at ~44.1-48 kHz (every `sub` internal steps) with averaged input and linearly interpolated output.
struct alignas(32) Spring {
    static constexpr int MHF = 60;
    int source = 0, tap = 0, sub = 1, phase = 0, chirps = 100, k1 = 5, apN = 8, apMask = 7, apPos = 0, longN = 4096, longMask = 4095, longPos = 0, hfN = 2048, hfMask = 2047, hfPos = 0;
    double invSub = 1, gain = .116, highGain = .008, a1 = .75, a2 = 0, dampA = 0, dcA = 0, ripple = .12, aHf = -.6;
    int dOut[4] = {}, dRet[4] = {}, dEcho[4] = {}, dRip[4] = {}, dHf[4] = {};
    int echN = 1, echMask = 0, echPos = 0, ripN = 1, ripMask = 0, ripPos = 0;
    Quad fbGain, hfFbGain, outWeight;
    struct Biquad { double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0; V z1, z2;
        void lp(double f0, double fs, double Q) { const double w = 6.283185307179586*f0/fs, c = std::cos(w), s = std::sin(w), al = s/(2*Q), n = 1/(1+al); b0 = b2 = (1-c)*.5*n; b1 = (1-c)*n; a1 = -2*c*n; a2 = (1-al)*n; }
        void hp(double f0, double fs, double Q) { const double w = 6.283185307179586*f0/fs, c = std::cos(w), s = std::sin(w), al = s/(2*Q), n = 1/(1+al); b0 = b2 = (1+c)*.5*n; b1 = -(1+c)*n; a1 = -2*c*n; a2 = (1-al)*n; }
        PEDAL_INLINE V run(V x) { const V y = fma(V(b0), x, z1); z1 = fnma(V(a1), y, fma(V(b1), x, z2)); z2 = fnma(V(a2), y, V(b2)*x); return y; }
    };
    Biquad lp1, lp2, hp1;
    V dcX, dcY, lpState, fbLf, fbHf;
    double acc[2] = {}, yPrev[2] = {}, yNext[2] = {};
    vector<V> apBuf, apS, longBuf, echBuf, ripBuf, hfBuf, hfS;             // apBuf laid out as [apPos * chirps + k] for sequential streaming

    void open(const Model& m, const string& name, double rate) {
        const double t1 = m.get("t1", .033), t2 = m.get("t2", .041), decay = m.get("decay", 2.4), damp = m.get("damp", 10600.);
        double fc = m.get("fc", 4300.); chirps = (int)std::lround(m.get("chirps", 100)); a1 = m.get("a", .75);
        ripple = m.get("ripple", .12); highGain = m.get("high", .008); gain = m.get("gain", .116);
        if (!(t1 > 0 && t1 <= .5) || t2 < 0 || t2 > .5) throw Error(name+": T1 must be > 0 and T1, T2 <= 0.5 s");
        if (!(decay > 0)) throw Error(name+": DECAY must be above zero");
        if (!(fc > 100)) throw Error(name+": FC must be above 100 Hz");
        if (chirps < 0 || chirps > 256) throw Error(name+": CHIRPS must be 0 to 256");
        if (std::abs(a1) >= .95) throw Error(name+": A must be between -0.95 and 0.95");
        if (ripple < 0 || ripple > .5 || highGain < 0) throw Error(name+": RIPPLE must be 0 to 0.5 and HIGH >= 0");
        sub = std::max(1, (int)std::lround(rate/48000.)); invSub = 1./sub; const double fs = rate/sub;
        fc = std::min(fc, .42*fs);
        const double K = fs/(2*fc); k1 = std::max(1, (int)std::floor(K-.5)); const double d = std::max(K-k1, .1); a2 = (1-d)/(1+d);
        const double tau0 = chirps*K*(1-a1)/(1+a1);
        dcA = std::exp(-6.283185307179586*35./fs); dampA = damp > 0 ? 1-std::exp(-6.283185307179586*damp/fs) : 1.;
        const double flp = std::min(1.05*fc, .45*fs); lp1.lp(flp, fs, .54119610); lp2.lp(flp, fs, 1.30656296); hp1.hp(fc, fs, .70710678);
        apN = 1; while (apN < k1+2) apN <<= 1; apMask = apN-1;
        apBuf.assign((size_t)apN*std::max(chirps, 1), V(0.)); apS.assign(std::max(chirps, 1), V(0.));
        const double ts[2] = {t1, t2 > 0 ? t2 : t1}; int maxRet = 4, maxEch = 2, maxRip = 2, maxHf = 4;
        for (int j = 0; j < 2; j++) {
            const int o = std::max(1, (int)std::lround(ts[j]*fs-tau0));
            const int rt = std::max(o+1, (int)std::lround(2*ts[j]*fs-tau0)-1);
            const int ec = std::max(1, rt/5), rp = std::max(1, (int)std::lround(K));
            const int r = ripple > 0 ? std::max(1, rt-ec-rp) : rt;
            const int hf = std::max(2, (int)std::lround(2*ts[j]*fs/2.3)-1);
            const double g = (j == 0 || t2 > 0) ? std::min(std::pow(10., -3.*(2.*ts[j])/decay), .985) : 0.;
            const double gh = (j == 0 || t2 > 0) ? std::min(std::pow(10., -3.*(2.*ts[j]/2.3)/(.6*decay)), .95) : 0.;
            const double w = (j == 0 || t2 > 0) ? 1. : 0.;
            for (int s = 0; s < 2; s++) {
                dOut[2*s+j] = o; dRet[2*s+j] = r; dEcho[2*s+j] = ec; dRip[2*s+j] = rp; dHf[2*s+j] = hf;
                fbGain.x[2*s+j] = g; hfFbGain.x[2*s+j] = gh; outWeight.x[2*s+j] = w;
            }
            maxRet = std::max(maxRet, std::max(o, r)); maxEch = std::max(maxEch, ec); maxRip = std::max(maxRip, rp); maxHf = std::max(maxHf, hf);
        }
        longN = 1; while (longN < maxRet+4) longN <<= 1; longMask = longN-1; longBuf.assign(longN, V(0.));
        echN = 1; while (echN < maxEch+4) echN <<= 1; echMask = echN-1; echBuf.assign(echN, V(0.));
        ripN = 1; while (ripN < maxRip+4) ripN <<= 1; ripMask = ripN-1; ripBuf.assign(ripN, V(0.));
        hfN = 1; while (hfN < maxHf+4) hfN <<= 1; hfMask = hfN-1;
        if (highGain > 0) { hfBuf.assign(hfN, V(0.)); hfS.assign(MHF, V(0.)); }
    }
    void reset(int side, double dcIn = 0.) {
        const V keep = mask(side == 0 ? 12 : 3);
        auto clear = [&](V& x) { x = x&keep; };
        auto clearVec = [&](vector<V>& v) { for (V& x : v) x = x&keep; };
        clearVec(apBuf); clearVec(apS); clearVec(longBuf); clearVec(echBuf); clearVec(ripBuf); clearVec(hfBuf); clearVec(hfS);
        clear(dcX); clear(dcY); clear(lpState); clear(fbLf); clear(fbHf);
        clear(lp1.z1); clear(lp1.z2); clear(lp2.z1); clear(lp2.z2); clear(hp1.z1); clear(hp1.z2);
        alignas(32) double d[4] = {}; dcX.store(d); d[2*side] = d[2*side+1] = dcIn; dcX = V::load(d);
        acc[side] = yPrev[side] = yNext[side] = 0.;
    }
    void tick(double inL, double inR) {
        alignas(32) const double in4[4] = {inL, inL, inR, inR};
        const V in = V::load(in4);
        // DC-block input once so feedback loop never accumulates DC even on a biased node
        const V ac = (in-dcX)+V(dcA)*dcY; dcX = in; dcY = ac;
        // Low-frequency dispersive path: input - g_fb * fb -> loop damping -> M x ISAF -> delay -> output LPF
        const V s = fnma(V(fbGain), fbLf, ac);
        lpState = fma(V(dampA), s-lpState, lpState);
        V x = lpState;
        if (chirps > 0) {
            const int rd = (apPos-k1)&apMask, wr = apPos; apPos = (apPos+1)&apMask;
            const V* rdPtr = apBuf.data()+(size_t)rd*chirps; V* wrPtr = apBuf.data()+(size_t)wr*chirps; V* sp = apS.data();
            const V va1(a1), va2(a2);
            for (int k = 0; k < chirps; k++) {
                const V u = rdPtr[k], d = fma(va2, u, sp[k]); sp[k] = fnma(va2, d, u);
                const V v = fnma(va1, d, x); wrPtr[k] = v; x = fma(va1, v, d);
            }
        }
        longBuf[longPos] = x;
        alignas(32) double out4[4], ret4[4];
        for (int l = 0; l < 4; l++) {
            out4[l] = ((const double*)&longBuf[(longPos-dOut[l])&longMask])[l];
            ret4[l] = ((const double*)&longBuf[(longPos-dRet[l])&longMask])[l];
        }
        longPos = (longPos+1)&longMask;
        V ret = V::load(ret4);
        if (ripple > 0) {                                                  // unit-magnitude Schroeder allpass pre-echo & ripple diffusion
            alignas(32) double e4[4], r4[4];
            for (int l = 0; l < 4; l++) { e4[l] = ((const double*)&echBuf[(echPos-dEcho[l])&echMask])[l]; r4[l] = ((const double*)&ripBuf[(ripPos-dRip[l])&ripMask])[l]; }
            const V vr(ripple), ed = V::load(e4), ev = fnma(vr, ed, ret); echBuf[echPos] = ev; echPos = (echPos+1)&echMask; ret = fma(vr, ev, ed);
            const V rd = V::load(r4), rv = fnma(vr, rd, ret); ripBuf[ripPos] = rv; ripPos = (ripPos+1)&ripMask; ret = fma(vr, rv, rd);
        }
        fbLf = ret;
        V y = lp2.run(lp1.run(V::load(out4)));
        if (highGain > 0) {                                                // parallel high-frequency metallic chirp above FC
            V h = fnma(V(hfFbGain), fbHf, ac); const V vah(aHf);
            for (int k = 0; k < MHF; k++) { const V u = fma(vah, h, hfS[k]); hfS[k] = fnma(vah, u, h); h = u; }
            hfBuf[hfPos] = h;
            alignas(32) double h4[4], ho4[4];
            for (int l = 0; l < 4; l++) {
                ho4[l] = ((const double*)&hfBuf[(hfPos-dHf[l]/2)&hfMask])[l];
                h4[l] = ((const double*)&hfBuf[(hfPos-dHf[l])&hfMask])[l];
            }
            hfPos = (hfPos+1)&hfMask; fbHf = V::load(h4);
            y = fma(V(highGain), hp1.run(V::load(ho4)), y);
        }
        y = y*V(outWeight);
        alignas(32) double f[4]; y.store(f);
        yPrev[0] = yNext[0]; yNext[0] = gain*(f[0]+f[1]);
        yPrev[1] = yNext[1]; yNext[1] = gain*(f[2]+f[3]);
    }
    template<int C> PEDAL_INLINE void read(double* to) const {
        const double t = phase*invSub;
        for (int s = 0; s < C; s++) to[s] = yPrev[s]+t*(yNext[s]-yPrev[s]);
    }
    template<int C> PEDAL_INLINE void writeAt(const double* p) {
        for (int s = 0; s < C; s++) acc[s] += p[s];
        if (++phase == sub) { phase = 0; tick(acc[0]*invSub, C == 2 ? acc[1]*invSub : 0.); acc[0] = acc[1] = 0.; }
    }
    template<int C> PEDAL_INLINE void write(const double* taps) { writeAt<C>(taps+tap*C); }
};

// A chip of CMOS logic, or the part of one that a pedal uses. Its outputs are known voltages, like those of a delay line: what it reads after one step decides the next.
// An input switches halfway between the supply pins. The moment is found between the steps, from the voltage averaged over two of them, which is exact for a jump from one supply
// to the other that lasts at least two steps. The output moves as far into the step after, averaged over it, so an edge is neither early nor late against another, only 2 steps behind.
//   counter: counts up to OF and is high from count AT on, for WIDTH counts; its first output is thus every output of a 4017 and every stage of a 4024 or 4040
//   vco: the oscillator of a 4046. An NMOS follower, threshold VTO and KP amps per volt squared, puts the control voltage on the pin of R1, less what it needs for the current through R1.
//     That current charges C to and fro, by SWING times the supply in a period. Below the threshold it dies away by a factor of e every 39 mV, so the oscillator slows down and never stops dead
//   phase: phase comparator 2 of a 4046. A rising edge of the signal pulls up, one of the other input down, and in between it lets go
//   nand: a gate with Schmitt trigger inputs, such as a quarter of a 4093. An input goes high above VP and low below VN, as shares of the supply. The second input may be fed back from the output
//     through a resistor and a capacitor. Two steps late at each turn it would oscillate too low, so where that input will be is worked out ahead, along a parabola through what it did since the last turn
struct Logic {
    char kind; int source, a, b, high, low, self = -1, control = -1;       // taps: the inputs (b of an oscillator: the current out of the pin of R1), the supply pins, its own current
    int of = 1, from = 0, at = 0, width = 1, way = 1; double farads = 0, threshold = 0, gain = 0, swing = 0, load = 1e3, step = 0, slope = 0;   // load: ohms at the pin of R1
    double give[2] = {};                                                   // what comes out in the next step; an oscillator: also the pin of R1
    double was[2] = {}, mid[2] = {}, phase = 0, since = 0, up = 0, down = 0; int count = 0, level = 0; bool held = false;
    double vp = 0, vn = 0, when[3] = {}, seen[3] = {}; int points = 0; bool high2 = false, skip = false;   // a nand: the thresholds, the last points of its second input in steps from now, newest first, and whether that input is high
    Logic(const Model& m, const string& name, double rate) : kind(m.type[0]), step(1/rate) {
        of = (int)m.get("of", 10); from = at = (int)m.get("at", 1); width = (int)m.get("width", 1); way = m.get("fall", 0) != 0 ? -1 : 1; farads = m.get("c", 1e-9); threshold = m.get("vto", 1.37); gain = m.get("kp", 150e-6); swing = m.get("swing", .31); vp = m.get("vp", .59); vn = m.get("vn", .39);
        if (kind == 'c' && (of < 1 || at < 0 || width < 1 || at+width > of)) throw Error(name+": a counter needs AT+WIDTH up to OF"); if (kind == 'v' && !(farads > 0 && gain > 0 && swing > 0)) throw Error(name+": C, KP and SWING must be above zero");
        if (kind == 'n' && !(vn > 0 && vn < vp && vp < 1)) throw Error(name+": a gate needs 0 < VN < VP < 1");
    }
    int outs() const { return kind == 'v' ? 2 : 1; }
    void turn(double position) { at = from+(int)std::lround(position); if (at+width > of) at = of-width; }
    bool lit() const { return count >= at && count < at+width; }
    // Asleep: the count at nought, the oscillator still, the comparator low, the gate high, as after a long silence.
    template<class Tap> void rest(Tap tap) {
        const double lo = tap(low), size = std::max(tap(high)-lo, .1); for (int k = 0; k < 2; k++) was[k] = mid[k] = k && kind == 'v' ? 0 : (tap(k ? b : a)-lo)/size;
        count = 0; phase = since = up = down = 0; held = mid[1] >= .5; level = kind == 'p' ? -1 : kind == 'n' || (kind == 'c' && lit()); give[0] = level > 0 ? tap(high) : lo; give[1] = lo;
        if (kind == 'n') { held = was[0] >= vp; high2 = was[1] >= vp; seen[0] = was[1]; when[0] = 0; points = 1; skip = false; }
    }
    template<class Tap> void next(Tap tap) {
        const double hi = tap(high), lo = tap(low), size = std::max(hi-lo, .1); if (kind == 'n') { gate((tap(a)-lo)/size, (tap(b)-lo)/size); flip(1, level); give[0] = lo+up*(hi-lo); since = up = down = 0; return; }
        int w = 0, x = 0; const double t = kind == 'v' ? 1 : cross(0, (tap(a)-lo)/size, w), u = kind == 'v' ? 1 : cross(1, (tap(b)-lo)/size, x);
        if (kind == 'v') {
            const double speed = std::min(std::abs(tap(b))/(farads*swing*size)*step, .2); double s = 0;
            for (double left; (left = (phase < .5 ? .5 : 1)-phase) <= speed*(1-s);) { s += left/speed; phase = phase < .5 ? .5 : 0; flip(s, phase == .5); }
            phase += speed*(1-s);
            if (const double v = give[1]-lo; v > 1e-6) load = v/std::max(std::abs(tap(b)), 1e-12);
            constexpr double SOFT = 2*1.5*.0259; const double x0 = (tap(a)-lo-threshold)/SOFT, over = SOFT*(x0 > 30 ? x0 : std::log1p(std::exp(x0))), q = 2*over/(1+std::sqrt(1+2*gain*load*over));   // over = q + load gain/2 q^2
            give[1] = lo+std::min(gain/2*q*q*load, size);
        } else if (kind == 'c') {
            auto tick = [&] { if (w == way && !held) { count = (count+1)%of; flip(t, lit()); } };
            if (w && t <= u) tick(); if (x) { held = x > 0; if (held) { count = 0; flip(u, lit()); } } if (w && t > u) tick(); flip(1, lit());
        } else {
            auto pull = [&](double s, int by) { flip(s, std::clamp(level+by, -1, 1)); };
            if (w > 0 && t <= u) pull(t, 1); if (x > 0) pull(u, -1); if (w > 0 && t > u) pull(t, 1);
        }
        flip(1, level); const double open = kind != 'p' || slope == 0 ? lo : give[0]-tap(self)/slope;   // let go: the voltage at which no current flows
        give[0] = open+up*(hi-open)+down*(lo-open); since = up = down = 0;
    }
private:
    // The coming output is an average from half a step to one and a half from now. The first input is read as everywhere here, the second one there.
    void gate(double x, double z) {
        for (double& t : when) t -= 1;
        if (skip) skip = false;                                            // the step with the turn in it: only from the next one on is the capacitor where it should be
        else { for (int k = 2; k > 0; k--) { when[k] = when[k-1]; seen[k] = seen[k-1]; } when[0] = 0; seen[0] = z; points = std::min(points+1, 3); }
        const double d = points > 1 ? (seen[0]-seen[1])/(when[0]-when[1]) : 0, c = points > 2 ? (d-(seen[1]-seen[2])/(when[1]-when[2]))/(when[0]-when[2]) : 0;
        auto ahead = [&](double t) { t += .5; return seen[0]+(t-when[0])*(d+(t-when[1])*c); };
        double t1 = 2, t2 = 2; const double y0 = mid[0], y = mid[0] = (was[0]+x)/2, at1 = held ? vn : vp; was[0] = x;
        if (held ? y < vn : y > vp) t1 = std::clamp((at1-y0)/(y-y0), 0., 1.);
        if (auto past = [&](double v) { return high2 ? v < vn : v > vp; }; past(ahead(0))) t2 = 0;
        else if (past(ahead(1))) { double lo = 0, hi = 1; for (int k = 0; k < 20; k++) { const double m = (lo+hi)/2; (past(ahead(m)) ? hi : lo) = m; } t2 = hi; }
        for (int k = 0; k < 2; k++) {
            const bool first = t1 <= t2; double& t = first ? t1 : t2; if (t > 1) break;
            (first ? held : high2) ^= true; const int to = !(held && high2);
            if (to != level) { flip(t, to); seen[0] = ahead(t); when[0] = t+.5; points = 1; skip = true; break; }   // the other input, if it turns too, does so in the next step
            t = 2;
        }
    }
    void flip(double t, int to) { (level > 0 ? up : down) += (t-since)*std::abs(level); since = t; level = to; }
    double cross(int k, double x, int& w) { const double y0 = mid[k], y = mid[k] = (was[k]+x)/2; was[k] = x; if ((y0 < .5) == (y < .5)) return 1; w = y < .5 ? -1 : 1; return (.5-y0)/(y-y0); }
};

// --- One circuit at one position of its switches ---------------------------------------------------
struct alignas(32) Filter { double up[OVER][TAPS], down[OVER*TAPS]; };

// The guitar in front of a pedal: its pickup, the capacitance of its winding and cable, and its volume and tone pots, two alike, given by what they come to side by side.
// volume and tone say where they start; turn() moves them as the two controls after the pedal's own.
// An audio interface has heard this guitar with both full up, through 1 megohm. So that signal goes through the pickup once more, and a copy of all that loaded the pickup then sends its
// current after it (Norton). That gives what the pickup would do with nothing on it; the pots where they stand now, the cable and the pedal load it anew.
// live: the interface hears the guitar with its knobs where they stand, and volume and tone follow them. So the level is right already and only the impedance is missing: the whole guitar
// stands between that signal and the pedal, and the pedal also gets back the current that the interface took. A measured guitar has a few more numbers than one from the list.
struct Pickup {
    double henry = 0, ohms = 0, farads = 0, pots = 0, volume = 1, tone = 1; static constexpr double INTERFACE = 1e6, WINDINGS = 130e-12, TREBLE = 22e-9;   // TREBLE: the capacitor at the tone pot
    bool live = false; double loss = 0, iron = 0, edge = 1e4, heardOhms = INTERFACE, heardFarads = 0;   // siemens across the coil; the share of the inductance that currents in the metal take away above `edge` hertz; what the interface loads the guitar with
};

// Tubes of one kind side by side, each perhaps behind stopper resistors of its own, all do the same. So one stands for them all, with as many times the current, behind their resistors in parallel.
template<class Real> inline void together(const Pedal& p, vector<const Part*>& parts, std::list<Part>& joint, Real real) {
    struct Group { const Part* tube; const Part* stopper[4]; string end[4]; int many; }; vector<Group> groups; std::map<string, vector<const Part*>> at; std::map<const Part*, int> many;
    for (const Part* q : parts) for (const string& n : q->nodes) at[real(n)].push_back(q); for (const string& n : {p.in, p.out, p.right}) at[real(n)].push_back(nullptr);
    for (const Part* q : parts) if (q->kind == 'U') {
        Group g{q, {}, {}, 1};
        for (size_t k = 0; k < q->nodes.size(); k++) {
            const string n = g.end[k] = real(q->nodes[k]); const auto& a = at[n]; if (n == "0" || a.size() != 2) continue;
            const Part* r = a[a[0] == q]; if (r && r->kind == 'R') { g.stopper[k] = r; g.end[k] = real(r->nodes[real(r->nodes[0]) == n]); }
        }
        Group* like = nullptr; for (Group& o : groups) { bool same = o.tube->model == q->model; for (int k = 0; k < 4; k++) same &= o.end[k] == g.end[k] && !o.stopper[k] == !g.stopper[k] && (!g.stopper[k] || o.stopper[k]->value == g.stopper[k]->value); if (same) like = &o; }
        if (!like) { groups.push_back(g); continue; }
        like->many++; many[q] = 0; for (int k = 0; k < 4; k++) if (g.stopper[k]) many[g.stopper[k]] = 0;
    }
    for (const Group& g : groups) if (g.many > 1) { many[g.tube] = g.many; for (const Part* r : g.stopper) if (r) many[r] = g.many; }
    vector<const Part*> left; for (const Part* q : parts) { const auto m = many.find(q); if (m == many.end()) { left.push_back(q); continue; } if (m->second) { joint.push_back(*q); joint.back().many = m->second; if (q->kind == 'R') joint.back().value /= m->second; left.push_back(&joint.back()); } }
    parts = left;
}

// One self-contained subcircuit stage (or the whole circuit when unpartitioned), solved at internal rate `rate` for `sides` (1 or 2) channels.
class Stage {
public:
    struct SplitCell { const Part* q; size_t cellPos; int extOpt; bool isLamp; };
    struct Spec {
        const Pedal* p = nullptr;
        vector<const Part*> parts;
        const std::map<string, string>* alias = nullptr;
        double rate = 48000;
        int sides = 1, onlySide = -1;
        bool live = true, hasInput = false;
        string inNode, outNode, rightNode;
        Pickup guitar;
        vector<std::pair<string, double>> dcRails;
        vector<string> extNodes, extCurr, railLoads;
        vector<std::tuple<string, double, double, double>> shuntLoads;     // AC-coupled passive shunt termination (node, C_ser, G_sh, C_sh)
        std::map<string, int> extTapNode, extTapBy;
        std::map<const Part*, vector<size_t>> optKeepCells;
        vector<SplitCell> splitCells;
        vector<string> exportNodes, exportCurr;
        vector<int> exportExtCurr;
        vector<const Part*> exportOpt;
    };

    int NP = 0, NX = 0, N = 0, sides = 1, onlySide = -1; double rate = 48000; bool live = true;
    int lastIter = 0, lastStuck = 0, lastFlipped = 0, worst = 0; long long iterations = 0, stuck = 0, steps = 0, flipped = 0;
    int bridgeFrom = 0, bridgeTo = 0, optFrom = 0, optTo = 0;
    vector<string> nodeNames;
    vector<double> operating;
    vector<double> extIn, extDC, extTap, extTapDC, extOpt, extOptDC;
    vector<int> exportNodeTap, exportCurrTap, exportExtCurrTap;
    const double* lastNext = nullptr;

    Stage(const Spec& sp, const vector<double>& knobs) : sides(sp.sides), onlySide(sp.onlySide), rate(sp.rate), live(sp.live) {
        const Pedal& p = *sp.p;
        auto real = [&](string n) { n = ground(low(n)); if (sp.alias) for (auto i = sp.alias->find(n); i != sp.alias->end(); i = sp.alias->find(n)) n = i->second; return n; };
        std::map<string, int> index;
        auto node = [&](const string& s) { const string n = real(s); if (n == "0") return -1; auto i = index.find(n); if (i != index.end()) return i->second; const int k = (int)index.size(); index[n] = k; nodeNames.push_back(low(s) == n ? s : n); return k; };
        auto inner = [&](const string& s) { index[s] = (int)index.size(); nodeNames.push_back(s); return index[s]; };
        vector<Source> sources; vector<Link> currents, taps; vector<string> setters; vector<Controlled> controlled; std::map<string, int> named;
        auto held = [&](const string& s, int a, double volts) { const int k = inner(s); sources.push_back({k, a, volts, false}); return k; };
        auto cap = [&](int a, int b, double c) {
            if (a == b || c <= 0) return; if (a > b) std::swap(a, b);
            for (size_t k = 0; k < caps.size(); k++) if (coil[k] < 0 && caps[k].a == a && caps[k].b == b) { caps[k].v += c; return; }
            caps.push_back({a, b, c}); coil.push_back(-1);
        };
        // Cloned ideal grounded DC rails
        for (const auto& [rn, rv_] : sp.dcRails) { const int k = node(rn); if (k >= 0) sources.push_back({k, -1, rv_, false}); }
        // Passive AC-coupled shunt terminations for verified low-Z -> high-Z coupling-capacitor cuts (zero DC shift)
        for (size_t si = 0; si < sp.shuntLoads.size(); si++) {
            const auto& [sn, cSer, gSh, cSh] = sp.shuntLoads[si];
            const int k = node(sn); if (k < 0) continue;
            if (gSh > 1e-12 && cSer > 0) {
                const int m = inner("$shunt." + std::to_string(si));
                cap(k, m, cSer); fixed.push_back({m, -1, gSh}); if (cSh > 1e-15) cap(m, -1, cSh);
            } else if (cSh > 1e-15) {
                const double cEff = cSer > 0 ? (cSer * cSh) / (cSer + cSh) : cSh;
                cap(k, -1, cEff);
            }
        }
        // External voltage bridges (same-step known sources from upstream stages)
        for (const string& en : sp.extNodes) { const int k = node(en); extSrc.push_back((int)sources.size()); sources.push_back({k, -1, 0, false}); }
        // External current bridges (same-step known V(proxy, 0) = I_up(t) for F parts)
        std::map<string, int> extCurrProxy;
        for (const string& ec : sp.extCurr) { const int k = inner("$extI." + ec); extCurrProxy[ec] = k; extSrc.push_back((int)sources.size()); sources.push_back({k, -1, 0, false}); }
        // Decoupled supply-rail current-load bridges: V(proxy, 0) = I_branch(cons), G rail 0 proxy 0 -1 draws exact live current from rail
        for (size_t rl = 0; rl < sp.railLoads.size(); rl++) {
            const int rk = node(sp.railLoads[rl]), pk = inner("$railI." + std::to_string(rl));
            extSrc.push_back((int)sources.size()); sources.push_back({pk, -1, 0, false});
            controlled.push_back({'G', rk, -1, pk, -1, -1., ""});
        }
        nExt = (int)extSrc.size();
        extIn.assign(std::max(1, nExt * sides), 0.); extDC.assign(nExt, 0.);
        int nExtTap = 0;
        for (const auto& [k, v] : sp.extTapNode) nExtTap = std::max(nExtTap, v + 1);
        for (const auto& [k, v] : sp.extTapBy) nExtTap = std::max(nExtTap, v + 1);
        extTap.assign(std::max(1, nExtTap * sides), 0.); extTapDC.assign(nExtTap, 0.);
        int nExtOpt = 0;
        for (const auto& sc : sp.splitCells) nExtOpt = std::max(nExtOpt, sc.extOpt + 1);
        extOpt.assign(std::max(1, nExtOpt * sides), 0.); extOptDC.assign(nExtOpt, 0.);

        std::map<string, int> wound; for (const Part* q : sp.parts) for (const string& c : q->coils) wound[c] = -1;
        auto findExtTap = [&](const string& s) -> int { auto i = sp.extTapNode.find(real(s)); return i != sp.extTapNode.end() ? -(2 + i->second) : -1; };
        std::map<const Part*, int> optDrvBulb, optDrvLedDev;
        for (const Part* q : sp.parts) {
            if (q->kind == 'S' || q->kind == 'K') continue;
            if (q->kind == 'A') {
                const bool isSp = !q->model.empty() && p.models.at(q->model).type == "spring";
                const int n0 = node(q->nodes[0]), n1 = node(q->nodes[1]);
                const int et = (real(q->nodes[3]) == "0") ? findExtTap(q->nodes[2]) : -1;
                const int tapIdx = et <= -2 ? et : (int)taps.size();
                if (et == -1) { taps.push_back({node(q->nodes[2]), node(q->nodes[3]), 0}); setters.resize(taps.size()); }
                if (isSp) {
                    Spring s; s.source = (int)sources.size(); named[low(q->name)] = s.source; sources.push_back({n0, n1, 0, false});
                    s.tap = tapIdx; s.open(p.models.at(q->model), q->name, rate); springs.push_back(std::move(s)); continue;
                }
                Line l; l.source = (int)sources.size(); named[low(q->name)] = l.source; sources.push_back({n0, n1, 0, false}); l.tap = tapIdx;
                if (!q->control.empty()) l.control = p.control(q->control);
                if (!q->range.empty()) { l.lo = q->range[0]; l.hi = q->range[1]; } if (!q->model.empty()) l.chip(p.models.at(q->model), q->name);
                if (q->nodes.size() > 4) {
                    const int es = findExtTap(q->nodes[4]);
                    if (es <= -2) l.sweep = es; else { l.sweep = (int)taps.size(); taps.push_back({node(q->nodes[4]), -1, 0}); setters.resize(taps.size()); }
                } else if (!q->by.empty()) {
                    l.by = true;
                    auto bi = sp.extTapBy.find(low(q->by));
                    if (bi != sp.extTapBy.end()) l.sweep = -(2 + bi->second);
                    else { l.sweep = (int)taps.size(); taps.push_back({-1, -1, 0}); setters.resize(taps.size()); setters.back() = q->by; }
                }
                l.open(rate); lines[0].push_back(std::move(l)); continue;
            }
            if (q->kind == 'N') {
                Logic l(p.models.at(q->model), q->name, rate);
                auto tap = [&](const string& s) -> int {
                    const int et = findExtTap(s); if (et <= -2) return et;
                    const int a = node(s);
                    for (size_t k = 0; k < taps.size(); k++) if (taps[k].a == a && a >= 0 && taps[k].b < 0) return (int)k;
                    taps.push_back({a, -1, 0}); setters.resize(taps.size()); return (int)taps.size()-1;
                };
                l.source = (int)sources.size(); named[low(q->name)] = l.source; sources.push_back({node(q->nodes[0]), -1, 0, false});
                if (l.kind == 'v') sources.push_back({node(q->nodes[2]), -1, 0, false});
                l.a = tap(q->nodes[1]);
                if (l.kind == 'v') { l.b = (int)taps.size(); taps.push_back({-1, -1, 0}); setters.resize(taps.size()); }
                else l.b = tap(q->nodes[2]);
                l.high = tap(q->nodes[3]); l.low = tap(q->nodes[4]);
                if (l.kind == 'p') { l.self = (int)taps.size(); taps.push_back({-1, -1, 0}); setters.resize(taps.size()); }
                if (!q->control.empty()) l.control = p.control(q->control);
                logic[0].push_back(l); continue;
            }
            if (q->kind == 'V') {
                const int n0 = node(q->nodes[0]), n1 = node(q->nodes[1]);
                named[low(q->name)] = (int)sources.size(); sources.push_back({n0, n1, q->value, false});
                if (!q->wave.empty()) waves.push_back({named[low(q->name)], q->control.empty() ? -1 : p.control(q->control), q->range[0], q->range[1], q->wave});
                if (!q->by.empty()) {
                    waves.back().rate = rate;
                    auto bi = sp.extTapBy.find(low(q->by));
                    if (bi != sp.extTapBy.end()) waves.back().tap = -(2 + bi->second);
                    else { waves.back().tap = (int)taps.size(); taps.push_back({-1, -1, 0}); setters.resize(taps.size()); setters.back() = q->by; }
                }
                continue;
            }
            if (q->kind == 'F') {
                const int n0 = node(q->nodes[0]), n1 = node(q->nodes[1]);
                auto ci = extCurrProxy.find(low(q->model));
                if (ci != extCurrProxy.end()) controlled.push_back({'G', n0, n1, ci->second, -1, q->value, ""});
                else controlled.push_back({'F', n0, n1, 0, 0, q->value, q->model});
                continue;
            }
            if (q->kind == 'O') {
                auto ki = sp.optKeepCells.find(q);
                if (ki != sp.optKeepCells.end()) {
                    const Model& m = p.models.at(q->model);
                    const int d0 = node(q->nodes[0]), d1 = node(q->nodes[1]);
                    if (m.type == "lamp") {
                        const double volts = m.get("volts", 28), amps = m.get("amps", .04), temp = m.get("temp", 2200), cold = m.get("cold", volts/amps/6.5);
                        if (volts <= 0 || amps <= 0 || cold <= 0 || temp < 600) throw Error(q->name+": what lamp is this?");
                        const int first = (int)filaments.size(); optDrvBulb[q] = first;
                        Filament f{(int)devices.size(), volts*amps, volts/amps, std::log(volts/amps/cold)/std::log(temp/Filament::ROOM), temp, m.get("lead", .1), 0, m.get("gamma", .7)};
                        f.heat = 1/(rate*temp*m.get("heat", 2.6e-5*volts*amps/1.12*std::pow(amps/.04, 2./3)));
                        Device d{'R', (int)ports.size()}; d.g = f.rest(volts*amps/4); d.c = amps/volts; fixed.push_back({d0, d1, d.c}); ports.push_back({d0, d1, 0}); devices.push_back(d); filaments.push_back(f);
                        for (size_t k : ki->second) {
                            const int ca = node(q->nodes[k]), cb = node(q->nodes[k+1]);
                            Device c{'R', (int)ports.size()}; c.dark = 1/m.get("dark", 1e7); c.ra = m.get(("s"+std::to_string(k/2)).c_str(), 1)/m.get("ohms", 5000); c.g = c.dark+c.ra*f.glow; c.c = c.dark; fixed.push_back({ca, cb, c.c}); ports.push_back({ca, cb, 0});
                            cells.push_back({(int)devices.size(), rate*m.get("tau", .0024), m.get("rise", 1.18e7)/rate, 1/(rate*m.get("lag", .00165)), 0, first}); devices.push_back(c);
                        }
                    } else {
                        auto series = [&](int a, const char* key) { const double r = m.get(key, 0); if (r <= 0) return a; const int k = inner(q->name+"."+key); fixed.push_back({a, k, 1/r}); return k; };
                        const int k1 = series(d1, "rs");
                        if (ki->second.empty()) {
                            Device d{'D', (int)ports.size()}; ports.push_back({d0, k1, 0});
                            d.is = m.get("is", 1.5e-28); d.nf = VT*m.get("n", 1);
                            optDrvLedDev[q] = (int)devices.size(); devices.push_back(d);
                        } else {
                            Device d{'O', (int)ports.size()}; const size_t c0 = ki->second[0];
                            ports.push_back({d0, k1, 0}); ports.push_back({node(q->nodes[c0]), node(q->nodes[c0+1]), 0});
                            d.is = m.get("is", 1.5e-28); d.nf = VT*m.get("n", 1); d.pa = m.get("pa", 1.673); d.pb = m.get("pb", .723);
                            d.ra = m.get("ra", 17740)*std::pow(1e-3, d.pa); d.rb = m.get("rb", 12540)*std::pow(1e-3, d.pb); d.dark = 1/m.get("dark", 1e7);
                            const int led = (int)devices.size(); optDrvLedDev[q] = led;
                            Cell cell{led, rate*m.get("tau", .0024), m.get("rise", 1.18e7)/rate, 1/(rate*m.get("lag", .00165)), 0};
                            auto share = [&](size_t k) { return m.get(("s"+std::to_string(k/2)).c_str(), 1); };
                            Device c = d; c.kind = 'R'; d.ra /= share(c0); d.rb /= share(c0); devices.push_back(d); cells.push_back(cell); cell.led = led;
                            for (size_t idx = 1; idx < ki->second.size(); idx++) {
                                const size_t k = ki->second[idx]; const int ca = node(q->nodes[k]), cb = node(q->nodes[k+1]);
                                Device e = c; e.port = (int)ports.size(); e.ra /= share(k); e.rb /= share(k); e.g = e.c = e.dark; fixed.push_back({ca, cb, e.c}); ports.push_back({ca, cb, 0}); cell.of = (int)devices.size(); cells.push_back(cell); devices.push_back(e);
                            }
                        }
                    }
                    continue;
                }
            }
            int n[20]; for (size_t k = 0; k < q->nodes.size(); k++) n[k] = node(q->nodes[k]);
            if (q->kind == 'R') { if (n[0] != n[1]) fixed.push_back({n[0], n[1], 1/std::max(q->value, .001)}); }
            else if (q->kind == 'C') cap(n[0], n[1], q->value);
            else if (q->kind == 'L') { const auto w = wound.find(low(q->name)); if (w != wound.end()) w->second = (int)caps.size(); if (n[0] != n[1] || w != wound.end()) { caps.push_back({n[0], n[1], q->value}); coil.push_back(coils++); } }
            else if (q->kind == 'E') { controlled.push_back({'E', (int)sources.size(), 0, n[2], n[3], q->value, ""}); named[low(q->name)] = (int)sources.size(); sources.push_back({n[0], n[1], 0, false}); }
            else if (q->kind == 'G') controlled.push_back({'G', n[0], n[1], n[2], n[3], q->value, ""});
            else if (q->kind == 'I') currents.push_back({n[0], n[1], q->value});
            else if (q->kind == 'P') { const int c = p.control(q->control); pots.push_back({n[0], n[1], n[2], q->value, q->taper, c, p.controls[c].isSwitch() ? 1/std::max(p.controls[c].positions.size()-1., 1.) : 1.}); }
            else device(p, *q, n, inner, cap, held);
        }
        // Split photocells whose optical driver lives in an upstream stage
        for (const SplitCell& sc : sp.splitCells) {
            const Part* q = sc.q; const Model& m = p.models.at(q->model);
            const int ca = node(q->nodes[sc.cellPos]), cb = node(q->nodes[sc.cellPos+1]);
            Device c{'R', (int)ports.size()}; c.dark = 1/m.get("dark", 1e7); c.c = c.dark;
            const double share = m.get(("s"+std::to_string(sc.cellPos/2)).c_str(), 1);
            if (sc.isLamp) { c.ra = share/m.get("ohms", 5000); c.g = c.dark+c.ra; }
            else { c.pa = m.get("pa", 1.673); c.pb = m.get("pb", .723); c.ra = m.get("ra", 17740)*std::pow(1e-3, c.pa)/share; c.rb = m.get("rb", 12540)*std::pow(1e-3, c.pb)/share; c.g = c.dark; }
            fixed.push_back({ca, cb, c.c}); ports.push_back({ca, cb, 0});
            cells.push_back({(int)devices.size(), rate*m.get("tau", .0024), m.get("rise", 1.18e7)/rate, 1/(rate*m.get("lag", .00165)), 0, -1, -1, sc.extOpt, sc.isLamp});
            devices.push_back(c);
        }
        if (sp.hasInput) {
            int source = node(sp.inNode);
            if (sp.guitar.henry > 0 && source >= 0) {
                const Pickup& guitar = sp.guitar;
                const int in = source, coilEnd = inner("the coil"), pickup = inner("the pickup"), treble = inner("the tone capacitor"), load = inner("the load heard"), n = (int)knobs.size(); source = inner("the guitar heard");
                const double pot = 2*guitar.pots, cable = guitar.farads-Pickup::WINDINGS, metal = guitar.henry*guitar.iron; const int sleeve = guitar.live ? source : -1; int from = source;
                auto wind = [&](int a, int b, double henry) { caps.push_back({a, b, henry}); coil.push_back(coils++); };
                if (metal > 0) { from = inner("the metal in the pickup"); wind(source, from, metal); fixed.push_back({source, from, 1/(6.283185307179586*guitar.edge*metal)}); }
                wind(from, coilEnd, guitar.henry-metal); fixed.push_back({coilEnd, pickup, 1/guitar.ohms}); cap(source, pickup, Pickup::WINDINGS); if (guitar.loss > 0) fixed.push_back({source, pickup, guitar.loss});
                named["the load heard"] = (int)sources.size(); sources.push_back({source, load, 0, false}); controlled.push_back({'F', -1, guitar.live ? in : pickup, 0, 0, 1, "the load heard"});
                if (guitar.live) { fixed.push_back({load, -1, 1/guitar.heardOhms}); cap(load, -1, guitar.heardFarads); }
                else { const int trebleHeard = inner("the tone capacitor heard"); fixed.push_back({load, -1, 1/pot+1/Pickup::INTERFACE}); fixed.push_back({load, trebleHeard, 1/pot}); cap(trebleHeard, -1, Pickup::TREBLE); cap(load, -1, cable); }
                pots.push_back({sleeve, in, pickup, pot, 'A', n, 1}); pots.push_back({pickup, treble, treble, pot, 'A', n+1, 1}); cap(treble, sleeve, Pickup::TREBLE); cap(in, sleeve, cable);
            }
            sources.push_back({source, -1, 0, true});
        }
        couple(p, sp.parts, wound, inner);
        const int o = sp.outNode.empty() ? -1 : node(sp.outNode);
        outs[0] = o; two = !sp.rightNode.empty(); if (two) outs[1] = node(sp.rightNode);
        // Export taps for downstream stages
        auto addTap = [&](int a, int b) {
            for (size_t k = 0; k < taps.size(); k++) if (taps[k].a == a && taps[k].b == b && setters[k].empty()) return (int)k;
            taps.push_back({a, b, 0}); setters.resize(taps.size()); return (int)taps.size()-1;
        };
        for (const string& en : sp.exportNodes) exportNodeTap.push_back(addTap(node(en), -1));
        for (const string& ec : sp.exportCurr) {
            const int k = (int)taps.size(); taps.push_back({-1, -1, 0}); setters.resize(taps.size()); setters.back() = ec; exportCurrTap.push_back(k);
        }
        vector<int> extCurrTapSrc;
        for (int di : sp.exportExtCurr) {
            const int k = (int)taps.size(); taps.push_back({-1, -1, 0}); setters.resize(taps.size()); exportExtCurrTap.push_back(k); extCurrTapSrc.push_back(extSrc[di]);
        }
        nodes = (int)index.size(); N = nodes+(int)sources.size()+coils; NX = (int)caps.size(); NP = (int)ports.size(); NT = (int)taps.size();
        for (size_t j = 0; j < exportExtCurrTap.size(); j++) taps[exportExtCurrTap[j]].a = nodes + extCurrTapSrc[j];
        for (const Line& l : lines[0]) known.push_back(l.source); for (const Wave& w : waves) known.push_back(w.source); for (const Logic& l : logic[0]) for (int k = 0; k < l.outs(); k++) known.push_back(l.source+k); for (const Spring& s : springs) known.push_back(s.source); for (int es : extSrc) known.push_back(es); NF = (int)known.size();
        if (NP > MAXP) throw Error("too many transistors, tubes and diodes at once ("+std::to_string(NP)+" junctions, limit "+std::to_string(MAXP)+")");
        if (NX > MAXX) throw Error("too many capacitors and coils at once"); if (NF > MAXF || NT > 2*MAXF) throw Error("too many delay lines, oscillators and logic chips at once"); if (N > 400) throw Error("too many nodes at once");
        S0.assign(N*N, 0); b0.assign(N, 0); bu.assign(N, 0);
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
        for (const Logic& l : logic[0]) { if (l.kind == 'v') taps[l.b].a = nodes+l.source+1; if (l.self >= 0) taps[l.self].a = nodes+l.source; }
        this->taps = taps;
        for (const Link& c : currents) { if (c.a >= 0) b0[c.a] -= c.v; if (c.b >= 0) b0[c.b] += c.v; }
        for (int k = 0; k < NX; k++) {
            if (int& r = coil[k]; r >= 0) { r += N-coils; gc.push_back(windings[k].z.empty() ? 1/(2*rate*caps[k].v) : 1); put(r, windings[k].core, -windings[k].n); put(windings[k].core, r, -windings[k].n); put(caps[k].a, r, 1); put(caps[k].b, r, -1); put(r, caps[k].a, 1); put(r, caps[k].b, -1); put(r, r, -1e-9); }
            else gc.push_back(2*rate*caps[k].v);
        }
        vector<int> group(nodes+1); for (int k = 0; k <= nodes; k++) group[k] = k;
        auto root = [&](int k) { if (k < 0) k = nodes; while (group[k] != k) k = group[k] = group[group[k]]; return k; }; auto join = [&](int a, int b) { group[root(a)] = root(b); };
        for (const Link& r : fixed) if (std::abs(r.v) > 1e-10) join(r.a, r.b); for (const auto& x : sources) join(x.a, x.b); for (const Link& c : caps) join(c.a, c.b); for (const Pot& p : pots) { join(p.a, p.w); join(p.w, p.b); }
        for (const Device& d : devices) if (d.kind == 'D' && d.plain()) alone[d.port] = root(ports[d.port].a) != root(-1) || root(ports[d.port].b) != root(-1);
        for (Device& d : devices) if (d.kind == 'D') { const int a = ports[d.port].a, b = ports[d.port].b, g = root(-1); if (root(a) != root(b) && (root(a) != g || root(b) != g)) { stamp(S0, a, b, SPARE); d.spare -= SPARE; join(a, b); } }
        for (const auto& [port, k] : cores) ports[port].a = coil[k];
        for (size_t k = 0; k < pots.size(); k++) { const Pot& p = pots[k]; const double mid = 1/std::max(p.r/2, .02); if (p.a != p.w) { halves.push_back({p.a, p.w, mid}); halfOf.push_back(2*(int)k); } if (p.w != p.b) { halves.push_back({p.w, p.b, mid}); halfOf.push_back(2*(int)k+1); } }
        if (sides < 1 || sides > 2) throw Error("one side or two"); const int C = sides, W = 4/C;
        vector<int> devOrd = reorder(W);
        auto place = [&](auto& list, const Device& d) {
            if (list.empty() || list.back().n == W) { list.emplace_back(); list.back().at = nv; nv += d.size(); }
            auto& p = list.back(); const int l = p.n++; for (int s = 0; s < C; s++) p.active |= 1 << (l*C+s); p.add(d, l, C, 2*rate); for (int k = 0; k < d.size(); k++) { slot[d.port+k] = (p.at+k)*W+l; portAt[slot[d.port+k]] = d.port+k; }
        };
        for (int idx : devOrd) { const Device& d = devices[idx]; if (d.kind == 'Q') place(bipolars, d); else if (d.kind == 'J') place(jfets, d); else if (d.kind == 'M') place(mosfets, d); else if (d.kind == 'Z') place(triodes, d); else if (d.kind == 'T') place(korens, d); else if (d.kind == 'N') place(pentodes, d); else if (d.kind == 'A') place(amplifiers, d); else if (d.size() == 1 && d.kind != 'D') place(lone, d); else if (d.kind != 'D') place(pairs, d); }
        for (bool plain : {true, false}) for (int idx : devOrd) { const Device& d = devices[idx]; if (d.kind == 'D' && d.plain() == plain) { if (d.twin) place(twins, d); else place(diodes, d); } }
        auto powTab = [&](double p) -> const PowTab* { for (const PowTab& t : powTabs) if (t.p == p) return &t; return &powTabs.emplace_back(p); };
        for (Triodes& t : triodes) { if (t.sameK) t.tabK = powTab(t.pK); if (t.sameG) t.tabG = powTab(t.pG); }
        // Record optical export handles now that slots are assigned
        for (const Part* q : sp.exportOpt) {
            const bool isLamp = p.models.at(q->model).type == "lamp";
            if (isLamp) optExports.push_back({true, optDrvBulb.at(q), -1, -1});
            else { const int di = optDrvLedDev.at(q); optExports.push_back({false, -1, di, slot[devices[di].port]}); }
        }
        rowsA = nv*W+NX+1+NT+two; strideA = (rowsA+3)&~3; if ((strideA&63) == 0) strideA += 4; colsA = NX+2+NF; strideB = (NX+1+NT+two+3)&~3; kGroups = C == 2 ? (2*nv+3)/4 : nv;
        for (int k = 0; k < nv*W; k++) portOff[k] = portAt[k]*4*nv;
        A.size(strideA*colsA); B.size(strideB*NP); K.size(4*nv*NP); a4.size(strideA/4, colsA); b4.size(strideB/4, NP); k4.size(kGroups, NP); s4.size(nv, NP); state.size((NX+2+NF)*C);
        run = C == 1 ? &Stage::step<1> : &Stage::step<2>;
        auto set = [&](V* x, int r, double a) { for (int s = 0; s < C; s++) ((double*)x)[slot[r]*C+s] = a; };
        for (const Device& d : devices) for (int r = d.port; r < d.port+d.size(); r++) {
            const bool tube = d.tube(), pn = !tube && (d.kind != 'M' || (r > d.port && d.is != 0)) && (d.kind != 'A' || r == d.port) && d.kind != 'R', diode = d.kind == 'D' || (d.kind == 'O' && r == d.port), cell = (d.kind == 'O' && !diode) || d.kind == 'R', core = d.kind == 'C', off = (diode && !d.twin) || d.kind == 'Q', plainOff = d.kind == 'D' && d.plain() && !d.twin;
            const double good = cell ? 1 : !tube ? TOL : r == d.port ? .02 : .4, bold = cell ? 20 : core ? .5 : !tube ? .05 : r == d.port ? 1.5 : 20, crossing = d.nf*std::max(16., std::log(d.nf/(1.4*d.is)));
            set(sharp, r, 1/good); set(lead, r, bold); set(steady, r, bold > .1 ? -1. : 0.); set(idle, r, off ? 0 : d.twin ? .3 : -1e9); set(both, r, d.twin ? .3 : -1e9); set(sink, r, plainOff ? -1e9 : off ? -1 : 0); set(mirror, r, std::bit_cast<double>(uint64_t(d.twin) << 63)); set(offCut, r, plainOff ? -45*d.nf : -1e30);
            set(top, r, cell || core || !pn ? 1e9 : diode || d.kind == 'M' || d.kind == 'A' ? crossing : 16*d.nf); set(tight, r, core ? 1e9 : 2.4*d.nf); set(far, r, core ? 1 : !tube ? 1e9 : r == d.port ? 200 : 1000); first[r] = cell || tube ? 20 : core ? 1 : pn ? 3.2*d.nf : 1;
        }
        for (const Pentodes& p : pentodes) plates.push_back(p.at+2); for (const Amplifiers& p : amplifiers) inputs.push_back(p.at+1);
        auto moving = [&](int port, int s) -> Device& { for (auto* list : {&lone, &pairs}) for (Others& p : *list) if (const int l = slot[port]-p.at*W; l >= 0 && l < W) return p.d[l*C+s]; throw Error("a part got lost"); };
        for (int s = 0; s < C; s++) {
            for (const Filament& f : filaments) bulbs.push_back({f, &moving(devices[f.of].port, s), slot[devices[f.of].port]*C+s});
            for (const Cell& c : cells) glows.push_back({c, &moving(devices[c.of].port, s), slot[devices[c.led < 0 ? c.of : c.led].port]*C+s, c.lamp < 0 ? -1 : c.lamp+s*(int)filaments.size(), c.extOpt, c.extLamp, s});
            for (const auto& [port, f] : frictions) { drags.push_back({port, slot[port]*C+s, std::make_unique<Friction>(*f)}); moving(port, s).friction = drags.back().friction.get(); }
        }
        if (C == 2) { lines[1] = lines[0]; logic[1] = logic[0]; }
        flips = bipolars.size() && std::count_if(devices.begin(), devices.end(), [](const Device& d) { return d.kind == 'Q'; }) > 1 && lines[0].empty() && waves.empty() && logic[0].empty() && springs.empty() && !nExt && cells.empty() && cores.empty() && mosfets.empty() && triodes.empty() && korens.empty() && pentodes.empty() && amplifiers.empty() && lone.empty() && pairs.empty() && std::all_of(windings.begin(), windings.end(), [](const Winding& w) { return w.z.empty(); });
        if (flips) {
            fine.A = A; fine.B = B; fine.K = K; fine.a4 = a4; fine.b4 = b4; fine.k4 = k4; fine.gc = gc; for (int k = 0; k < NX; k++) fine.gc[k] *= coil[k] < 0 ? SLOW : 1./SLOW;
            auto places = [&](auto& list, auto& to) { to = list; for (auto& p : to) { p.n = 0; p.active = 0; } };
            places(bipolars, fine.bipolars); places(jfets, fine.jfets); places(twins, fine.twins); places(diodes, fine.diodes);
            auto again = [&](auto& list, const Device& d) { for (auto& p : list) if (const int l = slot[d.port]-p.at*W; l >= 0 && l < W) { p.n = std::max(p.n, l+1); for (int s = 0; s < C; s++) p.active |= 1 << (l*C+s); p.add(d, l, C, 2*rate*SLOW); } };
            for (const Device& d : devices) if (d.kind == 'Q') again(fine.bipolars, d); else if (d.kind == 'J') again(fine.jfets, d); else if (d.twin) again(fine.twins, d); else again(fine.diodes, d);
        }
        sizes(std::make_integer_sequence<int, MAXP>()); values = knobs; values.push_back(sp.guitar.volume); values.push_back(sp.guitar.tone);
        if (live) { base(); if (flips) { zoom(); base(); zoom(); } fold(); calm(); }
    }

    void turn(int control, double value) { values[control] = value; }
    void fold() { if (!live) return; if (fold(values)) calmed = false; fine.stale = true; }
    void calm() { if (!live) return; if (!calmed) tighten(); fine.stale = calmed = true; }
    double effort() const { return live ? (strideA*colsA+strideB*NP+4.*nv*NP)*(1+ease.moving.size()) : 0.; }

    void rest(bool warm = false, int side = -1) {
        for (auto& [port, f] : frictions) f->rest();
        for (const Cell& c : cells) if (c.extOpt >= 0) { Device& d = devices[c.of]; double s; d.g = c.extLamp ? d.dark+d.ra*extOptDC[c.extOpt] : d.lit(extOptDC[c.extOpt], s); }
        if (!warm || !dc(true)) if (!dc(false) && (amplifiers.empty() || !dc(false, 40)) && !wake()) throw Error("no resting point found");
        for (int t = 0; t < 100 && (filaments.size() || std::any_of(cells.begin(), cells.end(), [](const Cell& c) { return c.led >= 0; })); t++) {
            double most = 0; for (Filament& f : filaments) { Device& d = devices[f.of]; const double was = d.g; d.g = f.rest(rv[d.port]*rv[d.port]*was); most = std::max(most, std::abs(d.g/was-1)); }
            for (const Cell& c : cells) if (c.lamp >= 0) { Device& d = devices[c.of]; const double was = d.g; d.g = d.dark+d.ra*filaments[c.lamp].glow; most = std::max(most, std::abs(d.g/was-1)); }
            for (const Cell& c : cells) if (c.led >= 0) { Device& d = devices[c.of]; const Device& e = devices[c.led]; double s; const double was = d.g, to = d.lit(e.is*(ex(rv[e.port]/e.nf)-1), s); d.g = t < 10 ? to : std::sqrt(to*was); most = std::max(most, std::abs(to/was-1)); }
            if (most < 1e-9) break; if (!dc(true) && !dc(false)) throw Error("no resting point found");
        }
        double g[9], h[9]; for (const Device& d : devices) pedal::device(d, rv+d.port, ri+d.port, g, rq+d.port, h);
        if (live) {
            for (int s = 0; s < sides; s++) if (side < 0 || side == s) settle(s);
            if (side < 0) for (Wave& w : waves) w.phase = 0;
        }
    }

    PEDAL_INLINE void stepRun(const double* u, double* out) { (this->*run)(u, out); }
    template<int C> PEDAL_INLINE void stepDirect(const double* u, double* out) { step<C>(u, out); }
    double tapDC(int k) const { return k <= -2 ? extTapDC[-2-k] : k >= 0 ? across(operating, taps[k].a, taps[k].b) : 0.; }
    double optDC(int k) const { const OptExport& e = optExports[k]; if (e.isLamp) return filaments[e.bulbIdx].glow; const Device& d = devices[e.devIdx]; return d.is*(ex(rv[d.port]/d.nf)-1); }
    PEDAL_INLINE double optOut(int k, int s) const { const OptExport& e = optExports[k]; return e.isLamp ? bulbs[s*filaments.size()+e.bulbIdx].wire.glow : ((const double*)i)[e.portSlot*sides+s]; }
    double outDC(int which) const { return outs[which] >= 0 ? operating[outs[which]] : 0.; }

private:
    struct Link { int a, b; double v; };
    struct Source { int a, b; double v; bool input; };
    struct Flow { int port, a, b; double share; };
    struct Controlled { char kind; int a, b, c, d; double v; string source; };
    struct Cell {
        int of; double tau, rise, lag, light; int lamp = -1, led = -1, extOpt = -1; bool extLamp = false; double loss(double g) const { return rise*g*g/(1+rise*tau*g); }
        void follow(Device& d, double steady) { light += lag*(loss(steady)-light); d.g += light-loss(d.g); }
    };
    struct Filament {
        static constexpr double WIEN = 23980, ROOM = 300; int of; double watts, hot, power, temp, share, heat, gamma, x = 1, glow = 1;
        double lost(double x) const { const double r = ROOM/temp; return watts*((1-share)*(x*x*x*x-r*r*r*r)+share*(x-r)); }
        double set(double to) { x = std::clamp(to, ROOM/temp, 2.); glow = std::exp(gamma*WIEN/temp*(1-1/x)); return std::pow(x, -power)/hot; }
        double follow(double volts, double g) { return set(x+heat*(volts*volts*g-lost(x))); }
        double rest(double in) { double a = ROOM/temp, b = 2; for (int k = 0; k < 60; k++) { const double m = (a+b)/2; (lost(m) < in ? a : b) = m; } return set(a); }
    };
    struct OptExport { bool isLamp; int bulbIdx, devIdx, portSlot; };
    vector<OptExport> optExports;
    vector<int> extSrc; int nExt = 0;
    vector<std::pair<int, std::unique_ptr<Friction>>> frictions;           // by port
    vector<Cell> cells; vector<Filament> filaments; vector<Line> lines[2]; vector<Wave> waves; vector<Logic> logic[2]; vector<Spring> springs; vector<Link> taps; vector<int> known; int NF = 0, NT = 0;   // known: the sources of lines, waves, logic and springs, in that order; taps: what goes into the lines, logic and springs, read after every step
    // A coil that shares a core. Its state is a voltage: v - z*i of all coils it feels, which holds up when they are coupled completely. n: its turns on a core that saturates.
    struct Winding { int core = -1; double n = 0; vector<std::pair<int, double>> z; };
    vector<Winding> windings; vector<std::pair<int, int>> cores;            // for every capacitor and coil; the port of a core and the coil that carries its flux
    struct Pot { int a, w, b; double r; char taper; int control; double scale; };
    vector<Link> fixed, caps, ports; vector<Flow> flows; vector<int> coil; int coils = 0;   // coil: its row, -1 for a capacitor
    vector<Pot> pots; vector<Device> devices; std::map<std::tuple<string, int, int>, int> back; vector<double> S0, b0, bu, gc, work, rhs, values;   // back: diodes that another could join the other way round
    struct Matrix { vector<V> x; void size(size_t n) { x.assign(n/4+2, 0.); } double* data() { return (double*)x.data(); } const double* data() const { return (const double*)x.data(); } double& operator[](size_t k) { return data()[k]; } };
    // A matrix as step() reads it. Much of it is zero, or so small that nobody would ever measure it: what a spring does to the power amplifier. So it is cut into strips
    // of one to six vectors of rows, and each keeps only the columns that do something in it, one after another.
    struct Packed {
        static constexpr int MOST = 6; struct Strip { int from, rows, count; size_t at, to; };
        vector<V> x; vector<int> column, xcol; vector<Strip> strips; vector<std::array<uint64_t, 4>> used; vector<double> cost; vector<int> cut; int count = 0, groups = 0, cols = 0; bool full = false;   // full: hardly anything is left out, and the matrix as it is reads faster
        void size(int rows, int columns) { groups = rows; cols = columns; x.assign((size_t)groups*cols+1, 0.); column.assign((size_t)groups*cols+1, 0); xcol.assign((size_t)groups*cols+1, 0); strips.resize(groups+1); used.resize(groups+1); cost.resize(groups+1); cut.resize(groups+1); }
        // row, col: how large a number in that row and column may be before it matters is limit*row/col. once: a row serves both sides
        template<class Row, class Col> void plan(const double* m, bool once, double limit, Row row, Col col) {
            if (groups <= 0 || cols <= 0) { count = 0; full = false; return; }
            const int stride = 4*groups;
            for (int g = 0; g < groups; g++) {
                used[g] = {}; double least[4]; for (int l = 0; l < 4; l++) { const int r = 4*g+l; double most = 0; for (int c = 0; c < cols; c++) most = std::max(most, std::abs(m[c*stride+r])*col(c)); least[l] = limit*std::min(row(r), most); }
                for (int c = 0; c < cols; c++) for (int l = 0; l < 4; l++) if (std::abs(m[c*stride+4*g+l])*col(c) > least[l]) used[g][c>>6] |= 1ull << (c&63);
            }
            cost[0] = 0;                                                   // the cheapest way to cut: a column takes as long as its rows, but never less than the wait for a sum
            for (int e = 1; e <= groups; e++) {
                std::array<uint64_t, 4> all = {}; cost[e] = 1e300;
                for (int r = 1; r <= std::min(MOST, e); r++) {
                    int n = 0; for (int w = 0; w < 4; w++) n += std::popcount(all[w] |= used[e-r][w]);
                    const double t = cost[e-r]+12+n*(once ? std::max(2*r+1, 8) : std::max(r+1, 4)); if (t < cost[e]) { cost[e] = t; cut[e] = r; }
                }
            }
            count = 0; for (int e = groups; e; e -= cut[e]) strips[count++] = {e-cut[e], cut[e]}; size_t at = 0, to = 0;
            for (int k = 0; k < count; k++) {
                Strip& p = strips[k]; std::array<uint64_t, 4> all = {}; for (int g = 0; g < p.rows; g++) for (int w = 0; w < 4; w++) all[w] |= used[p.from+g][w]; p.at = at; p.to = to; p.count = 0;
                for (int c = 0; c < cols; c++) if (all[c>>6]>>(c&63)&1) { xcol[to] = column[to] = c; to++; p.count++; at += p.rows; }
            }
            full = !once && (size_t)groups*cols <= 1024 && at > .85*groups*cols;
        }
        void remap(const int* to) { for (int k = 0; k < count; k++) for (int j = 0; j < strips[k].count; j++) xcol[strips[k].to+j] = to[column[strips[k].to+j]]; }
        void fill(const double* m) {
            if (full) return; const int stride = 4*groups; V* to = x.data();
            for (int k = 0; k < count; k++) { const Strip& p = strips[k]; const int* c = column.data()+p.to; for (int j = 0; j < p.count; j++) { const double* from = m+c[j]*stride+4*p.from; for (int g = 0; g < p.rows; g++) *to++ = V::any(from+4*g); } }
        }
        void fillHalf(const double* m, int srcStride) {
            V* to = x.data();
            for (int k = 0; k < count; k++) { const Strip& p = strips[k]; const int* c = column.data()+p.to; for (int j = 0; j < p.count; j++) { const double* col = m+c[j]*srcStride; for (int g = 0; g < p.rows; g++) { const int r = 8*(p.from+g); alignas(32) double t[4] = {r < srcStride ? col[r] : 0., r+2 < srcStride ? col[r+2] : 0., r+4 < srcStride ? col[r+4] : 0., r+6 < srcStride ? col[r+6] : 0.}; *to++ = V::load(t); } } }
        }
        void shape(const Packed& o) { count = o.count; full = o.full; std::copy(o.strips.begin(), o.strips.begin()+count, strips.begin()); std::copy(o.column.begin(), o.column.end(), column.begin()); std::copy(o.xcol.begin(), o.xcol.end(), xcol.begin()); }   // the same cut, for other numbers
    };
    // What a knob does to the matrices. Each half of a pot is a branch whose conductance alone changes, so the circuit is solved once, with every pot in its middle, and a turned knob only takes away
    // what its branches change: P holds what a current through each branch does to every row, Q what every column does to the voltage across it, and in its last columns what the branches do to each other.
    // Branches at rest are worked into a second set (1), so a move costs no more than the branches that move. In the middle no branch is far from any of its values in the direction that would cost digits.
    struct Ease { Matrix A, B, K, P, A1, B1, K1, P1; vector<double> Q, Q1, off; vector<int> moving, still, every; vector<char> moves; Packed a, b, k; bool fresh = true; } ease;   // off: conductances, less those in the middle; a, b, k: how to cut the matrices so that it holds wherever the knobs stand
    bool calmed = false; vector<Link> halves; vector<int> halfOf; vector<V> share;              // the branches, with their conductance in the middle; twice their pot, plus one for its lower half
    Matrix A, B, K, state; Packed a4, b4, k4; int nodes = 0, outs[2] = {}, rowsA, strideA, colsA, strideB, kGroups = 0; bool two = false;   // outs: the nodes heard, the second only if there are two
    // What moves by itself on every side: photocells, the filaments that light them, and the friction in cores
    struct Bulb { Filament wire; Device* device; int lane; }; vector<Bulb> bulbs; struct Glow { Cell cell; Device* device; int lane, bulb, extOpt = -1; bool extLamp = false; int side = 0; }; struct Drag { int port, lane; std::unique_ptr<Friction> friction; }; vector<Glow> glows; vector<Drag> drags;
    vector<Bipolars> bipolars; vector<Jfets> jfets; vector<Mosfets> mosfets; vector<Twins> twins; vector<Diodes> diodes; vector<Triodes> triodes; vector<Korens> korens; vector<Pentodes> pentodes; vector<Amplifiers> amplifiers; vector<Others> lone, pairs; std::deque<PowTab> powTabs;
    // flips: transistors that may feed each other, and nothing here that flip() could not follow; last: the state one step ago, or its change within a short step
    static constexpr int HARD = 30, SLOW = 16, CREEP = 1000; bool flips = false, slow = false; double last[2*(MAXX+2*MAXF+12)] = {}; V flow[MAXP];
    struct Fine { Matrix A, B, K; Packed a4, b4, k4; Ease ease; vector<double> gc; vector<Bipolars> bipolars; vector<Jfets> jfets; vector<Twins> twins; vector<Diodes> diodes; V reach[MAXP]; bool floating = false, stale = true; } fine;
    bool alone[MAXP] = {};                                                 // a diode without charge at a node that only diodes reach: even its smallest slope counts
    bool floating = false;                                                 // a node that only devices reach, like the middle of two diodes in a row
    int nv = 0, slot[MAXP] = {}, portAt[4*MAXP] = {}, portOff[4*MAXP] = {}; vector<int> plates, inputs;   // vectors of junctions; the place of every port among them, counted in numbers of one side, and back; the vectors with plates of pentodes and with inputs of transconductance amplifiers
    V v[MAXP], vold[MAXP], dold[MAXP], i[MAXP], q[MAXP], past[MAXP];       // voltages, those of the last step and their change; currents; charges as currents
    // reach: the most a junction's current moves any junction. sharp: one over what is good enough. lead: how far the first guess may go, and farther below `idle`, or between -both and both; sink: how far down then.
    // steady: it always follows the bend. top: where a volt more starts to matter more than the circuit around it, then in steps of `tight`; mirror: the same on the other side; far: the most in one step.
    V reach[MAXP], sharp[MAXP], lead[MAXP], steady[MAXP], idle[MAXP], both[MAXP], sink[MAXP], top[MAXP], tight[MAXP], far[MAXP], mirror[MAXP], offCut[MAXP];
    struct Row { const V* w; int16_t from, count, on; };
    alignas(32) double KU[MAXP*(4*MAXP)], J[(MAXP+1)*(2*MAXP+4)+4], S[MAXP*(4*MAXP)]; Packed s4; int sSlot[MAXP] = {}, nS = 0; bool ready = false; int uses = 0, lull = 0, pause = 0;   // the kept inverse minus identity; its nonzero columns; how often it served
    alignas(32) double room[4*MAXP+2*(MAXX+2*MAXF+8)], nextBuf[2*(MAXX+2*MAXF+12)], deltaBuf[4*MAXP+8], leapBuf[4*MAXP], goneBuf[4*MAXP], fBuf[4*MAXP+8], baseBuf[4*MAXP+8], rBuf[4*MAXP+8];
    alignas(32) V nowBuf[MAXP]; Row rowsBuf[3][MAXP];
    void (Stage::*run)(const double*, double*) = nullptr;

    void settle(int s) {                                                   // one side to the resting point
        const int C = sides; auto set = [&](V* x, int k, double a) { ((double*)x)[k*C+s] = a; };
        for (int k = 0; k < nv*4/C; k++) for (V* x : {v, vold, dold, i, q, past}) set(x, k, 0);
        for (int k = 0; k < NP; k++) { set(v, slot[k], rv[k]); set(vold, slot[k], rv[k]); set(i, slot[k], ri[k]); set(past, slot[k], 2*rate*rq[k]); }
        state[s] = 1; state[C+s] = 0;
        for (int k = 0; k < NX; k++) {
            double x = coil[k] < 0 ? gc[k]*across(operating, caps[k].a, caps[k].b) : -operating[coil[k]]; if (const auto& z = windings[k].z; !z.empty()) { x = 0; for (const auto& [j, h] : z) x -= h*operating[coil[j]]; }
            state[(2+k)*C+s] = x;
        }
        for (int k = 0; k < NX; k++) last[k*C+s] = state[(2+k)*C+s];
        for (size_t k = 0; k < bulbs.size(); k++) if (Bulb& b = bulbs[k]; b.lane%C == s) { b.device->g = devices[b.wire.of].g; b.wire = filaments[k%filaments.size()]; }
        for (Glow& g : glows) if (g.lane%C == s) { double t; g.device->g = (g.extOpt >= 0 || g.bulb >= 0) ? devices[g.cell.of].g : g.device->lit(((double*)i)[g.lane], t); g.cell.light = g.cell.loss(g.device->g); }
        for (Drag& d : drags) if (d.lane%C == s) { d.friction->rest(); d.friction->follow(((double*)v)[d.lane]); }
        for (Line& l : lines[s]) { if (l.sweep != -1) l.swept(tapDC(l.sweep)); l.fill(tapDC(l.tap)); }
        if (s == 0) for (Wave& w : waves) if (w.tap != -1) w.swept(tapDC(w.tap));
        for (Logic& l : logic[s]) l.rest([&](int k) { return tapDC(k); });
        for (Spring& sp : springs) sp.reset(s, tapDC(sp.tap));
        for (int k = 0; k < nExt; k++) extIn[k*C+s] = extDC[k];
        for (int k = 0; k < (int)extTapDC.size(); k++) extTap[k*C+s] = extTapDC[k];
        for (int k = 0; k < NT; k++) nextBuf[(NX+1+k)*C+s] = tapDC(k);
        lastNext = nextBuf;
    }

    static string ground(const string& n) { return n == "gnd" ? "0" : n; }
    static double across(const vector<double>& x, int a, int b) { return (a >= 0 ? x[a] : 0)-(b >= 0 ? x[b] : 0); }
    void stamp(vector<double>& S, int a, int b, double g) const { if (a == b) return; if (a >= 0) S[a*N+a] += g; if (b >= 0) S[b*N+b] += g; if (a >= 0 && b >= 0) { S[a*N+b] -= g; S[b*N+a] -= g; } }

    template<class Inner, class Cap, class Held> void device(const Pedal& p, const Part& q, const int* n, Inner inner, Cap cap, Held held) {
        const Model& m = p.models.at(q.model); Device d{q.kind, (int)ports.size()}; if (d.kind == 'U') d.kind = 'T'; if (d.kind == 'Y') d.kind = 'A'; if (d.tube()) d.kind = m.type == "triode" ? 'T' : m.type == "dztriode" ? 'Z' : m.type == "cltriode" ? 'Y' : 'N';
        auto series = [&](int a, const char* key) { const double r = m.get(key, 0); if (r <= 0) return a; const int k = inner(q.name+"."+key); fixed.push_back({a, k, 1/r}); return k; };
        auto inverse = [&](const char* k) { const double x = m.get(k, 0); return x > 0 ? 1/x : 0.; };
        const double fc = m.get("fc", .5), many = q.many;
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
        } else if (q.kind == 'Y') {                                        // without numbers an LM13700 after Texas Instruments' data sheet
            const double is = m.get("is", 4e-16); if (!(is > 0)) throw Error(q.name+": IS must be above zero");
            auto junction = [&](int a, int c, double is, double nf) { Device e{'D', (int)ports.size()}; ports.push_back({a, c, 0}); e.is = is; e.nf = nf; devices.push_back(e); return e.port; };
            auto leak = [&](int a, int b) { if (a != b) fixed.push_back({a, b, 5e-11}); };   // 20 gigaohms, or a pin that only junctions, capacitors and currents reach has no resting point that numbers can find
            if (q.nodes.size() == 3) {                                     // in out V+. Two transistors in a row are one junction at twice the voltage; the first base gets next to nothing
                const double gain = std::max(m.get("bb", 74), 1.), base = 1/(gain*gain); const int k = junction(n[0], n[1], is*std::sqrt(gain), 2*VT); leak(n[0], n[1]); flows.push_back({k, n[0], n[1], base}); flows.push_back({k, n[2], n[1], 1-base}); return;
            }
            const int out = n[0], plus = n[1], minus = n[2], bias = n[3], high = n[4], low = n[5], k = d.port; const double base = .5/std::max(m.get("bf", 125), 1.), volts = VT*std::log(5e-4/is);
            ports.push_back({bias, low, 0}); ports.push_back({plus, minus, 0}); d.is = is; d.nf = 2*VT; devices.push_back(d);   // the mirror at the bias pin is two junctions high
            flows.push_back({k, bias, low, 1}); flows.push_back({k, high, low, 2}); flows.push_back({k, plus, low, base}); flows.push_back({k, minus, low, base});   // the supply feeds the pair and its mirrors; the bases of the pair
            flows.push_back({k+1, low, out, 1}); flows.push_back({k+1, plus, minus, base});
            junction(out, held(q.name+".high", high, -volts-m.get("high", .8)), is, VT); junction(held(q.name+".low", low, volts+m.get("low", .6)), out, is, VT);   // so near the output gets to the supplies, at 500 uA
            leak(high, out); leak(out, low); leak(bias, low); if (q.nodes.size() == 7) for (int to : {plus, minus}) { junction(n[6], to, is, VT); leak(n[6], to); }
            return;
        } else if (q.kind == 'M') {                                        // drain gate source bulk
            const double rs = m.get("rs", 0); const int dr = series(n[0], "rd"), s = series(n[2], "rs"), g = n[1], b = n[3]; const bool pch = m.type == "pmos", body = b == n[2] && rs <= 0;
            const double w = q.width; auto pn = [&](int a, int c) { return pch ? Link{c, a, 0} : Link{a, c, 0}; };
            ports.push_back(pn(g, s)); ports.push_back(pn(s, dr)); d.nf = VT; d.vto = (pch ? -1 : 1)*m.get("vto", 0); d.beta = m.get("kp", 2e-5)*w/2; d.lambda = m.get("lambda", 0);
            cap(g, s, m.get("cgso", 0)*w*1e-4); cap(g, dr, m.get("cgdo", 0)*w*1e-4); const double is = m.get("is", 1e-14), pb = m.get("pb", .8), mj = m.get("mj", .5);
            if (body) { d.is = is; d.jb.set(m.get("cbd", 0), pb, mj, fc); }
            else { devices.push_back(d); for (auto [to, c] : {std::pair{s, "cbs"}, {dr, "cbd"}}) if (to != b) { Device e{'D', (int)ports.size()}; ports.push_back(pn(b, to)); e.is = is; e.ja.set(m.get(c, 0), pb, mj, fc); devices.push_back(e); } return; }
        } else if (d.kind == 'N') {                                        // plate grid screen cathode
            for (int k : {1, 2, 0}) ports.push_back({n[k], n[3], 0});
            d.mu = m.get("mu", 10.7); d.ex = m.get("ex", 1.31); d.kg1 = m.get("kg1", 1672)/many; d.kg2 = m.get("kg2", 4500)/many; d.kp = m.get("kp", 41.16); d.kvb = m.get("kvb", 12.7); d.rgk = m.get("rgk", 2e4)/many; d.vg = m.get("vg", 13); d.kn = m.get("kn", 3);
            if (const double a = m.get("vs1", 0), b = m.get("vs2", 0); a > 0 || b > 0) { d.turned = 1.5707963267948966; d.near1 = a > 0 ? 1/a : 0; d.near2 = b > 0 ? 1/(b*b) : 0; }
            cap(n[1], n[3], many*m.get("cgk", 0)); cap(n[1], n[0], many*m.get("cgp", 0)); cap(n[0], n[3], many*m.get("cpk", 0));
        } else if (d.kind == 'Z' || d.kind == 'Y') {                       // plate grid cathode; without numbers Dempwolf and Zoelzer's 12AX7
            ports.push_back({n[1], n[2], 0}); ports.push_back({n[0], n[2], 0});
            if (d.kind == 'Y') { d.mu = m.get("mu", 100); d.g = many*m.get("k", 1.73e-6); }
            else { d.g = many*m.get("g", 2.242e-3); d.mu = m.get("mu", 103.2); d.ex = m.get("gamma", 1.26); d.c = m.get("c", 3.4); d.gg = many*m.get("gg", 6.177e-4); d.xg = m.get("xi", 1.314); d.cg = m.get("cg", 9.901); d.ig0 = many*std::max(m.get("ig0", 8.025e-8), 0.); }
            cap(n[1], n[2], many*m.get("cgk", 0)); cap(n[1], n[0], many*m.get("cgp", 0)); cap(n[0], n[2], many*m.get("cpk", 0));
        } else if (d.kind == 'T') {                                        // plate grid cathode
            ports.push_back({n[1], n[2], 0}); ports.push_back({n[0], n[2], 0});
            d.mu = m.get("mu", 100); d.ex = m.get("ex", 1.4); d.kg1 = m.get("kg1", 1060)/many; d.kp = m.get("kp", 600); d.kvb = m.get("kvb", 300); d.gg = many*m.get("gg", 6e-4); d.cg = m.get("cg", 10); d.xg = m.get("xg", 1.3);
            cap(n[1], n[2], many*m.get("cgk", 0)); cap(n[1], n[0], many*m.get("cgp", 0)); cap(n[0], n[2], many*m.get("cpk", 0));
        } else if (d.kind == 'O' && m.type == "lamp") {                    // the filament, then its cells; without numbers a bulb of 28 V and 40 mA
            const double volts = m.get("volts", 28), amps = m.get("amps", .04), temp = m.get("temp", 2200), cold = m.get("cold", volts/amps/6.5); if (volts <= 0 || amps <= 0 || cold <= 0 || temp < 600) throw Error(q.name+": what lamp is this?");
            const int first = (int)filaments.size(); Filament f{(int)devices.size(), volts*amps, volts/amps, std::log(volts/amps/cold)/std::log(temp/Filament::ROOM), temp, m.get("lead", .1), 0, m.get("gamma", .7)};
            f.heat = 1/(rate*temp*m.get("heat", 2.6e-5*volts*amps/1.12*std::pow(amps/.04, 2./3)));   // tungsten wire as thick and long as such a lamp needs
            d.kind = 'R'; d.g = f.rest(volts*amps/4); d.c = amps/volts; fixed.push_back({n[0], n[1], d.c}); ports.push_back({n[0], n[1], 0}); devices.push_back(d); filaments.push_back(f);
            for (size_t k = 2; k < q.nodes.size(); k += 2) {
                Device c{'R', (int)ports.size()}; c.dark = 1/m.get("dark", 1e7); c.ra = m.get(("s"+std::to_string(k/2)).c_str(), 1)/m.get("ohms", 5000); c.g = c.dark+c.ra*f.glow; c.c = c.dark; fixed.push_back({n[k], n[k+1], c.c}); ports.push_back({n[k], n[k+1], 0});
                cells.push_back({(int)devices.size(), rate*m.get("tau", .0024), m.get("rise", 1.18e7)/rate, 1/(rate*m.get("lag", .00165)), 0, first}); devices.push_back(c);
            }
            return;
        } else if (d.kind == 'O') {                                        // anode cathode, then two nodes for every cell; without numbers a VTL5C3 after PerkinElmer's curves
            const int k = series(n[1], "rs"); ports.push_back({n[0], k, 0}); ports.push_back({n[2], n[3], 0}); d.is = m.get("is", 1.5e-28); d.nf = VT*m.get("n", 1);
            d.pa = m.get("pa", 1.673); d.pb = m.get("pb", .723); d.ra = m.get("ra", 17740)*std::pow(1e-3, d.pa); d.rb = m.get("rb", 12540)*std::pow(1e-3, d.pb); d.dark = 1/m.get("dark", 1e7);
            const int led = (int)devices.size(); Cell cell{led, rate*m.get("tau", .0024), m.get("rise", 1.18e7)/rate, 1/(rate*m.get("lag", .00165)), 0}; auto share = [&](size_t k) { return m.get(("s"+std::to_string(k/2)).c_str(), 1); };
            Device c = d; c.kind = 'R'; d.ra /= share(2); d.rb /= share(2); devices.push_back(d); cells.push_back(cell); cell.led = led;
            for (size_t k = 4; k < q.nodes.size(); k += 2) {               // each further one a conductance of its own, with the curve of the first
                Device e = c; e.port = (int)ports.size(); e.ra /= share(k); e.rb /= share(k); e.g = e.c = e.dark; fixed.push_back({n[k], n[k+1], e.c}); ports.push_back({n[k], n[k+1], 0}); cell.of = (int)devices.size(); cells.push_back(cell); devices.push_back(e);
            }
            return;
        } else {
            const auto other = back.find({q.model, n[1], n[0]}); if (n[0] != n[1] && other != back.end()) { devices[other->second].twin = true; back.erase(other); return; }
            const int k = series(n[1], "rs"); ports.push_back({n[0], k, 0}); back[{q.model, n[0], n[1]}] = (int)devices.size();
            d.is = m.get("is", 1e-14); d.nf = VT*m.get("n", 1); d.tf = m.get("tt", 0); d.ja.set(m.get("cjo", 0), m.get("vj", 1), m.get("m", .5), fc);
        }
        devices.push_back(d);
    }

    // K lines. Coupled coils feel each other's current. On a core that saturates every winding is a perfect transformer behind its leakage, to a node that stands for
    // the core, counted in turns of which one ampere reaches the knee. There the magnetising coil carries the flux, and the core draws what it takes beyond the knee.
    template<class Inner> void couple(const Pedal& p, const vector<const Part*>& parts, const std::map<string, int>& wound, Inner inner) {
        for (int k = 0; k < (int)ports.size(); k++) if (std::none_of(flows.begin(), flows.end(), [&](const Flow& f) { return f.port == k; })) flows.push_back({k, ports[k].a, ports[k].b, 1});
        windings.resize(caps.size()); vector<int> all; for (const auto& [name, k] : wound) if (k >= 0) { all.push_back(k); windings[k].z.push_back({k, 2*rate*caps[k].v}); }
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
            devices.push_back(d); ports.push_back({-1, -1, 0}); flows.push_back({d.port, core, -1, 1});
        }
        const int n = (int)all.size(); vector<double> M(n*n); for (int a = 0; a < n; a++) { M[a*n+a] = 1; if (windings[all[a]].core < 0) for (const auto& [j, z] : windings[all[a]].z) for (int b = 0; b < n; b++) if (b != a && all[b] == j) M[a*n+b] = z/(2*rate*std::sqrt(caps[all[a]].v*caps[j].v)); }
        for (int c = 0; c < n; c++) {                                      // couplings that contradict each other would make energy from nothing
            const double d = M[c*n+c]; bool bad = d < -1e-9; for (int r = c+1; r < n; r++) { if (d < 1e-9) { bad |= std::abs(M[r*n+c]) > 1e-6; continue; } const double h = M[r*n+c]/d; for (int k = c+1; k < n; k++) M[r*n+k] -= h*M[c*n+k]; }
            if (bad) throw Error("the couplings of the coils contradict each other: write all coils of a transformer in one K line");
        }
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

    double half(int j, const vector<double>& knobs) const { const Pot& p = pots[halfOf[j]/2]; const double t = pedal::taper(p.taper, knobs[p.control]*p.scale); return 1/std::max(p.r*(halfOf[j]&1 ? 1-t : t), .02); }

    // Group capacitors/coils and same-kind devices by their linear sparsity pattern so rows in the same SIMD vector share the same active columns.
    vector<int> reorder(int W) {
        vector<int> devOrd(devices.size()); for (size_t k = 0; k < devices.size(); k++) devOrd[k] = (int)k;
        if (NX < 5 && (int)devices.size() <= W) return devOrd;
        const int m = NX+NP+2+NF; work.assign(N*N, 0); std::copy(S0.begin(), S0.end(), work.begin()); rhs.assign(N*m, 0);
        for (const Link& h : halves) stamp(work, h.a, h.b, h.v); for (int k = 0; k < nodes; k++) work[k*N+k] += 1e-13;
        for (int k = 0; k < NX; k++) {
            if (coil[k] < 0) { stamp(work, caps[k].a, caps[k].b, gc[k]); continue; }
            double* r = &work[coil[k]*N]; if (const auto& z = windings[k].z; !z.empty()) { for (const auto& [j, h] : z) r[coil[j]] = -h; continue; }
            if (caps[k].a >= 0) r[caps[k].a] = gc[k]; if (caps[k].b >= 0) r[caps[k].b] = -gc[k]; r[coil[k]] = -1;
        }
        auto from = [&](const Link& l, int c, double x) { if (l.a >= 0) rhs[l.a*m+c] += x; if (l.b >= 0) rhs[l.b*m+c] -= x; };
        for (int k = 0; k < NF; k++) rhs[(nodes+known[k])*m+2+NX+NP+k] = 1;
        for (int r = 0; r < N; r++) { rhs[r*m] = b0[r]; rhs[r*m+1] = bu[r]; }
        for (int k = 0; k < NX; k++) if (coil[k] >= 0) rhs[coil[k]*m+2+k] = 1; else from(caps[k], 2+k, 1);
        for (const Flow& f : flows) from({f.a, f.b, 0}, 2+NX+f.port, -f.share);
        try { solve(work, rhs, N, m); } catch (...) { return devOrd; }
        auto pick = [&](const Link& l, int c) { return (l.a >= 0 ? rhs[l.a*m+c] : 0)-(l.b >= 0 ? rhs[l.b*m+c] : 0); };
        auto volt = [&](int k, int c) { const Winding& w = windings[k]; const double x = pick(caps[k], c); return w.core < 0 ? x : x-w.n*rhs[w.core*m+c]; };
        using Mask = std::array<uint64_t, 4>;
        auto pop = [](const Mask& a) { int n = 0; for (int w = 0; w < 4; w++) n += std::popcount(a[w]); return n; };
        auto mOr = [](const Mask& a, const Mask& b) { Mask r; for (int w = 0; w < 4; w++) r[w] = a[w]|b[w]; return r; };
        auto mXor = [](const Mask& a, const Mask& b) { int n = 0; for (int w = 0; w < 4; w++) n += std::popcount(a[w]^b[w]); return n; };
        auto greedy = [&](const vector<Mask>& ms, int blk) {
            const int n = (int)ms.size(); vector<int> ord; ord.reserve(n); vector<char> used(n, 0);
            int cur = 0; for (int i = 1; i < n; i++) if (pop(ms[i]) < pop(ms[cur])) cur = i;
            for (int step = 0; step < n; step++) {
                ord.push_back(cur); used[cur] = 1; if (step+1 == n) break;
                const bool inBlk = (step+1)%blk != 0; Mask ref = ms[cur];
                if (inBlk) { ref = {}; for (int j = (step/blk)*blk; j <= step; j++) ref = mOr(ref, ms[ord[j]]); }
                int best = -1, bestCost = 1<<30;
                for (int i = 0; i < n; i++) if (!used[i]) { const int cost = inBlk ? pop(mOr(ref, ms[i]))*1000+mXor(ref, ms[i]) : mXor(ref, ms[i]); if (cost < bestCost) { bestCost = cost; best = i; } }
                cur = best;
            }
            return ord;
        };
        const int nA = NX+2+NF; auto colA = [&](int c) { return c < NX+2 ? c : c+NP; }; auto sizeA = [&](int c) { return c >= 2 && c < 2+NX ? gc[c-2] : 1.; };
        if (NX >= 5) {
            vector<Mask> capM(NX, Mask{});
            for (int r = 0; r < NX; r++) {
                double mostA = 0, mostB = 0;
                for (int c = 0; c < nA; c++) { const int cc = colA(c); mostA = std::max(mostA, std::abs(2*gc[r]*volt(r, cc)-(cc == 2+r ? 1 : 0))*sizeA(c)); }
                const double thrA = 1e-12*std::min(gc[r], mostA);
                for (int c = 0; c < nA; c++) { const int cc = colA(c); if (std::abs(2*gc[r]*volt(r, cc)-(cc == 2+r ? 1 : 0))*sizeA(c) > thrA) capM[r][c>>6] |= 1ull << (c&63); }
                for (int c = 0; c < NP; c++) mostB = std::max(mostB, std::abs(2*gc[r]*volt(r, 2+NX+c)));
                const double thrB = 1e-10*std::min(gc[r], mostB);
                for (int c = 0; c < NP; c++) if (std::abs(2*gc[r]*volt(r, 2+NX+c)) > thrB) capM[r][3] |= 1ull << c;
            }
            const vector<int> capOrd = greedy(capM, 4); vector<int> invCap(NX); for (int i = 0; i < NX; i++) invCap[capOrd[i]] = i;
            vector<Link> newCaps(NX); vector<int> newCoil(NX); vector<double> newGc(NX); vector<Winding> newWind(NX);
            for (int i = 0; i < NX; i++) {
                const int j = capOrd[i]; newCaps[i] = caps[j]; newCoil[i] = coil[j]; newGc[i] = gc[j]; newWind[i] = std::move(windings[j]);
                for (auto& [cidx, h] : newWind[i].z) cidx = invCap[cidx];
            }
            caps = std::move(newCaps); coil = std::move(newCoil); gc = std::move(newGc); windings = std::move(newWind);
            for (auto& [port, cidx] : cores) cidx = invCap[cidx];
        }
        // Order devices within each device kind by their K + A sparsity pattern so same-stage devices share a pack.
        vector<Mask> devM(devices.size(), Mask{});
        for (size_t k = 0; k < devices.size(); k++) {
            const Device& d = devices[k];
            for (int r = d.port; r < d.port+d.size(); r++) {
                double mostK = 0; for (int c = 0; c < NP; c++) mostK = std::max(mostK, std::abs(pick(ports[r], 2+NX+c)));
                const double thrK = 1e-10*std::min(1., mostK);
                for (int c = 0; c < NP; c++) if (std::abs(pick(ports[r], 2+NX+c)) > thrK) devM[k][3] |= 1ull << c;
                double mostA = 0; for (int c = 0; c < nA; c++) mostA = std::max(mostA, std::abs(pick(ports[r], colA(c)))*sizeA(c));
                const double thrA = 1e-12*std::min(1., mostA);
                for (int c = 0; c < nA; c++) if (std::abs(pick(ports[r], colA(c)))*sizeA(c) > thrA) devM[k][c>>6] |= 1ull << (c&63);
            }
        }
        auto bucket = [](const Device& d) { return d.kind == 'D' ? (d.twin ? 10 : 12)+d.plain() : d.kind == 'Q' ? 0 : d.kind == 'J' ? 1 : d.kind == 'Z' ? 2 : d.kind == 'T' ? 3 : d.kind == 'N' ? 4 : d.kind == 'A' ? 5 : d.kind == 'M' ? 6 : d.size() == 1 ? 7 : 8; };
        vector<int> byKind[14]; for (size_t k = 0; k < devices.size(); k++) byKind[bucket(devices[k])].push_back((int)k);
        devOrd.clear();
        for (auto& grp : byKind) {
            if ((int)grp.size() <= W) { devOrd.insert(devOrd.end(), grp.begin(), grp.end()); continue; }
            vector<Mask> ms; ms.reserve(grp.size()); for (int idx : grp) ms.push_back(devM[idx]);
            for (int pos : greedy(ms, W)) devOrd.push_back(grp[pos]);
        }
        return devOrd;
    }

    // The circuit with every pot in the middle, and what each half of a pot does to it.
    void base() {
        const int m = NX+NP+2+NF, R = (int)halves.size(), all = m+R, C = sides, first = nv*4/C, wide = colsA+NP+R, tall = strideA+strideB+4*nv; Ease& e = ease;   // columns: constant, input, capacitors, ports, known sources, branches
        work.assign(std::max(N*N, R*R), 0); std::copy(S0.begin(), S0.end(), work.begin()); rhs.assign(std::max(N*all, R*wide), 0); share.resize(R+1);
        for (const Link& h : halves) stamp(work, h.a, h.b, h.v); for (int k = 0; k < nodes; k++) work[k*N+k] += 1e-13;
        for (int k = 0; k < NX; k++) {
            if (coil[k] < 0) { stamp(work, caps[k].a, caps[k].b, gc[k]); continue; }
            double* r = &work[coil[k]*N]; if (const auto& z = windings[k].z; !z.empty()) { for (const auto& [j, h] : z) r[coil[j]] = -h; continue; }
            if (caps[k].a >= 0) r[caps[k].a] = gc[k]; if (caps[k].b >= 0) r[caps[k].b] = -gc[k]; r[coil[k]] = -1;
        }
        auto from = [&](const Link& l, int c, double x) { if (l.a >= 0) rhs[l.a*all+c] += x; if (l.b >= 0) rhs[l.b*all+c] -= x; };
        for (int k = 0; k < NF; k++) rhs[(nodes+known[k])*all+2+NX+NP+k] = 1;
        for (int r = 0; r < N; r++) { rhs[r*all] = b0[r]; rhs[r*all+1] = bu[r]; }
        for (int k = 0; k < NX; k++) if (coil[k] >= 0) rhs[coil[k]*all+2+k] = 1; else from(caps[k], 2+k, 1);
        for (const Flow& f : flows) from({f.a, f.b, 0}, 2+NX+f.port, -f.share);
        for (int j = 0; j < R; j++) from(halves[j], m+j, 1);
        solve(work, rhs, N, all);
        auto pick = [&](const Link& l, int c) { return (l.a >= 0 ? rhs[l.a*all+c] : 0)-(l.b >= 0 ? rhs[l.b*all+c] : 0); };
        auto volt = [&](int k, int c) { const Winding& w = windings[k]; const double x = pick(caps[k], c); return w.core < 0 ? x : x-w.n*rhs[w.core*all+c]; };
        auto inA = [&](double* a, int c) {                                 // the junctions come first, in the order of the packs; a spare place has a row of zeros
            for (int r = 0; r < NP; r++) a[slot[r]] = pick(ports[r], c); a += first;
            for (int r = 0; r < NX; r++) a[r] = sign(r)*(2*gc[r]*volt(r, c)-(c == 2+r ? 1 : 0));   // next state of capacitor r; a coil's runs the other way
            a[NX] = outs[0] >= 0 ? rhs[outs[0]*all+c] : 0.; for (int r = 0; r < NT; r++) a[NX+1+r] = pick(taps[r], c); if (two) a[NX+1+NT] = outs[1] >= 0 ? rhs[outs[1]*all+c] : 0.;
        };
        auto put = [&](double* m, int r, double x) { for (int s = 0; s < C; s++) m[r*C+s] = x; };
        auto inB = [&](double* b, int c) { for (int r = 0; r < NX; r++) b[r] = sign(r)*2*gc[r]*volt(r, c); b[NX] = outs[0] >= 0 ? rhs[outs[0]*all+c] : 0.; for (int r = 0; r < NT; r++) b[NX+1+r] = pick(taps[r], c); if (two) b[NX+1+NT] = outs[1] >= 0 ? rhs[outs[1]*all+c] : 0.; };
        auto inK = [&](double* k, int c) { for (int r = 0; r < NP; r++) put(k, slot[r], pick(ports[r], c)); };
        for (auto [x, n] : {std::pair(&e.A, strideA*colsA), {&e.B, strideB*NP}, {&e.K, 4*nv*NP}, {&e.P, tall*R}}) x->size(n);
        e.A1 = e.A; e.B1 = e.B; e.K1 = e.K; e.P1 = e.P; e.Q.assign(R*wide, 0); e.Q1 = e.Q; e.off.assign(R, 0); e.moves.assign(R, 0); e.moving.clear(); e.moving.reserve(R); e.still.clear(); e.still.reserve(R); e.every.resize(R); for (int j = 0; j < R; j++) e.every[j] = j; e.fresh = true;
        auto column = [&](int c) { return c < NX+2 ? c : c < colsA ? c+NP : c < colsA+NP ? 2+NX+c-colsA : m+c-colsA-NP; };
        for (int c = 0; c < colsA; c++) inA(e.A.data()+c*strideA, column(c)); for (int c = 0; c < NP; c++) { inB(e.B.data()+c*strideB, 2+NX+c); inK(e.K.data()+c*4*nv, 2+NX+c); }
        for (int j = 0; j < R; j++) { double* p = e.P.data()+j*tall; inA(p, m+j); inB(p+strideA, m+j); inK(p+strideA+strideB, m+j); for (int c = 0; c < wide; c++) e.Q[j*wide+c] = pick(halves[j], column(c)); }
        // The most a number can become: what a branch takes away grows with its conductance towards P*Q over what the branch does to itself
        Matrix a = e.A, b = e.B, k = e.K; auto most = [&](Matrix& x, int cols, int rows, int at, int col) {
            for (int c = 0; c < cols; c++) for (int r = 0; r < rows; r++) { double& y = x[c*rows+r]; y = std::abs(y); for (int j = 0; j < R; j++) { const double* q = &e.Q[j*wide]; y += std::abs(e.P[j*tall+at+r]*q[col+c])/std::max(std::abs(q[colsA+NP+j]), 1e-3); } }
        };
        most(a, colsA, strideA, 0, 0); most(b, NP, strideB, strideA, colsA); most(k, NP, 4*nv, strideA+strideB, colsA);
        e.a.size(strideA/4, colsA); e.b.size(strideB/4, NP); e.k.size(kGroups, NP); pack(e.a, e.b, e.k, a.data(), b.data(), k.data(), .01, false); for (Packed* p : {&e.a, &e.b, &e.k}) p->x = {};
    }
    // Worked out afresh from the middle, with every branch at once, so that the sound depends on where the knobs stand and not on how they came there.
    void tighten() { divide(ease.every, ease.Q); take(A, B, K, ease.A, ease.B, ease.K, ease.every, ease.P); bounds(); pack(a4, b4, k4, A.data(), B.data(), K.data(), 1); for (int j : ease.moving) ease.moves[j] = 0; ease.moving.clear(); }
    void pack(Packed& a, Packed& b, Packed& k, const double* A, const double* B, const double* K, double part, bool fill = true) {
        const int C = sides, first = nv*4/C; auto one = [](int) { return 1.; }; auto size = [&](int r) { return r >= 0 && r < NX ? gc[r] : 1.; };   // the state of a capacitor is a current: what it takes to move it by a volt
        a.plan(A, C == 2, part*1e-12, [&](int r) { return size(r-first); }, [&](int c) { return size(c-2); });
        b.plan(B, C == 2, part*1e-10, [&](int r) { return size(r); }, one);
        if (C == 2) {
            const int st = 4*kGroups; vector<double> Kh((size_t)st*NP, 0.);
            for (int c = 0; c < NP; c++) for (int r = 0; r < 2*nv; r++) Kh[c*st+r] = K[c*4*nv+2*r];
            k.plan(Kh.data(), true, part*1e-10, one, one);
        } else k.plan(K, false, part*1e-10, one, one);
        b.remap(slot); k.remap(slot);
        if (fill) { a.fill(A); b.fill(B); if (C == 2) k.fillHalf(K, 4*nv); else k.fill(K); }
    }
    // Leaves in rhs, for every branch of the set, how much of its P each column takes away.
    void divide(const vector<int>& set, const vector<double>& Q) {
        const int n = (int)set.size(), own = colsA+NP, wide = own+(int)halves.size();
        for (int i = 0; i < n; i++) { const double g = ease.off[set[i]], *q = &Q[set[i]*wide], s = 1/std::max(1., std::abs(g*q[own+set[i]])); for (int k = 0; k < n; k++) work[i*n+k] = s*g*q[own+set[k]]+(i == k ? s : 0); for (int c = 0; c < wide; c++) rhs[i*wide+c] = s*g*q[c]; }
        solve(work, rhs, n, wide);
    }
    // to = from without what the set takes away from one column, rows `at` to `at`+n of P
    void take(double* to, const double* from, const vector<int>& set, Matrix& P, int at, int n, int col) {
        const int many = (int)set.size(), wide = colsA+NP+(int)halves.size(), tall = strideA+strideB+4*nv; const double* p = P.data()+at; for (int i = 0; i < many; i++) share[i] = V(rhs[i*wide+col]);
        for (int r = 0; r < n; r += 4) { V x = V::any(from+r); for (int i = 0; i < many; i++) x = fnma(V::any(p+set[i]*tall+r), share[i], x); x.put(to+r); }
    }
    void take(Matrix& a, Matrix& b, Matrix& k, Matrix& a0, Matrix& b0, Matrix& k0, const vector<int>& set, Matrix& P) {
        for (int c = 0; c < colsA; c++) take(a.data()+c*strideA, a0.data()+c*strideA, set, P, 0, strideA, c);
        for (int c = 0; c < NP; c++) { take(b.data()+c*strideB, b0.data()+c*strideB, set, P, strideA, strideB, colsA+c); take(k.data()+c*4*nv, k0.data()+c*4*nv, set, P, strideA+strideB, 4*nv, colsA+c); }
    }

    // Everything that depends on the knobs. No memory is allocated, so the audio thread may call it. Quick as long as the same knobs move; calm() when they are done.
    // Returns whether anything changed.
    bool fold(const vector<double>& knobs) {
        for (int s = 0; s < sides; s++) for (Line& l : lines[s]) if (!l.by) l.turn(l.control < 0 ? 0 : knobs[l.control]);
        for (int s = 0; s < sides; s++) for (Logic& l : logic[s]) if (l.control >= 0) l.turn(knobs[l.control]);
        for (Wave& w : waves) if (w.tap < 0) w.speed = (w.control < 0 ? w.lo : w.lo*std::pow(w.hi/w.lo, knobs[w.control]))/rate;
        Ease& e = ease; const int R = (int)halves.size(), own = colsA+NP, wide = own+R, tall = strideA+strideB+4*nv; bool more = e.fresh; e.fresh = false;
        for (int j = 0; j < R; j++) if (const double x = half(j, knobs)-halves[j].v; x != e.off[j]) { e.off[j] = x; if (!e.moves[j]) { e.moves[j] = 1; e.moving.push_back(j); more = true; } }
        if (!more && e.moving.empty()) return false;
        if (more) {
            e.still.clear(); for (int j = 0; j < R; j++) if (!e.moves[j]) e.still.push_back(j); divide(e.still, e.Q); take(e.A1, e.B1, e.K1, e.A, e.B, e.K, e.still, e.P);
            for (int j : e.moving) {
                take(e.P1.data()+j*tall, e.P.data()+j*tall, e.still, e.P, 0, tall, own+j); double* q = &e.Q1[j*wide]; std::copy(&e.Q[j*wide], &e.Q[j*wide]+wide, q);
                for (size_t i = 0; i < e.still.size(); i++) { const double h = e.Q[j*wide+own+e.still[i]], *y = &rhs[i*wide]; for (int c = 0; c < wide; c++) q[c] -= h*y[c]; }
            }
            a4.shape(e.a); b4.shape(e.b); k4.shape(e.k);
        }
        divide(e.moving, e.Q1); take(A, B, K, e.A1, e.B1, e.K1, e.moving, e.P1); a4.fill(A.data()); b4.fill(B.data()); if (sides == 2) k4.fillHalf(K.data(), 4*nv); else k4.fill(K.data()); bounds(); return true;
    }
    void bounds() {
        const int C = sides, first = nv*4/C; for (int k = 0; k < NF; k++) for (int s = 0; s < sides; s++) for (Logic& l : logic[s]) if (l.self >= 0 && l.source == known[k]) l.slope = A.data()[(2+NX+k)*strideA+first+NX+1+l.self];
        floating = false;
        for (int c = 0; c < NP; c++) { const double* k = K.data()+c*4*nv; double most = 0; for (int r = 0; r < 4*nv; r++) most = std::max(most, std::abs(k[r])); for (int s = 0; s < C; s++) ((double*)reach)[slot[c]*C+s] = most; floating |= most > 1e9; if (alone[c]) for (int s = 0; s < C; s++) ((double*)reach)[slot[c]*C+s] = 1/GMIN; }
    }

    static bool finite(double x) { return (std::bit_cast<unsigned long long>(x)>>52&2047) != 2047; }   // std::isfinite may be left out under /fp:fast
    static double dot(const double* a, const double* b, int n) {
        V s, t, u, v; for (int k = 0; k < n; k += 16) { s = fma(V::any(a+k), V::any(b+k), s); t = fma(V::any(a+k+4), V::any(b+k+4), t); u = fma(V::any(a+k+8), V::any(b+k+8), u); v = fma(V::any(a+k+12), V::any(b+k+12), v); }
        return hsum((s+t)+(u+v));
    }
    static void dot2(const double* a, const double* b0, const double* b1, int n, double& y0, double& y1) {
        V s0, t0, s1, t1;
        for (int k = 0; k < n; k += 8) {
            const V f0 = V::load(a+k), f1 = V::load(a+k+4);
            s0 = fma(f0, V::any(b0+k), s0); s1 = fma(f0, V::any(b1+k), s1);
            t0 = fma(f1, V::any(b0+k+4), t0); t1 = fma(f1, V::any(b1+k+4), t1);
        }
        y0 = hsum(s0+t0); y1 = hsum(s1+t1);
    }

    // --- One step for C sides at once ---
    // A number of one side lies beside that of the other, so everything below is written once: with C = 2 a vector holds two numbers of each side, and wide() fills
    // it with one of each. The junctions lie as in the packs, 4/C to a vector; a matrix that is the same for both sides is stored with every row C times.

    // y = base + the columns times x, up to eight vectors of rows at a time so that the processor's two multipliers never wait for a sum
    template<int C, int R, class At> static PEDAL_INLINE void strip(At column, int cols, const double* x, const double* base, double* y, int from) {
        V a = V::any(base+from), b, c, d, e, f, g, h; if constexpr (R > 1) b = V::any(base+from+4); if constexpr (R > 2) c = V::any(base+from+8); if constexpr (R > 3) d = V::any(base+from+12);
        if constexpr (R <= 4) {
            V a2, b2, c2, d2; int k = 0;
            for (; k+1 < cols; k += 2) {
                const double *m0 = column(k)+from, *m1 = column(k+1)+from; const V u0 = wide<C>(x+k*C), u1 = wide<C>(x+(k+1)*C);
                a = fma(V::any(m0), u0, a); a2 = fma(V::any(m1), u1, a2);
                if constexpr (R > 1) { b = fma(V::any(m0+4), u0, b); b2 = fma(V::any(m1+4), u1, b2); }
                if constexpr (R > 2) { c = fma(V::any(m0+8), u0, c); c2 = fma(V::any(m1+8), u1, c2); }
                if constexpr (R > 3) { d = fma(V::any(m0+12), u0, d); d2 = fma(V::any(m1+12), u1, d2); }
            }
            if (k < cols) {
                const double* m = column(k)+from; const V u = wide<C>(x+k*C);
                a = fma(V::any(m), u, a); if constexpr (R > 1) b = fma(V::any(m+4), u, b); if constexpr (R > 2) c = fma(V::any(m+8), u, c); if constexpr (R > 3) d = fma(V::any(m+12), u, d);
            }
            y += from; (a+a2).put(y); if constexpr (R > 1) (b+b2).put(y+4); if constexpr (R > 2) (c+c2).put(y+8); if constexpr (R > 3) (d+d2).put(y+12);
        } else {
            if constexpr (R > 4) e = V::any(base+from+16); if constexpr (R > 5) f = V::any(base+from+20); if constexpr (R > 6) g = V::any(base+from+24); if constexpr (R > 7) h = V::any(base+from+28);
            for (int k = 0; k < cols; k++) {
                const double* m = column(k)+from; const V u = wide<C>(x+k*C); a = fma(V::any(m), u, a); b = fma(V::any(m+4), u, b); c = fma(V::any(m+8), u, c); d = fma(V::any(m+12), u, d);
                e = fma(V::any(m+16), u, e); if constexpr (R > 5) f = fma(V::any(m+20), u, f); if constexpr (R > 6) g = fma(V::any(m+24), u, g); if constexpr (R > 7) h = fma(V::any(m+28), u, h);
            }
            y += from; a.put(y); b.put(y+4); c.put(y+8); d.put(y+12); e.put(y+16); if constexpr (R > 5) f.put(y+20); if constexpr (R > 6) g.put(y+24); if constexpr (R > 7) h.put(y+28);
        }
    }
    template<int C, class At> static PEDAL_INLINE void mul(At column, int cols, int groups, const double* x, const double* base, double* y) {
        for (int g = 0, left = (groups+7)/8; left; left--) {
            const int r = (groups-g+left-1)/left, from = 4*g; g += r;
            switch (r) {
                case 1: strip<C, 1>(column, cols, x, base, y, from); break; case 2: strip<C, 2>(column, cols, x, base, y, from); break; case 3: strip<C, 3>(column, cols, x, base, y, from); break; case 4: strip<C, 4>(column, cols, x, base, y, from); break;
                case 5: strip<C, 5>(column, cols, x, base, y, from); break; case 6: strip<C, 6>(column, cols, x, base, y, from); break; case 7: strip<C, 7>(column, cols, x, base, y, from); break; default: strip<C, 8>(column, cols, x, base, y, from);
            }
        }
    }
    // The same with a packed matrix, two columns at a time. TWICE: two sides, with every row stored once, so one look at the matrix serves both.
    template<int C, bool TWICE, int R, bool ADD = true> static PEDAL_INLINE void strip(const Packed::Strip& p, const V* m, const int* column, const double* x, const double* base, double* y) {
        V a, b, c, d, e, f, g, h, i, j, k, l; const int n = p.count; const int* to = column+n;
        if constexpr (TWICE) {
            if constexpr (R <= 3) {
                for (; column+1 < to; column += 2, m += 2*R) {
                    const V u0 = x[2*column[0]], v0 = x[2*column[0]+1], u1 = x[2*column[1]], v1 = x[2*column[1]+1];
                    a = fma(m[0], u0, a); b = fma(m[0], v0, b); g = fma(m[R], u1, g); h = fma(m[R], v1, h);
                    if constexpr (R > 1) { c = fma(m[1], u0, c); d = fma(m[1], v0, d); i = fma(m[R+1], u1, i); j = fma(m[R+1], v1, j); }
                    if constexpr (R > 2) { e = fma(m[2], u0, e); f = fma(m[2], v0, f); k = fma(m[R+2], u1, k); l = fma(m[R+2], v1, l); }
                }
                if (n&1) {
                    const V u = x[2**column], v = x[2**column+1]; a = fma(m[0], u, a); b = fma(m[0], v, b);
                    if constexpr (R > 1) { c = fma(m[1], u, c); d = fma(m[1], v, d); }
                    if constexpr (R > 2) { e = fma(m[2], u, e); f = fma(m[2], v, f); }
                }
                y += 8*p.from;
                if constexpr (ADD) { base += 8*p.from; weaveAdd(a+g, b+h, base, y); if constexpr (R > 1) weaveAdd(c+i, d+j, base+8, y+8); if constexpr (R > 2) weaveAdd(e+k, f+l, base+16, y+16); }
                else { weave(a+g, b+h, y); if constexpr (R > 1) weave(c+i, d+j, y+8); if constexpr (R > 2) weave(e+k, f+l, y+16); }
            } else {
                for (; column < to; column++, m += R) {
                    const V u = x[2**column], v = x[2**column+1]; a = fma(m[0], u, a); b = fma(m[0], v, b); c = fma(m[1], u, c); d = fma(m[1], v, d); e = fma(m[2], u, e); f = fma(m[2], v, f);
                    g = fma(m[3], u, g); h = fma(m[3], v, h); if constexpr (R > 4) { i = fma(m[4], u, i); j = fma(m[4], v, j); } if constexpr (R > 5) { k = fma(m[5], u, k); l = fma(m[5], v, l); }
                }
                y += 8*p.from;
                if constexpr (ADD) { base += 8*p.from; weaveAdd(a, b, base, y); weaveAdd(c, d, base+8, y+8); weaveAdd(e, f, base+16, y+16); weaveAdd(g, h, base+24, y+24); if constexpr (R > 4) weaveAdd(i, j, base+32, y+32); if constexpr (R > 5) weaveAdd(k, l, base+40, y+40); }
                else { weave(a, b, y); weave(c, d, y+8); weave(e, f, y+16); weave(g, h, y+24); if constexpr (R > 4) weave(i, j, y+32); if constexpr (R > 5) weave(k, l, y+40); }
            }
        } else {
            for (; column+1 < to; column += 2, m += 2*R) {
                const V u = wide<C>(x+column[0]*C), v = wide<C>(x+column[1]*C); a = fma(m[0], u, a); g = fma(m[R], v, g); if constexpr (R > 1) { b = fma(m[1], u, b); h = fma(m[R+1], v, h); } if constexpr (R > 2) { c = fma(m[2], u, c); i = fma(m[R+2], v, i); }
                if constexpr (R > 3) { d = fma(m[3], u, d); j = fma(m[R+3], v, j); } if constexpr (R > 4) { e = fma(m[4], u, e); k = fma(m[R+4], v, k); } if constexpr (R > 5) { f = fma(m[5], u, f); l = fma(m[R+5], v, l); }
            }
            if (n&1) {
                const V u = wide<C>(x+*column*C); a = fma(m[0], u, a); if constexpr (R > 1) b = fma(m[1], u, b); if constexpr (R > 2) c = fma(m[2], u, c); if constexpr (R > 3) d = fma(m[3], u, d); if constexpr (R > 4) e = fma(m[4], u, e); if constexpr (R > 5) f = fma(m[5], u, f);
            }
            y += 4*p.from;
            if constexpr (ADD) {
                base += 4*p.from; (a+g+V::any(base)).put(y); if constexpr (R > 1) (b+h+V::any(base+4)).put(y+4); if constexpr (R > 2) (c+i+V::any(base+8)).put(y+8);
                if constexpr (R > 3) (d+j+V::any(base+12)).put(y+12); if constexpr (R > 4) (e+k+V::any(base+16)).put(y+16); if constexpr (R > 5) (f+l+V::any(base+20)).put(y+20);
            } else {
                (a+g).put(y); if constexpr (R > 1) (b+h).put(y+4); if constexpr (R > 2) (c+i).put(y+8);
                if constexpr (R > 3) (d+j).put(y+12); if constexpr (R > 4) (e+k).put(y+16); if constexpr (R > 5) (f+l).put(y+20);
            }
        }
    }
    template<int C, bool TWICE = false, bool ADD = true> static void mul(const Packed& M, const double* m, const double* x, const double* base, double* y) {   // y = base+M*x; TWICE: y = M*x; m: the matrix as it is
        if constexpr (!TWICE) if (M.full) { const int stride = 4*M.groups; mul<C>([=](int k) { return m+k*stride; }, M.cols, M.groups, x, base, y); return; }
        for (int k = 0; k < M.count; k++) {
            const Packed::Strip& p = M.strips[k]; const V* w = M.x.data()+p.at; const int* c = M.xcol.data()+p.to;
            switch (p.rows) {
                case 1: strip<C, TWICE, 1, ADD>(p, w, c, x, base, y); break; case 2: strip<C, TWICE, 2, ADD>(p, w, c, x, base, y); break; case 3: strip<C, TWICE, 3, ADD>(p, w, c, x, base, y); break;
                case 4: strip<C, TWICE, 4, ADD>(p, w, c, x, base, y); break; case 5: strip<C, TWICE, 5, ADD>(p, w, c, x, base, y); break; default: strip<C, TWICE, 6, ADD>(p, w, c, x, base, y);
            }
        }
    }

    template<class F> PEDAL_INLINE void each(F&& f) { for (auto& p : bipolars) f(p); for (auto& p : jfets) f(p); for (auto& p : mosfets) f(p); for (auto& p : twins) f(p); for (auto& p : diodes) f(p); for (auto& p : triodes) f(p); for (auto& p : korens) f(p); for (auto& p : pentodes) f(p); for (auto& p : amplifiers) f(p); for (auto& p : lone) f(p); for (auto& p : pairs) f(p); }
    template<class F> PEDAL_INLINE void eachOnes(F& f) const { for (const auto& p : bipolars) p.ones(f); for (const auto& p : jfets) p.ones(f); for (const auto& p : mosfets) p.ones(f); for (const auto& p : twins) p.ones(f); for (const auto& p : diodes) p.ones(f); for (const auto& p : triodes) p.ones(f); for (const auto& p : korens) p.ones(f); for (const auto& p : pentodes) p.ones(f); for (const auto& p : amplifiers) p.ones(f); for (const auto& p : lone) p.ones(f); for (const auto& p : pairs) p.ones(f); }
    template<class F> PEDAL_INLINE void eachTwos(F& f) const { for (const auto& p : bipolars) p.twos(f); for (const auto& p : jfets) p.twos(f); for (const auto& p : mosfets) p.twos(f); for (const auto& p : triodes) p.twos(f); for (const auto& p : korens) p.twos(f); for (const auto& p : pentodes) p.twos(f); for (const auto& p : amplifiers) p.twos(f); for (const auto& p : lone) p.twos(f); for (const auto& p : pairs) p.twos(f); }
    void junctions() { each([&](auto& p) { p.run(v, past, i, q); }); }

    // The slopes G change little from one sample to the next, so one inverse S of 1-K*G serves for many: it turns f into a step at a fraction of the cost of an elimination.
    // What such a step leaves of f is worked out with the slopes of now and goes through S again, until what is left is far below what Newton's method leaves anyway.
    // That takes one or two rounds. When it does not work out, the step is solved the ordinary way and followed by a new inverse; when inverses do not last, that waits longer and longer.
    static constexpr int ENOUGH = 8, ROUNDS = 3; static constexpr double REST = 1e-5;   // unknowns from which on it pays; rounds at most; the part of the tolerance that may be left
    static PEDAL_INLINE double most(V a) { return hmax(a); }
    template<int C> void gather(const double* from, double* to) const { for (int k = 0; k < NP; k++) for (int s = 0; s < C; s++) to[k*C+s] = from[slot[k]*C+s]; }
    template<int C> void applyS(const double* in, double* out) const {
        if (!s4.full) { mul<C>(s4, S, in, in, out); return; }
        alignas(32) double c[MAXP*C+4]; for (int k = 0; k < nS; k++) for (int s = 0; s < C; s++) c[k*C+s] = in[sSlot[k]*C+s];
        const int wide4 = 4*nv; mul<C>([&](int k) { return S+k*wide4; }, nS, nv, c, in, out);
    }
    template<int C> bool reuse(const double* f, V* dv) {
        alignas(32) double c[MAXP*C+4]; double* r = rBuf; V *now = nowBuf, big = 0.;
        applyS<C>(f, (double*)dv); for (int g = 0; g < nv; g++) big = vmax(big, vabs(dv[g])*sharp[g]);
        double was = most(big);
        for (int n = 0; n < ROUNDS; n++) {
            each([&](auto& p) { p.slope(dv, now); }); const double* xk = (const double*)now; if (k4.full) { gather<C>(xk, c); xk = c; }
            for (int g = 0; g < nv; g++) (V::load(f+4*g)-dv[g]).store(r+4*g); mul<C, C == 2>(k4, K.data(), xk, r, r);
            applyS<C>(r, r); big = 0.; for (int g = 0; g < nv; g++) { const V e = V::load(r+4*g); big = vmax(big, vabs(e)*sharp[g]); dv[g] = dv[g]+e; }
            const double m = most(big); if (m < 1e-6) return true; if (!(m < .3*was)) return false; if (m*m < REST*was) return true; was = m;   // each round shrinks it by as much as the last one did
        }
        return false;
    }
    // S from 1-K*G by Gauss and Jordan, in place, then store S-I compacted and packed for fast applyS().
    template<int C> bool invert() {
        const int wide4 = 4*nv; alignas(32) double c[4*MAXP]; V least = 1.; double* Sd = S;
        for (int k = 0; k < NP; k++) {
            double* p = Sd+k*wide4; const int at = slot[k]*C; memcpy(c, p, wide4*sizeof(double)); const V pivot = wide<C>(p+at), one = V(1.)/pivot; least = vmin(vabs(pivot), least); if (bits(less(1e-9, least)) != 15) return false;
            for (int s = 0; s < C; s++) c[at+s] -= 1; memset(p, 0, wide4*sizeof(double)); for (int s = 0; s < C; s++) p[at+s] = 1;
            V nz = 0.; for (int g = 0; g < wide4; g += 4) nz = vmax(nz, vabs(V::load(c+g))); if (!bits(less(0., nz))) continue;   // identity column: nothing to eliminate
            for (int j = 0; j < NP; j++) { double* q = Sd+j*wide4; const V t = wide<C>(q+at)*one; if (!bits(less(0., vabs(t)))) continue; for (int g = 0; g < wide4; g += 4) fnma(t, V::load(c+g), V::load(q+g)).store(q+g); }
        }
        nS = 0;
        for (int k = 0; k < NP; k++) {
            double* p = Sd+k*wide4; for (int s = 0; s < C; s++) p[slot[k]*C+s] -= 1;
            V nz = 0.; for (int g = 0; g < wide4; g += 4) nz = vmax(nz, vabs(V::load(p+g)));
            if (bits(less(0., nz))) { if (nS != k) memcpy(Sd+nS*wide4, p, wide4*sizeof(double)); sSlot[nS++] = slot[k]; }
        }
        s4.cols = nS; auto one = [](int) { return 1.; };
        s4.plan(Sd, false, 0., one, one);
        size_t nz = 0; for (int k = 0; k < s4.count; k++) nz += (size_t)s4.strips[k].rows*s4.strips[k].count;
        s4.full = nz > .72*nv*nS;
        if (!s4.full) { s4.fill(Sd); s4.remap(sSlot); }
        return true;
    }

    // One step of Newton's method on v = p+K*i(v), from a system no larger than needed. A device has fewer currents that answer to its voltages than it has junctions:
    // a tube without grid current one, a diode that blocks none. Its slopes are G = U*W with a narrow U, and (1-W*K*U)*y = W*f, dv = f+K*U*y needs one unknown per
    // answering current. Slopes too small to move any junction by more than `small` are left out: that only makes the step a little less direct, since f = p-v+K*i is exact.
    template<int C> struct Take {
        static constexpr int W = 4/C;
        const V* reach; const int* portOff; const double* k0; double* KU; Row (*rows)[MAXP]; int* have; const double** ku; int& n; int wide4; double small;
        template<int K, class H> PEDAL_INLINE void operator()(const V* w, std::integral_constant<int, K>, int from, int drive, H h) const {
            constexpr bool hasH = !std::is_null_pointer_v<H>;
            V m = vabs(w[0]); if constexpr (K > 1) m = m+vabs(w[1]); if constexpr (K > 2) m = m+vabs(w[2]);
            V r = reach[drive]; if constexpr (hasH) r = vmax(r, reach[drive+1]*vabs(*h));
            int on = bits(less(small, m*r)); if constexpr (C == 2) on |= (on>>1&5)|(on<<1&10); if (!on) return;
            rows[K-1][have[K-1]++] = {w, (int16_t)from, (int16_t)std::popcount((unsigned)on), (int16_t)on};
            const int* po = portOff+drive*W;
            if constexpr (!hasH) {
                if (on == 15) {
                    for (int l = 0; l < W; l++) ku[n+l] = k0+po[l];
                    n += W; return;
                }
                for (int l = 0; l < W; l++) if (on>>l*C&1) ku[n++] = k0+po[l];
            } else {
                for (int l = 0; l < W; l++) if (on>>l*C&1) {
                    const double *a = k0+po[l], *b = k0+po[W+l]; const V t = wide<C>((const double*)h+l*C); double* to = KU+n*wide4;
                    for (int g = 0; g < wide4; g += 4) fma(V::load(b+g), t, V::load(a+g)).store(to+g);
                    ku[n++] = to;
                }
            }
        }
    };
    template<int C> void newton(const V* p, V* dv, double small) {
        constexpr int W = 4/C; Row (*rows)[MAXP] = rowsBuf; int have[3] = {}, n = 0; const double* ku[MAXP+1]; const int wide4 = 4*nv; const double* k0 = K.data();
        alignas(32) double c[MAXP*C+4]; double *f = fBuf, *base = baseBuf; const double* now = (const double*)i;
        if (k4.full) { gather<C>(now, c); now = c; }
        for (int g = 0; g < nv; g++) (p[g]-v[g]).store(base+4*g);
        mul<C, C == 2>(k4, k0, now, base, f);
        if (ready && !slow && !floating) { if (reuse<C>(f, dv)) { uses++; return; } ready = false; pause = uses < 24 ? std::min(2*pause+16, 1024) : 0; lull = pause; }
        double *KUd = KU, *Jd = J, *Sd = S;
        Take<C> take{reach, portOff, k0, KUd, rows, have, ku, n, wide4, small};
        eachOnes(take); eachTwos(take); for (const Pentodes& o : pentodes) o.threes(take);
        if (!n) { for (int g = 0; g < nv; g++) dv[g] = V::load(f+4*g); return; }
        if (floating) {                                                    // K is so large that K*U*y would lose its digits: solve (1-K*G)*dv = f as it stands
            const int side = (NP*C+3)&~3; alignas(32) double x[MAXP*C+4]; int m = 0; memset(Jd, 0, (NP+1)*side*sizeof(double));
            for (int k = 0; k < NP; k++) for (int s = 0; s < C; s++) { Jd[k*side+k*C+s] = 1; Jd[NP*side+k*C+s] = f[slot[k]*C+s]; }
            for (int e = 0; e < 3; e++) for (int k = 0; k < have[e]; k++) for (int l = 0; l < W; l++) if (const Row& o = rows[e][k]; o.on>>l*C&1) {
                const double* a = ku[m++]; for (int z = 0; z <= e; z++) { double* to = Jd+portAt[(o.from+z)*W+l]*side; const double* w = (const double*)(o.w+z)+l*C; for (int r = 0; r < NP; r++) for (int s = 0; s < C; s++) to[r*C+s] -= a[slot[r]*C+s]*w[s]; }
            }
            for (int s = 0; s < C; s++) careful(Jd+s, side, C, NP, x+s);
            for (int g = 0; g < nv; g++) dv[g] = 0.; for (int k = 0; k < NP; k++) for (int s = 0; s < C; s++) ((double*)dv)[slot[k]*C+s] = x[k*C+s];
            return;
        }
        ku[n] = f; const int stride = (n*C+3)&~3, tail = stride-n*C;
        auto build = [&] {                                                 // W*K*U-1 four columns at a time so weights and shuffles load once per four columns
            int c = 0;
            for (; c+3 <= n; c += 4) {
                const double *x0 = ku[c], *x1 = ku[c+1], *x2 = ku[c+2], *x3 = ku[c+3];
                double *o0 = Jd+c*stride, *o1 = o0+stride, *o2 = o1+stride, *o3 = o2+stride;
                auto put4 = [&](const Row& r, V t0, V t1, V t2, V t3) {
                    if (r.on == 15) { t0.put(o0); t1.put(o1); t2.put(o2); t3.put(o3); o0 += 4; o1 += 4; o2 += 4; o3 += 4; }
                    else if (r.on == 3) { storeLo2(o0, t0); storeLo2(o1, t1); storeLo2(o2, t2); storeLo2(o3, t3); o0 += 2; o1 += 2; o2 += 2; o3 += 2; }
                    else if (C == 2 || r.on == 12) { storeHi2(o0, t0); storeHi2(o1, t1); storeHi2(o2, t2); storeHi2(o3, t3); o0 += 2; o1 += 2; o2 += 2; o3 += 2; }
                    else if constexpr (C == 1) {
                        const Front sh = front(r.on);
                        const V p0 = compress(t0, sh), p1 = compress(t1, sh), p2 = compress(t2, sh), p3 = compress(t3, sh);
                        if (r.count == 1) { store1(o0, p0); store1(o1, p1); store1(o2, p2); store1(o3, p3); o0 += 1; o1 += 1; o2 += 1; o3 += 1; }
                        else if (r.count == 2) { storeLo2(o0, p0); storeLo2(o1, p1); storeLo2(o2, p2); storeLo2(o3, p3); o0 += 2; o1 += 2; o2 += 2; o3 += 2; }
                        else { store3(o0, p0); store3(o1, p1); store3(o2, p2); store3(o3, p3); o0 += 3; o1 += 3; o2 += 3; o3 += 3; }
                    }
                };
                for (int k = 0; k < have[0]; k++) { const Row& r = rows[0][k]; const int a = 4*r.from; const V w0 = r.w[0]; put4(r, w0*V::load(x0+a), w0*V::load(x1+a), w0*V::load(x2+a), w0*V::load(x3+a)); }
                for (int k = 0; k < have[1]; k++) { const Row& r = rows[1][k]; const int a = 4*r.from; const V w0 = r.w[0], w1 = r.w[1]; put4(r, fma(w0, V::load(x0+a), w1*V::load(x0+a+4)), fma(w0, V::load(x1+a), w1*V::load(x1+a+4)), fma(w0, V::load(x2+a), w1*V::load(x2+a+4)), fma(w0, V::load(x3+a), w1*V::load(x3+a+4))); }
                for (int k = 0; k < have[2]; k++) { const Row& r = rows[2][k]; const int a = 4*r.from; const V w0 = r.w[0], w1 = r.w[1], w2 = r.w[2]; put4(r, fma(w0, V::load(x0+a), fma(w1, V::load(x0+a+4), w2*V::load(x0+a+8))), fma(w0, V::load(x1+a), fma(w1, V::load(x1+a+4), w2*V::load(x1+a+8))), fma(w0, V::load(x2+a), fma(w1, V::load(x2+a+4), w2*V::load(x2+a+8))), fma(w0, V::load(x3+a), fma(w1, V::load(x3+a+4), w2*V::load(x3+a+8)))); }
                if (tail) for (int z = 0; z < tail; z++) o0[z] = o1[z] = o2[z] = o3[z] = 0;
                for (int j = 0; j < 4 && c+j < n; j++) for (int s = 0; s < C; s++) Jd[(c+j)*stride+(c+j)*C+s] -= 1;
            }
            for (; c <= n; c++) {
                const double* x = ku[c]; double *o = Jd+c*stride, *d = o+c*C;
                auto put = [&](const Row& r, V t) {
                    if (r.on == 15) { t.put(o); o += 4; }
                    else if (r.on == 3) { storeLo2(o, t); o += 2; }
                    else if (C == 2 || r.on == 12) { storeHi2(o, t); o += 2; }
                    else if constexpr (C == 1) { compress(t, front(r.on)).put(o); o += r.count; }
                };
                for (int k = 0; k < have[0]; k++) { const Row& r = rows[0][k]; const double* a = x+4*r.from; put(r, r.w[0]*V::load(a)); }
                for (int k = 0; k < have[1]; k++) { const Row& r = rows[1][k]; const double* a = x+4*r.from; put(r, fma(r.w[0], V::load(a), r.w[1]*V::load(a+4))); }
                for (int k = 0; k < have[2]; k++) { const Row& r = rows[2][k]; const double* a = x+4*r.from; put(r, fma(r.w[0], V::load(a), fma(r.w[1], V::load(a+4), r.w[2]*V::load(a+8)))); }
                V(0.).put(o);
                if (c < n) for (int s = 0; s < C; s++) d[s] -= 1;
            }
        };
        alignas(32) double y[MAXP*C+4]; build();
        if (!(C == 1 ? quick1 : quick2)[n](Jd, y)) { build(); for (int s = 0; s < C; s++) careful(Jd+s, stride, C, n, y+s); }
        for (int g = 0; g < stride; g += 4) (-V::load(y+g)).store(y+g);
        mul<C>([&](int k) { return ku[k]; }, n, nv, y, f, (double*)dv);
        if (n < ENOUGH || slow) return; if (lull) { lull--; return; }
        memset(Sd, 0, NP*wide4*sizeof(double)); for (int k = 0; k < NP; k++) for (int s = 0; s < C; s++) Sd[k*wide4+slot[k]*C+s] = 1; int m = 0;
        for (int e = 0; e < 3; e++) for (int k = 0; k < have[e]; k++) for (int l = 0; l < W; l++) if (const Row& o = rows[e][k]; o.on>>l*C&1) {
            const double* a = ku[m++]; for (int z = 0; z <= e; z++) { double* to = Sd+portAt[(o.from+z)*W+l]*wide4; const V t = wide<C>((const double*)(o.w+z)+l*C); for (int g = 0; g < wide4; g += 4) fnma(t, V::load(a+g), V::load(to+g)).store(to+g); }
        }
        ready = invert<C>(); uses = 0;
    }

    // An amplifier that feeds itself, as in a Schmitt trigger, has a stretch where Newton's method walks away from the solution. The determinant is negative there. Without its slope the amplifier walks the way the circuit would.
    // Says whether it is negative on any side.
    template<int C> bool astray() {
        constexpr int W = 4/C; const double* k0 = K.data(); const int wide4 = 4*nv; double m[MAXP*MAXP]; bool any = false;
        for (int s = 0; s < C; s++) {
            memset(m, 0, NP*NP*sizeof(double)); for (int k = 0; k < NP; k++) m[k*NP+k] = 1;
            auto add = [&](const V* w, auto count, int from, int drive, const V* h) {
                for (int l = 0; l < W; l++) {
                    const int at = l*C+s; const double *a = ((const double*)(reach+drive))[at] > 0 ? k0+portAt[drive*W+l]*wide4 : nullptr, *b = h && ((const double*)(reach+drive+1))[at] > 0 ? k0+portAt[(drive+1)*W+l]*wide4 : nullptr; const double t = b ? ((const double*)h)[at] : 0;
                    if (a || b) for (int z = 0; z < count; z++) if (const double x = ((const double*)(w+z))[at]; x != 0) { double* to = m+portAt[(from+z)*W+l]*NP; for (int r = 0; r < NP; r++) to[r] -= x*((a ? a[slot[r]*C+s] : 0)+(b ? t*b[slot[r]*C+s] : 0)); }
                }
            };
            each([&](auto& p) { p.ones(add); }); each([&](auto& p) { p.twos(add); }); for (Pentodes& o : pentodes) o.threes(add);
            bool minus = false;
            for (int c = 0; c < NP; c++) {
                int best = c; for (int r = c+1; r < NP; r++) if (std::abs(m[c*NP+r]) > std::abs(m[c*NP+best])) best = r; if (best != c) { minus = !minus; for (int k = c; k < NP; k++) std::swap(m[k*NP+c], m[k*NP+best]); }
                const double d = m[c*NP+c]; if (d < 0) minus = !minus; if (d != 0) for (int r = c+1; r < NP; r++) if (const double f = m[c*NP+r]/d; f != 0) for (int k = c+1; k < NP; k++) m[k*NP+r] -= f*m[k*NP+c];
            }
            any |= minus; if (minus) for (Amplifiers& a : amplifiers) for (int l = s; l < 4; l += C) ((double*)&a.G[2])[l] = 0;
        }
        return any;
    }

    // Gaussian elimination on J, stored column by column with the right-hand side last, two columns and unknowns at a time and without looking for better pivots.
    // It says no when that would cost accuracy, which is rare: when what it takes away from a row is far larger than what the row held. A conducting clamp has a row a million times
    // larger than the others, and that alone costs nothing.
    using Quick = bool (*)(double*, double*); static inline Quick quick1[MAXP+1] = {}, quick2[MAXP+1] = {};
    template<int... N> static void sizes(std::integer_sequence<int, N...>) { ((quick1[N+1] = &Stage::quick<1, N+1>, quick2[N+1] = &Stage::quick<2, N+1>), ...); }
    template<int C, int N> static bool quick(double* J, double* x) {
        constexpr int st = (N*C+3)&~3; alignas(32) double l[2][st+4]; V turn[MAXP/2+1][4]; V size[st/4]; const V half = mask(12);
        V own[st/4]; for (int r = 0; r < st/4; r++) own[r] = 1.; for (int c = 0; c < N; c++) { const double* q = J+c*st; for (int r = 0; r < st/4; r++) own[r] = vmax(own[r], vabs(V::load(q+4*r))); }
        for (int c = 0; c+1 < N; c += 2) {
            const double *s = J+c*st, *t = s+st; const V a = wide<C>(s+c*C), b = wide<C>(t+c*C), d = wide<C>(s+(c+1)*C), e = wide<C>(t+(c+1)*C);
            V m;
            if constexpr (C == 1) m = V(1./(s[c]*t[c+1]-t[c]*s[c+1]));
            else m = invDet2(s+2*c, t+2*c, s+2*c+2, t+2*c+2);
            const V z[4] = {e*m, -b*m, -d*m, a*m}; for (int k = 0; k < 4; k++) turn[c/2][k] = z[k];   // the inverse of the two by two block
            const int from = (c+2)*C&~3; for (int r = from; r < st; r += 4) { const V u = V::load(s+r), v = V::load(t+r); fma(u, z[0], v*z[2]).store(l[0]+r); fma(u, z[1], v*z[3]).store(l[1]+r); }
            if constexpr (C == 1) if (!(c&3)) for (int k = 0; k < 2; k++) (V::load(l[k]+from)&half).store(l[k]+from);
            V most = vmax(vabs(a), vabs(b)), more = vmax(vabs(d), vabs(e));
            int k = c+2;
            for (; k+3 <= N; k += 4) {                                     // four columns in one go (including the right-hand side)
                double *q0 = J+k*st, *q1 = q0+st, *q2 = q1+st, *q3 = q2+st; const V g0 = wide<C>(q0+c*C), g1 = wide<C>(q1+c*C), g2 = wide<C>(q2+c*C), g3 = wide<C>(q3+c*C), h0 = wide<C>(q0+(c+1)*C), h1 = wide<C>(q1+(c+1)*C), h2 = wide<C>(q2+(c+1)*C), h3 = wide<C>(q3+(c+1)*C);
                most = vmax(vmax(most, vabs(g0)), vmax(vabs(g1), vabs(g2))); more = vmax(vmax(more, vabs(h0)), vmax(vabs(h1), vabs(h2)));
                if (k+3 < N) { most = vmax(most, vabs(g3)); more = vmax(more, vabs(h3)); }
                for (int r = from; r < st; r += 4) {
                    const V u = V::load(l[0]+r), w = V::load(l[1]+r); fnma(h0, w, fnma(g0, u, V::load(q0+r))).store(q0+r); fnma(h1, w, fnma(g1, u, V::load(q1+r))).store(q1+r); fnma(h2, w, fnma(g2, u, V::load(q2+r))).store(q2+r); fnma(h3, w, fnma(g3, u, V::load(q3+r))).store(q3+r);
                }
            }
            for (; k <= N; k++) { double* q = J+k*st; const V g = wide<C>(q+c*C), h = wide<C>(q+(c+1)*C); if (k < N) { most = vmax(most, vabs(g)); more = vmax(more, vabs(h)); } for (int r = from; r < st; r += 4) fnma(h, V::load(l[1]+r), fnma(g, V::load(l[0]+r), V::load(q+r))).store(q+r); }
            for (int r = from; r < st; r += 4) size[r/4] = fma(vabs(V::load(l[0]+r)), most, fma(vabs(V::load(l[1]+r)), more, size[r/4]));
        }
        V fine = less(0., 1.); for (int r = 0; r < st/4; r++) fine = fine&less(size[r], V(1e6)*own[r]);
        if (bits(fine) != 15) return false;                     // also when it is no number at all
        double* b = J+N*st; int c = N;
        auto put = [&](int k, V t) { storeLow<C>(x+k*C, t); };
        if (N&1) {
            c--; V t;
            if constexpr (C == 1) t = V(b[c]/J[c*st+c]);
            else t = divPair(b+2*c, J+c*st+2*c);
            put(c, t); for (int r = 0; r < c*C; r += 4) fnma(t, V::load(J+c*st+r), V::load(b+r)).store(b+r);
        }
        while (c) {
            c -= 2; const V* z = turn[c/2]; const V g = wide<C>(b+c*C), h = wide<C>(b+(c+1)*C), s = fma(z[0], g, z[1]*h), t = fma(z[2], g, z[3]*h); put(c, s); put(c+1, t);
            const double *p = J+c*st, *q = p+st; for (int r = 0; r < c*C; r += 4) fnma(t, V::load(q+r), fnma(s, V::load(p+r), V::load(b+r))).store(b+r);
        }
        return true;
    }
    // The same for one side, always with the best pivot. step: from one row to the next.
    static void careful(double* J, int stride, int step, int n, double* x) {
        auto at = [&](int r, int c) -> double& { return J[c*stride+r*step]; };
        for (int c = 0; c < n; c++) {
            int m = c; for (int r = c+1; r < n; r++) if (std::abs(at(r, c)) > std::abs(at(m, c))) m = r; if (m != c) for (int k = c; k <= n; k++) std::swap(at(c, k), at(m, k));
            const double d = 1/at(c, c); for (int r = c+1; r < n; r++) if (const double f = at(r, c)*d; f != 0) for (int k = c+1; k <= n; k++) at(r, k) -= f*at(c, k);
        }
        for (int r = n-1; r >= 0; r--) { double s = at(r, n); for (int k = r+1; k < n; k++) s -= at(r, k)*x[k*step]; x[r*step] = s/at(r, r); }
    }

    // An output tube whose plate is pulled down to its cathode by the transformer, with feedback around it: now and then Newton's method goes round in circles there and never settles.
    // Then the sample starts again from the last one, where all is solved, and goes to the new one in steps small enough for the method. p: what the circuit gives without the junctions. Returns the iterations.
    template<int C> int creep(const V* p, V* dv, bool& done) {
        alignas(32) V away[MAXP+2], to[MAXP+2], from[MAXP+2]; int all = 0; const double small = floating ? 0 : 1e-6;
        auto residual = [&](const V* t, V* r) {
            alignas(32) double c[MAXP*C+4]; const double* now = (const double*)i; if (k4.full) { gather<C>(now, c); now = c; }
            alignas(32) V base[MAXP+2]; for (int g = 0; g < nv; g++) base[g] = t[g]-v[g]; mul<C, C == 2>(k4, K.data(), now, (double*)base, (double*)r);
        };
        for (int g = 0; g < nv; g++) from[g] = v[g] = vold[g]; junctions(); residual(p, away);      // so much is missing at the start
        double at = 0, stride = .25;
        while (at < 1 && all < CREEP) {
            const double next = std::min(1., at+stride); const V left = 1-next; for (int g = 0; g < nv; g++) to[g] = p[g]-left*away[g];
            bool ok = false; int n = 0;
            while (!ok && n < 20) {
                n++; junctions(); newton<C>(to, dv, small); V big = 0., fine = less(0., 1.);
                for (int g = 0; g < nv; g++) { const V a = vabs(dv[g]); fine = fine&less(a, 1e200); const V dead = less(v[g], offCut[g])&less(v[g]+dv[g], offCut[g]); big = vmax(pick(dead, 0., a*sharp[g]), big); }
                if (bits(fine) != 15) break;
                for (int g = 0; g < nv; g++) {
                    const V s = dv[g]&mirror[g], t = v[g]^s, e = dv[g]^s, l = tight[g], hi = top[g];
                    dv[g] = vmin(vmax(pick(less(hi, t+e)&less(l, e), pick(less(hi, t), l, vmax(hi-t, l)), e), -far[g]), far[g])^s; v[g] = v[g]+dv[g];
                }
                for (int g : plates) { double *a = (double*)(v+g), *b = (double*)(dv+g); for (int l = 0; l < 4; l++) { const double was = a[l]-b[l]; a[l] = corner(was, a[l]); b[l] = a[l]-was; } }
                for (int g : inputs) { const V was = v[g]-dv[g]; v[g] = pick(less(v[g]*was, 0.)&less(2*VT, vabs(was)), 0., v[g]); dv[g] = v[g]-was; }
                ok = bits(less(big, 1.)) == 15;
            }
            all += n;
            if (ok) { at = next; stride *= 2; for (int g = 0; g < nv; g++) from[g] = v[g]; }
            else { stride /= 4; for (int g = 0; g < nv; g++) v[g] = from[g]; if (stride < 1e-6) break; }
        }
        done = at >= 1; return all;
    }

    template<int C> void step(const double* u, double* out) {
        double *next = nextBuf, *leap = leapBuf, *gone = goneBuf; V *p = (V*)room, *dv = (V*)deltaBuf, stop = 0.; int n = 0; bool done = false; double* x = state.data();
        if (NF) {
            double* to = x+(2+NX)*C; const double glide = 1/(.05*rate); for (size_t k = 0; k < lines[0].size(); k++) for (int s = 0; s < C; s++) *to++ = lines[s][k].read(glide);
            for (Wave& w : waves) { const double t = w.next(); for (int s = 0; s < C; s++) *to++ = t; }
            for (size_t k = 0; k < logic[0].size(); k++) for (int j = 0; j < logic[0][k].outs(); j++) for (int s = 0; s < C; s++) *to++ = logic[s][k].give[j];
            for (const Spring& sp : springs) { sp.read<C>(to); to += C; }
            for (int k = 0; k < nExt; k++) for (int s = 0; s < C; s++) *to++ = extIn[k*C+s];
        }
        double before[2] = {}; for (int s = 0; s < C; s++) { before[s] = x[C+s]; x[C+s] = u[s]; } alignas(32) static const double none[4*MAXP+MAXX+2*MAXF+8] = {}; mul<C, C == 2, false>(a4, A.data(), x, none, room);
        auto tapAt = [&](const double* base, int k, int s) -> double { return k <= -2 ? extTap[(-2-k)*C+s] : base[(NX+1+k)*C+s]; };
        if (!NP) {
            lastNext = room; lastIter = 0; lastStuck = 0; lastFlipped = 0; steps++;
            if (slow) for (int k = 0; k < NX*C; k++) { last[k] = (room[k]-x[2*C+k])/2; x[2*C+k] = (room[k]+x[2*C+k])/2; }
            else { if (flips) memcpy(last, x+2*C, NX*C*sizeof(double)); memcpy(x+2*C, room, NX*C*sizeof(double)); }
            if (outs[0] >= 0) for (int s = 0; s < C; s++) out[s] = room[NX*C+s]; if (two && outs[1] >= 0) out[1] = room[(NX+1+NT)*C+C-1];
            for (int s = 0; s < C; s++) for (Line& l : lines[s]) { l.write(tapAt(room, l.tap, s)); if (l.sweep != -1) l.swept(tapAt(room, l.sweep, s)); }
            for (Wave& w : waves) if (w.tap != -1) w.swept(tapAt(room, w.tap, 0));
            for (int s = 0; s < C; s++) for (Logic& l : logic[s]) l.next([&](int k) { return tapAt(room, k, s); });
            for (Spring& sp : springs) { if (sp.tap <= -2) sp.writeAt<C>(extTap.data()+(-2-sp.tap)*C); else sp.write<C>(room+(NX+1)*C); }
            return;
        }
        for (int g = 0; g < nv; g++) {                                     // start from the trend, bent like the last change where the trend is steady; a part that does nothing may go far
            const V t = v[g], d = t-vold[g], bend = d-dold[g], e = pick(steady[g]|less(vabs(bend), V(.5)*vabs(d)), d+bend, d), half = .5; vold[g] = t; dold[g] = d;
            const V hi = vmax(lead[g], half*(idle[g]-t)), lo = vmin(-lead[g], vmin(pick(less(t, 0.), sink[g], 0.), -(half*(both[g]+t)))); v[g] = t+vmin(vmax(e, lo), hi);
        }
        while (!done && n < MAXITER) {
            n++; junctions(); if (n > 5 && !inputs.empty()) astray<C>(); if (n > 5 && flips && !slow && (n > HARD || astray<C>())) return flip<C>(before, u, out); newton<C>(p, dv, floating ? 0 : n > 5 ? 1e-6 : 1e-2); V big = 0., fine = less(0., 1.);
            for (int g = 0; g < nv; g++) { const V a = vabs(dv[g]); fine = fine&less(a, 1e200); const V dead = less(v[g], offCut[g])&less(v[g]+dv[g], offCut[g]); big = vmax(pick(dead, 0., a*sharp[g]), big); }
            if (bits(fine) != 15 || bits(stop)) {                          // no solution on one side: it stays where it was, and the other goes on
                int bad = 15&~bits(fine); if (C == 1) bad = bad ? 15 : 0; else bad = (bad&5 ? 5 : 0)|(bad&10 ? 10 : 0); stop = stop|mask(bad); big = 0.;
                for (int g = 0; g < nv; g++) { v[g] = pick(stop, vold[g], v[g]); dv[g] = pick(stop, 0., dv[g]); big = vmax(vabs(dv[g])*sharp[g], big); }
            }
            for (int g = 0; g < nv; g++) {                                 // limit steps that would blow up an exponential; two diodes back to back have one on either side
                const V s = dv[g]&mirror[g], t = v[g]^s, e = dv[g]^s, l = tight[g], to = top[g]; if (n > 3) break;
                const V m = vmin(vmax(pick(less(to, t+e)&less(l, e), pick(less(to, t), l, vmax(to-t, l)), e), -far[g]), far[g]); dv[g] = m^s;
            }
            if (n > 3) {                                                   // rare: a signal far beyond a guitar's
                double *a = (double*)v, *b = (double*)dv; const double *T = (const double*)tight, *L = (const double*)top, *F = (const double*)far, *M = (const double*)mirror;
                for (int r = 0; r < 4*nv; r++) {
                    const bool turn = std::signbit(M[r]) && a[r] < 0; double e = turn ? -b[r] : b[r]; const double at = turn ? -a[r] : a[r]; if (at+e > L[r] && e > T[r]) e = at > L[r] ? T[r] : std::max(L[r]-at, T[r]);
                    const double t = T[r]/2.4; double& m = leap[r]; if (n == 4) { m = 1; gone[r] = 0; }
                    if (e < -.9*t && e > -1.1*t) e *= m *= 2;              // on its way down an exponential one step only gets one thermal voltage further
                    else if (m > 1 && e > 0) { m /= 2; e = std::min(e, m*t); }
                    const double most = F[r]*(1 << std::min(n-3, 6)); e = std::clamp(e, -most, most); if (std::signbit(M[r])) e = std::max(e, -at-L[r]); e = turn ? -e : e;
                    if (n > 7 && e*gone[r] < 0 && std::abs(e) > .7*std::abs(gone[r])) e = -.7*gone[r];   // to and fro, as between two clipping diodes back to back: a smaller step each time
                    b[r] = gone[r] = e;
                }
            }
            for (int g = 0; g < nv; g++) v[g] = v[g]+dv[g];
            for (int g : plates) { double *a = (double*)(v+g), *b = (double*)(dv+g); for (int l = 0; l < 4; l++) { const double was = a[l]-b[l]; a[l] = corner(was, a[l]); b[l] = a[l]-was; } }
            for (int g : inputs) { const V was = v[g]-dv[g]; v[g] = pick(less(v[g]*was, 0.)&less(2*VT, vabs(was)), 0., v[g]); dv[g] = v[g]-was; }
            done = bits(less(big, 1.)) == 15;
        }
        if (!done && !flips && !slow && !bits(stop) && !pentodes.empty()) n += creep<C>(p, dv, done);
        if (bits(stop)) { junctions(); for (int g = 0; g < nv; g++) dv[g] = 0.; done = false; }
        lastIter = n; lastStuck = !done; lastFlipped = 0; steps++; iterations += n; worst = std::max(worst, n); stuck += !done;
        each([&](auto& p) { p.carry(dv, i, q); });                         // the last step was tiny: carry currents and charges along their slopes
        const double* now = (const double*)i; alignas(32) double c[MAXP*C+4]; const double* xb = now; if (b4.full) { gather<C>(now, c); xb = c; }
        mul<C, C == 2>(b4, B.data(), xb, room+4*nv, next); lastNext = next;
        if (slow) for (int k = 0; k < NX*C; k++) { last[k] = (next[k]-x[2*C+k])/2; x[2*C+k] = (next[k]+x[2*C+k])/2; }   // backward Euler, with matrices for twice the time
        else { if (flips) memcpy(last, x+2*C, NX*C*sizeof(double)); memcpy(x+2*C, next, NX*C*sizeof(double)); }
        if (outs[0] >= 0) for (int s = 0; s < C; s++) out[s] = next[NX*C+s]; if (two && outs[1] >= 0) out[1] = next[(NX+1+NT)*C+C-1];
        if (slow) for (int g = 0; g < nv; g++) { const V t = q[g]; flow[g] = t-past[g]; past[g] = t; }
        else for (int g = 0; g < nv; g++) past[g] = q[g]+q[g]-past[g];          // trapezoidal rule: the charging current is q-past, and the next one's past is q plus it
        for (Bulb& b : bulbs) b.device->g = b.wire.follow(((const double*)v)[b.lane], b.device->g);
        for (Glow& w : glows) {
            double t; double steady;
            if (w.extOpt >= 0) { const double vOpt = extOpt[w.extOpt*C+w.side]; steady = w.extLamp ? w.device->dark+w.device->ra*vOpt : w.device->lit(vOpt, t); }
            else steady = w.bulb < 0 ? w.device->lit(now[w.lane], t) : w.device->dark+w.device->ra*bulbs[w.bulb].wire.glow;
            w.cell.follow(*w.device, steady);
        }
        for (Drag& d : drags) d.friction->follow(((const double*)v)[d.lane]);
        if (NF) {
            for (int s = 0; s < C; s++) for (Line& l : lines[s]) { l.write(tapAt(next, l.tap, s)); if (l.sweep != -1) l.swept(tapAt(next, l.sweep, s)); }
            for (Wave& w : waves) if (w.tap != -1) w.swept(tapAt(next, w.tap, 0));
            for (int s = 0; s < C; s++) for (Logic& l : logic[s]) l.next([&](int k) { return tapAt(next, k, s); });
            for (Spring& sp : springs) { if (sp.tap <= -2) sp.writeAt<C>(extTap.data()+(-2-sp.tap)*C); else sp.write<C>(next+(NX+1)*C); }
        }
    }

    // Transistors that feed each other can flip over within one sample, and then there is no path from one state to the other in one step: the sample has several solutions, or Newton's method finds none.
    // The charges in the transistors decide how it goes. So such a sample is followed from its start in SLOW times two short steps, and the next one starts from where that ends.
    void zoom() {
        std::swap(A.x, fine.A.x); std::swap(B.x, fine.B.x); std::swap(K.x, fine.K.x); std::swap(a4, fine.a4); std::swap(b4, fine.b4); std::swap(k4, fine.k4); std::swap(ease, fine.ease); std::swap(gc, fine.gc); std::swap(bipolars, fine.bipolars); std::swap(jfets, fine.jfets); std::swap(twins, fine.twins); std::swap(diodes, fine.diodes);
        for (int g = 0; g < nv; g++) std::swap(reach[g], fine.reach[g]); std::swap(floating, fine.floating);
    }
    template<int C> void flip(const double* from, const double* u, double* out) {
        double* x = state.data()+2*C; for (int g = 0; g < nv; g++) { v[g] = vold[g]; dold[g] = 0.; } junctions();
        for (int g = 0; g < nv; g++) past[g] = V(SLOW)*q[g];
        for (int k = 0; k < NX; k++) for (int s = 0; s < C; s++) { double& a = x[k*C+s]; a = (a+last[k*C+s])/2*(coil[k] < 0 ? SLOW : 1); }
        zoom(); if (fine.stale) { fold(values); if (calmed) tighten(); fine.stale = false; } slow = true;
        const int n = 2*SLOW; double in[2]; int totIter = 0, totStuck = 0;
        for (int k = 1; k <= n; k++) { for (int s = 0; s < C; s++) in[s] = from[s]+(u[s]-from[s])*k/n; step<C>(in, out); totIter += lastIter; totStuck += lastStuck; }
        slow = false; zoom(); const V part = 1./SLOW;
        for (int g = 0; g < nv; g++) { q[g] = q[g]*part; past[g] = q[g]+flow[g]; vold[g] = v[g]; dold[g] = 0.; }
        for (int k = 0; k < NX; k++) for (int s = 0; s < C; s++) { double &a = x[k*C+s], &b = last[k*C+s]; const double e = coil[k] < 0 ? a/SLOW : a, d = coil[k] < 0 ? b : b*SLOW; a = e+d; b = e-d; }
        lastIter = totIter; lastStuck = totStuck; lastFlipped = 1; flipped++;
    }

    // A pentode's plate current has a corner where the plate meets the cathode. A step across it stops just behind, or Newton's method jumps to and fro.
    static double corner(double was, double x) { const double e = 1e-7; if ((was > 2*e && x <= 0) || (was <= 0 && x > e)) return e; return was > 0 && x <= 0 ? -e : x; }

    // A transconductance amplifier gives all it has once its inputs are far apart. With feedback a step from there past the middle would lead as far to the other side, so it stops in the middle.
    static double middle(double was, double x, double blunt) { return was*x < 0 && std::abs(was) > 2*VT*blunt ? 0 : x; }

    // Resting point: the supply is turned up in 20 steps so that Newton's method never has to jump.
    // An oscillator with transconductance amplifiers has a point only on a knife's edge. If it is not found that way, the amplifiers start a thousand times too blunt and get sharp in more steps.
    double rv[MAXP] = {}, ri[MAXP] = {}, rq[MAXP] = {}, rG[MAXP][9] = {}, vrest[MAXP] = {}, first[MAXP] = {};   // first: the longest step up
    vector<double> dcS, dcR, kept;                                         // kept: the voltages of the capacitors one step ago
    void still(vector<double>& S) const { S = S0; withPots(S, values); for (int k = 0; k < nodes; k++) S[k*N+k] += 1e-13;
        for (const Line& l : lines[0]) if (l.tap >= 0) { const int r = nodes+l.source; const Link& t = taps[l.tap]; if (t.a >= 0) S[r*N+t.a] -= 1; if (t.b >= 0) S[r*N+t.b] += 1; }
        for (const Logic& l : logic[0]) for (int k = 0; k < l.outs(); k++) { const int tk = l.kind == 'n' || (l.kind == 'c' && l.at == 0) ? l.high : l.low; if (tk >= 0) { const Link& t = taps[tk]; if (t.a >= 0) S[(nodes+l.source+k)*N+t.a] -= 1; if (t.b >= 0) S[(nodes+l.source+k)*N+t.b] += 1; } }
    }   // at rest a delay line gives what it gets, and logic is low, but for a gate that inverts
    double supply(int r) const {
        for (const Wave& w : waves) if (r == nodes+w.source) return w.rest();
        for (int k = 0; k < nExt; k++) if (r == nodes+extSrc[k]) return extDC[k];
        for (const Line& l : lines[0]) if (l.tap <= -2 && r == nodes+l.source) return extTapDC[-2-l.tap];
        for (const Logic& l : logic[0]) for (int k = 0; k < l.outs(); k++) if (r == nodes+l.source+k) { const int tk = l.kind == 'n' || (l.kind == 'c' && l.at == 0) ? l.high : l.low; if (tk <= -2) return extTapDC[-2-tk]; }
        return b0[r];
    }
    // What the junctions see: their voltages without current, and what their currents add. With a pace the capacitors hold on to `kept`, as in a step of 1/pace seconds.
    // The drain of a MOSFET may have only a gate and capacitors around it, as in a logic gate that amplifies. Without its transistors it would hang on gigaohms, and rounding would hide the volts.
    // So the circuit gets 100 kilohms from drain to source here, and `balance` takes them off the transistor again.
    // The same goes for the junctions of bipolar transistors that hang in the air, as between the two of a Darlington pair.
    static constexpr double HOLD = 1e-5, SPARE = 1e-8;
    double held[MAXP] = {};                                                // what the circuit got across each junction
    void around(double pace) {
        memset(held, 0, sizeof held); for (const Device& d : devices) if (d.kind == 'M') held[d.port+1] = HOLD;
        surround(pace); bool more = false;
        for (const Device& d : devices) if (d.kind == 'Q') for (int r = d.port; r < d.port+2; r++) if (std::abs(seen(ports[r], 1+r)) > 1e9) { held[r] = HOLD; more = true; }
        if (more) surround(pace);
    }
    void surround(double pace) {
        vector<double> &S = dcS, &R = dcR; still(S); for (int r = 0; r < NP; r++) if (held[r] != 0) stamp(S, ports[r].a, ports[r].b, held[r]); R.assign(N*(NP+1), 0); const int m = NP+1;
        for (int r = 0; r < N; r++) R[r*m] = supply(r);
        for (const Flow& f : flows) { if (f.a >= 0) R[f.a*m+1+f.port] -= f.share; if (f.b >= 0) R[f.b*m+1+f.port] += f.share; }
        if (pace > 0) for (int k = 0; k < NX; k++) if (coil[k] < 0) { const double g = gc[k]/(2*rate)*pace; stamp(S, caps[k].a, caps[k].b, g); if (caps[k].a >= 0) R[caps[k].a*m] += g*kept[k]; if (caps[k].b >= 0) R[caps[k].b*m] -= g*kept[k]; }
        solve(S, R, N, m);
    }
    double seen(const Link& l, int c) const { const int m = NP+1; return (l.a >= 0 ? dcR[l.a*m+c] : 0)-(l.b >= 0 ? dcR[l.b*m+c] : 0); }
    bool balance(int part, int rounds) {                                   // the junctions agree with what is around them, at so many twentieths of the supply
        double H[9]; alignas(32) double dv[MAXP+4]; const int st = (NP+3)&~3; double *Jd = J, *KUd = KU;
        for (int t = 0; t < rounds; t++) {
            for (size_t k = 0; k < devices.size(); k++) { const int a = devices[k].port; pedal::device(devices[k], rv+a, ri+a, rG[k], rq+a, H); for (int e = 0, w = devices[k].size(); e < w; e++) if (held[a+e] != 0) { ri[a+e] -= held[a+e]*rv[a+e]; rG[k][e*w+e] -= held[a+e]; } }
            memset(Jd, 0, (NP+1)*st*sizeof(double));
            for (int r = 0; r < NP; r++) {
                double f = seen(ports[r], 0)*part/20-rv[r];
                for (size_t j = 0; j < devices.size(); j++) {
                    const int a = devices[j].port, w = devices[j].size(); const double* g = rG[j];
                    for (int e = 0; e < w; e++) { const double k = seen(ports[r], 1+a+e); f += k*ri[a+e]; for (int c = 0; c < w; c++) Jd[(a+c)*st+r] -= k*g[e*w+c]; }
                }
                Jd[r*st+r] += 1; Jd[NP*st+r] = f;
            }
            if (NP) { memcpy(KUd, Jd, (NP+1)*st*sizeof(double)); if (!quick1[NP](Jd, dv)) careful(KUd, st, 1, NP, dv); } double big = 0;
            for (const Device& d : devices) for (int r = d.port; r < d.port+d.size(); r++) {
                big = std::max(big, std::abs(dv[r])); dv[r] = std::clamp(dv[r], d.twin && rv[r] <= 0 ? -first[r] : -std::max(first[r], 1.), first[r]); if (d.kind == 'N' && r == d.port+2) dv[r] = corner(rv[r], rv[r]+dv[r])-rv[r]; if (d.kind == 'A' && r > d.port) dv[r] = middle(rv[r], rv[r]+dv[r], d.blunt)-rv[r]; rv[r] += dv[r];
            }
            if (!finite(big)) return false; if (big < 1e-7) return true;
        }
        return false;
    }
    // A circuit that latches, like a Schmitt trigger, jumps on the way up, and no step of the supply is small enough for that. Then the supply is switched on at once and time passes
    // until nothing moves, first in steps of a nanosecond, in the end of days. The capacitors decide where the jump leads, as in the pedal.
    bool wake() {
        double back[MAXP]; memset(rv, 0, sizeof rv); kept.assign(NX, 0.); int left = 1000;
        for (double h = 1e-9; h < 1e6; left--) {
            if (left == 0 || h < 1e-15) return false;
            memcpy(back, rv, sizeof rv); around(1/h); if (!balance(20, 100)) { memcpy(rv, back, sizeof rv); h /= 4; continue; }
            for (int k = 0; k < NX; k++) if (coil[k] < 0) { double x = seen(caps[k], 0); for (int c = 0; c < NP; c++) x += seen(caps[k], 1+c)*ri[c]; kept[k] = x; }
            h *= 2;
        }
        memcpy(vrest, rv, sizeof rv); return dc(true);
    }
    bool dc(bool warm, int sharpen = 0) {
        vector<double>& S = dcS; double H[9]; around(0); if (warm) memcpy(rv, vrest, sizeof rv); else memset(rv, 0, sizeof rv);
        for (int s = warm ? 20 : 1; s <= 20+sharpen; s++) {                 // the supply comes up in twenty steps
            if (sharpen) for (Device& d : devices) d.blunt = std::pow(1000., std::min(1., double(20+sharpen-s)/sharpen));
            if (!balance(std::min(s, 20), 2000)) return false;
        }
        // The node voltages come from a last solution with the devices inside it. A node that only devices and capacitors reach
        // would otherwise be off by volts from the last nanoampere.
        double big = 0;
        for (int t = 0; t < 8; t++) {
            still(S); operating.resize(N); for (int r = 0; r < N; r++) operating[r] = supply(r); big = 0;
            for (size_t k = 0; k < devices.size(); k++) {
                const int p = devices[k].port, w = devices[k].size(); const double* g = rG[k]; pedal::device(devices[k], rv+p, ri+p, rG[k], rq+p, H);
                for (const Flow& l : flows) if (const int r = l.port-p; r >= 0 && r < w) {
                    double j = l.share*ri[p+r];
                    for (int c = 0; c < w; c++) {
                        const Link& o = ports[p+c]; const double x = l.share*g[w*r+c]; j -= x*rv[p+c];
                        if (l.a >= 0 && o.a >= 0) S[l.a*N+o.a] += x; if (l.a >= 0 && o.b >= 0) S[l.a*N+o.b] -= x; if (l.b >= 0 && o.a >= 0) S[l.b*N+o.a] -= x; if (l.b >= 0 && o.b >= 0) S[l.b*N+o.b] += x;
                    }
                    if (l.a >= 0) operating[l.a] -= j; if (l.b >= 0) operating[l.b] += j;
                }
            }
            solve(S, operating, N, 1);
            for (int r = 0; r < NP; r++) { const double x = across(operating, ports[r].a, ports[r].b); big = std::max(big, std::abs(x-rv[r])); rv[r] = x; }
            if (!finite(big)) return false; if (big < 1e-11) break;
        }
        if (big > 1e-6) return false;
        memcpy(vrest, rv, sizeof rv); return true;
    }
};

// Full circuit: partitions into unidirectionally coupled stages (Block-DAG / SCC) when beneficial, or runs a single fast-path Stage.
class Circuit {
public:
    int NP = 0, NX = 0, N = 0, over = 1; double rate = 48000; long long iterations = 0, stuck = 0, steps = 0, flipped = 0; int worst = 0;
    vector<string> nodeNames;                                              // for reading the operating point
    vector<double> operating;                                              // node voltages at rest

    // knobs: 0..1 per control, for switches the position number. twice: at double the internal rate
    Circuit(const Pedal& p, const vector<double>& knobs, double sampleRate, int sides = 1, const Pickup& guitar = {}, bool twice = false) : sides(sides) {
        if (knobs.size() != p.controls.size()) throw Error("wrong number of knobs");
        if (sides < 1 || sides > 2) throw Error("one side or two");
        over = std::clamp((int)std::lround(192000/sampleRate), 1, OVER/2)*(1+twice); rate = sampleRate*over;
        auto on = [&](const string& c, const vector<int>& at) { return std::find(at.begin(), at.end(), (int)std::lround(knobs[p.control(c)])) != at.end(); };
        vector<const Part*> parts; for (const Part& q : p.parts) if (q.onlyControl.empty() || on(q.onlyControl, q.only)) parts.push_back(&q);
        std::map<string, string> alias;                                    // closed switch contacts join their nodes
        auto ground = [](const string& n) { return n == "gnd" ? string("0") : n; };
        auto real = [&](string n) { n = ground(low(n)); for (auto i = alias.find(n); i != alias.end(); i = alias.find(n)) n = i->second; return n; };
        for (const Part* q : parts) if (q->kind == 'S' && on(q->control, q->at)) { string a = real(q->nodes[0]), b = real(q->nodes[1]); if (a != b) { if (b == "0") std::swap(a, b); alias[b] = a; } }
        std::list<Part> joint; together(p, parts, joint, real);
        const string nIn = real(p.in), nOut = real(p.out), nRight = p.right.empty() ? "" : real(p.right);
        two = !p.right.empty();
        if (nOut == "0" || (two && nRight == "0")) throw Error("the output is grounded");

        bool partitioned = false;
        try { partitioned = buildPartitioned(p, parts, alias, knobs, guitar, nIn, nOut, nRight, {}, {}); } catch (...) { partitioned = false; }
        if (!partitioned || singleStage) {
            try {
                if (trySupplyRailPartition(p, parts, alias, knobs, guitar, nIn, nOut, nRight)) partitioned = true;
            } catch (...) { if (partitioned && stages.empty()) partitioned = false; }
        }
        if (!partitioned) buildSingle(p, parts, alias, knobs, guitar, nIn, nOut, nRight);
        filters();
        single = singleStage ? stages[liveStages[0]].get() : nullptr;
        run = sides == 1 ? &Circuit::stepMulti<1> : &Circuit::stepMulti<2>;
        rest();
    }

    void turn(int control, double value) { for (auto& st : stages) st->turn(control, value); }
    void fold() { for (int si : liveStages) stages[si]->fold(); }
    void calm() { for (int si : liveStages) stages[si]->calm(); }
    double effort() const { double e = 0; for (int si : liveStages) e += stages[si]->effort(); return e; }

    void rest(bool warm = false, int side = -1) {
        if (singleStage && stages.size() == 1) {
            stages[0]->rest(warm, side);
            operating = stages[0]->operating;
        } else {
            if (hasCyclicRails && side < 0) {
                if (!warm) for (auto& st : stages) { std::fill(st->extDC.begin(), st->extDC.end(), 0.); std::fill(st->extTapDC.begin(), st->extTapDC.end(), 0.); }
                for (int iter = 0; iter < 30; iter++) {
                    double maxDiff = 0; const double damp = iter >= 8 ? 0.5 : 1.0;
                    for (size_t si = 0; si < stages.size(); si++) {
                        Stage& st = *stages[si];
                        for (int bi = st.bridgeFrom; bi < st.bridgeTo; bi++) {
                            const Bridge& b = bridges[bi];
                            if (iter == 0 && !warm && b.src > b.dst) continue;
                            const double v = stages[b.src]->tapDC(b.srcTap);
                            double& dst = b.isTap ? st.extTapDC[b.dstIdx] : st.extDC[b.dstIdx];
                            maxDiff = std::max(maxDiff, std::abs(v - dst));
                            dst += damp*(v - dst);
                        }
                        for (int oi = st.optFrom; oi < st.optTo; oi++) {
                            const OptBridge& ob = optBridges[oi];
                            st.extOptDC[ob.dstIdx] = stages[ob.src]->optDC(ob.srcOpt);
                        }
                        st.rest(iter > 0 || warm, -1);
                    }
                    if (iter > 0 && maxDiff < 1e-9) break;
                }
            } else {
                for (size_t si = 0; si < stages.size(); si++) {
                    Stage& st = *stages[si];
                    if (!st.live && side >= 0) continue;
                    int stSide = side;
                    if (side >= 0) {
                        if (st.onlySide >= 0) { if (st.onlySide != side) continue; stSide = 0; }
                        else if (st.sides == 1) continue;                  // shared autonomous stage: keep running for the other side
                    }
                    for (int bi = st.bridgeFrom; bi < st.bridgeTo; bi++) {
                        const Bridge& b = bridges[bi];
                        const double v = stages[b.src]->tapDC(b.srcTap);
                        if (b.isTap) st.extTapDC[b.dstIdx] = v; else st.extDC[b.dstIdx] = v;
                    }
                    for (int oi = st.optFrom; oi < st.optTo; oi++) {
                        const OptBridge& ob = optBridges[oi];
                        st.extOptDC[ob.dstIdx] = stages[ob.src]->optDC(ob.srcOpt);
                    }
                    st.rest(warm, stSide);
                }
            }
            if (side < 0 || operating.size() != nodeMap.size()) {
                operating.resize(nodeMap.size());
                for (size_t k = 0; k < nodeMap.size(); k++) {
                    const NodeRef& nr = nodeMap[k];
                    operating[k] = nr.stage >= 0 ? stages[nr.stage]->operating[nr.local] : nr.dc;
                }
            }
        }
        for (int s = 0; s < sides; s++) if (side < 0 || side == s) {
            std::fill(std::begin(hist[s]), std::end(hist[s]), 0.);
            for (int c = s; c < channels(); c += sides) std::fill(std::begin(lowbuf[c]), std::end(lowbuf[c]), heard(c));
        }
    }

    int channels() const { return two ? 2 : sides; }
    void sample(const double* u, double* out) {
        double in[2], y[2]; const int L = TAPS*over, many = channels();
        if (single) {
            Stage& st = *single;
            if (over == 1) {
                if (sides == 1) st.stepDirect<1>(u, y); else st.stepDirect<2>(u, y);
                for (int s = 0; s < many; s++) out[s] = guard(y[s], s);
            } else {
                for (int s = 0; s < sides; s++) hist[s][hp] = hist[s][hp+TAPS] = u[s]; hp = (hp+1)&(TAPS-1);
                for (int k = 0; k < over; k++) {
                    if (sides == 2) { dot2(filter.up[k], hist[0]+hp, hist[1]+hp, TAPS, in[0], in[1]); st.stepDirect<2>(in, y); }
                    else { in[0] = dot(filter.up[k], hist[0]+hp, TAPS); st.stepDirect<1>(in, y); }
                    for (int s = 0; s < many; s++) lowbuf[s][lp] = lowbuf[s][lp+L] = guard(y[s], s); if (++lp == L) lp = 0;
                }
                if (many == 2) dot2(filter.down, lowbuf[0]+lp, lowbuf[1]+lp, L, out[0], out[1]); else out[0] = dot(filter.down, lowbuf[0]+lp, L);
            }
            steps = st.steps; iterations = st.iterations; worst = st.worst; stuck = st.stuck + guardStuck; flipped = st.flipped;
            return;
        }
        if (over == 1) { (this->*run)(u, y); for (int s = 0; s < many; s++) out[s] = guard(y[s], s); return; }
        for (int s = 0; s < sides; s++) hist[s][hp] = hist[s][hp+TAPS] = u[s]; hp = (hp+1)&(TAPS-1);
        for (int k = 0; k < over; k++) {
            if (sides == 2) dot2(filter.up[k], hist[0]+hp, hist[1]+hp, TAPS, in[0], in[1]); else in[0] = dot(filter.up[k], hist[0]+hp, TAPS);
            (this->*run)(in, y);
            for (int s = 0; s < many; s++) lowbuf[s][lp] = lowbuf[s][lp+L] = guard(y[s], s); if (++lp == L) lp = 0;
        }
        if (many == 2) dot2(filter.down, lowbuf[0]+lp, lowbuf[1]+lp, L, out[0], out[1]); else out[0] = dot(filter.down, lowbuf[0]+lp, L);
    }
    double sample(double u) { double in[2] = {u, u}, out[2]; sample(in, out); return out[0]; }
    double restOut(int channel = 0) const { return heard(channel); }
    int latency() const { return over == 1 ? 0 : TAPS-1; }

private:
    struct Bridge { int src, srcTap, dst, dstIdx; bool isTap, isCurr; };
    struct OptBridge { int src, srcOpt, dst, dstIdx; };
    struct NodeRef { int stage, local; double dc; };

    int sides = 1; bool two = false, singleStage = true, hasCyclicRails = false; Stage* single = nullptr; long long guardStuck = 0;
    vector<std::unique_ptr<Stage>> stages;
    vector<int> liveStages;
    vector<Bridge> bridges;
    vector<OptBridge> optBridges;
    vector<NodeRef> nodeMap;
    int outStage[2] = {0, 0}, outTap[2] = {-1, -1};
    alignas(32) double hist[2][2*TAPS+4] = {}, lowbuf[2][2*OVER*TAPS+4] = {}; Filter filter; int hp = 0, lp = 0;
    void (Circuit::*run)(const double*, double*) = nullptr;

    void clearBuild() { stages.clear(); liveStages.clear(); bridges.clear(); optBridges.clear(); nodeMap.clear(); nodeNames.clear(); operating.clear(); NP = NX = N = 0; singleStage = true; hasCyclicRails = false; single = nullptr; }

    void buildSingle(const Pedal& p, const vector<const Part*>& parts, const std::map<string, string>& alias, const vector<double>& knobs, const Pickup& guitar, const string& nIn, const string& nOut, const string& nRight) {
        clearBuild();
        Stage::Spec sp; sp.p = &p; sp.parts = parts; sp.alias = &alias; sp.rate = rate; sp.sides = sides; sp.live = true;
        sp.hasInput = true; sp.inNode = nIn; sp.guitar = guitar; sp.outNode = nOut; sp.rightNode = nRight;
        stages.push_back(std::make_unique<Stage>(sp, knobs));
        liveStages = {0}; singleStage = true; outStage[0] = outStage[1] = 0; outTap[0] = outTap[1] = -1;
        NP = stages[0]->NP; NX = stages[0]->NX; N = stages[0]->N; nodeNames = stages[0]->nodeNames;
    }

    struct CutEdge { size_t partIdx; string upNode; double cSer = 0., gSh = 0., cSh = 0.; };

    // Complex small-signal Thevenin impedance Z(jw) at `probeNode` for a subset of parts (with `acGnd` nodes shorted to ground,
    // tubes linearized as active small-signal gm/gds, and non-follower downstream nonlinear terminals optionally shorted to test clipping worst-case).
    static std::complex<double> linearImpedanceC(const Pedal& p, const vector<const Part*>& parts, const vector<char>& inSub,
                                                 const std::set<string>& acGnd, const std::map<string, string>& alias,
                                                 const vector<double>& knobs, const string& probeNode, double omega,
                                                 double tubeGm, bool shortHardNL, const std::set<const Part*>& followers) {
        auto ground = [](const string& n) { return n == "gnd" ? string("0") : n; };
        auto real = [&](string n) { n = ground(low(n)); for (auto i = alias.find(n); i != alias.end(); i = alias.find(n)) n = i->second; return n; };
        std::map<string, int> idx;
        auto node = [&](const string& s) -> int {
            const string rn = real(s);
            if (rn == "0" || acGnd.count(rn)) return -1;
            auto it = idx.find(rn); if (it != idx.end()) return it->second;
            int k = (int)idx.size(); idx[rn] = k; return k;
        };
        const int pIdx = node(probeNode);
        if (pIdx < 0) return {0., 0.};
        for (size_t i = 0; i < parts.size(); i++) if (inSub[i]) {
            const Part* q = parts[i];
            if (q->kind == 'S' || q->kind == 'K' || q->kind == 'V') continue;
            for (const string& s : q->nodes) node(s);
        }
        const int N = (int)idx.size();
        if (N == 0 || N > 180) return {1e30, 0.};
        using C = std::complex<double>;
        vector<C> Y((size_t)N * N, C(0., 0.));
        auto stamp = [&](int a, int b, C y) {
            if (a == b) return;
            if (a >= 0) Y[a*N+a] += y;
            if (b >= 0) Y[b*N+b] += y;
            if (a >= 0 && b >= 0) { Y[a*N+b] -= y; Y[b*N+a] -= y; }
        };
        auto stampVccs = [&](int pOut, int nOut, int pIn, int nIn, C gm) {
            auto add = [&](int r, int c, C v) { if (r >= 0 && c >= 0) Y[r*N+c] += v; };
            add(pOut, pIn, gm); add(pOut, nIn, -gm); add(nOut, pIn, -gm); add(nOut, nIn, gm);
        };
        for (int k = 0; k < N; k++) Y[k*N+k] += C(1e-12, 0.);
        for (size_t i = 0; i < parts.size(); i++) if (inSub[i]) {
            const Part* q = parts[i];
            if (q->kind == 'R') stamp(node(q->nodes[0]), node(q->nodes[1]), C(1./std::max(q->value, 1e-3), 0.));
            else if (q->kind == 'C') stamp(node(q->nodes[0]), node(q->nodes[1]), C(0., omega * q->value));
            else if (q->kind == 'L') { const double x = omega * q->value; stamp(node(q->nodes[0]), node(q->nodes[1]), x > 1e-12 ? C(0., -1./x) : C(1e6, 0.)); }
            else if (q->kind == 'P') {
                const int c = p.control(q->control);
                const double sc = p.controls[c].isSwitch() ? 1./std::max(p.controls[c].positions.size()-1., 1.) : 1.;
                const double t = pedal::taper(q->taper, knobs[c]*sc);
                const int a = node(q->nodes[0]), w = node(q->nodes[1]), b = node(q->nodes[2]);
                stamp(a, w, C(1./std::max(q->value*t, 1.), 0.));
                stamp(w, b, C(1./std::max(q->value*(1.-t), 1.), 0.));
            } else if (q->kind == 'G') {
                stampVccs(node(q->nodes[0]), node(q->nodes[1]), node(q->nodes[2]), node(q->nodes[3]), C(q->value, 0.));
            } else if (q->kind == 'U' || q->kind == 'T') {
                const bool pent = p.models.at(q->model).type == "pentode" || q->nodes.size() == 4;
                const int pl = node(q->nodes[0]), gr = node(q->nodes[1]), ka = node(q->nodes[pent ? 3 : 2]);
                const bool isFol = followers.count(q) > 0;
                const double gds = pent ? 5e-5 : 3e-5;
                stamp(pl, ka, C(gds, 0.));
                stampVccs(pl, ka, gr, ka, C(tubeGm, 0.));
                if (shortHardNL && !isFol) stamp(gr, ka, C(1e-3, 0.));
            } else if (q->kind == 'D' && shortHardNL) {
                stamp(node(q->nodes[0]), node(q->nodes[1]), C(0.1, 0.));
            } else if ((q->kind == 'Q' || q->kind == 'J' || q->kind == 'M') && shortHardNL) {
                stamp(node(q->nodes[1]), node(q->nodes[2]), C(1e-2, 0.));
            }
        }
        vector<C> rhs(N, C(0., 0.)); rhs[pIdx] = C(1., 0.);
        for (int c = 0; c < N; c++) {
            int best = c; double bestA = std::abs(Y[c*N+c]);
            for (int r = c+1; r < N; r++) if (double a = std::abs(Y[r*N+c]); a > bestA) { bestA = a; best = r; }
            if (bestA < 1e-24) return {1e30, 0.};
            if (best != c) { for (int k = c; k < N; k++) std::swap(Y[c*N+k], Y[best*N+k]); std::swap(rhs[c], rhs[best]); }
            const C inv = C(1., 0.) / Y[c*N+c];
            for (int r = c+1; r < N; r++) {
                const C f = Y[r*N+c] * inv; if (f == C(0., 0.)) continue;
                for (int k = c+1; k < N; k++) Y[r*N+k] -= f * Y[c*N+k];
                rhs[r] -= f * rhs[c];
            }
        }
        for (int r = N-1; r >= 0; r--) {
            C s = rhs[r]; for (int k = r+1; k < N; k++) s -= Y[r*N+k] * rhs[k];
            rhs[r] = s / Y[r*N+r];
        }
        return rhs[pIdx];
    }

    bool trySupplyRailPartition(const Pedal& p, const vector<const Part*>& parts, const std::map<string, string>& alias, const vector<double>& knobs, const Pickup& guitar, const string& nIn, const string& nOut, const string& nRight) {
        auto ground = [](const string& n) { return n == "gnd" ? string("0") : n; };
        auto real = [&](string n) { n = ground(low(n)); for (auto i = alias.find(n); i != alias.end(); i = alias.find(n)) n = i->second; return n; };
        std::set<string> sensedV;
        for (const Part* q : parts) { if (q->kind == 'F') sensedV.insert(low(q->model)); if ((q->kind == 'V' || q->kind == 'A') && !q->by.empty()) sensedV.insert(low(q->by)); }
        std::map<string, double> dcRails; dcRails["0"] = 0.;
        for (bool more = true; more;) {
            more = false;
            for (const Part* q : parts) {
                if (q->kind != 'V' || !q->wave.empty() || !q->by.empty() || sensedV.count(low(q->name))) continue;
                const string a = real(q->nodes[0]), b = real(q->nodes[1]);
                if (dcRails.count(a) && !dcRails.count(b)) { dcRails[b] = dcRails[a]-q->value; more = true; }
                else if (dcRails.count(b) && !dcRails.count(a)) { dcRails[a] = dcRails[b]+q->value; more = true; }
            }
        }
        dcRails.erase("0");
        std::map<string, double> capGnd; std::set<string> forbidden;
        forbidden.insert(nIn); forbidden.insert(nOut); if (two) forbidden.insert(nRight);
        for (const Part* q : parts) {
            if (q->kind == 'C') {
                const string a = real(q->nodes[0]), b = real(q->nodes[1]);
                const bool ag = a == "0" || dcRails.count(a), bg = b == "0" || dcRails.count(b);
                if (ag && !bg) capGnd[b] += q->value; else if (bg && !ag) capGnd[a] += q->value;
            } else if (q->kind == 'U' || q->kind == 'T') { forbidden.insert(real(q->nodes[1])); forbidden.insert(real(q->nodes[q->nodes.size() >= 4 ? 3 : 2])); }
            else if (q->kind == 'Q' || q->kind == 'J' || q->kind == 'M') { forbidden.insert(real(q->nodes[1])); forbidden.insert(real(q->nodes[2])); }
            else if (q->kind == 'P') forbidden.insert(real(q->nodes[1]));
        }
        std::set<string> cand;
        for (const auto& [rn, c] : capGnd) if (c >= 20e-6 && !dcRails.count(rn) && !forbidden.count(rn) && rn.find('.') == string::npos) cand.insert(rn);
        if (cand.empty()) return false;
        int bestMaxNP = 0;
        if (buildPartitioned(p, parts, alias, knobs, guitar, nIn, nOut, nRight, cand, {}, &bestMaxNP)) {
            vector<string> list(cand.begin(), cand.end());
            for (const string& r : list) {
                cand.erase(r); int mNP = 0;
                if (!buildPartitioned(p, parts, alias, knobs, guitar, nIn, nOut, nRight, cand, {}, &mNP) || mNP > bestMaxNP) cand.insert(r);
            }
            if (!cand.empty() && buildPartitioned(p, parts, alias, knobs, guitar, nIn, nOut, nRight, cand, {}, nullptr)) return true;
        }

        // For heavy monolithic circuits (totNP >= 24) without an ideal E/G inter-stage buffer, check if a coupling capacitor
        // (e.g. into a bootstrapped cathode follower or cathode-follower FX send) has provably small impedance ratio |Z_up/Z_dn| <= 0.08
        // across the audio band; split unidirectionally with exact AC-coupled passive shunt termination (zero DC shift, unconditionally stable).
        if (two) return false;
        int totNP = 0;
        for (const Part* q : parts) {
            if (q->kind == 'U' || q->kind == 'T') totNP += (p.models.at(q->model).type == "pentode" || q->nodes.size() == 4) ? 3 : 2;
            else if (q->kind == 'Q' || q->kind == 'J' || q->kind == 'M') totNP += 2;
            else if (q->kind == 'D') totNP += 1;
        }
        if (totNP < 24) return false;

        std::set<const Part*> followers;
        for (const Part* q : parts) if ((q->kind == 'U' || q->kind == 'T') && q->nodes.size() == 3) {
            const string pl = real(q->nodes[0]), ka = real(q->nodes[2]);
            if ((dcRails.count(pl) || cand.count(pl)) && ka != "0" && !(capGnd.count(ka) && capGnd[ka] >= 10e-9)) followers.insert(q);
        }

        std::set<string> acGnd = cand; for (const auto& [rn, _] : dcRails) acGnd.insert(rn);
        auto splitBy = [&](const vector<CutEdge>& cuts, vector<int>& partComp, std::map<string, int>& nodeComp, vector<int>& compNP) {
            std::set<size_t> skip; for (const auto& ce : cuts) skip.insert(ce.partIdx);
            std::map<string, vector<size_t>> inc;
            for (size_t i = 0; i < parts.size(); i++) {
                const Part* q = parts[i];
                if (skip.count(i) || q->kind == 'S' || q->kind == 'V') continue;
                for (const string& s : q->nodes) { const string rn = real(s); if (rn != "0" && !acGnd.count(rn)) inc[rn].push_back(i); }
            }
            partComp.assign(parts.size(), -1); nodeComp.clear(); compNP.clear();
            int nc = 0;
            for (size_t i = 0; i < parts.size(); i++) {
                if (partComp[i] >= 0 || skip.count(i) || parts[i]->kind == 'S' || parts[i]->kind == 'V') continue;
                int np = 0; vector<size_t> q = {i}; partComp[i] = nc;
                for (size_t qi = 0; qi < q.size(); qi++) {
                    const Part* pt = parts[q[qi]];
                    if (pt->kind == 'U' || pt->kind == 'T') np += (p.models.at(pt->model).type == "pentode" || pt->nodes.size() == 4) ? 3 : 2;
                    else if (pt->kind == 'Q' || pt->kind == 'J' || pt->kind == 'M') np += 2;
                    else if (pt->kind == 'D') np += 1;
                    for (const string& s : pt->nodes) {
                        const string rn = real(s); if (rn == "0" || acGnd.count(rn)) continue;
                        nodeComp[rn] = nc;
                        for (size_t nb : inc[rn]) if (partComp[nb] < 0) { partComp[nb] = nc; q.push_back(nb); }
                    }
                }
                compNP.push_back(np); nc++;
            }
        };

        struct Scored { CutEdge ce; int maxNP; double maxRatio; };
        vector<Scored> good;
        const double omegas[3] = { 6.283185307179586 * 20.0, 6.283185307179586 * 1e3, 6.283185307179586 * 2e4 };
        for (size_t i = 0; i < parts.size(); i++) {
            const Part* q = parts[i];
            if (q->kind != 'C') continue;
            const string na = real(q->nodes[0]), nb = real(q->nodes[1]);
            if (na == "0" || nb == "0" || acGnd.count(na) || acGnd.count(nb) || na == nb) continue;
            if (na.find('.') != string::npos || nb.find('.') != string::npos) continue;
            vector<int> pComp, cNP; std::map<string, int> nComp;
            splitBy({{i, na}}, pComp, nComp, cNP);
            if (!nComp.count(na) || !nComp.count(nb) || !nComp.count(nIn) || !nComp.count(nOut)) continue;
            const int ca = nComp[na], cb = nComp[nb], cIn = nComp[nIn], cOut = nComp[nOut];
            if (ca == cb || !((ca == cIn && cb == cOut) || (cb == cIn && ca == cOut))) continue;
            const string upN = (ca == cIn) ? na : nb, dnN = (ca == cIn) ? nb : na;
            const int cUp = (ca == cIn) ? ca : cb, cDn = (ca == cIn) ? cb : ca;
            if (cNP[cUp] < 4 || cNP[cDn] < 4) continue;
            const int mNP = std::max(cNP[cUp], cNP[cDn]);
            if (mNP * 100 > totNP * 75) continue;

            bool safeDn = true;
            for (size_t j = 0; j < parts.size(); j++) if (j != i && pComp[j] == cDn) {
                const Part* d = parts[j];
                if (!strchr("UTQJMD", d->kind)) continue;
                bool touches = false; for (const string& s : d->nodes) if (real(s) == dnN) touches = true;
                if (!touches) continue;
                if (followers.count(d) && real(d->nodes[1]) == dnN) continue;
                safeDn = false; break;
            }
            if (!safeDn) continue;

            vector<char> inUp(parts.size(), 0), inDn(parts.size(), 0);
            for (size_t j = 0; j < parts.size(); j++) {
                if (pComp[j] == cUp) inUp[j] = 1;
                if (pComp[j] == cDn || j == i) inDn[j] = 1;
            }
            double worstRatio = 0.;
            for (double w : omegas) {
                for (int mode = 0; mode < 2; mode++) {
                    const double zUp = std::abs(linearImpedanceC(p, parts, inUp, acGnd, alias, knobs, upN, w, mode == 0 ? 2.5e-3 : 0.0, false, followers));
                    const double zDn = std::abs(linearImpedanceC(p, parts, inDn, acGnd, alias, knobs, upN, w, mode == 0 ? 2.5e-3 : 1.0e-3, mode == 1, followers));
                    if (zDn <= 1e-6) { worstRatio = 1e9; break; }
                    worstRatio = std::max(worstRatio, zUp / zDn);
                }
                if (worstRatio > 0.08) break;
            }
            if (worstRatio <= 0.08) {
                const double w1 = 6.283185307179586 * 1e3, w2 = 6.283185307179586 * 2e4;
                const auto z1 = linearImpedanceC(p, parts, inDn, acGnd, alias, knobs, upN, w1, 2.5e-3, false, followers) - std::complex<double>(0., -1./(w1*q->value));
                const auto z2 = linearImpedanceC(p, parts, inDn, acGnd, alias, knobs, upN, w2, 2.5e-3, false, followers) - std::complex<double>(0., -1./(w2*q->value));
                const double gSh = std::abs(z1) > 1e-6 ? std::max(0., (std::complex<double>(1., 0.) / z1).real()) : 0.;
                const double cSh = std::abs(z2) > 1e-6 ? std::max(0., (std::complex<double>(1., 0.) / z2).imag() / w2) : 0.;
                good.push_back({{i, upN, q->value, gSh, cSh}, mNP, worstRatio});
            }
        }
        if (good.empty()) return false;
        std::sort(good.begin(), good.end(), [](const Scored& a, const Scored& b) {
            if (a.maxNP != b.maxNP) return a.maxNP < b.maxNP;
            return a.maxRatio < b.maxRatio;
        });

        vector<CutEdge> chosen = {good[0].ce};
        bestMaxNP = 0;
        if (!buildPartitioned(p, parts, alias, knobs, guitar, nIn, nOut, nRight, cand, chosen, &bestMaxNP)) return false;
        vector<string> list(cand.begin(), cand.end());
        for (const string& r : list) {
            cand.erase(r); int mNP = 0;
            if (!buildPartitioned(p, parts, alias, knobs, guitar, nIn, nOut, nRight, cand, chosen, &mNP) || mNP > bestMaxNP) cand.insert(r);
        }
        return buildPartitioned(p, parts, alias, knobs, guitar, nIn, nOut, nRight, cand, chosen, nullptr);
    }

    bool buildPartitioned(const Pedal& p, const vector<const Part*>& parts, const std::map<string, string>& alias, const vector<double>& knobs, const Pickup& guitar, const string& nIn, const string& nOut, const string& nRight, const std::set<string>& cutRails, const vector<CutEdge>& cutEdges, int* probeMaxNP = nullptr) {
        auto ground = [](const string& n) { return n == "gnd" ? string("0") : n; };
        auto real = [&](string n) { n = ground(low(n)); for (auto i = alias.find(n); i != alias.end(); i = alias.find(n)) n = i->second; return n; };

        // 1. Identify sensed V sources (by F or BY=) and ideal DC rails driven from ground
        std::set<string> sensedV;
        for (const Part* q : parts) {
            if (q->kind == 'F') sensedV.insert(low(q->model));
            if ((q->kind == 'V' || q->kind == 'A') && !q->by.empty()) sensedV.insert(low(q->by));
        }
        std::map<string, double> dcRails; dcRails["0"] = 0.;
        vector<char> isDcV(parts.size(), 0);
        for (bool more = true; more;) {
            more = false;
            for (size_t i = 0; i < parts.size(); i++) {
                const Part* q = parts[i];
                if (isDcV[i] || q->kind != 'V' || !q->wave.empty() || !q->by.empty() || sensedV.count(low(q->name))) continue;
                const string a = real(q->nodes[0]), b = real(q->nodes[1]);
                const bool ha = dcRails.count(a) > 0, hb = dcRails.count(b) > 0;
                if (ha && !hb) { dcRails[b] = dcRails[a]-q->value; isDcV[i] = 1; more = true; }
                else if (hb && !ha) { dcRails[a] = dcRails[b]+q->value; isDcV[i] = 1; more = true; }
            }
        }
        dcRails.erase("0");
        const bool splitIn = guitar.henry <= 0 && nIn != "0" && !dcRails.count(nIn);
        if (dcRails.count(nOut) || (two && dcRails.count(nRight))) return false;
        if (splitIn && (nOut == nIn || (two && nRight == nIn))) return false;
        if (cutRails.count(nOut) || (two && cutRails.count(nRight))) return false;
        auto isOpen = [&](const string& n) { return n != "0" && !dcRails.count(n) && (!splitIn || n != nIn) && !cutRails.count(n); };

        vector<string> railCapOf(parts.size());
        if (!cutRails.empty()) {
            for (size_t i = 0; i < parts.size(); i++) if (const char k = parts[i]->kind; k == 'C' || k == 'R' || k == 'I' || k == 'L') {
                const string a = real(parts[i]->nodes[0]), b = real(parts[i]->nodes[1]);
                if (cutRails.count(a) && (b == "0" || dcRails.count(b))) railCapOf[i] = a;
                else if (cutRails.count(b) && (a == "0" || dcRails.count(a))) railCapOf[i] = b;
            }
        }

        // 2. Keep all resistors intact (strictly zero-approximation exact unidirectional cuts!)
        vector<char> isRin(parts.size(), 0);

        // 3. Build directed dependency graph over open nodes and active parts
        std::map<string, int> nodeV; vector<string> vNodeName;
        int NV = 0; vector<vector<int>> adj;
        auto newV = [&]() { adj.emplace_back(); return NV++; };
        auto getNodeV = [&](const string& n) { auto it = nodeV.find(n); if (it != nodeV.end()) return it->second; int v = newV(); nodeV[n] = v; return v; };
        auto addEdge = [&](int u, int v) { adj[u].push_back(v); };
        auto undir = [&](int u, int v) { adj[u].push_back(v); adj[v].push_back(u); };

        vector<int> partV(parts.size(), -1);
        vector<vector<int>> optCellV(parts.size());
        std::map<string, int> vPart, lPart;
        for (size_t i = 0; i < parts.size(); i++) {
            const Part* q = parts[i];
            if (q->kind == 'S' || isDcV[i] || isRin[i] || !railCapOf[i].empty()) continue;
            partV[i] = newV();
            if (q->kind == 'V') vPart[low(q->name)] = partV[i];
            if (q->kind == 'L') lPart[low(q->name)] = partV[i];
            if (q->kind == 'O') for (size_t k = 2; k < q->nodes.size(); k += 2) optCellV[i].push_back(newV());
        }
        // Per-vertex stats for coalescing/threshold decisions
        vector<int> vNP(NV, 0), vNX(NV, 0); vector<char> vSpec(NV, 0);
        std::set<int> inTouch;
        auto touchIn = [&](const string& n, int v) { if (splitIn && n == nIn) inTouch.insert(v); };

        for (size_t i = 0; i < parts.size(); i++) {
            const Part* q = parts[i];
            if (partV[i] < 0) continue;
            const int v = partV[i];
            auto addUndir = [&](const string& s) { const string rn = real(s); touchIn(rn, v); if (isOpen(rn)) undir(v, getNodeV(rn)); };
            auto addDir = [&](const string& s) { const string rn = real(s); touchIn(rn, v); if (isOpen(rn)) addEdge(getNodeV(rn), v); };
            if (q->kind == 'R' || q->kind == 'C' || q->kind == 'L' || q->kind == 'I') {
                const string* cutUp = nullptr;
                for (const auto& ce : cutEdges) if (ce.partIdx == i) { cutUp = &ce.upNode; break; }
                if (cutUp) {
                    const string n0 = real(q->nodes[0]), n1 = real(q->nodes[1]);
                    if (n0 == *cutUp) { addDir(q->nodes[0]); addUndir(q->nodes[1]); }
                    else { addUndir(q->nodes[0]); addDir(q->nodes[1]); }
                } else { addUndir(q->nodes[0]); addUndir(q->nodes[1]); }
                if (q->kind == 'C' || q->kind == 'L') vNX[v] += 1;
            } else if (q->kind == 'P') {
                for (int k = 0; k < 3; k++) addUndir(q->nodes[k]);
            } else if (q->kind == 'V') {
                addUndir(q->nodes[0]); addUndir(q->nodes[1]);
                if (!q->wave.empty()) vSpec[v] = 1;
                if (!q->by.empty()) { auto it = vPart.find(low(q->by)); if (it != vPart.end()) addEdge(it->second, v); }
            } else if (q->kind == 'E' || q->kind == 'G') {
                addUndir(q->nodes[0]); addUndir(q->nodes[1]); addDir(q->nodes[2]); addDir(q->nodes[3]);
            } else if (q->kind == 'F') {
                addUndir(q->nodes[0]); addUndir(q->nodes[1]);
                auto it = vPart.find(low(q->model)); if (it != vPart.end()) addEdge(it->second, v);
            } else if (q->kind == 'A') {
                vSpec[v] = 1;
                addUndir(q->nodes[0]); addUndir(q->nodes[1]);
                for (size_t k = 2; k < q->nodes.size(); k++) addDir(q->nodes[k]);
                if (!q->by.empty()) { auto it = vPart.find(low(q->by)); if (it != vPart.end()) addEdge(it->second, v); }
            } else if (q->kind == 'N') {
                vSpec[v] = 1;
                const bool isVco = p.models.at(q->model).type[0] == 'v';
                addUndir(q->nodes[0]); if (isVco) addUndir(q->nodes[2]);
                for (size_t k = 1; k < q->nodes.size(); k++) if (!(isVco && k == 2)) addDir(q->nodes[k]);
            } else if (q->kind == 'K') {
                for (const string& c : q->coils) { auto it = lPart.find(c); if (it != lPart.end()) undir(v, it->second); }
                if (!q->model.empty()) { vNP[v] += 1; vNX[v] += 1; }
            } else if (q->kind == 'O') {
                vSpec[v] = 1; vNP[v] += 1;
                addUndir(q->nodes[0]); addUndir(q->nodes[1]);
                for (size_t c = 0; c < optCellV[i].size(); c++) {
                    const int cv = optCellV[i][c]; vSpec[cv] = 1; vNP[cv] += 1;
                    addEdge(v, cv);
                    const string a = real(q->nodes[2+2*c]), b = real(q->nodes[3+2*c]);
                    touchIn(a, cv); touchIn(b, cv);
                    if (isOpen(a)) undir(cv, getNodeV(a));
                    if (isOpen(b)) undir(cv, getNodeV(b));
                }
            } else {
                int np = 2;
                if (q->kind == 'D') { const Model& dm = p.models.at(q->model); np = (dm.get("cjo", 0) == 0 && dm.get("tt", 0) == 0) ? 0 : 1; }
                else if (q->kind == 'U' || q->kind == 'T') np = (p.models.at(q->model).type == "pentode" || q->nodes.size() == 4) ? 3 : 2;
                else if (q->kind == 'Y') np = q->nodes.size() == 3 ? 1 : (q->nodes.size() == 7 ? 6 : 4);
                vNP[v] += np;
                for (const string& s : q->nodes) addUndir(s);
            }
        }
        vNP.resize(NV, 0); vNX.resize(NV, 0); vSpec.resize(NV, 0);
        if (!nodeV.count(nOut) || (two && !nodeV.count(nRight))) return false;
        if (!splitIn && nIn != "0" && !dcRails.count(nIn) && nodeV.count(nIn)) inTouch.insert(nodeV[nIn]);

        // 4. Tarjan SCC + Rin >= 1e9 placement (re-run if an Rin connects unrelated SCCs)
        vector<int> compOf(NV, -1); int nSCC = 0;
        vector<vector<int>> sccAdj;
        vector<int> rinOwner(parts.size(), -1);
        auto runTarjan = [&]() {
            vector<int> idx(NV, -1), lo(NV, 0), st; vector<char> onSt(NV, 0);
            compOf.assign(NV, -1); nSCC = 0; int timer = 0;
            struct Frame { int u; size_t ei; }; vector<Frame> call;
            for (int start = 0; start < NV; start++) if (idx[start] < 0) {
                idx[start] = lo[start] = timer++; st.push_back(start); onSt[start] = 1; call.push_back({start, 0});
                while (!call.empty()) {
                    Frame& f = call.back(); const int u = f.u;
                    if (f.ei < adj[u].size()) {
                        const int w = adj[u][f.ei++];
                        if (idx[w] < 0) { idx[w] = lo[w] = timer++; st.push_back(w); onSt[w] = 1; call.push_back({w, 0}); }
                        else if (onSt[w]) lo[u] = std::min(lo[u], idx[w]);
                    } else {
                        if (lo[u] == idx[u]) {
                            while (true) { const int w = st.back(); st.pop_back(); onSt[w] = 0; compOf[w] = nSCC; if (w == u) break; }
                            nSCC++;
                        }
                        call.pop_back();
                        if (!call.empty()) lo[call.back().u] = std::min(lo[call.back().u], lo[u]);
                    }
                }
            }
            // Reverse SCC indices so 0 .. nSCC-1 is topological order!
            for (int& c : compOf) c = nSCC-1-c;
            sccAdj.assign(nSCC, {});
            for (int u = 0; u < NV; u++) for (int w : adj[u]) if (compOf[u] != compOf[w]) sccAdj[compOf[u]].push_back(compOf[w]);
            for (auto& e : sccAdj) { std::sort(e.begin(), e.end()); e.erase(std::unique(e.begin(), e.end()), e.end()); }
        };
        for (;;) {
            runTarjan();
            vector<vector<char>> reach(nSCC, vector<char>(nSCC, 0));
            for (int c = nSCC-1; c >= 0; c--) { reach[c][c] = 1; for (int d : sccAdj[c]) for (int k = d; k < nSCC; k++) reach[c][k] |= reach[d][k]; }
            bool merged = false;
            for (size_t i = 0; i < parts.size(); i++) if (isRin[i]) {
                const int va = getNodeV(real(parts[i]->nodes[0])), vb = getNodeV(real(parts[i]->nodes[1]));
                const int ca = compOf[va], cb = compOf[vb];
                if (ca == cb) rinOwner[i] = ca;
                else if (reach[ca][cb]) rinOwner[i] = cb;
                else if (reach[cb][ca]) rinOwner[i] = ca;
                else { undir(va, vb); merged = true; }
            }
            if (!merged) break;
        }

        // 5. Liveness, input reachability, left/right reachability, and tiny linear coalescing
        vector<int> cNP(nSCC, 0), cNX(nSCC, 0); vector<char> cSpec(nSCC, 0), rIn(nSCC, 0), rOut(nSCC, 0), rRight(nSCC, 0);
        for (int u = 0; u < NV; u++) { const int c = compOf[u]; cNP[c] += vNP[u]; cNX[c] += vNX[u]; cSpec[c] |= vSpec[u]; }
        for (int u : inTouch) rIn[compOf[u]] = 1;
        for (int c = 0; c < nSCC; c++) if (rIn[c]) for (int d : sccAdj[c]) rIn[d] = 1;
        rOut[compOf[nodeV[nOut]]] = 1;
        if (two) rRight[compOf[nodeV[nRight]]] = 1;
        for (int c = nSCC-1; c >= 0; c--) for (int d : sccAdj[c]) { rOut[c] |= rOut[d]; rRight[c] |= rRight[d]; }

        // Union-find coalescing of tiny purely-linear live SCCs (NP == 0, NX <= 4, no A/N/Wave/O)
        vector<int> uf(nSCC); for (int c = 0; c < nSCC; c++) uf[c] = c;
        auto findC = [&](int c) { while (uf[c] != c) c = uf[c] = uf[uf[c]]; return c; };
        for (bool more = true; more;) {
            more = false;
            vector<std::set<int>> outE(nSCC), inE(nSCC);
            for (int c = 0; c < nSCC; c++) for (int d : sccAdj[c]) {
                const int fc = findC(c), fd = findC(d);
                if (fc != fd && (rOut[fd] || rRight[fd])) { outE[fc].insert(fd); inE[fd].insert(fc); }
            }
            for (int c = 0; c < nSCC; c++) {
                if (findC(c) != c || !(rOut[c] || rRight[c]) || cNP[c] > 0 || cNX[c] > 4 || cSpec[c]) continue;
                int target = -1;
                if (outE[c].size() == 1) { const int d = *outE[c].begin(); if (rIn[c] == rIn[d] && rOut[c] == rOut[d] && rRight[c] == rRight[d]) target = d; }
                if (target < 0 && inE[c].size() == 1) { const int u = *inE[c].begin(); if (rIn[c] == rIn[u] && rOut[c] == rOut[u] && rRight[c] == rRight[u]) target = u; }
                if (target >= 0) { uf[c] = target; cNP[target] += cNP[c]; cNX[target] += cNX[c]; cSpec[target] |= cSpec[c]; more = true; break; }
            }
        }
        // Compact merged SCCs into topological order 0 .. M-1
        vector<int> roots; std::map<int, int> rootIdx;
        for (int c = 0; c < nSCC; c++) if (findC(c) == c) { rootIdx[c] = (int)roots.size(); roots.push_back(c); }
        const int M0 = (int)roots.size();
        vector<vector<int>> mAdj(M0); vector<int> indeg(M0, 0);
        for (int c = 0; c < nSCC; c++) for (int d : sccAdj[c]) {
            const int a = rootIdx[findC(c)], b = rootIdx[findC(d)];
            if (a != b) mAdj[a].push_back(b);
        }
        for (int a = 0; a < M0; a++) { std::sort(mAdj[a].begin(), mAdj[a].end()); mAdj[a].erase(std::unique(mAdj[a].begin(), mAdj[a].end()), mAdj[a].end()); for (int b : mAdj[a]) indeg[b]++; }
        vector<int> topo; topo.reserve(M0);
        for (int a = 0; a < M0; a++) if (indeg[a] == 0) topo.push_back(a);
        for (size_t i = 0; i < topo.size(); i++) for (int b : mAdj[topo[i]]) if (--indeg[b] == 0) topo.push_back(b);
        if ((int)topo.size() != M0) return false;
        vector<int> oldToNew(M0); for (int i = 0; i < M0; i++) oldToNew[topo[i]] = i;
        auto stageOf = [&](int c) { return oldToNew[rootIdx[findC(c)]]; };

        int liveCount = 0, deadActive = 0, totNP = 0, totNX = 0, maxLiveNP = 0, heavyLive = 0; bool anyHard = false;
        vector<char> sLive(M0, 0), sIn(M0, 0), sOut(M0, 0), sRight(M0, 0);
        for (int i = 0; i < M0; i++) {
            const int r = roots[topo[i]];
            sLive[i] = rOut[r] || rRight[r]; sIn[i] = rIn[r]; sOut[i] = rOut[r]; sRight[i] = rRight[r];
            if (sLive[i]) {
                liveCount++; totNP += cNP[r]; totNX += cNX[r]; maxLiveNP = std::max(maxLiveNP, cNP[r]);
                if (cNP[r] >= 4) heavyLive++;
            } else if (cNP[r] > 0 || cNX[r] > 0) deadActive++;
        }
        // Check for hard-switching MOSFET/logic/tube stages where independent Newton iteration counts pay off strongly in mono
        for (size_t i = 0; i < parts.size(); i++) if (partV[i] >= 0) {
            const char k = parts[i]->kind;
            if (k == 'M' || k == 'N' || k == 'U' || k == 'T') anyHard = true;
        }
        if (!cutRails.empty() || !cutEdges.empty()) {
            const bool goodRailSplit = liveCount >= 2 && heavyLive >= 2 && anyHard && totNP >= 18 && maxLiveNP * 100 <= totNP * 75;
            if (!goodRailSplit) return false;
            if (probeMaxNP) { *probeMaxNP = maxLiveNP; return true; }
        }
        const bool worthMulti = liveCount >= 2 && (
            (sides == 2 && two && totNX >= 40) ||                                  // stereo 2-output half-work (e.g. JC-120 LFO+L/R power amps)
            (heavyLive >= 2 && anyHard) ||                                         // multiple active MOSFET/logic/tube stages (e.g. Insurgent, Mark IIC+, 6G15)
            (totNX >= 55 && liveCount >= 3)                                        // very large multi-stage circuit (e.g. Roland JC-120)
        );
        const bool wantSplit = worthMulti || (liveCount == 1 && deadActive > 0);
        if (!wantSplit) return false;

        // If cutting large-cap supply rails, identify each rail's unique supply-feeding owner stage
        std::map<string, int> railOwner;
        if (!cutRails.empty()) {
            std::map<string, vector<string>> supAdj;
            for (size_t i = 0; i < parts.size(); i++) {
                const Part* q = parts[i];
                if (q->kind == 'R' || q->kind == 'L' || q->kind == 'D') {
                    const string a = real(q->nodes[0]), b = real(q->nodes[1]);
                    if (a != "0" && b != "0" && !cutRails.count(a) && !cutRails.count(b)) { supAdj[a].push_back(b); supAdj[b].push_back(a); }
                }
            }
            std::set<string> supReach; vector<string> qSup;
            for (const auto& [rn, _] : dcRails) { supReach.insert(rn); qSup.push_back(rn); }
            for (size_t i = 0; i < qSup.size(); i++) for (const string& nb : supAdj[qSup[i]]) if (!supReach.count(nb)) { supReach.insert(nb); qSup.push_back(nb); }
            for (const string& r : cutRails) {
                std::set<int> feeders;
                for (size_t i = 0; i < parts.size(); i++) if (partV[i] >= 0) {
                    const Part* q = parts[i];
                    if (q->kind != 'R' && q->kind != 'L' && q->kind != 'D') continue;
                    const string a = real(q->nodes[0]), b = real(q->nodes[1]);
                    if ((a == r && supReach.count(b)) || (b == r && supReach.count(a))) {
                        const int st = stageOf(compOf[partV[i]]);
                        if (sLive[st]) feeders.insert(st);
                    }
                }
                if (feeders.size() != 1) return false;
                railOwner[r] = *feeders.begin();
            }
        }

        // 6. Build Stage::Specs and cross-stage Bridges
        clearBuild();
        vector<Stage::Spec> specs(M0);
        for (int s = 0; s < M0; s++) {
            specs[s].p = &p; specs[s].alias = &alias; specs[s].rate = rate; specs[s].live = sLive[s] != 0;
            if (sides == 1) { specs[s].sides = 1; specs[s].onlySide = -1; }
            else if (!sIn[s]) { specs[s].sides = 1; specs[s].onlySide = -1; }
            else if (two && sOut[s] && !sRight[s]) { specs[s].sides = 1; specs[s].onlySide = 0; }
            else if (two && sRight[s] && !sOut[s]) { specs[s].sides = 1; specs[s].onlySide = 1; }
            else { specs[s].sides = 2; specs[s].onlySide = -1; }
        }
        std::map<string, int> nodeOwner, vOwner;
        for (const auto& [name, v] : nodeV) nodeOwner[name] = stageOf(compOf[v]);
        for (const auto& [name, v] : vPart) vOwner[name] = stageOf(compOf[v]);
        for (const auto& [r, st] : railOwner) nodeOwner[r] = st;

        // Assign parts to stages (including Rin, rail filter caps, and split O parts)
        struct PendingOpt { int src, dst; const Part* q; size_t cellPos; bool isLamp; };
        vector<PendingOpt> pendOpt;
        for (size_t i = 0; i < parts.size(); i++) {
            const Part* q = parts[i];
            if (q->kind == 'S' || isDcV[i]) continue;
            if (!railCapOf[i].empty()) { specs[railOwner.at(railCapOf[i])].parts.push_back(q); continue; }
            if (isRin[i]) { specs[stageOf(rinOwner[i])].parts.push_back(q); continue; }
            const int owner = stageOf(compOf[partV[i]]);
            if (q->kind == 'O') {
                bool anySplit = false;
                for (size_t c = 0; c < optCellV[i].size(); c++) if (stageOf(compOf[optCellV[i][c]]) != owner) anySplit = true;
                if (!anySplit) { specs[owner].parts.push_back(q); continue; }
                specs[owner].parts.push_back(q);
                auto& keep = specs[owner].optKeepCells[q];
                const bool isLamp = p.models.at(q->model).type == "lamp";
                for (size_t c = 0; c < optCellV[i].size(); c++) {
                    const int co = stageOf(compOf[optCellV[i][c]]);
                    if (co == owner) keep.push_back(2+2*c);
                    else pendOpt.push_back({owner, co, q, 2+2*c, isLamp});
                }
                continue;
            }
            specs[owner].parts.push_back(q);
        }
        // Attach input to owning/referencing stages
        if (!splitIn) {
            const int s = (nIn != "0" && nodeOwner.count(nIn)) ? nodeOwner[nIn] : 0;
            specs[s].hasInput = true; specs[s].inNode = nIn; specs[s].guitar = guitar;
        }
        // Deduplication tables for exports and incoming bridges
        vector<std::map<string, int>> expNodeIdx(M0), expCurrIdx(M0), dstExtNodeIdx(M0), dstExtCurrIdx(M0);
        vector<std::map<const Part*, int>> expOptIdx(M0);
        vector<std::set<string>> stageDcUsed(M0);
        auto addExpNode = [&](int src, const string& n) { auto& m = expNodeIdx[src]; auto it = m.find(n); if (it != m.end()) return it->second; int k = (int)specs[src].exportNodes.size(); m[n] = k; specs[src].exportNodes.push_back(n); return k; };
        auto addExpCurr = [&](int src, const string& vn) { auto& m = expCurrIdx[src]; auto it = m.find(vn); if (it != m.end()) return it->second; int k = (int)specs[src].exportCurr.size(); m[vn] = k; specs[src].exportCurr.push_back(vn); return k; };
        auto addExpOpt = [&](int src, const Part* q) { auto& m = expOptIdx[src]; auto it = m.find(q); if (it != m.end()) return it->second; int k = (int)specs[src].exportOpt.size(); m[q] = k; specs[src].exportOpt.push_back(q); return k; };

        struct PendBridge { int src, expIdx, dst, dstIdx; bool isTap; int srcKind; };   // srcKind: 0=node, 1=curr, 2=extCurr (rail load)
        vector<PendBridge> pendBridges;
        auto needExtNode = [&](int dst, const string& n) {
            auto it = nodeOwner.find(n); if (it == nodeOwner.end() || it->second == dst) return;
            const int src = it->second; auto& dm = dstExtNodeIdx[dst]; if (dm.count(n)) return;
            const int di = (int)specs[dst].extNodes.size(); dm[n] = di; specs[dst].extNodes.push_back(n);
            pendBridges.push_back({src, addExpNode(src, n), dst, di, false, 0});
        };
        auto needExtCurr = [&](int dst, const string& vn) {
            auto it = vOwner.find(vn); if (it == vOwner.end() || it->second == dst) return;
            const int src = it->second; auto& dm = dstExtCurrIdx[dst]; if (dm.count(vn)) return;
            const int di = (int)specs[dst].extCurr.size(); dm[vn] = di; specs[dst].extCurr.push_back(vn);
            pendBridges.push_back({src, addExpCurr(src, vn), dst, di, false, 1});
        };
        auto needExtTapNode = [&](int dst, const string& n) {
            auto it = nodeOwner.find(n); if (it == nodeOwner.end() || it->second == dst) return;
            if (dstExtNodeIdx[dst].count(n)) return;                       // already bridged as an extNode
            auto& tm = specs[dst].extTapNode; if (tm.count(n)) return;
            const int di = (int)(specs[dst].extTapNode.size()+specs[dst].extTapBy.size()); tm[n] = di;
            pendBridges.push_back({it->second, addExpNode(it->second, n), dst, di, true, 0});
        };
        auto needExtTapBy = [&](int dst, const string& vn) {
            auto it = vOwner.find(vn); if (it == vOwner.end() || it->second == dst) return;
            auto& tm = specs[dst].extTapBy; if (tm.count(vn)) return;
            const int di = (int)(specs[dst].extTapNode.size()+specs[dst].extTapBy.size()); tm[vn] = di;
            pendBridges.push_back({it->second, addExpCurr(it->second, vn), dst, di, true, 1});
        };

        // Pass 1: DC rails, splitIn, cut supply rails, MNA bridges (E, G, F, Rin, differential A)
        std::set<std::pair<int, string>> railConsLinked;
        for (int s = 0; s < M0; s++) {
            for (const Part* q : specs[s].parts) {
                for (const string& raw : q->nodes) {
                    const string rn = real(raw);
                    if (dcRails.count(rn)) stageDcUsed[s].insert(rn);
                    if (splitIn && rn == nIn) { specs[s].hasInput = true; specs[s].inNode = nIn; }
                    if (cutRails.count(rn) && railOwner.at(rn) != s && !railConsLinked.count({s, rn})) {
                        railConsLinked.insert({s, rn});
                        const int own = railOwner.at(rn);
                        const int di = (int)specs[s].extNodes.size();
                        dstExtNodeIdx[s][rn] = di; specs[s].extNodes.push_back(rn);
                        pendBridges.push_back({own, addExpNode(own, rn), s, di, false, 0});
                        // Current feedback from consumer's rail voltage source back into owner's rail node (exact live sag!)
                        if (sLive[s]) {
                            const int ecIdx = (int)specs[s].exportExtCurr.size(); specs[s].exportExtCurr.push_back(di);
                            const int rlIdx = (int)specs[own].railLoads.size(); specs[own].railLoads.push_back(rn);
                            pendBridges.push_back({s, ecIdx, own, rlIdx, false, 2});
                            hasCyclicRails = true;
                        }
                    }
                }
                if (q->kind == 'E' || q->kind == 'G') { needExtNode(s, real(q->nodes[2])); needExtNode(s, real(q->nodes[3])); }
                else if (q->kind == 'R' && q->value >= 1e9) { needExtNode(s, real(q->nodes[0])); needExtNode(s, real(q->nodes[1])); }
                else if (q->kind == 'F') needExtCurr(s, low(q->model));
                else if (q->kind == 'A' && real(q->nodes[3]) != "0") { needExtNode(s, real(q->nodes[2])); needExtNode(s, real(q->nodes[3])); }
            }
        }
        for (const auto& ce : cutEdges) {
            const int dst = stageOf(compOf[partV[ce.partIdx]]);
            auto it = nodeOwner.find(ce.upNode);
            if (it == nodeOwner.end() || it->second == dst) continue;
            const int own = it->second;
            if (railConsLinked.count({dst, ce.upNode})) continue;
            railConsLinked.insert({dst, ce.upNode});
            const int di = (int)specs[dst].extNodes.size();
            dstExtNodeIdx[dst][ce.upNode] = di; specs[dst].extNodes.push_back(ce.upNode);
            pendBridges.push_back({own, addExpNode(own, ce.upNode), dst, di, false, 0});
            if (ce.gSh > 0 || ce.cSh > 0) specs[own].shuntLoads.push_back({ce.upNode, ce.cSer, ce.gSh, ce.cSh});
        }
        // Pass 2: external taps (single-ended A, N, BY=) and split optical cells
        for (int s = 0; s < M0; s++) {
            for (const Part* q : specs[s].parts) {
                if (q->kind == 'A') {
                    if (real(q->nodes[3]) == "0") needExtTapNode(s, real(q->nodes[2]));
                    if (q->nodes.size() > 4) needExtTapNode(s, real(q->nodes[4]));
                    if (!q->by.empty()) needExtTapBy(s, low(q->by));
                } else if (q->kind == 'N') {
                    const bool isVco = p.models.at(q->model).type[0] == 'v';
                    for (size_t k = 1; k < q->nodes.size(); k++) if (!(isVco && k == 2)) needExtTapNode(s, real(q->nodes[k]));
                } else if (q->kind == 'V' && !q->by.empty()) needExtTapBy(s, low(q->by));
            }
        }
        for (const PendingOpt& po : pendOpt) {
            const int srcOpt = addExpOpt(po.src, po.q);
            const int dstIdx = (int)specs[po.dst].splitCells.size();
            specs[po.dst].splitCells.push_back({po.q, po.cellPos, dstIdx, po.isLamp});
            for (size_t k = po.cellPos; k < po.cellPos+2; k++) {
                const string rn = real(po.q->nodes[k]);
                if (dcRails.count(rn)) stageDcUsed[po.dst].insert(rn);
                if (splitIn && rn == nIn) { specs[po.dst].hasInput = true; specs[po.dst].inNode = nIn; }
            }
            optBridges.push_back({po.src, srcOpt, po.dst, dstIdx});
        }
        // Fix extCurr and railLoads dstIdx offsets (in Stage::extSrc: extNodes, then extCurr, then railLoads)
        for (PendBridge& pb : pendBridges) {
            if (!pb.isTap && pb.srcKind == 1) pb.dstIdx += (int)specs[pb.dst].extNodes.size();
            else if (!pb.isTap && pb.srcKind == 2) pb.dstIdx += (int)(specs[pb.dst].extNodes.size() + specs[pb.dst].extCurr.size());
        }
        for (int s = 0; s < M0; s++) for (const string& rn : stageDcUsed[s]) specs[s].dcRails.push_back({rn, dcRails[rn]});

        // Register Circuit outputs on their owning stages
        outStage[0] = nodeOwner.at(nOut);
        if (two) outStage[1] = nodeOwner.at(nRight);
        const bool directSingle = liveCount == 1 && pendBridges.empty() && optBridges.empty() && specs[outStage[0]].sides == sides;
        int outExp0 = -1, outExp1 = -1;
        if (directSingle) {
            specs[outStage[0]].outNode = nOut;
            if (two) specs[outStage[0]].rightNode = nRight;
        } else {
            outExp0 = addExpNode(outStage[0], nOut);
            if (two) outExp1 = addExpNode(outStage[1], nRight);
        }

        // 7. Construct all Stages (dropping empty dead stages with no parts)
        vector<int> oldToBuilt(M0, -1);
        for (int s = 0; s < M0; s++) {
            if (specs[s].parts.empty() && specs[s].splitCells.empty() && !specs[s].hasInput) continue;
            oldToBuilt[s] = (int)stages.size();
            stages.push_back(std::make_unique<Stage>(specs[s], knobs));
            if (stages.back()->live) {
                liveStages.push_back(oldToBuilt[s]);
                NP += stages.back()->NP; NX += stages.back()->NX; N += stages.back()->N;
            }
        }
        if (oldToBuilt[outStage[0]] < 0 || (two && oldToBuilt[outStage[1]] < 0)) return false;
        outStage[0] = oldToBuilt[outStage[0]]; outTap[0] = directSingle ? -1 : stages[outStage[0]]->exportNodeTap[outExp0];
        if (two) { outStage[1] = oldToBuilt[outStage[1]]; outTap[1] = directSingle ? -1 : stages[outStage[1]]->exportNodeTap[outExp1]; }

        // Wire bridges & optBridges sorted by destination stage
        for (const PendBridge& pb : pendBridges) {
            const int src = oldToBuilt[pb.src], dst = oldToBuilt[pb.dst];
            if (src < 0 || dst < 0) return false;
            const int srcTap = pb.srcKind == 2 ? stages[src]->exportExtCurrTap[pb.expIdx]
                             : pb.srcKind == 1 ? stages[src]->exportCurrTap[pb.expIdx]
                                               : stages[src]->exportNodeTap[pb.expIdx];
            bridges.push_back({src, srcTap, dst, pb.dstIdx, pb.isTap, pb.srcKind != 0});
        }
        for (OptBridge& ob : optBridges) { ob.src = oldToBuilt[ob.src]; ob.dst = oldToBuilt[ob.dst]; if (ob.src < 0 || ob.dst < 0) return false; }
        std::stable_sort(bridges.begin(), bridges.end(), [](const Bridge& a, const Bridge& b) { return a.dst < b.dst; });
        std::stable_sort(optBridges.begin(), optBridges.end(), [](const OptBridge& a, const OptBridge& b) { return a.dst < b.dst; });
        for (size_t i = 0; i < bridges.size(); i++) { Stage& d = *stages[bridges[i].dst]; if (d.bridgeTo == 0) d.bridgeFrom = (int)i; d.bridgeTo = (int)i+1; }
        for (size_t i = 0; i < optBridges.size(); i++) { Stage& d = *stages[optBridges[i].dst]; if (d.optTo == 0) d.optFrom = (int)i; d.optTo = (int)i+1; }

        singleStage = directSingle;

        // Build global nodeNames -> nodeMap for operating point reporting
        std::set<string> seenNames;
        for (const auto& [rn, val] : dcRails) { seenNames.insert(rn); nodeNames.push_back(rn); nodeMap.push_back({-1, -1, val}); }
        if (splitIn) { seenNames.insert(nIn); nodeNames.push_back(nIn); nodeMap.push_back({-1, -1, 0.}); }
        for (const auto& [rn, own] : railOwner) {
            const int bi = oldToBuilt[own]; if (bi < 0) continue;
            const Stage& st = *stages[bi];
            for (size_t k = 0; k < st.nodeNames.size(); k++) if (real(st.nodeNames[k]) == rn) { seenNames.insert(rn); nodeNames.push_back(st.nodeNames[k]); nodeMap.push_back({bi, (int)k, 0.}); break; }
        }
        for (size_t si = 0; si < stages.size(); si++) {
            const Stage& st = *stages[si];
            for (size_t k = 0; k < st.nodeNames.size(); k++) {
                const string rn = real(st.nodeNames[k]);
                if (rn.rfind("$extI.", 0) == 0 || rn.rfind("$railI.", 0) == 0 || rn.rfind("$shunt.", 0) == 0 || seenNames.count(rn)) continue;
                seenNames.insert(rn); nodeNames.push_back(st.nodeNames[k]); nodeMap.push_back({(int)si, (int)k, 0.});
            }
        }
        return true;
    }

    template<int C> void stepMulti(const double* u, double* out) {
        int stepIter = 0;
        for (int si : liveStages) {
            Stage& st = *stages[si];
            for (int bi = st.bridgeFrom; bi < st.bridgeTo; bi++) {
                const Bridge& b = bridges[bi];
                const Stage& src = *stages[b.src];
                double* dst = (b.isTap ? st.extTap.data() : st.extIn.data()) + b.dstIdx*st.sides;
                const double* tap = src.lastNext + (src.NX+1+b.srcTap)*src.sides;
                if (st.sides == src.sides) { for (int s = 0; s < st.sides; s++) dst[s] = tap[s]; }
                else if (src.sides == 1) { dst[0] = dst[1] = tap[0]; }
                else { dst[0] = tap[st.onlySide]; }
            }
            for (int oi = st.optFrom; oi < st.optTo; oi++) {
                const OptBridge& ob = optBridges[oi];
                const Stage& src = *stages[ob.src];
                double* dst = st.extOpt.data() + ob.dstIdx*st.sides;
                if (st.sides == src.sides) { for (int s = 0; s < st.sides; s++) dst[s] = src.optOut(ob.srcOpt, s); }
                else if (src.sides == 1) { dst[0] = dst[1] = src.optOut(ob.srcOpt, 0); }
                else { dst[0] = src.optOut(ob.srcOpt, st.onlySide); }
            }
            double uLocal[2] = {u[0], u[C-1]}; if (st.onlySide == 1) uLocal[0] = u[1];
            double dummy[2]; st.stepRun(uLocal, dummy);
            stepIter = std::max(stepIter, st.lastIter); worst = std::max(worst, st.lastIter); stuck += st.lastStuck; flipped += st.lastFlipped;
        }
        steps++; iterations += stepIter;
        if (!two) {
            const Stage& os = *stages[outStage[0]];
            const double* p = os.lastNext + (os.NX+1+outTap[0])*os.sides;
            for (int s = 0; s < C; s++) out[s] = p[os.sides == 1 ? 0 : s];
        } else {
            const Stage& os0 = *stages[outStage[0]], &os1 = *stages[outStage[1]];
            out[0] = os0.lastNext[(os0.NX+1+outTap[0])*os0.sides];
            out[1] = os1.lastNext[(os1.NX+1+outTap[1])*os1.sides + (os1.sides == 1 ? 0 : 1)];
        }
    }

    static bool finite(double x) { return (std::bit_cast<unsigned long long>(x)>>52&2047) != 2047; }
    static double dot(const double* a, const double* b, int n) {
        V s, t, u, v; for (int k = 0; k < n; k += 16) { s = fma(V::any(a+k), V::any(b+k), s); t = fma(V::any(a+k+4), V::any(b+k+4), t); u = fma(V::any(a+k+8), V::any(b+k+8), u); v = fma(V::any(a+k+12), V::any(b+k+12), v); }
        return hsum((s+t)+(u+v));
    }
    static void dot2(const double* a, const double* b0, const double* b1, int n, double& y0, double& y1) {
        V s0, t0, s1, t1;
        for (int k = 0; k < n; k += 8) {
            const V f0 = V::load(a+k), f1 = V::load(a+k+4);
            s0 = fma(f0, V::any(b0+k), s0); s1 = fma(f0, V::any(b1+k), s1);
            t0 = fma(f1, V::any(b0+k+4), t0); t1 = fma(f1, V::any(b1+k+4), t1);
        }
        y0 = hsum(s0+t0); y1 = hsum(s1+t1);
    }
    void filters() {
        const int n = TAPS*over; vector<double> f(n); double sum = 0;
        auto bessel = [](double x) { double s = 1, t = 1; for (int k = 1; k < 40; k++) { t *= x*x/(4.*k*k); s += t; } return s; };
        for (int k = 0; k < n; k++) { const double t = (k-(n-1)/2.)/over*.99, w = 2.*k/(n-1)-1, x = 3.14159265358979323846*t; f[k] = (std::abs(x) < 1e-9 ? 1 : std::sin(x)/x)*bessel(8*std::sqrt(std::max(1-w*w, 0.))); sum += f[k]; }
        for (double& x : f) x /= sum;
        for (int k = 0; k < n; k++) filter.down[k] = f[n-1-k];
        for (int k = 0; k < over; k++) for (int j = 0; j < TAPS; j++) filter.up[k][j] = f[k+(TAPS-1-j)*over]*over;
    }
    double heard(int channel) const {
        if (singleStage) return stages[liveStages[0]]->outDC(channel && two);
        const int which = channel && two ? 1 : 0;
        return stages[outStage[which]]->tapDC(outTap[which]);
    }
    double guard(double y, int s) { if (finite(y) && std::abs(y) < 1e4) return y; guardStuck++; stuck++; try { rest(true, std::min(s, sides-1)); } catch (...) {} return heard(s); }
};

// Returns true if any active op-amp subcircuit's rail clamp window has collapsed (V(top) < V(bottom)),
// meaning the supply voltage is too low for the op-amp to pass signal cleanly.
inline bool opampStarved(const Pedal& p, const Circuit& c) {
    if (c.operating.size() < c.nodeNames.size()) return false;
    std::map<string, double> vnode;
    for (size_t k = 0; k < c.nodeNames.size(); k++) vnode[low(c.nodeNames[k])] = c.operating[k];
    std::map<string, double> hi, lo;
    for (const Part& q : p.parts) {
        if (q.kind != 'V' || q.nodes.size() < 2) continue;
        const size_t dot = q.name.rfind('.');
        if (dot == string::npos) continue;
        const string pref = low(q.name.substr(0, dot)), tail = low(q.name.substr(dot+1));
        if (tail == "vhigh") { auto it = vnode.find(low(q.nodes[1])); if (it != vnode.end()) hi[pref] = it->second; }
        else if (tail == "vlow") { auto it = vnode.find(low(q.nodes[0])); if (it != vnode.end()) lo[pref] = it->second; }
    }
    for (const auto& [pref, topV] : hi) {
        auto it = lo.find(pref);
        if (it != lo.end() && topV < it->second - 0.05) return true;
    }
    return false;
}
}
