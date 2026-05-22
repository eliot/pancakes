// Cocoa platform backend for Pancakes.
//
// We deliberately do not subclass NSTextField/NSTableView/etc. — the entire UI
// renders into a single custom NSView via Core Graphics. That gives the same
// pixel-identical look across platforms with the least Objective-C surface
// area.

#import <Cocoa/Cocoa.h>
#import <CoreText/CoreText.h>

#include "../platform.h"
#include "../platform_internal.h"
#include "../../ui/theme.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace {

pancakes::Color color_from_ns(NSColor* c) {
    NSColor* rgb = [c colorUsingColorSpace:[NSColorSpace sRGBColorSpace]];
    if (!rgb) return pancakes::Color::rgb(0, 0, 0);
    CGFloat r = 0, g = 0, b = 0, a = 1;
    [rgb getRed:&r green:&g blue:&b alpha:&a];
    return pancakes::Color::rgba((uint8_t)(r * 255), (uint8_t)(g * 255),
                                 (uint8_t)(b * 255), (uint8_t)(a * 255));
}

// Reads the current NSAppearance's system colors into the global theme. Must
// be called inside an `NSAppearance performAsCurrentDrawingAppearance:` block
// for dynamic colors (controlAccentColor etc.) to resolve correctly.
void load_theme_from_appearance(NSAppearance* app) {
    auto fill = ^{
        pancakes::ui::Theme& t = pancakes::ui::mutable_theme();
        // Leave room for the traffic-light buttons at the top-left of the
        // window when the title bar is unified with our toolbar.
        t.titlebar_inset_top  = 28.0f;
        t.titlebar_inset_left = 78.0f;
        NSAppearanceName best = [app bestMatchFromAppearancesWithNames:@[
            NSAppearanceNameAqua, NSAppearanceNameDarkAqua,
            NSAppearanceNameVibrantLight, NSAppearanceNameVibrantDark,
        ]];
        bool dark = [best isEqualToString:NSAppearanceNameDarkAqua] ||
                    [best isEqualToString:NSAppearanceNameVibrantDark];

        t.bg            = color_from_ns([NSColor windowBackgroundColor]);
        t.panel         = color_from_ns([NSColor controlBackgroundColor]);
        t.panel_alt     = color_from_ns([NSColor underPageBackgroundColor]);
        t.editor_bg     = color_from_ns([NSColor textBackgroundColor]);
        // Native NSTextField/NSPopUpButton background.
        t.input_bg      = color_from_ns([NSColor textBackgroundColor]);
        t.row_alt       = color_from_ns([NSColor alternatingContentBackgroundColors][1]);
        t.row_hover     = color_from_ns([[NSColor controlAccentColor] colorWithAlphaComponent:0.10]);
        t.row_selected  = color_from_ns([NSColor selectedContentBackgroundColor]);

        t.border        = color_from_ns([NSColor separatorColor]);
        t.border_strong = color_from_ns([[NSColor separatorColor] blendedColorWithFraction:0.4 ofColor:[NSColor labelColor]]);
        t.separator     = color_from_ns([NSColor separatorColor]);

        t.text          = color_from_ns([NSColor labelColor]);
        t.text_dim      = color_from_ns([NSColor secondaryLabelColor]);
        t.text_muted    = color_from_ns([NSColor tertiaryLabelColor]);
        t.text_inverse  = color_from_ns([NSColor textBackgroundColor]);

        t.accent        = color_from_ns([NSColor controlAccentColor]);
        t.accent_hover  = color_from_ns([[NSColor controlAccentColor] blendedColorWithFraction:0.15 ofColor:[NSColor whiteColor]]);
        t.accent_pressed = color_from_ns([[NSColor controlAccentColor] blendedColorWithFraction:0.15 ofColor:[NSColor blackColor]]);
        t.success       = color_from_ns([NSColor systemGreenColor]);
        t.warning       = color_from_ns([NSColor systemOrangeColor]);
        t.error         = color_from_ns([NSColor systemRedColor]);

        // Xcode-ish syntax colors that adapt to dark/light.
        if (dark) {
            t.syn_keyword    = pancakes::Color::hex(0xFC5FA3);
            t.syn_string     = pancakes::Color::hex(0xFC6A5D);
            t.syn_number     = pancakes::Color::hex(0xD0BF69);
            t.syn_comment    = pancakes::Color::hex(0x6C7986);
            t.syn_operator   = color_from_ns([NSColor labelColor]);
            t.syn_identifier = color_from_ns([NSColor labelColor]);
        } else {
            t.syn_keyword    = pancakes::Color::hex(0xAD3DA4);
            t.syn_string     = pancakes::Color::hex(0xC41A16);
            t.syn_number     = pancakes::Color::hex(0x1C00CF);
            t.syn_comment    = pancakes::Color::hex(0x707F8C);
            t.syn_operator   = color_from_ns([NSColor labelColor]);
            t.syn_identifier = color_from_ns([NSColor labelColor]);
        }
    };

    if (@available(macOS 11.0, *)) {
        [app performAsCurrentDrawingAppearance:fill];
    } else {
        NSAppearance* prev = [NSAppearance currentAppearance];
        [NSAppearance setCurrentAppearance:app];
        fill();
        [NSAppearance setCurrentAppearance:prev];
    }
}

