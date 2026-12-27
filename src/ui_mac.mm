// macOS (Cocoa + CoreGraphics) backend for src/ui_backend.h. Compiled as Objective-C++ with -fobjc-arc.
#import <Cocoa/Cocoa.h>
#import <CoreGraphics/CoreGraphics.h>
#import <ImageIO/ImageIO.h>
#include "ui_backend.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace ui { class MacHost; }

@interface PedalBoxClapMenuTarget : NSObject
@property (nonatomic) int chosen;
- (void)pick:(NSMenuItem*)item;
@end

@implementation PedalBoxClapMenuTarget
- (void)pick:(NSMenuItem*)item { self.chosen = (int)item.tag; }
@end

@interface PedalBoxClapView : NSView {
@public
    ui::MacHost* owner;
    NSTrackingArea* tracking;
    NSTimer* timer;
}
- (void)onTick:(NSTimer*)t;
@end

namespace ui {

static CGColorSpaceRef rgbSpace() { static CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB(); return cs; }

static void setFill(CGContextRef ctx, Color c) { CGContextSetRGBFillColor(ctx, c.r/255., c.g/255., c.b/255., c.a/255.); }
static void setStroke(CGContextRef ctx, Color c) { CGContextSetRGBStrokeColor(ctx, c.r/255., c.g/255., c.b/255., c.a/255.); }

static void addRound(CGContextRef ctx, double x, double y, double w, double h, double r) {
    r = std::clamp(r, 0., std::min(w, h)*.5);
    CGPathRef p = CGPathCreateWithRoundedRect(CGRectMake(x, y, w, h), r, r, nullptr);
    CGContextAddPath(ctx, p); CGPathRelease(p);
}

static CGGradientRef makeGrad(Color a, Color b) {
    const CGFloat comps[8] = {a.r/255., a.g/255., a.b/255., a.a/255., b.r/255., b.g/255., b.b/255., b.a/255.};
    const CGFloat locs[2] = {0., 1.};
    return CGGradientCreateWithColorComponents(rgbSpace(), comps, locs, 2);
}

struct MacImage : Image {
    CGImageRef img = nullptr;
    explicit MacImage(CGImageRef i) : img(i) {}
    ~MacImage() override { if (img) CGImageRelease(img); }
    int width() const override { return img ? (int)CGImageGetWidth(img) : 0; }
    int height() const override { return img ? (int)CGImageGetHeight(img) : 0; }
};

struct MacCanvas : Canvas {
    CGContextRef ctx;
    explicit MacCanvas(CGContextRef c) : ctx(c) {}
    void clear(Color c) override {
        const CGRect b = CGContextGetClipBoundingBox(ctx);
        setFill(ctx, c); CGContextFillRect(ctx, b);
    }
    void save() override { CGContextSaveGState(ctx); }
    void restore() override { CGContextRestoreGState(ctx); }
    void translate(double x, double y) override { CGContextTranslateCTM(ctx, x, y); }
    void rotate(double deg) override { CGContextRotateCTM(ctx, deg*3.14159265358979323846/180.); }
    void fillRect(double x, double y, double w, double h, Color c) override { setFill(ctx, c); CGContextFillRect(ctx, CGRectMake(x, y, w, h)); }
    void fillRectGradV(double x, double y, double w, double h, Color top, Color bottom) override {
        CGContextSaveGState(ctx); CGContextClipToRect(ctx, CGRectMake(x, y, w, h));
        CGGradientRef g = makeGrad(top, bottom);
        CGContextDrawLinearGradient(ctx, g, CGPointMake(0, y-1), CGPointMake(0, y+h+1), kCGGradientDrawsBeforeStartLocation|kCGGradientDrawsAfterEndLocation);
        CGGradientRelease(g); CGContextRestoreGState(ctx);
    }
    void fillRoundRect(double x, double y, double w, double h, double r, Color c) override {
        addRound(ctx, x, y, w, h, r); setFill(ctx, c); CGContextFillPath(ctx);
    }
    void strokeRoundRect(double x, double y, double w, double h, double r, Color c, double wLine) override {
        addRound(ctx, x, y, w, h, r); setStroke(ctx, c); CGContextSetLineWidth(ctx, wLine); CGContextStrokePath(ctx);
    }
    void fillRoundRectGradV(double x, double y, double w, double h, double r, Color top, Color bottom) override {
        CGContextSaveGState(ctx); addRound(ctx, x, y, w, h, r); CGContextClip(ctx);
        CGGradientRef g = makeGrad(top, bottom);
        CGContextDrawLinearGradient(ctx, g, CGPointMake(0, y), CGPointMake(0, y+h), kCGGradientDrawsBeforeStartLocation|kCGGradientDrawsAfterEndLocation);
        CGGradientRelease(g); CGContextRestoreGState(ctx);
    }
    void fillRoundRectImage(double x, double y, double w, double h, double r, const Image& img, double) override {
        const auto& mi = static_cast<const MacImage&>(img); if (!mi.img) return;
        CGContextSaveGState(ctx); addRound(ctx, x, y, w, h, r); CGContextClip(ctx);
        CGContextTranslateCTM(ctx, 0, y+h); CGContextScaleCTM(ctx, 1, -1);
        CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
        CGContextDrawImage(ctx, CGRectMake(x-1, -1, w+2, h+2), mi.img);
        CGContextRestoreGState(ctx);
    }
    void fillDisc(double x, double y, double r, Color c) override { setFill(ctx, c); CGContextFillEllipseInRect(ctx, CGRectMake(x-r, y-r, 2*r, 2*r)); }
    void strokeRing(double x, double y, double r, Color c, double wLine) override { setStroke(ctx, c); CGContextSetLineWidth(ctx, wLine); CGContextStrokeEllipseInRect(ctx, CGRectMake(x-r, y-r, 2*r, 2*r)); }
    void fillLitDisc(double x, double y, double r, Color middle, Color edge, double up) override {
        CGContextSaveGState(ctx); CGContextAddEllipseInRect(ctx, CGRectMake(x-r, y-r, 2*r, 2*r)); CGContextClip(ctx);
        CGGradientRef g = makeGrad(middle, edge);
        CGContextDrawRadialGradient(ctx, g, CGPointMake(x-up*r*.7, y-up*r), 0, CGPointMake(x, y), r, kCGGradientDrawsAfterEndLocation);
        CGGradientRelease(g); CGContextRestoreGState(ctx);
    }
    void drawLine(double x1, double y1, double x2, double y2, Color c, double wLine, bool roundCap) override {
        setStroke(ctx, c); CGContextSetLineWidth(ctx, wLine);
        CGContextSetLineCap(ctx, roundCap ? kCGLineCapRound : kCGLineCapButt);
        CGContextBeginPath(ctx); CGContextMoveToPoint(ctx, x1, y1); CGContextAddLineToPoint(ctx, x2, y2); CGContextStrokePath(ctx);
    }
    void drawText(const std::string& s, double x, double y, double w, double h, double size, Color c, int align, bool bold) override {
        @autoreleasepool {
            NSString* ns = [NSString stringWithUTF8String:s.c_str()]; if (!ns) ns = @"";
            NSFont* font = [NSFont systemFontOfSize:(CGFloat)size weight:bold ? NSFontWeightBold : NSFontWeightRegular];
            NSMutableParagraphStyle* para = [[NSMutableParagraphStyle alloc] init];
            para.alignment = align < 0 ? NSTextAlignmentLeft : align > 0 ? NSTextAlignmentRight : NSTextAlignmentCenter;
            para.lineBreakMode = NSLineBreakByTruncatingTail;
            NSColor* col = [NSColor colorWithSRGBRed:c.r/255. green:c.g/255. blue:c.b/255. alpha:c.a/255.];
            NSDictionary* attrs = @{NSFontAttributeName: font, NSForegroundColorAttributeName: col, NSParagraphStyleAttributeName: para};
            NSAttributedString* attr = [[NSAttributedString alloc] initWithString:ns attributes:attrs];
            const NSSize sz = [attr size];
            if (!align && sz.width > w && w > 1. && size > 2.) { drawText(s, x, y, w, h, size*std::min(.97, w/sz.width), c, 0, bold); return; }
            NSGraphicsContext* ngc = [NSGraphicsContext graphicsContextWithCGContext:ctx flipped:YES];
            [NSGraphicsContext saveGraphicsState]; [NSGraphicsContext setCurrentContext:ngc];
            [attr drawInRect:NSMakeRect(x, y+(h-sz.height)*.5, w, sz.height+2)];
            [NSGraphicsContext restoreGraphicsState];
        }
    }
};

class MacHost : public Host {
    Client& client; PedalBoxClapView* view = nil;
    CGImageRef backImg = nullptr; double backScale = 0, backBacking = 0;

