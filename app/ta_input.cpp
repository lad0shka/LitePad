// ta_input.cpp - the mouse and the keys. The keys go by the virtual key, so they work in a Russian layout too.
#include "ta.h"
#include <windowsx.h>
#include <shellapi.h>
#include <algorithm>
#include <cmath>

LRESULT App::hit_test(int px, int py) {
    const float x = static_cast<float>(px) / scale, y = static_cast<float>(py) / scale;
    if (y >= kHead) return HTCLIENT;
    const float cap = W() < 500 ? 36.0f : 46.0f, from = W() - 3 * cap;
    if (x >= from) return x < from + cap ? HTMINBUTTON : x < from + 2 * cap ? HTMAXBUTTON : HTCLOSE;
    if (ask || !menu.empty() || settings || keys) return HTCLIENT;
    for (const Hit& q : hits) {
        if (q.id != HIT_NAME && x >= q.x && x < q.x + q.w && y >= q.y && y < q.y + q.h) return HTCLIENT;
    }
    return HTCAPTION;
}

LPCWSTR App::cursor() const {
    if (drag == HIT_SIDE_GRIP) return IDC_SIZEWE;
    if (drag == HIT_CON_GRIP) return IDC_SIZENS;
    if (hot >= 0 && hot < static_cast<int>(hits.size()) && hits[static_cast<size_t>(hot)].cursor) return hits[static_cast<size_t>(hot)].cursor;
    return IDC_ARROW;
}

void App::mouse_leave() {
    mx = my = -1;
    tip_on = false;
    KillTimer(hwnd, TM_TIP);
    redraw();
}

void App::slide(int which, float x) {
    const int v = std::max(0, std::min(100, static_cast<int>(std::lround((x - slide_x) / slide_w * 100.0f))));
    int& to = which == 0 ? set.clr : which == 1 ? set.blr : set.noi;
    if (to == v) return;
    to = v;
    if (which == 1) r.set_backdrop(lk.see, 0.8f * static_cast<float>(set.blr) * scale);
    redraw();
}

void App::mouse_move(int px, int py) {
    const float x = static_cast<float>(px) / scale, y = static_cast<float>(py) / scale;
    if (x == mx && y == my) return;
    mx = x;
    my = y;
    Doc* d = doc();
    if (drag) {
        switch (drag) {
        case HIT_TEXT:
        case HIT_GUTTER:
            if (d) {
                TextPos p = pos_at(*d, x, y);
                if (drag == HIT_GUTTER) {
                    const int a = word_a.l, n = static_cast<int>(d->t.lines.size());
                    auto end = [&](int l) { return l + 1 < n ? TextPos{l + 1, 0} : TextPos{l, static_cast<int>(d->t.lines[static_cast<size_t>(l)].size())}; };
                    if (p.l >= a) d->t.set_caret(end(p.l), {a, 0});
                    else d->t.set_caret({p.l, 0}, end(a));
                } else if (drag_word) {
                    const auto w = d->t.word_at(p);
                    if (p < word_a) d->t.set_caret({p.l, w.first}, word_b);
                    else d->t.set_caret(std::max(word_b, TextPos{p.l, w.second}, [](TextPos i, TextPos j) { return i < j; }), word_a);
                } else {
                    d->t.set_caret(p, d->t.caret().from);
                }
                d->want = -1;
            }
            break;
        case HIT_THUMB:
            if (d && !d->read) {
                const float total = static_cast<float>(row_count(*d)) * lh + 68, track = pg.h - 12, len = app_style::thumb_length(track, pg.h, total);
                d->top = std::max(0.0f, (y - pg.y - 6 - drag_from) / std::max(1.0f, track - len)) * (total - pg.h) / lh;
                d->stick = false;
                clamp_scroll(*d);
            } else if (d) {
                const float len = app_style::thumb_length(pg.h - 12, pg.h, md_h);
                d->md_top = std::max(0.0f, std::min(md_h - pg.h, (y - pg.y - 6 - drag_from) / std::max(1.0f, pg.h - 12 - len) * (md_h - pg.h)));
            }
            break;
        case HIT_THUMB_H:
            if (d) {
                const float all = static_cast<float>(d->max_cols + 4), len = app_style::thumb_length(pg.tw, static_cast<float>(pg.cols), all);
                d->left = std::floor((x - pg.tx - drag_from) / std::max(1.0f, pg.tw - len) * (all - static_cast<float>(pg.cols)));
                clamp_scroll(*d);
            }
            break;
        case HIT_MINIMAP:
            if (d) {
                const int l = static_cast<int>((y - pg.y - 6) / std::max(1.0f, std::min(pg.h - 12, static_cast<float>(d->t.lines.size()) * 4)) * static_cast<float>(d->t.lines.size()));
                const int n = static_cast<int>(d->t.lines.size());
                d->top = row_of(*d, {std::max(0, std::min(n - 1, l)), 0}) - pg.h / lh * 0.5;
                d->stick = false;
                clamp_scroll(*d);
            }
            break;
        case HIT_FIELD:
            if (TextDoc* q = the_field()) {
                int c = 0;
                const std::wstring& s = q->lines[0];
                float best = 1e9f;
                for (int i = 0; i <= static_cast<int>(s.size()); ++i) {
                    const float e = std::fabs(tw(F_13, s.substr(0, static_cast<size_t>(i))) - (x - drag_from));
                    if (e < best) { best = e; c = i; }
                }
                q->set_caret(q->clamp({0, c}), q->caret().from);
            }
            break;
        case HIT_SLIDER: slide(down_arg, x); break;
        case HIT_SIDE_GRIP: set.side_w = static_cast<int>(std::max(140.0f, std::min(360.0f, x))); break;
        case HIT_CON_GRIP: set.con_h = static_cast<int>(std::max(110.0f, std::min(H() - kFoot - kHead - 190, H() - kFoot - y))); break;
        case HIT_TAB:
            if (std::fabs(x - drag_from) > 8 || set.side) {
                for (const Hit& q : hits) {
                    if (q.id != HIT_TAB || q.arg == cur || x < q.x || x >= q.x + q.w || y < q.y || y >= q.y + q.h) continue;
                    std::swap(docs[static_cast<size_t>(cur)], docs[static_cast<size_t>(q.arg)]);   // step by step, as the mouse goes
                    cur = q.arg;
                    drag_from = x;
                    break;
                }
            }
            break;
        case HIT_CON_TEXT:
            if (con && shell < static_cast<int>(shells.size())) {
                Shell& s = *shells[static_cast<size_t>(shell)];
                int64_t l = 0;
                int c = 0;
                con_cell(x, y, l, c);
                s.b_line = l;
                s.b_col = c;
                s.sel = s.a_line != l || s.a_col != c;
            }
            break;
        default: break;
        }
        redraw();
        return;
    }
    tip_on = false;
    SetTimer(hwnd, TM_TIP, 550, nullptr);
    if (!menu.empty()) menu_at = -1;
    redraw();
}

