// ta_panels.cpp - what stands over the page: search, the strip about the file on the disk, the plate with the editing tools,
// menus, questions, the settings under the gear, the list of the keys.
#include "ta.h"
#include <algorithm>
#include <cmath>

// --- fields and the search ---

float App::field(float x, float y, float w, TextDoc& t, int fo, const wchar_t* hint) {
    const bool on = focus == fo;
    rr(x, y, w, 28, 6, lk.field);
    stroke(x, y, w, 28, 6, on ? 2.0f : 1.0f, on ? lk.blue : lk.line);
    hits.push_back({x, y, w, 28, HIT_FIELD, fo, L"", IDC_IBEAM, false});
    const std::wstring& s = t.lines[0];
    const TextCaret c = t.caret();
    auto at = [&](int i) { return tw(F_13, s.substr(0, static_cast<size_t>(i))); };
    clip(x + 4, y, w - 8, 28);
    const float room = w - 16, off = on ? std::max(0.0f, at(c.at.c) - room) : 0.0f, x0 = x + 8 - off;
    if (on && drag != HIT_FIELD) drag_from = x0;
    if (s.empty()) txt(F_13, x0, y, 28, hint, lk.dim);
    if (on && !c.empty()) line(x0 + at(c.lo().c), y + 5, at(c.hi().c) - at(c.lo().c), 18, lk.sel);
    txt(F_13, x0, y, 28, s, lk.text);
    if (on && caret_on) line(x0 + at(c.at.c), y + 6, 1, 16, lk.text);
    r.clear_clip();
    return w;
}

void App::open_find(bool replace) {
    Doc* d = doc();
    if (!d) return;
    d->read = false;
    // What is selected on one line is what is looked for.
    const TextCaret c = d->t.caret();
    if (find != 1 && !c.empty() && c.lo().l == c.hi().l && d->t.more.empty()) {
        fq.set_caret({0, static_cast<int>(fq.lines[0].size())}, {0, 0});
        fq.insert(d->t.selection());
    }
    find = 1;
    rep = replace;
    focus = replace && !fq.lines[0].empty() ? FO_REPL : FO_FIND;
    TextDoc& q = focus == FO_REPL ? fr : fq;
    q.set_caret({0, static_cast<int>(q.lines[0].size())}, {0, 0});
    hit_doc = nullptr;
    find_run();
    const TextPos p = d->t.caret().lo();
    hit_at = 0;
    while (hit_at + 1 < static_cast<int>(hit.size()) && TextPos{hit[static_cast<size_t>(hit_at)].l, hit[static_cast<size_t>(hit_at)].c} < p) ++hit_at;
    redraw();
}

void App::draw_find(float x, float& y, float w) {
    const float pw = std::min(560.0f, w - 20), px = x + (w - pw) * 0.5f, py = y + 8, h = find == 1 && rep ? 72.0f : 38.0f;
    plate(px, py, pw, h, 10);
    hits.push_back({px, py, pw, h, HIT_PLATE, 0, L"", nullptr, false});
    float rx = px + pw - 4;
    const float ry = py + 4;
    auto sq = [&](float at, float yy, float bw, int id, const std::wstring& tip, bool on, const std::wstring& t, wchar_t g) {
        if (on) rr(at, yy, bw, 30, 6, lk.chosen);
        if (on && !lk.dark) stroke(at, yy, bw, 30, 6, 1, lk.line);
        if (spot(at, yy, bw, 30, id, 0, tip)) rr(at, yy, bw, 30, 6, lk.hover);
        if (g) glyph(F_ICON_S, at, yy, bw, 30, g, lk.text);
        else mid(F_12, at, yy, bw, 30, t, lk.text);
    };
    rx -= 30;
    sq(rx, ry, 30, HIT_F_CLOSE, L"Close (Esc)", false, L"", L'\xE8BB');
    if (find == 2) {
        rx -= 38;
        sq(rx, ry, 36, HIT_F_GO, L"", false, L"Go", 0);
        field(px + 5, ry + 1, rx - 2 - px - 5, fg, FO_GOTO, L"Line number or name of a function");
        y = py + h;
        return;
    }
    rx -= 32;
    sq(rx, ry, 30, HIT_F_NEXT, L"Next (F3)", false, L"", L'\xE70D');
    rx -= 32;
    sq(rx, ry, 30, HIT_F_PREV, L"Previous (Shift+F3)", false, L"", L'\xE70E');
    find_run();
    const std::wstring n = fq.lines[0].empty() ? L"" : hit.empty() ? L"None" : std::to_wstring(hit_at + 1) + L" of " + std::to_wstring(hit.size());
    const float nw = std::max(54.0f, tw(F_12, n) + 8);
    rx -= nw;
    mid(F_12, rx, ry, nw, 30, n, lk.dim);
    if (w >= 340) {
        rx -= 32;
        sq(rx, ry, 30, HIT_F_WORD, L"Whole words", word, L"ab", 0);
        rx -= 32;
        sq(rx, ry, 30, HIT_F_CASE, L"Match case", match_case, L"Aa", 0);
    }
    sq(px + 4, ry, 30, HIT_F_REP, L"Replace (Ctrl+H)", false, L"", rep ? L'\xE70D' : L'\xE76C');
    field(px + 36, ry + 1, rx - 2 - px - 36, fq, FO_FIND, L"Find");
    if (rep) {
        const float y2 = ry + 34;
        float bx = px + pw - 4 - 76;
        sq(bx, y2, 76, HIT_F_ALL, L"", false, L"Replace all", 0);
        bx -= 60;
        sq(bx, y2, 58, HIT_F_ONE, L"", false, L"Replace", 0);
        field(px + 36, y2 + 1, bx - 2 - px - 36, fr, FO_REPL, L"Replace with");
    }
    y = py + h;
}

