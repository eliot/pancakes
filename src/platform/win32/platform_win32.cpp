// Win32 platform backend for Pancakes.
//
// Drawing uses GDI (CreateDIBSection-based double buffering). We don't pull in
// GDI+ to keep the build dependencies minimal: all primitives we need
// (filled/stroked rounded rects, lines, text) are available via plain GDI plus
// a couple of helper paths.

#define WIN32_LEAN_AND_MEAN
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <windowsx.h>
#include <shlobj.h>
#include <commdlg.h>

#include "../platform.h"
#include "../platform_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <queue>
#include <string>
#include <vector>

namespace {

std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(),
                                nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

std::string wide_to_utf8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(),
                                nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(),
                        s.data(), n, nullptr, nullptr);
    return s;
}

// Off-screen DIB used for double-buffered painting.
struct BackBuffer {
    HDC hdc = nullptr;
    HBITMAP bmp = nullptr;
    HBITMAP old = nullptr;
    int w = 0, h = 0;

    void resize(HDC src, int new_w, int new_h) {
        if (new_w == w && new_h == h && hdc) return;
        destroy();
        w = new_w; h = new_h;
        hdc = CreateCompatibleDC(src);
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h;  // top-down
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        bmp = CreateDIBSection(hdc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        old = (HBITMAP)SelectObject(hdc, bmp);
    }
    void destroy() {
        if (hdc) {
            SelectObject(hdc, old);
            DeleteObject(bmp);
            DeleteDC(hdc);
            hdc = nullptr;
            bmp = nullptr;
        }
    }
    ~BackBuffer() { destroy(); }
};

class Win32DrawContext final : public pancakes::DrawContext {
public:
    Win32DrawContext(HDC hdc) : hdc_(hdc) {
        SetBkMode(hdc_, TRANSPARENT);
        SetGraphicsMode(hdc_, GM_ADVANCED);
        SaveDC(hdc_);
    }
    ~Win32DrawContext() override {
        for (size_t i = 0; i < clip_depth_; ++i) RestoreDC(hdc_, -1);
        for (size_t i = 0; i < tx_depth_; ++i)   RestoreDC(hdc_, -1);
        RestoreDC(hdc_, -1);
    }

    void push_clip(const pancakes::Rect& r) override {
        SaveDC(hdc_);
        XFORM xf;
        ModifyWorldTransform(hdc_, nullptr, MWT_IDENTITY);
        // We want clip in current world coords: convert via current xform.
        POINT pts[2] = {{(LONG)r.x, (LONG)r.y},
                        {(LONG)(r.x + r.w), (LONG)(r.y + r.h)}};
        // Apply the current transform to the points so the clip region is
        // expressed in device coordinates.
        XFORM cur;
        GetWorldTransform(hdc_, &cur);
        auto apply = [&](POINT& p) {
            float nx = cur.eM11 * p.x + cur.eM21 * p.y + cur.eDx;
            float ny = cur.eM12 * p.x + cur.eM22 * p.y + cur.eDy;
            p.x = (LONG)nx;
            p.y = (LONG)ny;
        };
        apply(pts[0]);
        apply(pts[1]);
        HRGN rgn = CreateRectRgn(pts[0].x, pts[0].y, pts[1].x, pts[1].y);
        ExtSelectClipRgn(hdc_, rgn, RGN_AND);
        DeleteObject(rgn);
        ++clip_depth_;
    }
    void pop_clip() override {
        if (clip_depth_ == 0) return;
        RestoreDC(hdc_, -1);
        --clip_depth_;
    }
    void push_translate(float dx, float dy) override {
        SaveDC(hdc_);
        XFORM xf{1, 0, 0, 1, dx, dy};
        ModifyWorldTransform(hdc_, &xf, MWT_LEFTMULTIPLY);
        ++tx_depth_;
    }
    void pop_translate() override {
        if (tx_depth_ == 0) return;
        RestoreDC(hdc_, -1);
        --tx_depth_;
    }

