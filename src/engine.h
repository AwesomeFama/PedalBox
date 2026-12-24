// Reads a pedal file and plays audio through its circuit. No plugin code in here: render.cpp and plugin.cpp both use it.
//
// Every linear part is folded into small matrices once per knob setting (nodal DK method, trapezoidal rule). What is left per
// sample is one voltage per semiconductor junction, solved with Newton's method. The device equations are ngspice's own.
#pragma once
#include "vec.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace pedal {
using std::string; using std::vector;
constexpr double VT = 8.617333262e-5*300.15, GMIN = 1e-12;
constexpr int MAXP = 24, MAXX = 64, MAXITER = 30, TAPS = 32;              // junctions, capacitors
constexpr double TOL = 1e-3;                                               // Newton stops below 1 mV; the error left is far smaller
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
struct Part { char kind; string name; vector<string> nodes; double value = 0; string model, control; char taper = 'B'; vector<int> at; string onlyControl; vector<int> only; };   // model: also the .subckt of an X and the voltage source an F listens to
struct Block { vector<string> ports; vector<Part> parts; };                // a .subckt
struct Model { string type; std::map<string, double> p; double get(const char* k, double d) const { auto i = p.find(k); return i == p.end() ? d : i->second; } };

struct Pedal {
    string name = "Pedal", version = "1", about, face, in, out, text; double faceW = 56, faceH = 111, volts = 5, ledX = 0, ledY = 0, footX = 0, footY = -45.1; bool led = false;
    vector<Control> controls; vector<Part> parts; std::map<string, Model> models;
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
            q.name = prefix+q.name; if (q.kind == 'F') q.model = low(prefix)+q.model;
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
    Pedal p; p.text = text; string onlyC, file, input, title, block; vector<int> only; vector<Part> parts; std::map<string, Block> blocks; std::map<string, std::pair<string, bool>> renamed; vector<string> output; size_t at = 0; int row = 0, outer = 0; bool spice = false, ended = false, named = false;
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
                else if (k == ".volts") { need(2); p.volts = number(w[1]); }
                else if (k == ".in") { need(2); p.in = w[1]; }
                else if (k == ".out") { need(2); p.out = w[1]; }
                else if (k == ".led") { need(3); p.led = true; p.ledX = number(w[1]); p.ledY = number(w[2]); }
                else if (k == ".foot") { need(3); p.footX = number(w[1]); p.footY = number(w[2]); }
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
            if (strchr("RCVI", q.kind)) {
                if (w.size() != 3 || q.kind != 'V') need(4); if (w.size() > 4 && (low(w[3]) != "dc" || w.size() > 5)) throw Error("only a fixed value is possible");
                q.nodes = {w[1], w[2]}; q.value = w.size() == 3 ? 0 : number(w.back()); if (q.kind != 'V' && q.kind != 'I' && q.value <= 0) throw Error("value must be above zero");
            }
            else if (q.kind == 'D') { need(4); q.nodes = {w[1], w[2]}; q.model = low(w[3]); }
            else if (strchr("QJT", q.kind)) { need(5); q.nodes = {w[1], w[2], w[3]}; q.model = low(w[4]); }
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
                if (q.control.empty()) q.control = "Knob"; if (auto n = renamed.find(low(q.control)); n != renamed.end()) { q.control = n->second.first; n->second.second = true; } if (q.value <= 0) throw Error("value must be above zero");
                size_t c = 0; while (c < p.controls.size() && low(p.controls[c].name) != low(q.control)) c++;
                if (c == p.controls.size()) p.controls.push_back({q.control, 0, 0, start, {}, false}); else if (std::isnan(p.controls[c].start)) p.controls[c].start = start;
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
    for (const Part& q : p.parts) if (strchr("DQJT", q.kind)) {
        auto m = p.models.find(q.model); if (m == p.models.end()) throw Error(q.name+": no .model "+q.model);
        const string& t = m->second.type; const bool ok = q.kind == 'D' ? t == "d" : q.kind == 'Q' ? t == "npn" || t == "pnp" : q.kind == 'J' ? t == "njf" || t == "pjf" : t == "triode";
        if (!ok) throw Error(q.name+": wrong kind of .model "+q.model);
    }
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
struct Device {                                                            // Q: ports base-emitter, base-collector. J: gate-source, gate-drain. T: grid-cathode, plate-cathode. D: one port
    char kind; int port;
    double is = 0, nf = VT, nr = VT, bf = 1, br = 1, ivaf = 0, ivar = 0, ikf = 0, ikr = 0, ise = 0, ne = VT, isc = 0, nc = VT, tf = 0, tr = 0, beta = 0, vto = 0, lambda = 0;
    double mu = 0, ex = 1.5, kg1 = 1, kp = 1, kvb = 1, gg = 0, cg = 1, xg = 1.5;
    Junction ja, jb;
};

inline double ex(double u) { return std::exp(std::min(u, 60.)); }
inline double softplus(double u) { return u > 40 ? u : u < -40 ? std::exp(u) : std::log1p(std::exp(u)); }
inline double sigmoid(double u) { return u > 40 ? 1 : u < -40 ? std::exp(u) : 1/(1+std::exp(-u)); }

// Current into both ports, its slopes G = d(i)/d(v) row by row, and the charge on both ports with its slopes H.
inline void device(const Device& d, const double* v, double* i, double* G, double* q, double* H) {
    H[0] = H[1] = H[2] = H[3] = 0; if (d.kind != 'D') q[1] = 0;                // a diode has one junction: q[1] belongs to the next device
    if (d.kind == 'Q') {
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
    } else if (d.kind == 'T') {                                            // Koren's triode, with a smooth 3/2-power grid current
        const double vp = std::max(v[1], 0.), w = std::sqrt(d.kvb+vp*vp), z = d.kp*(1/d.mu+v[0]/w), sp = softplus(z), sg = sigmoid(z);
        const double e1 = vp/d.kp*sp, dg = vp*sg/w, dp = v[1] > 0 ? sp/d.kp-vp*sg*v[0]*vp/(w*w*w) : 0;
        const double pw = e1 > 0 ? std::pow(e1, d.ex-1) : 0, k = 2/d.kg1, ip = k*pw*e1, s = k*d.ex*pw;
        const double c = softplus(d.cg*v[0])/d.cg, pg = std::pow(c, d.xg-1);
        i[0] = d.gg*pg*c+GMIN*v[0]; i[1] = ip+GMIN*v[1]; G[0] = d.gg*d.xg*pg*sigmoid(d.cg*v[0])+GMIN; G[1] = 0; G[2] = s*dg; G[3] = s*dp+GMIN;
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
        auto cap = [&](int a, int b, double c) { if (a != b && c > 0) caps.push_back({a, b, c}); };
        vector<Source> sources; vector<Link> currents; vector<Controlled> controlled; std::map<string, int> named;
        for (const Part* q : parts) {
            if (q->kind == 'S') continue;
            int n[4]; for (size_t k = 0; k < q->nodes.size(); k++) n[k] = node(q->nodes[k]);
            if (q->kind == 'R') { if (n[0] != n[1]) fixed.push_back({n[0], n[1], 1/std::max(q->value, .001)}); }
            else if (q->kind == 'C') cap(n[0], n[1], q->value);
            else if (q->kind == 'V') { named[low(q->name)] = (int)sources.size(); sources.push_back({n[0], n[1], q->value, false}); }
            else if (q->kind == 'E') { controlled.push_back({'E', (int)sources.size(), 0, n[2], n[3], q->value, ""}); named[low(q->name)] = (int)sources.size(); sources.push_back({n[0], n[1], 0, false}); }
            else if (q->kind == 'G') controlled.push_back({'G', n[0], n[1], n[2], n[3], q->value, ""});
            else if (q->kind == 'F') controlled.push_back({'F', n[0], n[1], 0, 0, q->value, q->model});
            else if (q->kind == 'I') currents.push_back({n[0], n[1], q->value});
            else if (q->kind == 'P') { const int c = p.control(q->control); pots.push_back({n[0], n[1], n[2], q->value, q->taper, c, p.controls[c].isSwitch() ? 1/std::max(p.controls[c].positions.size()-1., 1.) : 1.}); }
            else device(p, *q, n, inner, cap);
        }
        sources.push_back({node(p.in), -1, 0, true}); const int o = node(p.out);
        nodes = (int)index.size(); N = nodes+(int)sources.size(); NX = (int)caps.size(); NP = (int)ports.size();
        if (NP > MAXP) throw Error("too many transistors and diodes at once ("+std::to_string(NP)+" junctions, limit "+std::to_string(MAXP)+")");
        if (NX > MAXX) throw Error("too many capacitors at once"); if (N > 400) throw Error("too many nodes at once");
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
        for (const Link& c : currents) { if (c.a >= 0) b0[c.a] -= c.v; if (c.b >= 0) b0[c.b] += c.v; }
        for (const Link& c : caps) gc.push_back(2*rate*c.v);
        rowsA = NP+NX+1; strideA = (rowsA+3)&~3; colsA = NX+2; rowsB = NX+1; strideB = (rowsB+3)&~3; strideP = (NP+3)&~3;
        A.resize(strideA*colsA+4); B.resize(strideB*NP+4); K.resize(NP*NP); work.resize(N*N); rhs.resize(N*(NX+NP+2)); state.resize(NX+2+4);
        for (const Device& d : devices) for (int r = d.port; r < d.port+(d.kind == 'D' ? 1 : 2); r++) { top[r] = d.kind == 'T' ? 1e9 : d.kind == 'D' ? d.nf*std::max(16., std::log(d.nf/(1.4*d.is))) : 16*d.nf; tight[r] = 2.4*d.nf; }   // top: where a volt more starts to matter more than the circuit around it
        for (const Device& d : devices) if (d.kind == 'Q') { if (packs.empty() || packs.back().n == 4) packs.emplace_back(); packs.back().add(d); } else others.push_back(d);
        filters(); choose(std::make_integer_sequence<int, 13>()); values = knobs; fold(values); rest();
    }

    void turn(int control, double value) { values[control] = value; }      // then fold()
    void fold() { fold(values); }

    // Start from the resting voltages, as if the pedal had been on for a while.
    // warm: search from the last resting point. Allocates nothing after the first time, so the audio thread may call it.
    void rest(bool warm = false) {
        if (!warm || !dc(true)) if (!dc(false)) throw Error("no resting point found");
        for (int k = 0; k < NX; k++) state[2+k] = gc[k]*across(operating, caps[k].a, caps[k].b);
        state[0] = 1; state[1] = 0; memset(q1, 0, sizeof q1); memset(iq, 0, sizeof iq);
        double g[4], h[4]; for (const Device& d : devices) pedal::device(d, v+d.port, i+d.port, g, q1+d.port, h);
        memcpy(vold, v, sizeof v); memset(hist, 0, sizeof hist); hp = 0; std::fill(std::begin(lowbuf), std::end(lowbuf), operating[outNode]); lp = 0;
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
    struct Pot { int a, w, b; double r; char taper; int control; double scale; };
    vector<Link> fixed, caps, ports; vector<Pot> pots; vector<Device> devices, others; vector<Pack> packs; double (Circuit::*run)(double) = nullptr; vector<double> S0, b0, bu, gc, K, work, rhs, values;
    std::vector<double> A, B, state; int nodes = 0, outNode = 0, rowsA, strideA, colsA, rowsB, strideB, strideP;
    alignas(32) double v[MAXP+4] = {}, vold[MAXP+4] = {}, q1[MAXP+4] = {}, iq[MAXP+4] = {}, i[MAXP+4] = {}, q[MAXP+4] = {}, G[MAXP][4] = {}, H[MAXP][4] = {}, J[MAXP][MAXP+4] = {}, hist[2*TAPS+4] = {}, lowbuf[8*TAPS+4] = {};
    Filter filter; int hp = 0, lp = 0;

    static string ground(const string& n) { return n == "gnd" ? "0" : n; }
    static double across(const vector<double>& x, int a, int b) { return (a >= 0 ? x[a] : 0)-(b >= 0 ? x[b] : 0); }
    void stamp(vector<double>& S, int a, int b, double g) const { if (a == b) return; if (a >= 0) S[a*N+a] += g; if (b >= 0) S[b*N+b] += g; if (a >= 0 && b >= 0) { S[a*N+b] -= g; S[b*N+a] -= g; } }

    template<class Inner, class Cap> void device(const Pedal& p, const Part& q, const int* n, Inner inner, Cap cap) {
        const Model& m = p.models.at(q.model); Device d{q.kind, (int)ports.size()};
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
        } else if (q.kind == 'T') {                                        // plate grid cathode
            ports.push_back({n[1], n[2], 0}); ports.push_back({n[0], n[2], 0});
            d.mu = m.get("mu", 100); d.ex = m.get("ex", 1.4); d.kg1 = m.get("kg1", 1060); d.kp = m.get("kp", 600); d.kvb = m.get("kvb", 300); d.gg = m.get("gg", 6e-4); d.cg = m.get("cg", 10); d.xg = m.get("xg", 1.3);
            cap(n[1], n[2], m.get("cgk", 0)); cap(n[1], n[0], m.get("cgp", 0)); cap(n[0], n[2], m.get("cpk", 0));
        } else {
            const int k = series(n[1], "rs"); ports.push_back({n[0], k, 0});
            d.is = m.get("is", 1e-14); d.nf = VT*m.get("n", 1); d.tf = m.get("tt", 0); d.ja.set(m.get("cjo", 0), m.get("vj", 1), m.get("m", .5), fc);
        }
        devices.push_back(d);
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

    // Everything that depends on the knobs. No memory is allocated, so the audio thread may call it.
    void fold(const vector<double>& knobs) {
        work = S0; withPots(work, knobs); for (int k = 0; k < nodes; k++) work[k*N+k] += 1e-13;
        for (int k = 0; k < NX; k++) stamp(work, caps[k].a, caps[k].b, gc[k]);
        const int m = NX+NP+2; std::fill(rhs.begin(), rhs.end(), 0);      // columns: constant, input, capacitors, ports
        for (int r = 0; r < N; r++) { rhs[r*m] = b0[r]; rhs[r*m+1] = bu[r]; }
        for (int k = 0; k < NX; k++) { if (caps[k].a >= 0) rhs[caps[k].a*m+2+k] += 1; if (caps[k].b >= 0) rhs[caps[k].b*m+2+k] -= 1; }
        for (int k = 0; k < NP; k++) { if (ports[k].a >= 0) rhs[ports[k].a*m+2+NX+k] -= 1; if (ports[k].b >= 0) rhs[ports[k].b*m+2+NX+k] += 1; }
        solve(work, rhs, N, m);
        auto pick = [&](const Link& l, int c) { return (l.a >= 0 ? rhs[l.a*m+c] : 0)-(l.b >= 0 ? rhs[l.b*m+c] : 0); };
        for (int c = 0; c < colsA; c++) {
            double* a = A.data()+c*strideA;
            for (int r = 0; r < NP; r++) a[r] = pick(ports[r], c);
            for (int r = 0; r < NX; r++) a[NP+r] = 2*gc[r]*pick(caps[r], c)-(c == 2+r ? 1 : 0);   // next state of capacitor r
            a[NP+NX] = rhs[outNode*m+c];
        }
        for (int c = 0; c < NP; c++) {
            double* b = B.data()+c*strideB; for (int r = 0; r < NX; r++) b[r] = 2*gc[r]*pick(caps[r], 2+NX+c);
            b[NX] = rhs[outNode*m+2+NX+c]; for (int r = 0; r < NP; r++) K[r*NP+c] = pick(ports[r], 2+NX+c);
        }
    }

    static double dot(const double* a, const double* b, int n) {
        __m256d s = _mm256_setzero_pd(), t = s; for (int k = 0; k < n; k += 8) { s = _mm256_fmadd_pd(_mm256_loadu_pd(a+k), _mm256_loadu_pd(b+k), s); t = _mm256_fmadd_pd(_mm256_loadu_pd(a+k+4), _mm256_loadu_pd(b+k+4), t); }
        s = _mm256_add_pd(s, t); alignas(32) double x[4]; _mm256_store_pd(x, s); return x[0]+x[1]+x[2]+x[3];
    }
    static void mul(const double* M, int stride, int cols, const double* x, double* y) {
        for (int r = 0; r < stride; r += 4) { __m256d s = _mm256_setzero_pd(); const double* m = M+r; for (int c = 0; c < cols; c++, m += stride) s = _mm256_fmadd_pd(_mm256_loadu_pd(m), _mm256_broadcast_sd(x+c), s); _mm256_storeu_pd(y+r, s); }
    }

    double guard(double y) { if (std::isfinite(y) && std::abs(y) < 1e4) return y; stuck++; try { rest(true); } catch (...) {} return operating[outNode]; }

    template<int... M> void choose(std::integer_sequence<int, M...>) { ((NP == M ? run = &Circuit::step<M> : run), ...); if (!run) run = &Circuit::step<0>; }

    // Everything the junctions do at voltages v: i and its slopes include the charging currents.
    void junctions(double kq) {
        int k = 0;
        for (const Pack& p : packs) {
            V I[2], g[4], Q[2], h[3]; p.run(v, I, g, Q, h); const V K = kq; alignas(32) double o[11][4];
            I[0].store(o[0]); I[1].store(o[1]); Q[0].store(o[2]); Q[1].store(o[3]); (g[0]+K*h[0]).store(o[4]); (g[1]+K*h[1]).store(o[5]); g[2].store(o[6]); (g[3]+K*h[2]).store(o[7]); h[0].store(o[8]); h[1].store(o[9]); h[2].store(o[10]);
            for (int l = 0; l < p.n; l++, k++) {
                const int a = p.port[l]; q[a] = o[2][l]; q[a+1] = o[3][l]; i[a] = o[0][l]+kq*(q[a]-q1[a])-iq[a]; i[a+1] = o[1][l]+kq*(q[a+1]-q1[a+1])-iq[a+1];
                for (int e = 0; e < 4; e++) G[k][e] = o[4+e][l]; H[k][0] = o[8][l]; H[k][1] = o[9][l]; H[k][2] = 0; H[k][3] = o[10][l]; at[k] = a; two[k] = true;
            }
        }
        for (const Device& d : others) {
            const int a = d.port; double *g = G[k], *h = H[k]; pedal::device(d, v+a, i+a, g, q+a, h); at[k] = a; two[k] = d.kind != 'D';
            i[a] += kq*(q[a]-q1[a])-iq[a]; g[0] += kq*h[0];
            if (two[k]) { i[a+1] += kq*(q[a+1]-q1[a+1])-iq[a+1]; g[1] += kq*h[1]; g[2] += kq*h[2]; g[3] += kq*h[3]; }
            k++;
        }
    }
    int at[MAXP] = {}; bool two[MAXP] = {}; double top[MAXP] = {}, tight[MAXP] = {};

    template<int M> double step(double u) {                                // M: number of junctions, 0 when only known at run time
        const int np = M ? M : NP, nd = (int)devices.size(); const double kq = 2*rate;
        alignas(32) double p[MAXP+MAXX+8], y[MAXX+8], dv[MAXP+4]; int n = 0; bool done = false;
        state[1] = u; mul(A.data(), strideA, colsA, state.data(), p);
        for (int r = 0; r < np; r++) { const double d = v[r]-vold[r]; vold[r] = v[r]; v[r] += std::clamp(d, -.05, .05); }   // start from the trend
        while (!done && n < MAXITER) {
            n++; junctions(kq);
            for (int r = 0; r < np; r++) {
                const double* k = K.data()+r*np; double f = p[r]-v[r]; double* j = J[r];
                for (int d = 0; d < nd; d++) {
                    const int a = at[d]; const double* g = G[d]; f += k[a]*i[a];
                    if (two[d]) { f += k[a+1]*i[a+1]; j[a] = -(k[a]*g[0]+k[a+1]*g[2]); j[a+1] = -(k[a]*g[1]+k[a+1]*g[3]); } else j[a] = -k[a]*g[0];
                }
                j[r] += 1; j[np] = f;
            }
            gauss<M>(J, dv); double big = 0;
            for (int r = 0; r < np; r++) {                                 // limit steps that would blow up an exponential
                double e = dv[r]; big = std::max(big, std::abs(e)); if (v[r]+e > top[r] && e > tight[r]) e = v[r] > top[r] ? tight[r] : std::max(top[r]-v[r], tight[r]);
                v[r] += e; dv[r] = e;
            }
            done = big < TOL;
        }
        steps++; iterations += n; worst = std::max(worst, n); stuck += !done;
        for (int d = 0; d < nd; d++) {                                     // the last step was tiny: carry currents and charges along their slopes
            const int a = at[d]; const double *g = G[d], *h = H[d];
            if (two[d]) { i[a] += g[0]*dv[a]+g[1]*dv[a+1]; i[a+1] += g[2]*dv[a]+g[3]*dv[a+1]; q[a] += h[0]*dv[a]+h[1]*dv[a+1]; q[a+1] += h[2]*dv[a]+h[3]*dv[a+1]; }
            else { i[a] += g[0]*dv[a]; q[a] += h[0]*dv[a]; }
        }
        mul(B.data(), strideB, np, i, y);
        const double out = p[np+NX]+y[NX]; for (int r = 0; r < NX; r++) state[2+r] = p[np+r]+y[r];
        for (int r = 0; r < np; r++) { iq[r] = kq*(q[r]-q1[r])-iq[r]; q1[r] = q[r]; }
        return out;
    }

    // Gaussian elimination with row pivoting on J = [matrix | right-hand side], four columns at a time.
    template<int M> void gauss(double (*J)[MAXP+4], double* dv) {
        const int n = M ? M : NP;
        for (int c = 0; c < n; c++) {
            int m = c; for (int r = c+1; r < n; r++) if (std::abs(J[r][c]) > std::abs(J[m][c])) m = r;
            const int from = c&~3; double* t = J[c];
            if (m != c) for (int k = from; k <= n; k += 4) { const __m256d a = _mm256_load_pd(t+k); _mm256_store_pd(t+k, _mm256_load_pd(J[m]+k)); _mm256_store_pd(J[m]+k, a); }
            const double d = 1/t[c];
            for (int r = c+1; r < n; r++) { double* q = J[r]; const __m256d h = _mm256_set1_pd(q[c]*d); for (int k = from; k <= n; k += 4) _mm256_store_pd(q+k, _mm256_fnmadd_pd(h, _mm256_load_pd(t+k), _mm256_load_pd(q+k))); }
        }
        for (int r = n-1; r >= 0; r--) { double s = J[r][n]; for (int k = r+1; k < n; k++) s -= J[r][k]*dv[k]; dv[r] = s/J[r][r]; }
    }

    // Resting point: the supply is turned up in 20 steps so that Newton's method never has to jump.
    double vrest[MAXP+4] = {};
    vector<double> dcS, dcR;
    bool dc(bool warm) {
        vector<double> &S = dcS, &R = dcR; S = S0; R.assign(N*(NP+1), 0); withPots(S, values); const int m = NP+1; for (int k = 0; k < nodes; k++) S[k*N+k] += 1e-13;
        for (int r = 0; r < N; r++) R[r*m] = b0[r];
        for (int k = 0; k < NP; k++) { if (ports[k].a >= 0) R[ports[k].a*m+1+k] -= 1; if (ports[k].b >= 0) R[ports[k].b*m+1+k] += 1; }
        solve(S, R, N, m);
        auto pick = [&](const Link& l, int c) { return (l.a >= 0 ? R[l.a*m+c] : 0)-(l.b >= 0 ? R[l.b*m+c] : 0); };
        double H[4], dv[MAXP+4]; if (warm) memcpy(v, vrest, sizeof v); else memset(v, 0, sizeof v);
        for (int s = warm ? 20 : 1; s <= 20; s++) {                         // the supply comes up in twenty steps
            bool done = false;
            for (int t = 0; t < 2000 && !done; t++) {
                for (size_t k = 0; k < devices.size(); k++) pedal::device(devices[k], v+devices[k].port, i+devices[k].port, G[k], q+devices[k].port, H);
                for (int r = 0; r < NP; r++) {
                    double f = pick(ports[r], 0)*s/20-v[r]; for (int c = 0; c <= NP; c++) J[r][c] = 0;
                    for (size_t j = 0; j < devices.size(); j++) {
                        const int a = devices[j].port, two = devices[j].kind != 'D'; const double k0 = pick(ports[r], 1+a), k1 = two ? pick(ports[r], 2+a) : 0; const double* g = G[j];
                        f += k0*i[a]+(two ? k1*i[a+1] : 0); J[r][a] -= k0*g[0]+(two ? k1*g[2] : 0); if (two) J[r][a+1] -= k0*g[1]+k1*g[3];
                    }
                    J[r][r] += 1; J[r][NP] = f;
                }
                gauss<0>(J, dv); double big = 0;
                for (const Device& d : devices) for (int r = d.port; r < d.port+(d.kind == 'D' ? 1 : 2); r++) { big = std::max(big, std::abs(dv[r])); const double lim = d.kind == 'T' ? 20 : 3.2*d.nf; v[r] += std::clamp(dv[r], -std::max(lim, 1.), lim); }
                done = big < 1e-7; if (!std::isfinite(big)) return false;
            }
            if (!done) return false;
        }
        // The node voltages come from a last solution with the devices inside it. A node that only devices and capacitors reach
        // would otherwise be off by volts from the last nanoampere.
        double big = 0;
        for (int t = 0; t < 8; t++) {
            S = S0; withPots(S, values); for (int k = 0; k < nodes; k++) S[k*N+k] += 1e-13;
            operating.assign(b0.begin(), b0.end()); big = 0;
            for (size_t k = 0; k < devices.size(); k++) {
                const int p = devices[k].port, two = devices[k].kind == 'D' ? 1 : 2; const double* g = G[k]; pedal::device(devices[k], v+p, i+p, G[k], q+p, H);
                for (int r = 0; r < two; r++) {
                    double j = i[p+r]; const Link& l = ports[p+r];
                    for (int c = 0; c < two; c++) {
                        const Link& w = ports[p+c]; const double x = g[2*r+c]; j -= x*v[p+c];
                        if (l.a >= 0 && w.a >= 0) S[l.a*N+w.a] += x; if (l.a >= 0 && w.b >= 0) S[l.a*N+w.b] -= x; if (l.b >= 0 && w.a >= 0) S[l.b*N+w.a] -= x; if (l.b >= 0 && w.b >= 0) S[l.b*N+w.b] += x;
                    }
                    if (l.a >= 0) operating[l.a] -= j; if (l.b >= 0) operating[l.b] += j;
                }
            }
            solve(S, operating, N, 1);
            for (int r = 0; r < NP; r++) { const double x = across(operating, ports[r].a, ports[r].b); big = std::max(big, std::abs(x-v[r])); v[r] = x; }
            if (!std::isfinite(big)) return false; if (big < 1e-11) break;
        }
        if (big > 1e-6) return false;
        memcpy(vrest, v, sizeof v); return true;
    }
};
}
