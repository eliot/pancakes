// Pancakes - cross-platform database GUI
// Platform abstraction layer.
//
// This header defines the contract every platform backend (Cocoa/Win32/X11)
// must implement. The rest of the app talks only to this interface.

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace pancakes {

struct Color {
    uint8_t r = 0, g = 0, b = 0, a = 255;
    static Color rgb(uint8_t r, uint8_t g, uint8_t b) { return {r, g, b, 255}; }
    static Color rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a) { return {r, g, b, a}; }
    static Color hex(uint32_t v) {
        return {uint8_t((v >> 16) & 0xff), uint8_t((v >> 8) & 0xff),
                uint8_t(v & 0xff), 255};
    }
    bool operator==(const Color& o) const {
        return r == o.r && g == o.g && b == o.b && a == o.a;
    }
};

struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
    bool contains(float px, float py) const {
        return px >= x && px < x + w && py >= y && py < y + h;
    }
    Rect inset(float dx, float dy) const {
        return {x + dx, y + dy, w - 2 * dx, h - 2 * dy};
    }
    Rect intersect(const Rect& o) const {
        float nx = std::max(x, o.x);
        float ny = std::max(y, o.y);
        float nr = std::min(x + w, o.x + o.w);
        float nb = std::min(y + h, o.y + o.h);
        if (nr <= nx || nb <= ny) return {0, 0, 0, 0};
        return {nx, ny, nr - nx, nb - ny};
    }
};

struct Point {
    float x = 0, y = 0;
};

struct Size {
    float w = 0, h = 0;
};

enum class CursorType {
    Default,
    Pointer,
    IBeam,
    ResizeHorizontal,
    ResizeVertical,
};

enum class MouseButton {
    Left,
    Middle,
    Right,
};

enum class KeyCode {
    Unknown,
    Backspace, Tab, Return, Escape, Space,
    Left, Right, Up, Down,
    Home, End, PageUp, PageDown,
    Delete, Insert,
    F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
    A, B, C, D, E, F, G, H, I, J, K, L, M,
    N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
    Num0, Num1, Num2, Num3, Num4, Num5, Num6, Num7, Num8, Num9,
};

struct KeyModifiers {
    bool shift = false;
    bool ctrl = false;
    bool alt = false;
    bool meta = false;  // Cmd on macOS, Win key elsewhere
    // True command-key on Mac, Ctrl elsewhere.
    bool primary() const {
#ifdef __APPLE__
        return meta;
#else
        return ctrl;
#endif
    }
};

struct MouseEvent {
    float x = 0, y = 0;
    MouseButton button = MouseButton::Left;
    int click_count = 1;
    float scroll_x = 0, scroll_y = 0;
    KeyModifiers mods;
};

struct KeyEvent {
    KeyCode code = KeyCode::Unknown;
    std::string text;     // UTF-8 input text, empty for non-text keys
    KeyModifiers mods;
    bool is_repeat = false;
};

class DrawContext {
public:
    virtual ~DrawContext() = default;

    virtual void push_clip(const Rect& r) = 0;
    virtual void pop_clip() = 0;

    // Push a translation onto the current transform. Coordinates passed to
    // subsequent drawing calls are then in this translated space.
    virtual void push_translate(float dx, float dy) = 0;
    virtual void pop_translate() = 0;

    virtual void fill_rect(const Rect& r, Color c) = 0;
    virtual void stroke_rect(const Rect& r, Color c, float width = 1.0f) = 0;
    virtual void fill_rounded_rect(const Rect& r, float radius, Color c) = 0;
    virtual void stroke_rounded_rect(const Rect& r, float radius, Color c,
                                     float width = 1.0f) = 0;

    virtual void draw_line(float x1, float y1, float x2, float y2,
                           Color c, float width = 1.0f) = 0;

    // Draws single-line UTF-8 text with the baseline at y. The font is the
    // platform's default UI font.
    virtual void draw_text(const std::string& text, float x, float y,
                           Color c, float size = 13.0f, bool bold = false,
                           bool monospace = false) = 0;

    virtual float measure_text(const std::string& text, float size = 13.0f,
                               bool bold = false, bool monospace = false) = 0;
    virtual float font_ascent(float size = 13.0f, bool monospace = false) = 0;
    virtual float font_descent(float size = 13.0f, bool monospace = false) = 0;
    virtual float font_height(float size = 13.0f, bool monospace = false) = 0;
};

class Window;

struct WindowDelegate {
    virtual ~WindowDelegate() = default;
    virtual void on_paint(DrawContext& ctx, const Rect& dirty) = 0;
    virtual void on_resize(int width, int height) {}
    virtual void on_mouse_down(const MouseEvent&) {}
    virtual void on_mouse_up(const MouseEvent&) {}
    virtual void on_mouse_move(const MouseEvent&) {}
    virtual void on_mouse_scroll(const MouseEvent&) {}
    virtual void on_mouse_enter() {}
    virtual void on_mouse_leave() {}
    virtual void on_key_down(const KeyEvent&) {}
    virtual void on_key_up(const KeyEvent&) {}
    virtual void on_text_input(const std::string& utf8) {}
    virtual void on_focus_changed(bool focused) {}
    virtual bool on_close() { return true; }
};

class Window {
public:
    virtual ~Window() = default;
    virtual void show() = 0;
    virtual void close() = 0;
    virtual void invalidate() = 0;
    virtual void invalidate_rect(const Rect& r) = 0;
    virtual void set_title(const std::string& title) = 0;
    virtual Size content_size() const = 0;
    virtual float scale_factor() const = 0;
    virtual void set_cursor(CursorType c) = 0;
    virtual void capture_mouse() = 0;
    virtual void release_mouse() = 0;
    virtual void set_delegate(WindowDelegate* d) = 0;

    // Clipboard helpers (process-global; window param chosen for X11 selection).
    virtual void set_clipboard_text(const std::string& utf8) = 0;
    virtual std::string get_clipboard_text() = 0;

    // Schedule a callback on the UI thread after `delay_ms`. Used for blink
    // timers, deferred work, etc.
    virtual void schedule_timer(int delay_ms, std::function<void()> fn) = 0;
};

class Platform {
public:
    virtual ~Platform() = default;
    virtual std::unique_ptr<Window> create_window(const std::string& title,
                                                  int width, int height) = 0;
    virtual int run() = 0;
    virtual void quit(int code = 0) = 0;
    virtual void post_to_main(std::function<void()> fn) = 0;

    // Returns the OS-specific data directory (creating it if necessary).
    // ~/Library/Application Support/Pancakes on macOS,
    // %APPDATA%/Pancakes on Windows,
    // $XDG_DATA_HOME/pancakes (or ~/.local/share/pancakes) elsewhere.
    virtual std::string data_dir() = 0;

    // Open a system file dialog. Returns empty string if cancelled.
    virtual std::string open_file_dialog(const std::string& title,
                                         const std::vector<std::string>& filters) = 0;
    virtual std::string save_file_dialog(const std::string& title,
                                         const std::string& default_name) = 0;
};

Platform& platform();

}  // namespace pancakes
