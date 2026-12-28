// ta_cells.cpp - characters of the console drawn to the cell instead of with the font. Taken as it is from the terminal of
// ELFiles (src/modules/terminal/app_console_draw.cpp, where it is private): a fix there belongs here too.
#include "ta.h"
#include <algorithm>
#include <cmath>

namespace {


// --- characters drawn to the cell instead of with the font ---
// Powerline separators (U+E0B0-E0BF), box drawing (light / heavy lines) and block elements must meet the cells
// around them without a seam; glyphs of a font rarely match the cell to the pixel (another height, the line
// height setting, a fallback font), which shows as steps and gaps next to colored backgrounds. Terminals such as
// WezTerm and Windows Terminal draw these themselves; so do we, in pixels.

// Box drawing U+2500-257F: arms left, right, up, down (0 none, 1 light, 2 heavy); "x" = not drawn here (dashed,
// double and diagonal lines come from the font).
const char* const kBoxArms[128] = {
    "1100", "2200", "0011", "0022", "x", "x", "x", "x", "x", "x", "x", "x",           // 2500
    "0101", "0201", "0102", "0202", "1001", "2001", "1002", "2002",                    // 250C
    "0110", "0210", "0120", "0220", "1010", "2010", "1020", "2020",                    // 2514
    "0111", "0211", "0121", "0112", "0122", "0221", "0212", "0222",                    // 251C
    "1011", "2011", "1021", "1012", "1022", "2021", "2012", "2022",                    // 2524
    "1101", "2101", "1201", "2201", "1102", "2102", "1202", "2202",                    // 252C
    "1110", "2110", "1210", "2210", "1120", "2120", "1220", "2220",                    // 2534
    "1111", "2111", "1211", "2211", "1121", "1112", "1122", "2121",                    // 253C
    "1221", "2112", "1212", "2221", "2212", "2122", "1222", "2222",                    // 2544
    "x", "x", "x", "x",                                                                // 254C dashed
    "x", "x", "x", "x", "x", "x", "x", "x", "x", "x", "x", "x", "x", "x", "x", "x",   // 2550 double
    "x", "x", "x", "x", "x", "x", "x", "x", "x", "x", "x", "x", "x",                  // 2560 double
    "0101", "1001", "1010", "0110",                                                    // 256D rounded corners
    "x", "x", "x",                                                                     // 2571 diagonals
    "1000", "0010", "0100", "0001", "2000", "0020", "0200", "0002",                    // 2574 half lines
    "1200", "0012", "2100", "0021",                                                    // 257C
};

// Fills [a, b) of pixel row y with antialiased ends (coverage of the end pixels as alpha).
struct CellPainter {
    Renderer& r;
    uint32_t color;
    void px(float x, float y, float w, float h, float cover) const {
        if (w <= 0.0f || h <= 0.0f || cover <= 0.004f) return;
        const uint32_t a = static_cast<uint32_t>(std::lround(static_cast<float>(color >> 24) * std::min(cover, 1.0f)));
        r.fill_rect(x, y, w, h, (color & 0x00FFFFFFu) | (a << 24));
    }
    // A shape given per sample row by up to two spans; 4 samples per pixel row give the vertical antialiasing.
    template <typename Spans>
    void shape(float x, float y, float w, float h, Spans spans) const {
        const int cols = static_cast<int>(w), rows = static_cast<int>(h);
        std::vector<float> cover(static_cast<size_t>(cols));
        for (int row = 0; row < rows; ++row) {
            std::fill(cover.begin(), cover.end(), 0.0f);
            for (int k = 0; k < 4; ++k) {
                float a[2] = {0, 0}, b[2] = {0, 0};
                const int n = spans((static_cast<float>(row) + (static_cast<float>(k) + 0.5f) * 0.25f) / h, a, b);
                for (int j = 0; j < n; ++j) {   // a, b in cell widths (0..1)
                    const float sa = std::max(0.0f, a[j] * w), sb = std::min(w, b[j] * w);
                    for (int c = std::max(0, static_cast<int>(sa)); c < cols && static_cast<float>(c) < sb; ++c) {
                        const float o = std::min(sb, static_cast<float>(c + 1)) - std::max(sa, static_cast<float>(c));
                        if (o > 0.0f) cover[static_cast<size_t>(c)] += o * 0.25f;
                    }
                }
            }
            int c = 0;
            while (c < cols) {   // runs of full coverage in one rectangle, edge pixels with their alpha
                if (cover[static_cast<size_t>(c)] >= 0.999f) {
                    int e = c;
                    while (e < cols && cover[static_cast<size_t>(e)] >= 0.999f) ++e;
                    px(x + static_cast<float>(c), y + static_cast<float>(row), static_cast<float>(e - c), 1.0f, 1.0f);
                    c = e;
                } else {
                    px(x + static_cast<float>(c), y + static_cast<float>(row), 1.0f, 1.0f, cover[static_cast<size_t>(c)]);
                    ++c;
                }
            }
        }
    }
};

// x, y, w, h: the cell in whole pixels. line: a light line's thickness in pixels.
}  // namespace

