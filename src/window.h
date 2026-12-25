// The window: the pedal's own face with knobs that turn, a toggle, a lamp and a footswitch, all drawn here. Included by plugin.cpp.
#pragma once
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <objidl.h>
#include <shellapi.h>
namespace Gdiplus { using std::min; using std::max; }
#include <gdiplus.h>
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")

namespace gp = Gdiplus;
static std::wstring wide(const string& s) { const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0); std::wstring w(n, 0); MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n); return w; }
static HINSTANCE module() { HMODULE m = nullptr; GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)&module, &m); return m; }

// What the user has chosen under Advanced in the menu. It holds for every project, so it is in a file of the user's own and not in the project.
static bool guitarToo = false;                                             // show the pickup, volume and tone of the guitar
static box::fs::path choices() { wchar_t d[MAX_PATH]; const DWORD n = GetEnvironmentVariableW(L"APPDATA", d, MAX_PATH); return n && n < MAX_PATH ? box::fs::path(d)/L"Pedal Box"/L"settings.txt" : box::fs::path(); }
static void recall() { try { guitarToo = ("\n"+pedal::read(choices())).find("\nguitar 1") != string::npos; } catch (...) {} }
static void remember() { try { const auto f = choices(); if (f.empty()) return; box::fs::create_directories(f.parent_path()); std::ofstream(f, std::ios::binary) << "guitar " << (guitarToo ? 1 : 0) << "\n"; } catch (...) {} }

class View {
    static constexpr double BAR = 34, FOOT = 26, ROOM = 640, PAD = 14, SIDES = 50, NOISE = 52, FAST = 28, SKIRT = 3.35;   // sizes at 100 %: top bar, bottom line and the guitar's line, height for the pedal, margins, the Mono/Stereo button, the gate button, the 2x button; the enclosure shows this many mm around the face
    static constexpr double LOAD = 58, LOADW = 100, DIAL = 110;            // the guitar's line: where the pickup button starts, how wide it is, and the room for the volume and for the tone at the right end
    Box& b; HWND hwnd = nullptr; ULONG_PTR token = 0; std::unique_ptr<gp::Bitmap> face, back; double backScale = 0, drawn[SLOTS+13] = {}; string shownPedal, shownNote; bool shownChanged = false, guitar = false;   // guitar: this window has the guitar's line
    int hot = -1, held = -1; int lastY = 0; double grip = 0;               // parameter number under the mouse, and the one being turned

    double W() const { return std::max(410., (b.pedal.faceW+2*SKIRT)*mm()+2*PAD); }
    double H() const { return BAR+ROOM+FOOT*(1+guitar); }
    double mm() const { return (ROOM-2*PAD)/(b.pedal.faceH+2*SKIRT); }     // dots per millimetre at 100 %
    double X(double x) const { return W()/2+x*mm(); } double Y(double y) const { return BAR+ROOM/2-y*mm(); }
    double wordsEnd() const { return W()-SIDES-NOISE-FAST-20; }             // of the bottom line, where its buttons start
    double knobSize() const { double d = 30; const auto& c = b.pedal.controls; for (size_t i = 0; i < c.size(); i++) for (size_t j = 0; j < i; j++) if (!c[i].dip || !c[j].dip) d = std::min(d, std::hypot(c[i].x-c[j].x, c[i].y-c[j].y)); return std::clamp(.74*d, 9., 19.); }
    static bool lever(const pedal::Control& c) { return c.isSwitch() && c.positions.size() <= 3; }

    static constexpr double DIPW = 2.54, DIPH = 9.6;                       // one lever's share of a DIP switch, in mm; neighbours make a block