    static NSMenu* buildMenu(const std::vector<MenuItem>& items, PedalBoxClapMenuTarget* target) {
        NSMenu* m = [[NSMenu alloc] initWithTitle:@""]; m.autoenablesItems = NO;
        for (const auto& it : items) {
            if (it.separator) { [m addItem:[NSMenuItem separatorItem]]; continue; }
            NSString* title = [NSString stringWithUTF8String:it.label.c_str()]; if (!title) title = @"";
            NSMenuItem* mi = [[NSMenuItem alloc] initWithTitle:title action:it.sub.empty() && it.enabled && it.id > 0 ? @selector(pick:) : nil keyEquivalent:@""];
            mi.target = target; mi.tag = it.id; mi.enabled = it.enabled; mi.state = it.checked ? NSControlStateValueOn : NSControlStateValueOff;
            if (!it.sub.empty()) mi.submenu = buildMenu(it.sub, target);
            [m addItem:mi];
        }
        return m;
    }

    void dropBack() { if (backImg) { CGImageRelease(backImg); backImg = nullptr; } }

    void ensureBack(double s, double backing) {
        if (backImg && backScale == s && backBacking == backing) return;
        dropBack();
        const int bw = std::max(1, (int)std::lround(client.logicalW()*s*backing));
        const int bh = std::max(1, (int)std::lround(client.logicalH()*s*backing));
        CGContextRef bc = CGBitmapContextCreate(nullptr, bw, bh, 8, bw*4, rgbSpace(), (uint32_t)kCGImageAlphaPremultipliedFirst|(uint32_t)kCGBitmapByteOrder32Little);
        if (!bc) return;
        CGContextSetAllowsAntialiasing(bc, true); CGContextSetShouldAntialias(bc, true);
        CGContextTranslateCTM(bc, 0, bh); CGContextScaleCTM(bc, s*backing, -s*backing);
        MacCanvas mc(bc); client.paintBack(mc, s);
        backImg = CGBitmapContextCreateImage(bc); CGContextRelease(bc);
        backScale = s; backBacking = backing;
    }

public:
    explicit MacHost(Client& c) : client(c) {}
    ~MacHost() override { detach(); dropBack(); }

