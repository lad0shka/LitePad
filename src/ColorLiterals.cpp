#include "ColorLiterals.h"
#include <cstdio>

namespace litepad {
namespace {

inline bool IsWordChar(wchar_t c) noexcept {
    return (c >= L'0' && c <= L'9') ||
           (c >= L'A' && c <= L'Z') ||
           (c >= L'a' && c <= L'z') ||
           c == L'_' || c >= 128;
}

int HexVal(wchar_t c) {
    if (c >= L'0' && c <= L'9') return c - L'0';
    if (c >= L'a' && c <= L'f') return 10 + (c - L'a');
    if (c >= L'A' && c <= L'F') return 10 + (c - L'A');
    return -1;
}

}  // namespace

void FindColorsInLine(std::wstring_view line, std::vector<ColorMatch>& out) {
    out.clear();
    const int n = static_cast<int>(line.size());
    for (int i = 0; i < n; ++i) {
        wchar_t ch = line[i];
        if (ch != L'#' && ch != L'g' && ch != L'G' && ch != L'r' && ch != L'R') continue;

        if (ch == L'#') {
            int j = i + 1;
            bool hasUpper = false;
            while (j < n && HexVal(line[j]) >= 0) {
                if (line[j] >= L'A' && line[j] <= L'F') hasUpper = true;
                ++j;
            }
            int hexLen = j - (i + 1);
            bool endOk = (j == n) || !IsWordChar(line[j]);
            if (endOk && (hexLen == 3 || hexLen == 4 || hexLen == 6 || hexLen == 8)) {
                auto hex2 = [&](int p) { return HexVal(line[p]) * 16 + HexVal(line[p + 1]); };
                auto hex1 = [&](int p) { int v = HexVal(line[p]); return v * 16 + v; };
                int r = 0, g = 0, b = 0, a = 255;
                ColorFmt fmt = ColorFmt::Hex6;
                if (hexLen == 6) {
                    r = hex2(i + 1); g = hex2(i + 3); b = hex2(i + 5);
                    fmt = ColorFmt::Hex6;
                } else if (hexLen == 8) {
                    r = hex2(i + 1); g = hex2(i + 3); b = hex2(i + 5); a = hex2(i + 7);
                    fmt = ColorFmt::Hex8;
                } else if (hexLen == 3) {
                    r = hex1(i + 1); g = hex1(i + 2); b = hex1(i + 3);
                    fmt = ColorFmt::Hex3;
                } else {
                    r = hex1(i + 1); g = hex1(i + 2); b = hex1(i + 3); a = hex1(i + 4);
                    fmt = ColorFmt::Hex4;
                }
                out.push_back({i, 1 + hexLen, RGB(r, g, b), a, fmt, hasUpper});
                i = j - 1;
                continue;
            }
        }

        // Match g(r; g; b), g(r; g; b; a), rgb(r, g, b), rgba(r, g, b, a)
        bool leftOk = (i == 0) || !IsWordChar(line[i - 1]);
        if (!leftOk) continue;
        int fnLen = 0;
        bool isG = false, isRgba = false;
        if (i + 2 < n && (ch == L'g' || ch == L'G') && line[i + 1] == L'(') {
            fnLen = 2; isG = true;
        } else if (ch == L'r' || ch == L'R') {
            auto eq = [](wchar_t a, wchar_t b) noexcept { return (a | 32) == b; };
            if (i + 5 < n && eq(line[i + 1], L'g') && eq(line[i + 2], L'b')) {
                if (eq(line[i + 3], L'a') && line[i + 4] == L'(') {
                    fnLen = 5; isRgba = true;
                } else if (line[i + 3] == L'(') {
                    fnLen = 4;
                }
            }
        }
        if (fnLen > 0) {
            int p = i + fnLen;
            int nums[4]{0, 0, 0, 255};
            int cnt = 0;
            bool ok = true;
            while (p < n && cnt < 4) {
                while (p < n && (line[p] == L' ' || line[p] == L'\t')) ++p;
                if (p >= n || line[p] < L'0' || line[p] > L'9') { ok = false; break; }
                int val = 0;
                while (p < n && line[p] >= L'0' && line[p] <= L'9') {
                    val = val * 10 + (line[p] - L'0');
                    if (val > 255) break;
                    ++p;
                }
                if (val > 255) { ok = false; break; }
                nums[cnt++] = val;
                while (p < n && (line[p] == L' ' || line[p] == L'\t')) ++p;
                if (p < n && (line[p] == L';' || line[p] == L',')) {
                    ++p;
                    continue;
                }
                if (p < n && line[p] == L')') {
                    ++p;
                    break;
                }
                ok = false;
                break;
            }
            if (ok && (cnt == 3 || cnt == 4) && p > i + fnLen && line[p - 1] == L')') {
                ColorFmt fmt = isG
                    ? (cnt == 4 ? ColorFmt::G4 : ColorFmt::G3)
                    : ((isRgba || cnt == 4) ? ColorFmt::Rgba : ColorFmt::Rgb);
                out.push_back({i, p - i, RGB(nums[0], nums[1], nums[2]), nums[3], fmt, false});
                i = p - 1;
            }
        }
    }
}

std::wstring FormatColorLiteral(COLORREF rgb, int alpha, const ColorMatch& orig) {
    int r = GetRValue(rgb), g = GetGValue(rgb), b = GetBValue(rgb);
    wchar_t buf[64]{};
    const wchar_t* hexFmt = orig.upper ? L"#%02X%02X%02X" : L"#%02x%02x%02x";
    switch (orig.fmt) {
        case ColorFmt::Hex3:
        case ColorFmt::Hex6:
            swprintf_s(buf, hexFmt, r, g, b);
            break;
        case ColorFmt::Hex4:
        case ColorFmt::Hex8:
            swprintf_s(buf, orig.upper ? L"#%02X%02X%02X%02X" : L"#%02x%02x%02x%02x", r, g, b, alpha);
            break;
        case ColorFmt::G3:
            swprintf_s(buf, L"g(%d; %d; %d)", r, g, b);
            break;
        case ColorFmt::G4:
            swprintf_s(buf, L"g(%d; %d; %d; %d)", r, g, b, alpha);
            break;
        case ColorFmt::Rgb:
            swprintf_s(buf, L"rgb(%d, %d, %d)", r, g, b);
            break;
        case ColorFmt::Rgba:
            swprintf_s(buf, L"rgba(%d, %d, %d, %d)", r, g, b, alpha);
            break;
    }
    return buf;
}

}  // namespace litepad