    static gp::Color rgb(int r, int g, int b, int a = 255) { return gp::Color((BYTE)a, (BYTE)r, (BYTE)g, (BYTE)b); }
    static void round(gp::GraphicsPath& p, double x, double y, double w, double h, double r) { const float X = (float)x, Y = (float)y, W = (float)w, H = (float)h, D = (float)(2*r); p.AddArc(X, Y, D, D, 180, 90); p.AddArc(X+W-D, Y, D, D, 270, 90); p.AddArc(X+W-D, Y+H-D, D, D, 0, 90); p.AddArc(X, Y+H-D, D, D, 90, 90); p.CloseFigure(); }
    static void disc(gp::Graphics& g, double x, double y, double r, gp::Color c) { gp::SolidBrush q(c); g.FillEllipse(&q, float(x-r), float(y-r), float(2*r), float(2*r)); }
    static void ring(gp::Graphics& g, double x, double y, double r, gp::Color c, double w) { gp::Pen q(c, (float)w); g.DrawEllipse(&q, float(x-r), float(y-r), float(2*r), float(2*r)); }
    static void lit(gp::Graphics& g, double x, double y, double r, gp::Color middle, gp::Color edge, double up = .45) {   // a disc with light from above left
        gp::GraphicsPath p; p.AddEllipse(float(x-r), float(y-r), float(2*r), float(2*r)); gp::PathGradientBrush q(&p); q.SetCenterPoint(gp::PointF(float(x-up*r*.7), float(y-up*r))); q.SetCenterColor(middle); int n = 1; q.SetSurroundColors(&edge, &n); g.FillPath(&q, &p);
    }
    static void shadow(gp::Graphics& g, double x, double y, double r) { for (int k = 0; k < 6; k++) disc(g, x, y, r*(1.02+.035*k), rgb(0, 0, 0, 26)); }
    static void write(gp::Graphics& g, const string& s, double x, double y, double w, double h, double size, gp::Color c, int align = 0, bool bold = false) {
        gp::FontFamily f(L"Segoe UI"); gp::Font font(&f, (float)size, bold ? gp::FontStyleBold : gp::FontStyleRegular, gp::UnitPixel); gp::SolidBrush q(c); gp::StringFormat t(gp::StringFormatFlagsNoWrap); t.SetAlignment(align < 0 ? gp::StringAlignmentNear : align ? gp::StringAlignmentFar : gp::StringAlignmentCenter); t.SetLineAlignment(gp::StringAlignmentCenter); t.SetTrimming(gp::StringTrimmingEllipsisCharacter);
        const std::wstring u = wide(s);
        if (!align) { gp::RectF r; g.MeasureString(u.c_str(), (int)u.size(), &font, gp::PointF(0, 0), &r); if (r.Width > w) { write(g, s, x, y, w, h, size*std::min(.97, w/r.Width), c, 0, bold); return; } }   // a long name gets smaller letters
        g.DrawString(u.c_str(), (int)u.size(), &font, gp::RectF((float)x, (float)y, (float)w, (float)h), &t, &q);
    }

    // The parts that never move, kept as one picture until the pedal or the size changes.
    void paintBack(double s) {
        back = std::make_unique<gp::Bitmap>((int)std::lround(W()*s), (int)std::lround(H()*s), PixelFormat32bppPARGB); gp::Graphics g(back.get()); g.SetSmoothingMode(gp::SmoothingModeAntiAlias); g.SetInterpolationMode(gp::InterpolationModeHighQualityBicubic); g.SetPixelOffsetMode(gp::PixelOffsetModeHighQuality); g.SetTextRenderingHint(gp::TextRenderingHintAntiAlias);
        g.Clear(rgb(38, 38, 41)); g.ScaleTransform((float)s, (float)s); const auto& p = b.pedal; const double m = mm(), fw = p.faceW*m, fh = p.faceH*m, fx = X(-p.faceW/2), fy = Y(p.faceH/2), k = SKIRT*m;
        for (int i = 6; i > 0; i--) { gp::GraphicsPath q; round(q, fx-k-i, fy-k-i+3, fw+2*k+2*i, fh+2*k+2*i, 5*m+i); gp::SolidBrush c(rgb(0, 0, 0, 22)); g.FillPath(&c, &q); }
        { gp::GraphicsPath q; round(q, fx-k, fy-k, fw+2*k, fh+2*k, 5*m); gp::LinearGradientBrush c(gp::PointF(0, float(fy-k)), gp::PointF(0, float(fy+fh+k)), rgb(196, 197, 200), rgb(128, 129, 133)); g.FillPath(&c, &q); }
        gp::GraphicsPath plate; round(plate, fx, fy, fw, fh, 2*m);
        if (face) {                                                        // through a brush, for smooth corners
            gp::Bitmap t((INT)back->GetWidth(), (INT)back->GetHeight(), PixelFormat32bppPARGB); { gp::Graphics q(&t); q.SetInterpolationMode(gp::InterpolationModeHighQualityBicubic); q.SetPixelOffsetMode(gp::PixelOffsetModeHighQuality); q.ScaleTransform((float)s, (float)s); q.DrawImage(face.get(), gp::RectF(float(fx-1), float(fy-1), float(fw+2), float(fh+2))); }
            gp::TextureBrush q(&t); gp::Matrix big((float)s, 0, 0, (float)s, 0, 0); plate.Transform(&big); g.ResetTransform(); g.FillPath(&q, &plate); g.ScaleTransform((float)s, (float)s);
        }
        else {                                                             // no picture: a plain face with the names written on it
            unsigned h = 7; for (char c : p.name) h = h*31+(unsigned char)c; const double hue = h%360/60., f = 1-std::abs(std::fmod(hue, 2)-1); const int i = (int)hue; const double r = i == 0 || i == 5 ? 1 : i == 1 || i == 4 ? f : 0, q = i == 1 || i == 2 ? 1 : i == 0 || i == 3 ? f : 0, v = i == 3 || i == 4 ? 1 : i == 2 || i == 5 ? f : 0;
            gp::LinearGradientBrush c(gp::PointF(0, (float)fy), gp::PointF(0, float(fy+fh)), rgb(int(50+80*r), int(50+80*q), int(54+80*v)), rgb(int(30+45*r), int(30+45*q), int(34+45*v))); g.FillPath(&c, &plate);
            const double d = knobSize(); for (const auto& c : p.controls) if (c.dip) { const auto t = g.Save(); g.TranslateTransform((float)X(c.x), (float)Y(c.y-DIPH/2-8)); g.RotateTransform(-90); write(g, c.name, -7.5*m, -1.3*m, 15*m, 2.6*m, 1.9*m, rgb(240, 236, 224)); g.Restore(t); } else write(g, c.name, X(c.x)-60, Y(c.y+(lever(c) ? 5 : d/2)+3.6)-9, 120, 18, 2.9*m, rgb(240, 236, 224), 0, true);
            write(g, p.name, fx+4, Y(-22)-24, fw-8, 48, std::min(7*m, 1.7*fw/std::max<size_t>(p.name.size(), 1)), rgb(240, 236, 224), 0, true);
        }
        // footswitch: nut and washer
        const double x = X(p.footX), y = Y(p.footY); shadow(g, x, y+2, 6.6*m); lit(g, x, y, 6.8*m, rgb(236, 236, 238), rgb(120, 121, 125)); ring(g, x, y, 6.8*m, rgb(70, 70, 74, 160), 1);
        for (const auto& c : p.controls) if (c.dip) {
            const double x = X(c.x), y = Y(c.y); gp::SolidBrush body(rgb(28, 74, 148)), slot(rgb(14, 22, 38)); g.FillRectangle(&body, float(x-DIPW/2*m-.3), float(y-DIPH/2*m), float(DIPW*m+.6), float(DIPH*m)); g.FillRectangle(&slot, float(x-.8*m), float(y-2.7*m), float(1.6*m), float(5.4*m));
        } else if (lever(c)) { lit(g, X(c.x), Y(c.y), 4.3*m, rgb(228, 228, 230), rgb(118, 119, 123)); ring(g, X(c.x), Y(c.y), 4.3*m, rgb(60, 60, 64, 170), 1); lit(g, X(c.x), Y(c.y), 3.1*m, rgb(120, 120, 124), rgb(50, 50, 54)); }
        backScale = s;
    }

