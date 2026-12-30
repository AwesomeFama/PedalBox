// The window: the active pedal's face with knobs, toggles, lamp, footswitch, and a chain bar when multiple models are loaded. Included by plugin.cpp.
#pragma once
#include "ui_backend.h"

// What the user has chosen under Advanced in the menu. It holds for every project, so it is in a file of the user's own and not in the project.
static bool guitarToo = false, autoReload = false, voltageToo = false;     // show the pickup, volume and tone of the guitar; watch pedal.txt and reload on save; show per-slot supply voltage
static void recall() {
    guitarToo = false; autoReload = false; voltageToo = false; multiCorePref.store(true, std::memory_order_relaxed);
    try {
        if (const auto f = ui::settingsPath(); !f.empty()) {
            const string s = "\n"+pedal::read(f);
            guitarToo = s.find("\nguitar 1") != string::npos;
            autoReload = s.find("\nreload 1") != string::npos;
            voltageToo = s.find("\nvoltage 1") != string::npos;
            multiCorePref.store(s.find("\nmulticore 0") == string::npos, std::memory_order_relaxed);
        }
    } catch (...) {}
}
static void remember() {
    try {
        const auto f = ui::settingsPath(); if (f.empty()) return;
        box::fs::create_directories(f.parent_path());
        std::ofstream o(f, std::ios::binary);
        o << "guitar " << (guitarToo ? 1 : 0) << "\n";
        if (autoReload) o << "reload 1\n";
        if (voltageToo) o << "voltage 1\n";
        if (!multiCorePref.load(std::memory_order_relaxed)) o << "multicore 0\n";
    } catch (...) {}
}

class View : public ui::Client {
    static constexpr double BAR = 34, CHAIN = 30, FOOT = 26, ROOM = 640, PAD = 14, SIDES = 50, NOISE = 52, FAST = 28, SKIRT = 3.35;
    static constexpr double LOAD = 58, LOADW = 100, DIAL = 110;
    static constexpr double DIPW = 2.54, DIPH = 9.6;
    static constexpr double MENUW = 22, MENUH = 10;
    static constexpr int UI_MENU = 900, UI_NOTE = 901, UI_ADD = 902, MENUS = 910, UI_SEL = 950, UI_BYP = 960, UI_REM = 970, UI_SUP_33 = 979, UI_SUP_50 = 980, UI_SUP_100 = 981, UI_SUP_200 = 982;

    Box& b; std::unique_ptr<ui::Host> host; std::unique_ptr<ui::Image> face;
    double drawn[SLOTS+18] = {}; string shownPedal, shownNote; bool shownChanged = false, guitar = false, voltage = false; int shownUnits = 1, shownSel = 0; double shownW = 0, shownH = 0;
    bool watching = false; box::fs::path watchedFile; box::fs::file_time_type watchedTime{}; uint64_t nextWatchMs = 0, nextSupplyMs = 0;
    int hot = -1, held = -1; double lastY = 0, grip = 0;

    const Unit& cur() const { return b.units[std::clamp(b.selected, 0, std::max(b.unitCount-1, 0))]; }
    int sel() const { return std::clamp(b.selected, 0, std::max(b.unitCount-1, 0)); }
    double chainH() const { return b.unitCount > 1 ? CHAIN : 0; }
    double W() const { const double minW = b.unitCount > 1 ? 450. : 410.; return std::max(minW, (cur().pedal.faceW+2*SKIRT)*mm()+2*PAD); }
    double H() const { return BAR+chainH()+ROOM+FOOT*(1+guitar+voltage); }
    double guitarTop() const { return BAR+chainH()+ROOM; }
    double supplyTop() const { return BAR+chainH()+ROOM+(guitar ? FOOT : 0); }
    static double supplyToNorm(double v) {
        v = std::clamp(v, pedal::SUPPLY_MIN, pedal::SUPPLY_MAX);
        return v <= 1. ? .5*(1.-std::log(v)/std::log(pedal::SUPPLY_MIN)) : .5+.5*std::log(v)/std::log(pedal::SUPPLY_MAX);
    }
    static double normToSupply(double t) {
        t = std::clamp(t, 0., 1.);
        return std::clamp(t <= .5 ? std::pow(pedal::SUPPLY_MIN, 1.-2.*t) : std::pow(pedal::SUPPLY_MAX, 2.*t-1.), pedal::SUPPLY_MIN, pedal::SUPPLY_MAX);
    }
    double mm() const { return (ROOM-2*PAD)/(cur().pedal.faceH+2*SKIRT); }
    double X(double x) const { return W()/2+x*mm(); }
    double Y(double y) const { return BAR+chainH()+ROOM/2-y*mm(); }
    double wordsEnd() const { return W()-SIDES-NOISE-FAST-20; }
    double knobSize() const { double d = 30; const auto& c = cur().pedal.controls; for (size_t i = 0; i < c.size(); i++) for (size_t j = 0; j < i; j++) if (!c[i].listed && !c[j].listed && (!c[i].dip || !c[j].dip)) d = std::min(d, std::hypot(c[i].x-c[j].x, c[i].y-c[j].y)); return std::clamp(.74*d, 9., 19.); }
    static bool lever(const pedal::Control& c) { return c.isSwitch() && c.positions.size() <= 3; }

    struct PillRect { double x, w; };
    void chainLayout(PillRect pills[UNITS], double& addX, double& addW) const {
        const int n = b.unitCount; const bool hasAdd = n < UNITS;
        const double pad = 8, gap = 16; addW = hasAdd ? 24 : 0;
        const double avail = W()-2*pad-(n-1)*gap-(hasAdd ? addW+8 : 0);
        const double pw = std::max(60., avail/n);
        double x = pad;
        for (int i = 0; i < n; i++) { pills[i] = {x, pw}; x += pw+gap; }
        addX = W()-pad-addW;
    }

    static void shadow(ui::Canvas& g, double x, double y, double r) { for (int k = 0; k < 6; k++) g.fillDisc(x, y, r*(1.02+.035*k), ui::rgb(0, 0, 0, 26)); }

    double logicalW() const override { return W(); }
    double logicalH() const override { return H(); }

