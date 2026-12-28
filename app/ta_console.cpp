// ta_console.cpp - the console under the text: shells in tabs, over the terminal of ELFiles (vt.h, conpty.h). It has the ground
// and the text color of the window in every theme and color scheme.
#include "ta.h"
#include <algorithm>
#include <cmath>

namespace {
// The colors of ELFiles; red, blue and magenta are lighter: the ground here is grey, not black.
constexpr uint32_t kPalDark[16] = {0xFF0C0C0Cu, 0xFFE0505Au, 0xFF13A10Eu, 0xFFC19C00u, 0xFF4F86F7u, 0xFFB65FC6u, 0xFF3A96DDu, 0xFFCCCCCCu,
                                   0xFF767676u, 0xFFE74856u, 0xFF16C60Cu, 0xFFF9F1A5u, 0xFF3B78FFu, 0xFFB4009Eu, 0xFF61D6D6u, 0xFFF2F2F2u};
constexpr uint32_t kPalLight[16] = {0xFF383A42u, 0xFFE45649u, 0xFF50A14Fu, 0xFFC18301u, 0xFF0184BCu, 0xFFA626A4u, 0xFF0997B3u, 0xFFA0A1A7u,
                                    0xFF4F525Du, 0xFFDF6C75u, 0xFF3E953Au, 0xFFB07E00u, 0xFF61AFEFu, 0xFFC577DDu, 0xFF56B5C1u, 0xFF202227u};
}  // namespace

std::wstring App::con_dir() {
    if (Doc* d = doc(); d && !d->is_new() && !d->diff) return file_dir(d->path);
    wchar_t buf[MAX_PATH];
    const DWORD n = GetEnvironmentVariableW(L"USERPROFILE", buf, MAX_PATH);
    return n && n < MAX_PATH ? std::wstring(buf, n) : L"C:\\";
}

void App::con_new() {
    auto s = std::make_unique<Shell>();
    s->dir = con_dir();
    s->cmd = conpty_default_shell();
    s->tag = next_tag++;
    s->vt = std::make_unique<VtScreen>(con_cols, con_rows);
    s->pty = std::make_unique<ConPty>();
    if (!s->pty->start(s->cmd, s->dir, con_cols, con_rows, hwnd, WM_APP_CON, s->tag)) {
        question({L"The console did not start", s->pty->error(), L"!", {{L"OK", nullptr}}});
        return;
    }
    shells.push_back(std::move(s));
    shell = static_cast<int>(shells.size()) - 1;
    con = true;
    focus = FO_CON;
    redraw();
}

void App::con_close(int i) {
    if (i < 0 || i >= static_cast<int>(shells.size())) return;
    shells.erase(shells.begin() + i);
    if (shell > i || shell >= static_cast<int>(shells.size())) shell = std::max(0, shell - 1);
    if (shells.empty()) {
        con = false;
        focus = FO_TEXT;
    }
    redraw();
}

// The key first gives the focus to a console that is open, then hides it; the button only shows and hides.
void App::con_toggle(bool by_key) {
    if (con && by_key && focus != FO_CON) {
        focus = FO_CON;
        redraw();
        return;
    }
    con = !con;
    focus = con ? FO_CON : FO_TEXT;
    if (con && shells.empty()) {
        con = false;
        con_new();
    }
    redraw();
}

void App::con_cd() {
    if (shell >= static_cast<int>(shells.size())) return;
    Shell& s = *shells[static_cast<size_t>(shell)];
    const std::wstring dir = con_dir(), c = conpty_cd_command(dir, conpty_is_powershell(s.cmd)) + L"\r";
    s.pty->write(vt_paste_bytes(c, false));
    s.dir = dir;
    focus = FO_CON;
    redraw();
}

void App::con_message(WPARAM w, LPARAM tag) {
    for (size_t i = 0; i < shells.size(); ++i) {
        Shell& s = *shells[i];
        if (s.tag != tag) continue;
        std::string out;
        const int64_t before = s.vt->dropped() + s.vt->history_size();
        if (s.pty->read(out)) {
            s.vt->feed(out);
            const std::string back = s.vt->take_responses();
            if (!back.empty()) s.pty->write(back);
            if (s.back) s.back = std::min(s.vt->history_size(), s.back + static_cast<int>(s.vt->dropped() + s.vt->history_size() - before));
            if (!s.vt->cwd().empty()) s.dir = s.vt->cwd();
        }
        if (w == 1) con_close(static_cast<int>(i));
        redraw();
        return;
    }
}

bool App::con_cell(float x, float y, int64_t& l, int& col) {
    const Shell& s = *shells[static_cast<size_t>(shell)];
    const int row = std::max(0, std::min(con_rows - 1, static_cast<int>(std::floor((y - con_y) / con_lh))));
    const int first = s.vt->history_size() - std::min(s.back, s.vt->history_size());
    l = s.vt->dropped() + first + row;
    col = std::max(0, std::min(con_cols, static_cast<int>(std::lround((x - con_x) / con_cw))));
    return true;
}