    void paint(gp::Graphics& g, double s) {
        if (!back || backScale != s) paintBack(s);
        g.DrawImage(back.get(), 0, 0, (int)back->GetWidth(), (int)back->GetHeight()); g.SetSmoothingMode(gp::SmoothingModeAntiAlias); g.SetPixelOffsetMode(gp::PixelOffsetModeHighQuality); g.SetTextRenderingHint(gp::TextRenderingHintAntiAlias); g.ScaleTransform((float)s, (float)s);
        const auto& p = b.pedal; const double m = mm(), d = knobSize(), pi = 3.14159265358979; const bool on = b.off < .5;
        if (b.engine || b.active) for (size_t k = 0; k < p.controls.size(); k++) {
            const auto& c = p.controls[k]; const double x = X(c.x), y = Y(c.y), v = b.value[k];
            if (c.dip) {                                                   // up is on
                const double top = y+(box::position(c, v) ? -2.5 : .1)*m; gp::LinearGradientBrush q(gp::PointF(0, float(top-1)), gp::PointF(0, float(top+2.4*m+1)), rgb(255, 255, 255), rgb(186, 188, 194)); g.FillRectangle(&q, float(x-.65*m), (float)top, float(1.3*m), float(2.4*m)); continue;
            }
            if (lever(c)) {                                                // first position up, last one down
                const double t = c.positions.size() < 2 ? 0 : 1-2.*box::position(c, v)/(c.positions.size()-1), ly = y-4.3*m*t; gp::Pen q(rgb(0, 0, 0, 70), float(3.2*m)); q.SetLineCap(gp::LineCapRound, gp::LineCapRound, gp::DashCapFlat); g.DrawLine(&q, float(x+1.5), float(y+2), float(x+1.5), float(ly+3));
                gp::Pen w(rgb(176, 177, 181), float(2.5*m)); w.SetLineCap(gp::LineCapRound, gp::LineCapRound, gp::DashCapFlat); g.DrawLine(&w, (float)x, (float)y, (float)x, (float)ly); lit(g, x, ly, 1.75*m, rgb(255, 255, 255), rgb(150, 151, 156)); continue;
            }
            const double r = d/2*m, at = c.isSwitch() ? box::place(c, box::position(c, v)) : v, a = (-150+300*at)*pi/180, sx = std::sin(a), sy = -std::cos(a);
            shadow(g, x+1, y+3, r); disc(g, x, y, r, rgb(18, 18, 19));
            for (int i = 0; i < 24; i++) { const double q = a+i*pi/12; gp::Pen w(rgb(62, 62, 66), float(.35*m)); g.DrawLine(&w, float(x+std::sin(q)*r*.86), float(y-std::cos(q)*r*.86), float(x+std::sin(q)*r*.98), float(y-std::cos(q)*r*.98)); }
            lit(g, x, y, r*.84, rgb(84, 84, 89), rgb(24, 24, 26)); ring(g, x, y, r*.84, rgb(110, 110, 116, 120), .8);
            gp::Pen w(rgb(246, 243, 232), float(std::max(.09*r, 1.6))); w.SetLineCap(gp::LineCapRound, gp::LineCapRound, gp::DashCapFlat); g.DrawLine(&w, float(x+sx*r*.34), float(y+sy*r*.34), float(x+sx*r*.92), float(y+sy*r*.92));
        }
        if (p.led) {
            const double x = X(p.ledX), y = Y(p.ledY); if (on) for (int i = 7; i > 0; i--) disc(g, x, y, (1.6+.75*i)*m, rgb(255, 40, 30, 16));
            lit(g, x, y, 2.6*m, rgb(210, 210, 214), rgb(80, 80, 84)); if (on) lit(g, x, y, 1.75*m, rgb(255, 210, 190), rgb(240, 24, 18)); else lit(g, x, y, 1.75*m, rgb(120, 60, 56), rgb(58, 14, 14));
        }
        { const double x = X(p.footX), y = Y(p.footY), r = (held == (int)ID_OFF ? 4.1 : 4.4)*m; shadow(g, x, y+1.5, r); lit(g, x, y, r, rgb(255, 255, 255), rgb(134, 135, 140), held == (int)ID_OFF ? .15 : .5); ring(g, x, y, r, rgb(90, 90, 94, 150), .8); }
        // bar and bottom line
        gp::SolidBrush bar(rgb(24, 24, 26)); g.FillRectangle(&bar, 0.f, 0.f, (float)W(), (float)BAR); g.FillRectangle(&bar, 0.f, float(BAR+ROOM), (float)W(), float(H()-BAR-ROOM));
        const auto pale = rgb(236, 236, 238), dim = rgb(160, 160, 166); write(g, "\xE2\x96\xBE", 10, 0, 18, BAR, 14, dim, -1); write(g, p.name.empty() || !b.engine ? "Choose a pedal" : p.name, 28, 0, W()-204, BAR, 14, hot == 900 ? rgb(255, 255, 255) : pale, -1, true);
        write(g, "In "+b.text(ID_IN, b.in), W()-176, 0, 80, BAR, 11.5, hot == (int)ID_IN ? pale : dim, 1); write(g, "Out "+b.text(ID_OUT, b.out), W()-92, 0, 80, BAR, 11.5, hot == (int)ID_OUT ? pale : dim, 1);
        auto button = [&](uint32_t id, const string& s, double x, double y, double wide) { const bool lit = *b.find(id) > .5; gp::GraphicsPath q; round(q, x, y+4.5, wide, FOOT-9, 4); if (lit) { gp::SolidBrush c(rgb(70, 70, 76)); g.FillPath(&c, &q); } gp::Pen w(rgb(92, 92, 98), 1); g.DrawPath(&w, &q); write(g, s, x, y, wide, FOOT, 11.5, lit || hot == (int)id ? pale : dim); };
        button(ID_STEREO, b.text(ID_STEREO, b.stereo), W()-SIDES-8, H()-FOOT, SIDES); button(ID_GATE, b.noise > .5 ? "Gate "+std::to_string(gateLevel(gateAt(b.noise))) : "Gate", W()-SIDES-NOISE-14, H()-FOOT, NOISE); button(ID_TWICE, "2x", wordsEnd(), H()-FOOT, FAST);
        if (guitar) {
            const double top = BAR+ROOM; const bool in = b.pickup > .5, real = b.real(); write(g, "Guitar", 12, top, 44, FOOT, 12, dim, -1); button(ID_PICKUP, real ? "Measured" : in ? b.text(ID_PICKUP, b.pickup) : "Pickup", LOAD, top, LOADW);
            for (const uint32_t id : {ID_VOLUME, ID_TONE}) {               // a small knob with its name and place; without a pickup they do nothing and stay dark; orange: they follow the real ones
                const double x = W()-(id == ID_VOLUME ? 2 : 1)*DIAL+6, y = top+FOOT/2, v = guitarAt(id), a = (-150+300*v)*pi/180; const auto c = real ? rgb(232, 163, 61) : !in ? rgb(92, 92, 98) : hot == (int)id || held == (int)id ? pale : dim;
                disc(g, x, y, 8, in ? rgb(70, 70, 76) : rgb(44, 44, 48)); ring(g, x, y, 8, in ? rgb(110, 110, 116) : rgb(66, 66, 70), 1); gp::Pen w(real ? rgb(232, 163, 61) : in ? rgb(246, 243, 232) : rgb(92, 92, 98), 1.8f); w.SetLineCap(gp::LineCapRound, gp::LineCapRound, gp::DashCapFlat); g.DrawLine(&w, float(x+std::sin(a)*2), float(y-std::cos(a)*2), float(x+std::sin(a)*6.5), float(y-std::cos(a)*6.5));
                write(g, (id == ID_VOLUME ? "Volume " : "Tone ")+b.text(id, v), x+13, top, DIAL-20, FOOT, 11.5, c, -1);
            }
        }
        write(g, note(), 12, H()-FOOT, wordsEnd()-20, FOOT, 12, !b.problem.empty() || (b.changed && line() < 0) ? rgb(255, 196, 92) : dim, -1);
    }
    double guitarAt(uint32_t id) const { return b.real() ? id == ID_VOLUME ? b.realVolume : b.realTone : *b.find(id); }   // where the guitar's volume or tone is
    int line() const { return held >= 0 ? held : hot >= 0 && hot < 900 ? hot : -1; }
    string note() const {                                                  // the bottom line
        if (!b.problem.empty()) return b.problem;
        const int i = line(); if (i == (int)ID_OFF) return b.off < .5 ? "On" : "Bypassed"; if (i == (int)ID_STEREO) return b.stereo > .5 ? "A pedal for each side. Click for mono." : "Plays the left side. Click for stereo.";
        if (i == (int)ID_TWICE) return b.twice > .5 ? "Double internal rate. Click for normal." : "Click for cleaner highs at more load.";
        if (i == (int)ID_PICKUP) return b.real() ? "Your guitar, measured while you play." : b.line && b.pickup < .5 ? "Choose any pickup to use your own guitar." : b.pickup > .5 ? "Loads the guitar like the real pedal." : "Pickup loading is off. Click to choose.";
        if (i == (int)ID_VOLUME || i == (int)ID_TONE) return b.real() ? string("Measured. Turn the ")+(i == (int)ID_VOLUME ? "volume" : "tone")+" on your guitar." : b.pickup < .5 ? "Choose a pickup first." : string(i == (int)ID_VOLUME ? "Volume " : "Tone ")+b.text(i, *b.find(i))+". Keep the real one full up.";
        if (i == (int)ID_GATE) return b.noise > .5 ? "Silences an input below "+b.text(ID_GATE, b.noise)+"." : "The noise gate is off. Click to choose.";
        if (i == (int)ID_IN) return "Input trim "+b.text(ID_IN, b.in)+"  (0 dB: "+std::to_string((int)std::lround(b.pedal.volts))+" V full scale)"; if (i == (int)ID_OUT) return "Output trim "+b.text(ID_OUT, b.out)+"  (0 dB: "+std::to_string((int)std::lround(b.pedal.voltsOut))+" V full scale)";
        if (i >= 0) if (const auto* c = b.control(i)) return c->name+"  "+b.text(i, *b.find(i));
        if (b.line == live::SWEEPING && b.pickup > .5) return "Silent while your guitar is measured.";
        return b.changed ? "Pedal file has changed. Click to use it." : !guitar && b.real() ? "Your guitar: volume "+b.text(ID_VOLUME, b.realVolume)+", tone "+b.text(ID_TONE, b.realTone) : !guitar && b.pickup > .5 ? "Pickup: "+b.text(ID_PICKUP, b.pickup)+", set under Advanced." : b.pedal.about;
    }

