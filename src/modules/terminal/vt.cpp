// vt.cpp - terminal screen model and VT/ANSI parser (see vt.h).
#include "vt.h"
#include <stdio.h>
#include <algorithm>
#include <cmath>
#include <utility>

namespace {

void append_utf8(std::string& out, char32_t cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

void append_wide(std::wstring& out, char32_t cp) {
    if (cp >= 0x10000) {
        cp -= 0x10000;
        out.push_back(static_cast<wchar_t>(0xD800 + (cp >> 10)));
        out.push_back(static_cast<wchar_t>(0xDC00 + (cp & 0x3FF)));
    } else {
        out.push_back(static_cast<wchar_t>(cp));
    }
}

std::wstring utf8_to_wide(const std::string& s) {
    std::wstring out;
    size_t i = 0;
    while (i < s.size()) {
        const unsigned char b = static_cast<unsigned char>(s[i]);
        char32_t cp = 0xFFFD;
        int need = 0;
        if (b < 0x80) cp = b;
        else if ((b & 0xE0) == 0xC0) cp = b & 0x1F, need = 1;
        else if ((b & 0xF0) == 0xE0) cp = b & 0x0F, need = 2;
        else if ((b & 0xF8) == 0xF0) cp = b & 0x07, need = 3;
        ++i;
        bool ok = true;
        for (int k = 0; k < need; ++k, ++i) {
            if (i >= s.size() || (static_cast<unsigned char>(s[i]) & 0xC0) != 0x80) {
                ok = false;
                break;
            }
            cp = (cp << 6) | (static_cast<unsigned char>(s[i]) & 0x3F);
        }
        append_wide(out, ok ? cp : 0xFFFD);
    }
    return out;
}

int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// DEC special graphics (ESC ( 0): ` a ... ~ -> box drawing and symbols.
char32_t dec_graphics(char32_t ch) {
    static const char32_t kMap[31] = {
        0x25C6, 0x2592, 0x2409, 0x240C, 0x240D, 0x240A, 0x00B0, 0x00B1, 0x2424, 0x240B, 0x2518,
        0x2510, 0x250C, 0x2514, 0x253C, 0x23BA, 0x23BB, 0x2500, 0x23BC, 0x23BD, 0x251C, 0x2524,
        0x2534, 0x252C, 0x2502, 0x2264, 0x2265, 0x03C0, 0x2260, 0x00A3, 0x00B7,
    };
    if (ch >= 0x60 && ch <= 0x7E) return kMap[ch - 0x60];
    return ch;
}

constexpr size_t kOscMax = 4096;                      // ordinary OSC strings
constexpr size_t kImageOscMax = 48u * 1024u * 1024u;   // OSC 1337 File= (base64 of the file)
constexpr size_t kImagesMaxBytes = 96u * 1024u * 1024u;
constexpr size_t kImagesMaxCount = 128;

uint32_t be32(const std::string& f, size_t o) {
    return (static_cast<uint32_t>(static_cast<unsigned char>(f[o])) << 24) |
           (static_cast<uint32_t>(static_cast<unsigned char>(f[o + 1])) << 16) |
           (static_cast<uint32_t>(static_cast<unsigned char>(f[o + 2])) << 8) |
           static_cast<uint32_t>(static_cast<unsigned char>(f[o + 3]));
}
uint32_t le16(const std::string& f, size_t o) {
    return static_cast<uint32_t>(static_cast<unsigned char>(f[o])) |
           (static_cast<uint32_t>(static_cast<unsigned char>(f[o + 1])) << 8);
}

// "25" cells, "200px" pixels, "50%" of the screen, "auto" / empty: from the image. Returns pixels, 0 = auto.
double image_extent(const std::string& v, int cell, int screen_cells) {
    if (v.empty() || v == "auto") return 0.0;
    char* end = nullptr;
    const double n = strtod(v.c_str(), &end);
    if (!(n > 0.0) || n > 100000.0) return 0.0;
    const std::string unit = end ? std::string(end) : std::string();
    if (unit == "px") return n;
    if (unit == "%") return std::min(n, 100.0) / 100.0 * screen_cells * cell;
    return n * cell;
}

}  // namespace

bool vt_image_size(const std::string& f, int& w, int& h) {
    w = h = 0;
    if (f.size() >= 24 && f.compare(0, 8, "\x89PNG\r\n\x1a\n") == 0 && f.compare(12, 4, "IHDR") == 0) {
        w = static_cast<int>(be32(f, 16));
        h = static_cast<int>(be32(f, 20));
    } else if (f.size() >= 10 && (f.compare(0, 6, "GIF87a") == 0 || f.compare(0, 6, "GIF89a") == 0)) {
        w = static_cast<int>(le16(f, 6));
        h = static_cast<int>(le16(f, 8));
    } else if (f.size() >= 26 && f[0] == 'B' && f[1] == 'M') {
        w = static_cast<int>(le16(f, 18) | (le16(f, 20) << 16));
        h = static_cast<int>(le16(f, 22) | (le16(f, 24) << 16));
        h = std::abs(h);   // negative: top-down rows
    } else if (f.size() >= 4 && static_cast<unsigned char>(f[0]) == 0xFF && static_cast<unsigned char>(f[1]) == 0xD8) {
        size_t o = 2;
        while (o + 9 < f.size()) {
            if (static_cast<unsigned char>(f[o]) != 0xFF) return false;
            const unsigned m = static_cast<unsigned char>(f[o + 1]);
            if (m == 0xFF) {   // fill byte
                ++o;
                continue;
            }
            if (m == 0xD8 || m == 0x01 || (m >= 0xD0 && m <= 0xD7)) {   // markers without a length
                o += 2;
                continue;
            }
            const size_t len = (static_cast<size_t>(static_cast<unsigned char>(f[o + 2])) << 8) |
                               static_cast<unsigned char>(f[o + 3]);
            if (m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) {   // SOFn
                h = static_cast<int>((static_cast<unsigned>(static_cast<unsigned char>(f[o + 5])) << 8) |
                                     static_cast<unsigned char>(f[o + 6]));
                w = static_cast<int>((static_cast<unsigned>(static_cast<unsigned char>(f[o + 7])) << 8) |
                                     static_cast<unsigned char>(f[o + 8]));
                break;
            }
            if (len < 2) return false;
            o += 2 + len;
        }
    }
    if (w <= 0 || h <= 0 || w > 1000000 || h > 1000000) {
        w = h = 0;
        return false;
    }
    return true;
}

bool vt_base64_decode(const char* s, size_t n, std::string& out) {
    out.clear();
    out.reserve(n / 4 * 3);
    uint32_t acc = 0;
    int bits = 0;
    for (size_t i = 0; i < n; ++i) {
        const char c = s[i];
        int v;
        if (c >= 'A' && c <= 'Z') v = c - 'A';
        else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
        else if (c >= '0' && c <= '9') v = c - '0' + 52;
        else if (c == '+' || c == '-') v = 62;
        else if (c == '/' || c == '_') v = 63;
        else if (c == '=') break;
        else if (c == ' ' || c == '\r' || c == '\n' || c == '\t') continue;
        else return false;
        acc = (acc << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<char>((acc >> bits) & 0xFFu));
        }
    }
    return true;
}

