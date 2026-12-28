// vt.h - terminal screen model and VT/ANSI parser for the built-in console (ConPTY output).
// No window or renderer dependencies: feed() takes the UTF-8 bytes the pseudo console writes, the screen keeps
// cells (character + colors + attributes), the cursor, a scrollback history and the alternate screen.
// Supported: C0 controls, ESC 7/8/D/E/M/c, charsets ( 0 / ( B, CSI cursor movement (A-H, a, d, e, f, `),
// erase (J, K, X), insert / delete (@, P, L, M), scroll (S, T), margins (r), save / restore (s, u),
// SGR (16 / 256 / truecolor, bold, dim, italic, underline, inverse, hidden, strike), modes (IRM, ?1 DECCKM,
// ?7 DECAWM, ?25 DECTCEM, ?47 / ?1047 / ?1049 alternate screen, ?1048, ?2004 bracketed paste), DSR / DA replies,
// OSC 0 / 2 (title), OSC 7 and OSC 9;9 (working folder), OSC 1337 File= (iTerm2 inline images, see VtImage).
// Unknown sequences are consumed and ignored.
#pragma once
#include <stdint.h>
#include <algorithm>
#include <deque>
#include <memory>
#include <string>
#include <vector>

#include "term_api.h"

// Cell colors: 0 = default; VT_IDX | n = palette entry n (0..255); VT_RGB | 0xRRGGBB = truecolor.
constexpr uint32_t VT_IDX = 0x01000000u;
constexpr uint32_t VT_RGB = 0x02000000u;

enum VtAttr : uint8_t {
    VT_BOLD = 1, VT_DIM = 2, VT_ITALIC = 4, VT_UNDERLINE = 8, VT_INVERSE = 16, VT_HIDDEN = 32, VT_STRIKE = 64,
};

struct VtCell {
    char32_t ch = U' ';      // 0: right half of a wide character
    uint32_t fg = 0, bg = 0;
    uint8_t attr = 0;
};

struct VtLine {
    std::vector<VtCell> cells;
    bool wrapped = false;    // the text continues on the next line (soft wrap)
};

// An inline image (iTerm2 protocol: OSC 1337 ; File=inline=1;width=..;height=.. : <base64> BEL) placed on the main
// screen with its top left corner at the cursor. It covers cols x rows cells and moves with the text (scrolls into
// the history, goes away when its lines leave the history or are erased by ED). The cursor does not move: behind
// ConPTY the console host keeps its own cursor and knows nothing of the image, so moving ours would put the two
// out of step (programs such as fastfetch move the cursor themselves when they know the image's height).
struct VtImage {
    uint64_t id = 0;              // unique within the screen (texture cache key)
    int64_t line = 0;             // serial (dropped() + line index) of the top row
    int col = 0, cols = 1, rows = 1;
    int px_w = 0, px_h = 0;       // pixel size read from the file header; 0 when the format is not known
    bool keep_aspect = true;      // fit inside the cells (preserveAspectRatio=1), else stretch to them
    std::shared_ptr<const std::string> data;   // the file (PNG, JPEG, GIF, BMP, ...)
};

// Pixel size of a PNG, GIF, BMP or JPEG file from its header; false for other data.
TERM_API bool vt_image_size(const std::string& file, int& w, int& h);
// Standard base64 (padding and whitespace allowed); false on other characters.
TERM_API bool vt_base64_decode(const char* s, size_t n, std::string& out);

class VtScreen {
public:
    TERM_API explicit VtScreen(int cols = 80, int rows = 24);
    TERM_API void reset(int cols, int rows);       // RIS: everything back to the initial state, history cleared
    TERM_API void resize(int cols, int rows);      // keeps the content (no reflow); lines pushed out go to the history
    TERM_API void feed(const char* data, size_t n);   // UTF-8 bytes from the pseudo console
    void feed(const std::string& s) { feed(s.data(), s.size()); }
    TERM_API std::string take_responses();         // replies the program asked for (DSR, DA): write them to its input

