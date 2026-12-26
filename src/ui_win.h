// Windows (Win32 + GDI+) backend for src/ui_backend.h.
#pragma once
#include "ui_backend.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>
#ifndef NOMINMAX
#define NOMINMAX
#endif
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

namespace ui {
namespace gp = Gdiplus;

static std::wstring toWide(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0); MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n); return w;
}
static HINSTANCE thisModule() {
    HMODULE m = nullptr; GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)&thisModule, &m); return m;
}
static gp::Color toGp(Color c) { return gp::Color(c.a, c.r, c.g, c.b); }
static void addRound(gp::GraphicsPath& p, double x, double y, double w, double h, double r) {
    const float X = (float)x, Y = (float)y, W = (float)w, H = (float)h, D = (float)(2*r);
    p.AddArc(X, Y, D, D, 180, 90); p.AddArc(X+W-D, Y, D, D, 270, 90); p.AddArc(X+W-D, Y+H-D, D, D, 0, 90); p.AddArc(X, Y+H-D, D, D, 90, 90); p.CloseFigure();
}

struct WinImage : Image {
    std::unique_ptr<gp::Bitmap> bmp;
    explicit WinImage(std::unique_ptr<gp::Bitmap> b) : bmp(std::move(b)) {}
    int width() const override { return bmp ? (int)bmp->GetWidth() : 0; }
    int height() const override { return bmp ? (int)bmp->GetHeight() : 0; }
};

struct WinCanvas : Canvas {
    gp::Graphics& g; int pixelW, pixelH; std::vector<gp::GraphicsState> states;
    WinCanvas(gp::Graphics& g, int w, int h) : g(g), pixelW(w), pixelH(h) {}
    void clear(Color c) override { g.Clear(toGp(c)); }
    void save() override { states.push_back(g.Save()); }
    void restore() override { if (!states.empty()) { g.Restore(states.back()); states.pop_back(); } }
    void translate(double x, double y) override { g.TranslateTransform((float)x, (float)y); }
    void rotate(double deg) override { g.RotateTransform((float)deg); }
    void fillRect(double x, double y, double w, double h, Color c) override { gp::SolidBrush q(toGp(c)); g.FillRectangle(&q, (float)x, (float)y, (float)w, (float)h); }
    void fillRectGradV(double x, double y, double w, double h, Color top, Color bottom) override {
        gp::LinearGradientBrush q(gp::PointF(0, float(y-1)), gp::PointF(0, float(y+h+1)), toGp(top), toGp(bottom));
        g.FillRectangle(&q, (float)x, (float)y, (float)w, (float)h);
    }
    void fillRoundRect(double x, double y, double w, double h, double r, Color c) override {
        gp::GraphicsPath p; addRound(p, x, y, w, h, r); gp::SolidBrush q(toGp(c)); g.FillPath(&q, &p);
    }
    void strokeRoundRect(double x, double y, double w, double h, double r, Color c, double wLine) override {
        gp::GraphicsPath p; addRound(p, x, y, w, h, r); gp::Pen q(toGp(c), (float)wLine); g.DrawPath(&q, &p);
    }
    void fillRoundRectGradV(double x, double y, double w, double h, double r, Color top, Color bottom) override {
        gp::GraphicsPath p; addRound(p, x, y, w, h, r); gp::LinearGradientBrush q(gp::PointF(0, (float)y), gp::PointF(0, float(y+h)), toGp(top), toGp(bottom)); g.FillPath(&q, &p);
    }
    void fillRoundRectImage(double x, double y, double w, double h, double r, const Image& img, double scale) override {
        const auto& wi = static_cast<const WinImage&>(img); if (!wi.bmp) return;
        gp::GraphicsPath plate; addRound(plate, x, y, w, h, r);
        gp::Bitmap t(pixelW, pixelH, PixelFormat32bppPARGB);
        { gp::Graphics q(&t); q.SetInterpolationMode(gp::InterpolationModeHighQualityBicubic); q.SetPixelOffsetMode(gp::PixelOffsetModeHighQuality); q.ScaleTransform((float)scale, (float)scale); q.DrawImage(wi.bmp.get(), gp::RectF(float(x-1), float(y-1), float(w+2), float(h+2))); }
        gp::TextureBrush q(&t); gp::Matrix big((float)scale, 0, 0, (float)scale, 0, 0); plate.Transform(&big);
        g.ResetTransform(); g.FillPath(&q, &plate); g.ScaleTransform((float)scale, (float)scale);
    }
    void fillDisc(double x, double y, double r, Color c) override { gp::SolidBrush q(toGp(c)); g.FillEllipse(&q, float(x-r), float(y-r), float(2*r), float(2*r)); }
    void strokeRing(double x, double y, double r, Color c, double wLine) override { gp::Pen q(toGp(c), (float)wLine); g.DrawEllipse(&q, float(x-r), float(y-r), float(2*r), float(2*r)); }
    void fillLitDisc(double x, double y, double r, Color middle, Color edge, double up) override {
        gp::GraphicsPath p; p.AddEllipse(float(x-r), float(y-r), float(2*r), float(2*r)); gp::PathGradientBrush q(&p);
        q.SetCenterPoint(gp::PointF(float(x-up*r*.7), float(y-up*r))); q.SetCenterColor(toGp(middle)); int n = 1; gp::Color e = toGp(edge); q.SetSurroundColors(&e, &n); g.FillPath(&q, &p);
    }
    void drawLine(double x1, double y1, double x2, double y2, Color c, double wLine, bool roundCap) override {
        gp::Pen q(toGp(c), (float)wLine); if (roundCap) q.SetLineCap(gp::LineCapRound, gp::LineCapRound, gp::DashCapFlat);
        g.DrawLine(&q, (float)x1, (float)y1, (float)x2, (float)y2);
    }
    void drawText(const std::string& s, double x, double y, double w, double h, double size, Color c, int align, bool bold) override {
        gp::FontFamily f(L"Segoe UI"); gp::Font font(&f, (float)size, bold ? gp::FontStyleBold : gp::FontStyleRegular, gp::UnitPixel);
        gp::SolidBrush q(toGp(c)); gp::StringFormat t(gp::StringFormatFlagsNoWrap);
        t.SetAlignment(align < 0 ? gp::StringAlignmentNear : align ? gp::StringAlignmentFar : gp::StringAlignmentCenter);
        t.SetLineAlignment(gp::StringAlignmentCenter); t.SetTrimming(gp::StringTrimmingEllipsisCharacter);
        const std::wstring u = toWide(s);
        if (!align) { gp::RectF r; g.MeasureString(u.c_str(), (int)u.size(), &font, gp::PointF(0, 0), &r); if (r.Width > w) { drawText(s, x, y, w, h, size*std::min(.97, w/r.Width), c, 0, bold); return; } }
        g.DrawString(u.c_str(), (int)u.size(), &font, gp::RectF((float)x, (float)y, (float)w, (float)h), &t, &q);
    }
};

