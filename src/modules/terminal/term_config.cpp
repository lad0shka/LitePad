// term_config.cpp - terminal.ini: parser and the built-in color schemes.
#include "term_config.h"
#include <wctype.h>
#include <algorithm>
#include <cwchar>
#include <cstdlib>

namespace {

struct SchemeDef {
    const wchar_t* name;
    uint32_t fg, bg, cursor, cursor_text, selection;
    uint32_t ansi[16];
};

// Values as in WezTerm's built-in schemes (RGB; alpha added when read).
const SchemeDef kSchemes[] = {
    {L"Catppuccin Mocha", 0xCDD6F4, 0x1E1E2E, 0xF5E0DC, 0x11111B, 0x585B70,
     {0x45475A, 0xF38BA8, 0xA6E3A1, 0xF9E2AF, 0x89B4FA, 0xF5C2E7, 0x94E2D5, 0xBAC2DE,
      0x585B70, 0xF38BA8, 0xA6E3A1, 0xF9E2AF, 0x89B4FA, 0xF5C2E7, 0x94E2D5, 0xA6ADC8}},
    {L"Catppuccin Macchiato", 0xCAD3F5, 0x24273A, 0xF4DBD6, 0x181926, 0x5B6078,
     {0x494D64, 0xED8796, 0xA6DA95, 0xEED49F, 0x8AADF4, 0xF5BDE6, 0x8BD5CA, 0xB8C0E0,
      0x5B6078, 0xED8796, 0xA6DA95, 0xEED49F, 0x8AADF4, 0xF5BDE6, 0x8BD5CA, 0xA5ADCB}},
    {L"Catppuccin Frappe", 0xC6D0F5, 0x303446, 0xF2D5CF, 0x232634, 0x626880,
     {0x51576D, 0xE78284, 0xA6D189, 0xE5C890, 0x8CAAEE, 0xF4B8E4, 0x81C8BE, 0xB5BFE2,
      0x626880, 0xE78284, 0xA6D189, 0xE5C890, 0x8CAAEE, 0xF4B8E4, 0x81C8BE, 0xA5ADCE}},
    {L"Catppuccin Latte", 0x4C4F69, 0xEFF1F5, 0xDC8A78, 0xEFF1F5, 0xACB0BE,
     {0x5C5F77, 0xD20F39, 0x40A02B, 0xDF8E1D, 0x1E66F5, 0xEA76CB, 0x179299, 0xACB0BE,
      0x6C6F85, 0xD20F39, 0x40A02B, 0xDF8E1D, 0x1E66F5, 0xEA76CB, 0x179299, 0xBCC0CC}},
    {L"Campbell", 0xCCCCCC, 0x0C0C0C, 0xFFFFFF, 0x0C0C0C, 0x444444,
     {0x0C0C0C, 0xC50F1F, 0x13A10E, 0xC19C00, 0x0037DA, 0x881798, 0x3A96DD, 0xCCCCCC,
      0x767676, 0xE74856, 0x16C60C, 0xF9F1A5, 0x3B78FF, 0xB4009E, 0x61D6D6, 0xF2F2F2}},
    {L"One Half Dark", 0xDCDFE4, 0x282C34, 0xA3B3CC, 0x282C34, 0x474E5D,
     {0x282C34, 0xE06C75, 0x98C379, 0xE5C07B, 0x61AFEF, 0xC678DD, 0x56B6C2, 0xDCDFE4,
      0x5A6374, 0xE06C75, 0x98C379, 0xE5C07B, 0x61AFEF, 0xC678DD, 0x56B6C2, 0xDCDFE4}},
    {L"One Half Light", 0x383A42, 0xFAFAFA, 0xBFCEFF, 0x383A42, 0xBFCEFF,
     {0x383A42, 0xE45649, 0x50A14F, 0xC18401, 0x0184BC, 0xA626A4, 0x0997B3, 0xFAFAFA,
      0x4F525D, 0xDF6C75, 0x98C379, 0xE4C07A, 0x61AFEF, 0xC577DD, 0x56B5C1, 0xFFFFFF}},
    {L"Dracula", 0xF8F8F2, 0x282A36, 0xF8F8F2, 0x282A36, 0x44475A,
     {0x21222C, 0xFF5555, 0x50FA7B, 0xF1FA8C, 0xBD93F9, 0xFF79C6, 0x8BE9FD, 0xF8F8F2,
      0x6272A4, 0xFF6E6E, 0x69FF94, 0xFFFFA5, 0xD6ACFF, 0xFF92DF, 0xA4FFFF, 0xFFFFFF}},
    {L"Nord", 0xD8DEE9, 0x2E3440, 0xD8DEE9, 0x2E3440, 0x434C5E,
     {0x3B4252, 0xBF616A, 0xA3BE8C, 0xEBCB8B, 0x81A1C1, 0xB48EAD, 0x88C0D0, 0xE5E9F0,
      0x4C566A, 0xBF616A, 0xA3BE8C, 0xEBCB8B, 0x81A1C1, 0xB48EAD, 0x8FBCBB, 0xECEFF4}},
    {L"Gruvbox Dark", 0xEBDBB2, 0x282828, 0xEBDBB2, 0x282828, 0x665C54,
     {0x282828, 0xCC241D, 0x98971A, 0xD79921, 0x458588, 0xB16286, 0x689D6A, 0xA89984,
      0x928374, 0xFB4934, 0xB8BB26, 0xFABD2F, 0x83A598, 0xD3869B, 0x8EC07C, 0xEBDBB2}},
    {L"Tokyo Night", 0xC0CAF5, 0x1A1B26, 0xC0CAF5, 0x1A1B26, 0x33467C,
     {0x15161E, 0xF7768E, 0x9ECE6A, 0xE0AF68, 0x7AA2F7, 0xBB9AF7, 0x7DCFFF, 0xA9B1D6,
      0x414868, 0xF7768E, 0x9ECE6A, 0xE0AF68, 0x7AA2F7, 0xBB9AF7, 0x7DCFFF, 0xC0CAF5}},
    {L"Solarized Dark", 0x839496, 0x002B36, 0x93A1A1, 0x002B36, 0x073642,
     {0x073642, 0xDC322F, 0x859900, 0xB58900, 0x268BD2, 0xD33682, 0x2AA198, 0xEEE8D5,
      0x002B36, 0xCB4B16, 0x586E75, 0x657B83, 0x839496, 0x6C71C4, 0x93A1A1, 0xFDF6E3}},
    {L"Solarized Light", 0x657B83, 0xFDF6E3, 0x586E75, 0xFDF6E3, 0xEEE8D5,
     {0x073642, 0xDC322F, 0x859900, 0xB58900, 0x268BD2, 0xD33682, 0x2AA198, 0xEEE8D5,
      0x002B36, 0xCB4B16, 0x586E75, 0x657B83, 0x839496, 0x6C71C4, 0x93A1A1, 0xFDF6E3}},
};

// Lower case, letters and digits only; a trailing "(...)" (WezTerm's "(Gogh)", "(base16)") is dropped.
std::wstring scheme_key(const std::wstring& name) {
    std::wstring n = name;
    const size_t paren = n.find(L'(');
    if (paren != std::wstring::npos) n.erase(paren);
    std::wstring k;
    for (wchar_t c : n) {
        if (iswalnum(c)) k.push_back(static_cast<wchar_t>(towlower(c)));
    }
    return k;
}

std::wstring trim(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && iswspace(s[a])) ++a;
    while (b > a && iswspace(s[b - 1])) --b;
    return s.substr(a, b - a);
}

