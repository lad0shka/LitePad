// ta_editor.cpp - the page with the text: rows (wrapped or not), drawing, the caret and its moves, commands, search, the pair
// of a bracket, the minimap.
#include "ta.h"
#include <algorithm>
#include <climits>
#include <cmath>
#include <cwctype>

namespace {

constexpr size_t kMaxColored = 20000;   // characters of a line that is still colored: longer ones are data, not code
constexpr float kPadTop = 6.0f;

// Characters that stand on the grid of the font when drawn as a run; others are drawn one by one, each at its cell.
bool plain(wchar_t c) { return (c >= 32 && c < 0x250) || (c >= 0x400 && c < 0x530); }

std::wstring grouped(size_t n) {
    std::wstring s = std::to_wstring(n);
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), 1, L',');
    return s;
}
std::wstring count_of(size_t n, const wchar_t* what) { return grouped(n) + L" " + what + (n == 1 ? L"" : L"s"); }

int cells(const std::wstring& s, size_t from, size_t to) {
    int col = 0;
    for (size_t i = from; i < to && i < s.size(); ++i) col += char_cells(s, i, col);
    return col;
}

// The character whose cell is at `col` of the row that begins at `from`; no further than `to`.
size_t at_col(const std::wstring& s, size_t from, size_t to, float col) {
    int c = 0;
    size_t i = from;
    while (i < to) {
        const int n = char_cells(s, i, c);
        if (static_cast<float>(c) + static_cast<float>(n) * 0.5f > col && n > 0) break;
        c += n;
        ++i;
    }
    while (i > from && i < s.size() && IS_LOW_SURROGATE(s[i])) --i;
    return i;
}

}  // namespace

int char_cells(const std::wstring& s, size_t i, int col) {
    const wchar_t c = s[i];
    if (c == L'\t') return 4 - col % 4;
    if (c < 0x300) return 1;
    if (IS_LOW_SURROGATE(c)) return 0;
    if (IS_HIGH_SURROGATE(c)) return 2;
    return vt_char_width(c);
}

void Doc::touched() {
    ++ver;
    if (t.changed_from < 0) return;
    syn_n = std::min(syn_n, t.changed_from);
    if (rows_from < static_cast<int>(rows.size()) - 1) rows_tail = -1;   // the rows of an earlier edit were not counted yet
    rows_from = std::min(rows_from, t.changed_from);
    t.changed_from = -1;
    draft_due = true;
}

// --- rows ---

void App::breaks(const std::wstring& s, std::vector<int>& at) const {
    at.assign(1, 0);
    int col = 0, space = -1;
    for (int i = 0; i < static_cast<int>(s.size()); ++i) {
        const int n = char_cells(s, static_cast<size_t>(i), col);
        const bool blank = s[static_cast<size_t>(i)] == L' ' || s[static_cast<size_t>(i)] == L'\t';
        if (col + n > pg.cols && !blank && i > at.back()) {   // blanks hang over the edge
            const int b = space >= at.back() ? space + 1 : i;
            at.push_back(b);
            col = cells(s, static_cast<size_t>(b), static_cast<size_t>(i));
        }
        if (blank) space = i;
        col += char_cells(s, static_cast<size_t>(i), col);
    }
}

void App::lay_rows(Doc& d) {
    if (!wraps(d)) return;
    const int n = static_cast<int>(d.t.lines.size());
    if (d.rows_cols != pg.cols || d.rows.empty()) {
        d.rows_from = 0;
        d.rows_tail = -1;
    }
    const int tail = d.rows_tail, was = static_cast<int>(d.rows.size()) - 1;
    d.rows_tail = -1;
    if (d.rows_from >= n && was == n) return;
    // Typing: the lines below keep their rows, which only move. Counting them all again takes 10 ms in 4 MB.
    std::vector<int> at;
    auto count = [&](int l) {
        const std::wstring& s = d.t.lines[static_cast<size_t>(l)];
        if (static_cast<int>(s.size()) * 4 <= pg.cols || cells(s, 0, s.size()) <= pg.cols) return 1;
        breaks(s, at);
        return static_cast<int>(at.size());
    };
    const int old = tail - (n - was);   // the number that line had before
    if (tail > d.rows_from && tail <= n && old >= d.rows_from && old <= was) {
        const int first = d.rows[static_cast<size_t>(old)];
        if (n > was) d.rows.insert(d.rows.begin() + old, static_cast<size_t>(n - was), 0);
        else if (n < was) d.rows.erase(d.rows.begin() + tail, d.rows.begin() + old);
        int row = d.rows[static_cast<size_t>(d.rows_from)];
        for (int l = d.rows_from; l < tail; ++l) {
            d.rows[static_cast<size_t>(l)] = row;
            row += count(l);
        }
        if (n != was || row != first) for (int l = tail; l <= n; ++l) d.rows[static_cast<size_t>(l)] += row - first;
        d.rows_from = n;
        return;
    }
    d.rows_from = std::min(d.rows_from, std::max(0, static_cast<int>(d.rows.size()) - 1));
    d.rows.resize(static_cast<size_t>(n) + 1);
    if (d.rows_from == 0) d.rows[0] = 0;
    for (int l = d.rows_from; l < n; ++l) d.rows[static_cast<size_t>(l) + 1] = d.rows[static_cast<size_t>(l)] + count(l);
    d.rows_from = n;
    d.rows_cols = pg.cols;
}

