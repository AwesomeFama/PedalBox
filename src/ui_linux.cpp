// Linux (X11 + Cairo + PangoCairo) backend for src/ui_backend.h.
#include "ui_backend.h"
#include <X11/Xlib.h>
#include <X11/Xresource.h>
#include <X11/Xutil.h>
#include <X11/cursorfont.h>
#include <X11/keysym.h>
#include <cairo/cairo.h>
#include <cairo/cairo-xlib.h>
#include <pango/pangocairo.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <sys/wait.h>
#include <unistd.h>

namespace ui {

static void setCol(cairo_t* cr, Color c) { cairo_set_source_rgba(cr, c.r/255., c.g/255., c.b/255., c.a/255.); }

static void addRound(cairo_t* cr, double x, double y, double w, double h, double r) {
    constexpr double PI = 3.14159265358979323846;
    r = std::clamp(r, 0., std::min(w, h)*.5);
    cairo_new_sub_path(cr);
    cairo_arc(cr, x+w-r, y+r, r, -PI/2, 0);
    cairo_arc(cr, x+w-r, y+h-r, r, 0, PI/2);
    cairo_arc(cr, x+r, y+h-r, r, PI/2, PI);
    cairo_arc(cr, x+r, y+r, r, PI, 1.5*PI);
    cairo_close_path(cr);
}

struct CairoImage : Image {
    cairo_surface_t* surf = nullptr;
    explicit CairoImage(cairo_surface_t* s) : surf(s) {}
    ~CairoImage() override { if (surf) cairo_surface_destroy(surf); }
    int width() const override { return surf ? cairo_image_surface_get_width(surf) : 0; }
    int height() const override { return surf ? cairo_image_surface_get_height(surf) : 0; }
};

static void drawPangoText(cairo_t* cr, const std::string& s, double x, double y, double w, double h, double size, Color c, int align, bool bold) {
    PangoLayout* layout = pango_cairo_create_layout(cr);
    PangoFontDescription* desc = pango_font_description_from_string(bold ? "Sans Bold" : "Sans");
    pango_font_description_set_absolute_size(desc, size*PANGO_SCALE);
    pango_layout_set_font_description(layout, desc);
    pango_font_description_free(desc);
    pango_layout_set_single_paragraph_mode(layout, TRUE);
    pango_layout_set_text(layout, s.data(), (int)s.size());
    int tw = 0, th = 0; pango_layout_get_pixel_size(layout, &tw, &th);
    if (!align && tw > w && w > 1. && size > 2.) {
        g_object_unref(layout);
        drawPangoText(cr, s, x, y, w, h, size*std::min(.97, w/tw), c, 0, bold);
        return;
    }
    pango_layout_set_width(layout, (int)std::lround(std::max(1., w)*PANGO_SCALE));
    pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
    pango_layout_set_alignment(layout, align < 0 ? PANGO_ALIGN_LEFT : align > 0 ? PANGO_ALIGN_RIGHT : PANGO_ALIGN_CENTER);
    pango_layout_get_pixel_size(layout, &tw, &th);
    cairo_save(cr); setCol(cr, c); cairo_move_to(cr, x, y+(h-th)*.5);
    pango_cairo_show_layout(cr, layout);
    cairo_restore(cr); g_object_unref(layout);
}

struct CairoCanvas : Canvas {
    cairo_t* cr;
    explicit CairoCanvas(cairo_t* c) : cr(c) {}
    void clear(Color c) override { cairo_save(cr); setCol(cr, c); cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE); cairo_paint(cr); cairo_restore(cr); }
    void save() override { cairo_save(cr); }
    void restore() override { cairo_restore(cr); }
    void translate(double x, double y) override { cairo_translate(cr, x, y); }
    void rotate(double deg) override { cairo_rotate(cr, deg*3.14159265358979323846/180.); }
    void fillRect(double x, double y, double w, double h, Color c) override { setCol(cr, c); cairo_rectangle(cr, x, y, w, h); cairo_fill(cr); }
    void fillRectGradV(double x, double y, double w, double h, Color top, Color bottom) override {
        cairo_pattern_t* pat = cairo_pattern_create_linear(0, y-1, 0, y+h+1);
        cairo_pattern_add_color_stop_rgba(pat, 0, top.r/255., top.g/255., top.b/255., top.a/255.);
        cairo_pattern_add_color_stop_rgba(pat, 1, bottom.r/255., bottom.g/255., bottom.b/255., bottom.a/255.);
        cairo_rectangle(cr, x, y, w, h); cairo_set_source(cr, pat); cairo_fill(cr); cairo_pattern_destroy(pat);
    }
    void fillRoundRect(double x, double y, double w, double h, double r, Color c) override { addRound(cr, x, y, w, h, r); setCol(cr, c); cairo_fill(cr); }
    void strokeRoundRect(double x, double y, double w, double h, double r, Color c, double wLine) override { addRound(cr, x, y, w, h, r); setCol(cr, c); cairo_set_line_width(cr, wLine); cairo_stroke(cr); }
    void fillRoundRectGradV(double x, double y, double w, double h, double r, Color top, Color bottom) override {
        cairo_pattern_t* pat = cairo_pattern_create_linear(0, y, 0, y+h);
        cairo_pattern_add_color_stop_rgba(pat, 0, top.r/255., top.g/255., top.b/255., top.a/255.);
        cairo_pattern_add_color_stop_rgba(pat, 1, bottom.r/255., bottom.g/255., bottom.b/255., bottom.a/255.);
        addRound(cr, x, y, w, h, r); cairo_set_source(cr, pat); cairo_fill(cr); cairo_pattern_destroy(pat);
    }
    void fillRoundRectImage(double x, double y, double w, double h, double r, const Image& img, double) override {
        const auto& ci = static_cast<const CairoImage&>(img); if (!ci.surf) return;
        const double iw = cairo_image_surface_get_width(ci.surf), ih = cairo_image_surface_get_height(ci.surf); if (iw <= 0 || ih <= 0) return;
        cairo_save(cr); addRound(cr, x, y, w, h, r); cairo_clip(cr);
        cairo_translate(cr, x-1, y-1); cairo_scale(cr, (w+2)/iw, (h+2)/ih);
        cairo_set_source_surface(cr, ci.surf, 0, 0);
        cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BEST);
        cairo_paint(cr); cairo_restore(cr);
    }
    void fillDisc(double x, double y, double r, Color c) override { setCol(cr, c); cairo_arc(cr, x, y, r, 0, 6.283185307179586); cairo_fill(cr); }
    void strokeRing(double x, double y, double r, Color c, double wLine) override { setCol(cr, c); cairo_set_line_width(cr, wLine); cairo_arc(cr, x, y, r, 0, 6.283185307179586); cairo_stroke(cr); }
    void fillLitDisc(double x, double y, double r, Color middle, Color edge, double up) override {
        cairo_save(cr); cairo_arc(cr, x, y, r, 0, 6.283185307179586); cairo_clip(cr);
        cairo_pattern_t* pat = cairo_pattern_create_radial(x-up*r*.7, y-up*r, 0, x, y, r);
        cairo_pattern_add_color_stop_rgba(pat, 0, middle.r/255., middle.g/255., middle.b/255., middle.a/255.);
        cairo_pattern_add_color_stop_rgba(pat, 1, edge.r/255., edge.g/255., edge.b/255., edge.a/255.);
        cairo_set_source(cr, pat); cairo_paint(cr); cairo_pattern_destroy(pat); cairo_restore(cr);
    }
    void drawLine(double x1, double y1, double x2, double y2, Color c, double wLine, bool roundCap) override {
        setCol(cr, c); cairo_set_line_width(cr, wLine);
        cairo_set_line_cap(cr, roundCap ? CAIRO_LINE_CAP_ROUND : CAIRO_LINE_CAP_BUTT);
        cairo_move_to(cr, x1, y1); cairo_line_to(cr, x2, y2); cairo_stroke(cr);
    }
    void drawText(const std::string& s, double x, double y, double w, double h, double size, Color c, int align, bool bold) override {
        drawPangoText(cr, s, x, y, w, h, size, c, align, bold);
    }
};

