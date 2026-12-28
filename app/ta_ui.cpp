// ta_ui.cpp - the frame of the window: header, tabs (on top or at the side), bottom row, empty page, tips; and the small things
// everything is drawn with.
#include "ta.h"
#include <dwmapi.h>
#include <dwrite_1.h>
#include <algorithm>
#include <cmath>

App g_app;

// --- setting up ---

bool App::init(HWND h, float sc, int w, int hh) {
    hwnd = h;
    scale = sc;
    for (TextDoc* q : {&fq, &fr, &fg}) q->load({L""}, {}, NL_LF, false);
    if (!r.init(h, w, hh, true) || !ts.init(&r)) return false;
    make_fonts();
    make_pics();
    apply_theme();
    return true;
}

void App::list_fonts() {
    if (!mono.empty() || !ts.factory()) return;
    IDWriteFontCollection* all = nullptr;
    if (FAILED(ts.factory()->GetSystemFontCollection(&all, FALSE)) || !all) return;
    for (UINT32 i = 0; i < all->GetFontFamilyCount(); ++i) {
        IDWriteFontFamily* fam = nullptr;
        IDWriteLocalizedStrings* names = nullptr;
        IDWriteFont* font = nullptr;
        IDWriteFont1* f1 = nullptr;
        std::wstring name;
        if (SUCCEEDED(all->GetFontFamily(i, &fam)) && SUCCEEDED(fam->GetFamilyNames(&names))) {
            UINT32 at = 0, len = 0;
            BOOL has = FALSE;
            if (FAILED(names->FindLocaleName(L"en-us", &at, &has)) || !has) at = 0;
            if (SUCCEEDED(names->GetStringLength(at, &len)) && len) {
                name.resize(len + 1);
                if (FAILED(names->GetString(at, &name[0], len + 1))) len = 0;
                name.resize(len);
            }
        }
        if (!name.empty() && SUCCEEDED(fam->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL, &font))) {
            BOOL letters = FALSE;
            font->HasCharacter(L'a', &letters);
            bool same = SUCCEEDED(font->QueryInterface(__uuidof(IDWriteFont1), reinterpret_cast<void**>(&f1))) && f1->IsMonospacedFont();
            // Nerd Fonts often do not say that they are; "Propo" are the ones that are not.
            if (!same) same = name.find(L"Nerd Font") != std::wstring::npos && name.find(L"Propo") == std::wstring::npos;
            if (letters && same) mono.push_back(name);
        }
        if (f1) f1->Release();
        if (font) font->Release();
        if (names) names->Release();
        if (fam) fam->Release();
    }
    all->Release();
    static const wchar_t* const first[] = {L"JetBrainsMono Nerd Font Mono", L"JetBrainsMono Nerd Font", L"JetBrainsMono NFM", L"JetBrains Mono", L"Cascadia Mono", L"Cascadia Code",
                                           L"CaskaydiaCove Nerd Font Mono", L"FiraCode Nerd Font Mono", L"Fira Code", L"Hack Nerd Font Mono", L"MesloLGS NF", L"Consolas", L"Courier New"};
    auto rank = [](const std::wstring& s) {
        int k = 0;
        for (const wchar_t* q : first) {
            if (s == q) return k;
            ++k;
        }
        return 1000;
    };
    std::sort(mono.begin(), mono.end(), [&](const std::wstring& a, const std::wstring& b) {
        const int ra = rank(a), rb = rank(b);
        return ra != rb ? ra < rb : CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    });
}

std::wstring App::con_family() const {
    if (!set.con_font.empty() && std::find(mono.begin(), mono.end(), set.con_font) != mono.end()) return set.con_font;
    for (const std::wstring& s : mono) if (s.find(L"Nerd Font") != std::wstring::npos || s.find(L" NF") != std::wstring::npos) return s;
    return set.font;
}

void App::sym(bool console, float x, float y, float h, const std::wstring& s, uint32_t cp, uint32_t c) {
    Font* own = f[console ? F_CON : F_MONO];
    Font* use = own;
    if (cp >= 0x80 && !own->has_glyph(cp)) {
        for (Font* q : spare[console ? 1 : 0]) {
            if (!q->has_glyph(cp)) continue;
            use = q;
            break;
        }
    }
    const float base = std::floor(y * scale + (h * scale - own->ascent() - own->descent()) * 0.5f + own->ascent() + 0.5f);
    use->draw(std::floor(x * scale + 0.5f), base, s.c_str(), static_cast<int>(s.size()), c);
}