int App::row_line(Doc& d, int row) const {
    const int n = static_cast<int>(d.t.lines.size());
    if (!wraps(d)) return std::max(0, std::min(n - 1, row));
    const int l = static_cast<int>(std::upper_bound(d.rows.begin(), d.rows.end(), row) - d.rows.begin()) - 1;
    return std::max(0, std::min(n - 1, l));
}

int App::row_of(Doc& d, TextPos p) {
    if (!wraps(d)) return p.l;
    lay_rows(d);
    const int first = d.rows[static_cast<size_t>(p.l)];
    if (d.rows[static_cast<size_t>(p.l) + 1] - first <= 1) return first;
    std::vector<int> at;
    breaks(d.t.lines[static_cast<size_t>(p.l)], at);
    return first + static_cast<int>(std::upper_bound(at.begin(), at.end(), p.c) - at.begin()) - 1;
}

TextPos App::pos_at(Doc& d, float x, float y) {
    lay_rows(d);
    const int row = std::max(0, std::min(row_count(d) - 1, static_cast<int>(std::floor((y - pg.y - kPadTop) / lh + d.top))));
    const int l = row_line(d, row);
    const std::wstring& s = d.t.lines[static_cast<size_t>(l)];
    size_t a = 0, b = s.size();
    bool last = true;
    if (wraps(d) && d.rows[static_cast<size_t>(l) + 1] - d.rows[static_cast<size_t>(l)] > 1) {
        std::vector<int> at;
        breaks(s, at);
        const size_t k = static_cast<size_t>(row - d.rows[static_cast<size_t>(l)]);
        a = static_cast<size_t>(at[k]);
        if (k + 1 < at.size()) {
            b = static_cast<size_t>(at[k + 1]);
            last = false;
        }
    }
    size_t c = at_col(s, a, b, (x - pg.tx) / cw + d.left);
    if (!last && c >= b) c = b - 1;   // the end of a wrapped row is the start of the next one
    return d.t.clamp({l, static_cast<int>(c)});
}

void App::clamp_scroll(Doc& d) {
    const double foot = set.pen ? (pg.w < 500 ? 96.0 : 62.0) : 24.0, most = row_count(d) + (kPadTop + foot - pg.h) / lh;
    d.top = std::max(0.0, std::min(d.top, most));
    if (wraps(d)) d.left = 0;
    d.left = std::max(0.0f, std::min(d.left, static_cast<float>(std::max(0, d.max_cols + 4 - pg.cols))));
}

void App::show_caret(bool center) {
    Doc* d = doc();
    if (!d || pg.h <= 0) return;
    lay_rows(*d);
    const TextPos p = d->t.caret().at;
    const int row = row_of(*d, p);
    const double seen = std::max(1.0, (pg.h - kPadTop - (set.pen ? (pg.w < 500 ? 88.0 : 52.0) : 8.0)) / lh);
    if (center && (row < d->top || row + 1 > d->top + seen)) d->top = row - seen * 0.4;
    else if (row < d->top) d->top = row;
    else if (row + 1 > d->top + seen) d->top = row + 1 - seen;
    if (!wraps(*d)) {
        const int col = cells(d->t.lines[static_cast<size_t>(p.l)], 0, static_cast<size_t>(p.c));
        d->max_cols = std::max(d->max_cols, col);
        if (static_cast<float>(col) < d->left + 2) d->left = static_cast<float>(std::max(0, col - 8));
        if (static_cast<float>(col) > d->left + static_cast<float>(pg.cols) - 2) d->left = static_cast<float>(col - pg.cols + 8);
    }
    clamp_scroll(*d);
    caret_on = true;
    SetTimer(hwnd, TM_CARET, std::max(200u, std::min(2000u, GetCaretBlinkTime())), nullptr);
    need_frame = true;
}

// --- colors of the code ---

uint8_t App::syn_at(Doc& d, int l) {
    if (d.syn.size() < d.t.lines.size() + 1) d.syn.resize(d.t.lines.size() + 1);
    d.syn[0] = 0;
    std::vector<SynSpan> sp;
    for (; d.syn_n < l; ++d.syn_n) {
        uint8_t st = d.syn[static_cast<size_t>(d.syn_n)];
        const std::wstring& s = d.t.lines[static_cast<size_t>(d.syn_n)];
        if (s.size() <= kMaxColored) syn_line(d.lang, s, st, sp);
        d.syn[static_cast<size_t>(d.syn_n) + 1] = st;
    }
    return d.syn[static_cast<size_t>(l)];
}

