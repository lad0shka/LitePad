// text_doc.h - the text of the editor: its lines, carets, changes with undo, the commands for lines, search. No drawing
// and no files, so the tests use it as it is (tests/test_text_doc.cpp).
//
// Every change is a batch of edits that do not overlap, applied in one pass; what undoes it is a batch too, so an undo
// step costs as much memory as the text it replaced, whatever the size of the file.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

struct TextPos {
    int l = 0, c = 0;   // line, UTF-16 unit, from 0
};
inline bool operator==(TextPos a, TextPos b) { return a.l == b.l && a.c == b.c; }
inline bool operator!=(TextPos a, TextPos b) { return !(a == b); }
inline bool operator<(TextPos a, TextPos b) { return a.l < b.l || (a.l == b.l && a.c < b.c); }
inline bool operator<=(TextPos a, TextPos b) { return !(b < a); }

struct TextCaret {
    TextPos at, from;   // the caret and the other end of its selection
    TextPos lo() const { return at < from ? at : from; }
    TextPos hi() const { return at < from ? from : at; }
    bool empty() const { return at == from; }
};

// [a, b) becomes `text`, its line breaks are \n.
struct TextEdit {
    TextPos a, b;
    std::wstring text;
    std::vector<uint8_t> marks;   // of undo: TextDoc::mark of the lines it brings back
    std::vector<uint8_t> ends;    // of undo in a file with mixed line ends: the TextNl of its line breaks
};

enum TextNl : uint8_t { NL_LF = 1, NL_CRLF = 2, NL_CR = 3 };

// How lines are commented out: `line` before the text, or `open` and `close` around it. All empty: no comments.
struct TextComment {
    const wchar_t* line = L"";
    const wchar_t* open = L"";
    const wchar_t* close = L"";
    bool any() const { return *line || *open; }
};

class TextDoc {
public:
    std::vector<std::wstring> lines{std::wstring()};   // never empty
    std::vector<uint8_t> eol;     // mixed line ends: the TextNl after each line; empty while all are `nl`
    std::vector<uint8_t> mark;    // 1: the line was changed since it was opened or saved
    uint8_t nl = NL_CRLF;         // of new lines
    bool final_nl = false;        // the last line has a line break after it
    bool dirty = false;           // differs from the file
    // The caret and the other end of the selection: line, char
    int cl = 0, cc = 0, al = 0, ac = 0;
    std::vector<TextCaret> more;  // the other carets, in no order
    int changed_from = -1;        // the first line changed since the owner looked last; -1: none

    void load(std::vector<std::wstring> l, std::vector<uint8_t> ends, uint8_t newline, bool last_nl);
    std::wstring text() const;    // the whole file, with its line ends
    void set_nl(uint8_t kind);    // all line ends
    void saved();                 // this text is in the file now
    void format_changed();        // the encoding or the line ends differ from those of the file: dirty until saved
    size_t undo_steps() const { return undo_.size(); }
    size_t redo_steps() const { return redo_.size(); }

    TextCaret caret() const { return {{cl, cc}, {al, ac}}; }
    void set_caret(TextPos at, TextPos from);        // the only one
    void set_caret(TextPos at) { set_caret(at, at); }
    void set_carets(std::vector<TextCaret> all, size_t main);   // sorted out: those that touch become one
    std::vector<TextCaret> carets(size_t* main = nullptr) const;   // in the order of the text
    bool add_caret(TextPos at);   // or takes away the one that is there; false: it was the last
    std::wstring selection() const;   // of all carets, one below another; line breaks are CRLF
    bool has_selection() const;

    TextPos clamp(TextPos p) const;   // inside the text and not inside a surrogate pair
    TextPos left(TextPos p) const;
    TextPos right(TextPos p) const;
    TextPos word_left(TextPos p) const;
    TextPos word_right(TextPos p) const;
    std::pair<int, int> word_at(TextPos p) const;   // columns [a, b)

    // Changes; each is one step of undo, typing and deleting join. False: nothing was changed.
    bool insert(const std::wstring& s, bool typed = false);   // at every caret, instead of the selection
    bool new_line();                  // with the indentation of the line
    bool erase(bool back, bool word); // Backspace, Delete
    bool edit(std::vector<TextEdit> e, bool keep_carets = false);   // in the order of the text, not overlapping
    bool undo();
    bool redo();
    void stop_typing() { typing_ = false; }   // what is typed next is a step of its own

    // Commands for the lines of the carets
    bool tab();                       // indents a selection of lines, else inserts a tab or spaces
    bool indent();
    bool outdent();
    bool comment(const TextComment& how);
    bool move_lines(bool up);
    bool duplicate_lines();
    bool delete_lines();
    // ... of the selection, or of the whole text without one
    bool sort_lines();
    bool unique_lines();
    bool trim_lines();
    bool change_case(bool upper);     // the selection, or the word at the caret

    std::wstring indent_unit() const { return unit_ > 0 ? std::wstring(static_cast<size_t>(unit_), L' ') : L"\t"; }

private:
    enum Kind { K_OTHER, K_TYPE, K_BACK, K_DEL };
    struct Step {
        std::vector<TextEdit> back;
        std::vector<TextCaret> before, after;
        size_t main_before = 0, main_after = 0;
        Kind kind = K_OTHER;
        size_t bytes = 0;
    };
    std::vector<Step> undo_, redo_;
    size_t undo_bytes_ = 0;
    long long saved_at_ = 0;          // undo steps when the file had this text; -1: it is out of reach
    bool format_ = false;
    bool typing_ = false;             // the next typed character may join the last step
    int unit_ = 0;                    // spaces of one indentation, 0: a tab

    std::vector<TextEdit> apply(const std::vector<TextEdit>& e);
    bool run(std::vector<TextEdit> e, Kind kind, const std::function<void(const std::vector<TextEdit>&, const std::vector<TextEdit>&)>& place);
    bool at_carets(std::vector<TextEdit> e, Kind kind);
    bool lines_edit(std::vector<TextEdit> e);
    bool step(std::vector<Step>& from, std::vector<Step>& to, bool redo);
    bool join(const std::vector<TextEdit>& e, std::vector<TextEdit>& back, Kind kind);
    void clear_marks();
    void find_unit();
    std::wstring range(TextPos a, TextPos b, std::vector<uint8_t>* ends = nullptr) const;
    std::vector<std::pair<int, int>> blocks(bool or_all) const;
    int len(int l) const { return static_cast<int>(lines[static_cast<size_t>(l)].size()); }
};

// --- search in the lines ---

struct TextQuery {
    std::wstring what;
    bool match_case = false, word = false, regex = false;
};
struct TextMatch {
    int l = 0, c = 0, len = 0;
};
// All matches in the order of the text; they never overlap or cross a line. False: the expression is wrong, or (partly)
// it took too long, and `out` holds what was found.
bool text_find(const std::vector<std::wstring>& lines, const TextQuery& q, std::vector<TextMatch>& out, std::wstring& err);
// What replaces a match: `with` as it is, or for an expression with $1, $&, $$, \n, \t filled in. False: no match there.
bool text_replacement(const std::vector<std::wstring>& lines, const TextQuery& q, const TextMatch& m, const std::wstring& with, std::wstring& out);