    void fill_rect(const pancakes::Rect& r, pancakes::Color c) override {
        if (c.a == 0) return;
        if (c.a < 255) {
            blend_rect(r, c);
            return;
        }
        HBRUSH br = CreateSolidBrush(RGB(c.r, c.g, c.b));
        RECT rr{(LONG)r.x, (LONG)r.y, (LONG)(r.x + r.w), (LONG)(r.y + r.h)};
        FillRect(hdc_, &rr, br);
        DeleteObject(br);
    }
    void stroke_rect(const pancakes::Rect& r, pancakes::Color c, float w) override {
        if (c.a == 0) return;
        HPEN pen = CreatePen(PS_SOLID, (int)std::round(w), RGB(c.r, c.g, c.b));
        HGDIOBJ old_pen = SelectObject(hdc_, pen);
        HGDIOBJ old_br = SelectObject(hdc_, GetStockObject(NULL_BRUSH));
        Rectangle(hdc_, (int)r.x, (int)r.y,
                  (int)(r.x + r.w), (int)(r.y + r.h));
        SelectObject(hdc_, old_br);
        SelectObject(hdc_, old_pen);
        DeleteObject(pen);
    }
    void fill_rounded_rect(const pancakes::Rect& r, float radius,
                           pancakes::Color c) override {
        if (c.a == 0) return;
        HBRUSH br = CreateSolidBrush(RGB(c.r, c.g, c.b));
        HPEN pen = (HPEN)GetStockObject(NULL_PEN);
        HGDIOBJ old_br = SelectObject(hdc_, br);
        HGDIOBJ old_pen = SelectObject(hdc_, pen);
        RoundRect(hdc_, (int)r.x, (int)r.y,
                  (int)(r.x + r.w), (int)(r.y + r.h),
                  (int)(radius * 2), (int)(radius * 2));
        SelectObject(hdc_, old_pen);
        SelectObject(hdc_, old_br);
        DeleteObject(br);
    }
    void stroke_rounded_rect(const pancakes::Rect& r, float radius,
                             pancakes::Color c, float w) override {
        if (c.a == 0) return;
        HPEN pen = CreatePen(PS_SOLID, (int)std::round(w), RGB(c.r, c.g, c.b));
        HGDIOBJ old_pen = SelectObject(hdc_, pen);
        HGDIOBJ old_br = SelectObject(hdc_, GetStockObject(NULL_BRUSH));
        RoundRect(hdc_, (int)r.x, (int)r.y,
                  (int)(r.x + r.w), (int)(r.y + r.h),
                  (int)(radius * 2), (int)(radius * 2));
        SelectObject(hdc_, old_br);
        SelectObject(hdc_, old_pen);
        DeleteObject(pen);
    }
    void draw_line(float x1, float y1, float x2, float y2,
                   pancakes::Color c, float w) override {
        if (c.a == 0) return;
        HPEN pen = CreatePen(PS_SOLID, (int)std::round(w), RGB(c.r, c.g, c.b));
        HGDIOBJ old_pen = SelectObject(hdc_, pen);
        MoveToEx(hdc_, (int)x1, (int)y1, nullptr);
        LineTo(hdc_, (int)x2, (int)y2);
        SelectObject(hdc_, old_pen);
        DeleteObject(pen);
    }
    void draw_text(const std::string& text, float x, float y,
                   pancakes::Color c, float size, bool bold, bool mono) override {
        if (c.a == 0 || text.empty()) return;
        HFONT font = get_font(size, bold, mono);
        HGDIOBJ old = SelectObject(hdc_, font);
        SetTextColor(hdc_, RGB(c.r, c.g, c.b));
        std::wstring w = utf8_to_wide(text);
        // We're given the baseline; GDI's TextOut uses top-of-line. Adjust by
        // ascent.
        TEXTMETRIC tm;
        GetTextMetrics(hdc_, &tm);
        int top_y = (int)y - tm.tmAscent;
        TextOutW(hdc_, (int)x, top_y, w.c_str(), (int)w.size());
        SelectObject(hdc_, old);
    }
    float measure_text(const std::string& text, float size, bool bold, bool mono) override {
        if (text.empty()) return 0;
        HFONT font = get_font(size, bold, mono);
        HGDIOBJ old = SelectObject(hdc_, font);
        std::wstring w = utf8_to_wide(text);
        SIZE sz;
        GetTextExtentPoint32W(hdc_, w.c_str(), (int)w.size(), &sz);
        SelectObject(hdc_, old);
        return (float)sz.cx;
    }
    float font_ascent(float size, bool mono) override {
        HFONT f = get_font(size, false, mono);
        HGDIOBJ old = SelectObject(hdc_, f);
        TEXTMETRIC tm;
        GetTextMetrics(hdc_, &tm);
        SelectObject(hdc_, old);
        return (float)tm.tmAscent;
    }
    float font_descent(float size, bool mono) override {
        HFONT f = get_font(size, false, mono);
        HGDIOBJ old = SelectObject(hdc_, f);
        TEXTMETRIC tm;
        GetTextMetrics(hdc_, &tm);
        SelectObject(hdc_, old);
        return (float)tm.tmDescent;
    }
    float font_height(float size, bool mono) override {
        HFONT f = get_font(size, false, mono);
        HGDIOBJ old = SelectObject(hdc_, f);
        TEXTMETRIC tm;
        GetTextMetrics(hdc_, &tm);
        SelectObject(hdc_, old);
        return (float)(tm.tmHeight + tm.tmExternalLeading);
    }

private:
    HFONT get_font(float size, bool bold, bool mono) {
        // Cache fonts by (size, bold, mono).
        struct Key { int size_pt; bool bold; bool mono; };
        struct Entry { Key k; HFONT f; };
        static thread_local std::vector<Entry> cache;
        int size_pt = (int)std::round(size);
        for (const auto& e : cache) {
            if (e.k.size_pt == size_pt && e.k.bold == bold && e.k.mono == mono)
                return e.f;
        }
        LOGFONTW lf{};
        lf.lfHeight = -MulDiv(size_pt, GetDeviceCaps(hdc_, LOGPIXELSY), 72);
        lf.lfWeight = bold ? FW_BOLD : FW_NORMAL;
        lf.lfQuality = CLEARTYPE_QUALITY;
        lf.lfCharSet = DEFAULT_CHARSET;
        const wchar_t* face = mono ? L"Consolas" : L"Segoe UI";
        wcsncpy_s(lf.lfFaceName, face, 32);
        HFONT f = CreateFontIndirectW(&lf);
        cache.push_back({{size_pt, bold, mono}, f});
        return f;
    }