    void paintBack(ui::Canvas& g, double s) override {
        g.clear(ui::rgb(38, 38, 41));
        const auto& p = cur().pedal; const double m = mm(), fw = p.faceW*m, fh = p.faceH*m, fx = X(-p.faceW/2), fy = Y(p.faceH/2), k = SKIRT*m;
        for (int i = 6; i > 0; i--) g.fillRoundRect(fx-k-i, fy-k-i+3, fw+2*k+2*i, fh+2*k+2*i, 5*m+i, ui::rgb(0, 0, 0, 22));
        g.fillRoundRectGradV(fx-k, fy-k, fw+2*k, fh+2*k, 5*m, ui::rgb(196, 197, 200), ui::rgb(128, 129, 133));
        if (face) g.fillRoundRectImage(fx, fy, fw, fh, 2*m, *face, s);
        else {
            unsigned h = 7; for (char c : p.name) h = h*31+(unsigned char)c; const double hue = h%360/60., f = 1-std::abs(std::fmod(hue, 2)-1); const int i = (int)hue; const double r = i == 0 || i == 5 ? 1 : i == 1 || i == 4 ? f : 0, q = i == 1 || i == 2 ? 1 : i == 0 || i == 3 ? f : 0, v = i == 3 || i == 4 ? 1 : i == 2 || i == 5 ? f : 0;
            g.fillRoundRectGradV(fx, fy, fw, fh, 2*m, ui::rgb(int(50+80*r), int(50+80*q), int(54+80*v)), ui::rgb(int(30+45*r), int(30+45*q), int(34+45*v)));
            const double d = knobSize();
            for (const auto& c : p.menus) g.drawText(c.name, X(c.x)-60, Y(c.y+MENUH/2+3.6)-9, 120, 18, 2.9*m, ui::rgb(240, 236, 224), 0, true);
            for (const auto& c : p.controls) if (c.listed) continue; else if (c.dip) { g.save(); g.translate(X(c.x), Y(c.y-DIPH/2-8)); g.rotate(-90); g.drawText(c.name, -7.5*m, -1.3*m, 15*m, 2.6*m, 1.9*m, ui::rgb(240, 236, 224)); g.restore(); }
            else g.drawText(c.name, X(c.x)-60, Y(c.y+(lever(c) ? 5 : d/2)+3.6)-9, 120, 18, 2.9*m, ui::rgb(240, 236, 224), 0, true);
            g.drawText(p.name, fx+4, Y(-22)-24, fw-8, 48, std::min(7*m, 1.7*fw/std::max<size_t>(p.name.size(), 1)), ui::rgb(240, 236, 224), 0, true);
        }
        const double x = X(p.footX), y = Y(p.footY); shadow(g, x, y+2, 6.6*m); g.fillLitDisc(x, y, 6.8*m, ui::rgb(236, 236, 238), ui::rgb(120, 121, 125)); g.strokeRing(x, y, 6.8*m, ui::rgb(70, 70, 74, 160), 1);
        for (const auto& c : p.controls) if (c.listed) continue; else if (c.dip) {
            const double dx = X(c.x), dy = Y(c.y); g.fillRect(dx-DIPW/2*m-.3, dy-DIPH/2*m, DIPW*m+.6, DIPH*m, ui::rgb(28, 74, 148)); g.fillRect(dx-.8*m, dy-2.7*m, 1.6*m, 5.4*m, ui::rgb(14, 22, 38));
        } else if (lever(c)) { g.fillLitDisc(X(c.x), Y(c.y), 4.3*m, ui::rgb(228, 228, 230), ui::rgb(118, 119, 123)); g.strokeRing(X(c.x), Y(c.y), 4.3*m, ui::rgb(60, 60, 64, 170), 1); g.fillLitDisc(X(c.x), Y(c.y), 3.1*m, ui::rgb(120, 120, 124), ui::rgb(50, 50, 54)); }
    }