void App::mouse_down(int px, int py, bool twice) {
    mx = static_cast<float>(px) / scale;
    my = static_cast<float>(py) / scale;
    tip_on = false;
    KillTimer(hwnd, TM_TIP);
    if (need_frame || hits.empty()) frame();
    int at = -1;
    for (int i = static_cast<int>(hits.size()) - 1; i >= 0 && at < 0; --i) {
        const Hit& q = hits[static_cast<size_t>(i)];
        if (mx >= q.x && mx < q.x + q.w && my >= q.y && my < q.y + q.h) at = i;
    }
    hot = at;
    down_id = 0;
    if (at < 0) return;
    const Hit h = hits[static_cast<size_t>(at)];
    if (h.off) return;
    down_id = h.id;
    down_arg = h.arg;
    SetCapture(hwnd);
    Doc* d = doc();
    const bool shift = GetKeyState(VK_SHIFT) < 0, ctrl = GetKeyState(VK_CONTROL) < 0;
    static ULONGLONG last_two = 0;
    static float last_x = 0, last_y = 0;
    switch (h.id) {
    case HIT_OUT_MENU: {   // a press beside a menu closes it; on its own button it does not open it again
        const int was = menu_id, arg = menu_arg;
        close_menu();
        frame();
        if (hot >= 0 && (hits[static_cast<size_t>(hot)].id != was || hits[static_cast<size_t>(hot)].arg != arg)) {
            ReleaseCapture();
            mouse_down(px, py, false);
        } else {
            down_id = 0;
        }
        return;
    }
    case HIT_OUT_SET:
        settings = false;
        down_id = 0;
        save_settings();
        break;
    case HIT_OUT_KEYS: keys = false; down_id = 0; break;
    case HIT_TEXT:
        if (d) {
            focus = FO_TEXT;
            const TextPos p = pos_at(*d, mx, my);
            const bool three = GetTickCount64() - last_two < GetDoubleClickTime() && std::fabs(mx - last_x) < 4 && std::fabs(my - last_y) < 4;
            drag_word = false;
            d->t.stop_typing();
            d->want = -1;
            if (three && !twice) {
                word_a = {p.l, 0};
                const int n = static_cast<int>(d->t.lines.size());
                d->t.set_caret(p.l + 1 < n ? TextPos{p.l + 1, 0} : TextPos{p.l, static_cast<int>(d->t.lines[static_cast<size_t>(p.l)].size())}, word_a);
                drag = HIT_GUTTER;
            } else if (twice) {
                const auto w = d->t.word_at(p);
                word_a = {p.l, w.first};
                word_b = {p.l, w.second};
                d->t.set_caret(word_b, word_a);
                drag_word = true;
                drag = HIT_TEXT;
                last_two = GetTickCount64();
                last_x = mx;
                last_y = my;
            } else if (ctrl) {
                d->t.add_caret(p);
            } else {
                d->t.set_caret(p, shift ? d->t.caret().from : p);
                drag = HIT_TEXT;
            }
            if (drag) SetTimer(hwnd, TM_DRAG, 40, nullptr);
            caret_on = true;
            SetTimer(hwnd, TM_CARET, std::max(200u, std::min(2000u, GetCaretBlinkTime())), nullptr);
        }
        break;
    case HIT_GUTTER:
        if (d) {
            focus = FO_TEXT;
            const TextPos p = pos_at(*d, pg.tx, my);
            word_a = {p.l, 0};
            drag = HIT_GUTTER;
            const int n = static_cast<int>(d->t.lines.size());
            d->t.set_caret(p.l + 1 < n ? TextPos{p.l + 1, 0} : TextPos{p.l, static_cast<int>(d->t.lines[static_cast<size_t>(p.l)].size())}, word_a);
            SetTimer(hwnd, TM_DRAG, 40, nullptr);
        }
        break;
    case HIT_THUMB:
        if (d) {
            const float total = d->read ? md_h : static_cast<float>(row_count(*d)) * lh + 68, track = pg.h - 12, len = app_style::thumb_length(track, pg.h, total);
            const float part = d->read ? d->md_top / std::max(1.0f, md_h - pg.h) : static_cast<float>(d->top) * lh / std::max(1.0f, total - pg.h);
            const float ty = pg.y + 6 + (track - len) * std::min(1.0f, part);
            drag_from = my >= ty && my < ty + len ? my - ty : len * 0.5f;
            drag = HIT_THUMB;
            const float y = my;
            my = -5;
            mouse_move(px, static_cast<int>(y * scale));
        }
        break;
    case HIT_THUMB_H:
        if (d) {
            const float all = static_cast<float>(d->max_cols + 4), len = app_style::thumb_length(pg.tw, static_cast<float>(pg.cols), all);
            const float x0 = pg.tx + (pg.tw - len) * d->left / std::max(1.0f, all - static_cast<float>(pg.cols));
            drag_from = mx >= x0 && mx < x0 + len ? mx - x0 : len * 0.5f;
            drag = HIT_THUMB_H;
        }
        break;
    case HIT_MINIMAP:
        if (d) {
            d->top = row_of(*d, {std::max(0, std::min(static_cast<int>(d->t.lines.size()) - 1, h.arg + static_cast<int>((my - pg.y - 6) / 4))), 0}) - pg.h / lh * 0.5;
            d->stick = false;
            clamp_scroll(*d);
            drag = HIT_MINIMAP;
        }
        break;
    case HIT_FIELD: {
        focus = h.arg;
        TextDoc* q = the_field();
        drag_from = h.x + 8;
        drag = HIT_FIELD;
        if (q) {
            if (twice) {
                q->set_caret({0, static_cast<int>(q->lines[0].size())}, {0, 0});
                drag = 0;
            } else {
                const float y = my;
                mx = -5;
                q->set_caret({0, 0});
                mouse_move(px, static_cast<int>(y * scale));
                if (!shift) q->set_caret(q->caret().at);
            }
        }
        caret_on = true;
        break;
    }
    case HIT_SLIDER:
        drag = HIT_SLIDER;
        slide(h.arg, mx);
        break;
    case HIT_SIDE_GRIP:
    case HIT_CON_GRIP: drag = h.id; break;
    case HIT_TAB:
        go(h.arg);
        drag = HIT_TAB;
        drag_from = mx;
        break;
    case HIT_CON_TEXT:
        focus = FO_CON;
        if (shell < static_cast<int>(shells.size())) {
            Shell& s = *shells[static_cast<size_t>(shell)];
            con_cell(mx, my, s.a_line, s.a_col);
            s.b_line = s.a_line;
            s.b_col = s.a_col;
            s.sel = false;
            drag = HIT_CON_TEXT;
        }
        break;
    default: break;
    }
    redraw();
}

