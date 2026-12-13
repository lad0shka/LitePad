#include "Theme.h"
#include <dwmapi.h>
#include <uxtheme.h>

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_CAPTION_COLOR
#define DWMWA_CAPTION_COLOR 35
#endif
#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif

bool IsSystemDarkMode() {
    HKEY hKey = nullptr;
    DWORD value = 1; // 1 = light, 0 = dark
    DWORD size = sizeof(value);
    if (RegOpenKeyExW(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        RegQueryValueExW(hKey, L"AppsUseLightTheme", nullptr, nullptr,
                         reinterpret_cast<LPBYTE>(&value), &size);
        RegCloseKey(hKey);
    }
    return value == 0;
}

ThemePalette GetThemePalette(ThemeMode mode) {
    bool dark = (mode == ThemeMode::Dark) ||
                (mode == ThemeMode::System && IsSystemDarkMode());

    if (dark) {
        return ThemePalette{
            true,
            RGB(30, 30, 32),     // editorBg (#1E1E20)
            RGB(255, 255, 255),  // editorText (#FFFFFF)
            RGB(30, 30, 32),     // gutterBg (#1E1E20)
            RGB(163, 163, 168),  // gutterText (#A3A3A8)
            RGB(55, 55, 60),     // gutterBorder
            RGB(30, 30, 32),     // statusBg (#1E1E20)
            RGB(163, 163, 168),  // statusText (#A3A3A8)
            RGB(55, 55, 60),     // statusBorder
            RGB(43, 43, 47),     // sideBg (#2B2B2F)
            RGB(51, 51, 55),     // panelBg (#333337)
            RGB(76, 194, 255),   // accent (#4CC2FF)
            RGB(198, 120, 221),  // tokKeyword (#C678DD)
            RGB(86, 182, 194),   // tokBuiltin (#56B6C2)
            RGB(152, 195, 121),  // tokString (#98C379)
            RGB(92, 99, 112),    // tokComment (#5C6370)
            RGB(209, 154, 102),  // tokNumber (#D19A66)
            RGB(229, 192, 123),  // tokDecorator (#E5C07B)
            RGB(224, 108, 117),  // tokXmlTag (#E06C75)
            RGB(186, 139, 175),  // tokXmlAttr (#BA8BAF)
            RGB(92, 99, 112)     // tokXmlProc (#5C6370)
        };
    }

    return ThemePalette{
        false,
        RGB(255, 255, 255),  // editorBg (#FFFFFF)
        RGB(35, 35, 38),     // editorText (#232326)
        RGB(255, 255, 255),  // gutterBg (#FFFFFF)
        RGB(110, 110, 115),  // gutterText (#6E6E73)
        RGB(224, 224, 228),  // gutterBorder
        RGB(255, 255, 255),  // statusBg (#FFFFFF)
        RGB(110, 110, 115),  // statusText (#6E6E73)
        RGB(224, 224, 228),  // statusBorder
        RGB(235, 235, 237),  // sideBg (#EBEBED)
        RGB(250, 250, 251),  // panelBg (#FAFAFB)
        RGB(0, 120, 212),    // accent (#0078D4)
        RGB(166, 38, 164),   // tokKeyword
        RGB(1, 132, 188),    // tokBuiltin
        RGB(80, 161, 79),    // tokString
        RGB(154, 158, 166),  // tokComment
        RGB(152, 104, 1),    // tokNumber
        RGB(193, 132, 1),    // tokDecorator
        RGB(218, 76, 66),    // tokXmlTag
        RGB(152, 104, 1),    // tokXmlAttr
        RGB(140, 144, 152)   // tokXmlProc
    };
}

COLORREF GetTokenColor(const ThemePalette& pal, SyntaxToken type) {
    switch (type) {
        case SyntaxToken::Keyword:   return pal.tokKeyword;
        case SyntaxToken::Builtin:   return pal.tokBuiltin;
        case SyntaxToken::String:    return pal.tokString;
        case SyntaxToken::Comment:   return pal.tokComment;
        case SyntaxToken::Number:    return pal.tokNumber;
        case SyntaxToken::Decorator: return pal.tokDecorator;
        case SyntaxToken::XmlTag:    return pal.tokXmlTag;
        case SyntaxToken::XmlAttr:   return pal.tokXmlAttr;
        case SyntaxToken::XmlProc:   return pal.tokXmlProc;
        default:                   return pal.editorText;
    }
}

void SetAppMenuDarkMode(bool isDark) {
    // Undocumented uxtheme ordinals: 135 = SetPreferredAppMode, 136 = FlushMenuThemes
    HMODULE ux = LoadLibraryW(L"uxtheme.dll");
    if (!ux) return;
    typedef int (WINAPI *SetPreferredAppModeFn)(int);
    typedef void (WINAPI *FlushMenuThemesFn)();
    auto setMode = reinterpret_cast<SetPreferredAppModeFn>(GetProcAddress(ux, MAKEINTRESOURCEA(135)));
    auto flush = reinterpret_cast<FlushMenuThemesFn>(GetProcAddress(ux, MAKEINTRESOURCEA(136)));
    if (setMode) setMode(isDark ? 2 /*ForceDark*/ : 3 /*ForceLight*/);
    if (flush) flush();
}

void ApplyWindowThemeChrome(HWND hwnd, bool isDark) {
    BOOL dark = isDark ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    if ((GetWindowLongW(hwnd, GWL_STYLE) & WS_CHILD) == 0) {
        COLORREF cap = isDark ? RGB(30, 30, 32) : RGB(255, 255, 255);
        DwmSetWindowAttribute(hwnd, DWMWA_CAPTION_COLOR, &cap, sizeof(cap));
        COLORREF border = isDark ? RGB(55, 55, 60) : RGB(210, 210, 215);
        DwmSetWindowAttribute(hwnd, 34 /* DWMWA_BORDER_COLOR */, &border, sizeof(border));
        DWORD corner = 2; // DWMWCP_ROUND
        DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
        MARGINS m{0, 0, 1, 0};
        DwmExtendFrameIntoClientArea(hwnd, &m);
    }

    // Try to apply dark scrollbar/control theme on Windows 10 1903+ / Windows 11
    SetWindowTheme(hwnd, isDark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
}
