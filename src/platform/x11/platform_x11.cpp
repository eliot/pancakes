// X11 platform backend for Pancakes (Linux, FreeBSD, etc.).
//
// Drawing: we paint into an XImage-backed offscreen buffer using a tiny
// software rasterizer for filled and rounded rects, then PutImage to the
// window each frame. Text uses Xft (Freetype) drawn directly on the window
// after the buffer blit, since mixing Xft with PutImage on a Pixmap is the
// stable approach.
//
// Actually, simplest portable approach: draw everything via XRender + Xft
// directly on the window with double-buffering via XdbeBackBuffer.
// But XRender requires libXrender; to keep deps minimal we use core X
// for rectangles and Xft for text, double-buffering via a Pixmap.

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/cursorfont.h>
#include <X11/keysym.h>
#include <X11/Xft/Xft.h>
#include <X11/extensions/Xrender.h>

#include <cstdlib>
#include <cstring>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <pwd.h>
#include <queue>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <vector>
#include <chrono>
#include <thread>

#include "../platform.h"
#include "../platform_internal.h"

// Some headers define `None`/`Status`/`Bool`. We push and pop them around our
// includes to avoid clashes — but our headers don't conflict, so just leave it.

namespace {

class X11Platform;
class X11Window;

X11Platform* g_plat = nullptr;

// =============================================================================
// Drawing context backed by Xrender Picture for blending and Xft for text.
// =============================================================================

class X11DrawContext final : public pancakes::DrawContext {
public:
    X11DrawContext(Display* dpy, Drawable target, GC gc,
                   XftDraw* xft, Visual* vis, Colormap cm,
                   int width, int height)
        : dpy_(dpy), target_(target), gc_(gc),
          xft_(xft), vis_(vis), cm_(cm),
          width_(width), height_(height) {
        // Xrender picture for the target — used for alpha blends.
        XRenderPictFormat* fmt = XRenderFindVisualFormat(dpy, vis);
        target_pic_ = XRenderCreatePicture(dpy, target, fmt, 0, nullptr);
        clip_stack_.push_back({0, 0, (float)width, (float)height});
        translate_stack_.push_back({0, 0});
    }
    ~X11DrawContext() override {
        if (target_pic_) XRenderFreePicture(dpy_, target_pic_);
    }

    void push_clip(const pancakes::Rect& r) override {
        // Intersect with current clip.
        pancakes::Rect cur = clip_stack_.back();
        // Translate r by current translate.
        auto t = translate_stack_.back();
        pancakes::Rect rr = {r.x + t.x, r.y + t.y, r.w, r.h};
        clip_stack_.push_back(cur.intersect(rr));
        apply_clip();
    }
    void pop_clip() override {
        if (clip_stack_.size() > 1) clip_stack_.pop_back();
        apply_clip();
    }
    void push_translate(float dx, float dy) override {
        auto t = translate_stack_.back();
        translate_stack_.push_back({t.x + dx, t.y + dy});
    }
    void pop_translate() override {
        if (translate_stack_.size() > 1) translate_stack_.pop_back();
    }