bool App::con_key(WPARAM vk, bool ctrl, bool shift, bool alt) {
    if (shell >= static_cast<int>(shells.size())) return false;
    Shell& s = *shells[static_cast<size_t>(shell)];
    if (ctrl && !alt && vk == 'C' && (s.sel || shift)) {
        if (s.sel) {
            const int64_t d = s.vt->dropped();
            int64_t l0 = s.a_line - d, l1 = s.b_line - d;
            int c0 = s.a_col, c1 = s.b_col;
            if (l1 < l0 || (l1 == l0 && c1 < c0)) {
                std::swap(l0, l1);
                std::swap(c0, c1);
            }
            if (l0 >= 0 && l1 < s.vt->total_lines()) {
                if (c1 == 0 && l1 > l0) {
                    --l1;
                    c1 = con_cols;
                }
                clip_set(hwnd, s.vt->text(static_cast<int>(l0), c0, static_cast<int>(l1), c1 - 1));
            }
        }
        s.sel = false;
        return true;
    }
    if (ctrl && !alt && vk == 'V') {
        const std::wstring t = clip_get(hwnd);
        if (!t.empty()) s.pty->write(vt_paste_bytes(t, s.vt->bracketed_paste()));
        s.back = 0;
        return true;
    }
    if (shift && !ctrl && (vk == VK_PRIOR || vk == VK_NEXT)) {
        s.back = std::max(0, std::min(s.vt->history_size(), s.back + (vk == VK_PRIOR ? con_rows - 1 : 1 - con_rows)));
        return true;
    }
    if (vk == VK_RETURN || vk == VK_BACK || vk == VK_ESCAPE || (vk == VK_TAB && !shift)) return false;   // they come as characters
    const std::string q = vt_key_sequence(static_cast<unsigned>(vk), ctrl, shift, alt, s.vt->app_cursor());
    if (q.empty()) return false;
    s.pty->write(q);
    s.back = 0;
    s.sel = false;
    return true;
}

void App::con_char(wchar_t c) {
    if (shell >= static_cast<int>(shells.size())) return;
    Shell& s = *shells[static_cast<size_t>(shell)];
    if (IS_HIGH_SURROGATE(c)) {
        con_high = c;
        return;
    }
    std::string b;
    if (c == 8) b = "\x7f";
    else if (c == 127) b = "\x08";
    else {
        wchar_t w[2] = {con_high, c};
        const bool two = IS_LOW_SURROGATE(c) && con_high;
        char u[8];
        const int n = WideCharToMultiByte(CP_UTF8, 0, two ? w : &c, two ? 2 : 1, u, 8, nullptr, nullptr);
        b.assign(u, static_cast<size_t>(n));
    }
    con_high = 0;
    s.pty->write(b);
    s.back = 0;
    s.sel = false;
}

