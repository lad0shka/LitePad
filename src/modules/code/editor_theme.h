// editor_theme.h - built-in code editor color schemes and VS Code JSON/JSONC theme loader.
#pragma once
#include "syntax.h"
#include <cstdint>
#include <string>
#include <vector>

struct EditorTheme {
    std::wstring id;                 // built-in id ("default", "one-dark-pro", ...) or .json file path
    std::wstring name;               // display name shown in UI
    bool is_custom = false;
    bool is_dark = true;
    bool has_bg = false;             // false for "default" (uses pane backdrop)
    uint32_t bg = 0;                 // 0xAARRGGBB
    uint32_t fg = 0xFFFFFFFFu;       // default code foreground
    uint32_t gutter_fg = 0xA0A3A3A8u;
    uint32_t gutter_active_fg = 0xFFFFFFFFu;
    uint32_t line_hl = 0x0AFFFFFFu;
    uint32_t selection = 0x554CC2FFu;
    uint32_t match = 0x55E5A50Au;
    uint32_t match_cur = 0xAAE5A50Au;
    uint32_t caret = 0xFFFFFFFFu;
    uint32_t tok[SYN_COUNT] = {};
};

struct VscodeThemeEntry {
    std::wstring path;
    std::wstring name;
};

// Built-in schemes in UI order ("default" first).
std::vector<EditorTheme> builtin_editor_themes(bool app_dark, uint32_t app_text, uint32_t app_text2,
                                               uint32_t app_accent);

// Parses a VS Code .json / JSONC theme buffer into `out`. Resolves 1-level relative "include" when `base_dir` is set.
bool parse_vscode_theme_json(const std::string& json_utf8, EditorTheme& out, const std::wstring& base_dir = L"",
                             int depth = 0);

// Loads a VS Code .json / JSONC theme from disk.
bool load_vscode_theme_file(const std::wstring& path, EditorTheme& out);

// Resolves `spec` (built-in id, case-insensitive, or external .json path) with safe fallback to "default".
EditorTheme resolve_editor_theme(const std::wstring& spec, bool app_dark, uint32_t app_text, uint32_t app_text2,
                                 uint32_t app_accent);

// Returns %APPDATA%\ELFiles\themes (may not exist yet).
std::wstring editor_themes_dir();

// Lists *.json themes in %APPDATA%\ELFiles\themes, sorted by display name.
std::vector<VscodeThemeEntry> list_vscode_theme_files();
