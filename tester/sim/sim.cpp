// The tester's firmware on a simulated board: two ADS1115, an MCP4728, amplifiers, dividers and relays with the errors real ones have, and a part in the socket
// that follows the engine's own formulas and warms up. Usage: sim [seed] [degrees]; seed 0 is a board without any errors. It talks like the board; lines with ! are for the board itself:
//   !part empty | link | resistor ohms c|b | NPN IS=.. BF=.. LEAK=.. pins=ecb     pins: which leg is in the holes C, B and E, when not cbe
//   !leak cb be ce                ohms of dirt between the holes, 0 for none, instead of what the board has
//   !drip c|b volts ohms          dirt between that line and something at that voltage: 0 is ground, 12 the supply
//   !fault none | open N | stuck N | dirty N ohms | supply volts | input volts | wire c|b | bus     relay N (1-4) never closes, is welded, or has that much more resistance in its contact; what the outputs reach without 12 V; what is plugged in, behind D1; the wire of CAL left in; the bus sticks in the middle of every message to the MCP4728
//   !state                        the four outputs of the MCP4728 in volts, and the relays as bits
#include <cstdio>
#include <iostream>
#include <map>
#include <random>
#include <sstream>
#include <string>
#include "../../src/engine.h"
#include "../firmware/firmware.ino"