void App::draw_strip(Doc& d, float x, float& y, float w) {
    const float pw = std::min(560.0f, w - 20), px = x + (w - pw) * 0.5f, py = y + 8;
    struct B { const wchar_t* name; int id; };
    static const B changed[] = {{L"Keep mine", 2}, {L"Load it", 1}, {L"Compare", 0}}, grows[] = {{L"Close", 4}, {L"Follow", 3}}, gone[] = {{L"Close", 4}};
    const B* b = d.strip == Doc::CHANGED ? changed : d.strip == Doc::GROWS ? grows : gone;
    const int n = d.strip == Doc::CHANGED ? 3 : d.strip == Doc::GROWS ? 2 : 1;
    const wchar_t* t = d.strip == Doc::CHANGED ? L"Another program changed this file" : d.strip == Doc::GROWS ? L"Another program writes to this file" : L"This file is not in its folder any more";
    float all = 0;
    for (int i = 0; i < n; ++i) all += tw(F_12, b[i].name) + 18;
    const bool two = tw(F_13, t) + 24 + all > pw;   // a narrow window: the buttons under the text
    const float h = two ? 66.0f : 38.0f;
    plate(px, py, pw, h, 10);
    hits.push_back({px, py, pw, h, HIT_PLATE, 0, L"", nullptr, false});
    txt(F_13, px + 12, py + 4, 30, t, lk.text, pw - 20);
    float rx = px + pw - 4;
    for (int i = 0; i < n; ++i) {
        const float bw = tw(F_12, b[i].name) + 16;
        rx -= bw;
        if (spot(rx, py + h - 34, bw, 30, HIT_STRIP, b[i].id)) rr(rx, py + h - 34, bw, 30, 6, lk.hover);
        mid(F_12, rx, py + h - 34, bw, 30, b[i].name, lk.text);
        rx -= 2;
    }
    y = py + h;
}