// Strings in quotes ("a", 'b'); none: the whole value as one item.
std::vector<std::wstring> quoted_items(const std::wstring& v) {
    std::vector<std::wstring> out;
    size_t i = 0;
    while (i < v.size()) {
        const wchar_t q = v[i];
        if (q == L'"' || q == L'\'') {
            const size_t e = v.find(q, i + 1);
            if (e == std::wstring::npos) break;
            out.push_back(v.substr(i + 1, e - i - 1));
            i = e + 1;
        } else {
            ++i;
        }
    }
    return out;
}

// A value as written in Lua or ini: quotes, braces and a trailing comma removed.
std::wstring plain_value(std::wstring v) {
    v = trim(v);
    if (!v.empty() && v.back() == L',') v = trim(v.substr(0, v.size() - 1));
    if (v.size() >= 2 && (v.front() == L'"' || v.front() == L'\'') && v.back() == v.front()) {
        v = v.substr(1, v.size() - 2);
    }
    return v;
}

bool parse_bool(const std::wstring& v, bool& out) {
    std::wstring l;
    for (wchar_t c : v) l.push_back(static_cast<wchar_t>(towlower(c)));
    if (l == L"true" || l == L"1" || l == L"yes" || l == L"on") out = true;
    else if (l == L"false" || l == L"0" || l == L"no" || l == L"off") out = false;
    else return false;
    return true;
}