class WinHost : public Host {
    Client& client; HWND hwnd = nullptr; ULONG_PTR token = 0;
    std::unique_ptr<gp::Bitmap> back; double backScale = 0;

    double scale() const { RECT r{}; if (hwnd) GetClientRect(hwnd, &r); return std::max(.2, std::min(r.right/client.logicalW(), r.bottom/client.logicalH())); }

    void ensureBack(double s) {
        if (back && backScale == s) return;
        const int bw = std::max(1, (int)std::lround(client.logicalW()*s)), bh = std::max(1, (int)std::lround(client.logicalH()*s));
        back = std::make_unique<gp::Bitmap>(bw, bh, PixelFormat32bppPARGB);
        gp::Graphics g(back.get()); g.SetSmoothingMode(gp::SmoothingModeAntiAlias); g.SetInterpolationMode(gp::InterpolationModeHighQualityBicubic); g.SetPixelOffsetMode(gp::PixelOffsetModeHighQuality); g.SetTextRenderingHint(gp::TextRenderingHintAntiAlias);
        g.ScaleTransform((float)s, (float)s);
        WinCanvas c(g, bw, bh); client.paintBack(c, s); backScale = s;
    }

    static HMENU buildMenu(const std::vector<MenuItem>& items) {
        HMENU m = CreatePopupMenu();
        auto label = [](std::string s) { for (size_t at = 0; (at = s.find('&', at)) != std::string::npos; at += 2) s.insert(at, 1, '&'); return toWide(s); };
        for (const auto& it : items) {
            if (it.separator) { AppendMenuW(m, MF_SEPARATOR, 0, nullptr); continue; }
            if (!it.sub.empty()) { HMENU sub = buildMenu(it.sub); AppendMenuW(m, MF_POPUP|(it.checked ? MF_CHECKED : 0)|(it.enabled ? 0 : MF_GRAYED), (UINT_PTR)sub, label(it.label).c_str()); }
            else AppendMenuW(m, MF_STRING|(it.checked ? MF_CHECKED : 0)|(it.enabled ? 0 : MF_GRAYED), (UINT_PTR)it.id, label(it.label).c_str());
        }
        return m;
    }

