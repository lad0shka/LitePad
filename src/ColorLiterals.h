#pragma once
#include <windows.h>
#include <string>
#include <string_view>
#include <vector>

namespace litepad {

enum class ColorFmt { Hex6, Hex8, Hex3, Hex4, G3, G4, Rgb, Rgba };

struct ColorMatch {
    int start = 0;
    int len = 0;
    COLORREF color = 0;
    int alpha = 255;
    ColorFmt fmt = ColorFmt::Hex6;
    bool upper = false;
};

inline bool ColorHasAlpha(ColorFmt fmt) noexcept {
    return fmt == ColorFmt::Hex4 || fmt == ColorFmt::Hex8 ||
           fmt == ColorFmt::G4 || fmt == ColorFmt::Rgba;
}

void FindColorsInLine(std::wstring_view line, std::vector<ColorMatch>& out);
std::wstring FormatColorLiteral(COLORREF rgb, int alpha, const ColorMatch& orig);

}  // namespace litepad