using namespace pedal;
namespace {
constexpr double KB = 8.617333262e-5, T0 = 300.15;
double now = 0;                                                            // microseconds
std::mt19937 dice; bool perfect = false; double spread(double s) { return perfect ? 0 : std::uniform_real_distribution<>(-s, s)(dice); } double normal(double s) { return perfect ? 0 : std::normal_distribution<>(0, s)(dice); }

struct Divider { double top, low; double volts(double v) const { return v*low/(top+low); } double source() const { return top*low/(top+low); } };
struct Amp { double offset; };
struct Board {
    double dac[4] = {}, next[4] = {}, gain[4], shift[4]; bool relay[4] = {}; double big[2], mid[2], limit[2], contact[4], leak[3], film[3], hum[2], phase; Amp drive[3], buffer[2]; Divider force[2], term[2], emit[2]; double ntc, series;
    double adcGain[2], adcShift[2], tick[2], room = 23, highest = 11.9, wire[2] = {}; int fault[4] = {}; bool stuck = false; double dirt[4] = {}, input = 11.7, nano, tap, drip[2] = {}, from[2] = {};   // nano: its 5 V, the reference of its own converter. fault: -1 never closes, 1 never opens
    Board() {
        for (int k = 0; k < 4; k++) gain[k] = 1+spread(.025), shift[k] = spread(.01), contact[k] = .1+spread(.05);
        auto divider = [&](double tol) { return Divider{15e3*(1+spread(tol)), 10e3*(1+spread(tol))}; };
        for (int k = 0; k < 2; k++) { big[k] = 1e6*(1+spread(.01)); mid[k] = (k ? 1e5 : 1e4)*(1+spread(.01)); limit[k] = (k ? 33000 : 1500)*(1+spread(.01)); hum[k] = 4e-9; buffer[k].offset = spread(3e-3); force[k] = divider(.001); term[k] = divider(.001);
            adcGain[k] = 1+spread(.0007); adcShift[k] = spread(2); tick[k] = 860*(1+spread(.08)); }
        for (int k = 0; k < 3; k++) { drive[k].offset = spread(3e-3); leak[k] = 1/(2e10*(1+spread(.7))); }
        emit[0] = divider(.001); ntc = 1e4*(1+spread(.01)); series = 1e4*(1+spread(.001)); phase = spread(3.1);
        emit[1] = divider(.001);
        for (double& g : film) g = std::pow(10., -10.25+spread(.75));      // C-B, B-E, C-E: 3 to 100 Gohm, a clean board
        input += spread(.3); nano = 5+spread(.25); tap = 33/(133.)*(1+spread(.015));
        if (perfect) for (int k = 0; k < 3; k++) film[k] = leak[k] = hum[k%2] = 0;
    }
    bool shut(int j) const { return fault[j] ? fault[j] > 0 : relay[j]; }
    double sense(int k) const {
        double g = 1/big[k];
        if (shut(2*k)) g += 1/(mid[k]+contact[2*k]+dirt[2*k]);
        if (shut(2*k+1)) g += 1/(contact[2*k+1]+dirt[2*k+1]);
        return 1/(limit[k]+1/g);
    }
    double out(int k) const { return std::clamp((dac[k]*gain[k]+(dac[k] > 0 ? shift[k] : 0))*2.5+drive[k].offset*2.5, .01, highest); }
} *board;

struct Part {
    std::string type = "empty"; std::map<std::string, double> m; double ohms = 0; char at = 'c', heat = 0; int hole[3] = {0, 1, 2}; double hot = 0;                // hot: degrees above the room
    double get(const char* k, double d) const { const auto i = m.find(k); return i == m.end() ? d : i->second; }
    // currents INTO the three pins of the bare junctions, and their slopes, at a junction temperature
    void flow(const double* v, double T, double* i, double* G) const {
        for (int k = 0; k < 3; k++) i[k] = 0; for (int k = 0; k < 9; k++) G[k] = 0;
        const double vt = KB*T, r = T/T0; 
        auto grow = [&](double is, double n) { return is*std::pow(r, get("XTI", 3)/n)*std::exp((r-1)*get("EG", 1.11)/(n*vt)); };
        auto link = [&](int a, int b, double g) { const double c = g*(v[a]-v[b]); i[a] += c; i[b] -= c; G[4*a] += g; G[4*b] += g; G[3*a+b] -= g; G[3*b+a] -= g; };
        if (type == "D") {
            Device d{'D', 0}; double p = v[0]-v[2], c, g, q[2], H[4]; d.is = grow(get("IS", 1e-14), get("N", 1)); d.nf = vt*get("N", 1); d.kind = 'D'; device(d, &p, &c, &g, q, H);
            i[0] += c; i[2] -= c; G[0] += g; G[8] += g; G[2] -= g; G[6] -= g;
        } else if (type == "NPN" || type == "PNP" || type == "NJF" || type == "PJF") {
            const double s = type[0] == 'N' ? 1 : -1; const bool q = type[1] == 'P' || type[2] == 'P'; Device d{q && type != "PJF" && type != "NJF" ? 'Q' : 'J', 0}; double c[2], g[4], cq[2], H[4];
            if (d.kind == 'Q') {
                d.is = get("IS", 1e-16)*std::pow(r, get("XTI", 3))*std::exp((r-1)*get("EG", 1.11)/vt); d.nf = vt*get("NF", 1); d.nr = vt*get("NR", 1); d.bf = get("BF", 100); d.br = get("BR", 1); auto inv = [&](const char* k) { const double x = get(k, 0); return x > 0 ? 1/x : 0.; };
                d.ivaf = inv("VAF"); d.ivar = inv("VAR"); d.ikf = inv("IKF"); d.ikr = inv("IKR"); d.ne = vt*get("NE", 1.5); d.nc = vt*get("NC", 2); d.ise = grow(get("ISE", 0), get("NE", 1.5)); d.isc = grow(get("ISC", 0), get("NC", 2));
            } else { d.is = grow(get("IS", 1e-14), get("N", 1)); d.nf = vt*get("N", 1); d.beta = get("BETA", 1e-4); d.vto = get("VTO", -2); d.lambda = get("LAMBDA", 0); }
            const double p[2] = {s*(v[1]-v[2]), s*(v[1]-v[0])}; device(d, p, c, g, cq, H);                                                    // ports: base-emitter and base-collector
            i[1] += s*(c[0]+c[1]); i[2] -= s*c[0]; i[0] -= s*c[1];
            const double dp[2][3] = {{0, 1, -1}, {-1, 1, 0}}; const double sign[2][3] = {{0, 1, -1}, {-1, 1, 0}};                             // which pin a port's current enters
            for (int a = 0; a < 2; a++) for (int b = 0; b < 2; b++) for (int x = 0; x < 3; x++) for (int y = 0; y < 3; y++) G[3*x+y] += sign[a][x]*g[2*a+b]*dp[b][y];
        }
        if (type != "D") if (const double l = get("LEAK", 0); l > 0) link(0, 1, 1/l);
        if (type == "D") if (const double l = get("LEAK", 0); l > 0) link(0, 2, 1/l);
    }
} part;

struct Answer { double c, b, e, watts; } answer; double at[6] = {};       // pins, then what is behind the resistances of the leads
bool solve(double T, double hum) {
    const double Gc = board->sense(0), Gb = board->sense(1), Vc = board->out(0), Vb = board->out(1), Ve = board->out(2);
    const char* names[3] = {part.type[1] == 'J' ? "RD" : "RC", "RB", part.type[1] == 'J' || part.type == "D" ? "RS" : "RE"}; double lead[3]; for (int k = 0; k < 3; k++) lead[k] = 1/std::max(part.get(names[k], 0), 1e-2);
    for (int round = 0; round < 1200; round++) {
        if (round == 400) for (double& v : at) v = Ve;                     // lost its way from the last point: from rest instead
        double A[6][7] = {}; auto link = [&](int a, int b, double g) { A[a][a] += g; A[b][b] += g; A[a][b] -= g; A[b][a] -= g; const double c = g*(at[a]-at[b]); A[a][6] -= c; A[b][6] += c; };
        auto source = [&](int a, double v, double g) { A[a][a] += g; A[a][6] += g*(v-at[a]); };
        source(0, Vc, Gc); source(1, Vb, Gb);
        // E servo senses after R19. At either rail it becomes a 47 ohm source.
        const double eo = at[2]+470*(Ve-at[2]);
        const double highest = board->highest; if (eo < .01 || eo > highest) source(2, std::clamp(eo, .01, highest), 1./47);
        else source(2, Ve, 10);
        source(2, 0, 1./25000);
        for (auto& div : board->emit) source(2, 0, 1/(div.top+div.low));
        link(0, 1, board->film[0]); link(1, 2, board->film[1]); link(0, 2, board->film[2]);
        for (int k = 0; k < 2; k++) link(k, 2, board->wire[k]);
        for (int k = 0; k < 3; k++) source(k, 0, board->leak[k]); for (int k = 0; k < 2; k++) source(k, board->from[k], board->drip[k]); for (int k = 0; k < 2; k++) A[k][6] += board->hum[k]*hum+5e-12;
        if (part.type == "link") { link(0, 2, 50); link(1, 2, 50); } if (part.type == "resistor") link(part.at == 'c' ? 0 : 1, 2, 1/part.ohms);
        const bool real = part.type != "empty" && part.type != "link" && part.type != "resistor"; double i[3] = {}, G[9] = {};
        for (int k = 0; k < 3; k++) { if (real) link(part.hole[k], 3+k, lead[k]); else source(3+k, at[k], 1); }
        if (real) { part.flow(at+3, T, i, G); for (int x = 0; x < 3; x++) { A[3+x][6] -= i[x]; for (int y = 0; y < 3; y++) A[3+x][3+y] += G[3*x+y]; } }
        for (int k = 0; k < 6; k++) A[k][k] += 1e-13;
        for (int k = 0; k < 6; k++) { int p = k; for (int r = k+1; r < 6; r++) if (std::abs(A[r][k]) > std::abs(A[p][k])) p = r; std::swap(A[k], A[p]); for (int r = 0; r < 6; r++) if (r != k) { const double f = A[r][k]/A[k][k]; for (int c = k; c < 7; c++) A[r][c] -= f*A[k][c]; } }
        double big = 0, d[6]; for (int k = 0; k < 6; k++) { d[k] = A[k][6]/A[k][k]; if (k > 2) big = std::max(big, std::abs(d[k])); }
        double f = big > .05 ? .05/big : 1;
        // A Newton step from a saturated output must visit the linear segment.
        if ((eo < .01 || eo > highest) && (at[2]-Ve)*(at[2]+f*d[2]-Ve) < 0) f = (Ve-at[2])/d[2];
        double worst = 0; for (int k = 0; k < 6; k++) { at[k] += f*d[k]; worst = std::max(worst, std::abs(d[k])); }
        if (worst < 2e-8) { answer = {at[0], at[1], at[2], 0}; if (real) for (int k = 0; k < 3; k++) answer.watts += i[k]*at[3+k]; return true; }
    }
    return false;
}

double heated = 0;
void warm() {                                                              // 0.4 degrees per milliwatt after a while, a fifth of it within 20 ms: a small metal can in still air
    static double slow = 0, fast = 0; const double dt = (now-heated)*1e-6; heated = now; const double p = std::max(answer.watts, 0.)*1e3;
    slow += (p*.32-slow)*(1-std::exp(-dt/20)); fast += (p*.08-fast)*(1-std::exp(-dt/.02)); part.hot = slow+fast;
}
struct Peaks { double c, b, e, power, heat; int failures; } peak{};
void look() {
    warm();
    if (!solve(273.15+board->room+part.hot, std::sin(2*3.141592653589793*50*now*1e-6+board->phase))) {
        if (!peak.failures++) std::fprintf(stderr, "the simulated part has no solution\n");
        return;
    }
    const double ic = (board->out(0)-answer.c)*board->sense(0), ib = (board->out(1)-answer.b)*board->sense(1);
    peak.c = std::max(peak.c, std::abs(ic)); peak.b = std::max(peak.b, std::abs(ib)); peak.e = std::max(peak.e, std::abs(ic+ib));
    peak.power = std::max(peak.power, ic*(answer.c-answer.e)+ib*(answer.b-answer.e));
    peak.heat = std::max(peak.heat, part.hot);
}

struct Chip { uint8_t pointer = 0; uint16_t config = 0x8583; } chips[2];
int16_t convert(int k) {
    look(); const Board& b = *board; const Chip& c = chips[k]; const int mux = c.config >> 12 & 7, pga = c.config >> 9 & 7;
    static const double full[8] = {6.144, 4.096, 2.048, 1.024, .512, .256, .256, .256}, common[8] = {10e6, 6e6, 6e6, 3e6, 100e6, 100e6, 100e6, 100e6}, across[8] = {22e6, 15e6, 4.9e6, 2.4e6, 710e3, 710e3, 710e3, 710e3};
    const int s = 1-k; const double T = 273.15+b.room+part.hot*.5, r = b.ntc*std::exp(3950*(1/T-1/298.15)), t = b.dac[3]*b.gain[3]+(b.dac[3] > 0 ? b.shift[3] : 0);   // chip 0 looks at the base, chip 1 at the collector
    const double pin = s == 0 ? answer.c : answer.b, volts[4] = {b.force[s].volts(b.out(s)), b.term[s].volts(pin+b.buffer[s].offset), k == 0 ? t : t*r/(r+b.series), b.emit[s].volts(answer.e)};
    const double source[4] = {b.force[s].source(), b.term[s].source(), k == 0 ? 1. : r*b.series/(r+b.series), b.emit[s].source()};
    static const int plus[8] = {0, 0, 1, 2, 0, 1, 2, 3}, minus[8] = {1, 3, 3, 3, -1, -1, -1, -1}; const int p = plus[mux], n = minus[mux]; double v;
    if (n < 0) v = volts[p]/(1+source[p]/common[pga]);
    else { const double gc = 1/common[pga], gd = 1/across[pga], g1 = 1/source[p], g2 = 1/source[n], a = g1+gc+gd, d = g2+gc+gd, det = a*d-gd*gd, i1 = g1*volts[p], i2 = g2*volts[n]; v = ((d-gd)*i1-(a-gd)*i2)/det; }
    const double lsb = full[pga]/32768; return (int16_t)std::clamp(std::round(v*b.adcGain[k]/lsb+b.adcShift[k]+normal(std::max(.6, 8e-6/lsb))), -32768., 32767.);
}

std::string line; size_t place = 0; bool ended = false; uint8_t address = 0; std::string sent; std::string got; size_t taken = 0;
void order(const std::string& s) {
    std::istringstream in(s); std::string word; in >> word;
    if (word == "!stats") {
        std::printf("%.10g %.10g %.10g %.10g %.10g %d\n", peak.c, peak.b, peak.e, peak.power, peak.heat, peak.failures);
        std::fflush(stdout); return;
    }
    if (word == "!state") { const Board& b = *board; int bits = 0; for (int k = 0; k < 4; k++) bits |= b.relay[k] << k; std::printf("%.3f %.3f %.3f %.3f %d\n", b.dac[0], b.dac[1], b.dac[2], b.dac[3], bits); std::fflush(stdout); return; }
    if (word == "!leak") { double x; for (double& g : board->film) { in >> x; g = x > 0 ? 1/x : 0; } std::printf("ok\n"); std::fflush(stdout); return; }
    if (word == "!drip") { char at; double v, x; in >> at >> v >> x; board->from[at == 'b'] = v; board->drip[at == 'b'] = x > 0 ? 1/x : 0; std::printf("ok\n"); std::fflush(stdout); return; }
    if (word == "!fault") {
        Board& b = *board; int n = 0; char at; in >> word;
        if (word == "none") { b.highest = 11.9; b.input = 11.7; for (int k = 0; k < 4; k++) b.fault[k] = 0, b.dirt[k] = 0; b.wire[0] = b.wire[1] = 0; b.stuck = false; }
        else if (word == "supply") in >> b.highest; else if (word == "input") in >> b.input; else if (word == "bus") b.stuck = true; else if (word == "wire") { in >> at; b.wire[at == 'b'] = 1e-4; }
        else { in >> n; if (word == "dirty") in >> b.dirt[n-1]; else b.fault[n-1] = word == "stuck" ? 1 : -1; }
        std::printf("ok\n"); std::fflush(stdout); return;
    }
    if (word != "!part") return;
    peak = {}; part = Part{}; for (double& x : at) x = 0; in >> part.type;
    if (part.type == "resistor") in >> part.ohms >> part.at; else while (in >> word) { if (word.starts_with("pins=")) { for (int k = 0; k < 3; k++) part.hole[std::string("cbe").find(word[5+k])] = k; continue; } const auto k = word.find('='); part.m[word.substr(0, k)] = std::stod(word.substr(k+1)); }
    now += 6e7; heated = now; std::printf("ok\n"); std::fflush(stdout);
}
}