int vt_char_width(char32_t ch) {
    struct Range {
        char32_t a, b;
    };
    static const Range kZero[] = {
        {0x0300, 0x036F}, {0x0483, 0x0489}, {0x0591, 0x05BD}, {0x0610, 0x061A}, {0x064B, 0x065F},
        {0x1AB0, 0x1AFF}, {0x1DC0, 0x1DFF}, {0x200B, 0x200F}, {0x20D0, 0x20FF}, {0xFE00, 0xFE0F},
        {0xFE20, 0xFE2F}, {0xE0100, 0xE01EF},
    };
    static const Range kWide[] = {
        {0x1100, 0x115F},   {0x2E80, 0x303E},   {0x3041, 0x33FF},   {0x3400, 0x4DBF},   {0x4E00, 0x9FFF},
        {0xA000, 0xA4CF},   {0xAC00, 0xD7A3},   {0xF900, 0xFAFF},   {0xFE30, 0xFE4F},   {0xFF00, 0xFF60},
        {0xFFE0, 0xFFE6},   {0x1F300, 0x1F64F}, {0x1F680, 0x1F6FF}, {0x1F900, 0x1F9FF}, {0x20000, 0x2FFFD},
        {0x30000, 0x3FFFD},
    };
    if (ch < 0x300) return 1;
    for (const Range& r : kZero) {
        if (ch >= r.a && ch <= r.b) return 0;
    }
    for (const Range& r : kWide) {
        if (ch >= r.a && ch <= r.b) return 2;
    }
    return 1;
}

std::string vt_key_sequence(unsigned vk, bool ctrl, bool shift, bool alt, bool app_cursor) {
    const int m = 1 + (shift ? 1 : 0) + (alt ? 2 : 0) + (ctrl ? 4 : 0);
    char buf[32];
    auto letter = [&](char x) -> std::string {
        if (m > 1) {
            snprintf(buf, sizeof(buf), "\x1b[1;%d%c", m, x);
            return buf;
        }
        snprintf(buf, sizeof(buf), app_cursor ? "\x1bO%c" : "\x1b[%c", x);
        return buf;
    };
    auto tilde = [&](int n) -> std::string {
        if (m > 1) snprintf(buf, sizeof(buf), "\x1b[%d;%d~", n, m);
        else snprintf(buf, sizeof(buf), "\x1b[%d~", n);
        return buf;
    };
    auto ss3 = [&](char x) -> std::string {   // F1-F4
        if (m > 1) {
            snprintf(buf, sizeof(buf), "\x1b[1;%d%c", m, x);
            return buf;
        }
        snprintf(buf, sizeof(buf), "\x1bO%c", x);
        return buf;
    };
    switch (vk) {
    case 0x26: return letter('A');   // VK_UP
    case 0x28: return letter('B');   // VK_DOWN
    case 0x27: return letter('C');   // VK_RIGHT
    case 0x25: return letter('D');   // VK_LEFT
    case 0x24: return letter('H');   // VK_HOME
    case 0x23: return letter('F');   // VK_END
    case 0x2D: return tilde(2);      // VK_INSERT
    case 0x2E: return tilde(3);      // VK_DELETE
    case 0x21: return tilde(5);      // VK_PRIOR
    case 0x22: return tilde(6);      // VK_NEXT
    case 0x70: return ss3('P');      // F1
    case 0x71: return ss3('Q');
    case 0x72: return ss3('R');
    case 0x73: return ss3('S');
    case 0x74: return tilde(15);     // F5
    case 0x75: return tilde(17);
    case 0x76: return tilde(18);
    case 0x77: return tilde(19);
    case 0x78: return tilde(20);
    case 0x79: return tilde(21);
    case 0x7A: return tilde(23);
    case 0x7B: return tilde(24);     // F12
    case 0x09: return (shift && !ctrl && !alt) ? std::string("\x1b[Z") : std::string();   // Shift+Tab
    default: return std::string();
    }
}

std::string vt_paste_bytes(const std::wstring& text, bool bracketed) {
    std::string body;
    for (size_t i = 0; i < text.size(); ++i) {
        char32_t cp = static_cast<char32_t>(text[i]);
        if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < text.size() && text[i + 1] >= 0xDC00 && text[i + 1] <= 0xDFFF) {
            cp = 0x10000 + ((cp - 0xD800) << 10) + (static_cast<char32_t>(text[i + 1]) - 0xDC00);
            ++i;
        }
        if (cp == U'\r') {
            if (i + 1 < text.size() && text[i + 1] == L'\n') ++i;
            body.push_back('\r');
        } else if (cp == U'\n') {
            body.push_back('\r');
        } else {
            append_utf8(body, cp);
        }
    }
    if (!bracketed) return body;
    const std::string end = "\x1b[201~";
    for (size_t p = body.find(end); p != std::string::npos; p = body.find(end, p)) body.erase(p, end.size());
    return "\x1b[200~" + body + end;
}

// --- VtScreen ---

VtScreen::VtScreen(int cols, int rows) { reset(cols, rows); }

VtCell VtScreen::blank_cell() const {
    VtCell c;
    c.bg = bg_;
    return c;
}

VtLine VtScreen::blank_line() const {
    VtLine l;
    l.cells.assign(static_cast<size_t>(cols_), blank_cell());
    return l;
}