    void fill_rect(const pancakes::Rect& r, pancakes::Color c) override {
        if (c.a == 0) return;
        pancakes::Rect dr = device_rect(r);
        pancakes::Rect cr = dr.intersect(clip_stack_.back());
        if (cr.w <= 0 || cr.h <= 0) return;
        if (c.a == 255) {
            unsigned long pixel = pack_rgb(c);
            XSetForeground(dpy_, gc_, pixel);
            XFillRectangle(dpy_, target_, gc_,
                           (int)cr.x, (int)cr.y,
                           (unsigned)cr.w, (unsigned)cr.h);
        } else {
            XRenderColor rc = to_xrender(c);
            XRenderFillRectangle(dpy_, PictOpOver, target_pic_, &rc,
                                 (int)cr.x, (int)cr.y,
                                 (unsigned)cr.w, (unsigned)cr.h);
        }
    }
    void stroke_rect(const pancakes::Rect& r, pancakes::Color c, float w) override {
        if (c.a == 0) return;
        // Approximate as four filled bars to keep behavior identical regardless
        // of GC line attributes.
        fill_rect({r.x, r.y, r.w, w}, c);
        fill_rect({r.x, r.y + r.h - w, r.w, w}, c);
        fill_rect({r.x, r.y + w, w, r.h - 2 * w}, c);
        fill_rect({r.x + r.w - w, r.y + w, w, r.h - 2 * w}, c);
    }
    void fill_rounded_rect(const pancakes::Rect& r, float radius,
                           pancakes::Color c) override {
        if (c.a == 0) return;
        if (radius < 0.5f) { fill_rect(r, c); return; }
        // Body.
        fill_rect({r.x + radius, r.y, r.w - 2 * radius, r.h}, c);
        fill_rect({r.x, r.y + radius, radius, r.h - 2 * radius}, c);
        fill_rect({r.x + r.w - radius, r.y + radius, radius, r.h - 2 * radius}, c);
        // Corners via overlapping filled circles (approximate as filled arcs).
        draw_corner(r.x + radius, r.y + radius, radius, c);
        draw_corner(r.x + r.w - radius, r.y + radius, radius, c);
        draw_corner(r.x + radius, r.y + r.h - radius, radius, c);
        draw_corner(r.x + r.w - radius, r.y + r.h - radius, radius, c);
    }
    void stroke_rounded_rect(const pancakes::Rect& r, float radius,
                             pancakes::Color c, float w) override {
        // Cheap approximation: stroke the rectangle.
        stroke_rect(r, c, w);
    }
    void draw_line(float x1, float y1, float x2, float y2,
                   pancakes::Color c, float w) override {
        if (c.a == 0) return;
        unsigned long pixel = pack_rgb(c);
        XSetForeground(dpy_, gc_, pixel);
        XSetLineAttributes(dpy_, gc_, (unsigned)std::max(1, (int)w),
                           LineSolid, CapButt, JoinMiter);
        auto t = translate_stack_.back();
        XDrawLine(dpy_, target_, gc_,
                  (int)(x1 + t.x), (int)(y1 + t.y),
                  (int)(x2 + t.x), (int)(y2 + t.y));
    }

    void draw_text(const std::string& text, float x, float y,
                   pancakes::Color c, float size, bool bold, bool mono) override {
        if (c.a == 0 || text.empty()) return;
        XftFont* f = font(size, bold, mono);
        XftColor xc;
        XRenderColor rc = to_xrender(c);
        XftColorAllocValue(dpy_, vis_, cm_, &rc, &xc);
        auto t = translate_stack_.back();
        XftDrawStringUtf8(xft_, &xc, f,
                          (int)(x + t.x), (int)(y + t.y),
                          (const FcChar8*)text.data(), (int)text.size());
        XftColorFree(dpy_, vis_, cm_, &xc);
    }
    float measure_text(const std::string& text, float size, bool bold, bool mono) override {
        if (text.empty()) return 0;
        XftFont* f = font(size, bold, mono);
        XGlyphInfo info;
        XftTextExtentsUtf8(dpy_, f, (const FcChar8*)text.data(),
                           (int)text.size(), &info);
        return (float)info.xOff;
    }
    float font_ascent(float size, bool mono) override {
        return (float)font(size, false, mono)->ascent;
    }
    float font_descent(float size, bool mono) override {
        return (float)font(size, false, mono)->descent;
    }
    float font_height(float size, bool mono) override {
        XftFont* f = font(size, false, mono);
        return (float)(f->ascent + f->descent);
    }

private:
    pancakes::Rect device_rect(const pancakes::Rect& r) const {
        auto t = translate_stack_.back();
        return {r.x + t.x, r.y + t.y, r.w, r.h};
    }
    static unsigned long pack_rgb(pancakes::Color c) {
        // Assumes a 24/32-bit TrueColor visual with R=high.
        return ((unsigned long)c.r << 16) |
               ((unsigned long)c.g << 8)  |
                (unsigned long)c.b;
    }
    static XRenderColor to_xrender(pancakes::Color c) {
        XRenderColor rc;
        // Premultiply alpha.
        unsigned a = c.a;
        rc.alpha = (uint16_t)(a * 257);
        rc.red   = (uint16_t)(c.r * a / 255 * 257);
        rc.green = (uint16_t)(c.g * a / 255 * 257);
        rc.blue  = (uint16_t)(c.b * a / 255 * 257);
        return rc;
    }