bool parse_float(const std::wstring& v, float lo, float hi, float& out) {
    wchar_t* end = nullptr;
    const double d = wcstod(v.c_str(), &end);
    if (end == v.c_str() || !(d >= lo && d <= hi)) return false;
    out = static_cast<float>(d);
    return true;
}

// Colors in a list: "#aaa", '#bbbbbb', #cccccc separated by spaces / commas.
std::vector<uint32_t> color_list(const std::wstring& v) {
    std::vector<uint32_t> out;
    std::wstring tok;
    auto flush = [&] {
        uint32_t c = 0;
        if (!tok.empty() && term_parse_color(tok, c)) out.push_back(c);
        tok.clear();
    };
    for (wchar_t c : v) {
        if (c == L'#' || iswxdigit(c)) tok.push_back(c);
        else flush();
    }
    flush();
    return out;
}

}  // namespace

bool term_parse_color(const std::wstring& s0, uint32_t& out) {
    std::wstring s = plain_value(s0);
    if (!s.empty() && s[0] == L'#') s.erase(0, 1);
    if (s.size() != 3 && s.size() != 6) return false;
    uint32_t v = 0;
    for (wchar_t c : s) {
        if (!iswxdigit(c)) return false;
        const uint32_t d = c <= L'9' ? static_cast<uint32_t>(c - L'0') : static_cast<uint32_t>(towlower(c) - L'a' + 10);
        v = (v << 4) | d;
        if (s.size() == 3) v = (v << 4) | d;
    }
    out = 0xFF000000u | v;
    return true;
}

bool term_find_scheme(const std::wstring& name, TermScheme& out) {
    const std::wstring key = scheme_key(name);
    if (key.empty()) return false;
    for (const SchemeDef& d : kSchemes) {
        if (scheme_key(d.name) != key) continue;
        for (int i = 0; i < 16; ++i) out.ansi[i] = 0xFF000000u | d.ansi[i];
        out.fg = 0xFF000000u | d.fg;
        out.bg = 0xFF000000u | d.bg;
        out.cursor = 0xFF000000u | d.cursor;
        out.cursor_text = 0xFF000000u | d.cursor_text;
        out.selection = 0xFF000000u | d.selection;
        return true;
    }
    return false;
}

const std::vector<std::wstring>& term_scheme_names() {
    static const std::vector<std::wstring> names = [] {
        std::vector<std::wstring> v;
        for (const SchemeDef& d : kSchemes) v.push_back(d.name);
        return v;
    }();
    return names;
}