CGColorRef make_cg_color(pancakes::Color c) {
    CGFloat comps[4] = {c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f};
    static CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    return CGColorCreate(cs, comps);
}

void set_fill(CGContextRef ctx, pancakes::Color c) {
    CGContextSetRGBFillColor(ctx, c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f);
}
void set_stroke(CGContextRef ctx, pancakes::Color c) {
    CGContextSetRGBStrokeColor(ctx, c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f);
}

CTFontRef ui_font(float size, bool bold, bool monospace) {
    NSFont* nsfont;
    if (monospace) {
        nsfont = [NSFont monospacedSystemFontOfSize:size
                                              weight:bold ? NSFontWeightBold
                                                          : NSFontWeightRegular];
    } else if (bold) {
        nsfont = [NSFont boldSystemFontOfSize:size];
    } else {
        nsfont = [NSFont systemFontOfSize:size];
    }
    return (__bridge CTFontRef)nsfont;
}

class CocoaDrawContext final : public pancakes::DrawContext {
public:
    CocoaDrawContext(CGContextRef ctx, float h) : ctx_(ctx), view_h_(h) {
        // The host NSView is `isFlipped: YES`, so AppKit already gives us a
        // top-left, Y-down coordinate system. We don't add another flip here —
        // we only counter-flip locally in draw_text so glyphs render upright
        // in this Y-down space.
        CGContextSaveGState(ctx_);
    }
    ~CocoaDrawContext() override {
        // Pop any clip/translate the caller forgot to balance.
        for (size_t i = 0; i < clip_depth_; ++i) CGContextRestoreGState(ctx_);
        for (size_t i = 0; i < tx_depth_; ++i)   CGContextRestoreGState(ctx_);
        CGContextRestoreGState(ctx_);
    }

    void push_clip(const pancakes::Rect& r) override {
        CGContextSaveGState(ctx_);
        CGContextClipToRect(ctx_, CGRectMake(r.x, r.y, r.w, r.h));
        ++clip_depth_;
    }
    void pop_clip() override {
        if (clip_depth_ == 0) return;
        CGContextRestoreGState(ctx_);
        --clip_depth_;
    }
    void push_translate(float dx, float dy) override {
        CGContextSaveGState(ctx_);
        CGContextTranslateCTM(ctx_, dx, dy);
        ++tx_depth_;
    }
    void pop_translate() override {
        if (tx_depth_ == 0) return;
        CGContextRestoreGState(ctx_);
        --tx_depth_;
    }