    double viewScale() const {
        if (!view) return 1.;
        const NSRect b = view.bounds;
        return std::max(.2, std::min(b.size.width/client.logicalW(), b.size.height/client.logicalH()));
    }

    void draw(CGContextRef ctx) {
        const NSRect b = view.bounds;
        const double backing = view.window ? std::max(1., (double)view.window.backingScaleFactor) : 2.;
        const double s = viewScale();
        setFill(ctx, rgb(38, 38, 41)); CGContextFillRect(ctx, b);
        ensureBack(s, backing);
        if (backImg) {
            const double w = client.logicalW()*s, h = client.logicalH()*s;
            CGContextSaveGState(ctx); CGContextTranslateCTM(ctx, 0, h); CGContextScaleCTM(ctx, 1, -1);
            CGContextDrawImage(ctx, CGRectMake(0, 0, w, h), backImg);
            CGContextRestoreGState(ctx);
        }
        CGContextSaveGState(ctx); CGContextScaleCTM(ctx, s, s);
        MacCanvas mc(ctx); client.paintFront(mc, s);
        CGContextRestoreGState(ctx);
    }

    Client& getClient() { return client; }

    double defaultScale() const override { return 1.; }                     // Cocoa sizes are in logical points; Retina backing is automatic
    std::unique_ptr<Image> loadImage(const std::string& d) override {
        CFDataRef data = CFDataCreate(nullptr, (const UInt8*)d.data(), (CFIndex)d.size()); if (!data) return nullptr;
        CGImageSourceRef src = CGImageSourceCreateWithData(data, nullptr); CFRelease(data); if (!src) return nullptr;
        CGImageRef raw = CGImageSourceCreateImageAtIndex(src, 0, nullptr); CFRelease(src); if (!raw) return nullptr;
        const size_t rw = CGImageGetWidth(raw), rh = CGImageGetHeight(raw);
        if (rw == 0 || rh == 0) { CGImageRelease(raw); return nullptr; }
        const size_t w = std::min<size_t>(1400, rw), h = std::max<size_t>(1, (size_t)std::lround(double(w)*rh/rw));
        CGContextRef c = CGBitmapContextCreate(nullptr, w, h, 8, w*4, rgbSpace(), (uint32_t)kCGImageAlphaPremultipliedFirst|(uint32_t)kCGBitmapByteOrder32Little);
        if (!c) { CGImageRelease(raw); return nullptr; }
        CGContextSetInterpolationQuality(c, kCGInterpolationHigh);
        CGContextDrawImage(c, CGRectMake(0, 0, w, h), raw); CGImageRelease(raw);
        CGImageRef scaled = CGBitmapContextCreateImage(c); CGContextRelease(c);
        return scaled ? std::make_unique<MacImage>(scaled) : nullptr;
    }
    bool attach(void* parent, uint32_t w, uint32_t h) override {
        NSView* p = (__bridge NSView*)parent; if (!p) return false;
        detach();
        view = [[PedalBoxClapView alloc] initWithFrame:NSMakeRect(0, 0, w, h)];
        view->owner = this;
        view.autoresizingMask = NSViewWidthSizable|NSViewHeightSizable;
        [p addSubview:view];
        view->timer = [NSTimer timerWithTimeInterval:0.03 target:view selector:@selector(onTick:) userInfo:nil repeats:YES];
        [[NSRunLoop mainRunLoop] addTimer:view->timer forMode:NSRunLoopCommonModes];
        view.needsDisplay = YES;
        return true;
    }
    void detach() override {
        if (!view) return;
        if (view->timer) { [view->timer invalidate]; view->timer = nil; }
        view->owner = nullptr; [view removeFromSuperview]; view = nil;
    }
    bool attached() const override { return view != nil; }
    void resize(uint32_t w, uint32_t h) override { if (view) { [view setFrameSize:NSMakeSize(w, h)]; view.needsDisplay = YES; } }
    void setVisible(bool y) override { if (view) view.hidden = !y; }
    void invalidate() override { if (view) view.needsDisplay = YES; }
    void invalidateBack() override { dropBack(); }
    void clientSize(int& w, int& h) const override {
        if (!view) { w = h = 0; return; }
        const NSRect b = view.bounds; w = (int)std::lround(b.size.width); h = (int)std::lround(b.size.height);
    }
    void setCapture(bool) override {}                                      // Cocoa delivers mouseDragged:/mouseUp: to the view that got mouseDown:
    int popupMenu(const std::vector<MenuItem>& items, double x, double y, bool alignRight, bool alignBottom) override {
        if (!view) return 0;
        PedalBoxClapMenuTarget* target = [[PedalBoxClapMenuTarget alloc] init];
        NSMenu* m = buildMenu(items, target);
        const double s = viewScale(); NSPoint pt = NSMakePoint(x*s, y*s);
        [m update]; const NSSize sz = m.size; if (alignRight) pt.x -= sz.width; if (alignBottom) pt.y -= sz.height;
        __weak PedalBoxClapView* weakView = view;
        [m popUpMenuPositioningItem:nil atLocation:pt inView:view];
        PedalBoxClapView* still = weakView;                                // the host may have closed the window while the menu was open
        return still && still->owner ? target.chosen : 0;
    }
};

const char* guiApi() { return "cocoa"; }
std::unique_ptr<Host> createHost(Client& client, const HostCallbacks&) { return std::make_unique<MacHost>(client); }
std::filesystem::path settingsPath() {
    const char* home = std::getenv("HOME");
    return home && *home ? std::filesystem::path(home)/"Library"/"Application Support"/"Pedal Box"/"settings.txt" : std::filesystem::path();
}
void openFolder(const std::filesystem::path& dir) {
    @autoreleasepool {
        const auto s = dir.u8string();
        NSString* path = [[NSString alloc] initWithBytes:s.data() length:s.size() encoding:NSUTF8StringEncoding];
        if (path) [[NSWorkspace sharedWorkspace] openURL:[NSURL fileURLWithPath:path]];
    }
}
}