// The editing tools, over the end of the page; in a narrow window in two rows.
void App::draw_plate(float x, float bottom, float w, float h) {
    Doc* d = doc();
    if (!d || h < 160) return;
    struct T { int cmd; int pic; wchar_t g; const wchar_t* word; const wchar_t* tip; };
    static const T all[] = {{C_COMMENT, P_COMMENT, 0, nullptr, L"Comment (Ctrl+/)"}, {C_INDENT, P_INDENT, 0, nullptr, L"Indent (Tab)"}, {C_OUTDENT, P_OUTDENT, 0, nullptr, L"Outdent (Shift+Tab)"},
                            {-1, 0, 0, nullptr, nullptr}, {C_UP, P_UP, 0, nullptr, L"Move line up (Alt+Up)"}, {C_DOWN, P_DOWN, 0, nullptr, L"Move line down (Alt+Down)"},
                            {-1, 0, 0, nullptr, nullptr}, {C_DUP, 0, L'\xE8C8', nullptr, L"Duplicate line (Ctrl+D)"}, {C_DEL, 0, L'\xE74D', nullptr, L"Delete line (Ctrl+Shift+K)"},
                            {-1, 0, 0, nullptr, nullptr}, {C_SORT, 0, L'\xE8CB', nullptr, L"Sort lines"}, {C_UNIQ, 0, L'\xE71C', nullptr, L"Remove duplicate lines"},
                            {-1, 0, 0, nullptr, nullptr}, {C_TRIM, P_TRIM, 0, nullptr, L"Trim spaces at line ends"}, {C_UPPER, 0, 0, L"AB", L"UPPERCASE"}, {C_LOWER, 0, 0, L"ab", L"lowercase"}};
    const bool two = w < 500, slim = w < 340, comments = syn_comment_for_path(d->name).any();
    const float bw = slim ? 29.0f : 32.0f, sep = slim ? 5.0f : 11.0f;
    const int split = two ? 6 : 16;
    auto width = [&](int a, int b) {
        float s = 0;
        for (int i = a; i < b; ++i) s += all[i].cmd < 0 ? sep : bw + 2;
        return s - 2;
    };
    const float in = two ? std::max(width(0, 6), width(7, 16)) : width(0, 16), pw = in + 8, ph = two ? 70.0f : 38.0f;
    const float px = std::round((x + (w - pw) * 0.5f) * scale) / scale, py = bottom - 10 - ph;
    plate(px, py, pw, ph, 10);
    hits.push_back({px, py, pw, ph, HIT_PLATE, 0, L"", nullptr, false});
    for (int row = 0; row < (two ? 2 : 1); ++row) {
        const int a = row ? 7 : 0, b = row ? 16 : split;
        float bx = px + 4 + (in - width(a, b)) * 0.5f;
        const float by = py + 4 + static_cast<float>(row) * 32;
        for (int i = a; i < b; ++i) {
            const T& t = all[i];
            if (t.cmd < 0) {
                line(bx + sep * 0.5f - 1.5f, by + 5, 1, 20, lk.line);
                bx += sep;
                continue;
            }
            const bool off = t.cmd == C_COMMENT && !comments;
            const uint32_t c = off ? alpha(lk.text, 0x50u) : lk.text;
            if (spot(bx, by, bw, 30, HIT_CMD, t.cmd, off ? L"No comments in this kind of file" : t.tip, off)) rr(bx, by, bw, 30, 6, lk.hover);
            if (t.word) mid(F_12, bx, by, bw, 30, t.word, c);
            else if (t.g) glyph(F_ICON, bx, by, bw, 30, t.g, c);
            else pic(t.pic, bx, by, bw, 30, c);
            bx += bw + 2;
        }
    }
}

// --- menus ---

void App::open_menu(int id, int arg, std::vector<MenuItem> items, float x, float y, bool right, float up) {
    menu = std::move(items);
    menu_id = id;
    menu_arg = arg;
    menu_x = x;
    menu_y = y;
    menu_right = right;
    menu_top = up;
    menu_scroll = 0;
    menu_at = -1;
    for (size_t i = 0; i < menu.size(); ++i) {
        if (menu[i].on && menu.size() > 14) menu_scroll = 26.0f * static_cast<float>(i) - 120;
    }
    redraw();
}

void App::draw_menu() {
    hits.push_back({0, 0, W(), H(), HIT_OUT_MENU, 0, L"", nullptr, false});
    float w = 120, h = 12;
    for (const MenuItem& m : menu) {
        h += m.name.empty() ? 11.0f : m.run ? 26.0f : 22.0f;
        w = std::max(w, 36 + tw(F_13, m.name) + 22 + (m.key.empty() ? 0.0f : tw(F_12, m.key) + 24));
    }
    w = std::min(w, W() - 12);
    const float all = h;
    h = std::min(h, H() - 60);
    float x = menu_right ? menu_x - w : menu_x, y = menu_top > 0 ? menu_y - h : menu_y;
    x = std::max(6.0f, std::min(x, W() - w - 6));
    y = std::max(6.0f, std::min(y, H() - h - 6));
    menu_scroll = std::max(0.0f, std::min(menu_scroll, all - h));
    plate(x, y, w, h, 10);
    hits.push_back({x, y, w, h, HIT_PLATE, 0, L"", nullptr, false});
    clip(x, y + 4, w, h - 8);
    float at = y + 6 - menu_scroll;
    for (size_t i = 0; i < menu.size(); ++i) {
        const MenuItem& m = menu[i];
        if (m.name.empty()) {
            line(x + 10, at + 5, w - 20, 1, lk.line);
            at += 11;
            continue;
        }
        if (!m.run) {
            txt(F_12, x + 16, at, 22, m.name, lk.dim, w - 20);
            at += 22;
            continue;
        }
        const float a = std::max(at, y + 4), b = std::min(at + 26, y + h - 4);
        if (b > a) {
            const bool over = spot(x + 6, a, w - 12, b - a, HIT_MENU, static_cast<int>(i), L"", m.off) || menu_at == static_cast<int>(i);
            if (over && !m.off) rr(x + 6, at, w - 12, 26, 6, lk.hover);
            const uint32_t c = m.off ? alpha(lk.text, 0x50u) : lk.text;
            if (m.on) glyph(F_ICON_S, x + 14, at, 16, 26, L'\xE73E', c);
            const float kw = m.key.empty() ? 0.0f : tw(F_12, m.key);
            txt(F_13, x + 38, at, 26, m.name, c, w - 56 - kw);
            if (kw > 0) txt(F_12, x + w - 16 - kw, at, 26, m.key, m.off ? c : lk.dim);
        }
        at += 26;
    }
    r.clear_clip();
}

