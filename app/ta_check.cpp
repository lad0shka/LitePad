// ta_check.cpp - the checks: the whole program in a window that is never shown, driven through the functions the messages
// call. Files only in a folder of its own; no clipboard, no dialogs, no registry.
//   LitePad_check.exe --selftest out.txt
//   LitePad_check.exe --shot out.png "w=929,h=640,scale=1,theme=2,dir=samples,scene=find"
#include "ta.h"
#include <wincodec.h>
#include <algorithm>
#include <cmath>
#include <map>

namespace {

int g_done = 0, g_bad = 0;
std::string g_log;

std::wstring g_step;   // the line of the last check: what to look at after a crash
void ok(bool v, const char* what, int l) {
    ++g_done;
    if (!g_step.empty()) {
        const HANDLE h = CreateFileW(g_step.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr);
        const std::string s = std::to_string(l) + (v ? "" : " bad") + "\r\n";
        DWORD n = 0;
        WriteFile(h, s.data(), static_cast<DWORD>(s.size()), &n, nullptr);
        CloseHandle(h);
    }
    if (v) return;
    ++g_bad;
    g_log += "FAILED line " + std::to_string(l) + ": " + what + "\r\n";
}
#define OK(x) ok((x), #x, __LINE__)

void put(const std::wstring& p, const std::string& s, bool add = false) {
    const HANDLE h = CreateFileW(p.c_str(), add ? FILE_APPEND_DATA : GENERIC_WRITE, FILE_SHARE_READ, nullptr, add ? OPEN_ALWAYS : CREATE_ALWAYS, 0, nullptr);
    DWORD n = 0;
    WriteFile(h, s.data(), static_cast<DWORD>(s.size()), &n, nullptr);
    CloseHandle(h);
}
std::string bytes(const std::wstring& p) {
    std::string s;
    const HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return "?";
    s.resize(GetFileSize(h, nullptr));
    DWORD n = 0;
    if (!s.empty()) ReadFile(h, &s[0], static_cast<DWORD>(s.size()), &n, nullptr);
    CloseHandle(h);
    return s;
}
void type(const wchar_t* s) { for (; *s; ++s) g_app.chr(*s); }
void k(WPARAM v, bool ctrl = false, bool shift = false, bool alt = false) { g_app.key(v, ctrl, shift, alt); }
const Hit* find_hit(int id, int arg = -1) {
    g_app.frame();
    for (int i = static_cast<int>(g_app.hits.size()) - 1; i >= 0; --i) {
        const Hit& h = g_app.hits[static_cast<size_t>(i)];
        if (h.id == id && (arg < 0 || h.arg == arg)) return &h;
    }
    return nullptr;
}
bool press(int id, int arg = -1) {
    const Hit* h = find_hit(id, arg);
    if (!h) return false;
    const int x = static_cast<int>((h->x + h->w * 0.5f) * g_app.scale), y = static_cast<int>((h->y + h->h * 0.5f) * g_app.scale);
    g_app.mouse_move(x, y);
    g_app.mouse_down(x, y, false);
    g_app.mouse_up(x, y);
    g_app.frame();
    return true;
}
bool pick(const wchar_t* name) {
    for (size_t i = 0; i < g_app.menu.size(); ++i) if (g_app.menu[i].name == name) return press(HIT_MENU, static_cast<int>(i));
    return false;
}
std::wstring text() { return g_app.doc() ? g_app.doc()->t.text() : L"(none)"; }
void pump(DWORD ms) {
    const ULONGLONG end = GetTickCount64() + ms;
    MSG m;
    while (GetTickCount64() < end) {
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
    }
}
bool start(HINSTANCE hi, float scale, int w, int h) {
    const HWND wnd = make_window(hi);
    if (!wnd) return false;
    SetWindowPos(wnd, nullptr, 0, 0, w, h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    if (!g_app.init(wnd, scale, w, h)) return false;
    window_ready(true);
    return true;
}
size_t lit(float x, float y, float w, float h, uint32_t c) {   // pixels of a color in a part of the picture
    int pw = 0, ph = 0;
    std::vector<uint8_t> px;
    g_app.r.set_capture_next(&pw, &ph, &px);
    g_app.frame();
    size_t n = 0;
    for (int j = static_cast<int>(y); j < static_cast<int>(y + h) && j < ph; ++j) {
        for (int i = static_cast<int>(x); i < static_cast<int>(x + w) && i < pw; ++i) {
            const uint8_t* q = &px[(static_cast<size_t>(j) * pw + i) * 4];
            if (std::abs(q[2] - static_cast<int>(c >> 16 & 255)) + std::abs(q[1] - static_cast<int>(c >> 8 & 255)) + std::abs(q[0] - static_cast<int>(c & 255)) < 12) ++n;
        }
    }
    return n;
}

void checks(const std::wstring& dir) {
    App& a = g_app;
    std::wstring clip, as;
    g_test_clip = &clip;
    g_test_path = &as;

    // An empty window, a new file, typing, undo.
    OK(a.docs.empty() && find_hit(HIT_EMPTY_OPEN));
    k('N', true);
    OK(a.docs.size() == 1 && a.doc()->name == L"Untitled 1" && !a.doc()->dirty());
    type(L"int main() {");
    k(VK_RETURN);
    k(VK_TAB);
    type(L"return 0;");
    OK(text() == L"int main() {\r\n    return 0;" && a.doc()->dirty());
    while (a.doc()->t.undo_steps()) k('Z', true);
    OK(text().empty() && !a.doc()->dirty());
    while (a.doc()->t.redo_steps()) k('Y', true);
    OK(text() == L"int main() {\r\n    return 0;");

    // Saved under a name: the kind of file is known, the bytes are right, nothing is asked twice.
    as = dir + L"\\one.cpp";
    k('S', true);
    OK(!a.doc()->dirty() && a.doc()->name == L"one.cpp" && a.doc()->lang == syn_lang_for_path(as) && bytes(as) == "int main() {\r\n    return 0;");
    OK(!a.ask);
    k(VK_OEM_2, true);
    OK(text() == L"int main() {\r\n    // return 0;" || text() == L"int main() {\r\n//     return 0;");
    k('Z', true);
    OK(!a.doc()->dirty());

    // The commands of the plate, by the mouse.
    a.set.pen = true;
    OK(press(HIT_CMD, C_DUP) && a.doc()->t.lines.size() == 3);
    OK(press(HIT_CMD, C_UP) && press(HIT_CMD, C_UP) && a.doc()->t.lines[0] == L"    return 0;");
    OK(press(HIT_CMD, C_DEL) && a.doc()->t.lines.size() == 2);
    OK(press(HIT_UNDO) && a.doc()->t.lines.size() == 3 && press(HIT_REDO) && a.doc()->t.lines.size() == 2);
    OK(press(HIT_PEN) && !a.set.pen && !find_hit(HIT_CMD) && press(HIT_PEN));

    // Copy, cut, paste; a line without a selection.
    k('A', true);
    k('C', true);
    OK(clip == a.doc()->t.selection() && !clip.empty());
    k(VK_HOME, true);
    k('X', true);
    OK(a.doc()->t.lines.size() == 1);
    k('V', true);
    OK(a.doc()->t.lines.size() == 2);

    // Open by a path, twice the same; tabs.
    const std::wstring log = dir + L"\\grow.log", ru = dir + L"\\old.txt", mix = dir + L"\\mixed.txt", md = dir + L"\\read.md";
    put(log, "one\ntwo\n");
    put(ru, "\xCF\xF0\xE8\xE2\xE5\xF2, \xEC\xE8\xF0! \xDD\xF2\xEE \xF1\xF2\xE0\xF0\xFB\xE9 \xF4\xE0\xE9\xEB.\r\n");
    put(mix, "a\r\nb\nc");
    put(md, "# Title\n\nText with **bold**, `code` and [a link](https://example.com).\n\n- one\n- two\n\n| a | b |\n|---|---|\n| 1 | 2 |\n\n```\nint x;\n```\n");
    OK(a.open(log) && a.open(ru) && a.docs.size() == 3 && a.open(log) && a.docs.size() == 3 && a.doc()->name == L"grow.log");
    k(VK_TAB, true);
    OK(a.doc()->name == L"old.txt" && text() == L"\x041F\x0440\x0438\x0432\x0435\x0442, \x043C\x0438\x0440! \x042D\x0442\x043E \x0441\x0442\x0430\x0440\x044B\x0439 \x0444\x0430\x0439\x043B.\r\n");
    const std::string old = bytes(ru);
    k(VK_END);
    type(L"x");
    k('S', true);
    OK(bytes(ru).size() == old.size() + 1 && static_cast<unsigned char>(bytes(ru)[0]) == 0xCF);
    k(VK_HOME);
    type(L"\x4E2D");   // this encoding has it not
    k('S', true);
    OK(a.ask && a.ask->btn[0].first == L"Save as UTF-8" && bytes(ru).size() == old.size() + 1);
    k(VK_RETURN);
    OK(!a.ask && a.doc()->enc == text_file::UTF8 && bytes(ru).compare(0, 3, "\xE4\xB8\xAD") == 0);
    OK(a.open(mix) && !a.doc()->t.eol.empty() && text() == L"a\r\nb\nc");
    OK(press(HIT_EOL) && pick(L"Unix (LF)") && text() == L"a\nb\nc" && a.doc()->dirty());
    k('S', true);
    OK(bytes(mix) == "a\nb\nc");
    OK(press(HIT_ENC) && pick(text_file::enc_name(text_file::UTF8_BOM).c_str()));
    k('S', true);
    OK(bytes(mix) == "\xEF\xBB\xBF" "a\nb\nc");

    // A file that is no text, and one that is not there.
    put(dir + L"\\x.bin", std::string("\0\1\2\3\0\0\0\0MZ\0\0", 12));
    const size_t was = a.docs.size();
    OK(!a.open(dir + L"\\x.bin") && a.ask && a.docs.size() == was);
    k(VK_ESCAPE);
    OK(!a.ask && !a.open(dir + L"\\none.txt") && a.ask);
    k(VK_ESCAPE);

    // Another program writes to the file: at its end, then over it.
    a.open(log);
    put(log, "three\n", true);
    a.check_disk();
    OK(a.doc()->strip == Doc::GROWS && press(HIT_STRIP, 3) && a.doc()->follow && text() == L"one\ntwo\nthree\n" && !a.doc()->dirty());
    put(log, "fo", true);
    a.check_disk();
    OK(text() == L"one\ntwo\nthree\n");
    put(log, "ur\nfive\n", true);
    a.check_disk();
    OK(text() == L"one\ntwo\nthree\nfour\nfive\n" && a.doc()->follow);
    put(log, "new\ntext and more of it, longer than it was\n");
    a.check_disk();
    OK(a.doc()->strip == Doc::CHANGED && !a.doc()->follow);
    const size_t tabs = a.docs.size();
    OK(press(HIT_STRIP, 0) && a.docs.size() == tabs + 1 && a.doc()->diff && text().find(L"+new") != std::wstring::npos && text().find(L"-one") != std::wstring::npos);
    k('W', true);
    a.open(log);
    OK(!a.ask && a.docs.size() == tabs && press(HIT_STRIP, 1) && text() == L"new\ntext and more of it, longer than it was\n" && a.doc()->strip == Doc::NONE);
    k(VK_HOME, true);
    type(L"mine ");
    put(log, "theirs\n");
    k('S', true);
    OK(a.ask && a.ask->btn[0].first == L"Save my text" && bytes(log) == "theirs\n");
    k(VK_ESCAPE);
    a.check_disk();
    OK(a.doc()->strip == Doc::CHANGED && press(HIT_STRIP, 2) && a.doc()->dirty());
    k('S', true);
    OK(!a.ask && bytes(log).compare(0, 9, "mine new\n") == 0);

    // Closing asks; Cancel keeps, Don't save closes, and it can be opened again as it was.
    type(L"zz");
    k('W', true);
    OK(a.ask && a.ask->btn.size() == 3 && a.ask->btn.back().first == L"Cancel");
    k(VK_ESCAPE);
    OK(a.docs.size() == tabs);
    k('W', true);
    OK(press(HIT_ASK, 1) && a.docs.size() == tabs - 1);
    k('T', true, true);
    OK(a.docs.size() == tabs && a.doc()->name == L"grow.log" && a.doc()->dirty());
    k('S', true);

    // Open and Save ask first: buttons one under another, Cancel last.
    OK(press(HIT_OPEN) && a.ask && a.ask->ext.empty() && a.ask->btn.back().first == L"Cancel");
    k(VK_ESCAPE);
    type(L"q");
    OK(press(HIT_SAVE) && a.ask && a.ask->btn.size() == 3 && press(HIT_ASK, 0) && !a.doc()->dirty());

    // Find and replace.
    a.fresh();
    type(L"cat Cat catalog cat");
    k('F', true);
    type(L"cat");
    OK(a.find == 1 && a.hit.size() == 4 && press(HIT_F_CASE) && find_hit(HIT_F_CASE) && a.hit.size() == 3 && press(HIT_F_WORD) && find_hit(HIT_F_WORD) && a.hit.size() == 2);
    k('H', true);
    a.focus = FO_REPL;
    a.fr.load({L""}, {}, NL_LF, false);
    type(L"dog");
    OK(press(HIT_F_ALL) && text() == L"dog Cat catalog dog" && a.say == L"2 replaced");
    k(VK_ESCAPE);
    OK(a.find == 0 && a.focus == FO_TEXT);
    k('Z', true);
    OK(text() == L"cat Cat catalog cat");
    a.match_case = a.word = false;

    // Go to a line and to a function.
    a.open(dir + L"\\one.cpp");
    k('G', true);
    type(L"2");
    k(VK_RETURN);
    OK(a.doc()->t.cl == 1 && a.find == 0);
    k('G', true);
    a.fg.load({L""}, {}, NL_LF, false);
    type(L"main");
    k(VK_RETURN);
    OK(a.doc()->t.lines[static_cast<size_t>(a.doc()->t.cl)].find(L"main(") != std::wstring::npos);

    // Several carets, the pair of a bracket, counting.
    a.fresh();
    type(L"ab ab ab (x)");
    k(VK_HOME);
    k('L', true, true);
    type(L"c");
    OK(text() == L"c c c (x)");
    a.doc()->lang = syn_lang_for_path(L"x.cpp");
    k(VK_END);
    TextPos p, q;
    OK(a.bracket_pair(*a.doc(), p, q) && p.c == 8 && q.c == 6);
    k('A', true);
    a.frame();
    OK(a.sel_text[0] == L"1 line, 4 words, 9 characters");

    // Long lines: wrapped rows, the caret goes through them, nothing is lost at the edge.
    a.fresh();
    std::wstring longer;
    for (int i = 0; i < 100; ++i) longer += L"word" + std::to_wstring(i) + L" ";
    clip = longer;
    k('V', true);
    a.frame();
    OK(a.wraps(*a.doc()) && a.row_count(*a.doc()) > 3);
    k(VK_UP);
    k(VK_HOME);
    OK(a.doc()->t.cl == 0 && a.doc()->t.cc > 0 && a.doc()->t.lines[0][static_cast<size_t>(a.doc()->t.cc) - 1] == L' ');
    k('Z', false, false, true);
    a.frame();
    OK(!a.set.wrap && a.row_count(*a.doc()) == 1);
    k('Z', false, false, true);

    // The mouse: a click puts the caret, a double click takes the word.
    a.fresh();
    type(L"alpha beta");
    a.frame();
    const int cx = static_cast<int>((a.pg.tx + a.cw * 7.2f) * a.scale), cy = static_cast<int>((a.pg.y + 10) * a.scale);
    a.mouse_down(cx, cy, false);
    a.mouse_up(cx, cy);
    OK(a.doc()->t.cc == 7);
    a.mouse_down(cx, cy, true);
    a.mouse_up(cx, cy);
    OK(a.doc()->t.selection() == L"beta");

    // Markdown opens to read and turns into its source.
    OK(a.open(md) && a.doc()->read);
    a.frame();
    OK(!a.md_runs.empty() && a.md_boxes.size() >= 3 && find_hit(HIT_LINK) && !find_hit(HIT_UNDO));
    OK(press(HIT_MD) && !a.doc()->read && find_hit(HIT_TEXT));

    // Settings: every row does what it says.
    OK(press(HIT_GEAR) && a.settings);
    const bool num = a.set.num;
    OK(press(HIT_SET, SET_NUM << 8) && a.set.num != num && press(HIT_SET, SET_NUM << 8));
    OK(press(HIT_SET, (SET_IND << 8) | 0) && a.set.ind == 2 && press(HIT_SET, (SET_NL << 8) | 1) && a.set.nl == NL_LF);
    OK(press(HIT_SET, (SET_THEME << 8) | TH_LIGHT) && !a.lk.dark && press(HIT_SET, (SET_THEME << 8) | TH_DARK) && a.lk.dark);
    OK(press(HIT_SET, SET_SCHEME << 8) && a.menu.size() == 9 && pick(L"Tokyo Night") && a.set.scheme == L"Tokyo Night" && a.settings);
    OK(press(HIT_SET, SET_KEYS << 8) && a.keys && !a.settings);
    k(VK_ESCAPE);
    a.fresh();
    type(L"a");
    k(VK_RETURN);
    k(VK_TAB);
    OK(text() == L"a\n  ");
    a.set.ind = 4;
    a.set.nl = NL_CRLF;

    // Tabs at the side, minimap, every size of the window down to the least one: no place outside of the window.
    for (int side = 0; side < 2; ++side) {
        a.set.side = side == 1;
        a.set.mini = side == 1;
        for (int w : {370, 420, 520, 640, 929, 1500}) {
            for (int state = 0; state < 6; ++state) {
                a.find = state == 1 ? 1 : state == 2 ? 2 : 0;
                a.rep = state == 1;
                a.settings = state == 3;
                a.keys = state == 4;
                a.doc()->strip = state == 5 ? Doc::CHANGED : Doc::NONE;
                a.r.resize(static_cast<int>(static_cast<float>(w) * a.scale), static_cast<int>(320 * a.scale));
                a.frame();
                bool in = true;
                for (const Hit& h : a.hits) {
                    const bool one = h.x >= -0.5f && h.w >= 0 && h.x + h.w <= a.W() + 2.5f;
                    if (!one && in) g_log += "  place " + std::to_string(h.id) + " at " + std::to_string(h.x) + ", " + std::to_string(h.w) + "\r\n";
                    in = in && one;
                }
                OK(in);
                if (!in) g_log += "  side " + std::to_string(side) + ", width " + std::to_string(w) + ", state " + std::to_string(state) + "\r\n";
            }
        }
    }
    a.find = 0;
    a.settings = a.keys = false;
    a.doc()->strip = Doc::NONE;
    a.set.side = a.set.mini = false;
    a.r.resize(static_cast<int>(929 * a.scale), static_cast<int>(640 * a.scale));

    // The colors of the picture: the window and the page.
    a.set.scheme = L"Default";
    a.set.theme = TH_DARK;
    a.apply_theme();
    OK(lit(300, 2, 60, 5, 0x262629) == 300);
    OK(lit(300, 300, 50, 50, 0x1E1E20) == 2500);

    // Fonts: all with equal cells; the console has the signs of a Nerd Font when one is there; its cells are whole pixels.
    OK(a.mono.size() >= 2 && press(HIT_GEAR) && press(HIT_SET, SET_FONT << 8) && a.menu.size() == a.mono.size());
    a.close_menu();
    OK(press(HIT_SET, SET_CON_FONT << 8) && a.menu.size() == a.mono.size() + 1 && pick(L"Consolas") && a.con_family() == L"Consolas");
    a.set.con_font.clear();
    a.make_fonts();
    a.settings = false;
    OK(a.con_family().find(L"Nerd Font") == std::wstring::npos || a.f[F_CON]->has_glyph(0xF17A));
    OK(std::fabs(a.con_cw * a.scale - std::round(a.con_cw * a.scale)) < 0.001f);
    g_log += std::to_string(a.mono.size()) + " fonts, the console takes ";
    for (wchar_t letter : a.con_family()) g_log += static_cast<char>(letter);
    g_log += "\r\n";

    // The console: a real shell, in the folder of the file, and its end closes the panel.
    a.open(dir + L"\\one.cpp");
    k(VK_OEM_3, true);
    OK(a.con && a.shells.size() == 1 && a.focus == FO_CON);
    a.frame();
    for (int i = 0; i < 100 && (a.shells.empty() || a.shells[0]->vt->cursor_x() == 0); ++i) pump(100);
    pump(500);
    a.frame();
    OK(!a.shells.empty() && a.shells[0]->vt->cursor_x() > 0);
    type(L"echo ab");
    a.con_char(8);
    a.con_char(L'c');
    a.con_char(13);
    bool said = false;
    for (int i = 0; i < 50 && !said && !a.shells.empty(); ++i) {
        pump(100);
        for (int l = 0; l < a.shells[0]->vt->total_lines(); ++l) {
            const std::wstring row = a.shells[0]->vt->text(l, 0, l, 5);
            said = said || row.compare(0, 2, L"ac") == 0;
        }
    }
    OK(said);
    type(L"exit");
    a.con_char(13);
    for (int i = 0; i < 100 && a.con; ++i) pump(100);
    OK(!a.con && a.shells.empty() && a.focus == FO_TEXT);

    // Drafts: what is not saved comes back.
    a.drafts = dir + L"\\Unsaved";
    a.open(ru);
    k(VK_HOME, true);
    type(L"draft ");
    text_file::Draft d;
    d.path = a.doc()->key;
    d.text = text();
    d.enc = a.doc()->enc;
    OK(text_file::draft_save(a.drafts, d));
    text_file::draft_remove(a.drafts, d.path);

    // The session: settings, open files and what was not saved, in a key of its own that goes away again.
    a.reg = L"Software\\" TA_NAME L".Check";
    a.store = true;
    while (!a.docs.empty()) a.close(0, true);
    a.closed.clear();
    a.fresh();
    type(L"never saved");
    const std::wstring name = a.doc()->name;
    a.open(ru);
    const std::wstring file_text = text();
    type(L"changed ");
    const std::wstring wanted = text();
    a.open(md);
    a.set.zoom = 125;
    a.set.scheme = L"Dracula";
    OK(a.may_close() && !a.ask);
    a.docs.clear();
    a.cur = -1;
    a.hit_doc = a.md_doc = nullptr;
    a.set = Settings();
    a.load_settings();
    OK(a.set.zoom == 125 && a.set.scheme == L"Dracula" && a.set.pen);
    a.restore_session();
    OK(a.docs.size() == 3 && a.cur == 2 && a.doc()->read && a.recent.size() >= 2 && a.recent[0] == md);
    OK(a.docs.size() == 3 && a.docs[0]->name == name && a.docs[0]->t.text() == L"never saved" && a.docs[0]->dirty());
    OK(a.docs.size() == 3 && a.docs[1]->t.text() == wanted && a.docs[1]->dirty() && wanted != file_text && bytes(ru).find("changed") == std::string::npos);
    a.set.rest = false;
    OK(!a.may_close() && a.ask && a.ask->btn[1].first == L"Don't save");
    k(VK_ESCAPE);
    a.store = false;
    while (!a.docs.empty()) a.close(0, true);
    a.closed.clear();
    RegDeleteTreeW(HKEY_CURRENT_USER, a.reg.c_str());
    a.set = Settings();
    a.set.theme = TH_DARK;
    a.make_fonts();
    a.apply_theme();

    // A path from a second start comes as a message.
    COPYDATASTRUCT c = {0x454C5458u, static_cast<DWORD>(md.size() * 2), const_cast<wchar_t*>(md.c_str())};
    OK(SendMessageW(a.hwnd, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&c)) == TRUE && a.doc() && a.doc()->path == md);

    // The files opened last are offered on a new empty file, and go away with the first letter.
    a.fresh();
    OK(find_hit(HIT_RECENT, 0));
    type(L"a");
    OK(!find_hit(HIT_RECENT));
    k(VK_BACK);
    const std::wstring last = a.recent[0];
    const size_t open_now = a.docs.size();
    OK(press(HIT_RECENT, 0) && a.doc()->path == last && a.docs.size() <= open_now);

    // A file marked read-only: asked, kept on Cancel, written on Overwrite, and still marked after it.
    {
        const std::wstring ro = dir + L"\\ro.txt";
        put(ro, "old");
        SetFileAttributesW(ro.c_str(), FILE_ATTRIBUTE_READONLY);
        OK(a.open(ro) && !a.ask);
        k(VK_END, true);
        type(L"+");
        k('S', true);
        OK(a.ask && a.ask->btn.size() == 3 && a.ask->btn[0].first == L"Overwrite" && press(HIT_ASK, 2) && bytes(ro) == "old" && a.doc()->dirty());
        k('S', true);
        OK(press(HIT_ASK, 0) && !a.ask && bytes(ro) == "old+" && !a.doc()->dirty() && (GetFileAttributesW(ro.c_str()) & FILE_ATTRIBUTE_READONLY));
        type(L"!");
        k('S', true);
        OK(a.ask && press(HIT_ASK, 0) && bytes(ro) == "old+!");   // each time anew; the change of our own is not taken for another's
        a.close(a.cur);
        SetFileAttributesW(ro.c_str(), FILE_ATTRIBUTE_NORMAL);
    }

    // The memory of the program, and the device of the graphics card in place of the one that draws the first picture.
    struct { DWORD cb, faults; SIZE_T peak, set, a0, a1, a2, a3, page, peak_page, own; } mem = {};
    mem.cb = sizeof(mem);
    using Info = BOOL(WINAPI*)(HANDLE, void*, DWORD);
    const Info info = reinterpret_cast<Info>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "K32GetProcessMemoryInfo")));
    auto mb = [&] { info(GetCurrentProcess(), &mem, sizeof(mem)); return std::to_string(mem.own >> 20) + " MB"; };
    g_log += "memory with software drawing " + mb();
    Renderer::create_hw_device_async(a.hwnd, WM_APP_HW);
    for (int i = 0; i < 100 && a.r.is_warp(); ++i) pump(50);
    a.frame();
    OK(!a.r.is_warp());
    OK(lit(300, 2, 60, 5, 0x262629) == 300);
    a.set.theme = TH_SEE;
    a.apply_theme();
    a.frame();
    a.set.theme = TH_DARK;
    a.apply_theme();
    g_log += ", with the graphics card " + mb() + "\r\n";

    // One line of 5 MB, as in packed data.
    std::string row_ = "[";
    while (row_.size() < (5u << 20)) row_ += "{\"id\":12345,\"name\":\"abc\"},";
    put(dir + L"\\line.json", row_);
    ULONGLONG s0 = GetTickCount64();
    OK(a.open(dir + L"\\line.json"));
    a.frame();
    ULONGLONG s1 = GetTickCount64();
    for (int i = 0; i < 5; ++i) {
        k(VK_DOWN);
        a.frame();
    }
    ULONGLONG s2 = GetTickCount64();
    g_log += "one line of 5 MB: open " + std::to_string(s1 - s0) + " ms, a step of the caret " + std::to_string((s2 - s1) / 5) + " ms\r\n";
    a.close(a.cur, true);
    a.closed.clear();
    DeleteFileW((dir + L"\\line.json").c_str());

    // Typing in 4 MB of code with wrapping: what a letter costs, and the draft after it.
    std::string code;
    for (int i = 0; i < 43000; ++i) code += "static int value_" + std::to_string(i) + "(int a, int b) { return a * 7 + b; }  // line of the test file, nothing more to say here\n";
    put(dir + L"\\code.cpp", code);
    OK(a.open(dir + L"\\code.cpp"));
    a.frame();
    {
        LARGE_INTEGER q0, q1, q2, q3, fr;
        QueryPerformanceFrequency(&fr);
        auto us = [&](const LARGE_INTEGER& x, const LARGE_INTEGER& y, int n) { return std::to_string((y.QuadPart - x.QuadPart) * 1000000 / fr.QuadPart / n); };
        QueryPerformanceCounter(&q0);
        for (int i = 0; i < 40; ++i) type(L"a");
        QueryPerformanceCounter(&q1);
        for (int i = 0; i < 40; ++i) { a.need_frame = true; a.frame(); }
        QueryPerformanceCounter(&q2);
        text_file::Draft dr;
        dr.path = L"check:draft";
        dr.text = a.doc()->t.text();
        text_file::draft_save(dir + L"\\Drafts", std::move(dr));
        QueryPerformanceCounter(&q3);
        g_log += "4 MB of code, wrapped: a letter " + us(q0, q1, 40) + " us, a picture " + us(q1, q2, 40) + " us, the draft (beside the window) " + us(q2, q3, 1) + " us\r\n";
        text_file::draft_remove(dir + L"\\Drafts", L"check:draft");
        RemoveDirectoryW((dir + L"\\Drafts").c_str());
    }
    // The rows counted only where the text changed are the same as all of them counted again, after 600 edits by chance.
    {
        a.close(a.cur, true);
        std::string few;
        for (int i = 0; i < 60; ++i) few += std::string(static_cast<size_t>(i * 37 % 400), 'w') + " end of line\n";
        put(dir + L"\\code.cpp", few);
        const bool wrap = a.set.wrap;
        a.set.wrap = true;
        OK(a.open(dir + L"\\code.cpp"));
        a.frame();
        unsigned seed = 7;
        auto rnd = [&](int n) { return static_cast<int>((seed = seed * 1103515245u + 12345u) >> 16) % n; };
        int wrong = 0, wrapped = 0;
        for (int i = 0; i < 600; ++i) {
            Doc& e = *a.doc();
            auto spot = [&] { const int l = rnd(static_cast<int>(e.t.lines.size())); return TextPos{l, rnd(static_cast<int>(e.t.lines[static_cast<size_t>(l)].size()) + 1)}; };
            const TextPos to = spot();
            e.t.set_caret(to, rnd(4) == 0 ? e.t.clamp({to.l + rnd(3) - 1, rnd(200)}) : to);   // now and then something selected, over a line end too
            const int what = rnd(8);
            const size_t before = e.t.lines.size();
            switch (what) {
            case 0: case 1: k(VK_RETURN); break;
            case 2: k(VK_BACK); break;
            case 3: k(VK_DELETE); break;
            case 4: k('Z', true); break;
            case 5: k(VK_BACK, true); break;
            case 6: k(VK_TAB); break;
            default: type(L"some words typed here "); break;
            }
            a.lay_rows(e);
            const std::vector<int> quick = e.rows;
            e.rows_cols = -1;
            a.lay_rows(e);
            if (quick != e.rows && ++wrong < 6) g_log += "rows differ: step " + std::to_string(i) + " action " + std::to_string(what) + " lines " + std::to_string(before) + " -> " + std::to_string(e.t.lines.size()) + "\r\n";
            if (e.rows.back() > static_cast<int>(e.t.lines.size())) ++wrapped;
        }
        OK(wrong == 0);
        OK(wrapped > 300);
        a.set.wrap = wrap;
    }
    a.close(a.cur, true);
    a.closed.clear();
    DeleteFileW((dir + L"\\code.cpp").c_str());

    // A big log: opened, drawn, searched, typed in.
    std::string many;
    for (int i = 0; many.size() < (50u << 20); ++i) many += "2026-12-28 10:00:00 INFO  request " + std::to_string(i) + " done in 12 ms, 200 OK, nothing else to say about it\n";
    const std::wstring big = dir + L"\\big.log";
    put(big, many);
    many.clear();
    many.shrink_to_fit();
    const ULONGLONG t0 = GetTickCount64();
    OK(a.open(big));
    const ULONGLONG t1 = GetTickCount64();
    a.frame();
    const ULONGLONG t2 = GetTickCount64();
    k(VK_END, true);
    a.frame();
    const ULONGLONG t3 = GetTickCount64();
    type(L"x");
    a.frame();
    const ULONGLONG t4 = GetTickCount64();
    g_log += "50 MB log, " + std::to_string(a.doc()->t.lines.size()) + " lines: open " + std::to_string(t1 - t0) + " ms, first picture " + std::to_string(t2 - t1) + ", to the end " + std::to_string(t3 - t2) +
             ", a typed character " + std::to_string(t4 - t3) + " ms\r\n";
    a.close(a.cur, true);
    a.closed.clear();
    DeleteFileW(big.c_str());
}

}  // namespace

