// diff_view.h - the lines of a comparison as they are shown: one column or two, equal parts folded, the changed part of a
// line marked; .diff text out of them and into them. Used by the comparison of files and by the changes in Git.
#pragma once
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "elfilesdata.h"

namespace diff_view {

// VDataDiffLine::kind
enum LineKind { L_SAME, L_ADDED, L_REMOVED, L_HUNK, L_FILE };   // L_HUNK: lines are left out before the next one; L_FILE: of a .diff

enum RowKind { R_LINE, R_FOLD, R_GAP, R_FILE };
struct Row {
    int kind = R_LINE;
    int l = -1, r = -1;        // indexes of lines. One column: `l`. Two: left and right, -1: nothing there. R_FOLD: l is the first
    int n = 0;                 // R_FOLD, R_GAP: how many equal lines (R_GAP: they are not known); 0: not known how many
    int change = -1;           // the first row of this change
};
struct View {
    std::vector<Row> rows;
    std::vector<int> changes;  // their first rows
};
constexpr int kContext = 3;    // equal lines shown around a change

// `open`: the folds that are open, by their first line. all: nothing is folded.
void build(const std::vector<VDataDiffLine>& lines, bool two, bool all, const std::set<int>& open, View& out);

struct Mark {
    int from = 0, to = 0;      // the part of the line that changed; from == to: no mark
};
// For each removed line and the added one in its place.
void marks(const std::vector<VDataDiffLine>& lines, std::vector<Mark>& out);

int changes(const std::vector<VDataDiffLine>& lines);
void counts(const std::vector<VDataDiffLine>& lines, int& added, int& removed);

// The changes with three lines around them, as "diff -u" writes them. a, b: the names in its head.
std::wstring unified(const std::vector<VDataDiffLine>& lines, const std::wstring& a, const std::wstring& b);

// A .diff or .patch file: all its files, each begins with an L_FILE line (text: the name, a: added, b: removed). Returns how
// many; 0: it is something else.
int parse(const std::vector<std::wstring>& text, std::vector<VDataDiffLine>& out);
bool is_patch_name(const std::wstring& path);

struct Hit {
    int line = 0, from = 0, len = 0;
};
void find(const std::vector<VDataDiffLine>& lines, const std::wstring& what, std::vector<Hit>& out);

// Tabs as spaces, four to a stop. at: where each character went, and the end (may be null).
std::wstring no_tabs(const std::wstring& s, std::vector<int>* at = nullptr);
// Where the parts of a line start that is broken every `cols` characters, at a space when there is one near.
void wrap(const std::wstring& s, int cols, std::vector<int>& starts);

}  // namespace diff_view