void VtScreen::reset(int cols, int rows) {
    cols_ = std::max(1, cols);
    rows_ = std::max(1, rows);
    fg_ = bg_ = 0;
    attr_ = 0;
    lines_.assign(static_cast<size_t>(rows_), blank_line());
    alt_lines_.clear();
    dropped_ += static_cast<int64_t>(history_.size());
    history_.clear();
    alt_ = false;
    cx_ = cy_ = 0;
    pending_wrap_ = false;
    g0_lines_ = false;
    autowrap_ = true;
    insert_ = origin_ = app_cursor_ = bracketed_paste_ = newline_mode_ = false;
    cursor_on_ = true;
    top_ = 0;
    bottom_ = rows_ - 1;
    saved_ = saved_alt_ = Cursor();
    tabs_.assign(static_cast<size_t>(cols_), 0);
    for (int x = 8; x < cols_; x += 8) tabs_[static_cast<size_t>(x)] = 1;
    last_char_ = U' ';
    title_.clear();
    images_.clear();
    state_ = GROUND;
    u8_need_ = 0;
    touch();
}

void VtScreen::resize(int cols, int rows) {
    cols = std::max(1, cols);
    rows = std::max(1, rows);
    if (cols == cols_ && rows == rows_) return;
    VtCell plain;   // new cells: default colors
    auto fit = [&](std::vector<VtLine>& lines, int& cursor_y, bool to_history) {
        if (lines.empty()) return;
        for (VtLine& l : lines) {
            l.cells.resize(static_cast<size_t>(cols), plain);
            if (!l.cells.empty() && l.cells.back().ch == 0) l.cells.back().ch = U' ';   // cut wide character
        }
        if (rows < static_cast<int>(lines.size())) {
            const int drop = std::max(0, std::min(cursor_y + 1 - rows, static_cast<int>(lines.size()) - rows));
            for (int i = 0; i < drop; ++i) {
                if (to_history && history_limit_ > 0) {
                    history_.push_back(std::move(lines[static_cast<size_t>(i)]));
                    if (static_cast<int>(history_.size()) > history_limit_) {
                        history_.pop_front();
                        ++dropped_;
                    }
                }
            }
            lines.erase(lines.begin(), lines.begin() + drop);
            lines.resize(static_cast<size_t>(rows));
            cursor_y -= drop;
        } else {
            VtLine bl;
            bl.cells.assign(static_cast<size_t>(cols), plain);
            lines.resize(static_cast<size_t>(rows), bl);
        }
        cursor_y = std::min(std::max(cursor_y, 0), rows - 1);
    };
    if (alt_) {
        fit(alt_lines_, cy_, false);
        fit(lines_, saved_alt_.y, true);
    } else {
        fit(lines_, cy_, true);
    }
    cols_ = cols;
    rows_ = rows;
    cx_ = std::min(cx_, cols_ - 1);
    pending_wrap_ = false;
    top_ = 0;
    bottom_ = rows_ - 1;
    prune_images();
    tabs_.assign(static_cast<size_t>(cols_), 0);
    for (int x = 8; x < cols_; x += 8) tabs_[static_cast<size_t>(x)] = 1;
    touch();
}

std::string VtScreen::take_responses() {
    std::string r;
    r.swap(responses_);
    return r;
}

std::wstring VtScreen::row_text(int y) const {
    std::wstring out;
    if (y < 0 || y >= rows_) return out;
    for (const VtCell& c : screen()[static_cast<size_t>(y)].cells) {
        if (c.ch) append_wide(out, c.ch);
    }
    while (!out.empty() && out.back() == L' ') out.pop_back();
    return out;
}

std::wstring VtScreen::text(int l0, int c0, int l1, int c1) const {
    std::wstring out;
    const int total = total_lines();
    if (l0 > l1 || (l0 == l1 && c0 > c1)) {
        std::swap(l0, l1);
        std::swap(c0, c1);
    }
    l0 = std::max(0, l0);
    l1 = std::min(total - 1, l1);
    for (int L = l0; L <= l1; ++L) {
        const VtLine& ln = line(L);
        const int n = static_cast<int>(ln.cells.size());
        const int a = L == l0 ? std::max(0, c0) : 0;
        const int b = L == l1 ? std::min(n - 1, c1) : n - 1;
        std::wstring seg;
        for (int x = a; x <= b; ++x) {
            const char32_t ch = ln.cells[static_cast<size_t>(x)].ch;
            if (ch) append_wide(seg, ch);
        }
        const bool joined = ln.wrapped && L < l1;
        if (!joined) {
            while (!seg.empty() && seg.back() == L' ') seg.pop_back();
        }
        out += seg;
        if (L < l1 && !joined) out += L"\r\n";
    }
    return out;
}

// GROUND: a control, printable ASCII, or the first byte of a UTF-8 sequence.
void VtScreen::feed_ground(unsigned char b) {
    if (b < 0x20 || b == 0x7F) {
        control(b);
    } else if (b < 0x80) {
        put_char(b);
    } else if ((b & 0xE0) == 0xC0) {
        u8_cp_ = b & 0x1Fu;
        u8_need_ = 1;
    } else if ((b & 0xF0) == 0xE0) {
        u8_cp_ = b & 0x0Fu;
        u8_need_ = 2;
    } else if ((b & 0xF8) == 0xF0) {
        u8_cp_ = b & 0x07u;
        u8_need_ = 3;
    } else {
        put_char(0xFFFD);
    }
}

// ESC seen: the kind of sequence that follows.
void VtScreen::feed_esc(unsigned char b) {
    if (b == 0x1B) {
        inter_.clear();
    } else if (b < 0x20) {
        control(b);
    } else if (b >= 0x20 && b <= 0x2F) {
        inter_.push_back(static_cast<char>(b));
        state_ = ESC_INTER;
    } else if (b == '[') {
        start_csi();
    } else if (b == ']') {
        osc_.clear();
        osc_full_ = false;
        state_ = OSC;
    } else if (b == 'P' || b == 'X' || b == '^' || b == '_') {
        state_ = STR;
    } else {
        state_ = GROUND;
        esc_dispatch(b);
    }
}

void VtScreen::start_csi() {
    params_.clear();
    subparam_.clear();
    param_started_ = false;
    priv_ = 0;
    inter_.clear();
    state_ = CSI;
}

