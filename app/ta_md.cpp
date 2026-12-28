// ta_md.cpp - Markdown to read: headings, paragraphs, lists, quotations, code, tables, lines; bold, italic, code and links in
// them. Light on purpose: ELFiles has the full view.
#include "ta.h"
#include <algorithm>
#include <cmath>

namespace {

struct Piece { std::wstring s, link; int font; uint32_t kind; };

std::wstring trim(const std::wstring& s) {
    const size_t a = s.find_first_not_of(L" \t"), b = s.find_last_not_of(L" \t");
    return a == std::wstring::npos ? L"" : s.substr(a, b - a + 1);
}

void inline_parts(const std::wstring& s, int font, std::vector<Piece>& out) {
    std::wstring run;
    int f = font;
    auto flush = [&] {
        if (!run.empty()) out.push_back({run, L"", f, 0});
        run.clear();
    };
    bool bold = false, it = false;
    auto pick = [&] { f = font != F_MD ? font : bold ? F_MD_B : it ? F_MD_I : F_MD; };
    for (size_t i = 0; i < s.size(); ++i) {
        const wchar_t c = s[i];
        if (c == L'\\' && i + 1 < s.size() && iswpunct(s[i + 1])) {
            run += s[++i];
            continue;
        }
        if (c == L'`') {
            const size_t e = s.find(L'`', i + 1);
            if (e != std::wstring::npos && e > i + 1) {
                flush();
                out.push_back({s.substr(i + 1, e - i - 1), L"", F_MD_CODE, 3});
                i = e;
                continue;
            }
        }
        const size_t img = c == L'!' && i + 1 < s.size() && s[i + 1] == L'[' ? 1u : 0u;
        if (c == L'[' || img) {
            const size_t m = s.find(L"](", i), e = m == std::wstring::npos ? m : s.find(L')', m);
            if (e != std::wstring::npos) {
                flush();
                std::wstring url = s.substr(m + 2, e - m - 2);
                url = url.substr(0, url.find(L' '));
                const std::wstring name = s.substr(i + 1 + img, m - i - 1 - img);
                out.push_back({name.empty() ? url : name, url, f, img ? 1u : 2u});
                i = e;
                continue;
            }
        }
        if (c == L'<' && (s.compare(i, 8, L"<http://") == 0 || s.compare(i, 9, L"<https://") == 0)) {
            const size_t e = s.find(L'>', i);
            if (e != std::wstring::npos) {
                flush();
                out.push_back({s.substr(i + 1, e - i - 1), s.substr(i + 1, e - i - 1), f, 2});
                i = e;
                continue;
            }
        }
        if ((c == L'*' || c == L'_')) {
            const bool two = i + 1 < s.size() && s[i + 1] == c;
            const bool in_word = c == L'_' && i > 0 && iswalnum(s[i - 1]) && i + 1 < s.size() && iswalnum(s[i + 1]);
            bool& on = two ? bold : it;
            const bool can = on || (s.find(two ? std::wstring(2, c) : std::wstring(1, c), i + (two ? 2 : 1)) != std::wstring::npos && i + (two ? 2 : 1) < s.size() && s[i + (two ? 2 : 1)] != L' ');
            if (!in_word && can) {
                flush();
                on = !on;
                pick();
                i += two ? 1 : 0;
                continue;
            }
        }
        run += c;
    }
    flush();
}

}  // namespace