void App::mouse_up(int px, int py) {
    const int was = drag, id = down_id, arg = down_arg;
    if (GetCapture() == hwnd) ReleaseCapture();
    KillTimer(hwnd, TM_DRAG);
    drag = 0;
    down_id = 0;
    mx = static_cast<float>(px) / scale;
    my = static_cast<float>(py) / scale;
    redraw();
    if (was) {
        if (was == HIT_SLIDER || was == HIT_SIDE_GRIP || was == HIT_CON_GRIP) save_settings();
        return;
    }
    if (!id) return;
    for (int i = static_cast<int>(hits.size()) - 1; i >= 0; --i) {
        const Hit q = hits[static_cast<size_t>(i)];
        if (mx < q.x || mx >= q.x + q.w || my < q.y || my >= q.y + q.h) continue;
        if (q.id == id && q.arg == arg && !q.off) press(q);
        return;
    }
}

void App::press(const Hit& h) {
    Doc* d = doc();
    redraw();
    switch (h.id) {
    case HIT_OPEN: ask_open(); break;
    case HIT_SAVE: ask_save(); break;
    case HIT_UNDO: if (d) edited(d->t.undo()); break;
    case HIT_REDO: if (d) edited(d->t.redo()); break;
    case HIT_MD:
        if (d) {
            d->read = !d->read;
            find = 0;
            focus = FO_TEXT;
        }
        break;
    case HIT_GEAR: settings = true; break;
    case HIT_TAB_X: close(h.arg); break;
    case HIT_NEW: fresh(); break;
    case HIT_TABS_ALL: {
        std::vector<MenuItem> m;
        for (size_t i = 0; i < docs.size(); ++i) {
            m.push_back({docs[i]->name, docs[i]->dirty() ? L"not saved" : file_name(dir_of(*docs[i])), [this, i] { go(static_cast<int>(i)); }, static_cast<int>(i) == cur});
        }
        open_menu(HIT_TABS_ALL, 0, std::move(m), h.x + h.w, h.y + h.h + 5, true);
        break;
    }
    case HIT_SIDE: switch_side(); break;
    case HIT_FIND:
        if (find == 1) {
            find = 0;
            focus = FO_TEXT;
        } else {
            open_find(rep);
        }
        break;
    case HIT_PEN: set.pen = !set.pen; save_settings(); break;
    case HIT_FOLLOW: if (d) d->follow = false; break;
    case HIT_POS:
        find = find == 2 ? 0 : 2;
        focus = find ? FO_GOTO : FO_TEXT;
        fg.set_caret({0, static_cast<int>(fg.lines[0].size())}, {0, 0});
        break;
    case HIT_ENC:
        if (d) {
            std::vector<MenuItem> m{{L"Save in"}};
            for (int e : text_file::offered()) {
                m.push_back({text_file::enc_name(e), L"", [this, e] {
                                 Doc* q = doc();
                                 if (!q || text_file::same_enc(q->enc, e)) return;
                                 q->enc = e;
                                 q->t.format_changed();
                                 q->draft_due = true;
                                 say = L"Used at the next save";
                             }, text_file::same_enc(d->enc, e)});
            }
            open_menu(HIT_ENC, 0, std::move(m), h.x, h.y - 5, false, 1);
        }
        break;
    case HIT_EOL:
        if (d) {
            std::vector<MenuItem> m;
            for (int i = 0; i < 2; ++i) {
                const uint8_t nl = i ? NL_LF : NL_CRLF;
                m.push_back({i ? L"Unix (LF)" : L"Windows (CRLF)", L"", [this, nl] {
                                 Doc* q = doc();
                                 if (!q || (q->t.eol.empty() && q->t.nl == nl)) return;
                                 q->t.set_nl(nl);
                                 q->t.format_changed();
                                 q->draft_due = true;
                                 say = L"Used at the next save";
                             }, d->t.eol.empty() && d->t.nl == nl});
            }
            open_menu(HIT_EOL, 0, std::move(m), h.x, h.y - 5, false, 1);
        }
        break;
    case HIT_CON: con_toggle(false); break;
    case HIT_MINI: set.mini = !set.mini; save_settings(); break;
    case HIT_CMD: command(h.arg); focus = FO_TEXT; break;
    case HIT_F_REP: rep = !rep; if (!rep && focus == FO_REPL) focus = FO_FIND; break;
    case HIT_F_CASE: match_case = !match_case; hit_doc = nullptr; break;
    case HIT_F_WORD: word = !word; hit_doc = nullptr; break;
    case HIT_F_PREV: find_go(-1); break;
    case HIT_F_NEXT: find_go(1); break;
    case HIT_F_CLOSE: find = 0; focus = FO_TEXT; break;
    case HIT_F_ONE: replace_one(); break;
    case HIT_F_ALL: replace_all(); break;
    case HIT_F_GO: goto_line(); break;
    case HIT_STRIP:
        if (!d) break;
        if (h.arg == 0) compare(*d);
        else if (h.arg == 1) reload(*d);
        else if (h.arg == 2) {   // keep mine: what is in the file now is known
            d->stamp = text_file::stamp(d->path);
            d->strip = Doc::NONE;
            d->t.format_changed();
        } else if (h.arg == 3) {
            d->follow = d->stick = true;
            d->strip = Doc::NONE;
            grow(*d);
        } else {
            d->strip = Doc::NONE;
        }
        break;
    case HIT_MENU:
        if (h.arg < static_cast<int>(menu.size()) && menu[static_cast<size_t>(h.arg)].run) {
            const std::function<void()> f0 = menu[static_cast<size_t>(h.arg)].run;
            close_menu();
            f0();
        }
        break;
    case HIT_ASK: ask_press(h.arg); break;
    case HIT_SET: set_click(h.arg >> 8, h.arg & 255, h); break;
    case HIT_KEYS_X: keys = false; break;
    case HIT_RECENT: if (h.arg < static_cast<int>(recent.size())) { const std::wstring p = recent[static_cast<size_t>(h.arg)]; open(p); } break;
    case HIT_EMPTY_OPEN: choose_open(); break;
    case HIT_CON_TAB: shell = h.arg; focus = FO_CON; break;
    case HIT_CON_X: con_close(h.arg); break;
    case HIT_CON_NEW: con_new(); break;
    case HIT_CON_CD: con_cd(); break;
    case HIT_CON_HIDE: con = false; focus = FO_TEXT; break;
    case HIT_LINK: {
        const std::wstring u = h.arg < static_cast<int>(md_runs.size()) ? md_runs[static_cast<size_t>(h.arg)].link : L"";
        if (u.compare(0, 7, L"http://") == 0 || u.compare(0, 8, L"https://") == 0) ShellExecuteW(hwnd, L"open", u.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        break;
    }
    default: break;
    }
    redraw();
}

void App::right_up(int px, int py) {
    mx = static_cast<float>(px) / scale;
    my = static_cast<float>(py) / scale;
    if (ask || keys || settings) return;
    close_menu();
    frame();
    if (hot < 0) return;
    const Hit h = hits[static_cast<size_t>(hot)];
    if (h.id == HIT_OPEN || h.id == HIT_SAVE) press(h);
    else if (h.id == HIT_TAB || h.id == HIT_TAB_X) {
        go(h.arg);
        file_menu(mx, my + 4);
    } else if (h.id == HIT_NAME) file_menu(h.x, h.y + h.h + 5);
    else if (h.id == HIT_CON_TEXT) {   // as in ELFiles: copies the selection, else pastes
        focus = FO_CON;
        con_key(!shells.empty() && shells[static_cast<size_t>(shell)]->sel ? 'C' : 'V', true, true, false);
    } else if (h.id == HIT_TEXT && doc() && !doc()->read) {
        Doc* d = doc();
        const TextPos p = pos_at(*d, mx, my);
        const TextCaret c = d->t.caret();
        if (c.empty() || p < c.lo() || c.hi() < p) d->t.set_caret(p);
        focus = FO_TEXT;
        const bool sel = d->t.has_selection();
        open_menu(HIT_TEXT, 0, {{L"Cut", L"Ctrl+X", [this] { copy(true); }, false, !sel}, {L"Copy", L"Ctrl+C", [this] { copy(false); }, false, !sel},
                                {L"Paste", L"Ctrl+V", [this] { paste(); }}, {}, {L"Select all", L"Ctrl+A", [this] { key('A', true, false, false); }}}, mx, my + 2);
    }
    redraw();
}

void App::middle_up(int px, int py) {
    mx = static_cast<float>(px) / scale;
    my = static_cast<float>(py) / scale;
    frame();
    if (hot >= 0 && (hits[static_cast<size_t>(hot)].id == HIT_TAB || hits[static_cast<size_t>(hot)].id == HIT_TAB_X)) close(hits[static_cast<size_t>(hot)].arg);
    else if (hot >= 0 && hits[static_cast<size_t>(hot)].id == HIT_CON_TAB) con_close(hits[static_cast<size_t>(hot)].arg);
}

void App::zoom(int d) {
    static const int z[] = {80, 90, 100, 110, 125, 150, 175, 200};
    int i = 0;
    while (i < 7 && z[i] < set.zoom) ++i;
    const int to = d == 0 ? 100 : z[std::max(0, std::min(7, i + d))];
    if (to == set.zoom) return;
    double line_top = 0;
    Doc* q = doc();
    if (q && !q->read) line_top = row_line(*q, static_cast<int>(q->top));
    set.zoom = to;
    make_fonts();
    frame();
    if (q && !q->read) {
        q->top = row_of(*q, {static_cast<int>(line_top), 0});
        clamp_scroll(*q);
    }
    save_settings();
    redraw();
}

void App::wheel(float d, int px, int py, bool ctrl, bool side) {
    mx = static_cast<float>(px) / scale;
    my = static_cast<float>(py) / scale;
    if (need_frame) frame();
    redraw();
    if (ask) return;
    if (!menu.empty()) { menu_scroll -= d * 60; return; }
    if (keys) { keys_top -= d * 60; return; }
    if (settings) { set_top -= d * 60; return; }
    if (ctrl) { zoom(d > 0 ? 1 : -1); return; }
    int id = 0;
    for (int i = static_cast<int>(hits.size()) - 1; i >= 0 && !id; --i) {
        const Hit& q = hits[static_cast<size_t>(i)];
        if (mx >= q.x && mx < q.x + q.w && my >= q.y && my < q.y + q.h) id = q.id;
    }
    if (id == HIT_TAB || id == HIT_TAB_X) {
        (set.side ? side_y : tabs_x) -= d * 60;
        return;
    }
    if (id == HIT_CON_TEXT) {
        if (shell < static_cast<int>(shells.size())) {
            Shell& s = *shells[static_cast<size_t>(shell)];
            s.back = std::max(0, std::min(s.vt->history_size(), s.back + static_cast<int>(std::lround(d * 3))));
        }
        return;
    }
    Doc* q = doc();
    if (!q) return;
    UINT lines = 3;
    SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
    if (lines == 0 || lines > 40) lines = 3;
    if (q->read) q->md_top -= d * static_cast<float>(lines) * 24;
    else if (side || GetKeyState(VK_SHIFT) < 0) q->left += (side ? d : -d) * 6;
    else {
        q->top -= d * static_cast<float>(lines);
        clamp_scroll(*q);
        const double foot = set.pen ? (pg.w < 500 ? 96.0 : 62.0) : 24.0;
        q->stick = q->top + 1.5 >= row_count(*q) + (6 + foot - pg.h) / lh;
    }
}

void App::switch_side() {
    set.side = !set.side;
    tabs_show = true;
    save_settings();
    redraw();
}

void App::field_changed() {
    if (focus == FO_FIND) find_near();
    caret_on = true;
    redraw();
}

bool App::key(WPARAM vk, bool ctrl, bool shift, bool alt) {
    if (vk == VK_CONTROL || vk == VK_SHIFT || vk == VK_MENU) return false;
    tip_on = false;
    redraw();
    if (ask) {
        const int n = static_cast<int>(ask->btn.size());
        if (vk == VK_ESCAPE) ask_press(n - 1);
        else if (vk == VK_RETURN || vk == VK_SPACE) ask_press(ask->at);
        else if (vk == VK_UP || vk == VK_LEFT || (vk == VK_TAB && shift)) ask->at = (ask->at + n - 1) % n;
        else if (vk == VK_DOWN || vk == VK_RIGHT || vk == VK_TAB) ask->at = (ask->at + 1) % n;
        else return false;
        return true;
    }
    if (!menu.empty()) {
        const int n = static_cast<int>(menu.size());
        auto live = [&](int i) { return menu[static_cast<size_t>(i)].run && !menu[static_cast<size_t>(i)].off; };
        if (vk == VK_ESCAPE) close_menu();
        else if (vk == VK_DOWN || vk == VK_UP) {
            int i = menu_at;
            for (int k = 0; k < n; ++k) {
                i = vk == VK_DOWN ? (i + 1) % n : (i <= 0 ? n - 1 : i - 1);
                if (live(i)) break;
            }
            menu_at = i;
        } else if (vk == VK_RETURN && menu_at >= 0 && live(menu_at)) {
            const std::function<void()> f0 = menu[static_cast<size_t>(menu_at)].run;
            close_menu();
            f0();
        }
        return true;
    }
    if (keys) {
        if (vk == VK_ESCAPE || vk == VK_F1) keys = false;
        else if (vk == VK_DOWN || vk == VK_UP) keys_top += vk == VK_DOWN ? 30.0f : -30.0f;
        return true;
    }
    Doc* d = doc();
    const int n = static_cast<int>(docs.size());
    if (vk == VK_F1) { keys = true; settings = false; return true; }
    if (settings && vk == VK_ESCAPE) { settings = false; save_settings(); return true; }
    if (alt && !ctrl && vk == 'Z') { set.wrap = !set.wrap; if (d) d->rows_cols = -1; save_settings(); return true; }
    if (vk == VK_F3 && d && !alt && !ctrl) {
        if (find != 1) open_find(rep);
        else find_go(shift ? -1 : 1);
        return true;
    }
    if (ctrl && !alt) {
        if (vk == VK_OEM_3) {
            if (shift) {
                if (!con) con_toggle(false);
                con_cd();
            } else {
                con_toggle(true);
            }
            return true;
        }
        if (!shift && vk == 'B') { switch_side(); return true; }
        if (!shift && vk == VK_OEM_COMMA) { settings = !settings; if (!settings) save_settings(); return true; }
        if (focus == FO_CON && con) {
            if (shift && vk == 'T') { con_new(); return true; }
            return con_key(vk, ctrl, shift, alt);
        }
        if (vk == VK_TAB) { if (n) go((cur + (shift ? n - 1 : 1)) % n); return true; }
        if (!shift && vk == 'N') { fresh(); return true; }
        if (!shift && vk == 'O') { ask_open(); return true; }
        if (!shift && vk == 'W') { if (d) close(cur); return true; }
        if (shift && vk == 'T') { reopen(); return true; }
        if (vk == VK_OEM_PLUS || vk == VK_ADD) { zoom(1); return true; }
        if (vk == VK_OEM_MINUS || vk == VK_SUBTRACT) { zoom(-1); return true; }
        if (vk == '0' || vk == VK_NUMPAD0) { zoom(0); return true; }
        if (!d) return false;
        if (vk == 'S') { if (shift) save_as(*d); else save(*d); return true; }
        if (!shift && vk == 'F') { open_find(rep); return true; }
        if (!shift && vk == 'H') { open_find(true); return true; }
        if (!shift && vk == 'G') {
            d->read = false;
            find = 2;
            focus = FO_GOTO;
            fg.set_caret({0, static_cast<int>(fg.lines[0].size())}, {0, 0});
            return true;
        }
        if (vk == 'C') { copy(false); return true; }
        if (vk == 'X') { copy(true); return true; }
        if (vk == 'V') { paste(); return true; }
    }
    if (TextDoc* q = the_field()) {
        const int len = static_cast<int>(q->lines[0].size());
        const TextCaret c = q->caret();
        TextPos p = c.at;
        if (vk == VK_ESCAPE) { find = 0; focus = FO_TEXT; return true; }
        if (vk == VK_RETURN) {
            if (focus == FO_GOTO) goto_line();
            else if (focus == FO_REPL) replace_one();
            else find_go(shift ? -1 : 1);
            return true;
        }
        if (vk == VK_TAB) { if (rep && find == 1) focus = focus == FO_FIND ? FO_REPL : FO_FIND; return true; }
        if (vk == VK_BACK || vk == VK_DELETE) { q->erase(vk == VK_BACK, ctrl); field_changed(); return true; }
        if (ctrl && (vk == 'Z' || vk == 'Y')) { if (vk == 'Y' || shift) q->redo(); else q->undo(); field_changed(); return true; }
        if (ctrl && vk == 'A') { q->set_caret({0, len}, {0, 0}); return true; }
        if (vk == VK_LEFT) p = !shift && !c.empty() ? c.lo() : ctrl ? q->word_left(p) : q->left(p);
        else if (vk == VK_RIGHT) p = !shift && !c.empty() ? c.hi() : ctrl ? q->word_right(p) : q->right(p);
        else if (vk == VK_HOME) p = {0, 0};
        else if (vk == VK_END) p = {0, len};
        else return false;
        q->set_caret(p, shift ? c.from : p);
        caret_on = true;
        return true;
    }
    if (focus == FO_CON && con) return con_key(vk, ctrl, shift, alt);
    if (!d) return false;
    if (d->read) {
        const float page = pg.h - 60;
        if (vk == VK_ESCAPE && find) { find = 0; return true; }
        d->md_top += vk == VK_DOWN ? 40 : vk == VK_UP ? -40 : vk == VK_NEXT || vk == VK_SPACE ? page : vk == VK_PRIOR ? -page : vk == VK_HOME ? -1e9f : vk == VK_END ? 1e9f : 0.0f;
        return true;
    }
    if (ctrl && !alt) {
        TextDoc& t = d->t;
        if (vk == 'Z') { edited(shift ? t.redo() : t.undo()); return true; }
        if (vk == 'Y' && !shift) { edited(t.redo()); return true; }
        if (vk == 'A' && !shift) {
            t.set_caret({static_cast<int>(t.lines.size()) - 1, static_cast<int>(t.lines.back().size())}, {0, 0});
            return true;
        }
        if (vk == 'D' && !shift) { command(C_DUP); return true; }
        if (vk == 'K' && shift) { command(C_DEL); return true; }
        if (vk == VK_OEM_2 && !shift) { command(C_COMMENT); return true; }
        if ((vk == 'D' || vk == 'L') && shift) {   // the next same word, or all of them
            const TextCaret c = t.caret();
            if (c.empty()) {
                const auto w = t.word_at(c.at);
                t.set_caret({c.at.l, w.second}, {c.at.l, w.first});
                if (vk == 'D') return true;
            }
            const TextCaret m = t.caret();
            if (m.empty() || m.lo().l != m.hi().l) return true;
            TextQuery q;
            q.what = t.lines[static_cast<size_t>(m.lo().l)].substr(static_cast<size_t>(m.lo().c), static_cast<size_t>(m.hi().c - m.lo().c));
            q.match_case = true;
            std::vector<TextMatch> all;
            std::wstring err;
            text_find(t.lines, q, all, err);
            std::vector<TextCaret> cs = t.carets();
            auto has = [&](const TextMatch& a) {
                return std::any_of(cs.begin(), cs.end(), [&](const TextCaret& c0) { return c0.lo() == TextPos{a.l, a.c} && c0.hi() == TextPos{a.l, a.c + a.len}; });
            };
            if (vk == 'L') {
                cs.clear();
                for (const TextMatch& a : all) cs.push_back({{a.l, a.c + a.len}, {a.l, a.c}});
                if (!cs.empty()) t.set_carets(cs, 0);
            } else {
                size_t from = 0;
                while (from < all.size() && !(m.lo() < TextPos{all[from].l, all[from].c})) ++from;
                for (size_t i = 0; i < all.size(); ++i) {
                    const TextMatch& a = all[(from + i) % all.size()];
                    if (has(a)) continue;
                    cs.push_back({{a.l, a.c + a.len}, {a.l, a.c}});
                    t.set_carets(cs, cs.size() - 1);
                    break;
                }
            }
            show_caret(true);
            return true;
        }
    }
    if (text_key(vk, ctrl, shift, alt)) return true;
    if (vk == VK_ESCAPE) {
        if (find) find = 0;
        else if (d->strip != Doc::NONE && d->strip != Doc::CHANGED) d->strip = Doc::NONE;
        return true;
    }
    return false;
}

void App::chr(wchar_t c) {
    if (ask || keys || !menu.empty()) return;
    if (c < 32 || c == 127) {
        if (focus == FO_CON && con) con_char(c);
        return;
    }
    if (focus == FO_CON && con) {
        con_char(c);
        return;
    }
    std::wstring s(1, c);
    if (IS_HIGH_SURROGATE(c)) {
        high = c;
        return;
    }
    if (IS_LOW_SURROGATE(c)) {
        if (!high) return;
        s.insert(0, 1, high);
    }
    high = 0;
    if (TextDoc* q = the_field()) {
        q->insert(s, true);
        field_changed();
        return;
    }
    if (Doc* d = doc(); d && !d->read) edited(d->t.insert(s, true), true);
}

void App::timer(UINT_PTR id) {
    switch (id) {
    case TM_CARET:
        caret_on = !caret_on;
        if (GetFocus() != hwnd) {
            caret_on = false;
            KillTimer(hwnd, TM_CARET);
        }
        redraw();
        break;
    case TM_DISK: check_disk(); break;
    case TM_DRAFT:
        KillTimer(hwnd, TM_DRAFT);
        save_drafts();
        break;
    case TM_DRAG:   // the text goes on while the mouse is held outside of it
        if ((drag == HIT_TEXT || drag == HIT_GUTTER) && doc()) {
            Doc& d = *doc();
            const float up = pg.y - my, dn = my - (pg.y + pg.h), lt = pg.tx - mx, rt = mx - (pg.tx + pg.tw);
            if (up <= 0 && dn <= 0 && (wraps(d) || (lt <= 0 && rt <= 0))) break;
            if (up > 0) d.top -= 0.3 + up / 40;
            if (dn > 0) d.top += 0.3 + dn / 40;
            if (!wraps(d) && drag == HIT_TEXT && (lt > 0 || rt > 0)) d.left += rt > 0 ? 2 : -2;
            clamp_scroll(d);
            const int px = static_cast<int>(mx * scale), py = static_cast<int>(my * scale);
            mx = -1;
            mouse_move(px, py);
        }
        break;
    case TM_TIP:
        KillTimer(hwnd, TM_TIP);
        tip_on = true;
        redraw();
        break;
    default: break;
    }
}