    void fill_rect(const pancakes::Rect& r, pancakes::Color c) override {
        if (c.a == 0) return;
        set_fill(ctx_, c);
        CGContextFillRect(ctx_, CGRectMake(r.x, r.y, r.w, r.h));
    }
    void stroke_rect(const pancakes::Rect& r, pancakes::Color c, float w) override {
        if (c.a == 0) return;
        set_stroke(ctx_, c);
        CGContextSetLineWidth(ctx_, w);
        CGContextStrokeRect(ctx_, CGRectMake(r.x, r.y, r.w, r.h));
    }
    void fill_rounded_rect(const pancakes::Rect& r, float radius,
                           pancakes::Color c) override {
        if (c.a == 0) return;
        CGPathRef path = CGPathCreateWithRoundedRect(
            CGRectMake(r.x, r.y, r.w, r.h), radius, radius, nullptr);
        set_fill(ctx_, c);
        CGContextAddPath(ctx_, path);
        CGContextFillPath(ctx_);
        CGPathRelease(path);
    }
    void stroke_rounded_rect(const pancakes::Rect& r, float radius,
                             pancakes::Color c, float w) override {
        if (c.a == 0) return;
        CGPathRef path = CGPathCreateWithRoundedRect(
            CGRectMake(r.x, r.y, r.w, r.h), radius, radius, nullptr);
        set_stroke(ctx_, c);
        CGContextSetLineWidth(ctx_, w);
        CGContextAddPath(ctx_, path);
        CGContextStrokePath(ctx_);
        CGPathRelease(path);
    }
    void draw_line(float x1, float y1, float x2, float y2,
                   pancakes::Color c, float w) override {
        if (c.a == 0) return;
        set_stroke(ctx_, c);
        CGContextSetLineWidth(ctx_, w);
        CGContextBeginPath(ctx_);
        CGContextMoveToPoint(ctx_, x1, y1);
        CGContextAddLineToPoint(ctx_, x2, y2);
        CGContextStrokePath(ctx_);
    }
    void draw_text(const std::string& text, float x, float y,
                   pancakes::Color c, float size, bool bold, bool mono) override {
        if (c.a == 0 || text.empty()) return;
        CTFontRef font = ui_font(size, bold, mono);
        CFStringRef str = CFStringCreateWithBytes(
            kCFAllocatorDefault, (const UInt8*)text.data(), text.size(),
            kCFStringEncodingUTF8, false);
        if (!str) return;

        CGColorRef cg = make_cg_color(c);
        CFStringRef keys[] = {kCTFontAttributeName, kCTForegroundColorAttributeName};
        CFTypeRef vals[] = {font, cg};
        CFDictionaryRef attrs = CFDictionaryCreate(
            kCFAllocatorDefault, (const void**)keys, (const void**)vals, 2,
            &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        CFAttributedStringRef astr = CFAttributedStringCreate(
            kCFAllocatorDefault, str, attrs);
        CTLineRef line = CTLineCreateWithAttributedString(astr);

        // Y coordinate is the baseline. Our flipped CTM means we draw text
        // upright but the y axis grows downward, so we need to invert the
        // Y axis just for text since CoreText draws in its own coords.
        CGContextSaveGState(ctx_);
        CGContextTranslateCTM(ctx_, x, y);
        CGContextScaleCTM(ctx_, 1, -1);
        CGContextSetTextPosition(ctx_, 0, 0);
        CTLineDraw(line, ctx_);
        CGContextRestoreGState(ctx_);

        CFRelease(line);
        CFRelease(astr);
        CFRelease(attrs);
        CFRelease(str);
        CGColorRelease(cg);
    }
    float measure_text(const std::string& text, float size, bool bold, bool mono) override {
        if (text.empty()) return 0;
        CTFontRef font = ui_font(size, bold, mono);
        CFStringRef str = CFStringCreateWithBytes(
            kCFAllocatorDefault, (const UInt8*)text.data(), text.size(),
            kCFStringEncodingUTF8, false);
        if (!str) return 0;
        CFStringRef keys[] = {kCTFontAttributeName};
        CFTypeRef vals[] = {font};
        CFDictionaryRef attrs = CFDictionaryCreate(
            kCFAllocatorDefault, (const void**)keys, (const void**)vals, 1,
            &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        CFAttributedStringRef astr = CFAttributedStringCreate(
            kCFAllocatorDefault, str, attrs);
        CTLineRef line = CTLineCreateWithAttributedString(astr);
        double w = CTLineGetTypographicBounds(line, nullptr, nullptr, nullptr);
        CFRelease(line);
        CFRelease(astr);
        CFRelease(attrs);
        CFRelease(str);
        return (float)w;
    }
    float font_ascent(float size, bool mono) override {
        return CTFontGetAscent(ui_font(size, false, mono));
    }
    float font_descent(float size, bool mono) override {
        return CTFontGetDescent(ui_font(size, false, mono));
    }
    float font_height(float size, bool mono) override {
        CTFontRef f = ui_font(size, false, mono);
        return CTFontGetAscent(f) + CTFontGetDescent(f) + CTFontGetLeading(f);
    }

private:
    CGContextRef ctx_;
    float view_h_;
    size_t clip_depth_ = 0;
    size_t tx_depth_ = 0;
};

}  // namespace

// =============================================================================
// PancakesView — custom NSView that hosts the rendering and forwards events
// =============================================================================

@class PancakesView;

@interface PancakesView : NSView <NSTextInputClient> {
@public
    pancakes::WindowDelegate* delegate_;
    NSTrackingArea* tracking_;
    NSCursor* current_cursor_;
}
@end

@implementation PancakesView

- (instancetype)initWithFrame:(NSRect)f {
    self = [super initWithFrame:f];
    if (self) {
        delegate_ = nullptr;
        tracking_ = nil;
        current_cursor_ = [NSCursor arrowCursor];
        [self setWantsLayer:YES];
    }
    return self;
}

- (BOOL)isFlipped { return YES; }     // top-left origin
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)wantsUpdateLayer { return NO; }