    int under(double x, double y) const {                                  // parameter number, 900 for the name, 901 for the bottom line, else -1
        if (y < BAR) return x < W()-180 ? 900 : x < W()-94 ? (int)ID_IN : (int)ID_OUT; if (y > H()-FOOT) return x > W()-SIDES-10 ? (int)ID_STEREO : x > W()-SIDES-NOISE-16 ? (int)ID_GATE : x > wordsEnd()-2 ? (int)ID_TWICE : 901;
        if (y > BAR+ROOM) return x > W()-DIAL-4 ? (int)ID_TONE : x > W()-2*DIAL-4 ? (int)ID_VOLUME : x > LOAD-4 && x < LOAD+LOADW+4 ? (int)ID_PICKUP : -1;
        const auto& p = b.pedal; const double m = mm(); if (std::hypot(x-X(p.footX), y-Y(p.footY)) < 7*m) return ID_OFF;
        for (size_t k = 0; k < p.controls.size(); k++) if (const auto& c = p.controls[k]; c.dip) { if (std::abs(x-X(c.x)) < DIPW/2*m && std::abs(y-Y(c.y)) < DIPH/2*m) return int(ID_SLOT+k); } else if (std::hypot(x-X(p.controls[k].x), y-Y(p.controls[k].y)) < (lever(p.controls[k]) ? 6.5 : knobSize()/2)*m) return int(ID_SLOT+k);
        return -1;
    }
    bool dead(int i) const { return (i == (int)ID_VOLUME || i == (int)ID_TONE) && (b.pickup < .5 || b.real()); }   // the guitar's knobs, while there is no guitar or a real one turns them
    double scale() const { RECT r; GetClientRect(hwnd, &r); return std::max(.2, std::min(r.right/W(), r.bottom/H())); }
    void one(uint32_t id, double x) { b.touch('b', id); b.touch('v', id, x); b.touch('e', id); }

