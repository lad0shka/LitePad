// ta.h - the text app: a light editor of its own made from the text module of ELFiles (src/modules/code), its renderer and
// its terminal. One window, one program file. The core (text, files, syntax, diff, terminal) is shared as source, so a
// fix there reaches both programs; what is here is the window: header, tabs, page, plates, menus, settings, console.
//
// Drawing is immediate: frame() draws everything and notes the places that can be pressed (hits_), the mouse asks them.
#pragma once
#include <atomic>
#include <thread>
#include <windows.h>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "app_style.h"
#include "conpty.h"
#include "render.h"
#include "syntax.h"
#include "text.h"
#include "text_doc.h"
#include "text_file.h"
#include "vt.h"

#define TA_NAME L"LitePad"
#define TA_KEY L"Software\\" TA_NAME L"\\App"   // not the key above it: the first LitePad (1.x) keeps its own values there

constexpr UINT WM_APP_HW = WM_APP + 1, WM_APP_CON = WM_APP + 2;
enum Timer : UINT_PTR { TM_CARET = 1, TM_DISK, TM_DRAFT, TM_DRAG, TM_TIP };
enum ThemeKind { TH_SYSTEM, TH_LIGHT, TH_DARK, TH_SEE };

struct Settings {
    int theme = TH_SYSTEM, clr = 30, blr = 50, noi = 30;
    std::wstring scheme = L"Default", font = L"Cascadia Mono", con_font;   // con_font empty: a Nerd Font when there is one, else the text font
    int zoom = 100;
    bool side = false, mini = false, pen = true, wrap = true, num = true, curl = true, ws = false, one = true, rest = true;
    bool tabs_ind = false;
    int ind = 4, enc = text_file::UTF8, nl = NL_CRLF, side_w = 220, con_h = 200;
};

// Colors, 0xAARRGGBB. The frame is the window, the page is where the text stands.
struct Look {
    bool dark = true, see = false;
    uint32_t head, page, text, dim, hover, pill, line, blue, chosen, plate, field, ctl, card, card_line, dialog;
    uint32_t fg, gutter, gutter_on, cur_line, sel, caret, tok[SYN_COUNT];
};

struct Doc {
    TextDoc t;
    std::wstring path, name, key;       // path is empty for a new file; key: its draft
    int enc = 0;
    text_file::Stamp stamp;
    uint64_t used = 0;                  // bytes of the file that are in the text
    bool lossy = false;                 // saving would change bytes that are not text
    bool diff = false;                  // a comparison made here, not a file
    bool patch = false;                 // a .diff: lines with + and - are colored
    SynLang lang = LANG_NONE;
    std::vector<uint8_t> syn{0};        // state at the start of each line; [0, syn_n] are known
    int syn_n = 0;
    std::vector<int> rows;              // with wrapping: the first row of each line, and the end
    int rows_tail = -1;                // after an edit in one place: the first line below it, whose rows only move; -1: not known
    int rows_cols = -1, rows_from = 0;  // the width they were counted for; lines from here on are to be counted again
    double top = 0;                     // scrolled, in rows
    float left = 0;                     // ... in columns
    int max_cols = 0, want = -1;
    bool read = false;                  // Markdown is shown, not its source
    float md_top = 0;
    enum Strip { NONE, CHANGED, GROWS, GONE } strip = NONE;
    bool follow = false, stick = true;
    bool draft_due = false;
    unsigned ver = 1;                   // grows with every change
    bool is_new() const { return path.empty(); }
    bool dirty() const { return t.dirty; }
    bool md() const { return lang == LANG_MD; }
    void touched();                     // after a change of t
};

struct Hit {
    float x, y, w, h;
    int id, arg;
    std::wstring tip;
    LPCWSTR cursor;
    bool off;
};

struct MenuItem {
    std::wstring name, key;
    std::function<void()> run;          // none and no name: a line; none with a name: a title
    bool on = false, off = false;
};