void App::file_menu(float x, float y) {
    Doc* d = doc();
    if (!d) return;
    const bool file = !d->is_new() && !d->diff;
    open_menu(HIT_NAME, 0, {{L"Save", L"Ctrl+S", [this] { if (Doc* q = doc()) save(*q); }, false, !d->dirty()},
                            {L"Save as\x2026", L"Ctrl+Shift+S", [this] { if (Doc* q = doc()) save_as(*q); }},
                            {L"Save all", L"", [this] { save_all(); }},
                            {L"Show in folder", L"", [this] { if (Doc* q = doc()) show_in_folder(*q); }, false, !file},
                            {},
                            {L"Undo all changes", L"", [this] {
                                 Doc* q = doc();
                                 if (!q) return;
                                 while (q->t.dirty && q->t.undo_steps() && q->t.undo()) {}
                                 edited(true);
                             }, false, !d->dirty() || d->t.undo_steps() == 0},
                            {},
                            {L"Close", L"Ctrl+W", [this] { close(cur); }},
                            {L"Close others", L"", [this] { close_others(); }, false, docs.size() < 2}}, x, y);
}

// --- questions: picture, title, text, buttons one under another, the main one on top, Cancel last ---

void App::question(Ask a) {
    close_menu();
    settings = keys = false;
    ask = std::make_unique<Ask>(std::move(a));
    redraw();
}

void App::ask_press(int i) {
    if (!ask || i < 0 || i >= static_cast<int>(ask->btn.size())) return;
    const std::function<void()> f0 = ask->btn[static_cast<size_t>(i)].second;
    ask.reset();
    if (f0) f0();
    redraw();
}

void App::ask_open() { question({L"Open a file", L"", L"", {{L"Choose a file\x2026", [this] { choose_open(); }}, {L"Cancel", nullptr}}}); }

void App::ask_save() {
    Doc* d = doc();
    if (!d) return;
    const size_t dot = d->name.rfind(L'.');
    std::wstring ext = dot == std::wstring::npos || d->name.size() - dot > 6 ? L"TXT" : d->name.substr(dot + 1);
    for (wchar_t& c : ext) c = static_cast<wchar_t>(towupper(c));
    auto as = [this] { if (Doc* q = doc()) save_as(*q); };
    if (d->dirty()) {
        question({L"Save changes?", L"\"" + d->name + L"\" was changed.", ext, {{L"Save", [this] { if (Doc* q = doc()) save(*q); }}, {L"Save as\x2026", as}, {L"Cancel", nullptr}}});
    } else {
        question({L"Already saved", L"\"" + d->name + L"\" has no new changes.", ext, {{L"Save as\x2026", as}, {L"Cancel", nullptr}}});
    }
}