    LRESULT on(UINT m, WPARAM w, LPARAM l) {
        const double s = m == WM_MOUSEMOVE || m == WM_LBUTTONDOWN || m == WM_LBUTTONDBLCLK ? scale() : 1, x = GET_X_LPARAM(l)/s, y = GET_Y_LPARAM(l)/s;
        switch (m) {
        case WM_ERASEBKGND: return 1;
        case WM_TIMER: client.onTimer(); return 0;
        case WM_PAINT: {
            PAINTSTRUCT p; HDC d = BeginPaint(hwnd, &p); RECT r; GetClientRect(hwnd, &r);
            if (r.right > 0 && r.bottom > 0) {
                HDC c = CreateCompatibleDC(d); HBITMAP h = CreateCompatibleBitmap(d, r.right, r.bottom); HGDIOBJ o = SelectObject(c, h);
                {
                    gp::Graphics g(c); g.Clear(toGp(rgb(38, 38, 41)));
                    const double z = scale(); ensureBack(z);
                    g.DrawImage(back.get(), 0, 0, (int)back->GetWidth(), (int)back->GetHeight());
                    g.SetSmoothingMode(gp::SmoothingModeAntiAlias); g.SetPixelOffsetMode(gp::PixelOffsetModeHighQuality); g.SetTextRenderingHint(gp::TextRenderingHintAntiAlias); g.ScaleTransform((float)z, (float)z);
                    WinCanvas wc(g, r.right, r.bottom); client.paintFront(wc, z);
                }
                BitBlt(d, 0, 0, r.right, r.bottom, c, 0, 0, SRCCOPY); SelectObject(c, o); DeleteObject(h); DeleteDC(c);
            }
            EndPaint(hwnd, &p); return 0;
        }
        case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK:
            SetFocus(hwnd); client.onMouseDown(x, y, m == WM_LBUTTONDBLCLK); return 0;
        case WM_MOUSEMOVE: {
            TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, hwnd, 0}; TrackMouseEvent(&t);
            client.onMouseMove(x, y, (w&MK_SHIFT) != 0); return 0;
        }
        case WM_MOUSELEAVE: client.onMouseLeave(); return 0;
        case WM_LBUTTONUP: client.onMouseUp(); return 0;
        case WM_CAPTURECHANGED: if ((HWND)l != hwnd) client.onCaptureLost(); return 0;
        case WM_MOUSEWHEEL: {
            POINT q{GET_X_LPARAM(l), GET_Y_LPARAM(l)}; ScreenToClient(hwnd, &q); const double z = scale();
            client.onWheel(q.x/z, q.y/z, GET_WHEEL_DELTA_WPARAM(w)/120., (w&MK_SHIFT) != 0); return 0;
        }
        }
        return DefWindowProcW(hwnd, m, w, l);
    }
    static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
        if (m == WM_NCCREATE) SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)l)->lpCreateParams);
        WinHost* v = (WinHost*)GetWindowLongPtrW(h, GWLP_USERDATA);
        if (m == WM_NCDESTROY && v) { v->hwnd = nullptr; SetWindowLongPtrW(h, GWLP_USERDATA, 0); }
        return v && v->hwnd ? v->on(m, w, l) : DefWindowProcW(h, m, w, l);
    }