// ESC and intermediate bytes: more of them, or the final byte.
void VtScreen::feed_esc_inter(unsigned char b) {
    if (b >= 0x20 && b <= 0x2F) {
        inter_.push_back(static_cast<char>(b));
    } else if (b == 0x1B) {
        state_ = ESC;
        inter_.clear();
    } else if (b < 0x20) {
        control(b);
    } else {
        state_ = GROUND;
        esc_dispatch(b);
    }
}

// Inside a CSI: parameters, a private prefix, intermediates, then the final byte.
void VtScreen::feed_csi(unsigned char b) {
    if (b == 0x1B) {
        state_ = ESC;
        inter_.clear();
    } else if (b < 0x20) {
        control(b);
    } else if (b >= '0' && b <= '9') {
        if (params_.empty()) {
            params_.push_back(0);
            subparam_.push_back(false);
        }
        params_.back() = std::min(params_.back() * 10 + (b - '0'), 65535);
        param_started_ = true;
    } else if (b == ';' || b == ':') {
        if (params_.empty()) {
            params_.push_back(0);
            subparam_.push_back(false);
        }
        params_.push_back(0);
        subparam_.push_back(b == ':');
        param_started_ = true;
    } else if (b >= 0x3C && b <= 0x3F) {
        if (!param_started_ && priv_ == 0) priv_ = static_cast<char>(b);
    } else if (b >= 0x20 && b <= 0x2F) {
        inter_.push_back(static_cast<char>(b));
    } else if (b >= 0x40 && b <= 0x7E) {
        state_ = GROUND;
        csi_dispatch(b);
    } else {
        state_ = GROUND;   // DEL / C1 inside a CSI: drop it
    }
}

// The text of an OSC from data[i] up to its end (or this chunk's); returns the index of its last byte.
size_t VtScreen::feed_osc_text(const char* data, size_t i, size_t n) {
    size_t j = i + 1;
    while (j < n) {
        const unsigned char c = static_cast<unsigned char>(data[j]);
        if (c == 0x07 || c == 0x1B || c == 0x18 || c == 0x1A) break;
        ++j;
    }
    if (!osc_full_) {
        osc_.append(data + i, j - i);
        const bool image = osc_.compare(0, 10, "1337;File=") == 0;
        const size_t limit = image ? kImageOscMax : kOscMax;
        if (osc_.size() > limit) {
            if (image) {   // too big to show: drop it whole rather than a cut file
                osc_full_ = true;
                osc_.clear();
                osc_.shrink_to_fit();
            } else {
                osc_.resize(limit);
            }
        }
    }
    return j - 1;
}

void VtScreen::feed(const char* data, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        const unsigned char b = static_cast<unsigned char>(data[i]);
        if (state_ == GROUND && u8_need_ > 0) {
            if ((b & 0xC0) == 0x80) {
                u8_cp_ = (u8_cp_ << 6) | (b & 0x3Fu);
                if (--u8_need_ == 0) put_char(static_cast<char32_t>(u8_cp_));
                continue;
            }
            u8_need_ = 0;
            put_char(0xFFFD);   // broken sequence; the byte is processed below
        }
        switch (state_) {
        case GROUND: feed_ground(b); break;
        case ESC: feed_esc(b); break;
        case ESC_INTER: feed_esc_inter(b); break;
        case CSI: feed_csi(b); break;
        case OSC:
            if (b == 0x07) {
                state_ = GROUND;
                osc_dispatch();
            } else if (b == 0x1B) {
                state_ = OSC_ESC;
            } else if (b == 0x18 || b == 0x1A) {
                state_ = GROUND;
            } else {
                i = feed_osc_text(data, i, n);
            }
            break;
        case OSC_ESC:
            osc_dispatch();
            if (b == '\\') {
                state_ = GROUND;
            } else {   // another sequence starts right away
                state_ = ESC;
                inter_.clear();
                --i;
            }
            break;
        case STR:
            if (b == 0x1B) state_ = STR_ESC;
            else if (b == 0x18 || b == 0x1A) state_ = GROUND;
            break;
        case STR_ESC:
            state_ = b == '\\' ? GROUND : STR;
            break;
        }
    }
    prune_images();   // lines that left the history take their images along
}

void VtScreen::control(unsigned char c) {
    switch (c) {
    case 0x08:   // BS
        if (pending_wrap_) pending_wrap_ = false;
        else if (cx_ > 0) --cx_;
        touch();
        break;
    case 0x09: {   // HT
        int x = cx_ + 1;
        while (x < cols_ - 1 && !tabs_[static_cast<size_t>(x)]) ++x;
        cx_ = std::min(x, cols_ - 1);
        pending_wrap_ = false;
        touch();
        break;
    }
    case 0x0A:
    case 0x0B:
    case 0x0C:
        linefeed();
        if (newline_mode_) cx_ = 0;
        break;
    case 0x0D:
        cx_ = 0;
        pending_wrap_ = false;
        touch();
        break;
    case 0x18:
    case 0x1A:
        state_ = GROUND;
        break;
    case 0x1B:
        state_ = ESC;
        inter_.clear();
        break;
    default:   // BEL, SO / SI and the rest: nothing to do
        break;
    }
}

void VtScreen::move_to(int x, int y) {
    cx_ = std::min(std::max(x, 0), cols_ - 1);
    cy_ = std::min(std::max(y, 0), rows_ - 1);
    pending_wrap_ = false;
    touch();
}

void VtScreen::linefeed() {
    if (cy_ == bottom_) scroll_up(top_, bottom_, 1);
    else if (cy_ < rows_ - 1) ++cy_;
    pending_wrap_ = false;
    touch();
}

void VtScreen::reverse_index() {
    if (cy_ == top_) scroll_down(top_, bottom_, 1);
    else if (cy_ > 0) --cy_;
    pending_wrap_ = false;
    touch();
}

void VtScreen::scroll_up(int top, int bottom, int n, bool to_history) {
    std::vector<VtLine>& s = screen();
    n = std::min(n, bottom - top + 1);
    const bool keep = to_history && !alt_ && top == 0 && history_limit_ > 0;
    for (int k = 0; k < n; ++k) {
        VtLine gone = std::move(s[static_cast<size_t>(top)]);
        s.erase(s.begin() + top);
        s.insert(s.begin() + bottom, blank_line());
        if (keep) {
            history_.push_back(std::move(gone));
            if (static_cast<int>(history_.size()) > history_limit_) {
                history_.pop_front();
                ++dropped_;
            }
        }
    }
    touch();
}

