// term_config.h - settings of the built-in terminal, read from %APPDATA%\ELFiles\terminal.ini.
// The keys follow WezTerm's configuration names so values can be copied from a .wezterm.lua:
//   default_prog = pwsh -NoLogo
//   color_scheme = Catppuccin Mocha
//   font = JetBrainsMono Nerd Font
//   font_fallback = Segoe UI Emoji
//   font_size = 12            (points, as in WezTerm)
//   line_height = 1.2
//   window_padding = 10       (or window_padding_left / _right / _top / _bottom, DIP)
//   window_background_opacity = 0.95
//   text_background_opacity = 1.0
//   default_cursor_style = BlinkingBlock   (Steady|Blinking + Block|Bar|Underline)
//   hide_tab_bar_if_only_one_tab = true
//   show_tab_index_in_tab_bar = true
//   foreground / background / cursor_bg / cursor_fg / selection_bg = #RRGGBB
//   ansi = #.. #.. (8 colors), brights = #.. (8 colors)
// One "key = value" per line. A line starting with ';' or '#' is a comment, and so is the rest of a line after
// " ;". Quotes and a trailing comma around a value are dropped (lines copied from Lua). Unknown keys and bad values
// are ignored.
#pragma once
#include <stdint.h>
#include <string>
#include <vector>

#include "term_api.h"

struct TermScheme {
    uint32_t ansi[16];         // 0xFFRRGGBB
    uint32_t fg, bg, cursor, cursor_text, selection;
};

// Built-in schemes (names as in WezTerm), matched without regard to case, spaces and a " (Gogh)" style suffix.
TERM_API bool term_find_scheme(const std::wstring& name, TermScheme& out);
TERM_API const std::vector<std::wstring>& term_scheme_names();
// "#RRGGBB", "#RGB" or "RRGGBB" -> 0xFFRRGGBB.
TERM_API bool term_parse_color(const std::wstring& s, uint32_t& out);

enum TermCursorShape { TC_BLOCK, TC_BAR, TC_UNDERLINE };

struct TermConfig {
    std::wstring shell;                       // default_prog; empty: ConsoleShell in the registry, else detected
    std::wstring scheme;                      // color_scheme as written
    bool has_scheme = false;                  // scheme names a built-in one: `colors` holds it
    TermScheme colors = {};
    // Single colors given in the file (0 = not given); they apply over the scheme or over ELFiles's own colors.
    uint32_t fg = 0, bg = 0, cursor = 0, cursor_text = 0, selection = 0;
    uint32_t ansi[16] = {};
    std::wstring font;                        // empty: the code font of the preview pane
    std::vector<std::wstring> fallback;       // fonts tried for characters the main font lacks
    float font_size = 0.0f;                   // points; 0: ELFiles's default
    float line_height = 1.0f;                 // multiplier of the font's line height
    float pad_l = 8.0f, pad_r = 14.0f, pad_t = 0.0f, pad_b = 4.0f;   // DIP around the text
    float bg_opacity = 1.0f;                  // window_background_opacity: the panel's background
    float text_bg_opacity = 1.0f;             // text_background_opacity: colored cell backgrounds
    TermCursorShape cursor_shape = TC_BLOCK;
    bool cursor_blink = false;
    bool hide_single_tab = false;             // hide_tab_bar_if_only_one_tab
    bool show_tab_index = false;              // show_tab_index_in_tab_bar
};

TERM_API TermConfig term_parse_config(const std::wstring& text);
// The file written when it does not exist yet (every setting commented out, with its default).
TERM_API std::wstring term_default_config_text();
