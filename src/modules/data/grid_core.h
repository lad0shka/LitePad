// grid_core.h - what the views of cells share, without drawing: chosen cells, addresses (C25), numbers in texts, sums,
// conditions of a filter, copying, one-line and many-line entries. The Excel view may use it too.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace grid {

struct Pos {
    int64_t r = 0;
    int c = 0;
};
inline bool operator==(const Pos& a, const Pos& b) { return a.r == b.r && a.c == b.c; }

// The chosen cells: between the anchor (the framed cell) and the end that moves.
struct Range {
    Pos a, b;
    int64_t r0() const { return a.r < b.r ? a.r : b.r; }
    int64_t r1() const { return a.r < b.r ? b.r : a.r; }
    int c0() const { return a.c < b.c ? a.c : b.c; }
    int c1() const { return a.c < b.c ? b.c : a.c; }
    bool many() const { return !(a == b); }
    uint64_t cells() const { return static_cast<uint64_t>(r1() - r0() + 1) * static_cast<uint64_t>(c1() - c0() + 1); }
    bool has(int64_t r, int c) const { return r >= r0() && r <= r1() && c >= c0() && c <= c1(); }
    void clamp(int64_t rows, int cols);
};

std::wstring letters(int col);                          // 0: A, 26: AA
// "C25", "c 25", "25" (col stays -1), "C" (row stays -1). Rows from 1. False: something else.
bool parse_address(const std::wstring& s, int64_t& row, int& col);

// A text that is a number as a whole: signs, spaces between thousands, an exponent; comma: "3,5" counts too.
bool number(const wchar_t* s, size_t n, bool comma, double& v, int* decimals = nullptr);
std::wstring number_text(double v, int decimals);       // without zeros at the end
std::wstring thousands(uint64_t n);                     // 400 000

struct Stats {
    double sum = 0.0, min = 0.0, max = 0.0;
    uint64_t count = 0, filled = 0;                     // numbers; cells that are not empty
    int decimals = 0;
    double carry = 0.0;                                 // of the sum (Kahan)
    void add(double v, int dec);
    double average() const { return count ? sum / static_cast<double>(count) : 0.0; }
};

std::wstring fold(const std::wstring& s);               // for comparing without the case
void fold_to(std::wstring& s);

// "text", ">8", "<=5", "=Market", "<>x". An unfinished one (">") lets everything through.
struct Condition {
    enum Op { CONTAINS, LT, GT, LE, GE, EQ, NE } op = CONTAINS;
    std::wstring text;                                  // folded
    bool is_number = false, all = true, comma = false;
    double num = 0.0;
    Condition() = default;
    Condition(const std::wstring& typed, bool comma_);
    bool match(const std::wstring& cell) const;
};

enum CopyAs { COPY_TABS, COPY_CSV, COPY_MARKDOWN };
// The cells r0..r1 x c0..c1 as a text; head: a first row with the names. Stops (false) when over `limit` characters.
bool copy_cells(const Range& what, CopyAs how, bool head, const std::function<std::wstring(int64_t, int)>& cell,
                const std::function<std::wstring(int)>& name, size_t limit, std::wstring& out);
std::wstring csv_cell(const std::wstring& s, wchar_t delim);
std::string json_text(const std::wstring& s);           // with the quotes, UTF-8

// A field that is typed into.
struct Entry {
    std::wstring text;
    size_t caret = 0, anchor = 0;
    float off = 0.0f;                                   // how far it is scrolled to the left
    int top = 0;                                        // the first line shown
    bool lines = false;                                 // many lines

    size_t lo() const { return caret < anchor ? caret : anchor; }
    size_t hi() const { return caret < anchor ? anchor : caret; }
    std::wstring chosen() const { return text.substr(lo(), hi() - lo()); }
    void set(const std::wstring& s, bool choose);
    void insert(const std::wstring& s);                 // in place of what is chosen
    void erase(bool back, bool word);
    void move(size_t to, bool shift);
    void line_of(size_t at, int& line, int& col) const;
    size_t at_line(int line, int col) const;            // the nearest place
    std::vector<std::wstring> split() const;
    bool undo();
    // What the keys do. Returns 0: not a key of the entry, 1: moved, 2: the text changed.
    int key(unsigned vk, bool ctrl, bool shift);

private:
    std::vector<std::pair<std::wstring, size_t>> was_;
    void keep();
};

}  // namespace grid