void VtScreen::scroll_down(int top, int bottom, int n) {
    std::vector<VtLine>& s = screen();
    n = std::min(n, bottom - top + 1);
    for (int k = 0; k < n; ++k) {
        s.erase(s.begin() + bottom);
        s.insert(s.begin() + top, blank_line());
    }
    touch();
}

void VtScreen::erase_cells(int y, int x0, int x1) {
    VtLine& l = screen()[static_cast<size_t>(y)];
    x0 = std::max(0, x0);
    x1 = std::min(cols_, x1);
    for (int x = x0; x < x1; ++x) l.cells[static_cast<size_t>(x)] = blank_cell();
    // A wide character cut in half by the erase loses its other half too.
    if (x0 > 0 && x0 < cols_ && l.cells[static_cast<size_t>(x0)].ch != 0 &&
        l.cells[static_cast<size_t>(x0 - 1)].ch != 0 && vt_char_width(l.cells[static_cast<size_t>(x0 - 1)].ch) == 2) {
        l.cells[static_cast<size_t>(x0 - 1)].ch = U' ';
    }
    if (x1 < cols_ && l.cells[static_cast<size_t>(x1)].ch == 0) l.cells[static_cast<size_t>(x1)].ch = U' ';
    if (x1 >= cols_) l.wrapped = false;
    touch();
}

void VtScreen::put_char(char32_t ch) {
    if (g0_lines_) ch = dec_graphics(ch);
    int w = vt_char_width(ch);
    if (w == 0) return;   // combining marks: not drawn
    if (w == 2 && cols_ < 2) w = 1;
    if (pending_wrap_ && autowrap_) {
        screen()[static_cast<size_t>(cy_)].wrapped = true;
        cx_ = 0;
        linefeed();
    }
    pending_wrap_ = false;
    if (w == 2 && cx_ == cols_ - 1) {   // no room for the wide character on this line
        if (autowrap_) {
            screen()[static_cast<size_t>(cy_)].cells[static_cast<size_t>(cx_)] = blank_cell();
            screen()[static_cast<size_t>(cy_)].wrapped = true;
            cx_ = 0;
            linefeed();
        } else {
            --cx_;
        }
    }
    std::vector<VtCell>& cells = screen()[static_cast<size_t>(cy_)].cells;
    if (insert_) {
        for (int k = 0; k < w; ++k) {
            cells.insert(cells.begin() + cx_, blank_cell());
            cells.pop_back();
        }
    }
    // Overwriting half of a wide character: the other half becomes a blank.
    if (cells[static_cast<size_t>(cx_)].ch == 0 && cx_ > 0) cells[static_cast<size_t>(cx_ - 1)].ch = U' ';
    const int after = cx_ + w;
    if (after < cols_ && cells[static_cast<size_t>(after)].ch == 0) cells[static_cast<size_t>(after)].ch = U' ';
    VtCell c;
    c.ch = ch;
    c.fg = fg_;
    c.bg = bg_;
    c.attr = attr_;
    cells[static_cast<size_t>(cx_)] = c;
    if (w == 2) {
        c.ch = 0;
        cells[static_cast<size_t>(cx_ + 1)] = c;
    }
    last_char_ = ch;
    cx_ += w;
    if (cx_ >= cols_) {
        cx_ = cols_ - 1;
        pending_wrap_ = autowrap_;
    }
    touch();
}

void VtScreen::esc_dispatch(unsigned char final) {
    if (!inter_.empty()) {
        if (inter_ == "(") g0_lines_ = final == '0';
        inter_.clear();
        return;
    }
    switch (final) {
    case '7':
        saved_ = Cursor{cx_, cy_, fg_, bg_, attr_, pending_wrap_, g0_lines_, origin_};
        break;
    case '8':
        cx_ = std::min(saved_.x, cols_ - 1);
        cy_ = std::min(saved_.y, rows_ - 1);
        fg_ = saved_.fg;
        bg_ = saved_.bg;
        attr_ = saved_.attr;
        pending_wrap_ = saved_.pending_wrap;
        g0_lines_ = saved_.g0_lines;
        origin_ = saved_.origin;
        touch();
        break;
    case 'D': linefeed(); break;
    case 'E':
        cx_ = 0;
        linefeed();
        break;
    case 'M': reverse_index(); break;
    case 'H':
        if (cx_ < cols_) tabs_[static_cast<size_t>(cx_)] = 1;
        break;
    case 'c': {
        const int c = cols_, r = rows_;
        reset(c, r);
        break;
    }
    default: break;   // ESC = / ESC > (keypad modes) and others
    }
}

int VtScreen::param(size_t i, int def) const {
    return (i < params_.size() && params_[i] != 0) ? params_[i] : def;
}

void VtScreen::set_alt(bool on, bool save_cursor, bool clear) {
    if (on == alt_) return;
    if (on) {
        if (save_cursor) saved_alt_ = Cursor{cx_, cy_, fg_, bg_, attr_, pending_wrap_, g0_lines_, origin_};
        if (clear || alt_lines_.size() != static_cast<size_t>(rows_)) {
            alt_lines_.assign(static_cast<size_t>(rows_), blank_line());
        }
        alt_ = true;
    } else {
        if (clear) alt_lines_.assign(static_cast<size_t>(rows_), blank_line());
        alt_ = false;
        if (save_cursor) {
            cx_ = std::min(saved_alt_.x, cols_ - 1);
            cy_ = std::min(saved_alt_.y, rows_ - 1);
            fg_ = saved_alt_.fg;
            bg_ = saved_alt_.bg;
            attr_ = saved_alt_.attr;
            pending_wrap_ = saved_alt_.pending_wrap;
            g0_lines_ = saved_alt_.g0_lines;
            origin_ = saved_alt_.origin;
        }
    }
    top_ = 0;
    bottom_ = rows_ - 1;
    touch();
}