    void menu() {
        const auto list = box::scan(b.dir = box::folder(here)); HMENU m = CreatePopupMenu(); UINT n = 1;
        struct Group { string name; HMENU menu = nullptr; bool on = false; }; std::map<string, Group> groups;   // a sub-menu for each category, then the pedals outside them
        auto label = [](string s) { for (size_t at = 0; (at = s.find('&', at)) != string::npos; at += 2) s.insert(at, 1, '&'); return wide(s); };
        for (const auto& f : list) if (!f.group.empty()) { Group& g = groups[pedal::low(f.group)]; if (!g.menu) { g.name = f.group; g.menu = CreatePopupMenu(); } g.on |= f.file == b.file; }
        for (const auto& [k, g] : groups) AppendMenuW(m, MF_POPUP|(g.on ? MF_CHECKED : 0), (UINT_PTR)g.menu, label(g.name).c_str());
        for (const auto& f : list) AppendMenuW(f.group.empty() ? m : groups[pedal::low(f.group)].menu, MF_STRING|(f.problem.empty() ? 0 : MF_GRAYED)|(f.file == b.file ? MF_CHECKED : 0), n++, label(f.problem.empty() ? f.name : f.name+": "+f.problem).c_str());
        if (list.empty()) AppendMenuW(m, MF_STRING|MF_GRAYED, 0, L"No pedals in the folder yet");
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr); AppendMenuW(m, MF_STRING|(b.file.empty() ? MF_GRAYED : 0), 1000, L"Read this pedal's file again"); AppendMenuW(m, MF_STRING, 1001, L"Open the pedals folder");
        const HMENU more = CreatePopupMenu(); AppendMenuW(more, MF_STRING|(guitarToo ? MF_CHECKED : 0), 1002, L"Show the guitar: pickup, volume and tone"); AppendMenuW(m, MF_POPUP, (UINT_PTR)more, L"Advanced");
        POINT at{(LONG)(8*scale()), (LONG)(BAR*scale())}; ClientToScreen(hwnd, &at); const HWND w = hwnd; const int c = TrackPopupMenu(m, TPM_RETURNCMD|TPM_NONOTIFY, at.x, at.y, 0, hwnd, nullptr); DestroyMenu(m);
        if (!IsWindow(w)) return;                                          // closed while the menu was open
        if (c == 1000) b.open(b.file, true); else if (c == 1001) ShellExecuteW(nullptr, L"open", b.dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL); else if (c == 1002) { guitarToo = !guitarToo; remember(); } else if (c > 0 && c <= (int)list.size()) b.open(list[c-1].file, false);
        refresh(true);
    }

    void choose(uint32_t id, int count, const char* none, const wchar_t* about) {   // the menu of the pickup button or the gate button
        const int now = (int)std::lround(*b.find(id)); HMENU m = CreatePopupMenu(); for (int k = 0; k < count; k++) AppendMenuW(m, MF_STRING|(k == now ? MF_CHECKED : 0), k+1, wide(k ? b.text(id, k) : none).c_str());
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr); AppendMenuW(m, MF_STRING|MF_GRAYED, 0, about);
        const bool front = id == ID_PICKUP; POINT at{(LONG)((front ? LOAD : W()-SIDES-14)*scale()), (LONG)((front ? BAR+ROOM : H()-FOOT)*scale())}; ClientToScreen(hwnd, &at); const HWND w = hwnd; const int c = TrackPopupMenu(m, TPM_RETURNCMD|TPM_NONOTIFY|(front ? TPM_LEFTALIGN : TPM_RIGHTALIGN)|TPM_BOTTOMALIGN, at.x, at.y, 0, hwnd, nullptr); DestroyMenu(m);
        if (!IsWindow(w)) return;                                          // closed while the menu was open
        if (c > 0 && c-1 != now) one(id, c-1);
        refresh(true);
    }

    void refresh(bool force = false) {                                     // draw again when something moved
        double now[SLOTS+13]; for (int k = 0; k < SLOTS; k++) now[k] = b.value[k]; now[SLOTS] = b.in; now[SLOTS+1] = b.out; now[SLOTS+2] = b.off; now[SLOTS+3] = b.stereo; now[SLOTS+4] = b.pickup; now[SLOTS+5] = b.noise; now[SLOTS+6] = b.volume; now[SLOTS+7] = b.tone; now[SLOTS+8] = b.line; now[SLOTS+9] = b.serial; now[SLOTS+10] = b.realVolume; now[SLOTS+11] = b.realTone; now[SLOTS+12] = b.twice;
        const double s = hwnd ? scale() : 1, w = W(), h = H(); if (guitar != guitarToo) { guitar = guitarToo; back.reset(); force = true; }   // chosen in this window or in another one
        if (force || shownPedal != b.pedal.text) { load(); force = true; }
        if (hwnd && (std::abs(W()-w) > .5 || H() != h)) { const uint32_t x = (uint32_t)std::lround(W()*s), y = (uint32_t)std::lround(H()*s); if (b.gui) { b.gui->resize_hints_changed(b.host); if (b.gui->request_resize(b.host, x, y)) resize(x, y); } }
        const string t = note(); if (force || memcmp(now, drawn, sizeof now) || t != shownNote || b.changed != shownChanged) { memcpy(drawn, now, sizeof now); shownNote = t; shownChanged = b.changed; if (hwnd) InvalidateRect(hwnd, nullptr, FALSE); }
    }
    void load() {
        shownPedal = b.pedal.text; face.reset(); back.reset(); if (b.pedal.face.empty() || b.file.empty() || b.pedal.face.find_first_of("/\\:") != string::npos) return;
        try {                                                              // through memory, so the file stays free to be replaced
            const string d = pedal::read(b.file.parent_path()/box::fs::path(std::u8string(b.pedal.face.begin(), b.pedal.face.end()))); HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, d.size()); if (!h) return; memcpy(GlobalLock(h), d.data(), d.size()); GlobalUnlock(h);
            IStream* s = nullptr; if (CreateStreamOnHGlobal(h, TRUE, &s) != S_OK) { GlobalFree(h); return; }
            { gp::Bitmap raw(s); if (raw.GetLastStatus() == gp::Ok && raw.GetWidth() > 0) { const int w = std::min(1400, (int)raw.GetWidth()), q = int(double(w)*raw.GetHeight()/raw.GetWidth()); face = std::make_unique<gp::Bitmap>(w, q, PixelFormat32bppPARGB); gp::Graphics g(face.get()); g.SetInterpolationMode(gp::InterpolationModeHighQualityBicubic); g.SetPixelOffsetMode(gp::PixelOffsetModeHighQuality); g.DrawImage(&raw, 0, 0, w, q); } }
            s->Release();
        } catch (...) {}
    }

    LRESULT on(UINT m, WPARAM w, LPARAM l) {
        const double s = m == WM_MOUSEMOVE || m == WM_LBUTTONDOWN || m == WM_LBUTTONDBLCLK ? scale() : 1, x = GET_X_LPARAM(l)/s, y = GET_Y_LPARAM(l)/s;
        switch (m) {
        case WM_ERASEBKGND: return 1;
        case WM_TIMER: refresh(); return 0;
        case WM_PAINT: {
            PAINTSTRUCT p; HDC d = BeginPaint(hwnd, &p); RECT r; GetClientRect(hwnd, &r);
            if (r.right > 0 && r.bottom > 0) { HDC c = CreateCompatibleDC(d); HBITMAP h = CreateCompatibleBitmap(d, r.right, r.bottom); HGDIOBJ o = SelectObject(c, h); { gp::Graphics g(c); g.Clear(rgb(38, 38, 41)); paint(g, scale()); } BitBlt(d, 0, 0, r.right, r.bottom, c, 0, 0, SRCCOPY); SelectObject(c, o); DeleteObject(h); DeleteDC(c); }
            EndPaint(hwnd, &p); return 0;
        }
        case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
            SetFocus(hwnd); const int i = under(x, y); if (i == 900) { menu(); return 0; }
            if (i == 901) { if (b.changed && !b.file.empty()) { b.open(b.file, true); refresh(true); } return 0; }
            if (i < 0 || dead(i)) return 0;
            const pedal::Control* c = b.control(i);
            if (i == (int)ID_OFF) { held = i; SetCapture(hwnd); one(ID_OFF, b.off < .5); }
            else if (i == (int)ID_STEREO || i == (int)ID_TWICE) one(i, *b.find(i) < .5);
            else if (i == (int)ID_PICKUP) { choose(ID_PICKUP, box::PICKUPS, "Off: the pedal does not load the guitar", L"For the first pedal after the guitar, with the real volume and tone full up"); return 0; }
            else if (i == (int)ID_GATE) { choose(ID_GATE, GATES, "Off", L"The input falls silent below this peak level, measured before the In trim"); return 0; }
            else if (c && c->isSwitch()) { const int n = (int)c->positions.size(); one(i, box::place(*c, (box::position(*c, *b.find(i))+1)%n)); }
            else if (m == WM_LBUTTONDBLCLK) one(i, b.startOf(i));
            else { held = i; lastY = GET_Y_LPARAM(l); grip = *b.find(i); SetCapture(hwnd); b.touch('b', i); }
            refresh(true); return 0;
        }
        case WM_MOUSEMOVE:
            if (held >= 0 && held != (int)ID_OFF) {                        // up is more; Shift for fine
                const bool db = held == (int)ID_IN || held == (int)ID_OUT; const double range = db ? 2*TRIM : 1; const int yy = GET_Y_LPARAM(l); grip = std::clamp(grip+(lastY-yy)/s*range/(w&MK_SHIFT ? 1600 : db ? 500 : 220), db ? -TRIM : 0., db ? TRIM : 1.); lastY = yy; b.touch('v', held, grip);
            } else if (held < 0) { hot = under(x, y); TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, hwnd, 0}; TrackMouseEvent(&t); }
            refresh(held < 0 && note() != shownNote); return 0;
        case WM_MOUSELEAVE: if (held < 0) { hot = -1; refresh(true); } return 0;
        case WM_LBUTTONUP: if (held >= 0) { if (held != (int)ID_OFF) b.touch('e', held); held = -1; ReleaseCapture(); refresh(true); } return 0;
        case WM_CAPTURECHANGED: if (held >= 0 && (HWND)l != hwnd) { if (held != (int)ID_OFF) b.touch('e', held); held = -1; refresh(true); } return 0;
        case WM_MOUSEWHEEL: {
            POINT q{GET_X_LPARAM(l), GET_Y_LPARAM(l)}; ScreenToClient(hwnd, &q); const double z = scale(); const int i = under(q.x/z, q.y/z); if (i < 0 || i >= 900 || i == (int)ID_OFF || i == (int)ID_STEREO || i == (int)ID_TWICE || i == (int)ID_PICKUP || i == (int)ID_GATE || dead(i) || held >= 0) return 0;
            const double turn = GET_WHEEL_DELTA_WPARAM(w)/120.; const pedal::Control* c = b.control(i); const double v = *b.find(i);
            if (c && c->isSwitch()) one(i, box::place(*c, std::clamp(box::position(*c, v)-((turn > 0) == c->dip ? -1 : 1), 0, (int)c->positions.size()-1))); else one(i, i == (int)ID_IN || i == (int)ID_OUT ? std::clamp(v+turn*.5, -TRIM, TRIM) : std::clamp(v+turn*(w&MK_SHIFT ? .005 : .03), 0., 1.));
            refresh(); return 0;
        }
        }
        return DefWindowProcW(hwnd, m, w, l);
    }
    static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
        if (m == WM_NCCREATE) SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)l)->lpCreateParams);
        View* v = (View*)GetWindowLongPtrW(h, GWLP_USERDATA); if (m == WM_NCDESTROY && v) { v->hwnd = nullptr; SetWindowLongPtrW(h, GWLP_USERDATA, 0); }
        return v && v->hwnd ? v->on(m, w, l) : DefWindowProcW(h, m, w, l);
    }

