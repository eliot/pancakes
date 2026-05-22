// Centralized color palette and metrics. The same values are used by every
// widget so that adjusting these has a global effect.
#pragma once

#include "../platform/platform.h"

namespace pancakes::ui {

struct Theme {
    // Backgrounds.
    Color bg              = Color::hex(0x1e1f22);
    Color panel           = Color::hex(0x2b2d30);
    Color panel_alt       = Color::hex(0x252629);
    Color editor_bg       = Color::hex(0x1e1f22);
    // Input-field surface — typically lighter than panel_alt and matches the
    // OS's NSTextField/EditControl background.
    Color input_bg        = Color::hex(0x35373b);
    Color row_hover       = Color::hex(0x2f3137);
    Color row_selected    = Color::hex(0x214283);
    Color row_alt         = Color::hex(0x222428);

    // Borders & separators.
    Color border          = Color::hex(0x3a3d42);
    Color border_strong   = Color::hex(0x4a4d52);
    Color separator       = Color::hex(0x35373b);

    // Text.
    Color text            = Color::hex(0xdfe1e5);
    Color text_dim        = Color::hex(0x9aa0a6);
    Color text_muted      = Color::hex(0x6f757c);
    Color text_inverse    = Color::hex(0x1e1f22);

    // Accents.
    Color accent          = Color::hex(0x4c8df6);
    Color accent_hover    = Color::hex(0x69a0ff);
    Color accent_pressed  = Color::hex(0x3a73d8);
    Color success         = Color::hex(0x4caf50);
    Color warning         = Color::hex(0xffa726);
    Color error           = Color::hex(0xef5350);

    // Syntax highlighting.
    Color syn_keyword     = Color::hex(0xcf8e6d);
    Color syn_string      = Color::hex(0x6aab73);
    Color syn_number      = Color::hex(0x2aacb8);
    Color syn_comment     = Color::hex(0x7a7e85);
    Color syn_operator    = Color::hex(0xdfe1e5);
    Color syn_identifier  = Color::hex(0xdfe1e5);

    // Metrics.
    float font_size       = 13.0f;
    float font_size_small = 11.5f;
    float font_size_mono  = 13.0f;
    float row_height      = 22.0f;
    float button_height   = 28.0f;
    float input_height    = 26.0f;
    float scrollbar_size  = 12.0f;
    float padding         = 8.0f;

    // Reserved area at the top-left of the main window for native window
    // controls (e.g., macOS traffic lights). Other platforms leave this 0.
    float titlebar_inset_top  = 0.0f;
    float titlebar_inset_left = 0.0f;
};

const Theme& theme();
Theme& mutable_theme();

}  // namespace pancakes::ui