- (void)updateTrackingAreas {
    if (tracking_) [self removeTrackingArea:tracking_];
    NSTrackingAreaOptions opts = NSTrackingMouseMoved | NSTrackingActiveInKeyWindow |
                                 NSTrackingMouseEnteredAndExited |
                                 NSTrackingInVisibleRect;
    tracking_ = [[NSTrackingArea alloc] initWithRect:[self bounds]
                                              options:opts
                                                owner:self
                                             userInfo:nil];
    [self addTrackingArea:tracking_];
}

- (void)drawRect:(NSRect)dirty {
    if (!delegate_) return;
    NSGraphicsContext* gc = [NSGraphicsContext currentContext];
    CGContextRef cg = (CGContextRef)[gc CGContext];
    NSRect b = [self bounds];

    CocoaDrawContext ctx(cg, (float)b.size.height);
    delegate_->on_paint(ctx, {(float)dirty.origin.x,
                              (float)dirty.origin.y,
                              (float)dirty.size.width,
                              (float)dirty.size.height});
}

- (void)resetCursorRects {
    if (current_cursor_) {
        [self addCursorRect:[self bounds] cursor:current_cursor_];
    }
}

- (void)setCursorType:(pancakes::CursorType)c {
    NSCursor* nc = [NSCursor arrowCursor];
    switch (c) {
        case pancakes::CursorType::Pointer: nc = [NSCursor pointingHandCursor]; break;
        case pancakes::CursorType::IBeam:   nc = [NSCursor IBeamCursor]; break;
        case pancakes::CursorType::ResizeHorizontal: nc = [NSCursor resizeLeftRightCursor]; break;
        case pancakes::CursorType::ResizeVertical:   nc = [NSCursor resizeUpDownCursor]; break;
        default: break;
    }
    if (nc != current_cursor_) {
        current_cursor_ = nc;
        [[self window] invalidateCursorRectsForView:self];
    }
}