    void paintFront(ui::Canvas& g, double) override {
        const int u = sel(); const Unit& U = b.units[u]; const auto& p = U.pedal; const double m = mm(), d = knobSize(), pi = 3.14159265358979; const bool on = U.off < .5;
        const uint32_t offId = unitOff(u), inId = unitIn(u), outId = unitOut(u), stId = unitStereo(u);
        if (U.engine || b.active) for (size_t k = 0; k < p.controls.size(); k++) {
            const auto& c = p.controls[k]; const double x = X(c.x), y = Y(c.y), v = U.value[k]; if (c.listed) continue;
            if (c.dip) {
                const double top = y+(box::position(c, v) ? -2.5 : .1)*m; g.fillRectGradV(x-.65*m, top, 1.3*m, 2.4*m, ui::rgb(255, 255, 255), ui::rgb(186, 188, 194)); continue;
            }
            if (lever(c)) {
                const double t = c.positions.size() < 2 ? 0 : 1-2.*box::position(c, v)/(c.positions.size()-1), ly = y-4.3*m*t;
                g.drawLine(x+1.5, y+2, x+1.5, ly+3, ui::rgb(0, 0, 0, 70), 3.2*m, true);
                g.drawLine(x, y, x, ly, ui::rgb(176, 177, 181), 2.5*m, true);
                g.fillLitDisc(x, ly, 1.75*m, ui::rgb(255, 255, 255), ui::rgb(150, 151, 156)); continue;
            }
            const double r = d/2*m, at = c.isSwitch() ? box::place(c, box::position(c, v)) : v, a = (-150+300*at)*pi/180, sx = std::sin(a), sy = -std::cos(a);
            shadow(g, x+1, y+3, r); g.fillDisc(x, y, r, ui::rgb(18, 18, 19));
            for (int i = 0; i < 24; i++) { const double q = a+i*pi/12; g.drawLine(x+std::sin(q)*r*.86, y-std::cos(q)*r*.86, x+std::sin(q)*r*.98, y-std::cos(q)*r*.98, ui::rgb(62, 62, 66), .35*m); }
            g.fillLitDisc(x, y, r*.84, ui::rgb(84, 84, 89), ui::rgb(24, 24, 26)); g.strokeRing(x, y, r*.84, ui::rgb(110, 110, 116, 120), .8);
            g.drawLine(x+sx*r*.34, y+sy*r*.34, x+sx*r*.92, y+sy*r*.92, ui::rgb(246, 243, 232), std::max(.09*r, 1.6), true);
        }
        if (U.engine || b.active) for (size_t k = 0; k < p.menus.size(); k++) {
            const auto& c = p.menus[k]; const double x = X(c.x-MENUW/2), y = Y(c.y+MENUH/2), w = MENUW*m, h = MENUH*m; const bool lit = hot == MENUS+(int)k; const auto now = chosen(c); const double row = 3.9*m;
            g.fillRoundRect(x, y+1.5, w, h, 1.2*m, ui::rgb(0, 0, 0, 70)); g.fillRoundRectGradV(x, y, w, h, 1.2*m, lit ? ui::rgb(66, 66, 71) : ui::rgb(52, 52, 56), ui::rgb(26, 26, 29)); g.strokeRoundRect(x, y, w, h, 1.2*m, lit ? ui::rgb(170, 170, 176) : ui::rgb(112, 112, 118), 1);
            for (size_t i = 0; i < now.size(); i++) g.drawText(now[i], x+1.2*m, y+h/2+(i-now.size()/2.)*row, w-4*m, row, (i ? 2.3 : 2.6)*m, i ? ui::rgb(176, 176, 182) : ui::rgb(240, 236, 224), -1);
            g.drawText("\xE2\x96\xBE", x+w-3.4*m, y, 3*m, h, 2.6*m, ui::rgb(176, 176, 182));
        }
        if (p.led) {
            const double x = X(p.ledX), y = Y(p.ledY); if (on) for (int i = 7; i > 0; i--) g.fillDisc(x, y, (1.6+.75*i)*m, ui::rgb(255, 40, 30, 16));
            g.fillLitDisc(x, y, 2.6*m, ui::rgb(210, 210, 214), ui::rgb(80, 80, 84));
            if (on) g.fillLitDisc(x, y, 1.75*m, ui::rgb(255, 210, 190), ui::rgb(240, 24, 18)); else g.fillLitDisc(x, y, 1.75*m, ui::rgb(120, 60, 56), ui::rgb(58, 14, 14));
        }
        { const double x = X(p.footX), y = Y(p.footY), r = (held == (int)offId ? 4.1 : 4.4)*m; shadow(g, x, y+1.5, r); g.fillLitDisc(x, y, r, ui::rgb(255, 255, 255), ui::rgb(134, 135, 140), held == (int)offId ? .15 : .5); g.strokeRing(x, y, r, ui::rgb(90, 90, 94, 150), .8); }

        // Top bar, optional chain bar, and bottom line
        const double ch = chainH();
        g.fillRect(0, 0, W(), BAR, ui::rgb(24, 24, 26));
        g.fillRect(0, BAR+ch+ROOM, W(), H()-(BAR+ch+ROOM), ui::rgb(24, 24, 26));
        const auto pale = ui::rgb(236, 236, 238), dim = ui::rgb(160, 160, 166);
        g.drawText("\xE2\x96\xBE", 10, 0, 18, BAR, 14, dim, -1);
        const double nameMaxW = b.unitCount == 1 ? W()-234 : W()-204;
        g.drawText(p.name.empty() || !U.engine ? "Choose a pedal" : p.name, 28, 0, nameMaxW, BAR, 14, hot == UI_MENU ? ui::rgb(255, 255, 255) : pale, -1, true);
        if (b.unitCount == 1) {
            const double ax = W()-204, ay = 7, aw = 22, ah = 20;
            if (hot == UI_ADD) g.fillRoundRect(ax, ay, aw, ah, 4, ui::rgb(64, 64, 70));
            g.strokeRoundRect(ax, ay, aw, ah, 4, hot == UI_ADD ? ui::rgb(148, 148, 156) : ui::rgb(78, 78, 84), 1);
            g.drawText("+", ax, ay-1, aw, ah, 14, hot == UI_ADD ? pale : dim, 0, true);
        }
        g.drawText("In "+b.text(inId, U.in), W()-176, 0, 80, BAR, 11.5, hot == (int)inId ? pale : dim, 1);
        g.drawText("Out "+b.text(outId, U.out), W()-92, 0, 80, BAR, 11.5, hot == (int)outId ? pale : dim, 1);

        if (b.unitCount > 1) {
            g.fillRect(0, BAR, W(), CHAIN, ui::rgb(30, 30, 33));
            g.drawLine(0, BAR, W(), BAR, ui::rgb(48, 48, 52), 1);
            g.drawLine(0, BAR+CHAIN-1, W(), BAR+CHAIN-1, ui::rgb(18, 18, 20), 1);
            PillRect pills[UNITS]; double addX = 0, addW = 0; chainLayout(pills, addX, addW);
            for (int i = 0; i < b.unitCount; i++) {
                const auto& pr = pills[i]; const bool isSel = i == u, isOn = b.units[i].off < .5;
                const double py = BAR+4, ph = CHAIN-8;
                g.fillRoundRect(pr.x, py, pr.w, ph, 4, isSel ? ui::rgb(62, 62, 68) : hot == UI_SEL+i ? ui::rgb(46, 46, 52) : ui::rgb(38, 38, 42));
                g.strokeRoundRect(pr.x, py, pr.w, ph, 4, isSel ? ui::rgb(142, 142, 150) : ui::rgb(66, 66, 72), 1);
                // Slot bypass LED dot
                const double lx = pr.x+10, ly = BAR+CHAIN/2;
                g.fillDisc(lx, ly, 3.3, isOn ? ui::rgb(236, 72, 54) : ui::rgb(82, 46, 44));
                if (hot == UI_BYP+i) g.strokeRing(lx, ly, 5.2, ui::rgb(220, 220, 226, 180), 1);
                // Slot name
                const string label = b.units[i].pedal.name.empty() ? "Slot "+std::to_string(i+1) : b.units[i].pedal.name;
                g.drawText(label, pr.x+18, py, std::max(10., pr.w-36), ph, 11.5, isSel ? ui::rgb(250, 250, 252) : isOn ? pale : dim, 0, isSel);
                // Remove 'x' button
                g.drawText("\xC3\x97", pr.x+pr.w-18, py, 16, ph, 12, hot == UI_REM+i ? ui::rgb(255, 130, 120) : dim, 0);
                // Arrow to next slot
                if (i+1 < b.unitCount) g.drawText("\xE2\x86\x92", pr.x+pr.w, BAR, 16, CHAIN, 11.5, dim, 0);
            }
            if (b.unitCount < UNITS) {
                const double py = BAR+4, ph = CHAIN-8;
                if (hot == UI_ADD) g.fillRoundRect(addX, py, addW, ph, 4, ui::rgb(64, 64, 70));
                g.strokeRoundRect(addX, py, addW, ph, 4, hot == UI_ADD ? ui::rgb(148, 148, 156) : ui::rgb(78, 78, 84), 1);
                g.drawText("+", addX, py-1, addW, ph, 13, hot == UI_ADD ? pale : dim, 0, true);
            }
        }

        auto button = [&](uint32_t id, const string& s, double x, double y, double wide) {
            const bool lit = *b.find(id) > .5;
            if (lit) g.fillRoundRect(x, y+4.5, wide, FOOT-9, 4, ui::rgb(70, 70, 76));
            g.strokeRoundRect(x, y+4.5, wide, FOOT-9, 4, ui::rgb(92, 92, 98), 1);
            g.drawText(s, x, y, wide, FOOT, 11.5, lit || hot == (int)id ? pale : dim);
        };
        button(stId, b.text(stId, U.stereo), W()-SIDES-8, H()-FOOT, SIDES);
        button(ID_GATE, b.noise > .5 ? "Gate "+std::to_string(gateLevel(gateAt(b.noise))) : "Gate", W()-SIDES-NOISE-14, H()-FOOT, NOISE);
        button(ID_TWICE, "2x", wordsEnd(), H()-FOOT, FAST);
        if (guitar) {
            const double top = guitarTop(); const bool in = b.pickup > .5, real = b.real();
            g.drawText("Guitar", 12, top, 44, FOOT, 12, dim, -1);
            button(ID_PICKUP, real ? "Measured" : in ? b.text(ID_PICKUP, b.pickup) : "Pickup", LOAD, top, LOADW);
            for (const uint32_t id : {ID_VOLUME, ID_TONE}) {
                const double x = W()-(id == ID_VOLUME ? 2 : 1)*DIAL+6, y = top+FOOT/2, v = guitarAt(id), a = (-150+300*v)*pi/180;
                const auto c = real ? ui::rgb(232, 163, 61) : !in ? ui::rgb(92, 92, 98) : hot == (int)id || held == (int)id ? pale : dim;
                g.fillDisc(x, y, 8, in ? ui::rgb(70, 70, 76) : ui::rgb(44, 44, 48));
                g.strokeRing(x, y, 8, in ? ui::rgb(110, 110, 116) : ui::rgb(66, 66, 70), 1);
                g.drawLine(x+std::sin(a)*2, y-std::cos(a)*2, x+std::sin(a)*6.5, y-std::cos(a)*6.5, real ? ui::rgb(232, 163, 61) : in ? ui::rgb(246, 243, 232) : ui::rgb(92, 92, 98), 1.8, true);
                g.drawText((id == ID_VOLUME ? "Volume " : "Tone ")+b.text(id, v), x+13, top, DIAL-20, FOOT, 11.5, c, -1);
            }
        }
        if (voltage) {
            const double top = supplyTop(); const bool hasSup = U.supplyNominal > 0; const uint32_t supId = unitSupply(u);
            const double v = U.supply.load(), norm = supplyToNorm(v), a = (-150+300*norm)*pi/180;
            const bool offNom = hasSup && std::abs(v-1.) > .005;
            const auto amber = ui::rgb(232, 163, 61), muted = ui::rgb(92, 92, 98);
            const auto c = !hasSup ? muted : hot == (int)supId || held == (int)supId ? pale : offNom ? amber : dim;
            g.drawText("Supply", 12, top, 46, FOOT, 12, dim, -1);
            const double kx = 70, ky = top+FOOT/2;
            g.fillDisc(kx, ky, 8, hasSup ? ui::rgb(70, 70, 76) : ui::rgb(44, 44, 48));
            g.strokeRing(kx, ky, 8, hasSup ? (offNom ? amber : ui::rgb(110, 110, 116)) : ui::rgb(66, 66, 70), 1);
            g.drawLine(kx+std::sin(a)*2, ky-std::cos(a)*2, kx+std::sin(a)*6.5, ky-std::cos(a)*6.5, !hasSup ? muted : offNom ? amber : ui::rgb(246, 243, 232), 1.8, true);
            g.drawText(hasSup ? b.text(supId, v) : "No power supply", kx+13, top, std::max(60., W()-270), FOOT, 11.5, c, -1);
            if (hasSup) {
                auto pill = [&](int uid, const char* lbl, double target, double px, double pw) {
                    const bool lit = std::abs(v-target) < .005;
                    if (lit) g.fillRoundRect(px, top+4.5, pw, FOOT-9, 4, ui::rgb(70, 70, 76));
                    g.strokeRoundRect(px, top+4.5, pw, FOOT-9, 4, ui::rgb(92, 92, 98), 1);
                    g.drawText(lbl, px, top, pw, FOOT, 11, lit || hot == uid ? pale : dim);
                };
                pill(UI_SUP_200, "200%", 2.0,               W()-50,  42);
                pill(UI_SUP_100, "100%", 1.0,               W()-97,  42);
                pill(UI_SUP_50,  "50%",  0.5,               W()-139, 37);
                pill(UI_SUP_33,  "33%",  pedal::SUPPLY_MIN, W()-181, 37);
            }
        }
        const bool warn = !U.problem.empty() || ((U.changed || U.supplyStarved) && line() < 0);
        g.drawText(note(), 12, H()-FOOT, wordsEnd()-20, FOOT, 12, warn ? ui::rgb(255, 196, 92) : dim, -1);
    }