void App::tokens(Doc& d, int l, std::vector<SynSpan>& out) {
    out.clear();
    const std::wstring& s = d.t.lines[static_cast<size_t>(l)];
    if (d.lang == LANG_NONE || s.size() > kMaxColored) return;
    uint8_t st = syn_at(d, l);
    syn_line(d.lang, s, st, out);
}

// The pair of the bracket at the caret: the one before it, else the one after it. Strings and comments do not count.
bool App::bracket_pair(Doc& d, TextPos& a, TextPos& b) {
    if (d.lang == LANG_NONE || d.lang == LANG_MD || d.t.has_selection() || !d.t.more.empty()) return false;
    static const std::wstring open = L"([{", close = L")]}";
    std::vector<SynSpan> sp;
    auto code = [&](int l) {
        std::wstring s = d.t.lines[static_cast<size_t>(l)];
        tokens(d, l, sp);
        for (const SynSpan& t : sp) {
            if (t.tok == SYN_STRING || t.tok == SYN_COMMENT) {
                for (int i = t.start; i < t.start + t.len && i < static_cast<int>(s.size()); ++i) s[static_cast<size_t>(i)] = L' ';
            }
        }
        return s;
    };
    const TextPos c = d.t.caret().at;
    std::wstring s = code(c.l);
    int p = -1;
    for (int i : {c.c - 1, c.c}) {
        if (p < 0 && i >= 0 && i < static_cast<int>(s.size()) && (open + close).find(s[static_cast<size_t>(i)]) != std::wstring::npos) p = i;
    }
    if (p < 0) return false;
    const wchar_t ch = s[static_cast<size_t>(p)];
    const size_t up = open.find(ch);
    const wchar_t other = up != std::wstring::npos ? close[up] : open[close.find(ch)];
    const int step = up != std::wstring::npos ? 1 : -1;
    int l = c.l, i = p, depth = 0;
    for (int looked = 0; looked < 5000; ++looked) {
        for (; i >= 0 && i < static_cast<int>(s.size()); i += step) {
            const wchar_t q = s[static_cast<size_t>(i)];
            if (q == ch) ++depth;
            else if (q == other && --depth == 0) {
                a = {c.l, p};
                b = {l, i};
                return true;
            }
        }
        l += step;
        if (l < 0 || l >= static_cast<int>(d.t.lines.size())) return false;
        s = code(l);
        i = step > 0 ? 0 : static_cast<int>(s.size()) - 1;
    }
    return false;
}

// --- drawing ---

void App::draw_page(float x, float y, float w, float h) {
    if (h < 20 || w < 40) return;
    rr(x, y, w, h, 8, lk.page);
    Doc* d = doc();
    if (!d) {
        draw_empty(x, y, w, h);
        return;
    }
    float ty = y;
    if (d->strip != Doc::NONE) draw_strip(*d, x, ty, w);
    if (find) draw_find(x, ty, w);
    pg.x = x;
    pg.y = ty;
    pg.w = w;
    pg.h = std::max(10.0f, y + h - ty);
    if (d->read) {
        draw_md(*d, x, pg.y, w, pg.h);
        return;
    }
    draw_text(*d);
    // A new file with nothing in it: the files opened last, until something is typed.
    if (d->is_new() && !d->diff && d->t.lines.size() == 1 && d->t.lines[0].empty()) {
        const float in = std::min(440.0f, w - 48);
        draw_recent(x + (w - in) * 0.5f, pg.y + 48, in, y + h - (set.pen ? 60.0f : 8.0f));
    }
    if (set.pen) draw_plate(x, y + h, w, h);
}