void App::draw_ask() {
    line(0, 0, W(), H(), lk.dark ? 0x61000000u : 0x38000000u);
    hits.push_back({0, 0, W(), H(), HIT_BLOCK, 0, L"", nullptr, false});
    const float w = std::min(260.0f, W() - 32), in = w - 32;
    std::vector<std::wstring> rows;   // the text in lines
    std::wstring left = ask->text;
    while (!left.empty() && rows.size() < 6) {
        size_t n = left.size();
        while (n > 1 && tw(F_12, left.substr(0, n)) > in) {
            const size_t sp = left.rfind(L' ', n - 1);
            n = sp != std::wstring::npos && sp > 0 && tw(F_12, left.substr(0, sp)) > 0 && sp < n ? sp : n - 1;
            if (left.find(L' ') >= n) {
                n = left.size();
                while (n > 1 && tw(F_12, left.substr(0, n)) > in) --n;
                break;
            }
        }
        rows.push_back(left.substr(0, n));
        left.erase(0, n);
        while (!left.empty() && left[0] == L' ') left.erase(0, 1);
    }
    const float nb = static_cast<float>(ask->btn.size()), h = 20 + 64 + 10 + 20 + 5 + 16.0f * static_cast<float>(rows.size()) + 16 + 28 * nb + 8 * (nb - 1) + 16;
    const float x = (W() - w) * 0.5f, y = (H() - h) * 0.5f;
    plate(x, y, w, h, 14, true);
    const float px = x + (w - 64) * 0.5f, py = y + 20;
    if (ask->ext.empty()) {   // a folder
        rr(px + 6, py + 10, 26, 16, 4, 0xFFD99A1Cu);
        rr(px + 6, py + 16, 52, 30, 4, 0xFFD99A1Cu);
        rr(px + 6, py + 22, 52, 32, 4, 0xFFFCC948u);
    } else {
        rr(px + 9.5f, py + 3.5f, 43, 57, 4.5f, 0x33000000u);
        rr(px + 10, py + 4, 42, 56, 4, 0xFFF4F5F7u);
        rr(px + 18, py + 17, 26, 2.5f, 1.2f, 0xFFAAB1BCu);
        rr(px + 18, py + 24, 26, 2.5f, 1.2f, 0xFFAAB1BCu);
        rr(px + 18, py + 31, 20, 2.5f, 1.2f, 0xFFAAB1BCu);
        line(px + 10, py + 39, 42, 14, 0xFF0078D4u);
        mid(F_12, px + 10, py + 39, 42, 14, ask->ext, 0xFFFFFFFFu);
    }
    float at = py + 74;
    mid(F_BOLD, x + 16, at, in, 20, ask->title, lk.text);
    at += 25;
    for (const std::wstring& s : rows) {
        mid(F_12, x + 16, at, in, 16, s, lk.text);
        at += 16;
    }
    at += 16;
    for (size_t i = 0; i < ask->btn.size(); ++i, at += 36) {
        rr(x + 16, at, in, 28, 6, i == 0 ? 0xFF0078D4u : lk.ctl);
        if (spot(x + 16, at, in, 28, HIT_ASK, static_cast<int>(i))) rr(x + 16, at, in, 28, 6, i == 0 ? 0x1AFFFFFFu : lk.hover);
        if (static_cast<int>(i) == ask->at) stroke(x + 13.5f, at - 2.5f, in + 5, 33, 8, 1.5f, lk.blue);
        mid(F_UI, x + 16, at, in, 28, ask->btn[i].first, i == 0 ? 0xFFFFFFFFu : lk.text);
    }
}

// --- settings: a drop-down under the gear; the text behind shows every change at once ---