    double guitarAt(uint32_t id) const { return b.real() ? id == ID_VOLUME ? b.realVolume : b.realTone : *b.find(id); }
    bool idle(int k) const {
        const Unit& U = cur(); const auto& p = U.pedal; const string me = pedal::low(p.controls[k].name);
        for (const auto& q : p.parts) {
            const string only = pedal::low(q.onlyControl); if (only == me) return false; if (pedal::low(q.control) != me) continue; if (only.empty()) return false;
            const int o = p.control(only); if (std::find(q.only.begin(), q.only.end(), box::position(p.controls[o], U.value[o])) != q.only.end()) return false;
        }
        return true;
    }
    vector<string> chosen(const pedal::Menu& m) const {
        const int u = sel(); vector<string> r;
        for (const auto& n : m.switches) if (const int k = b.units[u].pedal.control(n); !idle(k)) r.push_back(b.text(unitSlot(u, k), b.units[u].value[k]));
        return r;
    }
    int line() const { return held >= 0 ? held : hot >= 0 && hot < 900 ? hot : -1; }
    string note() const {
        const int u = sel(); const Unit& U = b.units[u];
        if (!U.problem.empty()) return U.problem;
        if (held < 0) {
            if (hot == UI_ADD) return "Add another pedal or amp to the chain (up to "+std::to_string(UNITS)+").";
            if (hot == UI_SUP_33) return "Set supply voltage to 33% (heavily starved, e.g. 3 V).";
            if (hot == UI_SUP_50) return "Set supply voltage to 50% (dying battery, e.g. 4.5 V).";
            if (hot == UI_SUP_100) return "Reset supply voltage to 100% (nominal).";
            if (hot == UI_SUP_200) return "Set supply voltage to 200% (double headroom, e.g. 18 V).";
            if (hot >= UI_BYP && hot < UI_BYP+b.unitCount) { const int s = hot-UI_BYP; return b.units[s].pedal.name+(b.units[s].off < .5 ? " is on. Click to bypass." : " is bypassed. Click to turn on."); }
            if (hot >= UI_REM && hot < UI_REM+b.unitCount) return "Remove "+b.units[hot-UI_REM].pedal.name+" from the chain.";
            if (hot >= UI_SEL && hot < UI_SEL+b.unitCount) return "Show "+b.units[hot-UI_SEL].pedal.name+".";
            if (hot >= MENUS && hot-MENUS < (int)U.pedal.menus.size()) { string s; const auto& m = U.pedal.menus[hot-MENUS]; for (const auto& t : chosen(m)) s += (s.empty() ? m.name+"  " : ", ")+t; return s+". Click to choose."; }
        }
        const int i = line();
        if (i == (int)ID_TWICE) return b.twice > .5 ? "Double internal rate. Click for normal." : "Click for cleaner highs at more load.";
        if (i == (int)ID_PICKUP) return b.real() ? "Your guitar, measured while you play." : b.line && b.pickup < .5 ? "Choose any pickup to use your own guitar." : b.pickup > .5 ? "Loads the guitar like the real pedal (first slot)." : "Pickup loading is off. Click to choose.";
        if (i == (int)ID_VOLUME || i == (int)ID_TONE) return b.real() ? string("Measured. Turn the ")+(i == (int)ID_VOLUME ? "volume" : "tone")+" on your guitar." : b.pickup < .5 ? "Choose a pickup first." : string(i == (int)ID_VOLUME ? "Volume " : "Tone ")+b.text(i, *b.find(i))+". Keep the real one full up.";
        if (i == (int)ID_GATE) return b.noise > .5 ? "Silences an input below "+b.text(ID_GATE, b.noise)+"." : "The noise gate is off. Click to choose.";
        if (i >= 0) {
            int kind = -1; const int pu = decodeUnit((uint32_t)i, kind);
            if (pu >= 0 && pu < b.unitCount) {
                const Unit& PU = b.units[pu];
                if (kind == 0) return PU.off < .5 ? "On" : "Bypassed";
                if (kind == 3) return PU.stereo > .5 ? "A pedal for each side. Click for mono." : "Plays the left side. Click for stereo.";
                if (kind == 1) return "Input trim "+b.text(i, PU.in)+"  (0 dB: "+std::to_string((int)std::lround(PU.pedal.volts))+" V full scale)";
                if (kind == 2) return "Output trim "+b.text(i, PU.out)+"  (0 dB: "+std::to_string((int)std::lround(PU.pedal.voltsOut))+" V full scale)";
                if (kind == 4) return PU.supplyNominal > 0 ? "Supply voltage "+b.text(i, PU.supply)+"  (drag, wheel, or double-click for 100%)" : "This model has no power supply.";
            }
            if (const auto* c = b.control(i)) return c->name+"  "+b.text(i, *b.find(i));
        }
        if (b.line == live::SWEEPING && b.pickup > .5) return "Silent while your guitar is measured.";
        if (U.changed) return "Pedal file has changed. Click to use it.";
        if (U.supplyStarved) return "Below op-amp headroom — may be silent.";
        if (!voltage && U.supplyNominal > 0 && std::abs(U.supply-1.) > .005) return "Supply: "+b.text(unitSupply(u), U.supply)+", set under Advanced.";
        return !guitar && b.real() ? "Your guitar: volume "+b.text(ID_VOLUME, b.realVolume)+", tone "+b.text(ID_TONE, b.realTone) : !guitar && b.pickup > .5 ? "Pickup: "+b.text(ID_PICKUP, b.pickup)+", set under Advanced." : U.pedal.about;
    }