class LinuxHost : public Host {
    Client& client; HostCallbacks cb;
    Display* dpy = nullptr; Window win = 0; Cursor hand = 0;
    cairo_surface_t *xlibSurf = nullptr, *backSurf = nullptr, *frameSurf = nullptr;
    int curW = 0, curH = 0, fd = -1; double backScale = 0; bool dirty = false, hasTimer = false; uint32_t timerId = 0;
    Time lastClickTime = 0; int lastClickX = -999, lastClickY = -999;

    double scale() const { return std::max(.2, std::min(curW/client.logicalW(), curH/client.logicalH())); }

    void dropBack() { if (backSurf) { cairo_surface_destroy(backSurf); backSurf = nullptr; } }
    void dropFrame() { if (frameSurf) { cairo_surface_destroy(frameSurf); frameSurf = nullptr; } }

    void ensureBack(double s) {
        if (backSurf && backScale == s) return;
        dropBack();
        const int bw = std::max(1, (int)std::lround(client.logicalW()*s)), bh = std::max(1, (int)std::lround(client.logicalH()*s));
        backSurf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, bw, bh);
        cairo_t* cr = cairo_create(backSurf); cairo_scale(cr, s, s);
        CairoCanvas cc(cr); client.paintBack(cc, s);
        cairo_destroy(cr); backScale = s;
    }

    void paint() {
        if (!dpy || !win || !xlibSurf || curW <= 0 || curH <= 0) return;
        dirty = false;
        if (!frameSurf || cairo_image_surface_get_width(frameSurf) != curW || cairo_image_surface_get_height(frameSurf) != curH) {
            dropFrame(); frameSurf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, curW, curH);
        }
        const double s = scale(); ensureBack(s);
        cairo_t* cr = cairo_create(frameSurf);
        setCol(cr, rgb(38, 38, 41)); cairo_paint(cr);
        if (backSurf) { cairo_set_source_surface(cr, backSurf, 0, 0); cairo_paint(cr); }
        cairo_scale(cr, s, s);
        CairoCanvas cc(cr); client.paintFront(cc, s);
        cairo_destroy(cr);

        cairo_t* xcr = cairo_create(xlibSurf);
        cairo_set_source_surface(xcr, frameSurf, 0, 0); cairo_paint(xcr);
        cairo_destroy(xcr); XFlush(dpy);
    }

    void pump() {
        if (!dpy || !win) return;
        while (XPending(dpy)) {
            XEvent ev; XNextEvent(dpy, &ev);
            if (ev.xany.window != win) continue;
            const double s = scale();
            switch (ev.type) {
            case Expose: if (ev.xexpose.count == 0) dirty = true; break;
            case ConfigureNotify:
                curW = ev.xconfigure.width; curH = ev.xconfigure.height;
                if (xlibSurf) cairo_xlib_surface_set_size(xlibSurf, curW, curH);
                dirty = true; break;
            case ButtonPress:
                if (ev.xbutton.button == Button1) {
                    const bool dbl = (ev.xbutton.time-lastClickTime <= 400) && std::abs(ev.xbutton.x-lastClickX) <= 4 && std::abs(ev.xbutton.y-lastClickY) <= 4;
                    lastClickTime = dbl ? 0 : ev.xbutton.time; lastClickX = ev.xbutton.x; lastClickY = ev.xbutton.y;
                    client.onMouseDown(ev.xbutton.x/s, ev.xbutton.y/s, dbl);
                } else if (ev.xbutton.button == Button4 || ev.xbutton.button == Button5) {
                    client.onWheel(ev.xbutton.x/s, ev.xbutton.y/s, ev.xbutton.button == Button4 ? 1. : -1., (ev.xbutton.state & ShiftMask) != 0);
                }
                break;
            case ButtonRelease:
                if (ev.xbutton.button == Button1) client.onMouseUp();
                break;
            case MotionNotify:
                client.onMouseMove(ev.xmotion.x/s, ev.xmotion.y/s, (ev.xmotion.state & ShiftMask) != 0);
                break;
            case LeaveNotify:
                client.onMouseLeave();
                break;
            }
        }
        if (dirty) paint();
    }

    // Lightweight override-redirect X11 popup menu drawn with Cairo + PangoCairo (no GTK/Qt dependency).
    struct MenuWin {
        const std::vector<MenuItem>* items = nullptr;
        Window w = 0; cairo_surface_t* surf = nullptr;
        int x = 0, y = 0, width = 0, height = 0, hover = -1;
        std::vector<int> rowY, rowH;
    };

    MenuWin openMenuLevel(const std::vector<MenuItem>& items, int rx, int ry, bool alignRight, bool alignBottom) {
        MenuWin mw; mw.items = &items;
        const int padX = 24, rowHeight = 24, sepHeight = 9, padY = 4;
        cairo_surface_t* tmp = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, 1);
        cairo_t* tcr = cairo_create(tmp);
        int maxW = 120; int totalH = padY;
        for (const auto& it : items) {
            mw.rowY.push_back(totalH);
            if (it.separator) { mw.rowH.push_back(sepHeight); totalH += sepHeight; continue; }
            mw.rowH.push_back(rowHeight); totalH += rowHeight;
            PangoLayout* l = pango_cairo_create_layout(tcr);
            PangoFontDescription* d = pango_font_description_from_string("Sans");
            pango_font_description_set_absolute_size(d, 13.*PANGO_SCALE);
            pango_layout_set_font_description(l, d); pango_font_description_free(d);
            pango_layout_set_text(l, it.label.data(), (int)it.label.size());
            int tw = 0, th = 0; pango_layout_get_pixel_size(l, &tw, &th); g_object_unref(l);
            maxW = std::max(maxW, tw+2*padX+(it.sub.empty() ? 8 : 24));
        }
        cairo_destroy(tcr); cairo_surface_destroy(tmp);
        totalH += padY;
        const int sw = DisplayWidth(dpy, DefaultScreen(dpy)), sh = DisplayHeight(dpy, DefaultScreen(dpy));
        mw.width = std::min(maxW, sw-16); mw.height = std::min(totalH, sh-16);
        mw.x = std::clamp(alignRight ? rx-mw.width : rx, 4, std::max(4, sw-mw.width-4));
        mw.y = std::clamp(alignBottom ? ry-mw.height : ry, 4, std::max(4, sh-mw.height-4));
        XSetWindowAttributes attr{}; attr.override_redirect = True;
        attr.background_pixel = 0x202024; attr.border_pixel = 0x55555c;
        mw.w = XCreateWindow(dpy, DefaultRootWindow(dpy), mw.x, mw.y, mw.width, mw.height, 1, CopyFromParent, InputOutput, CopyFromParent, CWOverrideRedirect|CWBackPixel|CWBorderPixel, &attr);
        XSelectInput(dpy, mw.w, ExposureMask|PointerMotionMask|ButtonPressMask|ButtonReleaseMask|KeyPressMask);
        mw.surf = cairo_xlib_surface_create(dpy, mw.w, DefaultVisual(dpy, DefaultScreen(dpy)), mw.width, mw.height);
        XMapRaised(dpy, mw.w);
        return mw;
    }

    void drawMenuLevel(const MenuWin& mw) {
        cairo_t* cr = cairo_create(mw.surf);
        setCol(cr, rgb(32, 32, 36)); cairo_paint(cr);
        const auto& items = *mw.items;
        for (size_t k = 0; k < items.size(); k++) {
            const auto& it = items[k]; const int ry = mw.rowY[k], rh = mw.rowH[k];
            if (it.separator) { setCol(cr, rgb(64, 64, 70)); cairo_set_line_width(cr, 1); cairo_move_to(cr, 8, ry+rh*.5); cairo_line_to(cr, mw.width-8, ry+rh*.5); cairo_stroke(cr); continue; }
            const bool hi = (int)k == mw.hover && it.enabled && (it.id > 0 || !it.sub.empty());
            if (hi) { setCol(cr, rgb(68, 70, 78)); cairo_rectangle(cr, 3, ry+1, mw.width-6, rh-2); cairo_fill(cr); }
            const Color col = !it.enabled ? rgb(120, 120, 128) : hi ? rgb(255, 255, 255) : rgb(228, 228, 232);
            if (it.checked) drawPangoText(cr, "\xE2\x9C\x93", 6, ry, 16, rh, 12.5, col, 0, true);
            drawPangoText(cr, it.label, 24, ry, mw.width-44, rh, 13., col, -1, false);
            if (!it.sub.empty()) drawPangoText(cr, "\xE2\x96\xB8", mw.width-20, ry, 14, rh, 12., col, 0, false);
        }
        cairo_destroy(cr); XFlush(dpy);
    }

    void closeMenuLevels(std::vector<MenuWin>& stack, size_t from) {
        while (stack.size() > from) {
            MenuWin& mw = stack.back();
            if (mw.surf) cairo_surface_destroy(mw.surf);
            if (mw.w) XDestroyWindow(dpy, mw.w);
            stack.pop_back();
        }
    }