// After a crash: the addresses of the calls, for build\\check.map.
LONG CALLBACK crashed(EXCEPTION_POINTERS* e) {
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION) return EXCEPTION_CONTINUE_SEARCH;
    void* at[40];
    const int n = RtlCaptureStackBackTrace(0, 40, at, nullptr);
    std::string s = "CRASH\r\n";
    char b[32];
    for (int i = 0; i < n; ++i) {
        wsprintfA(b, "%08x\r\n", static_cast<unsigned>(reinterpret_cast<uintptr_t>(at[i]) - reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr))));
        s += b;
    }
    put(g_step + L".crash", s);
    ExitProcess(3);
}

int run_checks(HINSTANCE hi, const std::wstring& out) {
    std::wstring dir = file_dir(out) + L"\\check_files";
    wchar_t buf[2048];
    if (GetFullPathNameW(dir.c_str(), 2048, buf, nullptr)) dir = buf;
    CreateDirectoryW(dir.c_str(), nullptr);
    g_step = dir + L".step";
    AddVectoredExceptionHandler(1, crashed);
    g_app.set.theme = TH_DARK;
    if (!start(hi, 1.0f, 929, 640)) {
        put(out, "FAILED: no window\r\n");
        return 1;
    }
    checks(dir);
    g_log += g_bad ? std::to_string(g_bad) + " of " + std::to_string(g_done) + " FAILED\r\n" : "ALL CHECKS PASSED (" + std::to_string(g_done) + ")\r\n";
    put(out, g_log);
    window_ready(false);
    g_app.shells.clear();
    g_app.r.shutdown();
    return g_bad ? 1 : 0;
}