void App::draw_console(float x, float y, float w, float h) {
    hits.push_back({x, y, w, h, HIT_CON_TEXT, 0, L"", IDC_IBEAM, false});
    hits.push_back({x, y, w, 32, HIT_PLATE, 0, L"", nullptr, false});
    const bool over = spot(x, y - 4, w, 8, HIT_CON_GRIP, 0, L"", false, IDC_SIZENS);
    if (over || drag == HIT_CON_GRIP) line(x, y - 1, w, 2, lk.blue);
    float rx = x + w - 6 - 26;
    button(rx, y + 4, 26, 24, 6, HIT_CON_HIDE, 0, L"Hide the console (Ctrl+`)");
    glyph(F_ICON_S, rx, y + 4, 26, 24, L'\xE70D', lk.dim);
    const float gw = tw(F_12, L"Go to file folder") + 16;
    if (w > 330) {
        rx -= gw + 2;
        button(rx, y + 4, gw, 24, 6, HIT_CON_CD, 0, L"Go to the folder of the open file (Ctrl+Shift+`)");
        mid(F_12, rx, y + 4, gw, 24, L"Go to file folder", lk.dim);
    }
    const int n = static_cast<int>(shells.size());
    const float room = rx - x - 6 - 34, each = std::max(40.0f, std::min(200.0f, room / static_cast<float>(std::max(1, n)) - 2));
    float tx = x + 6;
    clip(x, y, rx - x, 32);
    for (int i = 0; i < n; ++i) {
        const Shell& s = *shells[static_cast<size_t>(i)];
        std::wstring name = s.dir.size() <= 3 ? s.dir : file_name(s.dir);
        const bool on = i == shell;
        const float t = std::min(each, std::max(56.0f, tw(F_12, name) + (on ? 36 : 22)));
        if (on) rr(tx, y + 4, t, 24, 6, lk.pill);
        if (spot(tx, y + 4, t, 24, HIT_CON_TAB, i, s.dir)) rr(tx, y + 4, t, 24, 6, lk.hover);
        txt(F_12, tx + 10, y + 4, 24, name, on ? lk.text : lk.dim, t - (on ? 34 : 18));
        if (on) {
            if (spot(tx + t - 24, y + 4, 24, 24, HIT_CON_X, i, L"End this console")) rr(tx + t - 24, y + 4, 24, 24, 6, lk.hover);
            glyph(F_ICON_S, tx + t - 24, y + 4, 24, 24, L'\xE8BB', lk.dim);
        }
        tx += t + 2;
    }
    r.clear_clip();
    button(tx, y + 4, 26, 24, 6, HIT_CON_NEW, 0, L"New console (Ctrl+Shift+T in the console)");
    glyph(F_ICON_S, tx, y + 4, 26, 24, L'\xE710', lk.dim);
    if (shell >= n) return;

    con_x = std::round((x + 12) * scale) / scale;
    con_y = std::round((y + 34) * scale) / scale;
    const int cols = std::max(10, static_cast<int>((w - 26) / con_cw)), rows = std::max(2, static_cast<int>((h - 40) / con_lh));
    if (cols != con_cols || rows != con_rows) {
        con_cols = cols;
        con_rows = rows;
    }
    Shell& s = *shells[static_cast<size_t>(shell)];
    if (s.vt->cols() != cols || s.vt->rows() != rows) {
        s.vt->resize(cols, rows);
        s.pty->resize(cols, rows);
    }
    const uint32_t* pal = lk.dark ? kPalDark : kPalLight;
    s.back = std::min(s.back, s.vt->history_size());
    const int first = s.vt->history_size() - s.back;
    clip(x, y + 32, w, h - 32);
    for (int i = 0; i < rows; ++i) {
        const VtLine& l = s.vt->line(first + i);
        const float ry = con_y + static_cast<float>(i) * con_lh;
        const int64_t serial = s.vt->dropped() + first + i;
        int s0 = 0, s1 = 0;
        if (s.sel) {
            int64_t a = s.a_line, b = s.b_line;
            int ca = s.a_col, cb = s.b_col;
            if (b < a || (a == b && cb < ca)) {
                std::swap(a, b);
                std::swap(ca, cb);
            }
            if (serial >= a && serial <= b) {
                s0 = serial == a ? ca : 0;
                s1 = serial == b ? cb : cols;
            }
        }
        for (int c = 0; c < std::min(cols, static_cast<int>(l.cells.size())); ++c) {
            const VtCell& q = l.cells[static_cast<size_t>(c)];
            uint32_t fg0 = vt_resolve_color((q.attr & VT_BOLD) && (q.fg & 0xFF000000u) == VT_IDX && (q.fg & 255u) < 8 ? q.fg + 8 : q.fg, lk.text, pal);
            uint32_t bg0 = q.bg ? vt_resolve_color(q.bg, 0, pal) : 0;
            if (q.attr & VT_INVERSE) {
                const uint32_t t = fg0;
                fg0 = bg0 ? bg0 : lk.head;
                bg0 = t;
            }
            if (q.attr & VT_DIM) fg0 = alpha(fg0, 0x99u);
            const float cx = con_x + static_cast<float>(c) * con_cw;
            if (bg0) line(cx, ry, con_cw, con_lh, bg0);
            if (c >= s0 && c < s1) line(cx, ry, con_cw, con_lh, lk.sel);
            if (q.attr & VT_UNDERLINE) line(cx, ry + con_lh - 3, con_cw, 1, fg0);
            if (q.ch == U' ' || q.ch == 0 || (q.attr & VT_HIDDEN)) continue;
            if (draw_cell_glyph(r, q.ch, std::round(cx * scale), std::round(ry * scale), std::round(con_cw * scale), std::round(con_lh * scale), fg0, std::max(1.0f, std::round(scale)))) continue;
            std::wstring one(1, static_cast<wchar_t>(q.ch));
            if (q.ch > 0xFFFF) one = {static_cast<wchar_t>(0xD800 + ((q.ch - 0x10000) >> 10)), static_cast<wchar_t>(0xDC00 + ((q.ch - 0x10000) & 0x3FF))};
            sym(true, cx, ry, con_lh, one, static_cast<uint32_t>(q.ch), fg0);
        }
    }
    if (s.vt->cursor_visible()) {
        const float cx = con_x + static_cast<float>(s.vt->cursor_x()) * con_cw, cy = con_y + static_cast<float>(s.vt->cursor_y() + s.back) * con_lh;
        if (cy < y + h) {
            if (focus == FO_CON && on_top) line(cx, cy + 1, con_cw, con_lh - 2, alpha(lk.text, 0xB0u));
            else stroke(cx, cy + 1, con_cw, con_lh - 2, 0, 1, lk.dim);
        }
    }
    r.clear_clip();
    if (s.vt->history_size() > 0) {
        const float track = h - 44, total = static_cast<float>(s.vt->total_lines()), len = app_style::thumb_length(track, static_cast<float>(rows), total);
        rr(x + w - 8, y + 36 + (track - len) * static_cast<float>(first) / std::max(1.0f, total - static_cast<float>(rows)), 4, len, 2, alpha(lk.text, 0x50u));
    }
}