struct Ask {
    std::wstring title, text, ext;      // ext: on the picture of a page; empty: a folder
    std::vector<std::pair<std::wstring, std::function<void()>>> btn;   // the last one is Cancel
    int at = 0;
};

struct Shell {
    std::unique_ptr<ConPty> pty;
    std::unique_ptr<VtScreen> vt;
    std::wstring dir, cmd;
    LPARAM tag = 0;
    int back = 0;                       // lines scrolled back
    bool sel = false;
    int64_t a_line = 0, b_line = 0;     // the selection, in serials
    int a_col = 0, b_col = 0;
};

struct MdRun {
    float x, y, h;
    int font;
    uint32_t kind;                      // 0 text, 1 quiet, 2 link, 3 code
    std::wstring s, link;
    float w;
};
struct MdBox { float x, y, w, h; int kind; };   // 0 code ground, 1 line, 2 bar of a quotation

enum HitId {
    HIT_NONE, HIT_BLOCK, HIT_OPEN, HIT_SAVE, HIT_UNDO, HIT_REDO, HIT_NAME, HIT_MD, HIT_GEAR, HIT_TAB, HIT_TAB_X, HIT_NEW, HIT_TABS_ALL,
    HIT_SIDE, HIT_FIND, HIT_PEN, HIT_FOLLOW, HIT_POS, HIT_ENC, HIT_EOL, HIT_CON, HIT_MINI, HIT_TEXT, HIT_GUTTER, HIT_MINIMAP, HIT_THUMB, HIT_THUMB_H,
    HIT_PLATE, HIT_CMD, HIT_FIELD, HIT_F_REP, HIT_F_CASE, HIT_F_WORD, HIT_F_PREV, HIT_F_NEXT, HIT_F_CLOSE, HIT_F_ONE, HIT_F_ALL, HIT_F_GO,
    HIT_STRIP, HIT_MENU, HIT_ASK, HIT_SET, HIT_SLIDER, HIT_KEYS_X, HIT_RECENT, HIT_EMPTY_OPEN, HIT_SIDE_GRIP, HIT_CON_GRIP, HIT_CON_TAB, HIT_CON_X,
    HIT_CON_NEW, HIT_CON_CD, HIT_CON_HIDE, HIT_CON_TEXT, HIT_LINK, HIT_OUT_MENU, HIT_OUT_SET, HIT_OUT_KEYS
};
enum SetId {
    SET_THEME, SET_SCHEME, SET_FONT, SET_CON_FONT, SET_SMALLER, SET_LARGER, SET_IND_KIND, SET_IND, SET_WRAP, SET_NUM, SET_CURL, SET_WS, SET_ONE, SET_REST, SET_ENC,
    SET_NL, SET_ASSOC, SET_KEYS
};
enum Cmd { C_COMMENT, C_INDENT, C_OUTDENT, C_UP, C_DOWN, C_DUP, C_DEL, C_SORT, C_UNIQ, C_TRIM, C_UPPER, C_LOWER };
enum Focus { FO_TEXT, FO_FIND, FO_REPL, FO_GOTO, FO_CON };
enum FontId { F_UI, F_BOLD, F_13, F_12, F_ICON, F_ICON_S, F_MONO, F_CON, F_MD, F_MD_B, F_MD_I, F_MD_CODE, F_H1, F_H2, F_H3, F_COUNT };
enum Pic { P_COMMENT, P_INDENT, P_OUTDENT, P_UP, P_DOWN, P_TRIM, P_PANEL, P_PLATE, P_MINI, P_CONSOLE, P_COUNT };

constexpr float kMinW = 370.0f, kMinH = 320.0f, kHead = 48.0f, kTabs = 38.0f, kFoot = 34.0f, kMini = 72.0f;