void pinMode(uint8_t, uint8_t) {}
void digitalWrite(uint8_t pin, uint8_t v) { warm(); if (pin >= 2 && pin < 6) board->relay[pin-2] = v; if (pin == 6 && !v) std::copy(board->next, board->next+4, board->dac); }
void delay(uint32_t ms) { for (uint32_t k = 0; k < std::min<uint32_t>(ms, 40); k++) { now += 1e3*ms/std::min<uint32_t>(ms, 40); look(); } }
int analogRead(uint8_t pin) {
    now += 112; const Board& b = *board; const double v = pin == A0 ? b.input*b.tap : b.dac[3]*b.gain[3]+(b.dac[3] > 0 ? b.shift[3] : 0);
    return (int)std::clamp(std::floor(v/b.nano*1024+normal(.5)), 0., 1023.);
}
uint32_t micros() { now += 4; return (uint32_t)(uint64_t)now; }
uint32_t millis() { return (uint32_t)(now/1000); }

Port Serial; Bus Wire;
bool Port::available() {
    while (place >= line.size()) { if (ended || !std::getline(std::cin, line)) { ended = true; return false; } if (line.starts_with("!")) { order(line); line.clear(); continue; } line += '\n'; place = 0; now += 2000; }
    return true;
}
int Port::read() { return (unsigned char)line[place++]; }
void Port::print(const char* s) { std::fputs(s, stdout); } void Port::print(char c) { std::fputc(c, stdout); } void Port::print(long v) { std::printf("%ld", v); }
void Port::println(const char* s) { std::puts(s); std::fflush(stdout); } void Port::println(long v) { std::printf("%ld\n", v); std::fflush(stdout); }