void App::draw_settings() {
    hits.push_back({0, 0, W(), H(), HIT_OUT_SET, 0, L"", nullptr, false});
    const float w = std::min(276.0f, W() - 6), cap = W() < 500 ? 36.0f : 46.0f, gear = W() - 3 * cap - 6;
    const float x = std::max(3.0f, std::min(gear - w + 60, W() - w - 6)), y = 46, all = lk.see ? 572.0f : 482.0f, h = std::min(all, H() - y - 6);
    set_top = std::max(0.0f, std::min(set_top, all - h));
    plate(x, y, w, h, 12, true);
    if (!lk.dark) rr(x, y, w, h, 12, 0xFFF1F1F4u);
    hits.push_back({x, y, w, h, HIT_PLATE, 0, L"", nullptr, false});
    clip(x, y + 1, w, h - 2);
    float at = y + 8 - set_top;
    const float cx = x + 8, cwid = w - 16, l = cx + 10, rt = cx + cwid - 10;
    bool first = true;
    auto card = [&](int rows) {
        if (!lk.dark) rr(cx - 1, at - 1, cwid + 2, 30.0f * static_cast<float>(rows) + 2, 11, 0x0D000000u);
        rr(cx, at, cwid, 30.0f * static_cast<float>(rows), 10, lk.card);
        first = true;
    };
    auto row = [&](const wchar_t* name) {
        if (!first) line(l, at, rt - l, 1, lk.card_line);
        first = false;
        txt(F_13, l, at, 30, name, lk.text);
        at += 30;
        return at - 30;
    };
    auto place = [&](float px, float py, float pw, float ph, int id, int arg) {   // only what is not scrolled away
        const float a = std::max(py, y), b = std::min(py + ph, y + h);
        return b > a && spot(px, a, pw, b - a, id, arg);
    };
    auto set_id = [](int id, int arg) { return (id << 8) | arg; };
    auto toggle = [&](float yy, int id, bool on) {
        const float tx = rt - 36, ty = yy + 5;
        rr(tx, ty, 36, 20, 10, on ? lk.blue : alpha(lk.text, lk.dark ? 0x3Cu : 0x2Au));
        rr(on ? tx + 19 : tx + 3, ty + 3, 14, 14, 7, 0xFFFFFFFFu);
        place(l, yy, rt - l, 30, HIT_SET, set_id(id, 0));
    };
    auto drop = [&](float yy, float right, int id, const std::wstring& v) {
        const float bw = tw(F_12, v) + 32, bx = right - bw;
        rr(bx, yy + 3, bw, 24, 7, lk.ctl);
        if (place(bx, yy + 3, bw, 24, HIT_SET, set_id(id, 0))) rr(bx, yy + 3, bw, 24, 7, lk.hover);
        txt(F_12, bx + 8, yy + 3, 24, v, lk.text);
        glyph(F_ICON_S, right - 21, yy + 3, 16, 24, L'\xE70D', lk.text);
        return bx;
    };
    auto push = [&](float yy, int id, const wchar_t* v) {
        const float bw = tw(F_12, v) + 16, bx = rt - bw;
        rr(bx, yy + 3, bw, 24, 7, lk.ctl);
        if (place(bx, yy + 3, bw, 24, HIT_SET, set_id(id, 0))) rr(bx, yy + 3, bw, 24, 7, lk.hover);
        mid(F_12, bx, yy + 3, bw, 24, v, lk.text);
    };
    auto parts = [&](float yy, float right, int id, std::vector<const wchar_t*> v, int on, float full) {
        float sum = 0;
        std::vector<float> ws;
        for (const wchar_t* s : v) {
            ws.push_back(tw(F_12, s) + (full > 0 ? 8.0f : 14.0f));
            sum += ws.back();
        }
        const float add = full > 0 ? (full - 4 - sum) / static_cast<float>(v.size()) : 0.0f;
        const float bw = full > 0 ? full : sum + 4;
        float bx = right - bw;
        const float left = bx;
        rr(bx, yy + 3, bw, 24, 7, lk.ctl);
        bx += 2;
        for (size_t i = 0; i < v.size(); ++i) {
            const float one = ws[i] + add;
            if (static_cast<int>(i) == on) {
                if (!lk.dark) rr(bx - 1, yy + 4, one + 2, 22, 6, 0x1C000000u);
                rr(bx, yy + 5, one, 20, 5, lk.chosen);
            }
            if (place(bx, yy + 5, one, 20, HIT_SET, set_id(id, static_cast<int>(i)))) rr(bx, yy + 5, one, 20, 5, lk.hover);
            mid(F_12, bx, yy + 5, one, 20, v[i], lk.text);
            bx += one;
        }
        return left;
    };

    auto cut = [&](std::wstring s) {   // long names of fonts
        if (tw(F_12, s) <= 118) return s;
        while (!s.empty() && tw(F_12, s + L"\x2026") > 118) s.pop_back();
        return s + L"\x2026";
    };
    card(lk.see ? 5 : 2);
    parts(row(L""), rt, SET_THEME, {L"System", L"Light", L"Dark", L"Transparent"}, set.theme, rt - l);
    if (lk.see) {
        const wchar_t* names[3] = {L"Window", L"Blur", L"Noise"};
        const int v[3] = {set.clr, set.blr, set.noi};
        for (int i = 0; i < 3; ++i) {
            const float yy = row(names[i]), sx = l + 62, sw = rt - 48 - sx, kx = sx + 8 + (sw - 16) * static_cast<float>(v[i]) / 100.0f;
            slide_x = sx + 8;
            slide_w = sw - 16;
            rr(sx, yy + 13, sw, 4, 2, 0x2BFFFFFFu);
            rr(sx, yy + 13, kx - sx, 4, 2, lk.blue);
            rr(kx - 8.5f, yy + 7.5f, 17, 17, 8.5f, 0x30000000u);
            rr(kx - 8, yy + 7, 16, 16, 8, 0xFFFFFFFFu);
            const std::wstring p = std::to_wstring(v[i]) + L" %";
            txt(F_12, rt - tw(F_12, p), yy, 30, p, 0xFFD0D0D6u);
            place(sx - 4, yy + 3, sw + 8, 24, HIT_SLIDER, i);
        }
    }
    drop(row(L"Color scheme"), rt, SET_SCHEME, set.scheme);
    at += 8;
    card(8);
    drop(row(L"Font"), rt, SET_FONT, cut(set.font));
    drop(row(L"Console font"), rt, SET_CON_FONT, set.con_font.empty() ? L"Auto" : cut(set.con_font));
    {
        const float yy = row(L"Text size"), bx = rt - 92;
        rr(bx, yy + 3, 92, 24, 8, lk.ctl);
        for (int i = 0; i < 2; ++i) {
            const float b0 = i ? rt - 25 : bx + 1;
            if (place(b0, yy + 3, 24, 24, HIT_SET, set_id(i ? SET_LARGER : SET_SMALLER, 0))) rr(b0, yy + 3, 24, 24, 6, lk.hover);
            mid(F_UI, b0, yy + 3, 24, 24, i ? L"+" : L"\x2212", lk.text);
        }
        mid(F_12, bx + 25, yy + 3, 42, 24, std::to_wstring(set.zoom) + L"%", lk.text);
    }
    {
        const float yy = row(L"Indent");
        const float left = parts(yy, rt, SET_IND, {L"2", L"4", L"8"}, set.ind == 2 ? 0 : set.ind == 8 ? 2 : 1, 0);
        parts(yy, left - 6, SET_IND_KIND, {L"Spaces", L"Tab"}, set.tabs_ind ? 1 : 0, 0);
    }
    toggle(row(L"Wrap long lines"), SET_WRAP, set.wrap);
    toggle(row(L"Line numbers"), SET_NUM, set.num);
    toggle(row(L"Highlight current line"), SET_CURL, set.curl);
    toggle(row(L"Show spaces and tabs"), SET_WS, set.ws);
    at += 8;
    card(5);
    toggle(row(L"Open files in one window"), SET_ONE, set.one);
    toggle(row(L"Restore last session"), SET_REST, set.rest);
    {
        const float yy = row(L"New files");
        const float left = parts(yy, rt, SET_NL, {L"CRLF", L"LF"}, set.nl == NL_LF ? 1 : 0, 0);
        std::wstring e = text_file::enc_name(set.enc);
        if (e.compare(0, 8, L"Windows-") == 0) e = L"Win-" + e.substr(8);
        if (const size_t p = e.find(L" with"); p != std::wstring::npos) e.erase(p, 5);
        drop(yy, left - 6, SET_ENC, e);
    }
    push(row(L"Default text editor"), SET_ASSOC, L"Set\x2026");
    push(row(L"Keyboard shortcuts"), SET_KEYS, L"Show");
    r.clear_clip();
}