void App::lay_md(Doc& d, float w) {
    if (md_doc == &d && md_ver == d.ver && std::fabs(md_w - w) < 0.5f) return;
    md_doc = &d;
    md_ver = d.ver;
    md_w = w;
    md_runs.clear();
    md_boxes.clear();
    const float z = static_cast<float>(set.zoom) / 100.0f, line_h = std::round(23 * z);
    float y = 10;
    // Words from x0 on, broken at x0 + room. Returns the height.
    auto flow = [&](const std::vector<Piece>& ps, float x0, float room, float lh0) {
        float x = 0, top = y;
        for (const Piece& p : ps) {
            if (p.kind == 3 && x > 0) x += 3;   // room for the ground of code
            size_t i = 0;
            while (i < p.s.size()) {
                size_t e = p.s.find(L' ', i);
                e = e == std::wstring::npos ? p.s.size() : e + 1;
                std::wstring word_ = p.s.substr(i, e - i);
                float ww = tw(p.font, word_);
                if (x > 0 && x + tw(p.font, trim(word_)) > room) {
                    x = 0;
                    y += lh0;
                }
                while (ww > room && word_.size() > 1) {   // longer than the page
                    size_t n = word_.size();
                    while (n > 1 && tw(p.font, word_.substr(0, n)) > room) n = n * 9 / 10 > 0 && n * 9 / 10 < n ? n * 9 / 10 : n - 1;
                    md_runs.push_back({x0, y, lh0, p.font, p.kind, word_.substr(0, n), p.link, tw(p.font, word_.substr(0, n))});
                    word_.erase(0, n);
                    y += lh0;
                    ww = tw(p.font, word_);
                }
                MdRun* last = md_runs.empty() ? nullptr : &md_runs.back();
                if (last && last->y == y && last->font == p.font && last->kind == p.kind && last->link == p.link && x > 0 && std::fabs(last->x + last->w - x0 - x) < 0.6f) {
                    last->s += word_;
                    last->w = tw(p.font, last->s);
                    x = last->x + last->w - x0;
                } else {
                    md_runs.push_back({x0 + x, y, lh0, p.font, p.kind, word_, p.link, ww});
                    x += ww;
                }
                i = e;
            }
            if (p.kind == 3) x += 4;
        }
        y += lh0;
        return y - top;
    };
    const std::vector<std::wstring>& L = d.t.lines;
    for (size_t i = 0; i < L.size() && md_runs.size() < 200000;) {
        const std::wstring raw = L[i], s = trim(raw);
        const float in = static_cast<float>(std::min<size_t>(12, raw.find_first_not_of(L' ') == std::wstring::npos ? 0 : raw.find_first_not_of(L' '))) * 7 * z;
        std::vector<Piece> ps;
        if (s.empty()) {
            ++i;
            continue;
        }
        if (s.compare(0, 3, L"```") == 0 || s.compare(0, 3, L"~~~") == 0) {
            const std::wstring mark = s.substr(0, 3);
            const float top = y;
            const size_t box = md_boxes.size();
            md_boxes.push_back({0, top, w, 0, 0});
            y += 8;
            for (++i; i < L.size() && trim(L[i]).compare(0, 3, mark) != 0; ++i) {
                std::wstring c;
                for (wchar_t q : L[i]) q == L'\t' ? c.append(4, L' ') : c.append(1, q);
                if (!c.empty()) md_runs.push_back({12, y, line_h - 3, F_MD_CODE, 0, c, L"", 0});
                y += line_h - 3;
            }
            if (i < L.size()) ++i;
            y += 8;
            md_boxes[box].h = y - top;
            y += 10;
            continue;
        }
        size_t n = 0;
        while (n < s.size() && s[n] == L'#') ++n;
        if (n >= 1 && n <= 6 && n < s.size() && s[n] == L' ') {
            const int font = n == 1 ? F_H1 : n == 2 ? F_H2 : F_H3;
            std::wstring t = trim(s.substr(n));
            while (!t.empty() && t.back() == L'#') t.pop_back();
            inline_parts(t, font, ps);
            y += y > 12 ? 10 : 0;
            flow(ps, 0, w, std::round((n == 1 ? 34 : n == 2 ? 29 : 26) * z));
            y += 6;
            ++i;
            continue;
        }
        if (s.size() >= 3 && (s.find_first_not_of(L"- ") == std::wstring::npos || s.find_first_not_of(L"* ") == std::wstring::npos || s.find_first_not_of(L"_ ") == std::wstring::npos)) {
            md_boxes.push_back({0, y + 6, w, 1, 1});
            y += 16;
            ++i;
            continue;
        }
        if (s[0] == L'>') {
            const float top = y;
            std::wstring all;
            for (; i < L.size() && !trim(L[i]).empty() && trim(L[i])[0] == L'>'; ++i) all += (all.empty() ? L"" : L" ") + trim(trim(L[i]).substr(1));
            inline_parts(all, F_MD, ps);
            for (Piece& p : ps) if (p.kind == 0) p.kind = 1;
            flow(ps, 16, w - 16, line_h);
            md_boxes.push_back({0, top, 3, y - top, 2});
            y += 8;
            continue;
        }
        if (s[0] == L'|' && i + 1 < L.size() && trim(L[i + 1]).find_first_not_of(L"|-: ") == std::wstring::npos) {   // a table
            std::vector<std::vector<std::wstring>> rows;
            for (; i < L.size() && !trim(L[i]).empty() && trim(L[i])[0] == L'|'; ++i) {
                const std::wstring t = trim(L[i]);
                if (rows.size() == 1 && t.find_first_not_of(L"|-: ") == std::wstring::npos) continue;
                std::vector<std::wstring> cells;
                for (size_t a = 1; a < t.size();) {
                    size_t b = t.find(L'|', a);
                    if (b == std::wstring::npos) b = t.size();
                    cells.push_back(trim(t.substr(a, b - a)));
                    a = b + 1;
                }
                rows.push_back(std::move(cells));
            }
            size_t cols = 1;
            for (const auto& q : rows) cols = std::max(cols, q.size());
            const float cwid = w / static_cast<float>(cols);
            for (size_t q = 0; q < rows.size(); ++q) {
                const float top = y;
                float low = y;
                for (size_t c = 0; c < rows[q].size(); ++c) {
                    std::vector<Piece> cell;
                    inline_parts(rows[q][c], F_MD, cell);
                    if (q == 0) for (Piece& p : cell) p.font = F_MD_B;
                    y = top + 4;
                    flow(cell, cwid * static_cast<float>(c) + 6, cwid - 12, line_h);
                    low = std::max(low, y);
                }
                y = low + 4;
                md_boxes.push_back({0, y, w, 1, 1});
            }
            y += 12;
            continue;
        }
        auto item = [](const std::wstring& t) -> size_t {   // how long the mark of a list item is
            if (t.size() > 1 && (t[0] == L'-' || t[0] == L'*' || t[0] == L'+') && t[1] == L' ') return 2;
            size_t k = 0;
            while (k < t.size() && iswdigit(t[k])) ++k;
            return k > 0 && k < 10 && k + 1 < t.size() && (t[k] == L'.' || t[k] == L')') && t[k + 1] == L' ' ? k + 2 : 0;
        };
        const size_t mark = item(s);
        std::wstring all = s.substr(mark);
        for (++i; i < L.size(); ++i) {   // the lines of one paragraph go on
            const std::wstring t = trim(L[i]);
            if (t.empty() || t[0] == L'#' || t[0] == L'>' || t[0] == L'|' || t.compare(0, 3, L"```") == 0 || item(t)) break;
            all += L" " + t;
        }
        if (mark) {
            const bool num = mark > 2 || iswdigit(s[0]);
            std::wstring m = num ? s.substr(0, mark - 1) : L"\x2022";
            if (all.compare(0, 4, L"[ ] ") == 0 || all.compare(0, 4, L"[x] ") == 0) {
                m = all[1] == L'x' ? L"\x2611" : L"\x2610";
                all.erase(0, 4);
            }
            md_runs.push_back({in + 8, y, line_h, F_MD, 0, m, L"", 0});
            inline_parts(all, F_MD, ps);
            flow(ps, in + 28 * z, w - in - 28 * z, line_h);
            y += 3;
            if (i >= L.size() || trim(L[i]).empty()) y += 6;
        } else {
            inline_parts(all, F_MD, ps);
            flow(ps, 0, w, line_h);
            y += 9;
        }
    }
    md_h = y + 24;
}

