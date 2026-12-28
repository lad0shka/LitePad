// ta_theme.cpp - the colors: the window (light, dark, transparent) and the color schemes of the text. A scheme never changes
// a ground, only the colors of the text; made for the other kind of ground it keeps its hues and gets the lightness it needs.
#include "ta.h"
#include "editor_theme_internal.h"
#include <algorithm>
#include <cmath>

const wchar_t* const kSchemes[9] = {L"Default", L"One", L"Catppuccin", L"Dracula", L"Monokai", L"Tokyo Night", L"Gruvbox", L"Solarized", L"Mono"};

// Theme files of VS Code belong to ELFiles; the shared list of schemes asks for this name.
bool load_vscode_theme_file(const std::wstring&, EditorTheme&) { return false; }

namespace {

// text, keyword, type, string, comment, preprocessor, line numbers, caret, number, number of the current line, attribute, tag
struct Scheme { uint32_t c[12]; };
constexpr Scheme kNone = {{0}};
const Scheme kDarkOf[8] = {
    {{0xABB2BF, 0xC678DD, 0xE5C07B, 0x98C379, 0x5C6370, 0x56B6C2, 0x4B5263, 0x528BFF, 0xD19A66, 0xABB2BF, 0xD19A66, 0xE06C75}},
    {{0xCDD6F4, 0xCBA6F7, 0xF9E2AF, 0xA6E3A1, 0x7F849C, 0xF9E2AF, 0x7F849C, 0xF5E0DC, 0xFAB387, 0xCBA6F7, 0xF9E2AF, 0x89B4FA}},
    {{0xF8F8F2, 0xFF79C6, 0x8BE9FD, 0xF1FA8C, 0x6272A4, 0x50FA7B, 0x6272A4, 0xF8F8F2, 0xBD93F9, 0xF8F8F2, 0x50FA7B, 0xFF79C6}},
    {{0xF8F8F2, 0xF92672, 0x66D9EF, 0xE6DB74, 0x75715E, 0xA6E22E, 0x90908A, 0xF8F8F0, 0xAE81FF, 0xF8F8F2, 0xA6E22E, 0xF92672}},
    {{0xC0CAF5, 0xBB9AF7, 0x2AC3DE, 0x9ECE6A, 0x565F89, 0x7DCFFF, 0x3B4261, 0xC0CAF5, 0xFF9E64, 0x737AA2, 0x73DACA, 0xF7768E}},
    {{0xEBDBB2, 0xFB4934, 0xFABD2F, 0xB8BB26, 0x928374, 0x8EC07C, 0x665C54, 0xEBDBB2, 0xD3869B, 0xFABD2F, 0xFE8019, 0x83A598}},
    {{0x839496, 0x859900, 0xB58900, 0x2AA198, 0x586E75, 0xCB4B16, 0x586E75, 0x839496, 0xD33682, 0x839496, 0x6C71C4, 0x268BD2}},
    {{0xD4D4D8, 0xFFFFFF, 0xB9B9C0, 0xA9BD98, 0x7C7C84, 0x9C9CA4, 0x6A6A72, 0xFFFFFF, 0xC9C9CF, 0xD4D4D8, 0xB9B9C0, 0xFFFFFF}},
};
const Scheme kLightOf[8] = {
    {{0x383A42, 0xA626A4, 0xC18401, 0x50A14F, 0xA0A1A7, 0x0184BC, 0x9D9D9F, 0x526FFF, 0x986801, 0x383A42, 0x986801, 0xE45649}},
    {{0x4C4F69, 0x8839EF, 0xDF8E1D, 0x40A02B, 0x7C7F93, 0xDF8E1D, 0x8C8FA1, 0xDC8A78, 0xFE640B, 0x7287FD, 0xDF8E1D, 0x1E66F5}},
    {{0x1F1F1F, 0xA3144D, 0x036A96, 0x846E15, 0x6C664B, 0x14710A, 0x6C664B, 0x1F1F1F, 0x644AC9, 0x1F1F1F, 0x14710A, 0xA3144D}},
    kNone,
    {{0x3760BF, 0x9854F1, 0x188092, 0x587539, 0x848CB5, 0x007197, 0xA8AECB, 0x3760BF, 0xB15C00, 0x68709A, 0x387068, 0xF52A65}},
    {{0x3C3836, 0x9D0006, 0xB57614, 0x79740E, 0x928374, 0x427B58, 0xA89984, 0x3C3836, 0x8F3F71, 0xB57614, 0xAF3A03, 0x076678}},
    {{0x586E75, 0x859900, 0xB58900, 0x2AA198, 0x93A1A1, 0xCB4B16, 0x93A1A1, 0x586E75, 0xD33682, 0x586E75, 0x6C71C4, 0x268BD2}},
    {{0x3F3F45, 0x000000, 0x5C5C63, 0x4C6B35, 0x8A8A92, 0x6C6C74, 0x9A9AA2, 0x000000, 0x4A4A51, 0x3F3F45, 0x5C5C63, 0x000000}},
};

float lum(uint32_t c) {
    float s = 0.0f;
    const float k[3] = {0.2126f, 0.7152f, 0.0722f};
    for (int i = 0; i < 3; ++i) {
        const float v = static_cast<float>((c >> (16 - 8 * i)) & 255u) / 255.0f;
        s += k[i] * (v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f));
    }
    return s;
}
float contrast(uint32_t a, uint32_t b) {
    const float x = lum(a), y = lum(b);
    return (std::max(x, y) + 0.05f) / (std::min(x, y) + 0.05f);
}