void App::set_click(int id, int arg, const Hit& h) {
    Doc* d = doc();
    auto pick = [&](std::vector<MenuItem> m) { open_menu(HIT_SET, h.arg, std::move(m), h.x + h.w, h.y + h.h + 5, true); };
    switch (id) {
    case SET_THEME: set.theme = arg; apply_theme(); break;
    case SET_SCHEME: {
        std::vector<MenuItem> m;
        for (const wchar_t* s : kSchemes) m.push_back({s, L"", [this, s] { set.scheme = s; apply_theme(); save_settings(); }, set.scheme == s});
        pick(std::move(m));
        return;
    }
    case SET_FONT: {
        std::vector<MenuItem> m;
        for (const std::wstring& s : mono) m.push_back({s, L"", [this, s] { set.font = s; make_fonts(); save_settings(); }, set.font == s});
        pick(std::move(m));
        return;
    }
    case SET_CON_FONT: {
        std::vector<MenuItem> m{{L"Auto", L"", [this] { set.con_font.clear(); make_fonts(); save_settings(); }, set.con_font.empty()}};
        for (const std::wstring& s : mono) m.push_back({s, L"", [this, s] { set.con_font = s; make_fonts(); save_settings(); }, set.con_font == s});
        pick(std::move(m));
        return;
    }
    case SET_ENC: {
        std::vector<MenuItem> m;
        for (int e : text_file::offered()) m.push_back({text_file::enc_name(e), L"", [this, e] { set.enc = e; save_settings(); }, text_file::same_enc(set.enc, e)});
        pick(std::move(m));
        return;
    }
    case SET_SMALLER: zoom(-1); break;
    case SET_LARGER: zoom(1); break;
    case SET_IND_KIND: set.tabs_ind = arg == 1; break;
    case SET_IND: set.ind = arg == 0 ? 2 : arg == 1 ? 4 : 8; break;
    case SET_WRAP: set.wrap = !set.wrap; if (d) d->rows_cols = -1; break;
    case SET_NUM: set.num = !set.num; break;
    case SET_CURL: set.curl = !set.curl; break;
    case SET_WS: set.ws = !set.ws; break;
    case SET_ONE: set.one = !set.one; break;
    case SET_REST: set.rest = !set.rest; break;
    case SET_NL: set.nl = arg ? NL_LF : NL_CRLF; break;
    case SET_ASSOC: associate(); break;
    case SET_KEYS: settings = false; keys = true; keys_top = 0; break;
    default: break;
    }
    save_settings();
    redraw();
}