    int under(double x, double y) const {
        const int u = sel(); const double ch = chainH();
        if (y < BAR) {
            if (b.unitCount == 1 && x >= W()-206 && x < W()-180) return UI_ADD;
            return x < W()-180 ? UI_MENU : x < W()-94 ? (int)unitIn(u) : (int)unitOut(u);
        }
        if (ch > 0 && y < BAR+ch) {
            PillRect pills[UNITS]; double addX = 0, addW = 0; chainLayout(pills, addX, addW);
            if (b.unitCount < UNITS && x >= addX && x <= addX+addW) return UI_ADD;
            for (int i = 0; i < b.unitCount; i++) {
                const auto& pr = pills[i];
                if (x >= pr.x && x <= pr.x+pr.w) {
                    if (x < pr.x+18) return UI_BYP+i;
                    if (x > pr.x+pr.w-18) return UI_REM+i;
                    return UI_SEL+i;
                }
            }
            return -1;
        }
        if (y > H()-FOOT) return x > W()-SIDES-10 ? (int)unitStereo(u) : x > W()-SIDES-NOISE-16 ? (int)ID_GATE : x > wordsEnd()-2 ? (int)ID_TWICE : UI_NOTE;
        if (voltage && y > supplyTop()) {
            if (cur().supplyNominal > 0) {
                if (x >= W()-50 && x <= W()-8) return UI_SUP_200;
                if (x >= W()-97 && x <= W()-55) return UI_SUP_100;
                if (x >= W()-139 && x <= W()-102) return UI_SUP_50;
                if (x >= W()-181 && x <= W()-144) return UI_SUP_33;
            }
            return x >= 56 && x < W()-186 ? (int)unitSupply(u) : -1;
        }
        if (guitar && y > guitarTop()) return x > W()-DIAL-4 ? (int)ID_TONE : x > W()-2*DIAL-4 ? (int)ID_VOLUME : x > LOAD-4 && x < LOAD+LOADW+4 ? (int)ID_PICKUP : -1;
        const auto& p = cur().pedal; const double m = mm(); if (std::hypot(x-X(p.footX), y-Y(p.footY)) < 7*m) return (int)unitOff(u);
        for (size_t k = 0; k < p.menus.size(); k++) if (std::abs(x-X(p.menus[k].x)) < MENUW/2*m && std::abs(y-Y(p.menus[k].y)) < MENUH/2*m) return MENUS+(int)k;
        for (size_t k = 0; k < p.controls.size(); k++) if (const auto& c = p.controls[k]; c.listed) continue; else if (c.dip) { if (std::abs(x-X(c.x)) < DIPW/2*m && std::abs(y-Y(c.y)) < DIPH/2*m) return (int)unitSlot(u, (int)k); } else if (std::hypot(x-X(p.controls[k].x), y-Y(p.controls[k].y)) < (lever(p.controls[k]) ? 6.5 : knobSize()/2)*m) return (int)unitSlot(u, (int)k);
        return -1;
    }
    bool dead(int i) const {
        if ((i == (int)ID_VOLUME || i == (int)ID_TONE) && (b.pickup < .5 || b.real())) return true;
        if (Box::isSupply((uint32_t)i) && cur().supplyNominal <= 0) return true;
        return false;
    }
    double scale() const { int w = 0, h = 0; host->clientSize(w, h); return std::max(.2, std::min(w/W(), h/H())); }
    void one(uint32_t id, double x) { b.touch('b', id); b.touch('v', id, x); b.touch('e', id); }

