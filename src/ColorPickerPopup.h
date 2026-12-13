#pragma once
#include <windows.h>
#include "Theme.h"

namespace litepad {

class ColorPickerPopup {
public:
    // Opens a Direct2D color picker popup anchored below (or above) screenAnchor.
    // Returns true if user committed (Apply / Enter / click outside), false if cancelled (Esc).
    static bool Pick(HWND owner, POINT screenAnchor, int anchorHeight,
                     const ThemePalette& pal, COLORREF initColor, int initAlpha,
                     bool hasAlpha, COLORREF& outColor, int& outAlpha);
};

}  // namespace litepad