// --- the list of the keys ---

void App::draw_keys() {
    struct K { const wchar_t* name; const wchar_t* key; };
    static const std::vector<K> files = {{L"Files", nullptr}, {L"New file", L"Ctrl+N"}, {L"Open", L"Ctrl+O"}, {L"Save", L"Ctrl+S"}, {L"Save as", L"Ctrl+Shift+S"}, {L"Close file", L"Ctrl+W"},
                                         {L"Reopen closed file", L"Ctrl+Shift+T"}, {L"Next / previous file", L"Ctrl+Tab / Ctrl+Shift+Tab"},
                                         {L"View", nullptr}, {L"Larger / smaller text", L"Ctrl++ / Ctrl+\x2212"}, {L"Normal text size", L"Ctrl+0"}, {L"Wrap long lines", L"Alt+Z"},
                                         {L"Tabs at the side", L"Ctrl+B"}, {L"Console", L"Ctrl+`"}, {L"Settings", L"Ctrl+,"}, {L"This list", L"F1"}};
    static const std::vector<K> text = {{L"Search", nullptr}, {L"Find", L"Ctrl+F"}, {L"Replace", L"Ctrl+H"}, {L"Next / previous match", L"F3 / Shift+F3"}, {L"Go to line", L"Ctrl+G"},
                                        {L"Text", nullptr}, {L"Undo / redo", L"Ctrl+Z / Ctrl+Y"}, {L"Cut / copy / paste", L"Ctrl+X / C / V"}, {L"Select all", L"Ctrl+A"},
                                        {L"Select next same word", L"Ctrl+Shift+D"}, {L"Comment", L"Ctrl+/"}, {L"Indent / outdent", L"Tab / Shift+Tab"}, {L"Move line", L"Alt+Up / Alt+Down"},
                                        {L"Duplicate line", L"Ctrl+D"}, {L"Delete line", L"Ctrl+Shift+K"}};
    hits.push_back({0, 0, W(), H(), HIT_OUT_KEYS, 0, L"", nullptr, false});
    auto width = [&](const std::vector<K>& v) {
        float w = 0;
        for (const K& k : v) w = std::max(w, tw(F_13, k.name) + (k.key ? 18 + tw(F_12, k.key) : 0.0f));
        return w;
    };
    auto height = [](const std::vector<K>& v) {
        float h = 0;
        for (const K& k : v) h += k.key ? 25.0f : 31.0f;
        return h;
    };
    const float w1 = width(files), w2 = width(text);
    const bool two = W() - 12 >= w1 + w2 + 52;
    const float w = two ? w1 + w2 + 52 : std::min(W() - 12, std::max(w1, w2) + 28), all = 20 + (two ? std::max(height(files), height(text)) : height(files) + height(text));
    const float h = std::min(all, H() - 24), x = (W() - w) * 0.5f, y = (H() - h) * 0.5f;
    keys_top = std::max(0.0f, std::min(keys_top, all - h));
    plate(x, y, w, h, 12, true);
    hits.push_back({x, y, w, h, HIT_PLATE, 0, L"", nullptr, false});
    clip(x, y + 4, w, h - 8);
    auto column = [&](const std::vector<K>& v, float cx, float at, float cwid) {
        for (const K& k : v) {
            if (!k.key) {
                txt(F_BOLD, cx, at + 8, 20, k.name, lk.text);
                at += 31;
                continue;
            }
            line(cx, at, cwid, 1, lk.card_line);
            txt(F_13, cx, at, 25, k.name, lk.text);
            txt(F_12, cx + cwid - tw(F_12, k.key), at, 25, k.key, lk.dim);
            at += 25;
        }
        return at;
    };
    const float at = column(files, x + 14, y + 8 - keys_top, two ? w1 : w - 28);
    if (two) column(text, x + 38 + w1, y + 8, w2);
    else column(text, x + 14, at, w - 28);
    r.clear_clip();
    button(x + w - 34, y + 8, 26, 26, 6, HIT_KEYS_X, 0, L"Close (Esc)");
    glyph(F_ICON_S, x + w - 34, y + 8, 26, 26, L'\xE8BB', lk.text);
}