void App::draw_text(Doc& d) {
    const int n = static_cast<int>(d.t.lines.size());
    const float mini = set.mini ? kMini : 0.0f, digits = static_cast<float>(std::to_wstring(n).size());
    const float gw = set.num ? std::max(46.0f, 24.0f + 8.3f * digits * static_cast<float>(set.zoom) / 100.0f) : 6.0f;
    pg.tx = pg.x + gw + 8;
    pg.tw = std::max(20.0f, pg.w - gw - 8 - 14 - mini);
    pg.cols = std::max(4, static_cast<int>(pg.tw / cw));
    // The same line stays on top when the width changes.
    if (wraps(d) && d.rows_cols != pg.cols && d.rows.size() == d.t.lines.size() + 1 && d.rows_cols > 0) {
        const int l = row_line(d, static_cast<int>(d.top));
        const double part = d.top - d.rows[static_cast<size_t>(l)];
        lay_rows(d);
        d.top = d.rows[static_cast<size_t>(l)] + std::min(part, static_cast<double>(d.rows[static_cast<size_t>(l) + 1] - d.rows[static_cast<size_t>(l)]));
    }
    lay_rows(d);
    if (d.follow && d.stick) d.top = 1e12;
    clamp_scroll(d);
    if (find == 1) find_run();

    hits.push_back({pg.x, pg.y, pg.w - mini, pg.h, HIT_TEXT, 0, L"", IDC_IBEAM, false});
    if (set.num) hits.push_back({pg.x, pg.y, gw, pg.h, HIT_GUTTER, 0, L"", IDC_ARROW, false});
    clip(pg.x, pg.y, pg.w - mini, pg.h);

    size_t main = 0;
    const std::vector<TextCaret> cs = d.t.carets(&main);
    const bool sel = d.t.has_selection();
    TextPos ba, bb;
    const bool pair = bracket_pair(d, ba, bb);
    std::vector<SynSpan> sp;
    std::vector<int> at;
    std::wstring run;
    const float y0 = pg.y + kPadTop - static_cast<float>((d.top - std::floor(d.top)) * lh);
    int row = static_cast<int>(std::floor(d.top));
    int l = row_line(d, row);
    int k = wraps(d) ? row - d.rows[static_cast<size_t>(l)] : 0;
    float y = y0;
    auto hm = std::lower_bound(hit.begin(), hit.end(), l, [](const TextMatch& m, int v) { return m.l < v; });
    const bool marks = find == 1 && hit_doc == &d;
    for (; l < n && y < pg.y + pg.h; ++l, k = 0) {
        const std::wstring& s = d.t.lines[static_cast<size_t>(l)];
        if (wraps(d) && d.rows[static_cast<size_t>(l) + 1] - d.rows[static_cast<size_t>(l)] > 1) breaks(s, at);
        else at.assign(1, 0);
        tokens(d, l, sp);
        const bool here = l == d.t.cl;
        const float yl = y - static_cast<float>(k) * lh, hl = static_cast<float>(at.size()) * lh;
        if (here && !sel && set.curl) line(pg.x, yl, pg.w - mini, hl, lk.cur_line);
        if (d.patch && !s.empty() && (s[0] == L'+' || s[0] == L'-')) line(pg.x, yl, pg.w - mini, hl, s[0] == L'+' ? 0x282EA043u : 0x28F85149u);
        if (set.num) {
            const std::wstring no = std::to_wstring(l + 1);
            txt(F_MONO, pg.x + gw - 14 - tw(F_MONO, no), yl, lh, no, here && !sel ? lk.gutter_on : lk.gutter);
        }
        if (static_cast<size_t>(l) < d.t.mark.size() && d.t.mark[static_cast<size_t>(l)]) line(pg.x + gw - 2, yl, 2, hl, lk.blue);
        size_t si = 0;
        while (marks && hm != hit.end() && hm->l < l) ++hm;
        for (; k < static_cast<int>(at.size()); ++k, y += lh) {
            if (y >= pg.y + pg.h) break;
            const int a = at[static_cast<size_t>(k)], b = k + 1 < static_cast<int>(at.size()) ? at[static_cast<size_t>(k) + 1] : static_cast<int>(s.size());
            const bool tail = k + 1 == static_cast<int>(at.size());
            auto xc = [&](int c) { return pg.tx + (static_cast<float>(cells(s, static_cast<size_t>(a), static_cast<size_t>(c))) - d.left) * cw; };
            for (const TextCaret& c : cs) {
                if (c.empty()) continue;
                const TextPos lo = c.lo(), hi = c.hi();
                if (hi.l < l || lo.l > l) continue;
                const int f0 = std::max(a, lo.l < l ? 0 : lo.c), t0 = std::min(b, hi.l > l ? b : hi.c);
                const bool more = hi.l > l && tail;
                if (f0 > t0 || (f0 == t0 && !more)) continue;
                const float x0 = xc(f0);
                line(x0, y, xc(t0) - x0 + (more ? cw * 0.5f : 0.0f), lh, lk.sel);
            }
            if (marks) {
                for (auto m = hm; m != hit.end() && m->l == l; ++m) {
                    const int f0 = std::max(a, m->c), t0 = std::min(b, m->c + m->len);
                    if (f0 >= t0) continue;
                    const float x0 = xc(f0);
                    rr(x0, y + 1, xc(t0) - x0, lh - 2, 2, m - hit.begin() == hit_at ? 0xD9E5A50Au : 0x6BE5A50Au);
                }
            }
            if (pair) {
                for (const TextPos& p : {ba, bb}) {
                    if (p.l != l || p.c < a || p.c >= b) continue;
                    rr(xc(p.c), y + 1, cw, lh - 2, 3, lk.sel);
                    stroke(xc(p.c) - 1, y + 1, cw + 2, lh - 2, 3, 1, lk.gutter_on);
                }
            }
            int col = 0;
            float x0 = 0;
            uint32_t color = 0;
            run.clear();
            auto flush = [&] {
                if (!run.empty()) txt(F_MONO, x0, y, lh, run, color);
                run.clear();
            };
            const int first = static_cast<int>(d.left) - 2, last = static_cast<int>(d.left) + pg.cols + 3;
            for (int i = a; i < b && col < last; ++i) {
                const wchar_t ch = s[static_cast<size_t>(i)];
                const int nc = char_cells(s, static_cast<size_t>(i), col);
                while (si < sp.size() && i >= sp[si].start + sp[si].len) ++si;
                const bool in_hit = marks && hit_at < static_cast<int>(hit.size()) && hit[static_cast<size_t>(hit_at)].l == l && i >= hit[static_cast<size_t>(hit_at)].c &&
                                    i < hit[static_cast<size_t>(hit_at)].c + hit[static_cast<size_t>(hit_at)].len;
                const uint32_t c = in_hit ? 0xFF1B1B1Du : lk.tok[si < sp.size() && i >= sp[si].start ? sp[si].tok : SYN_TEXT];
                if (col + nc > first) {
                    const float x = pg.tx + (static_cast<float>(col) - d.left) * cw;
                    if (ch == L' ' || ch == L'\t') {
                        flush();
                        if (set.ws && ch == L' ') rr(x + cw * 0.5f - 1, y + lh * 0.5f - 1, 2, 2, 1, lk.gutter);
                        if (set.ws && ch == L'\t') line(x + 2, y + lh * 0.5f, static_cast<float>(nc) * cw - 5, 1, lk.gutter);
                    } else if (plain(ch)) {
                        if (run.empty() || c != color) {
                            flush();
                            x0 = x;
                            color = c;
                        }
                        run.push_back(ch);
                    } else if (!IS_LOW_SURROGATE(ch)) {
                        flush();
                        const bool two = IS_HIGH_SURROGATE(ch) && i + 1 < b;
                        const std::wstring one = ch < 32 ? std::wstring(1, L'\xB7') : s.substr(static_cast<size_t>(i), two ? 2 : 1);
                        const uint32_t cp = two ? 0x10000u + ((static_cast<uint32_t>(ch) - 0xD800u) << 10) + (static_cast<uint32_t>(s[static_cast<size_t>(i) + 1]) - 0xDC00u) : one[0];
                        sym(false, x, y, lh, one, cp, c);
                    }
                }
                col += nc;
            }
            flush();
            if (tail && !wraps(d)) d.max_cols = std::max(d.max_cols, col);
            if (caret_on && focus == FO_TEXT) {
                for (const TextCaret& c : cs) {
                    if (c.at.l == l && c.at.c >= a && (c.at.c < b || (tail && c.at.c == b))) {
                        caret_x = xc(c.at.c);
                        caret_y = y;
                        line(caret_x - (c.at.c > a ? 1 : 0), y + 2, 2, lh - 4, lk.caret);
                    }
                }
            }
        }
    }
    r.clear_clip();
    if (set.mini) draw_mini(d, pg.x + pg.w - kMini, pg.y, kMini, pg.h);

    const float total = static_cast<float>(row_count(d)) * lh + kPadTop + 62, view = pg.h;
    if (total > view + lh) {
        const float track = pg.h - 12, len = app_style::thumb_length(track, view, total), most = total - view;
        const float ty = pg.y + 6 + (track - len) * std::min(1.0f, static_cast<float>(d.top) * lh / std::max(1.0f, most));
        const float ex = pg.x + pg.w - mini;
        hits.push_back({ex - 12, pg.y, 12, pg.h, HIT_THUMB, 0, L"", IDC_ARROW, false});
        const bool on = drag == HIT_THUMB || (hot >= 0 && hot == static_cast<int>(hits.size()) - 1);
        rr(ex - (on ? 10.0f : 8.0f), ty, on ? 6.0f : 4.0f, len, 3, alpha(lk.text, on ? 0x80u : 0x50u));
    }
    if (!wraps(d) && d.max_cols + 4 > pg.cols) {
        const float all = static_cast<float>(d.max_cols + 4), len = app_style::thumb_length(pg.tw, static_cast<float>(pg.cols), all);
        const float x = pg.tx + (pg.tw - len) * d.left / std::max(1.0f, all - static_cast<float>(pg.cols));
        hits.push_back({pg.tx, pg.y + pg.h - 10, pg.tw, 10, HIT_THUMB_H, 0, L"", IDC_ARROW, false});
        const bool on = drag == HIT_THUMB_H || (hot >= 0 && hot == static_cast<int>(hits.size()) - 1);
        rr(x, pg.y + pg.h - (on ? 8.0f : 7.0f), len, on ? 6.0f : 4.0f, 3, alpha(lk.text, on ? 0x80u : 0x50u));
    }
}