struct App {
    HWND hwnd = nullptr;
    Renderer r;
    TextSystem ts;
    Font* f[F_COUNT] = {};
    float scale = 1.0f;
    Settings set;
    Look lk;
    bool store = false;                 // settings, session and drafts are kept (not in checks)
    std::wstring drafts;                // their folder
    std::wstring reg = TA_KEY;
    bool second = false;                // another window of the program has the session
    float caret_x = 0, caret_y = 0;     // DIP, for input methods
    bool need_frame = true, on_top = true;

    std::vector<std::unique_ptr<Doc>> docs;
    std::vector<std::unique_ptr<Doc>> closed;
    int cur = -1, untitled = 1;
    std::vector<std::wstring> recent;
    std::wstring say;

    // mouse
    std::vector<Hit> hits;
    int hot = -1, down_id = 0, down_arg = 0;
    float mx = -1, my = -1, tip_x = 0;
    bool tip_on = false;
    LRESULT cap_hot = HTNOWHERE, cap_down = HTNOWHERE;
    int drag = 0;                       // the HitId that is dragged
    float drag_from = 0;
    bool drag_word = false;
    TextPos word_a, word_b;
    bool caret_on = true;
    float tabs_x = 0;                   // the row of tabs, scrolled
    float side_y = 0;
    bool tabs_show = true;              // bring the open tab into sight

    // find
    int find = 0;                       // 1: find, 2: go to line
    bool rep = false, match_case = false, word = false;
    TextDoc fq, fr, fg;                 // the fields
    std::vector<TextMatch> hit;
    int hit_at = 0;
    unsigned hit_ver = 0;
    Doc* hit_doc = nullptr;
    int focus = FO_TEXT;

    // panels
    std::vector<MenuItem> menu;
    int menu_id = 0, menu_arg = 0, menu_at = -1;
    float menu_x = 0, menu_y = 0, menu_top = 0, menu_scroll = 0;
    bool menu_right = false;
    std::unique_ptr<Ask> ask;
    bool settings = false, keys = false;
    float set_top = 0, keys_top = 0;

    // console
    bool con = false;
    std::vector<std::unique_ptr<Shell>> shells;
    int shell = 0;
    LPARAM next_tag = 1;

    // Markdown
    std::vector<MdRun> md_runs;
    std::vector<MdBox> md_boxes;
    float md_h = 0, md_w = 0;
    unsigned md_ver = 0;
    Doc* md_doc = nullptr;

    // the text as it was drawn, DIP
    struct { float x = 0, y = 0, w = 0, h = 0, tx = 0, tw = 0; int cols = 1; } pg;
    float cw = 8, lh = 22;              // a cell of the text
    std::wstring sel_text[3];           // of the bottom row: long, middle, short
    unsigned sel_ver = 0;
    TextCaret sel_c;

    // --- ta_ui.cpp ---
    bool init(HWND h, float sc, int w, int hh);
    void make_fonts();
    std::vector<std::wstring> mono;     // the fonts with equal cells that Windows has, the usual ones first
    std::vector<Font*> spare[2];        // for characters the font has not: of the text, of the console
    void list_fonts();
    std::wstring con_family() const;
    void sym(bool console, float x, float y, float h, const std::wstring& s, uint32_t cp, uint32_t c);   // one character
    void make_pics();
    void apply_theme();
    void device(ID3D11Device* d, ID3D11DeviceContext* c);
    void frame();
    float W() const { return static_cast<float>(r.width()) / scale; }
    float H() const { return static_cast<float>(r.height()) / scale; }
    void rr(float x, float y, float w, float h, float rad, uint32_t c) { r.fill_round_rect(x * scale, y * scale, w * scale, h * scale, rad * scale, c); }
    void line(float x, float y, float w, float h, uint32_t c);
    void stroke(float x, float y, float w, float h, float rad, float t, uint32_t c);
    void clip(float x, float y, float w, float h) { r.set_clip(x * scale, y * scale, w * scale, h * scale); }
    float tw(int font, const std::wstring& s) { return f[font] ? f[font]->measure(s.c_str(), static_cast<int>(s.size())) / scale : 0.0f; }
    float txt(int font, float x, float y, float h, const std::wstring& s, uint32_t c, float max_w = 0);
    void mid(int font, float x, float y, float w, float h, const std::wstring& s, uint32_t c);
    void glyph(int font, float x, float y, float w, float h, wchar_t g, uint32_t c);
    void pic(int p, float x, float y, float w, float h, uint32_t c);
    void plate(float x, float y, float w, float h, float rad, bool dialog = false);
    bool spot(float x, float y, float w, float h, int id, int arg = 0, const std::wstring& tip = L"", bool off = false, LPCWSTR cur_ = nullptr);   // true: under the mouse
    bool button(float x, float y, float w, float h, float rad, int id, int arg, const std::wstring& tip, bool on = false, bool off = false);
    void draw_header();
    void draw_tabs();
    void draw_side();
    void draw_foot();
    void draw_empty(float x, float y, float w, float h);
    void draw_recent(float x, float y, float w, float bottom);
    void draw_tip();
    float side_w() const;
    float con_h() const;
    std::wstring dir_of(const Doc& d) const;