namespace {

// One line of the file: false for blank lines, comments and lines without '='. key: lower case, without a
// "config." prefix; raw: the value as written (trimmed, comments after it removed).
bool config_line(std::wstring line, std::wstring& key, std::wstring& raw) {
    line = trim(line);
    if (line.empty() || line[0] == L';' || line[0] == L'#' || line.compare(0, 2, L"--") == 0) return false;
    const size_t cmt = line.find(L" ;");
    if (cmt != std::wstring::npos) line = trim(line.substr(0, cmt));
    const size_t lua_cmt = line.find(L" --");   // a Lua comment after a copied line
    if (lua_cmt != std::wstring::npos) line = trim(line.substr(0, lua_cmt));
    const size_t eq = line.find(L'=');
    if (eq == std::wstring::npos) return false;
    key = trim(line.substr(0, eq));
    if (key.compare(0, 7, L"config.") == 0) key.erase(0, 7);   // copied from .wezterm.lua
    for (wchar_t& ch : key) ch = static_cast<wchar_t>(towlower(ch));
    raw = trim(line.substr(eq + 1));
    return true;
}

// default_prog: a Lua list { "pwsh", "-NoLogo" } as one command line, else the value itself.
std::wstring shell_value(const std::wstring& raw, const std::wstring& v) {
    const std::vector<std::wstring> items = quoted_items(raw);
    if (raw.empty() || raw[0] != L'{' || items.empty()) return v;
    std::wstring cmd;
    for (const std::wstring& it : items) {
        if (!cmd.empty()) cmd.push_back(L' ');
        cmd += it.find(L' ') != std::wstring::npos ? L"\"" + it + L"\"" : it;
    }
    return cmd;
}

// font_fallback: quoted names, or (ini) names separated by commas.
std::vector<std::wstring> font_list(const std::wstring& raw, const std::wstring& v) {
    std::vector<std::wstring> items = quoted_items(raw);
    if (!items.empty()) return items;
    size_t p = 0;
    while (p <= v.size()) {
        size_t e = v.find(L',', p);
        if (e == std::wstring::npos) e = v.size();
        const std::wstring n = trim(v.substr(p, e - p));
        if (!n.empty()) items.push_back(n);
        p = e + 1;
    }
    return items;
}

// window_padding as a Lua table: { left = 10, right = 10, top = 10, bottom = 10 }.
void padding_table(const std::wstring& v, TermConfig& c) {
    const wchar_t* names[4] = {L"left", L"right", L"top", L"bottom"};
    float* dst[4] = {&c.pad_l, &c.pad_r, &c.pad_t, &c.pad_b};
    float f = 0.0f;
    for (int k = 0; k < 4; ++k) {
        const size_t at = v.find(names[k]);
        if (at == std::wstring::npos) continue;
        const size_t e = v.find(L'=', at);
        if (e == std::wstring::npos) continue;
        const std::wstring num = trim(v.substr(e + 1, v.find_first_of(L",}", e) - e - 1));
        if (parse_float(plain_value(num), 0.0f, 200.0f, f)) *dst[k] = f;
    }
}

// window_padding as one value, or left right top bottom.
void padding_values(const std::wstring& v, TermConfig& c) {
    float p[4];
    int n = 0;
    const wchar_t* s = v.c_str();
    while (n < 4) {
        while (*s && !(iswdigit(*s) || *s == L'.')) ++s;
        if (!*s) break;
        wchar_t* end = nullptr;
        p[n++] = static_cast<float>(wcstod(s, &end));
        s = end;
    }
    if (n == 1) c.pad_l = c.pad_r = c.pad_t = c.pad_b = std::min(p[0], 200.0f);
    if (n == 4) {
        c.pad_l = std::min(p[0], 200.0f);
        c.pad_r = std::min(p[1], 200.0f);
        c.pad_t = std::min(p[2], 200.0f);
        c.pad_b = std::min(p[3], 200.0f);
    }
}

// default_cursor_style: SteadyBlock, BlinkingBar, ... (any case).
void cursor_style(const std::wstring& v, TermConfig& c) {
    std::wstring l;
    for (wchar_t ch : v) l.push_back(static_cast<wchar_t>(towlower(ch)));
    const bool blink = l.compare(0, 8, L"blinking") == 0;
    if (!blink && l.compare(0, 6, L"steady") != 0) return;
    const std::wstring shape = l.substr(blink ? 8 : 6);
    if (shape == L"block" || shape == L"bar" || shape == L"underline") {
        c.cursor_blink = blink;
        c.cursor_shape = shape == L"block" ? TC_BLOCK : shape == L"bar" ? TC_BAR : TC_UNDERLINE;
    }
}

// The settings that are a number in a range, a yes / no, or one color.
struct FloatKey {
    const wchar_t* key;
    float lo, hi;
    float TermConfig::*field;
};
const FloatKey kFloatKeys[] = {
    {L"font_size", 4.0f, 72.0f, &TermConfig::font_size},
    {L"line_height", 0.5f, 3.0f, &TermConfig::line_height},
    {L"window_padding_left", 0.0f, 200.0f, &TermConfig::pad_l},
    {L"window_padding_right", 0.0f, 200.0f, &TermConfig::pad_r},
    {L"window_padding_top", 0.0f, 200.0f, &TermConfig::pad_t},
    {L"window_padding_bottom", 0.0f, 200.0f, &TermConfig::pad_b},
    {L"window_background_opacity", 0.0f, 1.0f, &TermConfig::bg_opacity},
    {L"text_background_opacity", 0.0f, 1.0f, &TermConfig::text_bg_opacity},
};
struct BoolKey {
    const wchar_t* key;
    bool TermConfig::*field;
};
const BoolKey kBoolKeys[] = {
    {L"hide_tab_bar_if_only_one_tab", &TermConfig::hide_single_tab},
    {L"show_tab_index_in_tab_bar", &TermConfig::show_tab_index},
};
struct ColorKey {
    const wchar_t* key;
    uint32_t TermConfig::*field;
};
const ColorKey kColorKeys[] = {
    {L"foreground", &TermConfig::fg},     {L"background", &TermConfig::bg},
    {L"cursor_bg", &TermConfig::cursor},  {L"cursor_fg", &TermConfig::cursor_text},
    {L"selection_bg", &TermConfig::selection},
};

// A setting of the simple kinds above; false when key is none of them.
bool apply_simple(const std::wstring& key, const std::wstring& v, TermConfig& c) {
    for (const FloatKey& k : kFloatKeys) {
        if (key != k.key) continue;
        float f = 0.0f;
        if (parse_float(v, k.lo, k.hi, f)) c.*k.field = f;
        return true;
    }
    for (const BoolKey& k : kBoolKeys) {
        if (key != k.key) continue;
        bool b = false;
        if (parse_bool(v, b)) c.*k.field = b;
        return true;
    }
    for (const ColorKey& k : kColorKeys) {
        if (key != k.key) continue;
        uint32_t col = 0;
        if (term_parse_color(v, col)) c.*k.field = col;
        return true;
    }
    return false;
}

void apply_setting(const std::wstring& key, const std::wstring& raw, TermConfig& c) {
    const std::wstring v = plain_value(raw);
    if (apply_simple(key, v, c)) return;
    if (key == L"default_prog" || key == L"shell") {
        c.shell = shell_value(raw, v);
    } else if (key == L"color_scheme") {
        c.scheme = v;
        c.has_scheme = term_find_scheme(v, c.colors);
    } else if (key == L"font") {
        const std::vector<std::wstring> items = quoted_items(raw);   // wezterm.font("Name") works too
        c.font = items.empty() ? v : items[0];
    } else if (key == L"font_fallback") {
        c.fallback = font_list(raw, v);
    } else if (key == L"window_padding") {
        if (v.find(L'=') != std::wstring::npos) padding_table(v, c);
        else padding_values(v, c);
    } else if (key == L"default_cursor_style") {
        cursor_style(v, c);
    } else if (key == L"ansi" || key == L"brights") {
        const std::vector<uint32_t> list = color_list(raw);
        const int base = key == L"ansi" ? 0 : 8;
        for (size_t k = 0; k < list.size() && k < 8; ++k) c.ansi[base + static_cast<int>(k)] = list[k];
    }
}

}  // namespace