void App::draw_mini(Doc& d, float x, float y, float w, float h) {
    const int n = static_cast<int>(d.t.lines.size()), seen = static_cast<int>((h - 12) / 4);
    const int first_line = row_line(d, static_cast<int>(d.top));
    const double part = n > seen ? std::min(1.0, static_cast<double>(first_line) / std::max(1, n - static_cast<int>(pg.h / lh))) : 0.0;
    const int from = static_cast<int>(part * std::max(0, n - seen));
    hits.push_back({x, y, w, h, HIT_MINIMAP, from, L"", IDC_ARROW, false});
    clip(x, y, w, h);
    const float top = y + 6 + static_cast<float>(first_line - from) * 4;
    rr(x, top, w - 2, std::max(8.0f, pg.h / lh * 4), 3, lk.hover);
    std::vector<SynSpan> sp;
    for (int l = from; l < std::min(n, from + seen + 1); ++l) {
        const std::wstring& s = d.t.lines[static_cast<size_t>(l)];
        const float ly = y + 6 + static_cast<float>(l - from) * 4;
        tokens(d, l, sp);
        size_t si = 0;
        int col = 0;
        for (int i = 0; i < static_cast<int>(s.size()) && col < 62;) {
            if (s[static_cast<size_t>(i)] == L' ' || s[static_cast<size_t>(i)] == L'\t') {
                col += char_cells(s, static_cast<size_t>(i), col);
                ++i;
                continue;
            }
            while (si < sp.size() && i >= sp[si].start + sp[si].len) ++si;
            const bool in = si < sp.size() && i >= sp[si].start;
            const int stop = in ? sp[si].start + sp[si].len : si < sp.size() ? sp[si].start : static_cast<int>(s.size());
            int e = i;
            while (e < stop && e < static_cast<int>(s.size()) && s[static_cast<size_t>(e)] != L' ' && s[static_cast<size_t>(e)] != L'\t') ++e;
            e = std::max(e, i + 1);
            rr(x + 6 + static_cast<float>(col), ly, static_cast<float>(std::min(e - i, 62 - col)), 2, 0, alpha(lk.tok[in ? sp[si].tok : SYN_TEXT], 0xB8u));
            col += e - i;
            i = e;
        }
    }
    r.clear_clip();
}