// One start of the program as wWinMain does it, with a key of its own: --session out.txt "open=path,close=1,x=1,wipe=1"
int run_session(HINSTANCE hi, const std::wstring& out, const std::wstring& how) {
    App& a = g_app;
    a.reg = L"Software\\" TA_NAME L".Check2";
    a.drafts = file_dir(out) + L"\\Unsaved2";
    if (how.find(L"wipe") != std::wstring::npos) return RegDeleteTreeW(HKEY_CURRENT_USER, a.reg.c_str());
    a.store = true;
    a.load_settings();
    if (!start(hi, 1.0f, 929, 640)) return 1;
    a.restore_session();
    const size_t o = how.find(L"open=");
    if (o != std::wstring::npos) a.open(how.substr(o + 5, how.find(L',', o) - o - 5));
    a.frame();
    if (how.find(L"close=1") != std::wstring::npos) a.close(a.cur);
    if (how.find(L"x=1") != std::wstring::npos) SendMessageW(a.hwnd, WM_CLOSE, 0, 0);
    std::string s = std::to_string(a.docs.size()) + " open, " + std::to_string(a.recent.size()) + " recent" + (a.ask ? ", asks" : "") + "\r\n";
    put(out, s);
    window_ready(false);
    a.r.shutdown();
    return 0;
}