    vector<ui::MenuItem> pedalListItems(const vector<box::Found>& list, const box::fs::path& activeFile) const {
        struct Group { string name; bool on = false; vector<ui::MenuItem> items; }; std::map<string, Group> groups;
        int n = 1;
        for (const auto& f : list) if (!f.group.empty()) { Group& g = groups[pedal::low(f.group)]; if (g.name.empty()) g.name = f.group; g.on |= !activeFile.empty() && f.file == activeFile; }
        vector<ui::MenuItem> root;
        for (const auto& f : list) {
            ui::MenuItem item{f.problem.empty() ? f.name : f.name+": "+f.problem, n++, !activeFile.empty() && f.file == activeFile, f.problem.empty()};
            if (f.group.empty()) root.push_back(std::move(item)); else groups[pedal::low(f.group)].items.push_back(std::move(item));
        }
        vector<ui::MenuItem> items;
        for (auto& [k, g] : groups) items.push_back({g.name, 0, g.on, true, false, std::move(g.items)});
        for (auto& it : root) items.push_back(std::move(it));
        if (list.empty()) items.push_back({"No pedals in the folder yet", 0, false, false});
        return items;
    }

    void addMenu(double px, double py) {
        const auto list = box::scan(b.dir = box::folder(here));
        auto items = pedalListItems(list, {});
        const int c = host->popupMenu(items, px, py);
        if (!host->attached()) return;
        if (c > 0 && c <= (int)list.size()) b.addSlot(list[c-1].file);
        refresh(true);
    }

    void menu() {
        const int u = sel(); const Unit& U = b.units[u];
        const auto list = box::scan(b.dir = box::folder(here));
        auto items = pedalListItems(list, U.file);
        items.push_back({"", 0, false, true, true});
        if (b.unitCount < UNITS) items.push_back({"Add pedal or amp to chain...", 1010});
        if (b.unitCount > 1) {
            if (u > 0) items.push_back({"Move slot left", 1011});
            if (u+1 < b.unitCount) items.push_back({"Move slot right", 1012});
            items.push_back({"Remove this slot", 1013});
            items.push_back({"", 0, false, true, true});
        }
        items.push_back({"Read this pedal's file again", 1000, false, !U.file.empty()});
        items.push_back({"Open the pedals folder", 1001});
        items.push_back({"Advanced", 0, false, true, false, {
            {"Show the guitar: pickup, volume and tone", 1002, guitarToo, true},
            {"Show supply voltage (33% - 200%)", 1005, voltageToo, true},
            {"Auto-reload when pedal file changes", 1003, autoReload, true},
            {"Multi-core pipeline (2+ slots)", 1004, multiCorePref.load(std::memory_order_relaxed), pipeline::topology().physCount >= 2}
        }});
        const int c = host->popupMenu(items, 8, BAR);
        if (!host->attached()) return;
        if (c == 1000) b.openSlot(u, U.file, true);
        else if (c == 1001) ui::openFolder(b.dir);
        else if (c == 1002) { guitarToo = !guitarToo; remember(); }
        else if (c == 1003) { autoReload = !autoReload; watching = false; remember(); }
        else if (c == 1004) { multiCorePref.store(!multiCorePref.load(std::memory_order_relaxed), std::memory_order_relaxed); remember(); b.reform(); }
        else if (c == 1005) { voltageToo = !voltageToo; remember(); }
        else if (c == 1010) { addMenu(8, BAR); return; }
        else if (c == 1011) b.moveSlot(u, -1);
        else if (c == 1012) b.moveSlot(u, 1);
        else if (c == 1013) b.removeSlot(u);
        else if (c > 0 && c <= (int)list.size()) b.openSlot(u, list[c-1].file, false);
        refresh(true);
    }

    void choose(uint32_t id, int count, const char* none, const char* about) {
        const int now = (int)std::lround(*b.find(id)); vector<ui::MenuItem> items;
        for (int k = 0; k < count; k++) items.push_back({k ? b.text(id, k) : none, k+1, k == now, true});
        items.push_back({"", 0, false, true, true});
        items.push_back({about, 0, false, false});
        const bool front = id == ID_PICKUP;
        const int c = host->popupMenu(items, front ? LOAD : W()-SIDES-14, front ? BAR+chainH()+ROOM : H()-FOOT, !front, true);
        if (!host->attached()) return;
        if (c > 0 && c-1 != now) one(id, c-1);
        refresh(true);
    }

    void pick(const pedal::Menu& m) {
        const int u = sel(); const Unit& U = b.units[u];
        struct Place { uint32_t id; double x; }; vector<Place> places; const string was = U.pedal.text; vector<ui::MenuItem> items;
        for (const auto& n : m.switches) {
            const int k = U.pedal.control(n); const auto& c = U.pedal.controls[k]; const int now = box::position(c, U.value[k]); vector<ui::MenuItem> list;
            for (int i = 0; i < (int)c.positions.size(); i++) { places.push_back({unitSlot(u, k), box::place(c, i)}); list.push_back({c.positions[i], (int)places.size(), i == now, true}); }
            items.push_back({c.name, 0, false, !idle(k), false, std::move(list)});
        }
        const int c = host->popupMenu(items, X(m.x-MENUW/2), Y(m.y-MENUH/2));
        if (!host->attached()) return;
        if (c > 0 && c <= (int)places.size() && b.units[u].pedal.text == was && places[c-1].x != *b.find(places[c-1].id)) one(places[c-1].id, places[c-1].x);
        refresh(true);
    }