void VtScreen::set_mode(bool priv, int mode, bool on) {
    if (!priv) {
        if (mode == 4) insert_ = on;
        else if (mode == 20) newline_mode_ = on;
        return;
    }
    switch (mode) {
    case 1: app_cursor_ = on; break;
    case 6:
        origin_ = on;
        move_to(0, on ? top_ : 0);
        break;
    case 7: autowrap_ = on; break;
    case 25:
        cursor_on_ = on;
        touch();
        break;
    case 47: set_alt(on, false, false); break;
    case 1047: set_alt(on, false, !on); break;
    case 1048:
        if (on) saved_ = Cursor{cx_, cy_, fg_, bg_, attr_, pending_wrap_, g0_lines_, origin_};
        else esc_dispatch('8');
        break;
    case 1049: set_alt(on, true, true); break;
    case 2004: bracketed_paste_ = on; break;
    default: break;   // focus events, mouse modes, win32-input-mode, ... not supported
    }
}

void VtScreen::sgr() {
    if (params_.empty()) {
        fg_ = bg_ = 0;
        attr_ = 0;
        return;
    }
    const size_t n = params_.size();
    for (size_t i = 0; i < n; ++i) {
        const int p = params_[i];
        // Extended color: 38 / 48 / 58, either "38;5;n" / "38;2;r;g;b" or "38:5:n" / "38:2:[cs]:r:g:b".
        auto ext = [&](uint32_t& out) {
            if (i + 1 >= n) return;
            const bool colon = subparam_[i + 1];
            const int kind = params_[i + 1];
            if (colon) {
                std::vector<int> sub;
                size_t j = i + 1;
                while (j + 1 < n && subparam_[j + 1]) sub.push_back(params_[++j]);
                if (kind == 5 && !sub.empty()) out = VT_IDX | static_cast<uint32_t>(sub[0] & 255);
                if (kind == 2 && sub.size() >= 3) {
                    const size_t o = sub.size() >= 4 ? 1 : 0;   // optional color space id
                    out = VT_RGB | (static_cast<uint32_t>(sub[o] & 255) << 16) |
                          (static_cast<uint32_t>(sub[o + 1] & 255) << 8) | static_cast<uint32_t>(sub[o + 2] & 255);
                }
                i = j;
                return;
            }
            if (kind == 5 && i + 2 < n) {
                out = VT_IDX | static_cast<uint32_t>(params_[i + 2] & 255);
                i += 2;
            } else if (kind == 2 && i + 4 < n) {
                out = VT_RGB | (static_cast<uint32_t>(params_[i + 2] & 255) << 16) |
                      (static_cast<uint32_t>(params_[i + 3] & 255) << 8) | static_cast<uint32_t>(params_[i + 4] & 255);
                i += 4;
            } else {
                i = n;   // malformed: ignore the rest
            }
        };
        if (p == 0) {
            fg_ = bg_ = 0;
            attr_ = 0;
        } else if (p == 1) {
            attr_ |= VT_BOLD;
        } else if (p == 2) {
            attr_ |= VT_DIM;
        } else if (p == 3) {
            attr_ |= VT_ITALIC;
        } else if (p == 4) {
            bool off = false;
            while (i + 1 < n && subparam_[i + 1]) off = params_[++i] == 0;   // 4:0 = no underline
            if (off) attr_ &= static_cast<uint8_t>(~VT_UNDERLINE);
            else attr_ |= VT_UNDERLINE;
        } else if (p == 7) {
            attr_ |= VT_INVERSE;
        } else if (p == 8) {
            attr_ |= VT_HIDDEN;
        } else if (p == 9) {
            attr_ |= VT_STRIKE;
        } else if (p == 21) {
            attr_ |= VT_UNDERLINE;
        } else if (p == 22) {
            attr_ &= static_cast<uint8_t>(~(VT_BOLD | VT_DIM));
        } else if (p == 23) {
            attr_ &= static_cast<uint8_t>(~VT_ITALIC);
        } else if (p == 24) {
            attr_ &= static_cast<uint8_t>(~VT_UNDERLINE);
        } else if (p == 27) {
            attr_ &= static_cast<uint8_t>(~VT_INVERSE);
        } else if (p == 28) {
            attr_ &= static_cast<uint8_t>(~VT_HIDDEN);
        } else if (p == 29) {
            attr_ &= static_cast<uint8_t>(~VT_STRIKE);
        } else if (p >= 30 && p <= 37) {
            fg_ = VT_IDX | static_cast<uint32_t>(p - 30);
        } else if (p == 38) {
            ext(fg_);
        } else if (p == 39) {
            fg_ = 0;
        } else if (p >= 40 && p <= 47) {
            bg_ = VT_IDX | static_cast<uint32_t>(p - 40);
        } else if (p == 48) {
            ext(bg_);
        } else if (p == 49) {
            bg_ = 0;
        } else if (p == 58) {
            uint32_t ignored = 0;
            ext(ignored);
        } else if (p >= 90 && p <= 97) {
            fg_ = VT_IDX | static_cast<uint32_t>(p - 90 + 8);
        } else if (p >= 100 && p <= 107) {
            bg_ = VT_IDX | static_cast<uint32_t>(p - 100 + 8);
        }
    }
}

// DECSTR: modes, colours, margins and the saved cursor back to their defaults; the text stays.
void VtScreen::soft_reset() {
    cursor_on_ = true;
    insert_ = origin_ = app_cursor_ = false;
    autowrap_ = true;
    fg_ = bg_ = 0;
    attr_ = 0;
    top_ = 0;
    bottom_ = rows_ - 1;
    saved_ = Cursor();
    touch();
}

// ED: 0 cursor to end, 1 start to cursor, 2 the screen, 3 the history. Images on those lines go too.
void VtScreen::erase_display(int mode) {
    const int64_t top = dropped_ + static_cast<int64_t>(history_.size()), cur = top + cy_;
    if (!alt_) {   // images go with the text they share lines with
        if (mode == 0) erase_images(cur, INT64_MAX);
        else if (mode == 1) erase_images(INT64_MIN, cur);
        else if (mode == 2) erase_images(top, top + rows_ - 1);
        else if (mode == 3) erase_images(INT64_MIN, top - 1);
    }
    if (mode == 0) {
        erase_cells(cy_, cx_, cols_);
        for (int y = cy_ + 1; y < rows_; ++y) erase_cells(y, 0, cols_);
    } else if (mode == 1) {
        for (int y = 0; y < cy_; ++y) erase_cells(y, 0, cols_);
        erase_cells(cy_, 0, cx_ + 1);
    } else if (mode == 2) {
        for (int y = 0; y < rows_; ++y) erase_cells(y, 0, cols_);
    } else if (mode == 3) {
        dropped_ += static_cast<int64_t>(history_.size());
        history_.clear();
        touch();
    }
}