public:
    explicit WinHost(Client& c) : client(c) { gp::GdiplusStartupInput i; gp::GdiplusStartup(&token, &i, nullptr); }
    ~WinHost() override { detach(); back.reset(); gp::GdiplusShutdown(token); }
    double defaultScale() const override { return GetDpiForSystem()/96.; }
    std::unique_ptr<Image> loadImage(const std::string& d) override {
        HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, d.size()); if (!h) return nullptr;
        memcpy(GlobalLock(h), d.data(), d.size()); GlobalUnlock(h);
        IStream* s = nullptr; if (CreateStreamOnHGlobal(h, TRUE, &s) != S_OK) { GlobalFree(h); return nullptr; }
        std::unique_ptr<gp::Bitmap> out;
        {
            gp::Bitmap raw(s);
            if (raw.GetLastStatus() == gp::Ok && raw.GetWidth() > 0) {
                const int w = std::min(1400, (int)raw.GetWidth()), q = int(double(w)*raw.GetHeight()/raw.GetWidth());
                out = std::make_unique<gp::Bitmap>(w, q, PixelFormat32bppPARGB);
                gp::Graphics g(out.get()); g.SetInterpolationMode(gp::InterpolationModeHighQualityBicubic); g.SetPixelOffsetMode(gp::PixelOffsetModeHighQuality); g.DrawImage(&raw, 0, 0, w, q);
            }
        }
        s->Release(); return out ? std::make_unique<WinImage>(std::move(out)) : nullptr;
    }
    bool attach(void* parent, uint32_t w, uint32_t h) override {
        static bool known = false;
        if (!known) { WNDCLASSEXW c{sizeof c}; c.style = CS_DBLCLKS; c.lpfnWndProc = proc; c.hInstance = thisModule(); c.hCursor = LoadCursorW(nullptr, (LPCWSTR)IDC_HAND); c.lpszClassName = L"PcbstuffPedalBox"; known = RegisterClassExW(&c) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS; }
        HWND n = CreateWindowExW(0, L"PcbstuffPedalBox", L"Pedal Box", WS_CHILD|WS_VISIBLE, 0, 0, (int)w, (int)h, (HWND)parent, nullptr, thisModule(), this); if (!n) return false;
        hwnd = n; SetTimer(n, 1, 30, nullptr); InvalidateRect(n, nullptr, FALSE); return true;
    }
    void detach() override { if (hwnd) { DestroyWindow(hwnd); hwnd = nullptr; } }
    bool attached() const override { return hwnd != nullptr; }
    void resize(uint32_t w, uint32_t h) override { if (hwnd) { SetWindowPos(hwnd, nullptr, 0, 0, (int)w, (int)h, SWP_NOZORDER|SWP_NOMOVE|SWP_NOACTIVATE); InvalidateRect(hwnd, nullptr, FALSE); } }
    void setVisible(bool y) override { if (hwnd) ShowWindow(hwnd, y ? SW_SHOWNA : SW_HIDE); }
    void invalidate() override { if (hwnd) InvalidateRect(hwnd, nullptr, FALSE); }
    void invalidateBack() override { back.reset(); }
    void clientSize(int& w, int& h) const override { RECT r{}; if (hwnd) GetClientRect(hwnd, &r); w = r.right; h = r.bottom; }
    void setCapture(bool on) override { if (on) { if (hwnd) SetCapture(hwnd); } else ReleaseCapture(); }
    int popupMenu(const std::vector<MenuItem>& items, double x, double y, bool alignRight, bool alignBottom) override {
        if (!hwnd) return 0;
        HMENU m = buildMenu(items); const double s = scale(); POINT at{(LONG)(x*s), (LONG)(y*s)}; ClientToScreen(hwnd, &at);
        const HWND w = hwnd; UINT flags = TPM_RETURNCMD|TPM_NONOTIFY;
        if (alignRight) flags |= TPM_RIGHTALIGN; else flags |= TPM_LEFTALIGN;
        if (alignBottom) flags |= TPM_BOTTOMALIGN;
        const int c = TrackPopupMenu(m, flags, at.x, at.y, 0, hwnd, nullptr); DestroyMenu(m);
        return IsWindow(w) ? c : 0;
    }
};

inline const char* guiApi() { return "win32"; }
inline std::unique_ptr<Host> createHost(Client& client, const HostCallbacks&) { return std::make_unique<WinHost>(client); }
inline std::filesystem::path settingsPath() {
    wchar_t d[MAX_PATH]; const DWORD n = GetEnvironmentVariableW(L"APPDATA", d, MAX_PATH);
    return n && n < MAX_PATH ? std::filesystem::path(d)/L"Pedal Box"/L"settings.txt" : std::filesystem::path();
}
inline void openFolder(const std::filesystem::path& dir) { ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL); }
}
