// diff_view.cpp - see diff_view.h.
#include "diff_view.h"
#include <algorithm>
#include <cwchar>
#include <cwctype>

namespace diff_view {

namespace {

bool changed(const VDataDiffLine& l) { return l.kind == L_ADDED || l.kind == L_REMOVED; }

// The lines [from, to) of one change: how many are removed, then added.
size_t change_end(const std::vector<VDataDiffLine>& lines, size_t at) {
    while (at < lines.size() && changed(lines[at])) ++at;
    return at;
}

}  // namespace

void build(const std::vector<VDataDiffLine>& lines, bool two, bool all, const std::set<int>& open, View& out) {
    out.rows.clear();
    out.changes.clear();
    const size_t n = lines.size();
    int before = 0;   // the last line of the old file that was seen
    const auto same = [&](size_t i) {
        Row r;
        r.l = static_cast<int>(i);
        if (two) r.r = r.l;
        out.rows.push_back(r);
    };
    for (size_t i = 0; i < n;) {
        const VDataDiffLine& l = lines[i];
        if (l.kind == L_FILE) {
            Row r;
            r.kind = R_FILE;
            r.l = r.r = static_cast<int>(i);
            out.rows.push_back(r);
            before = 0;
            ++i;
        } else if (l.kind == L_HUNK) {
            Row r;
            r.kind = R_GAP;
            r.l = r.r = static_cast<int>(i);
            for (size_t j = i + 1; j < n && lines[j].kind < L_HUNK; ++j) {
                if (lines[j].line_a <= 0) continue;
                r.n = std::max(0, lines[j].line_a - before - 1);
                break;
            }
            if (r.n > 0) out.rows.push_back(r);   // it starts with the first line: nothing is left out
            ++i;
        } else if (l.kind == L_SAME) {
            size_t end = i;
            while (end < n && lines[end].kind == L_SAME) ++end;
            const size_t head = i > 0 && changed(lines[i - 1]) ? kContext : 0;
            const size_t tail = end < n && changed(lines[end]) ? kContext : 0;
            const size_t len = end - i;
            const bool edge = (i > 0 && lines[i - 1].kind == L_HUNK) || (end < n && lines[end].kind == L_HUNK);
            if (all || edge || len < head + tail + 2 || open.count(static_cast<int>(i + head)) != 0) {
                for (size_t k = i; k < end; ++k) same(k);
            } else {
                for (size_t k = i; k < i + head; ++k) same(k);
                Row r;
                r.kind = R_FOLD;
                r.l = r.r = static_cast<int>(i + head);
                r.n = static_cast<int>(len - head - tail);
                out.rows.push_back(r);
                for (size_t k = end - tail; k < end; ++k) same(k);
            }
            before = lines[end - 1].line_a;
            i = end;
        } else {
            const size_t end = change_end(lines, i);
            const int change = static_cast<int>(out.changes.size());
            out.changes.push_back(static_cast<int>(out.rows.size()));
            const size_t first = out.rows.size();
            if (!two) {
                for (size_t k = i; k < end; ++k) {
                    Row r;
                    r.l = static_cast<int>(k);
                    out.rows.push_back(r);
                }
            } else {
                std::vector<int> a, b;
                for (size_t k = i; k < end; ++k) (lines[k].kind == L_REMOVED ? a : b).push_back(static_cast<int>(k));
                for (size_t k = 0; k < std::max(a.size(), b.size()); ++k) {
                    Row r;
                    if (k < a.size()) r.l = a[k];
                    if (k < b.size()) r.r = b[k];
                    out.rows.push_back(r);
                }
            }
            out.rows[first].change = change;
            for (size_t k = i; k < end; ++k) before = std::max(before, lines[k].line_a);
            i = end;
        }
    }
}

void marks(const std::vector<VDataDiffLine>& lines, std::vector<Mark>& out) {
    out.assign(lines.size(), Mark());
    for (size_t i = 0; i < lines.size(); ++i) {
        if (!changed(lines[i])) continue;
        const size_t end = change_end(lines, i);
        std::vector<size_t> a, b;
        for (size_t k = i; k < end; ++k) (lines[k].kind == L_REMOVED ? a : b).push_back(k);
        for (size_t k = 0; k < std::min(a.size(), b.size()); ++k) {
            const std::wstring &x = lines[a[k]].text, &y = lines[b[k]].text;
            const size_t least = std::min(x.size(), y.size());
            size_t p = 0, q = 0;
            while (p < least && x[p] == y[p]) ++p;
            while (q < least - p && x[x.size() - 1 - q] == y[y.size() - 1 - q]) ++q;
            if (p > 0 && x[p - 1] >= 0xD800 && x[p - 1] < 0xDC00) --p;   // not through a pair of surrogates
            if (q > 0 && x[x.size() - q] >= 0xDC00 && x[x.size() - q] < 0xE000) --q;
            size_t common = 0;   // two lines that share nothing but spaces are not one line that changed
            for (size_t c = 0; c < p; ++c) common += iswspace(x[c]) ? 0u : 1u;
            for (size_t c = x.size() - q; c < x.size(); ++c) common += iswspace(x[c]) ? 0u : 1u;
            if (common < 3) continue;
            out[a[k]] = {static_cast<int>(p), static_cast<int>(x.size() - q)};
            out[b[k]] = {static_cast<int>(p), static_cast<int>(y.size() - q)};
        }
        i = end - 1;
    }
}

int changes(const std::vector<VDataDiffLine>& lines) {
    int n = 0;
    for (size_t i = 0; i < lines.size(); ++i) n += changed(lines[i]) && (i == 0 || !changed(lines[i - 1])) ? 1 : 0;
    return n;
}

void counts(const std::vector<VDataDiffLine>& lines, int& added, int& removed) {
    added = removed = 0;
    for (const VDataDiffLine& l : lines) {
        if (l.kind == L_ADDED) ++added;
        else if (l.kind == L_REMOVED) ++removed;
    }
}

std::wstring unified(const std::vector<VDataDiffLine>& lines, const std::wstring& a, const std::wstring& b) {
    std::wstring out;
    const size_t n = lines.size();
    const auto names = [&](const std::wstring& x, const std::wstring& y) { out += L"--- " + x + L"\n+++ " + y + L"\n"; };
    if ((n == 0 || lines[0].kind != L_FILE) && changes(lines) > 0) names(a, b);
    int la = 0, lb = 0;   // the last lines passed
    size_t i = 0;
    while (i < n) {
        if (lines[i].kind == L_FILE) {
            names(lines[i].text, lines[i].text);
            la = lb = 0;
            ++i;
            continue;
        }
        if (!changed(lines[i])) {
            if (lines[i].kind == L_SAME) la = lines[i].line_a, lb = lines[i].line_b;
            ++i;
            continue;
        }
        size_t from = i, to = i, equal = 0;
        while (from > 0 && i - from < kContext && lines[from - 1].kind == L_SAME) --from;
        for (size_t k = i; k < n && lines[k].kind < L_HUNK; ++k) {   // up to a stretch of equal lines too long to be in one piece
            if (changed(lines[k])) to = k + 1, equal = 0;
            else if (++equal > 2 * kContext) break;
        }
        size_t tail = 0;
        while (to < n && tail < kContext && lines[to].kind == L_SAME) ++to, ++tail;
        int na = 0, nb = 0;
        std::wstring body;
        for (size_t k = from; k < to; ++k) {
            const VDataDiffLine& l = lines[k];
            if (l.kind != L_ADDED) ++na, la = std::max(la, l.line_a);
            if (l.kind != L_REMOVED) ++nb, lb = std::max(lb, l.line_b);
            body += l.kind == L_ADDED ? L'+' : l.kind == L_REMOVED ? L'-' : L' ';
            body += l.text;
            body += L'\n';
        }
        const int sa = na > 0 ? la - na + 1 : la, sb = nb > 0 ? lb - nb + 1 : lb;
        out += L"@@ -" + std::to_wstring(sa) + (na == 1 ? L"" : L"," + std::to_wstring(na)) + L" +" + std::to_wstring(sb) +
               (nb == 1 ? L"" : L"," + std::to_wstring(nb)) + L" @@\n" + body;
        i = to;
    }
    return out;
}

namespace {

bool starts(const std::wstring& s, const wchar_t* with) { return s.compare(0, std::wcslen(with), with) == 0; }

// "@@ -12,3 +14,8 @@"
bool hunk_head(const std::wstring& s, int& a, int& na, int& b, int& nb) {
    if (!starts(s, L"@@ -")) return false;
    const wchar_t* p = s.c_str() + 4;
    const auto number = [&](int& v) {
        if (*p < L'0' || *p > L'9') return false;
        long long n = 0;
        while (*p >= L'0' && *p <= L'9') n = std::min<long long>(n * 10 + (*p++ - L'0'), 1000000000);
        v = static_cast<int>(n);
        return true;
    };
    na = nb = 1;
    if (!number(a) || (*p == L',' && (++p, !number(na)))) return false;
    if (*p++ != L' ' || *p++ != L'+') return false;
    return number(b) && !(*p == L',' && (++p, !number(nb))) && starts(p, L" @@");
}

// The name after "--- " or "+++ ": without the time, the quotes and "a/", "b/".
std::wstring name_of(std::wstring s) {
    if (const size_t tab = s.find(L'\t'); tab != std::wstring::npos) s.resize(tab);
    while (!s.empty() && (s.back() == L' ' || s.back() == L'\r')) s.pop_back();
    if (s.size() > 1 && s[0] == L'"' && s.back() == L'"') s = s.substr(1, s.size() - 2);
    if (s == L"/dev/null") return std::wstring();
    if (s.size() > 2 && (s[0] == L'a' || s[0] == L'b') && s[1] == L'/') s.erase(0, 2);
    return s;
}

}  // namespace

int parse(const std::vector<std::wstring>& text, std::vector<VDataDiffLine>& out) {
    out.clear();
    std::wstring from, to;   // the names of the file that is coming
    int files = 0, a = 0, b = 0, na = 0, nb = 0;
    size_t head = 0;
    bool named = false;      // the names are for a file that has not begun yet
    const auto begin = [&] {
        head = out.size();
        out.push_back({L_FILE, 0, 0, !to.empty() ? to : from});
        ++files;
        named = false;
    };
    for (size_t i = 0; i < text.size(); ++i) {
        const std::wstring& s = text[i];
        if (na > 0 || nb > 0) {
            const wchar_t k = s.empty() ? L' ' : s[0];
            const std::wstring rest = s.empty() ? s : s.substr(1);
            if (k == L'\\') continue;
            if (k == L'+' && nb > 0) {
                out.push_back({L_ADDED, 0, b++, rest});
                --nb;
                ++out[head].line_a;
                continue;
            }
            if (k == L'-' && na > 0) {
                out.push_back({L_REMOVED, a++, 0, rest});
                --na;
                ++out[head].line_b;
                continue;
            }
            if (k == L' ' && na > 0 && nb > 0) {
                out.push_back({L_SAME, a++, b++, rest});
                --na;
                --nb;
                continue;
            }
            na = nb = 0;   // cut short: what follows is read as usual
        }
        if (starts(s, L"diff --git ")) {
            if (named && !from.empty()) begin();   // the one before had no lines: renamed, binary
            from.clear();
            to.clear();
            const size_t half = s.rfind(L" b/");
            if (half != std::wstring::npos) from = to = name_of(s.substr(half + 1));
            named = !from.empty();
        } else if (starts(s, L"--- ") && i + 1 < text.size() && starts(text[i + 1], L"+++ ")) {
            from = name_of(s.substr(4));
            to = name_of(text[i + 1].substr(4));
            named = true;
            ++i;
        } else if (hunk_head(s, a, na, b, nb)) {
            if (named || files == 0) begin();
            out.push_back({L_HUNK, 0, 0, s});
        }
    }
    if (named && files > 0) begin();
    if (changes(out) == 0) {
        out.clear();
        return 0;
    }
    return files;
}

bool is_patch_name(const std::wstring& path) {
    const size_t dot = path.rfind(L'.');
    if (dot == std::wstring::npos) return false;
    std::wstring e = path.substr(dot + 1);
    for (wchar_t& c : e) c = static_cast<wchar_t>(towlower(c));
    return e == L"diff" || e == L"patch";
}

void find(const std::vector<VDataDiffLine>& lines, const std::wstring& what, std::vector<Hit>& out) {
    out.clear();
    if (what.empty()) return;
    const auto low = [](const std::wstring& s) {
        std::wstring o = s;
        for (wchar_t& c : o) c = static_cast<wchar_t>(towlower(c));
        return o;
    };
    const std::wstring w = low(what);
    for (size_t i = 0; i < lines.size() && out.size() < 100000; ++i) {
        if (lines[i].kind == L_HUNK || lines[i].text.size() < w.size()) continue;
        const std::wstring s = low(lines[i].text);
        for (size_t p = s.find(w); p != std::wstring::npos; p = s.find(w, p + w.size())) {
            out.push_back({static_cast<int>(i), static_cast<int>(p), static_cast<int>(w.size())});
        }
    }
}

std::wstring no_tabs(const std::wstring& s, std::vector<int>* at) {
    if (at) at->clear();
    std::wstring o;
    for (wchar_t c : s) {
        if (at) at->push_back(static_cast<int>(o.size()));
        if (c == L'\t') o.append(4 - o.size() % 4, L' ');
        else o += c;
    }
    if (at) at->push_back(static_cast<int>(o.size()));
    return o;
}

void wrap(const std::wstring& s, int cols, std::vector<int>& starts) {
    starts.assign(1, 0);
    const size_t w = static_cast<size_t>(std::max(8, cols));
    size_t at = 0;
    while (s.size() - at > w) {
        size_t end = at + w;
        for (size_t k = end; k > at + w / 2; --k) {
            if (s[k - 1] == L' ') {
                end = k;
                break;
            }
        }
        if (s[end] >= 0xDC00 && s[end] < 0xE000) --end;
        starts.push_back(static_cast<int>(end));
        at = end;
    }
}

}  // namespace diff_view