// ICH: k blanks at the cursor, the rest of the line moves right.
void VtScreen::insert_blanks(int k) {
    std::vector<VtCell>& cells = screen()[static_cast<size_t>(cy_)].cells;
    k = std::min(k, cols_ - cx_);
    cells.insert(cells.begin() + cx_, static_cast<size_t>(k), blank_cell());
    cells.resize(static_cast<size_t>(cols_));
    pending_wrap_ = false;
    touch();
}

// DCH: k cells at the cursor go, the rest of the line moves left.
void VtScreen::delete_chars(int k) {
    std::vector<VtCell>& cells = screen()[static_cast<size_t>(cy_)].cells;
    k = std::min(k, cols_ - cx_);
    cells.erase(cells.begin() + cx_, cells.begin() + cx_ + k);
    cells.resize(static_cast<size_t>(cols_), blank_cell());
    pending_wrap_ = false;
    touch();
}

// CBT: back n tab stops.
void VtScreen::tab_back(int n) {
    for (int k = n; k > 0 && cx_ > 0; --k) {
        int x = cx_ - 1;
        while (x > 0 && !tabs_[static_cast<size_t>(x)]) --x;
        cx_ = x;
    }
    pending_wrap_ = false;
    touch();
}

// DSR: 5 "ok", 6 the cursor position (relative to the margins in origin mode).
void VtScreen::status_report(int what, int rows_top) {
    if (what == 5) {
        responses_ += "\x1b[0n";
    } else if (what == 6) {
        char buf[32];
        snprintf(buf, sizeof(buf), "\x1b[%d;%dR", cy_ - rows_top + 1, cx_ + 1);
        responses_ += buf;
    }
}

void VtScreen::csi_dispatch(unsigned char final) {
    if (!inter_.empty()) {
        if (inter_ == "!" && final == 'p') soft_reset();   // DECSTR
        return;   // cursor style (SP q) and others
    }
    if (priv_ == '>' || priv_ == '<' || priv_ == '=') {
        if (priv_ == '>' && final == 'c') responses_ += "\x1b[>0;10;1c";   // DA2
        return;
    }
    if (priv_ == '?') {
        if (final == 'h' || final == 'l') {
            for (size_t i = 0; i < params_.size(); ++i) set_mode(true, params_[i], final == 'h');
            return;
        }
        if (final != 'J' && final != 'K') return;   // DECSED / DECSEL: as ED / EL below
    }
    const int rows_top = origin_ ? top_ : 0;
    switch (final) {
    case '@': insert_blanks(param(0, 1)); break;   // ICH
    case 'A': move_to(cx_, std::max(cy_ - param(0, 1), cy_ >= top_ ? top_ : 0)); break;
    case 'B':
    case 'e': move_to(cx_, std::min(cy_ + param(0, 1), cy_ <= bottom_ ? bottom_ : rows_ - 1)); break;
    case 'C':
    case 'a': move_to(cx_ + param(0, 1), cy_); break;
    case 'D': move_to(cx_ - param(0, 1), cy_); break;
    case 'E': move_to(0, std::min(cy_ + param(0, 1), cy_ <= bottom_ ? bottom_ : rows_ - 1)); break;
    case 'F': move_to(0, std::max(cy_ - param(0, 1), cy_ >= top_ ? top_ : 0)); break;
    case 'G':
    case '`': move_to(param(0, 1) - 1, cy_); break;
    case 'H':
    case 'f': {
        int y = rows_top + param(0, 1) - 1;
        if (origin_) y = std::min(y, bottom_);
        move_to(param(1, 1) - 1, y);
        break;
    }
    case 'd': {
        int y = rows_top + param(0, 1) - 1;
        if (origin_) y = std::min(y, bottom_);
        move_to(cx_, y);
        break;
    }
    case 'I':
        for (int k = param(0, 1); k > 0; --k) control(0x09);
        break;
    case 'Z': tab_back(param(0, 1)); break;   // CBT
    case 'J': erase_display(params_.empty() ? 0 : params_[0]); break;
    case 'K': {
        const int mode = params_.empty() ? 0 : params_[0];
        if (mode == 0) erase_cells(cy_, cx_, cols_);
        else if (mode == 1) erase_cells(cy_, 0, cx_ + 1);
        else if (mode == 2) erase_cells(cy_, 0, cols_);
        pending_wrap_ = false;
        break;
    }
    case 'L':
        if (cy_ >= top_ && cy_ <= bottom_) {
            scroll_down(cy_, bottom_, param(0, 1));
            cx_ = 0;
            pending_wrap_ = false;
        }
        break;
    case 'M':
        if (cy_ >= top_ && cy_ <= bottom_) {
            scroll_up(cy_, bottom_, param(0, 1), false);   // deleted lines never go to the history
            cx_ = 0;
            pending_wrap_ = false;
        }
        break;
    case 'P': delete_chars(param(0, 1)); break;   // DCH
    case 'S': scroll_up(top_, bottom_, param(0, 1)); break;
    case 'T':
        if (params_.size() <= 1) scroll_down(top_, bottom_, param(0, 1));
        break;
    case 'X':
        erase_cells(cy_, cx_, cx_ + param(0, 1));
        pending_wrap_ = false;
        break;
    case 'b':
        for (int k = std::min(param(0, 1), 65535); k > 0; --k) put_char(last_char_);
        break;
    case 'c':
        if (params_.empty() || params_[0] == 0) responses_ += "\x1b[?62;22c";   // DA1: VT220 with ANSI color
        break;
    case 'g':
        if (params_.empty() || params_[0] == 0) {
            if (cx_ < cols_) tabs_[static_cast<size_t>(cx_)] = 0;
        } else if (params_[0] == 3) {
            std::fill(tabs_.begin(), tabs_.end(), static_cast<uint8_t>(0));
        }
        break;
    case 'h':
    case 'l':
        for (size_t i = 0; i < params_.size(); ++i) set_mode(false, params_[i], final == 'h');
        break;
    case 'm': sgr(); break;
    case 'n': status_report(params_.empty() ? 0 : params_[0], rows_top); break;   // DSR
    case 'r': {
        const int t = param(0, 1) - 1, b = param(1, rows_) - 1;
        if (t < b && b < rows_) {
            top_ = t;
            bottom_ = b;
            move_to(0, origin_ ? top_ : 0);
        }
        break;
    }
    case 's': saved_ = Cursor{cx_, cy_, fg_, bg_, attr_, pending_wrap_, g0_lines_, origin_}; break;
    case 'u': esc_dispatch('8'); break;
    default: break;
    }
}