void App::make_fonts() {
    list_fonts();
    ts.destroy_all_fonts();
    static const wchar_t* icons = [] {
        const wchar_t* name = L"Segoe MDL2 Assets";
        IDWriteFactory* fac = nullptr;
        IDWriteFontCollection* all = nullptr;
        if (SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(&fac)))) {
            if (SUCCEEDED(fac->GetSystemFontCollection(&all))) {
                UINT32 i = 0;
                BOOL has = FALSE;
                all->FindFamilyName(L"Segoe Fluent Icons", &i, &has);
                if (has) name = L"Segoe Fluent Icons";
                all->Release();
            }
            fac->Release();
        }
        return name;
    }();
    const wchar_t* ui = L"Segoe UI Variable Text";
    auto mk = [&](int id, const wchar_t* fam, float px, int weight = 400, bool it = false) { f[id] = ts.create_font(fam, px * scale, weight, it); };
    const float z = static_cast<float>(set.zoom) / 100.0f;
    mk(F_UI, ui, 14); mk(F_BOLD, ui, 14, 600); mk(F_13, ui, 13); mk(F_12, ui, 12);
    mk(F_ICON, icons, 16); mk(F_ICON_S, icons, 10);
    mk(F_MONO, set.font.c_str(), 14 * z); mk(F_CON, con_family().c_str(), 13);
    for (int i = 0; i < 2; ++i) {
        spare[i].clear();
        std::vector<std::wstring> names;
        for (const std::wstring& s : mono) if (names.empty() && s.find(L"Nerd Font") != std::wstring::npos) names.push_back(s);
        for (const wchar_t* s : {L"Segoe UI Symbol", L"Segoe UI Emoji", L"Cascadia Mono", L"Consolas"}) names.emplace_back(s);
        for (const std::wstring& s : names) if (Font* q = ts.create_font(s.c_str(), (i ? 13 : 14 * z) * scale)) spare[i].push_back(q);
    }
    mk(F_MD, ui, 15 * z); mk(F_MD_B, ui, 15 * z, 700); mk(F_MD_I, ui, 15 * z, 400, true); mk(F_MD_CODE, set.font.c_str(), 13.5f * z);
    mk(F_H1, ui, 24 * z, 600); mk(F_H2, ui, 20 * z, 600); mk(F_H3, ui, 17 * z, 600);
    cw = f[F_MONO]->measure(L"0", 1) / scale;
    lh = std::round(22 * z * scale) / scale;
    con_cw = std::max(1.0f, std::round(f[F_CON]->measure(L"0", 1))) / scale;   // whole pixels: cells meet without a seam
    con_lh = std::round(19 * scale) / scale;
    for (auto& d : docs) d->rows_cols = -1;
    md_doc = nullptr;
    need_frame = true;
}