    void blend_rect(const pancakes::Rect& r, pancakes::Color c) {
        // GDI lacks a built-in alpha-fill; emulate via AlphaBlend with a 1x1
        // source bitmap.
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = 1;
        bi.bmiHeader.biHeight = 1;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        HDC src = CreateCompatibleDC(hdc_);
        HBITMAP bmp = CreateDIBSection(hdc_, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        HGDIOBJ old = SelectObject(src, bmp);
        // Premultiplied BGRA.
        unsigned char a = c.a;
        unsigned char* pix = (unsigned char*)bits;
        pix[0] = (unsigned char)(c.b * a / 255);
        pix[1] = (unsigned char)(c.g * a / 255);
        pix[2] = (unsigned char)(c.r * a / 255);
        pix[3] = a;
        BLENDFUNCTION bf{};
        bf.BlendOp = AC_SRC_OVER;
        bf.SourceConstantAlpha = 255;
        bf.AlphaFormat = AC_SRC_ALPHA;
        AlphaBlend(hdc_, (int)r.x, (int)r.y, (int)r.w, (int)r.h,
                   src, 0, 0, 1, 1, bf);
        SelectObject(src, old);
        DeleteObject(bmp);
        DeleteDC(src);
    }

    HDC hdc_;
    size_t clip_depth_ = 0;
    size_t tx_depth_ = 0;
};

class Win32Window;

struct PendingTimer {
    std::function<void()> fn;
};

class Win32Window final : public pancakes::Window {
public:
    Win32Window(HWND hwnd) : hwnd_(hwnd) {}
    ~Win32Window() override {
        if (hwnd_) DestroyWindow(hwnd_);
    }

    void show() override { ShowWindow(hwnd_, SW_SHOW); UpdateWindow(hwnd_); }
    void close() override { DestroyWindow(hwnd_); }
    void invalidate() override { InvalidateRect(hwnd_, nullptr, FALSE); }
    void invalidate_rect(const pancakes::Rect& r) override {
        RECT rr{(LONG)r.x, (LONG)r.y, (LONG)(r.x + r.w), (LONG)(r.y + r.h)};
        InvalidateRect(hwnd_, &rr, FALSE);
    }
    void set_title(const std::string& t) override {
        SetWindowTextW(hwnd_, utf8_to_wide(t).c_str());
    }
    pancakes::Size content_size() const override {
        RECT r;
        GetClientRect(hwnd_, &r);
        return {(float)(r.right - r.left), (float)(r.bottom - r.top)};
    }
    float scale_factor() const override {
        UINT dpi = GetDpiForWindow(hwnd_);
        return dpi / 96.0f;
    }
    void set_cursor(pancakes::CursorType c) override { current_cursor_ = c; }
    void capture_mouse() override { SetCapture(hwnd_); }
    void release_mouse() override { ReleaseCapture(); }
    void set_delegate(pancakes::WindowDelegate* d) override { delegate_ = d; }
    pancakes::WindowDelegate* delegate() const { return delegate_; }
    pancakes::CursorType cursor() const { return current_cursor_; }