bool draw_cell_glyph(Renderer& r, char32_t ch, float x, float y, float w, float h, uint32_t color, float line) {
    const CellPainter p{r, color};
    if (ch >= 0x2580 && ch <= 0x259F) {   // block elements
        auto rect = [&](float fx0, float fy0, float fx1, float fy1, float cover) {
            const float x0 = std::round(x + fx0 * w), x1 = std::round(x + fx1 * w);
            const float y0 = std::round(y + fy0 * h), y1 = std::round(y + fy1 * h);
            p.px(x0, y0, x1 - x0, y1 - y0, cover);
        };
        if (ch == 0x2580) rect(0, 0, 1, 0.5f, 1);
        else if (ch >= 0x2581 && ch <= 0x2588) rect(0, 1.0f - static_cast<float>(ch - 0x2580) / 8.0f, 1, 1, 1);
        else if (ch >= 0x2589 && ch <= 0x258F) rect(0, 0, static_cast<float>(0x2590 - ch) / 8.0f, 1, 1);
        else if (ch == 0x2590) rect(0.5f, 0, 1, 1, 1);
        else if (ch >= 0x2591 && ch <= 0x2593) rect(0, 0, 1, 1, static_cast<float>(ch - 0x2590) * 0.25f);
        else if (ch == 0x2594) rect(0, 0, 1, 0.125f, 1);
        else if (ch == 0x2595) rect(0.875f, 0, 1, 1, 1);
        else {   // quadrants: bits upper left 1, upper right 2, lower left 4, lower right 8
            static const uint8_t kQuad[10] = {4, 8, 1, 1 | 4 | 8, 1 | 8, 1 | 2 | 4, 1 | 2 | 8, 2, 2 | 4, 2 | 4 | 8};
            const uint8_t q = kQuad[ch - 0x2596];
            if (q & 1) rect(0, 0, 0.5f, 0.5f, 1);
            if (q & 2) rect(0.5f, 0, 1, 0.5f, 1);
            if (q & 4) rect(0, 0.5f, 0.5f, 1, 1);
            if (q & 8) rect(0.5f, 0.5f, 1, 1, 1);
        }
        return true;
    }
    if (ch >= 0x2500 && ch <= 0x257F) {   // box drawing
        const char* arms = kBoxArms[ch - 0x2500];
        if (!arms || arms[0] == 'x') return false;
        auto thick = [&](char a) { return a == '2' ? std::max(line + 1.0f, line * 2.0f) : line; };
        const float tv = std::max(arms[2] != '0' ? thick(arms[2]) : 0.0f, arms[3] != '0' ? thick(arms[3]) : 0.0f);
        const float th = std::max(arms[0] != '0' ? thick(arms[0]) : 0.0f, arms[1] != '0' ? thick(arms[1]) : 0.0f);
        const float mx = x + std::floor((w - std::max(tv, 1.0f)) * 0.5f);   // left edge of the vertical stroke
        const float my = y + std::floor((h - std::max(th, 1.0f)) * 0.5f);   // top edge of the horizontal stroke
        if (arms[0] != '0') {   // left: to the far side of the vertical stroke so corners close
            const float t = thick(arms[0]);
            p.px(x, my + std::floor((th - t) * 0.5f), mx + tv - x, t, 1);
        }
        if (arms[1] != '0') {
            const float t = thick(arms[1]);
            p.px(mx, my + std::floor((th - t) * 0.5f), x + w - mx, t, 1);
        }
        if (arms[2] != '0') {
            const float t = thick(arms[2]);
            p.px(mx + std::floor((tv - t) * 0.5f), y, t, my + th - y, 1);
        }
        if (arms[3] != '0') {
            const float t = thick(arms[3]);
            p.px(mx + std::floor((tv - t) * 0.5f), my, t, y + h - my, 1);
        }
        return true;
    }
    if (ch < 0xE0B0 || ch > 0xE0BF) return false;
    const float lw = std::max(1.0f, line) / w;   // a thin line's width in cell widths
    auto ellipse = [](float v) { const float d = 2.0f * v - 1.0f; return d * d < 1.0f ? std::sqrt(1.0f - d * d) : -1.0f; };
    switch (ch) {
    case 0xE0B0:   // solid right-pointing triangle
    case 0xE0B2:   // solid left-pointing triangle
        p.shape(x, y, w, h, [&](float v, float* a, float* b) {
            const float e = 1.0f - std::fabs(2.0f * v - 1.0f);
            if (ch == 0xE0B0) a[0] = 0.0f, b[0] = e;
            else a[0] = 1.0f - e, b[0] = 1.0f;
            return 1;
        });
        return true;
    case 0xE0B1:   // thin right chevron
    case 0xE0B3:   // thin left chevron
        p.shape(x, y, w, h, [&](float v, float* a, float* b) {
            const float e = 1.0f - std::fabs(2.0f * v - 1.0f);
            const float c = ch == 0xE0B1 ? e : 1.0f - e;
            a[0] = c - lw * 0.75f;
            b[0] = c + lw * 0.75f;
            return 1;
        });
        return true;
    case 0xE0B4:   // solid right half circle (flat side on the left)
    case 0xE0B6:   // solid left half circle
        p.shape(x, y, w, h, [&](float v, float* a, float* b) {
            const float e = ellipse(v);
            if (e < 0.0f) return 0;
            if (ch == 0xE0B4) a[0] = 0.0f, b[0] = e;
            else a[0] = 1.0f - e, b[0] = 1.0f;
            return 1;
        });
        return true;
    case 0xE0B5:   // thin right half circle
    case 0xE0B7:   // thin left half circle
        p.shape(x, y, w, h, [&](float v, float* a, float* b) {
            const float e = ellipse(v);
            if (e < 0.0f) return 0;
            const float c = ch == 0xE0B5 ? e : 1.0f - e;
            a[0] = ch == 0xE0B5 ? c - lw : c;
            b[0] = ch == 0xE0B5 ? c : c + lw;
            return 1;
        });
        return true;
    case 0xE0B8: case 0xE0BA: case 0xE0BC: case 0xE0BE:   // solid corner triangles
        p.shape(x, y, w, h, [&](float v, float* a, float* b) {
            if (ch == 0xE0B8) a[0] = 0.0f, b[0] = v;                // lower left
            else if (ch == 0xE0BA) a[0] = 1.0f - v, b[0] = 1.0f;    // lower right
            else if (ch == 0xE0BC) a[0] = 0.0f, b[0] = 1.0f - v;    // upper left
            else a[0] = v, b[0] = 1.0f;                             // upper right
            return 1;
        });
        return true;
    case 0xE0B9: case 0xE0BB: case 0xE0BD: case 0xE0BF:   // thin diagonals
        p.shape(x, y, w, h, [&](float v, float* a, float* b) {
            const float c = (ch == 0xE0B9 || ch == 0xE0BF) ? v : 1.0f - v;
            a[0] = c - lw * 0.75f;
            b[0] = c + lw * 0.75f;
            return 1;
        });
        return true;
    default:
        return false;
    }
}