public:
    double zoom;                                                           // of the size the host asks for before there is a window
    explicit View(Box& box) : b(box), zoom(GetDpiForSystem()/96.) { recall(); guitar = guitarToo; gp::GdiplusStartupInput i; gp::GdiplusStartup(&token, &i, nullptr); load(); }
    ~View() { if (hwnd) DestroyWindow(hwnd); face.reset(); back.reset(); gp::GdiplusShutdown(token); }
    void size(uint32_t& w, uint32_t& h) const { w = (uint32_t)std::lround(W()*zoom); h = (uint32_t)std::lround(H()*zoom); }
    void fit(uint32_t& w, uint32_t& h) const { const double s = std::clamp(std::min(w/W(), h/H()), .5, 4.); w = (uint32_t)std::lround(W()*s); h = (uint32_t)std::lround(H()*s); }
    void resize(uint32_t w, uint32_t h) { zoom = h/H(); if (hwnd) { SetWindowPos(hwnd, nullptr, 0, 0, (int)w, (int)h, SWP_NOZORDER|SWP_NOMOVE|SWP_NOACTIVATE); InvalidateRect(hwnd, nullptr, FALSE); } }
    bool attach(HWND parent) {
        static bool known = false; if (!known) { WNDCLASSEXW c{sizeof c}; c.style = CS_DBLCLKS; c.lpfnWndProc = proc; c.hInstance = module(); c.hCursor = LoadCursorW(nullptr, (LPCWSTR)IDC_HAND); c.lpszClassName = L"PcbstuffPedalBox"; known = RegisterClassExW(&c) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS; }
        uint32_t w, h; size(w, h); HWND n = CreateWindowExW(0, L"PcbstuffPedalBox", L"Pedal Box", WS_CHILD|WS_VISIBLE, 0, 0, (int)w, (int)h, parent, nullptr, module(), this); if (!n) return false;
        hwnd = n; SetTimer(n, 1, 30, nullptr); InvalidateRect(n, nullptr, FALSE); return true;
    }
    void visible(bool y) { if (hwnd) ShowWindow(hwnd, y ? SW_SHOWNA : SW_HIDE); }
};