// Icons the font of Windows has not: strokes in a square of 16, drawn into the icon atlas and tinted later.
void App::make_pics() {
    struct Seg { float x0, y0, x1, y1; };
    struct P { std::vector<Seg> s; bool frame; float wide; };
    const std::vector<Seg> list = {{2, 3, 14, 3}, {8, 6.5f, 14, 6.5f}, {8, 10, 14, 10}, {2, 13.5f, 14, 13.5f}};
    auto with = [](std::vector<Seg> a, std::vector<Seg> b) { a.insert(a.end(), b.begin(), b.end()); return a; };
    const P pics[P_COUNT] = {
        {{{5.5f, 13, 8, 3}, {9.5f, 13, 12, 3}}, false, 1.2f},
        {with(list, {{2, 6.5f, 4.5f, 8.2f}, {4.5f, 8.2f, 2, 10}}), false, 1.2f},
        {with(list, {{4.5f, 6.5f, 2, 8.2f}, {2, 8.2f, 4.5f, 10}}), false, 1.2f},
        {{{8, 13, 8, 3}, {4, 7, 8, 3}, {8, 3, 12, 7}}, false, 1.2f},
        {{{8, 3, 8, 13}, {4, 9, 8, 13}, {8, 13, 12, 9}}, false, 1.2f},
        {{{2, 4.5f, 14, 4.5f}, {2, 11.5f, 8, 11.5f}, {2, 8, 9, 8}, {11, 9.5f, 14, 12.5f}, {14, 9.5f, 11, 12.5f}}, false, 1.2f},
        {{{6, 2.5f, 6, 13.5f}}, true, 1.2f},
        {{{4.5f, 10.5f, 5.5f, 10.5f}, {7.5f, 10.5f, 8.5f, 10.5f}, {10.5f, 10.5f, 11.5f, 10.5f}}, true, 1.8f},
        {{{10, 5.3f, 12.3f, 5.3f}, {10, 7.1f, 11.3f, 7.1f}, {10, 8.9f, 12.3f, 8.9f}, {10, 10.7f, 11.3f, 10.7f}}, true, 1.2f},
        {{{4.5f, 6, 6.8f, 8}, {6.8f, 8, 4.5f, 10}, {8.5f, 10.5f, 11.5f, 10.5f}}, true, 1.2f},
    };
    const int n = std::max(8, static_cast<int>(std::lround(16.0f * scale))), step = n + 2, w = step * P_COUNT;
    std::vector<uint8_t> px(static_cast<size_t>(w) * n * 4);
    for (int p = 0; p < P_COUNT; ++p) {
        for (int y = 0; y < n; ++y) {
            for (int x = 0; x < n; ++x) {
                int in = 0;
                for (int k = 0; k < 16; ++k) {
                    const float u = (static_cast<float>(x) + (static_cast<float>(k % 4) + 0.5f) / 4.0f) * 16.0f / static_cast<float>(n);
                    const float v = (static_cast<float>(y) + (static_cast<float>(k / 4) + 0.5f) / 4.0f) * 16.0f / static_cast<float>(n);
                    bool on = false;
                    for (const Seg& s : pics[p].s) {
                        const float dx = s.x1 - s.x0, dy = s.y1 - s.y0, t = std::min(1.0f, std::max(0.0f, ((u - s.x0) * dx + (v - s.y0) * dy) / (dx * dx + dy * dy)));
                        if (std::hypot(u - s.x0 - t * dx, v - s.y0 - t * dy) <= pics[p].wide * 0.5f) on = true;
                    }
                    if (pics[p].frame) {   // a rounded rectangle 13 x 11 around (8, 8)
                        const float qx = std::fabs(u - 8.0f) - 4.5f, qy = std::fabs(v - 8.0f) - 3.5f;
                        const float d = std::hypot(std::max(qx, 0.0f), std::max(qy, 0.0f)) + std::min(std::max(qx, qy), 0.0f) - 2.0f;
                        if (std::fabs(d) <= 0.6f) on = true;
                    }
                    in += on ? 1 : 0;
                }
                uint8_t* q = &px[(static_cast<size_t>(y) * w + static_cast<size_t>(p * step + x)) * 4];
                q[0] = q[1] = q[2] = q[3] = static_cast<uint8_t>(in * 255 / 16);
            }
        }
    }
    r.set_icon_atlas(w, n, px.data());
}

void App::device(ID3D11Device* d, ID3D11DeviceContext* c) {
    if (!d || !c) {
        if (d) d->Release();
        if (c) c->Release();
        return;
    }
    if (r.adopt_device(d, c)) {
        ts.reset_atlas();
        make_pics();
        r.set_backdrop(lk.see, 0.8f * static_cast<float>(set.blr) * scale);
    }
    need_frame = true;
}

// --- small things ---

void App::line(float x, float y, float w, float h, uint32_t c) {
    const float a = std::round(x * scale), b = std::round(y * scale);
    r.fill_rect(a, b, std::max(1.0f, std::round(w * scale)), std::max(1.0f, std::round(h * scale)), c);
}

void App::stroke(float x, float y, float w, float h, float rad, float t, uint32_t c) {
    r.stroke_round_rect(x * scale, y * scale, w * scale, h * scale, rad * scale, std::max(1.0f, t * scale), c);
}

float App::txt(int font, float x, float y, float h, const std::wstring& s, uint32_t c, float max_w) {
    Font* t = f[font];
    if (!t || s.empty()) return 0.0f;
    const float base = std::floor(y * scale + (h * scale - t->ascent() - t->descent()) * 0.5f + t->ascent() + 0.5f);
    return t->draw(std::floor(x * scale + 0.5f), base, s.c_str(), static_cast<int>(s.size()), c, max_w > 0.0f ? max_w * scale : 0.0f) / scale;
}

void App::mid(int font, float x, float y, float w, float h, const std::wstring& s, uint32_t c) {
    const float t = tw(font, s);
    txt(font, t < w ? x + (w - t) * 0.5f : x, y, h, s, c, w);
}

