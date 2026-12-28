// editor_theme_builtin.cpp - the built-in color schemes. In the program, so that starting up needs no library, and in
// elfilescode.dll, where theme files start from the default colors.
#include "editor_theme_internal.h"
#include "core.h"
#include <windows.h>

void fill_default_tokens(EditorTheme& t, bool dark, uint32_t fg) {
    t.tok[SYN_TEXT] = fg;
    t.tok[SYN_PUNCT] = fg;
    if (dark) {
        t.tok[SYN_KEYWORD] = 0xFFFF7B72u;
        t.tok[SYN_TYPE] = 0xFF79C0FFu;
        t.tok[SYN_STRING] = 0xFFA5D6FFu;
        t.tok[SYN_NUMBER] = 0xFF79C0FFu;
        t.tok[SYN_COMMENT] = 0xFF8B949Eu;
        t.tok[SYN_PREPROC] = 0xFFFFA657u;
        t.tok[SYN_TAG] = 0xFF7EE787u;
        t.tok[SYN_ATTR] = 0xFFD2A8FFu;
    } else {
        t.tok[SYN_KEYWORD] = 0xFFCF222Eu;
        t.tok[SYN_TYPE] = 0xFF0550AEu;
        t.tok[SYN_STRING] = 0xFF0A3069u;
        t.tok[SYN_NUMBER] = 0xFF0550AEu;
        t.tok[SYN_COMMENT] = 0xFF6E7781u;
        t.tok[SYN_PREPROC] = 0xFF953800u;
        t.tok[SYN_TAG] = 0xFF116329u;
        t.tok[SYN_ATTR] = 0xFF8250DFu;
    }
}

namespace {

EditorTheme make_preset(const wchar_t* id, const wchar_t* name, bool dark, uint32_t bg, uint32_t fg, uint32_t kw,
                        uint32_t type, uint32_t str, uint32_t num, uint32_t cmt, uint32_t pre, uint32_t tag,
                        uint32_t attr, uint32_t punct, uint32_t gutter, uint32_t gutter_act, uint32_t line_hl,
                        uint32_t sel, uint32_t caret) {
    EditorTheme t;
    t.id = id;
    t.name = name;
    t.is_custom = false;
    t.is_dark = dark;
    t.has_bg = true;
    t.bg = bg;
    t.fg = fg;
    t.gutter_fg = gutter;
    t.gutter_active_fg = gutter_act;
    t.line_hl = line_hl;
    t.selection = sel;
    t.match = 0x55E5A50Au;
    t.match_cur = 0xAAE5A50Au;
    t.caret = caret;
    t.tok[SYN_TEXT] = fg;
    t.tok[SYN_KEYWORD] = kw;
    t.tok[SYN_TYPE] = type;
    t.tok[SYN_STRING] = str;
    t.tok[SYN_NUMBER] = num;
    t.tok[SYN_COMMENT] = cmt;
    t.tok[SYN_PREPROC] = pre;
    t.tok[SYN_TAG] = tag;
    t.tok[SYN_ATTR] = attr;
    t.tok[SYN_PUNCT] = punct;
    return t;
}

}  // namespace