    void refresh(bool force = false) {
        const int u = sel(); const Unit& U = b.units[u];
        double now[SLOTS+18];
        for (int k = 0; k < SLOTS; k++) now[k] = U.value[k];
        now[SLOTS] = U.in; now[SLOTS+1] = U.out; now[SLOTS+2] = U.off; now[SLOTS+3] = U.stereo;
        now[SLOTS+4] = b.pickup; now[SLOTS+5] = b.noise; now[SLOTS+6] = b.volume; now[SLOTS+7] = b.tone;
        now[SLOTS+8] = b.line; now[SLOTS+9] = b.serial; now[SLOTS+10] = b.realVolume; now[SLOTS+11] = b.realTone;
        now[SLOTS+12] = b.twice;
        for (int i = 0; i < UNITS; i++) now[SLOTS+13+i] = i < b.unitCount ? b.units[i].off.load() : -1.;
        now[SLOTS+16] = U.supply.load(); now[SLOTS+17] = U.supplyStarved ? 1. : 0.;
        int cw = 0, ch = 0; if (host->attached()) host->clientSize(cw, ch);
        const double s = (host->attached() && cw > 0 && ch > 0 && shownW > 0 && shownH > 0) ? std::max(.2, std::min(cw/shownW, ch/shownH)) : zoom;
        if (guitar != guitarToo || voltage != voltageToo) { guitar = guitarToo; voltage = voltageToo; host->invalidateBack(); force = true; }
        if (force || shownPedal != U.pedal.text || shownUnits != b.unitCount || shownSel != u) { shownUnits = b.unitCount; shownSel = u; load(); force = true; }
        if (host->attached() && (std::abs(W()-shownW) > .5 || std::abs(H()-shownH) > .5)) {
            shownW = W(); shownH = H();
            const uint32_t x = (uint32_t)std::lround(shownW*s), y = (uint32_t)std::lround(shownH*s);
            if (b.gui) { b.gui->resize_hints_changed(b.host); if (b.gui->request_resize(b.host, x, y)) resize(x, y); }
        }
        const string t = note();
        if (force || memcmp(now, drawn, sizeof now) || t != shownNote || U.changed != shownChanged) {
            memcpy(drawn, now, sizeof now); shownNote = t; shownChanged = U.changed;
            if (host->attached()) host->invalidate();
        }
    }
    void load() {
        const Unit& U = cur();
        shownPedal = U.pedal.text; face.reset(); host->invalidateBack();
        if (U.pedal.face.empty() || U.file.empty() || U.pedal.face.find_first_of("/\\:") != string::npos) return;
        try { face = host->loadImage(pedal::read(U.file.parent_path()/box::fs::path(std::u8string(U.pedal.face.begin(), U.pedal.face.end())))); } catch (...) {}
    }

    void watchFile() {
        const int u = sel(); const Unit& U = b.units[u];
        if (!autoReload || U.file.empty()) { watching = false; return; }
        const uint64_t now = nowMs(); if (now < nextWatchMs) return; nextWatchMs = now+500;
        std::error_code e; const auto t = box::fs::last_write_time(U.file, e); if (e) return;
        if (!watching || watchedFile != U.file) { watchedFile = U.file; watchedTime = t; watching = true; return; }
        if (t != watchedTime) { watchedTime = t; b.openSlot(u, U.file, true); refresh(true); }
    }

    void onTimer() override {
        watchFile();
        const int u = sel();
        if (b.units[u].supplyNominal > 0 && b.formOf(u, b.unitCount >= 2) != b.units[u].built) {
            const uint64_t now = nowMs();
            if (now >= nextSupplyMs) { nextSupplyMs = now+140; b.reform(); }
        }
        refresh();
    }
    void onMouseDown(double x, double y, bool dblClick) override {
        const int i = under(x, y);
        if (i == UI_MENU) { menu(); return; }
        if (i == UI_ADD) { addMenu(std::min(x, W()-180), b.unitCount > 1 ? BAR+CHAIN : BAR); return; }
        if (i == UI_NOTE) { const int u = sel(); if (b.units[u].changed && !b.units[u].file.empty()) { b.openSlot(u, b.units[u].file, true); refresh(true); } return; }
        if (i == UI_SUP_33 || i == UI_SUP_50 || i == UI_SUP_100 || i == UI_SUP_200) {
            const int u = sel();
            if (b.units[u].supplyNominal > 0) one(unitSupply(u), i == UI_SUP_33 ? pedal::SUPPLY_MIN : i == UI_SUP_50 ? 0.5 : i == UI_SUP_100 ? 1.0 : 2.0);
            refresh(true); return;
        }
        if (i >= UI_SEL && i < UI_SEL+b.unitCount) { b.selected = i-UI_SEL; refresh(true); return; }
        if (i >= UI_BYP && i < UI_BYP+b.unitCount) { const int u = i-UI_BYP; one(unitOff(u), b.units[u].off < .5); refresh(true); return; }
        if (i >= UI_REM && i < UI_REM+b.unitCount) { b.removeSlot(i-UI_REM); refresh(true); return; }
        if (i >= MENUS && i < UI_SEL) { pick(pedal::Menu(cur().pedal.menus[i-MENUS])); return; }
        if (i < 0 || dead(i)) return;
        int kind = -1; const int pu = decodeUnit((uint32_t)i, kind);
        const pedal::Control* c = b.control(i);
        if (pu >= 0 && kind == 0) { held = i; host->setCapture(true); one((uint32_t)i, b.units[pu].off < .5); }
        else if ((pu >= 0 && kind == 3) || i == (int)ID_TWICE) one((uint32_t)i, *b.find((uint32_t)i) < .5);
        else if (i == (int)ID_PICKUP) { choose(ID_PICKUP, box::PICKUPS, "Off: the pedal does not load the guitar", "For the first pedal after the guitar, with the real volume and tone full up"); return; }
        else if (i == (int)ID_GATE) { choose(ID_GATE, GATES, "Off", "The input falls silent below this peak level, measured before the In trim"); return; }
        else if (c && c->isSwitch()) { const int n = (int)c->positions.size(); one((uint32_t)i, box::place(*c, (box::position(*c, *b.find((uint32_t)i))+1)%n)); }
        else if (dblClick) one((uint32_t)i, b.startOf((uint32_t)i));
        else { held = i; lastY = y; const double curV = b.find((uint32_t)i)->load(); grip = Box::isSupply((uint32_t)i) ? supplyToNorm(curV) : curV; host->setCapture(true); b.touch('b', (uint32_t)i); }
        refresh(true);
    }
    void onMouseMove(double x, double y, bool shift) override {
        int hk = -1; const bool heldOff = held >= 0 && decodeUnit((uint32_t)held, hk) >= 0 && hk == 0;
        if (held >= 0 && !heldOff) {
            if (Box::isSupply((uint32_t)held)) {
                grip = std::clamp(grip+(lastY-y)/(shift ? 1600 : 220), 0., 1.); lastY = y;
                b.touch('v', (uint32_t)held, normToSupply(grip));
            } else {
                const bool db = Box::isDb((uint32_t)held); const double range = db ? 2*TRIM : 1;
                grip = std::clamp(grip+(lastY-y)*range/(shift ? 1600 : db ? 500 : 220), db ? -TRIM : 0., db ? TRIM : 1.); lastY = y; b.touch('v', (uint32_t)held, grip);
            }
        } else if (held < 0) hot = under(x, y);
        refresh(held < 0 && note() != shownNote);
    }
    void onMouseUp() override {
        if (held >= 0) {
            int hk = -1; const bool heldOff = decodeUnit((uint32_t)held, hk) >= 0 && hk == 0;
            if (!heldOff) b.touch('e', (uint32_t)held);
            held = -1; host->setCapture(false); refresh(true);
        }
    }
    void onMouseLeave() override { if (held < 0) { hot = -1; refresh(true); } }
    void onCaptureLost() override {
        if (held >= 0) {
            int hk = -1; const bool heldOff = decodeUnit((uint32_t)held, hk) >= 0 && hk == 0;
            if (!heldOff) b.touch('e', (uint32_t)held);
            held = -1; refresh(true);
        }
    }
    void onWheel(double x, double y, double turn, bool shift) override {
        const int i = under(x, y);
        if (i < 0 || i >= 900 || i == (int)ID_TWICE || i == (int)ID_PICKUP || i == (int)ID_GATE || dead(i) || held >= 0) return;
        int kind = -1; if (decodeUnit((uint32_t)i, kind) >= 0 && (kind == 0 || kind == 3)) return;
        const pedal::Control* c = b.control((uint32_t)i); const double v = *b.find((uint32_t)i);
        if (c && c->isSwitch()) one((uint32_t)i, box::place(*c, std::clamp(box::position(*c, v)-((turn > 0) == c->dip ? -1 : 1), 0, (int)c->positions.size()-1)));
        else if (Box::isSupply((uint32_t)i)) one((uint32_t)i, std::clamp(v+turn*(shift ? .01 : .05), pedal::SUPPLY_MIN, pedal::SUPPLY_MAX));
        else one((uint32_t)i, Box::isDb((uint32_t)i) ? std::clamp(v+turn*.5, -TRIM, TRIM) : std::clamp(v+turn*(shift ? .005 : .03), 0., 1.));
        refresh();
    }

public:
    double zoom;
    explicit View(Box& box, const ui::HostCallbacks& cb) : b(box), host(ui::createHost(*this, cb)), zoom(host->defaultScale()) { recall(); guitar = guitarToo; voltage = voltageToo; load(); }
    ~View() override { host->detach(); face.reset(); host.reset(); }
    void size(uint32_t& w, uint32_t& h) const { w = (uint32_t)std::lround(W()*zoom); h = (uint32_t)std::lround(H()*zoom); }
    void fit(uint32_t& w, uint32_t& h) const { const double s = std::clamp(std::min(w/W(), h/H()), .5, 4.); w = (uint32_t)std::lround(W()*s); h = (uint32_t)std::lround(H()*s); }
    void resize(uint32_t w, uint32_t h) { shownW = W(); shownH = H(); zoom = h/shownH; host->resize(w, h); }
    bool attach(void* parent) { shownW = W(); shownH = H(); uint32_t w, h; size(w, h); return host->attach(parent, w, h); }
    void visible(bool y) { host->setVisible(y); }
    void onFd(int fd, uint32_t flags) { host->onFd(fd, flags); }
    void onHostTimer(uint32_t id) { host->onHostTimer(id); }
};