// Moves the lightness by 1 % at a time until the color can be read.
uint32_t fit(uint32_t c, bool dark, float need) {
    const uint32_t ground = dark ? 0x262629u : 0xF4F4F6u;
    float v[3];
    for (int i = 0; i < 3; ++i) v[i] = static_cast<float>((c >> (16 - 8 * i)) & 255u) / 255.0f;
    const float mx = std::max({v[0], v[1], v[2]}), mn = std::min({v[0], v[1], v[2]}), d = mx - mn;
    float L = (mx + mn) * 0.5f, h = 0.0f;
    const float s = d > 0.0f ? d / (1.0f - std::fabs(2.0f * L - 1.0f)) : 0.0f;
    if (d > 0.0f) h = mx == v[0] ? std::fmod((v[1] - v[2]) / d + 6.0f, 6.0f) : mx == v[1] ? (v[2] - v[0]) / d + 2.0f : (v[0] - v[1]) / d + 4.0f;
    uint32_t out = c;
    for (int n = 0; n < 100 && contrast(out, ground) < need; ++n) {
        L = std::min(1.0f, std::max(0.0f, L + (dark ? 0.01f : -0.01f)));
        const float C = (1.0f - std::fabs(2.0f * L - 1.0f)) * s, X = C * (1.0f - std::fabs(std::fmod(h, 2.0f) - 1.0f)), m = L - C * 0.5f;
        const float t[6][3] = {{C, X, 0}, {X, C, 0}, {0, C, X}, {0, X, C}, {X, 0, C}, {C, 0, X}};
        const float* q = t[static_cast<int>(h) % 6];
        out = 0;
        for (int i = 0; i < 3; ++i) out = (out << 8) | static_cast<uint32_t>(std::lround(std::min(1.0f, std::max(0.0f, q[i] + m)) * 255.0f));
    }
    return out;
}

}  // namespace

void scheme_colors(const std::wstring& name, bool dark, Look& k) {
    EditorTheme def;
    fill_default_tokens(def, dark, k.text);
    std::copy(def.tok, def.tok + SYN_COUNT, k.tok);
    k.fg = k.caret = k.gutter_on = k.text;
    k.gutter = alpha(k.dim, k.see ? 0x75u : 0xA0u);
    int n = 0;
    while (n < 9 && name != kSchemes[n]) ++n;
    if (n == 0 || n == 9) return;
    const Scheme& own = (dark ? kDarkOf : kLightOf)[n - 1];
    const bool other = own.c[0] == 0 && own.c[1] == 0;
    const Scheme& s = other ? (dark ? kLightOf : kDarkOf)[n - 1] : own;
    auto col = [&](int i, float far_, float near_) { return 0xFF000000u | fit(s.c[i], dark, other ? far_ : near_); };
    k.fg = k.tok[SYN_TEXT] = k.tok[SYN_PUNCT] = col(0, 8.0f, 4.5f);
    k.tok[SYN_KEYWORD] = col(1, 4.6f, 3.0f);
    k.tok[SYN_TYPE] = col(2, 4.6f, 3.0f);
    k.tok[SYN_STRING] = col(3, 4.6f, 3.0f);
    k.tok[SYN_COMMENT] = col(4, 3.4f, 2.6f);
    k.tok[SYN_PREPROC] = col(5, 4.6f, 3.0f);
    k.gutter = col(6, 2.4f, 1.8f);
    k.caret = col(7, 4.6f, 3.0f);
    k.tok[SYN_NUMBER] = col(8, 4.6f, 3.0f);
    k.gutter_on = col(9, 4.6f, 3.0f);
    k.tok[SYN_ATTR] = col(10, 4.6f, 3.0f);
    k.tok[SYN_TAG] = col(11, 4.6f, 3.0f);
}

void App::apply_theme() {
    int kind = set.theme;
    if (kind == TH_SYSTEM) {
        DWORD light = 0, n = sizeof(light);
        RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &n);
        kind = light ? TH_LIGHT : TH_DARK;
    }
    Look& k = lk;
    k.dark = kind != TH_LIGHT;
    k.see = kind == TH_SEE;
    k.blue = app_style::blue(k.dark);
    if (k.dark) {
        k.head = 0xFF262629u; k.page = 0xFF1E1E20u; k.text = 0xFFFFFFFFu; k.dim = 0xFFA3A3A8u; k.hover = 0x12FFFFFFu; k.pill = 0x14FFFFFFu;
        k.line = 0x1FFFFFFFu; k.chosen = 0xFF5C5C62u; k.plate = 0xFF333337u; k.field = 0x30000000u; k.ctl = 0x14FFFFFFu; k.card = 0x0DFFFFFFu;
        k.card_line = 0x12FFFFFFu; k.dialog = 0xFF2B2B2Fu; k.cur_line = 0x0AFFFFFFu; k.sel = 0x604CC2FFu;
    } else {
        k.head = 0xFFFFFFFFu; k.page = 0xFFF4F4F6u; k.text = 0xFF232326u; k.dim = 0xFF6E6E73u; k.hover = 0x0F000000u; k.pill = 0x10000000u;
        k.line = 0x1C000000u; k.chosen = 0xFFFFFFFFu; k.plate = 0xFFFAFAFBu; k.field = 0xFFFFFFFFu; k.ctl = 0x0F000000u; k.card = 0xFFFFFFFFu;
        k.card_line = 0x12000000u; k.dialog = 0xFFFAFAFBu; k.cur_line = 0x08000000u; k.sel = 0x480078D4u;
    }
    if (k.see) {
        k.head = 0xFF1E1E20u;
        k.page = 0x3309090Du;
        k.dim = 0xBDFFFFFFu;
        k.chosen = 0x55FFFFFFu;
    }
    scheme_colors(set.scheme, k.dark, k);
    r.set_backdrop(k.see, 0.8f * static_cast<float>(set.blr) * scale);
    md_doc = nullptr;
    need_frame = true;
}