- (pancakes::MouseEvent)mouseEvent:(NSEvent*)e button:(pancakes::MouseButton)btn {
    NSPoint p = [self convertPoint:[e locationInWindow] fromView:nil];
    pancakes::MouseEvent me;
    me.x = (float)p.x;
    me.y = (float)p.y;
    me.button = btn;
    me.click_count = (int)[e clickCount];
    NSEventModifierFlags m = [e modifierFlags];
    me.mods.shift = (m & NSEventModifierFlagShift) != 0;
    me.mods.ctrl  = (m & NSEventModifierFlagControl) != 0;
    me.mods.alt   = (m & NSEventModifierFlagOption) != 0;
    me.mods.meta  = (m & NSEventModifierFlagCommand) != 0;
    return me;
}

- (void)mouseDown:(NSEvent*)e {
    if (delegate_) delegate_->on_mouse_down([self mouseEvent:e button:pancakes::MouseButton::Left]);
}
- (void)mouseUp:(NSEvent*)e {
    if (delegate_) delegate_->on_mouse_up([self mouseEvent:e button:pancakes::MouseButton::Left]);
}
- (void)mouseDragged:(NSEvent*)e {
    if (delegate_) delegate_->on_mouse_move([self mouseEvent:e button:pancakes::MouseButton::Left]);
}
- (void)mouseMoved:(NSEvent*)e {
    if (delegate_) delegate_->on_mouse_move([self mouseEvent:e button:pancakes::MouseButton::Left]);
}
- (void)mouseEntered:(NSEvent*)e {}
- (void)mouseExited:(NSEvent*)e {
    if (delegate_) delegate_->on_mouse_leave();
}
- (void)rightMouseDown:(NSEvent*)e {
    if (delegate_) delegate_->on_mouse_down([self mouseEvent:e button:pancakes::MouseButton::Right]);
}
- (void)rightMouseUp:(NSEvent*)e {
    if (delegate_) delegate_->on_mouse_up([self mouseEvent:e button:pancakes::MouseButton::Right]);
}
- (void)scrollWheel:(NSEvent*)e {
    if (!delegate_) return;
    pancakes::MouseEvent me = [self mouseEvent:e button:pancakes::MouseButton::Middle];
    me.scroll_x = (float)[e scrollingDeltaX] / 4;
    me.scroll_y = (float)[e scrollingDeltaY] / 4;
    delegate_->on_mouse_scroll(me);
}

- (pancakes::KeyEvent)keyEventFor:(NSEvent*)e {
    pancakes::KeyEvent k;
    NSEventModifierFlags m = [e modifierFlags];
    k.mods.shift = (m & NSEventModifierFlagShift) != 0;
    k.mods.ctrl  = (m & NSEventModifierFlagControl) != 0;
    k.mods.alt   = (m & NSEventModifierFlagOption) != 0;
    k.mods.meta  = (m & NSEventModifierFlagCommand) != 0;
    k.is_repeat = [e isARepeat];
    unsigned short kc = [e keyCode];
    using K = pancakes::KeyCode;
    switch (kc) {
        case 0x33: k.code = K::Backspace; break;
        case 0x30: k.code = K::Tab; break;
        case 0x24: k.code = K::Return; break;
        case 0x35: k.code = K::Escape; break;
        case 0x31: k.code = K::Space; break;
        case 0x7B: k.code = K::Left; break;
        case 0x7C: k.code = K::Right; break;
        case 0x7E: k.code = K::Up; break;
        case 0x7D: k.code = K::Down; break;
        case 0x73: k.code = K::Home; break;
        case 0x77: k.code = K::End; break;
        case 0x74: k.code = K::PageUp; break;
        case 0x79: k.code = K::PageDown; break;
        case 0x75: k.code = K::Delete; break;
        case 0x72: k.code = K::Insert; break;
        case 0x7A: k.code = K::F1; break;
        case 0x78: k.code = K::F2; break;
        case 0x63: k.code = K::F3; break;
        case 0x76: k.code = K::F4; break;
        case 0x60: k.code = K::F5; break;
        case 0x61: k.code = K::F6; break;
        case 0x62: k.code = K::F7; break;
        case 0x64: k.code = K::F8; break;
        case 0x65: k.code = K::F9; break;
        case 0x6D: k.code = K::F10; break;
        case 0x67: k.code = K::F11; break;
        case 0x6F: k.code = K::F12; break;
        default: {
            NSString* s = [e charactersIgnoringModifiers];
            if ([s length] > 0) {
                unichar c = [s characterAtIndex:0];
                if (c >= 'a' && c <= 'z')
                    k.code = (K)((int)K::A + (c - 'a'));
                else if (c >= 'A' && c <= 'Z')
                    k.code = (K)((int)K::A + (c - 'A'));
                else if (c >= '0' && c <= '9')
                    k.code = (K)((int)K::Num0 + (c - '0'));
            }
            break;
        }
    }
    NSString* chars = [e characters];
    if (chars && [chars length] > 0) {
        const char* utf = [chars UTF8String];
        if (utf) k.text = utf;
    }
    return k;
}