// Start, memory and drawing in a process that did nothing else: --measure out.txt "w=..,h=..,gpu=0|1,theme=..,file=path"
int run_measure(HINSTANCE hi, const std::wstring& out, const std::wstring& how) {
    auto val = [&](const wchar_t* n) {
        const size_t i = how.find(std::wstring(n) + L"=");
        return i == std::wstring::npos ? std::wstring() : how.substr(i + wcslen(n) + 1, how.find(L',', i) - i - wcslen(n) - 1);
    };
    LARGE_INTEGER f, a, b;
    QueryPerformanceFrequency(&f);
    auto ms = [&] { QueryPerformanceCounter(&b); return std::to_string((b.QuadPart - a.QuadPart) * 1000 / f.QuadPart) + " ms"; };
    QueryPerformanceCounter(&a);
    g_app.set.theme = _wtoi(val(L"theme").c_str());
    Renderer::prepare_warp_device();
    if (!start(hi, 1.0f, _wtoi(val(L"w").c_str()), _wtoi(val(L"h").c_str()))) return 1;
    g_app.open(val(L"file"), true);
    g_app.frame();
    g_log = "first picture " + ms();
    const bool gpu = val(L"gpu") == L"1";
    if (gpu) Renderer::create_hw_device_async(g_app.hwnd, WM_APP_HW);
    for (int i = 0; gpu && i < 100 && g_app.r.is_warp(); ++i) pump(50);
    g_app.frame();
    FILETIME x, k0, u0, k1, u1;
    GetProcessTimes(GetCurrentProcess(), &x, &x, &k0, &u0);
    for (int i = 0; i < 100; ++i) {
        if (Doc* d = g_app.doc()) d->top += 1;
        g_app.frame();
    }
    GetProcessTimes(GetCurrentProcess(), &x, &x, &k1, &u1);
    auto t = [](const FILETIME& q) { return (static_cast<uint64_t>(q.dwHighDateTime) << 32) | q.dwLowDateTime; };
    g_log += ", processor for one frame of scrolling " + std::to_string((t(k1) + t(u1) - t(k0) - t(u0)) / 100 / 10) + " us";
    struct { DWORD cb, faults; SIZE_T peak, set, a0, a1, a2, a3, page, peak_page, own; } mem = {};
    mem.cb = sizeof(mem);
    using Info = BOOL(WINAPI*)(HANDLE, void*, DWORD);
    reinterpret_cast<Info>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "K32GetProcessMemoryInfo")))(GetCurrentProcess(), &mem, sizeof(mem));
    g_log += ", memory " + std::to_string(mem.own >> 20) + " MB, working set " + std::to_string(mem.set >> 20) + " MB\r\n";
    put(out, g_log);
    window_ready(false);
    g_app.r.shutdown();
    return 0;
}