    void draw_corner(float cx, float cy, float radius, pancakes::Color c) {
        // Filled circle via Xrender solid fill clipped to a rect won't work
        // without polygons. Use XFillArc via core X for opaque colors.
        if (c.a == 255) {
            unsigned long pixel = pack_rgb(c);
            XSetForeground(dpy_, gc_, pixel);
            XFillArc(dpy_, target_, gc_,
                     (int)(cx - radius), (int)(cy - radius),
                     (unsigned)(radius * 2), (unsigned)(radius * 2),
                     0, 360 * 64);
        } else {
            // Approximate with a softer fill: a series of horizontal bars.
            for (int dy = -(int)radius; dy <= (int)radius; ++dy) {
                float dx = std::sqrt((float)(radius * radius - dy * dy));
                fill_rect({cx - dx, cy + dy, 2 * dx, 1}, c);
            }
        }
    }

    void apply_clip() {
        XRectangle xr;
        const auto& cr = clip_stack_.back();
        xr.x = (short)cr.x;
        xr.y = (short)cr.y;
        xr.width  = (unsigned short)std::max(0.0f, cr.w);
        xr.height = (unsigned short)std::max(0.0f, cr.h);
        XSetClipRectangles(dpy_, gc_, 0, 0, &xr, 1, Unsorted);
        XftDrawSetClipRectangles(xft_, 0, 0, &xr, 1);
        Region rgn = XCreateRegion();
        XUnionRectWithRegion(&xr, rgn, rgn);
        XRenderSetPictureClipRegion(dpy_, target_pic_, rgn);
        XDestroyRegion(rgn);
    }

    XftFont* font(float size, bool bold, bool mono) {
        struct Key { int sz; bool bold; bool mono; };
        struct Entry { Key k; XftFont* f; };
        static thread_local std::vector<Entry> cache;
        int sz = (int)std::round(size);
        for (auto& e : cache) {
            if (e.k.sz == sz && e.k.bold == bold && e.k.mono == mono)
                return e.f;
        }
        const char* family = mono ? "DejaVu Sans Mono" : "DejaVu Sans";
        FcPattern* pat = FcPatternBuild(nullptr,
            FC_FAMILY, FcTypeString, family,
            FC_PIXEL_SIZE, FcTypeDouble, (double)sz,
            FC_WEIGHT, FcTypeInteger, bold ? FC_WEIGHT_BOLD : FC_WEIGHT_REGULAR,
            (char*)0);
        FcConfigSubstitute(nullptr, pat, FcMatchPattern);
        FcDefaultSubstitute(pat);
        FcResult result;
        FcPattern* matched = FcFontMatch(nullptr, pat, &result);
        XftFont* f = XftFontOpenPattern(dpy_, matched);
        FcPatternDestroy(pat);
        if (!f) {
            // Last-ditch fallback to a generic name.
            f = XftFontOpen(dpy_, DefaultScreen(dpy_),
                            XFT_FAMILY, XftTypeString, mono ? "monospace" : "sans",
                            XFT_PIXEL_SIZE, XftTypeDouble, (double)sz,
                            (char*)0);
        }
        cache.push_back({{sz, bold, mono}, f});
        return f;
    }

