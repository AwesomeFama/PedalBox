// The small surface each OS UI backend (Win32, Cocoa, X11) implements so src/ui.h can be written once.
#pragma once
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace ui {
struct Color { uint8_t r, g, b, a = 255; };
inline Color rgb(int r, int g, int b, int a = 255) { return {(uint8_t)r, (uint8_t)g, (uint8_t)b, (uint8_t)a}; }

struct MenuItem {
    std::string label;
    int id = 0;                                                            // > 0: command returned by popupMenu; 0: disabled line or submenu
    bool checked = false, enabled = true, separator = false;
    std::vector<MenuItem> sub;
};

struct Image {
    virtual ~Image() = default;
    virtual int width() const = 0;
    virtual int height() const = 0;
};

struct Canvas {
    virtual ~Canvas() = default;
    virtual void clear(Color c) = 0;
    virtual void save() = 0;
    virtual void restore() = 0;
    virtual void translate(double x, double y) = 0;
    virtual void rotate(double deg) = 0;
    virtual void fillRect(double x, double y, double w, double h, Color c) = 0;
    virtual void fillRectGradV(double x, double y, double w, double h, Color top, Color bottom) = 0;
    virtual void fillRoundRect(double x, double y, double w, double h, double r, Color c) = 0;
    virtual void strokeRoundRect(double x, double y, double w, double h, double r, Color c, double wLine) = 0;
    virtual void fillRoundRectGradV(double x, double y, double w, double h, double r, Color top, Color bottom) = 0;
    virtual void fillRoundRectImage(double x, double y, double w, double h, double r, const Image& img, double scale) = 0;
    virtual void fillDisc(double x, double y, double r, Color c) = 0;
    virtual void strokeRing(double x, double y, double r, Color c, double wLine) = 0;
    virtual void fillLitDisc(double x, double y, double r, Color middle, Color edge, double up = .45) = 0;
    virtual void drawLine(double x1, double y1, double x2, double y2, Color c, double wLine, bool roundCap = false) = 0;
    virtual void drawText(const std::string& s, double x, double y, double w, double h, double size, Color c, int align = 0, bool bold = false) = 0;
};

struct Client {
    virtual ~Client() = default;
    virtual double logicalW() const = 0;
    virtual double logicalH() const = 0;
    virtual void paintBack(Canvas& g, double scale) = 0;
    virtual void paintFront(Canvas& g, double scale) = 0;
    virtual void onMouseDown(double x, double y, bool dblClick) = 0;
    virtual void onMouseMove(double x, double y, bool shift) = 0;
    virtual void onMouseUp() = 0;
    virtual void onMouseLeave() = 0;
    virtual void onCaptureLost() = 0;
    virtual void onWheel(double x, double y, double steps, bool shift) = 0;
    virtual void onTimer() = 0;
};

struct HostCallbacks {
    const void* host = nullptr;
    bool (*registerFd)(const void*, int, uint32_t) = nullptr;
    bool (*unregisterFd)(const void*, int) = nullptr;
    bool (*registerTimer)(const void*, uint32_t, uint32_t*) = nullptr;
    bool (*unregisterTimer)(const void*, uint32_t) = nullptr;
};

struct Host {
    virtual ~Host() = default;
    virtual double defaultScale() const = 0;
    virtual std::unique_ptr<Image> loadImage(const std::string& pngBytes) = 0;
    virtual bool attach(void* parent, uint32_t w, uint32_t h) = 0;
    virtual void detach() = 0;
    virtual bool attached() const = 0;
    virtual void resize(uint32_t w, uint32_t h) = 0;
    virtual void setVisible(bool y) = 0;
    virtual void invalidate() = 0;
    virtual void invalidateBack() = 0;
    virtual void clientSize(int& w, int& h) const = 0;
    virtual void setCapture(bool on) = 0;
    virtual int popupMenu(const std::vector<MenuItem>& items, double x, double y, bool alignRight = false, bool alignBottom = false) = 0;
    virtual void onFd(int fd, uint32_t flags) {}
    virtual void onHostTimer(uint32_t id) {}
};

const char* guiApi();
std::unique_ptr<Host> createHost(Client& client, const HostCallbacks& cb);
std::filesystem::path settingsPath();
void openFolder(const std::filesystem::path& dir);
}