void VtScreen::osc_dispatch() {
    if (osc_full_) return;
    if (osc_.compare(0, 10, "1337;File=") == 0) {   // iTerm2 inline image: File=key=value;...:<base64>
        const size_t colon = osc_.find(':', 10);
        if (colon != std::string::npos) {
            add_image(osc_.substr(10, colon - 10), osc_.data() + colon + 1, osc_.size() - colon - 1);
        }
        osc_.clear();
        osc_.shrink_to_fit();
        touch();
        return;
    }
    const size_t semi = osc_.find(';');
    const std::string num = osc_.substr(0, semi);
    const std::string arg = semi == std::string::npos ? std::string() : osc_.substr(semi + 1);
    if (num == "0" || num == "2") {
        title_ = utf8_to_wide(arg);
    } else if (num == "7") {   // file://host/path (percent-encoded)
        std::string p = arg;
        if (p.compare(0, 7, "file://") == 0) {
            p.erase(0, 7);
            const size_t slash = p.find('/');
            p = slash == std::string::npos ? std::string() : p.substr(slash);
        }
        std::string dec;
        for (size_t i = 0; i < p.size(); ++i) {
            if (p[i] == '%' && i + 2 < p.size() && hex_digit(p[i + 1]) >= 0 && hex_digit(p[i + 2]) >= 0) {
                dec.push_back(static_cast<char>(hex_digit(p[i + 1]) * 16 + hex_digit(p[i + 2])));
                i += 2;
            } else {
                dec.push_back(p[i]);
            }
        }
        if (dec.size() >= 3 && dec[0] == '/' && dec[2] == ':') dec.erase(0, 1);   // /C:/x -> C:/x
        std::wstring w = utf8_to_wide(dec);
        std::replace(w.begin(), w.end(), L'/', L'\\');
        if (!w.empty()) cwd_ = w;
    } else if (num == "9" && arg.compare(0, 2, "9;") == 0) {   // ConEmu / Windows Terminal: OSC 9;9;"path"
        std::string p = arg.substr(2);
        if (p.size() >= 2 && p.front() == '"' && p.back() == '"') p = p.substr(1, p.size() - 2);
        if (!p.empty()) cwd_ = utf8_to_wide(p);
    }
    touch();
}

// --- inline images ---

void VtScreen::add_image(const std::string& args, const char* b64, size_t n) {
    std::string width, height;
    bool show = false, keep = true;
    size_t p = 0;
    while (p <= args.size()) {
        size_t e = args.find(';', p);
        if (e == std::string::npos) e = args.size();
        const std::string kv = args.substr(p, e - p);
        const size_t eq = kv.find('=');
        const std::string k = kv.substr(0, eq), v = eq == std::string::npos ? std::string() : kv.substr(eq + 1);
        if (k == "inline") show = v == "1";
        else if (k == "width") width = v;
        else if (k == "height") height = v;
        else if (k == "preserveAspectRatio") keep = v != "0";
        p = e + 1;
    }
    if (!show || alt_) return;   // inline=0 asks to download the file; the alternate screen keeps no images
    auto file = std::make_shared<std::string>();
    if (!vt_base64_decode(b64, n, *file) || file->empty()) return;
    VtImage img;
    vt_image_size(*file, img.px_w, img.px_h);
    // The box in pixels: given sizes, the missing one from the aspect ratio.
    double bw = image_extent(width, cell_w_, cols_), bh = image_extent(height, cell_h_, rows_);
    const bool known = img.px_w > 0 && img.px_h > 0;
    const double aspect = known ? static_cast<double>(img.px_h) / img.px_w : 1.0;
    if (bw <= 0.0 && bh <= 0.0) {
        bw = known ? img.px_w : cols_ / 2.0 * cell_w_;
        bh = bw * aspect;
    } else if (bw <= 0.0) {
        bw = bh / aspect;
    } else if (bh <= 0.0) {
        bh = bw * aspect;
    }
    const double avail = static_cast<double>(std::max(1, cols_ - cx_)) * cell_w_;
    if (bw > avail) {   // wider than the rest of the line: scale the box down
        bh *= avail / bw;
        bw = avail;
    }
    img.cols = std::max(1, static_cast<int>(std::ceil(bw / cell_w_ - 1e-6)));
    img.rows = std::min(10000, std::max(1, static_cast<int>(std::ceil(bh / cell_h_ - 1e-6))));
    img.col = cx_;
    img.line = dropped_ + static_cast<int64_t>(history_.size()) + cy_;
    img.keep_aspect = keep;
    img.data = std::move(file);
    img.id = next_image_++;
    // A new image over the same corner replaces the old one (a program redrawing its output).
    images_.erase(std::remove_if(images_.begin(), images_.end(),
                                 [&](const VtImage& o) { return o.line == img.line && o.col == img.col; }),
                  images_.end());
    images_.push_back(std::move(img));
    prune_images();
}

void VtScreen::erase_images(int64_t first, int64_t last) {
    const size_t before = images_.size();
    images_.erase(std::remove_if(images_.begin(), images_.end(),
                                 [&](const VtImage& im) { return im.line <= last && im.line + im.rows - 1 >= first; }),
                  images_.end());
    if (images_.size() != before) touch();
}

void VtScreen::prune_images() {
    if (images_.empty()) return;
    const size_t before = images_.size();
    images_.erase(std::remove_if(images_.begin(), images_.end(),
                                 [&](const VtImage& im) { return im.line + im.rows <= dropped_; }),
                  images_.end());
    size_t bytes = 0;
    for (const VtImage& im : images_) bytes += im.data ? im.data->size() : 0;
    while (!images_.empty() && (images_.size() > kImagesMaxCount || bytes > kImagesMaxBytes)) {
        bytes -= images_.front().data ? images_.front().data->size() : 0;
        images_.erase(images_.begin());
    }
    if (images_.size() != before) touch();
}