    Display* dpy_;
    Drawable target_;
    GC gc_;
    XftDraw* xft_;
    Visual* vis_;
    Colormap cm_;
    Picture target_pic_ = 0;
    int width_, height_;
    std::vector<pancakes::Rect> clip_stack_;
    std::vector<pancakes::Point> translate_stack_;
};

// =============================================================================
// X11Window
// =============================================================================

class X11Window final : public pancakes::Window {
public:
    X11Window(Display* dpy, ::Window xw, Visual* vis, Colormap cm)
        : dpy_(dpy), win_(xw), vis_(vis), cm_(cm) {
        gc_ = XCreateGC(dpy_, win_, 0, nullptr);
        XWindowAttributes a;
        XGetWindowAttributes(dpy_, win_, &a);
        width_ = a.width; height_ = a.height;
        back_pix_ = XCreatePixmap(dpy_, win_, width_, height_,
                                  DefaultDepth(dpy_, DefaultScreen(dpy_)));
        xft_ = XftDrawCreate(dpy_, back_pix_, vis_, cm_);
        wm_delete_ = XInternAtom(dpy_, "WM_DELETE_WINDOW", False);
        XSetWMProtocols(dpy_, win_, &wm_delete_, 1);
    }

    ~X11Window() override {
        if (xft_) XftDrawDestroy(xft_);
        if (back_pix_) XFreePixmap(dpy_, back_pix_);
        if (gc_) XFreeGC(dpy_, gc_);
        if (win_) XDestroyWindow(dpy_, win_);
    }

    void show() override {
        XMapRaised(dpy_, win_);
        XFlush(dpy_);
    }
    void close() override { /* deferred to event loop */ }
    void invalidate() override { needs_paint_ = true; }
    void invalidate_rect(const pancakes::Rect&) override { needs_paint_ = true; }
    void set_title(const std::string& t) override {
        XStoreName(dpy_, win_, t.c_str());
    }
    pancakes::Size content_size() const override {
        return {(float)width_, (float)height_};
    }
    float scale_factor() const override { return 1.0f; }
    void set_cursor(pancakes::CursorType c) override {
        if (c == cursor_kind_) return;
        cursor_kind_ = c;
        unsigned int shape = XC_left_ptr;
        switch (c) {
            case pancakes::CursorType::Pointer: shape = XC_hand2; break;
            case pancakes::CursorType::IBeam:   shape = XC_xterm; break;
            case pancakes::CursorType::ResizeHorizontal: shape = XC_sb_h_double_arrow; break;
            case pancakes::CursorType::ResizeVertical:   shape = XC_sb_v_double_arrow; break;
            default: break;
        }
        if (cursor_) XFreeCursor(dpy_, cursor_);
        cursor_ = XCreateFontCursor(dpy_, shape);
        XDefineCursor(dpy_, win_, cursor_);
    }
    void capture_mouse() override {}
    void release_mouse() override {}
    void set_delegate(pancakes::WindowDelegate* d) override { delegate_ = d; }
    pancakes::WindowDelegate* delegate() const { return delegate_; }