void Bus::beginTransmission(uint8_t a) { address = a; sent.clear(); }
void Bus::write(uint8_t v) { sent += (char)v; now += 22.5; }
uint8_t Bus::endTransmission() {
    auto at = [](size_t k) { return (uint8_t)sent[k]; };
    if (address == 0x60) {
        if (sent.size()%3) return 4;
        const bool stuck = board->stuck; if (stuck) { if (!limit) std::exit(3); sent.resize(6); now += limit; }   // without a time limit the real one never returns
        for (size_t k = 0; k < sent.size(); k += 3) { if ((at(k) & 0xF9) != 0x41) return 4; const int c = at(k) >> 1 & 3; const bool internal = at(k+1) & 0x80, twice = at(k+1) & 0x10; if (at(k+1) & 0x60 || !internal || !twice) return 4;
            board->next[c] = ((at(k+1) & 15) << 8 | at(k+2))*1e-3; }
        return stuck ? 5 : 0;
    }
    if (address != 0x48 && address != 0x49) return 2;
    Chip& c = chips[address-0x48]; if (sent.empty()) return 0; c.pointer = at(0) & 3; if (sent.size() == 3 && c.pointer == 1) c.config = at(1) << 8 | at(2); return 0;
}
uint8_t Bus::requestFrom(uint8_t a, uint8_t n) { if (a != 0x48 && a != 0x49) return 0; const Chip& c = chips[a-0x48]; const uint16_t v = c.pointer == 0 ? (uint16_t)convert(a-0x48) : c.config; got = {(char)(v >> 8), (char)v}; taken = 0; now += 70; return n; }
uint8_t Bus::read() { return (uint8_t)got[taken++]; }

int main(int argc, char** argv) {
    const int seed = argc > 1 ? std::atoi(argv[1]) : 1; perfect = !seed; dice.seed(seed); Board b; if (argc > 2) b.room = std::atof(argv[2]); board = &b; setup(); while (!ended) loop();
}