public:
    LinuxHost(Client& c, const HostCallbacks& callbacks) : client(c), cb(callbacks) {}
    ~LinuxHost() override { detach(); }

    double defaultScale() const override {
        Display* d = dpy ? dpy : XOpenDisplay(nullptr); if (!d) return 1.;
        double dpi = 96.;
        if (const char* rms = XResourceManagerString(d)) {
            XrmInitialize(); XrmDatabase db = XrmGetStringDatabase(rms);
            char* type = nullptr; XrmValue val{};
            if (db && XrmGetResource(db, "Xft.dpi", "Xft.Dpi", &type, &val) && val.addr) dpi = std::atof(val.addr);
            if (db) XrmDestroyDatabase(db);
        }
        if (!dpy) XCloseDisplay(d);
        return std::clamp(dpi/96., .5, 4.);
    }
    std::unique_ptr<Image> loadImage(const std::string& d) override {
        struct Mem { const uint8_t* p; size_t left; } mem{(const uint8_t*)d.data(), d.size()};
        auto reader = [](void* closure, unsigned char* data, unsigned int len) -> cairo_status_t {
            auto* m = (Mem*)closure; if (m->left < len) return CAIRO_STATUS_READ_ERROR;
            memcpy(data, m->p, len); m->p += len; m->left -= len; return CAIRO_STATUS_SUCCESS;
        };
        cairo_surface_t* raw = cairo_image_surface_create_from_png_stream(reader, &mem);
        if (!raw || cairo_surface_status(raw) != CAIRO_STATUS_SUCCESS) { if (raw) cairo_surface_destroy(raw); return nullptr; }
        const int rw = cairo_image_surface_get_width(raw), rh = cairo_image_surface_get_height(raw);
        if (rw <= 0 || rh <= 0) { cairo_surface_destroy(raw); return nullptr; }
        const int w = std::min(1400, rw), h = std::max(1, (int)std::lround(double(w)*rh/rw));
        cairo_surface_t* out = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
        cairo_t* cr = cairo_create(out); cairo_scale(cr, double(w)/rw, double(h)/rh);
        cairo_set_source_surface(cr, raw, 0, 0); cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BEST);
        cairo_paint(cr); cairo_destroy(cr); cairo_surface_destroy(raw);
        return std::make_unique<CairoImage>(out);
    }
    bool attach(void* parent, uint32_t w, uint32_t h) override {
        detach();
        dpy = XOpenDisplay(nullptr); if (!dpy) return false;
        const Window p = (Window)(uintptr_t)parent; curW = (int)w; curH = (int)h;
        win = XCreateSimpleWindow(dpy, p, 0, 0, std::max(1u, w), std::max(1u, h), 0, 0, 0x262629);
        if (!win) { XCloseDisplay(dpy); dpy = nullptr; return false; }
        hand = XCreateFontCursor(dpy, XC_hand2); XDefineCursor(dpy, win, hand);
        XSelectInput(dpy, win, ExposureMask|ButtonPressMask|ButtonReleaseMask|PointerMotionMask|LeaveWindowMask|StructureNotifyMask);
        XWindowAttributes wa{}; XGetWindowAttributes(dpy, win, &wa);
        xlibSurf = cairo_xlib_surface_create(dpy, win, wa.visual ? wa.visual : DefaultVisual(dpy, DefaultScreen(dpy)), curW, curH);
        XMapWindow(dpy, win); XFlush(dpy);
        fd = ConnectionNumber(dpy);
        if (cb.registerFd) cb.registerFd(cb.host, fd, 1u);                 // CLAP_POSIX_FD_READ
        if (cb.registerTimer) hasTimer = cb.registerTimer(cb.host, 30, &timerId);
        dirty = true; paint(); return true;
    }
    void detach() override {
        if (hasTimer && cb.unregisterTimer) { cb.unregisterTimer(cb.host, timerId); hasTimer = false; }
        if (fd >= 0 && cb.unregisterFd) { cb.unregisterFd(cb.host, fd); fd = -1; }
        dropBack(); dropFrame();
        if (xlibSurf) { cairo_surface_destroy(xlibSurf); xlibSurf = nullptr; }
        if (dpy) {
            if (hand) { XFreeCursor(dpy, hand); hand = 0; }
            if (win) { XDestroyWindow(dpy, win); win = 0; }
            XCloseDisplay(dpy); dpy = nullptr;
        }
    }
    bool attached() const override { return dpy != nullptr && win != 0; }
    void resize(uint32_t w, uint32_t h) override {
        curW = (int)w; curH = (int)h;
        if (dpy && win) {
            XResizeWindow(dpy, win, std::max(1u, w), std::max(1u, h));
            if (xlibSurf) cairo_xlib_surface_set_size(xlibSurf, curW, curH);
            dirty = true; paint();
        }
    }
    void setVisible(bool y) override { if (dpy && win) { if (y) XMapWindow(dpy, win); else XUnmapWindow(dpy, win); XFlush(dpy); } }
    void invalidate() override { dirty = true; paint(); }
    void invalidateBack() override { dropBack(); }
    void clientSize(int& w, int& h) const override { w = curW; h = curH; }
    void setCapture(bool) override {}
    void onFd(int, uint32_t) override { pump(); }
    void onHostTimer(uint32_t) override { pump(); client.onTimer(); if (dirty) paint(); }

    int popupMenu(const std::vector<MenuItem>& items, double x, double y, bool alignRight, bool alignBottom) override {
        if (!dpy || !win || items.empty()) return 0;
        const double s = scale(); int rx = 0, ry = 0; Window child = 0;
        XTranslateCoordinates(dpy, win, DefaultRootWindow(dpy), (int)std::lround(x*s), (int)std::lround(y*s), &rx, &ry, &child);
        std::vector<MenuWin> stack;
        stack.push_back(openMenuLevel(items, rx, ry, alignRight, alignBottom));
        drawMenuLevel(stack[0]);
        XGrabPointer(dpy, win, True, PointerMotionMask|ButtonPressMask|ButtonReleaseMask, GrabModeAsync, GrabModeAsync, None, None, CurrentTime);
        XGrabKeyboard(dpy, win, True, GrabModeAsync, GrabModeAsync, CurrentTime);

        auto hitAt = [&](int rootX, int rootY, int& level, int& row) {
            level = row = -1;
            for (int l = (int)stack.size()-1; l >= 0; l--) {
                const auto& mw = stack[l];
                if (rootX >= mw.x && rootX < mw.x+mw.width && rootY >= mw.y && rootY < mw.y+mw.height) {
                    level = l; const int ly = rootY-mw.y;
                    for (size_t k = 0; k < mw.rowY.size(); k++) if (ly >= mw.rowY[k] && ly < mw.rowY[k]+mw.rowH[k]) { row = (int)k; break; }
                    return;
                }
            }
        };
        auto openSub = [&](int l, int r) {
            closeMenuLevels(stack, (size_t)l+1);
            if (r >= 0 && r < (int)stack[l].items->size()) {
                const auto& it = (*stack[l].items)[r];
                if (!it.sub.empty() && it.enabled) {
                    stack.push_back(openMenuLevel(it.sub, stack[l].x+stack[l].width-2, stack[l].y+stack[l].rowY[r], false, false));
                    drawMenuLevel(stack.back());
                }
            }
        };

        int chosen = 0; bool done = false;
        while (!done) {
            XEvent ev; XNextEvent(dpy, &ev);
            if (ev.type == Expose) {
                for (const auto& mw : stack) if (ev.xexpose.window == mw.w) drawMenuLevel(mw);
                if (ev.xexpose.window == win) paint();
            } else if (ev.type == MotionNotify) {
                int l, r; hitAt(ev.xmotion.x_root, ev.xmotion.y_root, l, r);
                if (l >= 0 && stack[l].hover != r) { stack[l].hover = r; drawMenuLevel(stack[l]); openSub(l, r); }
            } else if (ev.type == ButtonPress) {
                int l, r; hitAt(ev.xbutton.x_root, ev.xbutton.y_root, l, r);
                if (l < 0) done = true;
                else if (r >= 0) {
                    const auto& it = (*stack[l].items)[r];
                    if (it.enabled && it.id > 0 && it.sub.empty()) { chosen = it.id; done = true; }
                    else if (it.enabled && !it.sub.empty()) openSub(l, r);
                }
            } else if (ev.type == KeyPress) {
                const KeySym ks = XLookupKeysym(&ev.xkey, 0);
                auto& mw = stack.back(); const auto& vec = *mw.items;
                auto step = [&](int dir) {
                    for (size_t t = 0; t < vec.size(); t++) {
                        mw.hover = (mw.hover+dir+(int)vec.size())%(int)vec.size();
                        if (!vec[mw.hover].separator && vec[mw.hover].enabled) break;
                    }
                    drawMenuLevel(mw);
                };
                if (ks == XK_Escape) done = true;
                else if (ks == XK_Down) step(1);
                else if (ks == XK_Up) step(-1);
                else if (ks == XK_Right && mw.hover >= 0 && vec[mw.hover].enabled && !vec[mw.hover].sub.empty()) { openSub((int)stack.size()-1, mw.hover); if (stack.size() > 1) { stack.back().hover = 0; drawMenuLevel(stack.back()); } }
                else if (ks == XK_Left && stack.size() > 1) closeMenuLevels(stack, stack.size()-1);
                else if ((ks == XK_Return || ks == XK_KP_Enter) && mw.hover >= 0) {
                    const auto& it = vec[mw.hover];
                    if (it.enabled && it.id > 0 && it.sub.empty()) { chosen = it.id; done = true; }
                    else if (it.enabled && !it.sub.empty()) { openSub((int)stack.size()-1, mw.hover); if (stack.size() > 1) { stack.back().hover = 0; drawMenuLevel(stack.back()); } }
                }
            }
        }
        XUngrabKeyboard(dpy, CurrentTime); XUngrabPointer(dpy, CurrentTime);
        closeMenuLevels(stack, 0); XFlush(dpy);
        return chosen;
    }
};

const char* guiApi() { return "x11"; }
std::unique_ptr<Host> createHost(Client& client, const HostCallbacks& cb) { return std::make_unique<LinuxHost>(client, cb); }
std::filesystem::path settingsPath() {
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg) return std::filesystem::path(xdg)/"pedal-box"/"settings.txt";
    if (const char* home = std::getenv("HOME"); home && *home) return std::filesystem::path(home)/".config"/"pedal-box"/"settings.txt";
    return {};
}
void openFolder(const std::filesystem::path& dir) {
    const auto s = dir.u8string(); const std::string p(s.begin(), s.end());
    const pid_t pid = fork();
    if (pid == 0) {
        if (fork() == 0) { execlp("xdg-open", "xdg-open", p.c_str(), (char*)nullptr); _exit(127); }
        _exit(0);
    }
    if (pid > 0) waitpid(pid, nullptr, 0);
}
}