int run_shot(HINSTANCE hi, const std::wstring& out, const std::wstring& look) {
    std::map<std::wstring, std::wstring> v;
    for (size_t i = 0; i < look.size();) {
        const size_t e = std::min(look.find(L',', i), look.size()), q = look.find(L'=', i);
        if (q < e) v[look.substr(i, q - i)] = look.substr(q + 1, e - q - 1);
        i = e + 1;
    }
    auto num = [&](const wchar_t* n, double d) { return v.count(n) ? _wtof(v[n].c_str()) : d; };
    App& a = g_app;
    const float sc = static_cast<float>(num(L"scale", 1));
    a.set.theme = static_cast<int>(num(L"theme", TH_DARK));
    a.set.side = num(L"side", 0) != 0;
    a.set.mini = num(L"mini", 0) != 0;
    a.set.ws = num(L"ws", 0) != 0;
    a.set.pen = num(L"pen", 1) != 0;
    if (v.count(L"scheme")) a.set.scheme = v[L"scheme"];
    if (!start(hi, sc, static_cast<int>(num(L"w", 929) * sc), static_cast<int>(num(L"h", 640) * sc))) return 1;
    a.recent = {L"D:\\Work\\notes.txt", L"D:\\Work\\project\\src\\app.cpp"};
    if (v.count(L"dir")) {
        WIN32_FIND_DATAW f;
        const HANDLE h = FindFirstFileW((v[L"dir"] + L"\\*").c_str(), &f);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (!(f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) a.open(v[L"dir"] + L"\\" + f.cFileName, true);
            } while (FindNextFileW(h, &f));
            FindClose(h);
        }
    }
    if (v.count(L"file")) for (size_t i = 0; i < a.docs.size(); ++i) if (a.docs[i]->name == v[L"file"]) a.go(static_cast<int>(i));
    const std::wstring sn = v[L"scene"];
    a.frame();
    if (sn == L"find" || sn == L"replace") {
        a.open_find(sn == L"replace");
        a.focus = FO_FIND;
        type(v.count(L"what") ? v[L"what"].c_str() : L"int");
    } else if (sn == L"new") a.fresh();
    else if (sn == L"goto") k('G', true);
    else if (sn == L"settings") press(HIT_GEAR);
    else if (sn == L"readonly") { type(L"x"); k('S', true); }
    else if (sn == L"keys") k(VK_F1);
    else if (sn == L"open") press(HIT_OPEN);
    else if (sn == L"save") { type(L"x"); press(HIT_SAVE); }
    else if (sn == L"menu") a.file_menu(a.W() * 0.5f - 90, 46);
    else if (sn == L"enc") press(HIT_ENC);
    else if (sn == L"scheme") { press(HIT_GEAR); press(HIT_SET, SET_SCHEME << 8); }
    else if (sn == L"changed" && a.doc()) a.doc()->strip = Doc::CHANGED;
    else if (sn == L"grows" && a.doc()) a.doc()->strip = Doc::GROWS;
    else if (sn == L"select") { k(VK_DOWN); k(VK_DOWN); k(VK_DOWN, false, true); k(VK_DOWN, false, true); k(VK_DOWN, false, true); }
    else if (sn == L"bracket") { k(VK_DOWN); k(VK_END); k(VK_DOWN); k(VK_DOWN); k(VK_END); }
    else if (sn == L"console") {
        for (const wchar_t* d : {num(L"clean", 0) != 0 ? L"P:\\LitePad" : L"D:\\Work\\project", L"D:\\Work"}) {
            auto s = std::make_unique<Shell>();
            s->pty = std::make_unique<ConPty>();
            s->vt = std::make_unique<VtScreen>(a.con_cols, a.con_rows);
            s->dir = d;
            a.shells.push_back(std::move(s));
        }
        a.con = true;
        a.focus = FO_CON;
        a.frame();
        if (num(L"clean", 0) != 0) {   // for the pictures of the README: a prompt with Nerd Font symbols, nothing selected
            const char* ps = u8"\x1b[38;2;137;180;250m\ue0b6\x1b[48;2;137;180;250;38;2;30;30;46m\uf07b LitePad\x1b[48;2;166;227;161;38;2;137;180;250m\ue0b0\x1b[38;2;30;30;46m \ue725 main \x1b[0;38;2;166;227;161m\ue0b4\x1b[0m ";
            a.shells[0]->vt->feed(ps);
            a.shells[0]->vt->feed("\x1b[93m.\\build.bat\x1b[0m test\r\n\x1b[32mALL CHECKS PASSED\x1b[0m (173)\r\n");
            a.shells[0]->vt->feed(ps);
            a.shells[0]->vt->feed("\x1b[93mgit\x1b[0m status --short\r\n \x1b[31mM\x1b[0m README.md\r\n");
            a.shells[0]->vt->feed(ps);
        } else {
        a.shells[0]->vt->feed("PS D:\\Work\\project> \x1b[93mgit\x1b[0m status\r\nOn branch master\r\n\x1b[32m  new file:   app.cpp\x1b[0m\r\n\x1b[31m  modified:   notes.txt\x1b[0m\r\nPS D:\\Work\\project> ");
        a.shells[0]->vt->feed(u8"\r\n\x1b[38;2;243;139;168m\ue0b6\x1b[48;2;243;139;168;38;2;30;30;46m\uf17a demo\x1b[48;2;250;179;135;38;2;243;139;168m\ue0b0\x1b[38;2;30;30;46m \uf07b ~ \x1b[48;2;166;227;161;38;2;250;179;135m\ue0b0\x1b[38;2;30;30;46m \ue73c v3 \x1b[0;38;2;166;227;161m\ue0b4\x1b[0m \u2605 \u276f \u250c\u2500\u2510");
        a.shells[0]->sel = true;
        a.shells[0]->a_line = 1;
        a.shells[0]->a_col = 5;
        a.shells[0]->b_line = 3;
        a.shells[0]->b_col = 12;
        }
    }
    a.mx = a.my = -1;
    if (v.count(L"mx")) {
        a.mx = static_cast<float>(num(L"mx", 0));
        a.my = static_cast<float>(num(L"my", 0));
        a.tip_on = num(L"tip", 0) != 0;
    }
    int w = 0, h = 0;
    std::vector<uint8_t> px;
    a.frame();
    a.r.cap_alpha_ = a.lk.see;
    a.r.set_capture_next(&w, &h, &px);
    a.frame();
    if (px.empty()) return 1;
    if (a.lk.see) {   // something behind the window: a soft picture, as the blurred desktop would be
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                uint8_t* q = &px[(static_cast<size_t>(y) * w + x) * 4];
                const float u = static_cast<float>(x) / static_cast<float>(w), t = static_cast<float>(y) / static_cast<float>(h);
                const float b[3] = {150 + 60 * u, 90 + 80 * t, 60 + 130 * (1 - u) * t};
                for (int i = 0; i < 3; ++i) q[i] = static_cast<uint8_t>(std::min(255.0f, static_cast<float>(q[i]) + b[i] * static_cast<float>(255 - q[3]) / 255.0f));
                q[3] = 255;
            }
        }
    }
    IWICImagingFactory* fac = nullptr;
    IWICStream* st = nullptr;
    IWICBitmapEncoder* en = nullptr;
    IWICBitmapFrameEncode* fr = nullptr;
    bool good = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac))) && SUCCEEDED(fac->CreateStream(&st)) &&
                SUCCEEDED(st->InitializeFromFilename(out.c_str(), GENERIC_WRITE)) && SUCCEEDED(fac->CreateEncoder(GUID_ContainerFormatPng, nullptr, &en)) &&
                SUCCEEDED(en->Initialize(st, WICBitmapEncoderNoCache)) && SUCCEEDED(en->CreateNewFrame(&fr, nullptr)) && SUCCEEDED(fr->Initialize(nullptr)) &&
                SUCCEEDED(fr->SetSize(static_cast<UINT>(w), static_cast<UINT>(h)));
    WICPixelFormatGUID pf = GUID_WICPixelFormat32bppBGRA;
    good = good && SUCCEEDED(fr->SetPixelFormat(&pf)) && SUCCEEDED(fr->WritePixels(static_cast<UINT>(h), static_cast<UINT>(w * 4), static_cast<UINT>(px.size()), px.data())) &&
           SUCCEEDED(fr->Commit()) && SUCCEEDED(en->Commit());
    if (fr) fr->Release();
    if (en) en->Release();
    if (st) st->Release();
    if (fac) fac->Release();
    window_ready(false);
    a.shells.clear();
    a.r.shutdown();
    return good ? 0 : 1;
}