// "6 lines, 24 words, 219 characters", and shorter for a narrow window. Line ends are not counted.
void App::count_sel(Doc& d) {
    const TextCaret now = d.t.caret();
    if (sel_ver == d.ver && sel_c.at == now.at && sel_c.from == now.from && d.t.more.empty() && !sel_text[0].empty()) return;
    sel_ver = d.ver;
    sel_c = now;
    size_t lines = 0, words = 0, chars = 0;
    int last = -1;
    for (const TextCaret& c : d.t.carets()) {
        const TextPos a = c.lo(), b = c.hi();
        for (int l = a.l; l <= b.l; ++l) {
            const std::wstring& s = d.t.lines[static_cast<size_t>(l)];
            const size_t f0 = l == a.l ? static_cast<size_t>(a.c) : 0, t0 = l == b.l ? static_cast<size_t>(b.c) : s.size();
            bool in = false;
            for (size_t i = f0; i < t0; ++i) {
                if (!IS_LOW_SURROGATE(s[i])) ++chars;
                const bool sp = iswspace(s[i]) != 0;
                if (!sp && !in) ++words;
                in = !sp;
            }
            if (l != last && !(l == b.l && b.c == 0 && b.l > a.l)) ++lines;
            last = l;
        }
    }
    sel_text[2] = count_of(lines, L"line");
    sel_text[1] = sel_text[2] + L", " + count_of(words, L"word");
    sel_text[0] = sel_text[1] + L", " + count_of(chars, L"character");
}

// --- commands ---

void App::edited(bool changed, bool one) {
    Doc* d = doc();
    if (!d) return;
    if (changed) {
        d->follow = false;
        if (d->strip == Doc::GROWS) d->strip = Doc::NONE;
        SetTimer(hwnd, TM_DRAFT, 1500, nullptr);
    }
    d->rows_tail = changed && one && d->t.more.empty() ? d->t.caret().at.l + 1 : -1;
    d->touched();
    d->want = -1;
    say.clear();
    show_caret();
}

void App::command(int c) {
    Doc* d = doc();
    if (!d || d->read) return;
    TextDoc& t = d->t;
    bool ch = false;
    switch (c) {
    case C_COMMENT: ch = t.comment(syn_comment_for_path(d->name)); break;
    case C_INDENT: ch = t.has_selection() ? t.indent() : t.tab(); break;
    case C_OUTDENT: ch = t.outdent(); break;
    case C_UP: ch = t.move_lines(true); break;
    case C_DOWN: ch = t.move_lines(false); break;
    case C_DUP: ch = t.duplicate_lines(); break;
    case C_DEL: ch = t.delete_lines(); break;
    case C_SORT: ch = t.sort_lines(); break;
    case C_UNIQ: ch = t.unique_lines(); break;
    case C_TRIM: ch = t.trim_lines(); break;
    case C_UPPER: ch = t.change_case(true); break;
    case C_LOWER: ch = t.change_case(false); break;
    default: break;
    }
    edited(ch);
}