void App::glyph(int font, float x, float y, float w, float h, wchar_t g, uint32_t c) { mid(font, x, y, w, h, std::wstring(1, g), c); }

void App::pic(int p, float x, float y, float w, float h, uint32_t c) {
    const int n = std::max(8, static_cast<int>(std::lround(16.0f * scale)));
    const float s = static_cast<float>(n);
    r.draw_icon_tinted(p * (n + 2), 0, n, n, std::floor((x + w * 0.5f) * scale - s * 0.5f + 0.5f), std::floor((y + h * 0.5f) * scale - s * 0.5f + 0.5f), s, s, c);
}

// A plate over the page: in Transparent a sheet with the blurred desktop behind it, never the text under it.
void App::plate(float x, float y, float w, float h, float rad, bool dialog) {
    for (int i = 4; i >= 1; --i) {   // its shadow
        const float g = static_cast<float>(i) * (dialog ? 3.0f : 1.5f);
        if (!lk.see) rr(x - g, y - g + 2.0f, w + 2 * g, h + 2 * g, rad + g, lk.dark ? 0x12000000u : 0x09000000u);
    }
    if (lk.see) {
        const float clear = static_cast<float>(set.clr), op = std::max(1.0f - 0.0075f * clear, 0.4f);
        r.draw_glass(GlassSurface::sheet(x, y, w, h, rad, 0xFF2C2C30u, op, 0.00094f * static_cast<float>(set.noi) * std::min(1.0f, clear / 25.0f)), scale);
        rr(x, y, w, h, rad, 0x0DFFFFFFu);
        stroke(x, y, w, h, rad, 1.0f, 0x29FFFFFFu);
        return;
    }
    rr(x, y, w, h, rad, dialog ? lk.dialog : lk.plate);
    stroke(x, y, w, h, rad, 1.0f, lk.line);
}

bool App::spot(float x, float y, float w, float h, int id, int arg, const std::wstring& tip, bool off, LPCWSTR c) {
    hits.push_back({x, y, w, h, id, arg, tip, c, off});
    return !off && drag == 0 && mx >= x && mx < x + w && my >= y && my < y + h &&
           hot == static_cast<int>(hits.size()) - 1;
}

bool App::button(float x, float y, float w, float h, float rad, int id, int arg, const std::wstring& tip, bool on, bool off) {
    if (on) rr(x, y, w, h, rad, lk.pill);
    const bool over = spot(x, y, w, h, id, arg, tip, off);
    if (over) rr(x, y, w, h, rad, lk.hover);
    return over;
}

float App::side_w() const { return set.side ? std::max(112.0f, std::min(static_cast<float>(set.side_w), W() - 256.0f)) : 0.0f; }

float App::con_h() const { return con ? std::max(110.0f, std::min(H() - kFoot - kHead - 190.0f, static_cast<float>(set.con_h))) : 0.0f; }

std::wstring App::dir_of(const Doc& d) const {
    if (d.diff) return L"Comparison";
    if (d.is_new()) return L"Not saved yet";
    return file_dir(d.path);
}

// --- the frame ---

void App::frame() {
    if (r.width() < 1 || r.height() < 1) return;
    need_frame = false;
    // Which place is under the mouse depends on what this frame draws: when it changed, once more.
    for (int pass = 0; pass < 2; ++pass) {
        if (!r.begin_frame(lk.see ? 0u : lk.head)) return;
        hits.clear();
        const float w = W(), h = H();
        if (lk.see) {
            const float clear = static_cast<float>(set.clr);
            r.draw_glass(GlassSurface::sheet(0, 0, w, h, 0, lk.head, 1.0f - 0.009f * clear, 0.00094f * static_cast<float>(set.noi) * std::min(1.0f, clear / 25.0f)), scale);
        }
        const float sw = side_w(), ch = con_h();
        float y = kHead;
        if (set.side) draw_side();
        else if (!docs.empty()) {
            draw_tabs();
            y += kTabs;
        }
        const float x = set.side ? sw : 6.0f;
        draw_page(x, y, w - x - 6.0f, h - kFoot - ch - y);
        if (con) draw_console(sw, h - kFoot - ch, w - sw, ch);
        draw_foot();
        draw_header();
        if (settings) draw_settings();
        if (keys) draw_keys();
        if (!menu.empty()) draw_menu();
        if (ask) draw_ask();
        int now = -1;
        if (mx >= 0) {
            for (int i = static_cast<int>(hits.size()) - 1; i >= 0 && now < 0; --i) {
                const Hit& q = hits[static_cast<size_t>(i)];
                if (mx >= q.x && mx < q.x + q.w && my >= q.y && my < q.y + q.h) now = i;
            }
        }
        const bool same = now == hot;
        hot = now;
        if (same || pass == 1) {
            draw_tip();
            break;
        }
    }
    r.end_frame();
}