- (void)keyDown:(NSEvent*)e {
    if (!delegate_) return;
    pancakes::KeyEvent k = [self keyEventFor:e];
    delegate_->on_key_down(k);
    // Forward printable text. We bypass interpretKeyEvents to keep the input
    // pipeline simple — this works fine for ASCII / Latin input.
    if (!k.mods.meta && !k.mods.ctrl && !k.text.empty()) {
        unsigned char c0 = (unsigned char)k.text[0];
        bool printable = (c0 >= 0x20) || c0 == '\t';
        if (printable && c0 != 0x7f) {
            delegate_->on_text_input(k.text);
        }
    }
}

- (void)keyUp:(NSEvent*)e {
    if (!delegate_) return;
    pancakes::KeyEvent k = [self keyEventFor:e];
    delegate_->on_key_up(k);
}

// NSTextInputClient stubs — required for IME input. We're not using marked
// text yet, but conforming to the protocol prevents AppKit from stealing
// keystrokes for IME-related behaviors.
- (void)insertText:(id)s replacementRange:(NSRange)r {}
- (void)doCommandBySelector:(SEL)sel {}
- (void)setMarkedText:(id)s selectedRange:(NSRange)sr replacementRange:(NSRange)rr {}
- (void)unmarkText {}
- (NSRange)selectedRange { return NSMakeRange(NSNotFound, 0); }
- (NSRange)markedRange { return NSMakeRange(NSNotFound, 0); }
- (BOOL)hasMarkedText { return NO; }
- (NSAttributedString*)attributedSubstringForProposedRange:(NSRange)r actualRange:(NSRangePointer)a { return nil; }
- (NSArray*)validAttributesForMarkedText { return @[]; }
- (NSRect)firstRectForCharacterRange:(NSRange)r actualRange:(NSRangePointer)a { return NSZeroRect; }
- (NSUInteger)characterIndexForPoint:(NSPoint)p { return 0; }

@end

// =============================================================================
// Window
// =============================================================================

@interface PancakesWindowDelegate : NSObject <NSWindowDelegate> {
@public
    NSWindow* observed_window_;
}
@property (nonatomic, assign) pancakes::WindowDelegate* cppDelegate;
@end

@implementation PancakesWindowDelegate

- (BOOL)windowShouldClose:(NSWindow*)sender {
    if (_cppDelegate && !_cppDelegate->on_close()) return NO;
    [NSApp terminate:nil];
    return YES;
}

- (void)windowDidResize:(NSNotification*)n {
    NSWindow* w = (NSWindow*)[n object];
    NSView* v = [w contentView];
    NSRect b = [v bounds];
    if (_cppDelegate) _cppDelegate->on_resize((int)b.size.width, (int)b.size.height);
}

- (void)windowDidBecomeKey:(NSNotification*)n {
    if (_cppDelegate) _cppDelegate->on_focus_changed(true);
}

- (void)windowDidResignKey:(NSNotification*)n {
    if (_cppDelegate) _cppDelegate->on_focus_changed(false);
}