bool App::text_key(WPARAM vk, bool ctrl, bool shift, bool alt) {
    Doc* d = doc();
    if (!d || d->read) return false;
    TextDoc& t = d->t;
    if (alt) {
        if (vk == VK_UP || vk == VK_DOWN) {
            command(vk == VK_UP ? C_UP : C_DOWN);
            return true;
        }
        return false;
    }
    switch (vk) {
    case VK_RETURN: edited(t.new_line(), true); return true;
    case VK_BACK: edited(t.erase(true, ctrl), true); return true;
    case VK_DELETE:
        if (shift) copy(true);
        else edited(t.erase(false, ctrl), true);
        return true;
    case VK_INSERT:
        if (shift) paste();
        else if (ctrl) copy(false);
        return true;
    case VK_TAB:
        if (ctrl) return false;
        edited(shift ? t.outdent() : t.tab());
        return true;
    case VK_ESCAPE:
        if (!t.more.empty() || t.has_selection()) {
            t.set_caret(t.caret().at);
            show_caret();
            return true;
        }
        return false;
    default: break;
    }
    if (ctrl && (vk == VK_UP || vk == VK_DOWN)) {
        d->top += vk == VK_UP ? -1 : 1;
        clamp_scroll(*d);
        redraw();
        return true;
    }
    if (vk != VK_LEFT && vk != VK_RIGHT && vk != VK_UP && vk != VK_DOWN && vk != VK_HOME && vk != VK_END && vk != VK_PRIOR && vk != VK_NEXT) return false;
    lay_rows(*d);
    size_t main = 0;
    std::vector<TextCaret> cs = t.carets(&main);
    const bool vert = vk == VK_UP || vk == VK_DOWN || vk == VK_PRIOR || vk == VK_NEXT;
    const int page = std::max(1, static_cast<int>((pg.h - 60) / lh));
    std::vector<int> at;
    auto seg = [&](int l) {
        if (wraps(*d)) breaks(t.lines[static_cast<size_t>(l)], at);
        else at.assign(1, 0);
    };
    for (size_t i = 0; i < cs.size(); ++i) {
        TextCaret& c = cs[i];
        TextPos p = c.at;
        const std::wstring& s = t.lines[static_cast<size_t>(p.l)];
        if (vk == VK_LEFT) p = !shift && !ctrl && !c.empty() ? c.lo() : ctrl ? t.word_left(p) : t.left(p);
        else if (vk == VK_RIGHT) p = !shift && !ctrl && !c.empty() ? c.hi() : ctrl ? t.word_right(p) : t.right(p);
        else if (vk == VK_HOME && ctrl) p = {0, 0};
        else if (vk == VK_END && ctrl) p = {static_cast<int>(t.lines.size()) - 1, static_cast<int>(t.lines.back().size())};
        else if (vk == VK_HOME || vk == VK_END) {
            seg(p.l);
            const size_t k = static_cast<size_t>(std::upper_bound(at.begin(), at.end(), p.c) - at.begin()) - 1;
            if (vk == VK_HOME) {
                int first = 0;   // of the text, then of the line
                while (first < static_cast<int>(s.size()) && (s[static_cast<size_t>(first)] == L' ' || s[static_cast<size_t>(first)] == L'\t')) ++first;
                p.c = k > 0 ? at[k] : p.c == first ? 0 : first;
            } else {
                p.c = k + 1 < at.size() ? at[k + 1] - 1 : static_cast<int>(s.size());
            }
        } else {
            seg(p.l);
            const size_t k = static_cast<size_t>(std::upper_bound(at.begin(), at.end(), p.c) - at.begin()) - 1;
            int col = cells(s, static_cast<size_t>(at[k]), static_cast<size_t>(p.c));
            if (i == main) {
                if (d->want < 0) d->want = col;
                col = d->want;
            }
            const int by = vk == VK_UP ? -1 : vk == VK_DOWN ? 1 : vk == VK_PRIOR ? -page : page;
            const int row = (wraps(*d) ? d->rows[static_cast<size_t>(p.l)] + static_cast<int>(k) : p.l) + by, all = row_count(*d);
            if (row < 0) p = {0, 0};
            else if (row >= all) p = {static_cast<int>(t.lines.size()) - 1, static_cast<int>(t.lines.back().size())};
            else {
                const int l = row_line(*d, row);
                seg(l);
                const size_t q = wraps(*d) ? static_cast<size_t>(row - d->rows[static_cast<size_t>(l)]) : 0;
                const std::wstring& z = t.lines[static_cast<size_t>(l)];
                const bool tail = q + 1 >= at.size();
                const size_t end = tail ? z.size() : static_cast<size_t>(at[q + 1]);
                size_t x = at_col(z, static_cast<size_t>(at[q]), end, static_cast<float>(col) + 0.01f);
                if (!tail && x >= end) x = end - 1;
                p = t.clamp({l, static_cast<int>(x)});
            }
            if (vk == VK_PRIOR || vk == VK_NEXT) d->top += by / static_cast<double>(cs.size());
        }
        c.at = p;
        if (!shift) c.from = p;
    }
    const int want = d->want;
    t.stop_typing();
    t.set_carets(cs, main);
    d->want = vert ? want : -1;
    show_caret();
    return true;
}