void App::draw_header() {
    const float w = W();
    Doc* d = doc();
    float x = 7.0f;
    const float y = 7.0f, b = 34.0f;
    auto icon = [&](float at, int id, wchar_t g, const wchar_t* tip, bool on = false, bool off = false) {
        button(at, y, b, b, 8.0f, id, 0, tip, on, off);
        glyph(F_ICON, at, y, b, b, g, off ? alpha(lk.text, 0x50u) : lk.text);
    };
    icon(x, HIT_OPEN, L'\xED25', L"Open (Ctrl+O)", ask && ask->ext.empty());
    x += b + 2;
    if (d) {
        const bool n = d->dirty();
        icon(x, HIT_SAVE, L'\xE74E', n ? L"Save (there are unsaved changes)" : L"Save");
        if (n) rr(x + 22, y + 5, 7, 7, 3.5f, lk.blue);
        x += b + 2;
        if (!d->read) {
            x += 14;
            icon(x, HIT_UNDO, L'\xE7A7', L"Undo (Ctrl+Z)", false, d->t.undo_steps() == 0);
            icon(x + b + 2, HIT_REDO, L'\xE7A6', L"Redo (Ctrl+Y)", false, d->t.redo_steps() == 0);
            x += 2 * b + 4;
        }
    }
    const float cap = w < 500 ? 36.0f : 46.0f;
    float rx = w - 3 * cap;
    const wchar_t caps[3] = {L'\xE921', IsZoomed(hwnd) ? L'\xE923' : L'\xE922', L'\xE8BB'};
    const LRESULT ids[3] = {HTMINBUTTON, HTMAXBUTTON, HTCLOSE};
    for (int i = 0; i < 3; ++i) {
        const bool over = cap_hot == ids[i];
        if (over) line(rx + cap * static_cast<float>(i), 0, cap, 47, i == 2 ? 0xFFC42B1Cu : lk.hover);
        glyph(F_ICON_S, rx + cap * static_cast<float>(i), 0, cap, 47, caps[i], over && i == 2 ? 0xFFFFFFFFu : on_top ? lk.text : lk.dim);
    }
    rx -= 6 + b;
    icon(rx, HIT_GEAR, L'\xE713', L"Settings (Ctrl+,)", settings);
    if (d && d->md()) {
        rx -= b + 2;
        icon(rx, HIT_MD, d->read ? L'\xE70F' : L'\xE890', d->read ? L"Edit the Markdown source" : L"Read the Markdown");
    }
    if (!d) return;
    // The name stands in the middle of the window; it goes away when too little of it would be seen, the tab shows it.
    const float m = std::max(x, w - rx) + 2, room = w - 2 * m, n = tw(F_UI, d->name);
    if (room < std::min(120.0f, n + 12) || room < 20) return;
    const std::wstring dir = dir_of(*d);
    const float all = std::min(room - 12, std::max(n, tw(F_12, dir)));
    auto shown = [&](int font, std::wstring s) {   // cut here, so that what is left still stands in the middle
        if (tw(font, s) <= all) return s;
        while (!s.empty() && tw(font, s + L"\x2026") > all) s.pop_back();
        return s + L"\x2026";
    };
    const std::wstring a1 = shown(F_UI, d->name), a2 = shown(F_12, dir);
    txt(F_UI, (w - tw(F_UI, a1)) * 0.5f, 7, 17, a1, lk.text);
    txt(F_12, (w - tw(F_12, a2)) * 0.5f, 24, 15, a2, lk.dim);
    hits.push_back({w * 0.5f - all * 0.5f, 6, all, 36, HIT_NAME, 0, L"", nullptr, false});
}