std::vector<EditorTheme> builtin_editor_themes(bool app_dark, uint32_t app_text, uint32_t app_text2,
                                               uint32_t app_accent) {
    std::vector<EditorTheme> list;
    list.reserve(9);

    EditorTheme def;
    def.id = L"default";
    def.name = L"Default (follow theme)";
    def.is_custom = false;
    def.is_dark = app_dark;
    def.has_bg = false;
    def.bg = app_dark ? 0xFF1E1E20u : 0xFFFFFFFFu;
    def.fg = app_text;
    def.gutter_fg = with_alpha_et(app_text2, 0xA0u);
    def.gutter_active_fg = app_text;
    def.line_hl = with_alpha_et(app_text, app_dark ? 0x0Au : 0x08u);
    def.selection = with_alpha_et(app_accent, app_dark ? 0x60u : 0x48u);
    def.match = 0x55E5A50Au;
    def.match_cur = 0xAAE5A50Au;
    def.caret = app_text;
    fill_default_tokens(def, app_dark, app_text);
    list.push_back(std::move(def));

    list.push_back(make_preset(L"one-dark-pro", L"One Dark Pro", true, 0xFF282C34u, 0xFFABB2BFu, 0xFFC678DDu,
                               0xFFE5C07Bu, 0xFF98C379u, 0xFFD19A66u, 0xFF5C6370u, 0xFF56B6C2u, 0xFFE06C75u,
                               0xFFD19A66u, 0xFFABB2BFu, 0xC04B5263u, 0xFFABB2BFu, 0x402C313Cu, 0x993E4451u,
                               0xFF528BFFu));
    list.push_back(make_preset(L"catppuccin-mocha", L"Catppuccin Mocha", true, 0xFF1E1E2Eu, 0xFFCDD6F4u, 0xFFCBA6F7u,
                               0xFFF9E2AFu, 0xFFA6E3A1u, 0xFFFAB387u, 0xFF7F849Cu, 0xFFF9E2AFu, 0xFF89B4FAu,
                               0xFFF9E2AFu, 0xFF9399B2u, 0xC07F849Cu, 0xFFCBA6F7u, 0x22CDD6F4u, 0x559399B2u,
                               0xFFF5E0DCu));
    list.push_back(make_preset(L"tokyo-night", L"Tokyo Night", true, 0xFF1A1B26u, 0xFFC0CAF5u, 0xFFBB9AF7u,
                               0xFF2AC3DEu, 0xFF9ECE6Au, 0xFFFF9E64u, 0xFF565F89u, 0xFF7DCFFFu, 0xFFF7768Eu,
                               0xFF73DACAu, 0xFF89DDFFu, 0xC03B4261u, 0xFF737AA2u, 0x40292E42u, 0x9933467Cu,
                               0xFFC0CAF5u));
    list.push_back(make_preset(L"dracula", L"Dracula", true, 0xFF282A36u, 0xFFF8F8F2u, 0xFFFF79C6u, 0xFF8BE9FDu,
                               0xFFF1FA8Cu, 0xFFBD93F9u, 0xFF6272A4u, 0xFF50FA7Bu, 0xFFFF79C6u, 0xFF50FA7Bu,
                               0xFFF8F8F2u, 0xC06272A4u, 0xFFF8F8F2u, 0x3544475Au, 0xA844475Au, 0xFFF8F8F2u));
    list.push_back(make_preset(L"nord", L"Nord", true, 0xFF2E3440u, 0xFFD8DEE9u, 0xFF81A1C1u, 0xFF8FBCBBu,
                               0xFFA3BE8Cu, 0xFFB48EADu, 0xFF616E88u, 0xFF5E81ACu, 0xFF81A1C1u, 0xFF8FBCBBu,
                               0xFFECEFF4u, 0xC04C566Au, 0xFFD8DEE9u, 0x503B4252u, 0xA8434C5Eu, 0xFFD8DEE9u));
    list.push_back(make_preset(L"gruvbox-dark", L"Gruvbox Dark", true, 0xFF282828u, 0xFFEBDBB2u, 0xFFFB4934u,
                               0xFFFABD2Fu, 0xFFB8BB26u, 0xFFD3869Bu, 0xFF928374u, 0xFF8EC07Cu, 0xFF83A598u,
                               0xFFFE8019u, 0xFFBDAE93u, 0xC0665C54u, 0xFFFABD2Fu, 0x503C3836u, 0xAA504945u,
                               0xFFEBDBB2u));
    list.push_back(make_preset(L"catppuccin-latte", L"Catppuccin Latte", false, 0xFFEFF1F5u, 0xFF4C4F69u, 0xFF8839EFu,
                               0xFFDF8E1Du, 0xFF40A02Bu, 0xFFFE640Bu, 0xFF7C7F93u, 0xFFDF8E1Du, 0xFF1E66F5u,
                               0xFFDF8E1Du, 0xFF6C6F85u, 0xC08C8FA1u, 0xFF7287FDu, 0x204C4F69u, 0x557C7F93u,
                               0xFFDC8A78u));
    list.push_back(make_preset(L"solarized-light", L"Solarized Light", false, 0xFFFDF6E3u, 0xFF586E75u, 0xFF859900u,
                               0xFFB58900u, 0xFF2AA198u, 0xFFD33682u, 0xFF93A1A1u, 0xFFCB4B16u, 0xFF268BD2u,
                               0xFF6C71C4u, 0xFF657B83u, 0xC093A1A1u, 0xFF586E75u, 0x60EEE8D5u, 0xAAEEE8D5u,
                               0xFF586E75u));
    return list;
}

EditorTheme resolve_editor_theme(const std::wstring& spec, bool app_dark, uint32_t app_text, uint32_t app_text2,
                                 uint32_t app_accent) {
    std::vector<EditorTheme> builtins = builtin_editor_themes(app_dark, app_text, app_text2, app_accent);
    if (spec.empty()) return builtins[0];
    for (const EditorTheme& b : builtins) {
        if (_wcsicmp(spec.c_str(), b.id.c_str()) == 0) return b;
    }
    EditorTheme custom;
    if (load_vscode_theme_file(spec, custom)) return custom;
    return builtins[0];
}

std::wstring editor_themes_dir() {
    wchar_t buf[MAX_PATH] = {};
    const DWORD n = GetEnvironmentVariableW(L"APPDATA", buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return L"";
    return path_join(path_join(buf, L"ELFiles"), L"themes");
}