void App::copy(bool cut) {
    if (TextDoc* q = the_field()) {
        if (!q->has_selection()) return;
        clip_set(hwnd, q->selection());
        if (cut) {
            q->erase(true, false);
            field_changed();
        }
        return;
    }
    Doc* d = doc();
    if (!d || d->read) return;
    if (d->t.has_selection()) {
        clip_set(hwnd, d->t.selection());
        if (cut) edited(d->t.erase(true, false));
    } else {   // without a selection the whole line
        clip_set(hwnd, d->t.lines[static_cast<size_t>(d->t.cl)] + L"\r\n");
        if (cut) command(C_DEL);
    }
}

void App::paste() {
    std::wstring s = clip_get(hwnd);
    if (s.empty()) return;
    if (TextDoc* q = the_field()) {
        s = s.substr(0, s.find_first_of(L"\r\n"));
        q->insert(s);
        field_changed();
        return;
    }
    if (Doc* d = doc(); d && !d->read) edited(d->t.insert(s));
}

// --- search ---

void App::find_run() {
    Doc* d = doc();
    if (!d) return;
    if (hit_doc == d && hit_ver == d->ver) return;
    hit_doc = d;
    hit_ver = d->ver;
    hit.clear();
    if (fq.lines[0].empty()) return;
    std::wstring err;
    TextQuery q;
    q.what = fq.lines[0];
    q.match_case = match_case;
    q.word = word;
    text_find(d->t.lines, q, hit, err);
    if (hit_at >= static_cast<int>(hit.size())) hit_at = 0;
}

// The match at the caret or the next one after it.
void App::find_near() {
    hit_doc = nullptr;
    find_run();
    Doc* d = doc();
    if (!d || hit.empty()) return;
    const TextPos p = d->t.caret().lo();
    hit_at = 0;
    for (size_t i = 0; i < hit.size(); ++i) {
        if (!(TextPos{hit[i].l, hit[i].c} < p)) {
            hit_at = static_cast<int>(i);
            break;
        }
    }
    const TextMatch& m = hit[static_cast<size_t>(hit_at)];
    d->t.set_caret({m.l, m.c + m.len}, {m.l, m.c});
    show_caret(true);
}

void App::find_go(int step) {
    find_run();
    Doc* d = doc();
    const int n = static_cast<int>(hit.size());
    if (!d || !n) return;
    // From where the caret is, when it was moved away from the match shown last.
    const TextMatch& was = hit[static_cast<size_t>(hit_at)];
    const TextCaret c = d->t.caret();
    if (c.lo() == TextPos{was.l, was.c}) {
        hit_at = (hit_at + step + n) % n;
    } else {
        int i = 0;
        while (i < n && TextPos{hit[static_cast<size_t>(i)].l, hit[static_cast<size_t>(i)].c} < (step > 0 ? c.hi() : c.lo())) ++i;
        hit_at = step > 0 ? i % n : (i + n - 1) % n;
    }
    const TextMatch& m = hit[static_cast<size_t>(hit_at)];
    d->t.set_caret({m.l, m.c + m.len}, {m.l, m.c});
    show_caret(true);
}

void App::replace_one() {
    find_run();
    Doc* d = doc();
    if (!d || hit.empty()) return;
    const TextMatch m = hit[static_cast<size_t>(hit_at)];
    if (!(d->t.caret().lo() == TextPos{m.l, m.c})) {   // first show it, then replace it
        d->t.set_caret({m.l, m.c + m.len}, {m.l, m.c});
        show_caret(true);
        return;
    }
    TextEdit e;
    e.a = {m.l, m.c};
    e.b = {m.l, m.c + m.len};
    e.text = fr.lines[0];
    if (d->t.edit({e})) edited(true);
    d->t.set_caret({m.l, m.c + static_cast<int>(e.text.size())});
    find_near();
}

void App::replace_all() {
    find_run();
    Doc* d = doc();
    if (!d || hit.empty()) return;
    std::vector<TextEdit> es;
    es.reserve(hit.size());
    for (const TextMatch& m : hit) {
        TextEdit e;
        e.a = {m.l, m.c};
        e.b = {m.l, m.c + m.len};
        e.text = fr.lines[0];
        es.push_back(std::move(e));
    }
    const size_t n = es.size();
    edited(d->t.edit(std::move(es), true));
    say = grouped(n) + L" replaced";
}

// A line number, or the name of a function: the first line that has it with a bracket after it.
void App::goto_line() {
    Doc* d = doc();
    if (!d) return;
    const std::wstring v = fg.lines[0];
    int l = -1;
    if (!v.empty() && v.find_first_not_of(L"0123456789") == std::wstring::npos) l = static_cast<int>(std::min<long long>(INT_MAX, _wtoi64(v.c_str()))) - 1;
    else if (!v.empty()) {
        for (size_t i = 0; i < d->t.lines.size() && l < 0; ++i) {
            if (d->t.lines[i].find(v + L"(") != std::wstring::npos) l = static_cast<int>(i);
        }
    }
    if (l < 0 || l >= static_cast<int>(d->t.lines.size())) {
        say = L"No such line or function";
        redraw();
        return;
    }
    d->t.set_caret({l, 0});
    find = 0;
    focus = FO_TEXT;
    say.clear();
    show_caret(true);
}