    void set_clipboard_text(const std::string& utf8) override {
        if (!OpenClipboard(hwnd_)) return;
        EmptyClipboard();
        std::wstring w = utf8_to_wide(utf8);
        size_t bytes = (w.size() + 1) * sizeof(wchar_t);
        HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes);
        if (h) {
            wchar_t* p = (wchar_t*)GlobalLock(h);
            memcpy(p, w.c_str(), bytes);
            GlobalUnlock(h);
            SetClipboardData(CF_UNICODETEXT, h);
        }
        CloseClipboard();
    }
    std::string get_clipboard_text() override {
        if (!OpenClipboard(hwnd_)) return "";
        std::string out;
        HANDLE h = GetClipboardData(CF_UNICODETEXT);
        if (h) {
            wchar_t* p = (wchar_t*)GlobalLock(h);
            if (p) {
                out = wide_to_utf8(p);
                GlobalUnlock(h);
            }
        }
        CloseClipboard();
        return out;
    }
    void schedule_timer(int delay_ms, std::function<void()> fn) override {
        auto* p = new PendingTimer{std::move(fn)};
        SetTimer(hwnd_, (UINT_PTR)p, (UINT)delay_ms, &Win32Window::timer_proc);
    }
    static void CALLBACK timer_proc(HWND hwnd, UINT, UINT_PTR id, DWORD) {
        KillTimer(hwnd, id);
        auto* p = (PendingTimer*)id;
        p->fn();
        delete p;
    }

    HWND hwnd() const { return hwnd_; }

    BackBuffer back;

private:
    HWND hwnd_;
    pancakes::WindowDelegate* delegate_ = nullptr;
    pancakes::CursorType current_cursor_ = pancakes::CursorType::Default;
};

// =============================================================================
// Window procedure
// =============================================================================

pancakes::KeyCode vk_to_keycode(WPARAM vk) {
    using K = pancakes::KeyCode;
    switch (vk) {
        case VK_BACK:   return K::Backspace;
        case VK_TAB:    return K::Tab;
        case VK_RETURN: return K::Return;
        case VK_ESCAPE: return K::Escape;
        case VK_SPACE:  return K::Space;
        case VK_LEFT:   return K::Left;
        case VK_RIGHT:  return K::Right;
        case VK_UP:     return K::Up;
        case VK_DOWN:   return K::Down;
        case VK_HOME:   return K::Home;
        case VK_END:    return K::End;
        case VK_PRIOR:  return K::PageUp;
        case VK_NEXT:   return K::PageDown;
        case VK_DELETE: return K::Delete;
        case VK_INSERT: return K::Insert;
        case VK_F1:     return K::F1;
        case VK_F2:     return K::F2;
        case VK_F3:     return K::F3;
        case VK_F4:     return K::F4;
        case VK_F5:     return K::F5;
        case VK_F6:     return K::F6;
        case VK_F7:     return K::F7;
        case VK_F8:     return K::F8;
        case VK_F9:     return K::F9;
        case VK_F10:    return K::F10;
        case VK_F11:    return K::F11;
        case VK_F12:    return K::F12;
    }
    if (vk >= 'A' && vk <= 'Z') return (K)((int)K::A + (vk - 'A'));
    if (vk >= '0' && vk <= '9') return (K)((int)K::Num0 + (vk - '0'));
    return K::Unknown;
}

pancakes::KeyModifiers current_mods() {
    pancakes::KeyModifiers m;
    m.shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    m.ctrl  = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    m.alt   = (GetKeyState(VK_MENU) & 0x8000) != 0;
    m.meta  = (GetKeyState(VK_LWIN) & 0x8000) != 0;
    return m;
}

LRESULT CALLBACK pancakes_wnd_proc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    Win32Window* win = (Win32Window*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);

    auto* del = win ? win->delegate() : nullptr;