void App::draw_tabs() {
    const float y = kHead + 1, w = W(), x0 = 6;
    const int n = static_cast<int>(docs.size());
    float room = w - 12 - 36;   // the + at the end
    const float least = 78, open_least = 116;
    float need = least * static_cast<float>(n - 1) + open_least + 4 * static_cast<float>(n - 1);
    const bool over = need > room;
    if (over) room -= 36;
    const float most = 200;
    const float each = over ? least : std::min(most, (room - 4 * static_cast<float>(n - 1)) / static_cast<float>(n));
    const float own = std::max(each, open_least), rest = n > 1 && own > each && !over ? (room - own - 4 * static_cast<float>(n - 1)) / static_cast<float>(n - 1) : each;
    const float all = own + (rest + 4) * static_cast<float>(n - 1);
    if (!over) room = std::min(room, all);
    if (tabs_show) {
        const float a = (rest + 4) * static_cast<float>(cur);
        tabs_x = a - (room - own) * 0.5f;
        tabs_show = false;
    }
    tabs_x = std::max(0.0f, std::min(tabs_x, all - room));
    clip(x0, y, room, 32);
    float x = x0 - tabs_x;
    for (int i = 0; i < n; ++i) {
        const Doc& d = *docs[static_cast<size_t>(i)];
        const bool on = i == cur;
        const float tab = on ? own : rest;
        if (x + tab > x0 && x < x0 + room) {
            const float vx = std::max(x, x0), vw = std::min(x + tab, x0 + room) - vx;
            if (on) rr(x, y, tab, 32, 8, lk.pill);
            const bool hov = spot(vx, y, vw, 32, HIT_TAB, i, d.is_new() ? d.name : d.path);
            if (hov) rr(x, y, tab, 32, 8, lk.hover);
            const bool tight = rest < 150, cross = on || d.dirty() || (!tight && hov);
            const float pad = tight && !cross ? 8.0f : 28.0f, pl = tight ? 8.0f : 28.0f, in = tab - pl - pad;
            std::wstring dir;
            for (int k = 0; k < n && !tight; ++k) {
                if (k != i && docs[static_cast<size_t>(k)]->name == d.name) dir = file_name(dir_of(d));
            }
            const float nw = tw(F_UI, d.name), dw = dir.empty() ? 0.0f : std::min(tw(F_12, dir) + 6, std::max(0.0f, in - nw));
            const float tx = std::max(x + pl, std::min(x + (tab - nw - dw) * 0.5f, x + tab - pad - nw - dw));   // in the middle of the tab while it fits
            const uint32_t c = on || hov ? lk.text : lk.dim;
            txt(F_UI, tx, y, 32, d.name, c, std::max(10.0f, in));
            if (dw > 20) txt(F_12, tx + nw + 6, y, 32, dir, lk.dim, dw - 6);
            if (cross && x + tab - 28 >= x0 && x + tab - 4 <= x0 + room) {
                const float cx = x + tab - 28;
                const bool h2 = spot(cx, y + 4, 24, 24, HIT_TAB_X, i, L"Close (Ctrl+W)");
                if (h2) rr(cx, y + 4, 24, 24, 6, lk.hover);
                if (d.dirty() && !h2) rr(cx + 8.5f, y + 12.5f, 7, 7, 3.5f, c);
                else glyph(F_ICON_S, cx, y + 4, 24, 24, L'\xE8BB', c);
            }
        }
        x += tab + 4;
    }
    r.clear_clip();
    float bx = x0 + room + 4;
    if (over) {
        button(bx, y, 32, 32, 8, HIT_TABS_ALL, 0, L"All open files (" + std::to_wstring(n) + L")", menu_id == HIT_TABS_ALL);
        glyph(F_ICON_S, bx, y, 32, 32, L'\xE70D', lk.text);
        bx += 36;
    }
    button(bx, y, 32, 32, 8, HIT_NEW, 0, L"New file (Ctrl+N)");
    glyph(F_ICON, bx, y, 32, 32, L'\xE710', lk.text);
}