static ui::HostCallbacks hostCallbacks(Box& b) {
    ui::HostCallbacks cb; cb.host = b.host;
    if (b.posixFd) {
        cb.registerFd = [](const void* h, int fd, uint32_t f) { const auto* ch = (const clap_host*)h; const auto* e = (const clap_host_posix_fd_support*)ch->get_extension(ch, "clap.posix-fd-support"); return e && e->register_fd(ch, fd, f); };
        cb.unregisterFd = [](const void* h, int fd) { const auto* ch = (const clap_host*)h; const auto* e = (const clap_host_posix_fd_support*)ch->get_extension(ch, "clap.posix-fd-support"); return e && e->unregister_fd(ch, fd); };
    }
    if (b.timer) {
        cb.registerTimer = [](const void* h, uint32_t ms, uint32_t* id) { const auto* ch = (const clap_host*)h; const auto* e = (const clap_host_timer_support*)ch->get_extension(ch, "clap.timer-support"); return e && e->register_timer(ch, ms, id); };
        cb.unregisterTimer = [](const void* h, uint32_t id) { const auto* ch = (const clap_host*)h; const auto* e = (const clap_host_timer_support*)ch->get_extension(ch, "clap.timer-support"); return e && e->unregister_timer(ch, id); };
    }
    return cb;
}

static const clap_plugin_gui GUI = {
    [](const clap_plugin*, const char* api, bool floating) { return string(api) == ui::guiApi() && !floating; },
    [](const clap_plugin*, const char** api, bool* floating) { *api = ui::guiApi(); *floating = false; return true; },
    [](const clap_plugin* p, const char* api, bool floating) { if (string(api) != ui::guiApi() || floating) return false; Box& b = self(p); delete b.view; b.view = new View(b, hostCallbacks(b)); return true; },
    [](const clap_plugin* p) { delete self(p).view; self(p).view = nullptr; },
    [](const clap_plugin* p, double s) {
#ifdef __APPLE__
        (void)p; (void)s; return false;
#else
        if (!self(p).view || s <= 0) return false; self(p).view->zoom = s; return true;
#endif
    },
    [](const clap_plugin* p, uint32_t* w, uint32_t* h) { if (!self(p).view) return false; self(p).view->size(*w, *h); return true; },
    [](const clap_plugin*) { return true; },
    [](const clap_plugin* p, clap_gui_resize_hints* o) { if (!self(p).view) return false; uint32_t w, h; self(p).view->size(w, h); *o = {true, true, true, w, h}; return true; },
    [](const clap_plugin* p, uint32_t* w, uint32_t* h) { if (!self(p).view) return false; self(p).view->fit(*w, *h); return true; },
    [](const clap_plugin* p, uint32_t w, uint32_t h) { if (!self(p).view) return false; self(p).view->resize(w, h); return true; },
    [](const clap_plugin* p, const clap_window* w) { return self(p).view && self(p).view->attach(w->handle); },
    [](const clap_plugin*, const clap_window*) { return false; }, [](const clap_plugin*, const char*) {},
    [](const clap_plugin* p) { if (!self(p).view) return false; self(p).view->visible(true); return true; }, [](const clap_plugin* p) { if (!self(p).view) return false; self(p).view->visible(false); return true; }};
