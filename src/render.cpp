// Plays raw 64-bit samples (volts) through a pedal file. For checks and offline renders.
// render pedal.txt|circuit.cir in.f64 out.f64 rate [knob=value ...] [move=knob:from:to] [pickup=henry:ohms:farads:ohms of the pots[:volume:tone]] [live=siemens:iron:edge:ohms:farads] [right=file.f64] [twice]     prints one line of JSON
#include "engine.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
using clk = std::chrono::steady_clock;
static double secs(clk::time_point a) { return std::chrono::duration<double>(clk::now()-a).count(); }

int main(int n, char** a) try {
    if (n < 5) { puts("render pedal.txt in.f64 out.f64 rate [knob=value ...]"); return 2; }
    pedal::flushZero();                                                    // very small numbers count as zero
    const pedal::Pedal raw = pedal::parse(pedal::load(a[1])); const double rate = atof(a[4]);
    std::vector<double> knobs; for (auto& c : raw.controls) knobs.push_back(c.start);
    int moving = -1; double from = 0, to = 0, supply = 1.0; bool rest = false, twice = false; pedal::Pickup guitar; std::string right;   // right: where the second output goes
    for (int k = 5; k < n; k++) {
        std::string s = a[k]; const size_t e = s.find('='); if (s == "rest") { rest = true; continue; } if (s == "twice") { twice = true; continue; }   // twice: at double the internal rate
        if (e == std::string::npos) throw pedal::Error("write knob=value: "+s);
        std::string key = s.substr(0, e), v = s.substr(e+1);
        if (key == "right") right = v;
        else if (key == "supply") supply = std::clamp(atof(v.c_str()), pedal::SUPPLY_MIN, pedal::SUPPLY_MAX);
        else if (key == "move") { const size_t c = v.find(':'), d = v.rfind(':'); moving = raw.control(v.substr(0, c)); from = atof(v.substr(c+1, d-c-1).c_str()); to = atof(v.substr(d+1).c_str()); knobs[moving] = from; }
        else if (key == "pickup" || key == "live") {                       // live: that guitar was heard with its knobs where they are, by an input of so many ohms and farads
            std::vector<double*> q{&guitar.henry, &guitar.ohms, &guitar.farads, &guitar.pots, &guitar.volume, &guitar.tone}; if (key == "live") { q = {&guitar.loss, &guitar.iron, &guitar.edge, &guitar.heardOhms, &guitar.heardFarads}; guitar.live = true; }
            for (double* x : q) if (!v.empty()) { const size_t c = v.find(':'); *x = pedal::number(v.substr(0, c)); v = c == std::string::npos ? "" : v.substr(c+1); }
        }
        else knobs[raw.control(key)] = atof(v.c_str());
    }
    const pedal::Pedal p = pedal::withSupply(raw, supply);
    std::ifstream g(a[2], std::ios::binary|std::ios::ate); if (!g) throw pedal::Error("cannot open the input"); std::vector<double> u(size_t(g.tellg())/8); g.seekg(0); g.read((char*)u.data(), u.size()*8);
    auto t = clk::now(); pedal::Circuit c(p, knobs, rate, 1, guitar, twice); const double start = secs(t);
    double fold = 0; for (size_t k = 0; k < p.controls.size() && !fold; k++) if (!p.controls[k].isSwitch()) { const double x = knobs[k]; t = clk::now(); for (int j = 1; j <= 200; j++) { c.turn((int)k, x+(x > .5 ? -1e-3 : 1e-3)*(j%200)); c.fold(); } fold = secs(t)/200; c.calm(); }   // a knob on its way, and back where it was
    std::vector<double> y(u.size()), other(u.size()), blocks; const size_t B = 64; t = clk::now();
    for (size_t i = 0; i < u.size(); i += B) {
        const auto b = clk::now(); const size_t e = std::min(i+B, u.size());
        if (moving >= 0) { c.turn(moving, from+(to-from)*i/u.size()); c.fold(); }
        for (size_t k = i; k < e; k++) { const double in[2] = {u[k], u[k]}; double out[2] = {}; c.sample(in, out); y[k] = out[0]; other[k] = out[c.channels()-1]; }
        blocks.push_back(secs(b)*rate/B);
    }
    const double load = secs(t)*rate/std::max<size_t>(u.size(), 1); std::sort(blocks.begin(), blocks.end());
    std::ofstream(a[3], std::ios::binary).write((char*)y.data(), y.size()*8); if (!right.empty()) std::ofstream(right, std::ios::binary).write((char*)other.data(), other.size()*8);
    printf("{\"load\": %.5f, \"load_p999\": %.5f, \"iterations\": %.3f, \"worst\": %d, \"stuck\": %lld, \"flipped\": %lld, \"start_ms\": %.3f, \"knob_us\": %.2f, \"latency\": %d, \"over\": %d, \"junctions\": %d, \"capacitors\": %d, \"nodes\": %d",
           load, blocks.empty() ? 0 : blocks[size_t(blocks.size()*.999)], c.steps ? double(c.iterations)/c.steps : 0, c.worst, c.stuck, c.flipped, 1e3*start, 1e6*fold, c.latency(), c.over, c.NP, c.NX, c.N);
    if (rest) { printf(", \"rest\": {"); for (size_t k = 0; k < c.nodeNames.size(); k++) printf("%s\"%s\": %.6f", k ? ", " : "", c.nodeNames[k].c_str(), c.operating[k]); printf("}"); }
    puts("}"); return 0;
} catch (const std::exception& e) { fprintf(stderr, "%s\n", e.what()); return 1; }
