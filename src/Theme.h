#pragma once
#include <windows.h>
#include "Syntax.h"

enum class ThemeMode {
    Dark = 0,
    Light = 1,
    System = 2
};

struct ThemePalette {
    bool isDark;
    COLORREF editorBg;
    COLORREF editorText;
    COLORREF gutterBg;
    COLORREF gutterText;
    COLORREF gutterBorder;
    COLORREF statusBg;
    COLORREF statusText;
    COLORREF statusBorder;
    COLORREF sideBg;
    COLORREF panelBg;
    COLORREF accent;

    COLORREF tokKeyword;
    COLORREF tokBuiltin;
    COLORREF tokString;
    COLORREF tokComment;
    COLORREF tokNumber;
    COLORREF tokDecorator;
    COLORREF tokXmlTag;
    COLORREF tokXmlAttr;
    COLORREF tokXmlProc;
};

bool IsSystemDarkMode();
ThemePalette GetThemePalette(ThemeMode mode);
COLORREF GetTokenColor(const ThemePalette& pal, SyntaxToken type);
void ApplyWindowThemeChrome(HWND hwnd, bool isDark);
void SetAppMenuDarkMode(bool isDark);