void App::draw_side() {
    const float w = side_w(), y0 = kHead, bottom = H() - kFoot;
    txt(F_13, 20, y0, 40, L"Open files", lk.dim, w - 60);
    button(w - 36, y0 + 5, 30, 30, 8, HIT_NEW, 0, L"New file (Ctrl+N)");
    glyph(F_ICON, w - 36, y0 + 5, 30, 30, L'\xE710', lk.text);
    const float top = y0 + 44, room = bottom - top - 4, all = 32.0f * static_cast<float>(docs.size());
    if (tabs_show) {
        const float a = 32.0f * static_cast<float>(cur);
        side_y = std::max(std::min(side_y, a), a + 32 - room);
        tabs_show = false;
    }
    side_y = std::max(0.0f, std::min(side_y, all - room));
    clip(0, top, w, room);
    for (size_t i = 0; i < docs.size(); ++i) {
        const Doc& d = *docs[i];
        const float y = top + 32.0f * static_cast<float>(i) - side_y;
        if (y > bottom || y + 30 < top) continue;
        const bool on = static_cast<int>(i) == cur;
        if (on) rr(8, y, w - 16, 30, 6, lk.pill);
        const bool hov = spot(8, y, w - 16, 30, HIT_TAB, static_cast<int>(i), d.is_new() ? d.name : d.path);
        if (hov) rr(8, y, w - 16, 30, 6, lk.hover);
        const float in = w - 16 - 10 - 30, nw = std::min(in, tw(F_UI, d.name));
        txt(F_UI, 18, y, 30, d.name, lk.text, in);
        for (size_t k = 0; k < docs.size(); ++k) {
            if (k != i && docs[k]->name == d.name && in - nw > 30) {
                txt(F_12, 18 + nw + 8, y, 30, file_name(dir_of(d)), lk.dim, in - nw - 8);
                break;
            }
        }
        const float cx = w - 35;
        const bool h2 = spot(cx, y + 3, 24, 24, HIT_TAB_X, static_cast<int>(i), L"Close (Ctrl+W)");
        if (h2) rr(cx, y + 3, 24, 24, 6, lk.hover);
        if (d.dirty() && !h2 && !hov) rr(cx + 8.5f, y + 11.5f, 7, 7, 3.5f, lk.text);
        else if (hov || h2) glyph(F_ICON_S, cx, y + 3, 24, 24, L'\xE8BB', lk.text);
    }
    r.clear_clip();
    hits.push_back({w - 4, y0, 6, bottom - y0, HIT_SIDE_GRIP, 0, L"", IDC_SIZEWE, false});
}

void App::draw_foot() {
    const float w = W(), y = H() - kFoot, by = y + 4;
    Doc* d = doc();
    const bool ed = d && !d->read;
    float x = 6;
    auto ic = [&](float at, int id, const std::wstring& tip, bool on, bool off, int p, wchar_t g) {
        button(at, by, 32, 26, 6, id, 0, tip, on && !off, off);
        const uint32_t c = off ? alpha(lk.text, 0x50u) : lk.text;
        if (g) glyph(F_ICON, at, by, 32, 26, g, c);
        else pic(p, at, by, 32, 26, c);
    };
    ic(x, HIT_SIDE, set.side ? L"Tabs on top (Ctrl+B)" : L"Tabs at the side (Ctrl+B)", set.side, false, P_PANEL, 0);
    ic(x + 34, HIT_FIND, L"Find and replace (Ctrl+F)", find == 1, !d, 0, L'\xE721');
    ic(x + 68, HIT_PEN, set.pen ? L"Hide the editing tools" : L"Show the editing tools", set.pen, !ed, P_PLATE, 0);
    x += 110;
    float rx = w - 6 - 32;
    ic(rx, HIT_MINI, L"Minimap", set.mini, !ed, P_MINI, 0);
    rx -= 34;
    ic(rx, HIT_CON, L"Console (Ctrl+`)", con, false, P_CONSOLE, 0);
    if (ed) {
        rx -= 11;
        line(rx + 4, y + 9, 1, 16, lk.line);
        const TextCaret c = d->t.caret();
        std::wstring pos[3];
        const bool sel = d->t.has_selection();
        if (sel) {
            count_sel(*d);
            for (int i = 0; i < 3; ++i) pos[i] = sel_text[i];
        } else {
            pos[0] = L"Ln " + std::to_wstring(c.at.l + 1) + L", Col " + std::to_wstring(c.at.c + 1);
            pos[1] = pos[2] = std::to_wstring(c.at.l + 1) + L":" + std::to_wstring(c.at.c + 1);
        }
        const std::wstring enc = text_file::enc_name(d->enc);
        const std::wstring nl = !d->t.eol.empty() ? L"Mixed" : d->t.nl == NL_LF ? L"LF" : d->t.nl == NL_CR ? L"CR" : L"CRLF";
        const float fo = d->follow ? tw(F_12, L"Following") + 16 : 0.0f;
        auto bw = [&](const std::wstring& s) { return tw(F_12, s) + 14; };
        int p = 0;
        bool show_enc = true, show_nl = true;
        auto need = [&] { return fo + bw(pos[p]) + (show_enc ? bw(enc) + 2 : 0) + (show_nl ? bw(nl) + 2 : 0); };
        while (p < 2 && need() > rx - x) ++p;
        if (need() > rx - x) show_nl = false;
        if (need() > rx - x) show_enc = false;
        auto put = [&](const std::wstring& s, int id, const wchar_t* tip) {
            const float bwid = bw(s);
            rx -= bwid;
            button(rx, by, bwid, 26, 6, id, 0, tip, menu_id == id && id != HIT_NONE);
            mid(F_12, rx, by, bwid, 26, s, lk.dim);
            rx -= 2;
        };
        if (show_nl) put(nl, HIT_EOL, L"Line ends");
        if (show_enc) put(enc, HIT_ENC, L"Encoding");
        put(pos[p], HIT_POS, L"Go to line (Ctrl+G)");
        if (d->follow) {
            rx -= fo;
            button(rx, by, fo, 26, 6, HIT_FOLLOW, 0, L"New lines are shown as they come. Press to stop");
            mid(F_12, rx, by, fo, 26, L"Following", app_style::link(lk.dark));
        }
    }
    std::wstring s = say;
    if (s.empty() && d && d->used >= (8u << 20)) s = std::to_wstring(d->used >> 20) + L" MB";
    if (!s.empty() && rx - x > 40) txt(F_12, x + 8, by, 26, s, lk.dim, rx - x - 12);
}