    void set_clipboard_text(const std::string& utf8) override {
        clipboard_text_ = utf8;
        Atom clipboard = XInternAtom(dpy_, "CLIPBOARD", False);
        XSetSelectionOwner(dpy_, clipboard, win_, CurrentTime);
        XSetSelectionOwner(dpy_, XA_PRIMARY, win_, CurrentTime);
    }
    std::string get_clipboard_text() override {
        Atom clipboard = XInternAtom(dpy_, "CLIPBOARD", False);
        Atom utf8 = XInternAtom(dpy_, "UTF8_STRING", False);
        Atom prop = XInternAtom(dpy_, "PANCAKES_CLIP", False);
        XConvertSelection(dpy_, clipboard, utf8, prop, win_, CurrentTime);
        XSync(dpy_, False);

        // Block briefly waiting for SelectionNotify.
        for (int tries = 0; tries < 50; ++tries) {
            XEvent e;
            if (XCheckTypedWindowEvent(dpy_, win_, SelectionNotify, &e)) {
                if (e.xselection.property == None) return "";
                Atom type;
                int fmt;
                unsigned long n, after;
                unsigned char* data = nullptr;
                XGetWindowProperty(dpy_, win_, prop, 0, ~0L, True,
                                   AnyPropertyType, &type, &fmt, &n, &after, &data);
                std::string out;
                if (data) {
                    out.assign((const char*)data, n);
                    XFree(data);
                }
                return out;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return "";
    }
    void schedule_timer(int delay_ms, std::function<void()> fn) override;

    ::Window xwin() const { return win_; }
    Display* display() const { return dpy_; }

    void resize(int w, int h) {
        width_ = w; height_ = h;
        XftDrawDestroy(xft_);
        XFreePixmap(dpy_, back_pix_);
        back_pix_ = XCreatePixmap(dpy_, win_, w, h,
                                  DefaultDepth(dpy_, DefaultScreen(dpy_)));
        xft_ = XftDrawCreate(dpy_, back_pix_, vis_, cm_);
        if (delegate_) delegate_->on_resize(w, h);
    }

    void paint_if_needed() {
        if (!needs_paint_ || !delegate_) return;
        needs_paint_ = false;
        // Clear backbuffer.
        XSetForeground(dpy_, gc_, BlackPixel(dpy_, DefaultScreen(dpy_)));
        XFillRectangle(dpy_, back_pix_, gc_, 0, 0, width_, height_);
        X11DrawContext ctx(dpy_, back_pix_, gc_, xft_, vis_, cm_, width_, height_);
        delegate_->on_paint(ctx, {0, 0, (float)width_, (float)height_});
        // Reset clip on gc before BLT (XCopyArea is unaffected by Xft clip).
        XSetClipMask(dpy_, gc_, None);
        XCopyArea(dpy_, back_pix_, win_, gc_, 0, 0, width_, height_, 0, 0);
        XFlush(dpy_);
    }

    bool wants_paint() const { return needs_paint_; }
    Atom wm_delete() const { return wm_delete_; }
    const std::string& clipboard_text() const { return clipboard_text_; }

private:
    Display* dpy_;
    ::Window win_;
    Visual* vis_;
    Colormap cm_;
    GC gc_ = nullptr;
    Pixmap back_pix_ = 0;
    XftDraw* xft_ = nullptr;
    int width_ = 0, height_ = 0;
    Cursor cursor_ = 0;
    pancakes::CursorType cursor_kind_ = pancakes::CursorType::Default;
    pancakes::WindowDelegate* delegate_ = nullptr;
    bool needs_paint_ = true;
    Atom wm_delete_ = 0;
    std::string clipboard_text_;
};

// =============================================================================
// Platform
// =============================================================================

class X11Platform final : public pancakes::Platform {
public:
    struct PendingTimer {
        std::chrono::steady_clock::time_point at;
        std::function<void()> fn;
    };

    X11Platform() {
        XInitThreads();
        dpy_ = XOpenDisplay(nullptr);
        if (!dpy_) {
            std::fprintf(stderr, "Pancakes: cannot open X display\n");
            std::exit(1);
        }
    }
    ~X11Platform() override {
        if (dpy_) XCloseDisplay(dpy_);
    }

    Display* display() { return dpy_; }

    std::unique_ptr<pancakes::Window> create_window(const std::string& title,
                                                    int w, int h) override {
        int screen = DefaultScreen(dpy_);
        Visual* vis = DefaultVisual(dpy_, screen);
        Colormap cm = DefaultColormap(dpy_, screen);

        XSetWindowAttributes attrs{};
        attrs.background_pixel = BlackPixel(dpy_, screen);
        attrs.event_mask =
            ExposureMask | StructureNotifyMask | KeyPressMask | KeyReleaseMask |
            ButtonPressMask | ButtonReleaseMask | PointerMotionMask |
            EnterWindowMask | LeaveWindowMask | FocusChangeMask |
            PropertyChangeMask;

        ::Window xw = XCreateWindow(
            dpy_, RootWindow(dpy_, screen),
            0, 0, w, h, 0,
            CopyFromParent, InputOutput, vis,
            CWBackPixel | CWEventMask, &attrs);

        XStoreName(dpy_, xw, title.c_str());

        auto win = std::make_unique<X11Window>(dpy_, xw, vis, cm);
        windows_.push_back(win.get());
        return win;
    }

    int run() override {
        while (running_) {
            // Drain pending events.
            while (XPending(dpy_)) {
                XEvent ev;
                XNextEvent(dpy_, &ev);
                dispatch(ev);
            }
            // Run due timers.
            auto now = std::chrono::steady_clock::now();
            for (auto it = timers_.begin(); it != timers_.end();) {
                if (it->at <= now) {
                    auto fn = std::move(it->fn);
                    it = timers_.erase(it);
                    fn();
                } else {
                    ++it;
                }
            }
            // Repaint windows that need it.
            for (auto* w : windows_) w->paint_if_needed();

            // Sleep until the next event or timer (cap at 16ms for animation).
            int wait_ms = 16;
            if (!timers_.empty()) {
                auto next = timers_.front().at;
                for (auto& t : timers_) if (t.at < next) next = t.at;
                auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                    next - now).count();
                if (ms < wait_ms) wait_ms = (int)std::max((long long)0, (long long)ms);
            }
            // Block on display fd if no work pending.
            int fd = ConnectionNumber(dpy_);
            fd_set rfds;
            FD_ZERO(&rfds);
            FD_SET(fd, &rfds);
            timeval tv;
            tv.tv_sec = wait_ms / 1000;
            tv.tv_usec = (wait_ms % 1000) * 1000;
            select(fd + 1, &rfds, nullptr, nullptr, &tv);
        }
        return 0;
    }
    void quit(int) override { running_ = false; }
    void post_to_main(std::function<void()> fn) override {
        timers_.push_back({std::chrono::steady_clock::now(), std::move(fn)});
    }

    void schedule(std::chrono::steady_clock::time_point at,
                  std::function<void()> fn) {
        timers_.push_back({at, std::move(fn)});
    }

    std::string data_dir() override {
        const char* xdg = std::getenv("XDG_DATA_HOME");
        std::string base;
        if (xdg && *xdg) {
            base = xdg;
        } else {
            const char* home = std::getenv("HOME");
            if (!home) {
                struct passwd* pw = getpwuid(getuid());
                home = pw ? pw->pw_dir : "/tmp";
            }
            base = std::string(home) + "/.local/share";
        }
        std::string dir = base + "/pancakes";
        mkdir(base.c_str(), 0755);
        mkdir(dir.c_str(),  0755);
        return dir;
    }

    std::string open_file_dialog(const std::string& title,
                                 const std::vector<std::string>&) override {
        // Best-effort: shell out to zenity / kdialog if installed. If neither,
        // return empty (the caller must accept that).
        if (FILE* p = popen("command -v zenity >/dev/null && "
                            "zenity --file-selection --title=\"Open\" 2>/dev/null", "r")) {
            char buf[4096] = {0};
            size_t n = fread(buf, 1, sizeof(buf) - 1, p);
            pclose(p);
            std::string s(buf, n);
            while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
            if (!s.empty()) return s;
        }
        if (FILE* p = popen("command -v kdialog >/dev/null && "
                            "kdialog --getopenfilename 2>/dev/null", "r")) {
            char buf[4096] = {0};
            size_t n = fread(buf, 1, sizeof(buf) - 1, p);
            pclose(p);
            std::string s(buf, n);
            while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
            if (!s.empty()) return s;
        }
        return "";
    }

    std::string save_file_dialog(const std::string& title,
                                 const std::string& def) override {
        if (FILE* p = popen("command -v zenity >/dev/null && "
                            "zenity --file-selection --save 2>/dev/null", "r")) {
            char buf[4096] = {0};
            size_t n = fread(buf, 1, sizeof(buf) - 1, p);
            pclose(p);
            std::string s(buf, n);
            while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
            if (!s.empty()) return s;
        }
        return "";
    }

private:
    pancakes::KeyCode keysym_to_keycode(KeySym ks) {
        using K = pancakes::KeyCode;
        switch (ks) {
            case XK_BackSpace: return K::Backspace;
            case XK_Tab:       return K::Tab;
            case XK_Return:    return K::Return;
            case XK_Escape:    return K::Escape;
            case XK_space:     return K::Space;
            case XK_Left:      return K::Left;
            case XK_Right:     return K::Right;
            case XK_Up:        return K::Up;
            case XK_Down:      return K::Down;
            case XK_Home:      return K::Home;
            case XK_End:       return K::End;
            case XK_Page_Up:   return K::PageUp;
            case XK_Page_Down: return K::PageDown;
            case XK_Delete:    return K::Delete;
            case XK_Insert:    return K::Insert;
            case XK_F1: return K::F1; case XK_F2: return K::F2;
            case XK_F3: return K::F3; case XK_F4: return K::F4;
            case XK_F5: return K::F5; case XK_F6: return K::F6;
            case XK_F7: return K::F7; case XK_F8: return K::F8;
            case XK_F9: return K::F9; case XK_F10: return K::F10;
            case XK_F11: return K::F11; case XK_F12: return K::F12;
        }
        if (ks >= 'a' && ks <= 'z') return (K)((int)K::A + (ks - 'a'));
        if (ks >= 'A' && ks <= 'Z') return (K)((int)K::A + (ks - 'A'));
        if (ks >= '0' && ks <= '9') return (K)((int)K::Num0 + (ks - '0'));
        return K::Unknown;
    }

    X11Window* find_window(::Window xw) {
        for (auto* w : windows_) if (w->xwin() == xw) return w;
        return nullptr;
    }

    void dispatch(XEvent& ev) {
        X11Window* w = find_window(ev.xany.window);
        if (!w) return;
        auto* del = w->delegate();
        switch (ev.type) {
            case Expose:
                w->invalidate();
                break;
            case ConfigureNotify:
                if (ev.xconfigure.width != 0)
                    w->resize(ev.xconfigure.width, ev.xconfigure.height);
                break;
            case MotionNotify: {
                if (!del) break;
                pancakes::MouseEvent m;
                m.x = (float)ev.xmotion.x;
                m.y = (float)ev.xmotion.y;
                m.mods = mods_from_state(ev.xmotion.state);
                del->on_mouse_move(m);
                break;
            }
            case ButtonPress: {
                if (!del) break;
                if (ev.xbutton.button == 4 || ev.xbutton.button == 5 ||
                    ev.xbutton.button == 6 || ev.xbutton.button == 7) {
                    // Wheel.
                    pancakes::MouseEvent m;
                    m.x = (float)ev.xbutton.x;
                    m.y = (float)ev.xbutton.y;
                    if (ev.xbutton.button == 4) m.scroll_y = 1;
                    else if (ev.xbutton.button == 5) m.scroll_y = -1;
                    else if (ev.xbutton.button == 6) m.scroll_x = 1;
                    else if (ev.xbutton.button == 7) m.scroll_x = -1;
                    m.mods = mods_from_state(ev.xbutton.state);
                    del->on_mouse_scroll(m);
                    break;
                }
                pancakes::MouseEvent m;
                m.x = (float)ev.xbutton.x;
                m.y = (float)ev.xbutton.y;
                m.button = ev.xbutton.button == 1 ? pancakes::MouseButton::Left
                          : ev.xbutton.button == 3 ? pancakes::MouseButton::Right
                          : pancakes::MouseButton::Middle;
                // Detect double-click via timestamp diff.
                using clk = std::chrono::steady_clock;
                auto now = clk::now();
                if (now - last_click_at_ < std::chrono::milliseconds(300) &&
                    last_click_x_ == ev.xbutton.x && last_click_y_ == ev.xbutton.y) {
                    m.click_count = 2;
                } else {
                    m.click_count = 1;
                }
                last_click_at_ = now;
                last_click_x_ = ev.xbutton.x;
                last_click_y_ = ev.xbutton.y;
                m.mods = mods_from_state(ev.xbutton.state);
                del->on_mouse_down(m);
                break;
            }
            case ButtonRelease: {
                if (!del) break;
                if (ev.xbutton.button >= 4 && ev.xbutton.button <= 7) break;
                pancakes::MouseEvent m;
                m.x = (float)ev.xbutton.x;
                m.y = (float)ev.xbutton.y;
                m.button = ev.xbutton.button == 1 ? pancakes::MouseButton::Left
                          : ev.xbutton.button == 3 ? pancakes::MouseButton::Right
                          : pancakes::MouseButton::Middle;
                m.mods = mods_from_state(ev.xbutton.state);
                del->on_mouse_up(m);
                break;
            }
            case LeaveNotify:
                if (del) del->on_mouse_leave();
                break;
            case KeyPress: {
                if (!del) break;
                char buf[32] = {0};
                KeySym ks;
                int len = XLookupString(&ev.xkey, buf, sizeof(buf) - 1, &ks, nullptr);
                pancakes::KeyEvent k;
                k.code = keysym_to_keycode(ks);
                k.mods = mods_from_state(ev.xkey.state);
                if (len > 0 && (unsigned char)buf[0] >= 0x20)
                    k.text = std::string(buf, len);
                del->on_key_down(k);
                if (!k.text.empty() && !k.mods.ctrl && !k.mods.alt) {
                    del->on_text_input(k.text);
                }
                break;
            }
            case KeyRelease: {
                if (!del) break;
                char buf[32] = {0};
                KeySym ks;
                XLookupString(&ev.xkey, buf, sizeof(buf) - 1, &ks, nullptr);
                pancakes::KeyEvent k;
                k.code = keysym_to_keycode(ks);
                k.mods = mods_from_state(ev.xkey.state);
                del->on_key_up(k);
                break;
            }
            case FocusIn:
                if (del) del->on_focus_changed(true);
                break;
            case FocusOut:
                if (del) del->on_focus_changed(false);
                break;
            case ClientMessage:
                if ((Atom)ev.xclient.data.l[0] == w->wm_delete()) {
                    if (!del || del->on_close()) running_ = false;
                }
                break;
            case SelectionRequest: {
                XSelectionRequestEvent& sr = ev.xselectionrequest;
                XEvent reply{};
                reply.xselection.type      = SelectionNotify;
                reply.xselection.display   = sr.display;
                reply.xselection.requestor = sr.requestor;
                reply.xselection.selection = sr.selection;
                reply.xselection.target    = sr.target;
                reply.xselection.property  = None;
                reply.xselection.time      = sr.time;
                Atom utf8 = XInternAtom(dpy_, "UTF8_STRING", False);
                if (sr.target == utf8 || sr.target == XA_STRING) {
                    const std::string& txt = w->clipboard_text();
                    XChangeProperty(dpy_, sr.requestor, sr.property,
                                    sr.target, 8, PropModeReplace,
                                    (unsigned char*)txt.data(), (int)txt.size());
                    reply.xselection.property = sr.property;
                }
                XSendEvent(dpy_, sr.requestor, True, 0, &reply);
                XFlush(dpy_);
                break;
            }
        }
    }

    pancakes::KeyModifiers mods_from_state(unsigned state) {
        pancakes::KeyModifiers m;
        m.shift = (state & ShiftMask) != 0;
        m.ctrl  = (state & ControlMask) != 0;
        m.alt   = (state & Mod1Mask) != 0;
        m.meta  = (state & Mod4Mask) != 0;
        return m;
    }

    Display* dpy_;
    bool running_ = true;
    std::vector<X11Window*> windows_;
    std::vector<PendingTimer> timers_;
    std::chrono::steady_clock::time_point last_click_at_{};
    int last_click_x_ = -9999, last_click_y_ = -9999;
};

void X11Window::schedule_timer(int delay_ms, std::function<void()> fn) {
    if (g_plat) {
        g_plat->schedule(std::chrono::steady_clock::now() +
                         std::chrono::milliseconds(delay_ms),
                         std::move(fn));
    }
}

}  // namespace

namespace pancakes {
namespace {
struct X11Init {
    X11Platform plat;
    X11Init() { g_plat = &plat; detail::register_platform(&plat); }
};
X11Init g_init;
}  // namespace
}  // namespace pancakes