    int cols() const { return cols_; }
    int rows() const { return rows_; }
    int cursor_x() const { return cx_; }  // 0-based, < cols()
    int cursor_y() const { return cy_; }  // 0-based row of the visible screen
    bool cursor_visible() const { return cursor_on_; }
    bool alt_screen() const { return alt_; }
    bool app_cursor() const { return app_cursor_; }
    bool bracketed_paste() const { return bracketed_paste_; }
    const std::wstring& title() const { return title_; }
    const std::wstring& cwd() const { return cwd_; }   // from OSC 7 / OSC 9;9, empty when never reported
    uint64_t generation() const { return gen_; }       // changes whenever the content does

    // Lines: the history (main screen only) followed by the visible rows. total_lines() = history_size() + rows().
    int history_size() const { return alt_ ? 0 : static_cast<int>(history_.size()); }
    int total_lines() const { return history_size() + rows_; }
    const VtLine& line(int index) const {   // 0 <= index < total_lines()
        const int h = history_size();
        if (index < h) return history_[static_cast<size_t>(std::max(0, index))];
        return screen()[static_cast<size_t>(std::min(rows_ - 1, index - h))];
    }
    const VtLine& row(int y) const { return screen()[static_cast<size_t>(y)]; }
    // Lines ever dropped from the front of the history (line serial = dropped + index; lets the caller keep a
    // scrolled-back view or a selection on the same text while new output arrives).
    int64_t dropped() const { return dropped_; }
    void set_history_limit(int lines) { history_limit_ = lines < 0 ? 0 : lines; }

    // Inline images of the main screen, oldest first. Their size in cells comes from the cell size in pixels
    // (set by the renderer; 8 x 16 until then) when the sequence gives it in pixels, percent or "auto".
    const std::vector<VtImage>& images() const { return images_; }
    void set_cell_pixels(int w, int h) { cell_w_ = w > 0 ? w : 8; cell_h_ = h > 0 ? h : 16; }

    // Text of the cells from (l0, c0) to (l1, c1) inclusive, in total_lines() coordinates; soft-wrapped lines are
    // joined, other line ends become "\r\n"; trailing blanks of a line are dropped.
    TERM_API std::wstring text(int l0, int c0, int l1, int c1) const;
    TERM_API std::wstring row_text(int y) const;   // one visible row without trailing blanks (tests)

private:
    struct Cursor {
        int x = 0, y = 0;
        uint32_t fg = 0, bg = 0;
        uint8_t attr = 0;
        bool pending_wrap = false;
        bool g0_lines = false;
        bool origin = false;
    };
    enum State { GROUND, ESC, ESC_INTER, CSI, OSC, OSC_ESC, STR, STR_ESC };

    std::vector<VtLine>& screen() { return alt_ ? alt_lines_ : lines_; }
    const std::vector<VtLine>& screen() const { return alt_ ? alt_lines_ : lines_; }
    VtLine blank_line() const;
    VtCell blank_cell() const;
    void put_char(char32_t ch);
    void control(unsigned char c);
    void esc_dispatch(unsigned char final);
    void csi_dispatch(unsigned char final);
    void feed_ground(unsigned char b);
    void feed_esc(unsigned char b);
    void feed_esc_inter(unsigned char b);
    void feed_csi(unsigned char b);
    size_t feed_osc_text(const char* data, size_t i, size_t n);
    void start_csi();
    void soft_reset();
    void erase_display(int mode);
    void insert_blanks(int k);
    void delete_chars(int k);
    void tab_back(int n);
    void status_report(int what, int rows_top);
    void osc_dispatch();
    void sgr();
    void set_mode(bool priv, int mode, bool on);
    void linefeed();
    void reverse_index();
    void scroll_up(int top, int bottom, int n, bool to_history = true);   // rows [top, bottom]; lines leave at the top
    void scroll_down(int top, int bottom, int n);
    void erase_cells(int y, int x0, int x1);       // [x0, x1)
    void move_to(int x, int y);                    // clamps; origin mode handled by the caller
    void set_alt(bool on, bool save_cursor, bool clear);
    int param(size_t i, int def) const;            // 0 / missing -> def
    void add_image(const std::string& args, const char* b64, size_t n);
    void erase_images(int64_t first, int64_t last);   // images with a row in [first, last] (serials)
    void prune_images();                           // drops images whose lines left the history; caps the memory
    void touch() { ++gen_; }