TermConfig term_parse_config(const std::wstring& text) {
    TermConfig c;
    size_t start = 0;
    std::wstring key, raw;
    for (size_t i = 0; i <= text.size(); ++i) {
        if (i < text.size() && text[i] != L'\n') continue;
        const std::wstring line = text.substr(start, i - start);
        start = i + 1;
        if (config_line(line, key, raw)) apply_setting(key, raw, c);
    }
    return c;
}

std::wstring term_default_config_text() {
    std::wstring t =
        L"; ELFiles terminal settings. Names as in WezTerm, so lines of a .wezterm.lua can be copied here\r\n"
        L"; (\"config.\" in front of a name and quotes around a value are fine). Remove the ';' to use a line.\r\n"
        L"; Save the file and switch back to ELFiles: the settings apply at once (a new shell: to new tabs).\r\n"
        L"\r\n"
        L";default_prog = pwsh -NoLogo                 ; the shell; also { \"pwsh\", \"-NoLogo\" }\r\n"
        L";color_scheme = Catppuccin Mocha             ; empty: ELFiles's colors for its theme\r\n"
        L";font = JetBrainsMono Nerd Font              ; empty: the code font of the preview pane\r\n"
        L";font_fallback = Segoe UI Emoji, Segoe UI Symbol   ; for characters the font lacks (monochrome)\r\n"
        L";font_size = 10                              ; points\r\n"
        L";line_height = 1.0\r\n"
        L";window_padding = 8 14 0 4                   ; left right top bottom, or one value for all\r\n"
        L";window_background_opacity = 1.0\r\n"
        L";text_background_opacity = 1.0\r\n"
        L";default_cursor_style = SteadyBlock          ; Steady or Blinking + Block, Bar or Underline\r\n"
        L";hide_tab_bar_if_only_one_tab = false\r\n"
        L";show_tab_index_in_tab_bar = false\r\n"
        L"\r\n"
        L"; Colors over the scheme: foreground, background, cursor_bg, cursor_fg, selection_bg = #RRGGBB,\r\n"
        L"; ansi = #.. x 8 and brights = #.. x 8 (the 16 terminal colors).\r\n"
        L"\r\n"
        L"; Built-in schemes:";
    for (const SchemeDef& d : kSchemes) {
        t += L" ";
        t += d.name;
        t += L",";
    }
    t.pop_back();
    t += L"\r\n";
    return t;
}