    // --- ta_editor.cpp ---
    Doc* doc() { return cur >= 0 && cur < static_cast<int>(docs.size()) ? docs[static_cast<size_t>(cur)].get() : nullptr; }
    bool wraps(const Doc& d) const { return set.wrap && d.t.lines.size() < 400000 && d.used < (48u << 20); }
    void draw_page(float x, float y, float w, float h);
    void draw_text(Doc& d);
    void draw_mini(Doc& d, float x, float y, float w, float h);
    void lay_rows(Doc& d);
    int row_count(Doc& d) { return wraps(d) ? d.rows.back() : static_cast<int>(d.t.lines.size()); }
    int row_line(Doc& d, int row) const;
    int row_of(Doc& d, TextPos p);
    void breaks(const std::wstring& s, std::vector<int>& at) const;   // where the rows of a line begin
    uint8_t syn_at(Doc& d, int l);
    void tokens(Doc& d, int l, std::vector<SynSpan>& out);
    TextPos pos_at(Doc& d, float x, float y);
    void show_caret(bool center = false);
    void clamp_scroll(Doc& d);
    bool bracket_pair(Doc& d, TextPos& a, TextPos& b);
    void edited(bool changed, bool one = false);   // after a command on the open text; one: it ends at the caret, nothing below that line changed
    std::thread draft_job;              // writes drafts: half a second for 4 MB, too long for the window
    std::atomic<bool> draft_busy{false};
    void draft_gone(const std::wstring& key);
    void draft_wait();                  // before anything else touches the folder of drafts
    ~App() { draft_wait(); }
    void command(int c);
    bool text_key(WPARAM vk, bool ctrl, bool shift, bool alt);
    void find_run();
    void find_go(int step);
    void find_near();
    void replace_one();
    void replace_all();
    void goto_line();
    void copy(bool cut);
    void paste();
    void count_sel(Doc& d);

    // --- ta_panels.cpp ---
    void draw_find(float x, float& y, float w);
    void draw_strip(Doc& d, float x, float& y, float w);
    void draw_plate(float x, float y, float w, float h);
    float field(float x, float y, float w, TextDoc& t, int fo, const wchar_t* hint);
    void open_menu(int id, int arg, std::vector<MenuItem> items, float x, float y, bool right = false, float top = -1);
    void close_menu() { menu.clear(); menu_id = 0; menu_at = -1; need_frame = true; }
    void draw_menu();
    void draw_ask();
    void draw_settings();
    void draw_keys();
    void set_click(int id, int arg, const Hit& h);
    void question(Ask a);
    void ask_press(int i);
    void open_find(bool replace);
    void ask_open();
    void ask_save();
    void file_menu(float x, float y);