    int cols_ = 80, rows_ = 24;
    std::vector<VtLine> lines_, alt_lines_;
    std::deque<VtLine> history_;
    int history_limit_ = 5000;
    int64_t dropped_ = 0;
    bool alt_ = false;
    int cx_ = 0, cy_ = 0;
    uint32_t fg_ = 0, bg_ = 0;
    uint8_t attr_ = 0;
    bool pending_wrap_ = false;
    bool g0_lines_ = false;        // DEC special graphics in G0 (line drawing)
    bool autowrap_ = true, insert_ = false, origin_ = false, cursor_on_ = true, app_cursor_ = false;
    bool bracketed_paste_ = false, newline_mode_ = false;
    int top_ = 0, bottom_ = 23;    // scroll margins (inclusive)
    Cursor saved_, saved_alt_;
    std::vector<uint8_t> tabs_;
    char32_t last_char_ = U' ';
    std::wstring title_, cwd_;
    std::string responses_;
    uint64_t gen_ = 0;
    std::vector<VtImage> images_;
    uint64_t next_image_ = 1;
    int cell_w_ = 8, cell_h_ = 16;

    // parser
    State state_ = GROUND;
    std::vector<int> params_;
    std::vector<bool> subparam_;   // params_[i] followed a ':' (SGR 38:2:...)
    bool param_started_ = false;
    char priv_ = 0;                // '?', '>', '<', '=' prefix of a CSI
    std::string inter_;            // intermediate bytes (0x20-0x2F)
    std::string osc_;
    bool osc_full_ = false;        // an OSC longer than the limit: dropped when it ends
    // UTF-8 decoder
    uint32_t u8_cp_ = 0;
    int u8_need_ = 0;
};

// Width of a character in cells: 0 combining / zero width, 2 East Asian wide and emoji, else 1.
TERM_API int vt_char_width(char32_t ch);
// Resolves a cell color: 0 -> def, palette entries from pal16 (0..15), the xterm 6x6x6 cube and grey ramp,
// truecolor as is. Returns 0xFFRRGGBB.
inline uint32_t vt_resolve_color(uint32_t c, uint32_t def, const uint32_t pal16[16]) {
    if (c == 0) return def;
    if ((c & 0xFF000000u) == VT_RGB) return 0xFF000000u | (c & 0xFFFFFFu);
    const uint32_t n = c & 0xFFu;
    if (n < 16) return pal16[n];
    if (n < 232) {
        const uint32_t k = n - 16;
        auto lv = [](uint32_t v) { return v ? 55u + v * 40u : 0u; };
        return 0xFF000000u | (lv(k / 36) << 16) | (lv((k / 6) % 6) << 8) | lv(k % 6);
    }
    const uint32_t g = 8u + (n - 232u) * 10u;
    return 0xFF000000u | (g << 16) | (g << 8) | g;
}
// Escape sequence for a key that does not produce a character (arrows, Home / End, Insert / Delete, Page Up /
// Down, F1-F12, Shift+Tab); empty for other keys. vk: Windows virtual key code.
TERM_API std::string vt_key_sequence(unsigned vk, bool ctrl, bool shift, bool alt, bool app_cursor);
// Clipboard text for the terminal: CRLF / LF -> CR; inside bracketed paste mode wrapped in ESC[200~ ... ESC[201~
// (and any ESC[201~ in the text removed). UTF-8.
TERM_API std::string vt_paste_bytes(const std::wstring& text, bool bracketed);