- (void)observeValueForKeyPath:(NSString*)keyPath
                      ofObject:(id)object
                        change:(NSDictionary*)change
                       context:(void*)context {
    if ([keyPath isEqualToString:@"effectiveAppearance"] && observed_window_) {
        load_theme_from_appearance([observed_window_ effectiveAppearance]);
        [[observed_window_ contentView] setNeedsDisplay:YES];
    }
}

@end

namespace {

class CocoaWindow final : public pancakes::Window {
public:
    CocoaWindow(NSWindow* w, PancakesView* v, PancakesWindowDelegate* d)
        : window_(w), view_(v), wdel_(d) {}

    ~CocoaWindow() override {
        // ARC-managed; just nil out.
        view_ = nil;
        window_ = nil;
        wdel_ = nil;
    }

    void show() override {
        [window_ makeKeyAndOrderFront:nil];
    }
    void close() override {
        [window_ close];
    }
    void invalidate() override {
        [view_ setNeedsDisplay:YES];
    }
    void invalidate_rect(const pancakes::Rect& r) override {
        [view_ setNeedsDisplayInRect:NSMakeRect(r.x, r.y, r.w, r.h)];
    }
    void set_title(const std::string& t) override {
        [window_ setTitle:[NSString stringWithUTF8String:t.c_str()]];
    }
    pancakes::Size content_size() const override {
        NSRect b = [[window_ contentView] bounds];
        return {(float)b.size.width, (float)b.size.height};
    }
    float scale_factor() const override {
        return (float)[window_ backingScaleFactor];
    }
    void set_cursor(pancakes::CursorType c) override {
        [view_ setCursorType:c];
    }
    void capture_mouse() override {}
    void release_mouse() override {}
    void set_delegate(pancakes::WindowDelegate* d) override {
        view_->delegate_ = d;
        wdel_.cppDelegate = d;
    }
    void set_clipboard_text(const std::string& utf8) override {
        NSPasteboard* pb = [NSPasteboard generalPasteboard];
        [pb clearContents];
        [pb setString:[NSString stringWithUTF8String:utf8.c_str()]
              forType:NSPasteboardTypeString];
    }
    std::string get_clipboard_text() override {
        NSPasteboard* pb = [NSPasteboard generalPasteboard];
        NSString* s = [pb stringForType:NSPasteboardTypeString];
        if (!s) return "";
        return std::string([s UTF8String]);
    }
    void schedule_timer(int delay_ms, std::function<void()> fn) override {
        // Capture by copy; dispatch on main queue.
        auto* block = new std::function<void()>(std::move(fn));
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, delay_ms * NSEC_PER_MSEC),
                       dispatch_get_main_queue(), ^{
            (*block)();
            delete block;
        });
    }

private:
    NSWindow* window_;
    PancakesView* view_;
    PancakesWindowDelegate* wdel_;
};

class CocoaPlatform final : public pancakes::Platform {
public:
    std::unique_ptr<pancakes::Window> create_window(const std::string& title,
                                                    int w, int h) override {
        @autoreleasepool {
            NSRect rect = NSMakeRect(0, 0, w, h);
            NSUInteger style = NSWindowStyleMaskTitled |
                               NSWindowStyleMaskClosable |
                               NSWindowStyleMaskResizable |
                               NSWindowStyleMaskMiniaturizable |
                               NSWindowStyleMaskFullSizeContentView;
            NSWindow* nsw = [[NSWindow alloc] initWithContentRect:rect
                                                         styleMask:style
                                                           backing:NSBackingStoreBuffered
                                                             defer:NO];
            [nsw setTitle:[NSString stringWithUTF8String:title.c_str()]];
            [nsw setTitlebarAppearsTransparent:YES];
            [nsw setMovableByWindowBackground:NO];
            // Modern unified-toolbar look: hide the title text but keep the
            // traffic lights against our toolbar background.
            [nsw setTitleVisibility:NSWindowTitleHidden];
            [nsw center];

            PancakesView* view = [[PancakesView alloc] initWithFrame:rect];
            [nsw setContentView:view];
            [nsw makeFirstResponder:view];

            PancakesWindowDelegate* wd = [[PancakesWindowDelegate alloc] init];
            wd->observed_window_ = nsw;
            [nsw setDelegate:wd];
            // React to live appearance changes (light↔dark, accent color
            // change in System Settings).
            [nsw addObserver:wd
                  forKeyPath:@"effectiveAppearance"
                     options:0
                     context:nullptr];

            // Pick up the system colors NOW so the first frame is themed.
            load_theme_from_appearance([nsw effectiveAppearance]);

            return std::make_unique<CocoaWindow>(nsw, view, wd);
        }
    }