    // --- ta_files.cpp ---
    bool load(Doc& d, const std::wstring& path, std::wstring& err);
    void set_text(Doc& d, const std::wstring& text);
    bool open(const std::wstring& path, bool quiet = false);
    void fresh();
    void go(int i);
    bool save(Doc& d, bool force = false, bool unlock = false);   // unlock: also over a file marked read-only
    bool save_as(Doc& d);
    void save_all();
    void close(int i, bool sure = false);
    void close_others();
    void reopen();
    void choose_open();
    void check_disk();
    bool grow(Doc& d);                  // takes what was added to the end of the file
    void reload(Doc& d);
    void compare(Doc& d);
    void save_drafts();
    bool may_close();
    void load_settings();
    void save_settings();
    void save_session();
    void restore_session();
    void add_recent(const std::wstring& path);
    void associate();
    void show_in_folder(const Doc& d);

    // --- ta_console.cpp ---
    void draw_console(float x, float y, float w, float h);
    void con_toggle(bool key);
    void con_new();
    void con_close(int i);
    void con_cd();
    void con_message(WPARAM w, LPARAM tag);
    bool con_key(WPARAM vk, bool ctrl, bool shift, bool alt);
    void con_char(wchar_t c);
    bool con_cell(float x, float y, int64_t& line_, int& col);
    std::wstring con_dir();
    float con_x = 0, con_y = 0, con_cw = 8, con_lh = 19;   // where its cells are, DIP
    int con_cols = 80, con_rows = 10;
    wchar_t con_high = 0, high = 0;

    // --- ta_md.cpp ---
    void draw_md(Doc& d, float x, float y, float w, float h);
    void lay_md(Doc& d, float w);

    // --- ta_input.cpp ---
    LRESULT hit_test(int px, int py);
    void mouse_move(int px, int py);
    void mouse_leave();
    void mouse_down(int px, int py, bool twice);
    void mouse_up(int px, int py);
    void right_up(int px, int py);
    void middle_up(int px, int py);
    void wheel(float d, int px, int py, bool ctrl, bool side);
    void press(const Hit& h);
    bool key(WPARAM vk, bool ctrl, bool shift, bool alt);
    void chr(wchar_t c);
    void timer(UINT_PTR id);
    LPCWSTR cursor() const;
    void zoom(int d);
    void slide(int which, float x);
    TextDoc* the_field() { return focus == FO_FIND ? &fq : focus == FO_REPL ? &fr : focus == FO_GOTO ? &fg : nullptr; }
    void field_changed();
    void switch_side();
    float slide_x = 0, slide_w = 1;     // of the sliders, noted while drawing
    void redraw() { need_frame = true; }
};
extern App g_app;

inline uint32_t alpha(uint32_t c, uint32_t a) { return (c & 0x00FFFFFFu) | (a << 24); }
std::wstring file_name(const std::wstring& path);
std::wstring file_dir(const std::wstring& path);
std::wstring clip_get(HWND h);
void clip_set(HWND h, const std::wstring& s);
extern const wchar_t* const kSchemes[9];
void scheme_colors(const std::wstring& name, bool dark, Look& k);   // ta_theme.cpp
bool draw_cell_glyph(Renderer& r, char32_t ch, float x, float y, float w, float h, uint32_t color, float line);   // ta_cells.cpp, pixels
int char_cells(const std::wstring& s, size_t i, int col);           // how many cells s[i] takes when it stands at `col`
int run_checks(HINSTANCE hi, const std::wstring& out);              // ta_check.cpp
int run_session(HINSTANCE hi, const std::wstring& out, const std::wstring& how);
int run_measure(HINSTANCE hi, const std::wstring& out, const std::wstring& how);
int run_shot(HINSTANCE hi, const std::wstring& out, const std::wstring& look);
HWND make_window(HINSTANCE hi);
void window_ready(bool on);
extern std::wstring* g_test_clip;     // checks: in place of the clipboard
extern std::wstring* g_test_path;     // ... and of the answer in the Save as dialog