static const clap_plugin_gui GUI = {
    [](const clap_plugin*, const char* api, bool floating) { return string(api) == "win32" && !floating; },
    [](const clap_plugin*, const char** api, bool* floating) { *api = "win32"; *floating = false; return true; },
    [](const clap_plugin* p, const char* api, bool floating) { if (string(api) != "win32" || floating) return false; Box& b = self(p); delete b.view; b.view = new View(b); return true; },
    [](const clap_plugin* p) { delete self(p).view; self(p).view = nullptr; },
    [](const clap_plugin* p, double s) { if (!self(p).view || s <= 0) return false; self(p).view->zoom = s; return true; },
    [](const clap_plugin* p, uint32_t* w, uint32_t* h) { if (!self(p).view) return false; self(p).view->size(*w, *h); return true; },
    [](const clap_plugin*) { return true; },
    [](const clap_plugin* p, clap_gui_resize_hints* o) { if (!self(p).view) return false; uint32_t w, h; self(p).view->size(w, h); *o = {true, true, true, w, h}; return true; },
    [](const clap_plugin* p, uint32_t* w, uint32_t* h) { if (!self(p).view) return false; self(p).view->fit(*w, *h); return true; },
    [](const clap_plugin* p, uint32_t w, uint32_t h) { if (!self(p).view) return false; self(p).view->resize(w, h); return true; },
    [](const clap_plugin* p, const clap_window* w) { return self(p).view && self(p).view->attach((HWND)w->handle); },
    [](const clap_plugin*, const clap_window*) { return false; }, [](const clap_plugin*, const char*) {},
    [](const clap_plugin* p) { if (!self(p).view) return false; self(p).view->visible(true); return true; }, [](const clap_plugin* p) { if (!self(p).view) return false; self(p).view->visible(false); return true; }};