@implementation PedalBoxClapView
- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent*)event { (void)event; return YES; }
- (void)resetCursorRects { [self addCursorRect:self.bounds cursor:[NSCursor pointingHandCursor]]; }
- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    if (tracking) [self removeTrackingArea:tracking];
    tracking = [[NSTrackingArea alloc] initWithRect:self.bounds options:NSTrackingMouseMoved|NSTrackingMouseEnteredAndExited|NSTrackingActiveAlways|NSTrackingInVisibleRect owner:self userInfo:nil];
    [self addTrackingArea:tracking];
}
- (void)onTick:(NSTimer*)t { (void)t; if (owner) owner->getClient().onTimer(); }
- (void)drawRect:(NSRect)dirty {
    (void)dirty; if (!owner) return;
    CGContextRef ctx = [[NSGraphicsContext currentContext] CGContext];
    if (ctx) owner->draw(ctx);
}
- (void)mouseDown:(NSEvent*)e {
    if (!owner) return;
    [self.window makeFirstResponder:self];
    const NSPoint p = [self convertPoint:e.locationInWindow fromView:nil]; const double s = owner->viewScale();
    owner->getClient().onMouseDown(p.x/s, p.y/s, e.clickCount >= 2);
}
- (void)mouseDragged:(NSEvent*)e {
    if (!owner) return;
    const NSPoint p = [self convertPoint:e.locationInWindow fromView:nil]; const double s = owner->viewScale();
    owner->getClient().onMouseMove(p.x/s, p.y/s, (e.modifierFlags & NSEventModifierFlagShift) != 0);
}
- (void)mouseMoved:(NSEvent*)e {
    if (!owner) return;
    const NSPoint p = [self convertPoint:e.locationInWindow fromView:nil]; const double s = owner->viewScale();
    owner->getClient().onMouseMove(p.x/s, p.y/s, (e.modifierFlags & NSEventModifierFlagShift) != 0);
}
- (void)mouseUp:(NSEvent*)e { (void)e; if (owner) owner->getClient().onMouseUp(); }
- (void)mouseExited:(NSEvent*)e { (void)e; if (owner) owner->getClient().onMouseLeave(); }
- (void)scrollWheel:(NSEvent*)e {
    if (!owner) return;
    const NSPoint p = [self convertPoint:e.locationInWindow fromView:nil]; const double s = owner->viewScale();
    const double dy = e.hasPreciseScrollingDeltas ? e.scrollingDeltaY/24. : e.scrollingDeltaY;
    if (dy != 0.) owner->getClient().onWheel(p.x/s, p.y/s, dy, (e.modifierFlags & NSEventModifierFlagShift) != 0);
}
@end