    auto mouse_evt = [&](pancakes::MouseButton btn, int clicks) {
        pancakes::MouseEvent m;
        m.x = (float)GET_X_LPARAM(l);
        m.y = (float)GET_Y_LPARAM(l);
        m.button = btn;
        m.click_count = clicks;
        m.mods = current_mods();
        return m;
    };

    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT r;
            GetClientRect(hwnd, &r);
            int w_px = r.right - r.left;
            int h_px = r.bottom - r.top;
            win->back.resize(hdc, w_px, h_px);
            // Clear the back buffer.
            RECT all{0, 0, w_px, h_px};
            FillRect(win->back.hdc, &all, (HBRUSH)GetStockObject(BLACK_BRUSH));
            if (del) {
                Win32DrawContext ctx(win->back.hdc);
                del->on_paint(ctx, {(float)ps.rcPaint.left, (float)ps.rcPaint.top,
                                     (float)(ps.rcPaint.right - ps.rcPaint.left),
                                     (float)(ps.rcPaint.bottom - ps.rcPaint.top)});
            }
            BitBlt(hdc, 0, 0, w_px, h_px, win->back.hdc, 0, 0, SRCCOPY);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;  // We paint the entire client area.

        case WM_SIZE:
            if (del) del->on_resize(LOWORD(l), HIWORD(l));
            return 0;

        case WM_LBUTTONDOWN:
            SetFocus(hwnd);
            if (del) del->on_mouse_down(mouse_evt(pancakes::MouseButton::Left, 1));
            return 0;
        case WM_LBUTTONDBLCLK:
            if (del) del->on_mouse_down(mouse_evt(pancakes::MouseButton::Left, 2));
            return 0;
        case WM_LBUTTONUP:
            if (del) del->on_mouse_up(mouse_evt(pancakes::MouseButton::Left, 1));
            return 0;
        case WM_RBUTTONDOWN:
            if (del) del->on_mouse_down(mouse_evt(pancakes::MouseButton::Right, 1));
            return 0;
        case WM_RBUTTONUP:
            if (del) del->on_mouse_up(mouse_evt(pancakes::MouseButton::Right, 1));
            return 0;
        case WM_MOUSEMOVE: {
            if (del) del->on_mouse_move(mouse_evt(pancakes::MouseButton::Left, 0));
            TRACKMOUSEEVENT tme{};
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd;
            TrackMouseEvent(&tme);
            return 0;
        }
        case WM_MOUSELEAVE:
            if (del) del->on_mouse_leave();
            return 0;
        case WM_MOUSEWHEEL: {
            POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            ScreenToClient(hwnd, &p);
            pancakes::MouseEvent m;
            m.x = (float)p.x;
            m.y = (float)p.y;
            m.scroll_y = GET_WHEEL_DELTA_WPARAM(w) / (float)WHEEL_DELTA;
            m.mods = current_mods();
            if (del) del->on_mouse_scroll(m);
            return 0;
        }
        case WM_MOUSEHWHEEL: {
            POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            ScreenToClient(hwnd, &p);
            pancakes::MouseEvent m;
            m.x = (float)p.x;
            m.y = (float)p.y;
            m.scroll_x = GET_WHEEL_DELTA_WPARAM(w) / (float)WHEEL_DELTA;
            m.mods = current_mods();
            if (del) del->on_mouse_scroll(m);
            return 0;
        }
        case WM_SETCURSOR: {
            if (LOWORD(l) == HTCLIENT) {
                LPCTSTR cur = IDC_ARROW;
                switch (win->cursor()) {
                    case pancakes::CursorType::Pointer: cur = IDC_HAND; break;
                    case pancakes::CursorType::IBeam:   cur = IDC_IBEAM; break;
                    case pancakes::CursorType::ResizeHorizontal: cur = IDC_SIZEWE; break;
                    case pancakes::CursorType::ResizeVertical:   cur = IDC_SIZENS; break;
                    default: break;
                }
                SetCursor(LoadCursor(nullptr, cur));
                return TRUE;
            }
            break;
        }
        case WM_KEYDOWN: case WM_SYSKEYDOWN: {
            pancakes::KeyEvent k;
            k.code = vk_to_keycode(w);
            k.mods = current_mods();
            k.is_repeat = (HIWORD(l) & KF_REPEAT) != 0;
            if (del) del->on_key_down(k);
            return 0;
        }
        case WM_KEYUP: case WM_SYSKEYUP: {
            pancakes::KeyEvent k;
            k.code = vk_to_keycode(w);
            k.mods = current_mods();
            if (del) del->on_key_up(k);
            return 0;
        }
        case WM_CHAR: {
            wchar_t wc = (wchar_t)w;
            if (wc < 0x20 && wc != L'\t' && wc != L'\n' && wc != L'\r') return 0;
            if (wc == 0x7F) return 0;
            // Aggregate UTF-16 surrogate pairs.
            static thread_local wchar_t pending = 0;
            std::wstring buf;
            if (wc >= 0xD800 && wc <= 0xDBFF) { pending = wc; return 0; }
            if (wc >= 0xDC00 && wc <= 0xDFFF && pending) {
                buf.push_back(pending);
                buf.push_back(wc);
                pending = 0;
            } else {
                buf.push_back(wc);
            }
            if (del) del->on_text_input(wide_to_utf8(buf));
            return 0;
        }
        case WM_SETFOCUS:
            if (del) del->on_focus_changed(true);
            return 0;
        case WM_KILLFOCUS:
            if (del) del->on_focus_changed(false);
            return 0;
        case WM_CLOSE:
            if (!del || del->on_close()) DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, w, l);
}