void App::draw_empty(float x, float y, float w, float h) {
    const float in = std::min(440.0f, w - 48), n = static_cast<float>(recent.size());
    const float all = 28 + 4 + 20 + 16 + 32 + (recent.empty() ? 0.0f : 22 + 18 + 6 + 36 * n);
    const float x0 = x + (w - in) * 0.5f;
    float at = y + std::max(16.0f, (h - all) * 0.5f);
    txt(F_H2, x0, at, 28, L"Open a text file", lk.text);
    at += 32;
    txt(F_UI, x0, at, 20, L"Or drop it anywhere in the window", lk.dim);
    at += 36;
    rr(x0, at, 74, 32, 8, lk.blue);
    if (spot(x0, at, 74, 32, HIT_EMPTY_OPEN)) rr(x0, at, 74, 32, 8, 0x18FFFFFFu);
    mid(F_UI, x0, at, 74, 32, L"Open\x2026", 0xFFFFFFFFu);
    rr(x0 + 82, at, 84, 32, 8, lk.ctl);
    if (spot(x0 + 82, at, 84, 32, HIT_NEW)) rr(x0 + 82, at, 84, 32, 8, lk.hover);
    mid(F_UI, x0 + 82, at, 84, 32, L"New file", lk.text);
    at += 54;
    draw_recent(x0, at, in, y + h);
}

void App::draw_recent(float x0, float at, float in, float bottom) {
    if (recent.empty() || at + 60 > bottom) return;
    txt(F_12, x0 + 10, at, 18, L"Recent", lk.dim);
    at += 24;
    for (size_t i = 0; i < recent.size() && at + 36 < bottom; ++i, at += 36) {
        button(x0, at, in, 36, 6, HIT_RECENT, static_cast<int>(i), L"");
        glyph(F_ICON, x0 + 10, at, 16, 36, L'\xE8A5', lk.text);
        const std::wstring name = file_name(recent[i]), dir = file_dir(recent[i]);
        const float nw = std::min(in - 60, tw(F_UI, name)), dw = std::min(tw(F_12, dir), in - 60 - nw - 16);
        txt(F_UI, x0 + 38, at, 36, name, lk.text, in - 50);
        if (dw > 30) txt(F_12, x0 + in - 10 - dw, at, 36, dir, lk.dim, dw + 1);
    }
}

void App::draw_tip() {
    if (!tip_on || hot < 0 || drag || hits[static_cast<size_t>(hot)].tip.empty()) return;
    const Hit& q = hits[static_cast<size_t>(hot)];
    const float w = std::min(W() - 12, tw(F_12, q.tip) + 16);
    const float x = std::max(6.0f, std::min(W() - 6 - w, q.x + q.w * 0.5f - w * 0.5f));
    const float y = q.y + q.h + 32 < H() ? q.y + q.h + 6 : q.y - 30;
    rr(x - 1, y - 1, w + 2, 27, 7, 0x30000000u);
    rr(x, y, w, 24, 6, app_style::tip_ground(lk.dark));
    stroke(x, y, w, 24, 6, 1, lk.dark ? 0x50FFFFFFu : 0x30000000u);
    txt(F_12, x + 8, y, 24, q.tip, lk.text, w - 12);
}