    int run() override {
        @autoreleasepool {
            [NSApplication sharedApplication];
            [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];

            // Build a minimal menu bar with Quit so Cmd+Q works.
            NSMenu* main = [[NSMenu alloc] init];
            NSMenuItem* appItem = [[NSMenuItem alloc] init];
            [main addItem:appItem];
            [NSApp setMainMenu:main];

            NSMenu* appMenu = [[NSMenu alloc] init];
            NSString* quit = [NSString stringWithFormat:@"Quit %@",
                              [[NSProcessInfo processInfo] processName]];
            NSMenuItem* quitItem = [[NSMenuItem alloc] initWithTitle:quit
                                                              action:@selector(terminate:)
                                                       keyEquivalent:@"q"];
            [appMenu addItem:quitItem];
            [appItem setSubmenu:appMenu];

            [NSApp activateIgnoringOtherApps:YES];
            [NSApp run];
        }
        return 0;
    }

    void quit(int code) override { [NSApp terminate:nil]; }

    void post_to_main(std::function<void()> fn) override {
        auto* block = new std::function<void()>(std::move(fn));
        dispatch_async(dispatch_get_main_queue(), ^{
            (*block)();
            delete block;
        });
    }

    std::string data_dir() override {
        NSArray* dirs = NSSearchPathForDirectoriesInDomains(
            NSApplicationSupportDirectory, NSUserDomainMask, YES);
        NSString* base = [dirs firstObject];
        if (!base) base = NSHomeDirectory();
        NSString* path = [base stringByAppendingPathComponent:@"Pancakes"];
        [[NSFileManager defaultManager] createDirectoryAtPath:path
                                  withIntermediateDirectories:YES
                                                   attributes:nil
                                                        error:nil];
        return std::string([path UTF8String]);
    }

    std::string open_file_dialog(const std::string& title,
                                 const std::vector<std::string>& filters) override {
        @autoreleasepool {
            NSOpenPanel* panel = [NSOpenPanel openPanel];
            [panel setTitle:[NSString stringWithUTF8String:title.c_str()]];
            [panel setCanChooseFiles:YES];
            [panel setCanChooseDirectories:NO];
            [panel setAllowsMultipleSelection:NO];
            if (!filters.empty()) {
                NSMutableArray* a = [NSMutableArray array];
                for (const auto& f : filters)
                    [a addObject:[NSString stringWithUTF8String:f.c_str()]];
                [panel setAllowedFileTypes:a];
            }
            if ([panel runModal] == NSModalResponseOK) {
                NSURL* url = [[panel URLs] firstObject];
                if (url) return std::string([[url path] UTF8String]);
            }
            return "";
        }
    }

    std::string save_file_dialog(const std::string& title,
                                 const std::string& def) override {
        @autoreleasepool {
            NSSavePanel* panel = [NSSavePanel savePanel];
            [panel setTitle:[NSString stringWithUTF8String:title.c_str()]];
            if (!def.empty())
                [panel setNameFieldStringValue:[NSString stringWithUTF8String:def.c_str()]];
            if ([panel runModal] == NSModalResponseOK) {
                return std::string([[[panel URL] path] UTF8String]);
            }
            return "";
        }
    }
};

}  // namespace

namespace pancakes {

namespace {
struct CocoaInit {
    CocoaPlatform plat;
    CocoaInit() { detail::register_platform(&plat); }
};
CocoaInit g_cocoa_init;
}  // namespace

}  // namespace pancakes