class Win32Platform final : public pancakes::Platform {
public:
    Win32Platform() {
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
        wc.lpfnWndProc = pancakes_wnd_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.lpszClassName = L"PancakesWindow";
        wc.hbrBackground = nullptr;
        RegisterClassExW(&wc);
    }

    std::unique_ptr<pancakes::Window> create_window(const std::string& title,
                                                    int w, int h) override {
        HWND hwnd = CreateWindowExW(
            0, L"PancakesWindow", utf8_to_wide(title).c_str(),
            WS_OVERLAPPEDWINDOW,
            CW_USEDEFAULT, CW_USEDEFAULT, w, h,
            nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        auto win = std::make_unique<Win32Window>(hwnd);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)win.get());
        return win;
    }

    int run() override {
        MSG msg;
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        return (int)msg.wParam;
    }
    void quit(int) override { PostQuitMessage(0); }

    void post_to_main(std::function<void()> fn) override {
        // Use a hidden message-only window? Simpler: schedule a 0ms timer on
        // the active focus window. For now we route through any HWND.
        // Caller must already be on the main thread for this stub.
        fn();
    }

    std::string data_dir() override {
        wchar_t buf[MAX_PATH];
        if (SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, buf) != S_OK)
            return "";
        std::wstring path = std::wstring(buf) + L"\\Pancakes";
        SHCreateDirectoryExW(nullptr, path.c_str(), nullptr);
        return wide_to_utf8(path);
    }

    std::string open_file_dialog(const std::string& title,
                                 const std::vector<std::string>& filters) override {
        std::wstring filter;
        if (!filters.empty()) {
            std::wstring exts;
            for (size_t i = 0; i < filters.size(); ++i) {
                if (i) exts += L";";
                exts += L"*.";
                exts += utf8_to_wide(filters[i]);
            }
            filter = L"Database files\0";
            filter += exts;
            filter += L"\0All files\0*.*\0";
        } else {
            filter = std::wstring(L"All files\0*.*\0", 14);
        }
        wchar_t path[MAX_PATH] = {};
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.lpstrFilter = filter.c_str();
        ofn.lpstrFile = path;
        ofn.nMaxFile = MAX_PATH;
        std::wstring titleW = utf8_to_wide(title);
        ofn.lpstrTitle = titleW.c_str();
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
        if (GetOpenFileNameW(&ofn)) return wide_to_utf8(path);
        return "";
    }

    std::string save_file_dialog(const std::string& title,
                                 const std::string& def) override {
        wchar_t path[MAX_PATH] = {};
        std::wstring d = utf8_to_wide(def);
        wcsncpy_s(path, d.c_str(), MAX_PATH);
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.lpstrFilter = L"All files\0*.*\0";
        ofn.lpstrFile = path;
        ofn.nMaxFile = MAX_PATH;
        std::wstring titleW = utf8_to_wide(title);
        ofn.lpstrTitle = titleW.c_str();
        ofn.Flags = OFN_OVERWRITEPROMPT;
        if (GetSaveFileNameW(&ofn)) return wide_to_utf8(path);
        return "";
    }
};

}  // namespace

namespace pancakes {
namespace {
struct Win32Init {
    Win32Platform plat;
    Win32Init() { detail::register_platform(&plat); }
};
Win32Init g_init;
}  // namespace
}  // namespace pancakes

// On Win32, we use a console subsystem main() in non-bundle mode and
// WinMain() when WIN32_EXECUTABLE is set. CMake uses /SUBSYSTEM:WINDOWS for
// us; provide WinMain.
extern int main(int argc, char** argv);

int APIENTRY wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    return main(0, nullptr);
}