void App::draw_md(Doc& d, float x, float y, float w, float h) {
    const float in = std::max(60.0f, std::min(672.0f, w - 48)), x0 = std::round((x + (w - in) * 0.5f) * scale) / scale;
    lay_md(d, in);
    d.md_top = std::max(0.0f, std::min(d.md_top, md_h - h));
    hits.push_back({x, y, w, h, HIT_PLATE, 0, L"", nullptr, false});
    clip(x, y, w, h);
    const float y0 = y - std::round(d.md_top * scale) / scale;
    for (const MdBox& b : md_boxes) {
        if (y0 + b.y > y + h || y0 + b.y + b.h < y) continue;
        if (b.kind == 0) rr(x0 + b.x, y0 + b.y, b.w, b.h, 8, lk.ctl);
        else if (b.kind == 1) line(x0 + b.x, y0 + b.y, b.w, 1, lk.line);
        else rr(x0 + b.x, y0 + b.y, b.w, b.h, 1.5f, lk.line);
    }
    for (size_t i = 0; i < md_runs.size(); ++i) {
        const MdRun& q = md_runs[i];
        const float ry = y0 + q.y;
        if (ry > y + h || ry + q.h < y) continue;
        uint32_t c = q.kind == 1 ? lk.dim : q.kind == 2 ? app_style::link(lk.dark) : lk.text;
        if (q.kind == 3) rr(x0 + q.x - 3, ry + 2, q.w + 6, q.h - 4, 4, lk.ctl);
        txt(q.font, x0 + q.x, ry, q.h, q.s, c, q.w <= 0 && q.font == F_MD_CODE ? in - 24 : 0);
        if (q.kind == 2) {
            const float a = std::max(ry, y), b = std::min(ry + q.h, y + h);
            if (b > a && spot(x0 + q.x, a, q.w, b - a, HIT_LINK, static_cast<int>(i), q.link, false, IDC_HAND)) line(x0 + q.x, ry + q.h - 4, q.w, 1, c);
        }
    }
    r.clear_clip();
    if (md_h > h) {
        const float track = h - 12, len = app_style::thumb_length(track, h, md_h);
        hits.push_back({x + w - 12, y, 12, h, HIT_THUMB, 0, L"", IDC_ARROW, false});
        rr(x + w - 8, y + 6 + (track - len) * d.md_top / (md_h - h), 4, len, 2, alpha(lk.text, 0x50u));
    }
}
