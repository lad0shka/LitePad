// text_doc.cpp - the text of the editor (text_doc.h).
#include "text_doc.h"
#include "text_search.h"
#include <windows.h>
#include <algorithm>
#include <climits>
#include <cwctype>
#include <regex>
#include <unordered_set>

namespace {

constexpr size_t kUndoBytes = 256u << 20;   // the oldest steps go beyond that

bool word_ch(wchar_t c) { return iswalnum(c) || c == L'_' || (c >= 0xD800 && c <= 0xDFFF); }
bool blank_ch(wchar_t c) { return c == L' ' || c == L'\t'; }
bool is_low(wchar_t c) { return IS_LOW_SURROGATE(c) != 0; }
bool is_high(wchar_t c) { return IS_HIGH_SURROGATE(c) != 0; }

const wchar_t* nl_text(uint8_t kind) { return kind == NL_CRLF ? L"\r\n" : kind == NL_CR ? L"\r" : L"\n"; }

int indent_of(const std::wstring& s) {
    size_t i = 0;
    while (i < s.size() && blank_ch(s[i])) ++i;
    return static_cast<int>(i);
}

// Line breaks of any kind as \n.
std::wstring one_break(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == L'\r') {
            if (i + 1 < s.size() && s[i + 1] == L'\n') continue;
            out.push_back(L'\n');
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

bool same_ci(const std::wstring& s, size_t at, const std::wstring& what) {
    return s.size() >= at + what.size() &&
           CompareStringOrdinal(s.c_str() + at, static_cast<int>(what.size()), what.c_str(), static_cast<int>(what.size()), TRUE) == CSTR_EQUAL;
}

// Where p is after the edits: `after`, for a place where something was inserted, behind it.
TextPos moved(TextPos p, const std::vector<TextEdit>& e, const std::vector<TextEdit>& back, bool after) {
    size_t i = static_cast<size_t>(std::upper_bound(e.begin(), e.end(), p, [](TextPos x, const TextEdit& y) { return x < y.a; }) - e.begin());
    if (i == 0) return p;
    --i;
    const TextPos b = e[i].b, nb = back[i].b;
    if (p == e[i].a && !(after && e[i].a == b)) return back[i].a;
    if (p < b) return nb;
    if (p.l == b.l) return {nb.l, nb.c + p.c - b.c};
    return {p.l + nb.l - b.l, p.c};
}

}  // namespace

void TextDoc::load(std::vector<std::wstring> l, std::vector<uint8_t> ends, uint8_t newline, bool last_nl) {
    lines = std::move(l);
    if (lines.empty()) lines.emplace_back();
    eol = std::move(ends);
    if (eol.size() != lines.size()) eol.clear();
    nl = newline;
    final_nl = last_nl;
    dirty = format_ = typing_ = false;
    cl = cc = al = ac = 0;
    more.clear();
    undo_.clear();
    redo_.clear();
    undo_bytes_ = 0;
    saved_at_ = 0;
    changed_from = 0;
    clear_marks();
    find_unit();
}

std::wstring TextDoc::text() const {
    size_t n = 0;
    for (const std::wstring& s : lines) n += s.size() + 2;
    std::wstring out;
    out.reserve(n);
    for (size_t i = 0; i < lines.size(); ++i) {
        out += lines[i];
        if (i + 1 < lines.size() || final_nl) out += nl_text(eol.empty() ? nl : eol[i]);
    }
    return out;
}

void TextDoc::set_nl(uint8_t kind) {
    eol.clear();
    nl = kind;
    typing_ = false;
}

void TextDoc::format_changed() { dirty = format_ = true; }

void TextDoc::saved() {
    dirty = format_ = typing_ = false;
    saved_at_ = static_cast<long long>(undo_.size());
    clear_marks();
}

void TextDoc::clear_marks() { mark.assign(lines.size(), 0); }

// The indentation most lines go on by; a tab when there is none to learn from.
void TextDoc::find_unit() {
    int tabs = 0, by[9] = {}, last = 0;
    const size_t n = std::min<size_t>(lines.size(), 2000);
    for (size_t i = 0; i < n; ++i) {
        const std::wstring& s = lines[i];
        const int in = indent_of(s);
        if (in == static_cast<int>(s.size())) continue;
        if (in > 0 && s[0] == L'\t') {
            ++tabs;
            continue;
        }
        const int d = in - last;
        if (d >= 2 && d <= 8) ++by[d];
        last = in;
    }
    const int best = static_cast<int>(std::max_element(by, by + 9) - by);
    unit_ = by[best] > tabs ? best : 0;
}

// --- carets ---

void TextDoc::set_caret(TextPos at, TextPos from) {
    more.clear();
    cl = at.l;
    cc = at.c;
    al = from.l;
    ac = from.c;
}

std::vector<TextCaret> TextDoc::carets(size_t* main) const {
    std::vector<TextCaret> all;
    all.reserve(more.size() + 1);
    const TextCaret m = caret();
    all.push_back(m);
    all.insert(all.end(), more.begin(), more.end());
    std::sort(all.begin(), all.end(), [](const TextCaret& a, const TextCaret& b) { return a.lo() < b.lo() || (a.lo() == b.lo() && a.hi() < b.hi()); });
    if (main) {
        *main = 0;
        while (!(all[*main].at == m.at && all[*main].from == m.from)) ++*main;
    }
    return all;
}

void TextDoc::set_carets(std::vector<TextCaret> all, size_t main) {
    if (all.empty()) return;
    const TextPos keep = all[std::min(main, all.size() - 1)].at;
    std::sort(all.begin(), all.end(), [](const TextCaret& a, const TextCaret& b) { return a.lo() < b.lo() || (a.lo() == b.lo() && a.hi() < b.hi()); });
    std::vector<TextCaret> out;
    size_t m = 0;
    for (const TextCaret& c : all) {
        TextCaret* p = out.empty() ? nullptr : &out.back();
        if (p && (c.lo() < p->hi() || (c.lo() == p->hi() && (c.empty() || p->empty())))) {
            const TextPos lo = p->lo(), hi = std::max(p->hi(), c.hi());
            const bool back = p->empty() ? c.at < c.from : p->at < p->from;
            *p = back ? TextCaret{lo, hi} : TextCaret{hi, lo};
        } else {
            out.push_back(c);
        }
        if (c.at == keep) m = out.size() - 1;
    }
    const TextCaret c = out[m];
    set_caret(c.at, c.from);
    out.erase(out.begin() + static_cast<ptrdiff_t>(m));
    more = std::move(out);
}

bool TextDoc::add_caret(TextPos at) {
    at = clamp(at);
    typing_ = false;
    std::vector<TextCaret> all = carets();
    for (size_t i = 0; i < all.size(); ++i) {
        if (at < all[i].lo() || all[i].hi() < at) continue;
        if (all.size() == 1) return false;
        all.erase(all.begin() + static_cast<ptrdiff_t>(i));
        set_carets(all, all.size() - 1);
        return true;
    }
    all.push_back({at, at});
    set_carets(all, all.size() - 1);
    return true;
}

bool TextDoc::has_selection() const {
    if (cl != al || cc != ac) return true;
    return std::any_of(more.begin(), more.end(), [](const TextCaret& c) { return !c.empty(); });
}

std::wstring TextDoc::selection() const {
    std::wstring out;
    bool first = true;
    for (const TextCaret& c : carets()) {
        if (c.empty()) continue;
        if (!first) out += L"\r\n";
        first = false;
        const TextPos a = c.lo(), b = c.hi();
        for (int l = a.l; l <= b.l; ++l) {
            const std::wstring& s = lines[static_cast<size_t>(l)];
            const size_t from = l == a.l ? static_cast<size_t>(a.c) : 0, to = l == b.l ? static_cast<size_t>(b.c) : s.size();
            out.append(s, from, to - from);
            if (l < b.l) out += L"\r\n";
        }
    }
    return out;
}

TextPos TextDoc::clamp(TextPos p) const {
    p.l = std::max(0, std::min(static_cast<int>(lines.size()) - 1, p.l));
    const std::wstring& s = lines[static_cast<size_t>(p.l)];
    p.c = std::max(0, std::min(len(p.l), p.c));
    if (p.c > 0 && p.c < len(p.l) && is_low(s[static_cast<size_t>(p.c)]) && is_high(s[static_cast<size_t>(p.c) - 1])) --p.c;
    return p;
}

TextPos TextDoc::left(TextPos p) const {
    if (p.c == 0) return p.l > 0 ? TextPos{p.l - 1, len(p.l - 1)} : p;
    return clamp({p.l, p.c - 1});
}

TextPos TextDoc::right(TextPos p) const {
    if (p.c >= len(p.l)) return p.l + 1 < static_cast<int>(lines.size()) ? TextPos{p.l + 1, 0} : p;
    const TextPos q = {p.l, p.c + 1};
    return clamp(q) == q ? q : TextPos{p.l, p.c + 2};
}

TextPos TextDoc::word_left(TextPos p) const {
    if (p.c == 0) return left(p);
    const std::wstring& s = lines[static_cast<size_t>(p.l)];
    while (p.c > 0 && !word_ch(s[static_cast<size_t>(p.c) - 1])) --p.c;
    while (p.c > 0 && word_ch(s[static_cast<size_t>(p.c) - 1])) --p.c;
    return p;
}

TextPos TextDoc::word_right(TextPos p) const {
    if (p.c >= len(p.l)) return right(p);
    const std::wstring& s = lines[static_cast<size_t>(p.l)];
    while (p.c < len(p.l) && word_ch(s[static_cast<size_t>(p.c)])) ++p.c;
    while (p.c < len(p.l) && !word_ch(s[static_cast<size_t>(p.c)])) ++p.c;
    return p;
}

std::pair<int, int> TextDoc::word_at(TextPos p) const {
    const std::wstring& s = lines[static_cast<size_t>(p.l)];
    int a = p.c, b = p.c;
    while (a > 0 && word_ch(s[static_cast<size_t>(a) - 1])) --a;
    while (b < len(p.l) && word_ch(s[static_cast<size_t>(b)])) ++b;
    return {a, b};
}

// --- changes ---

std::wstring TextDoc::range(TextPos a, TextPos b, std::vector<uint8_t>* ends) const {
    std::wstring out;
    for (int l = a.l; l <= b.l; ++l) {
        const std::wstring& s = lines[static_cast<size_t>(l)];
        const size_t from = l == a.l ? static_cast<size_t>(a.c) : 0, to = l == b.l ? static_cast<size_t>(b.c) : s.size();
        out.append(s, from, to - from);
        if (l == b.l) break;
        out.push_back(L'\n');
        if (ends && !eol.empty()) ends->push_back(eol[static_cast<size_t>(l)]);
    }
    return out;
}

// Applies the edits (in the order of the text, places as before the first of them) and returns what takes them back,
// with places as after the last. The lines between the first and the last are gone through once.
std::vector<TextEdit> TextDoc::apply(const std::vector<TextEdit>& e) {
    std::vector<TextEdit> back(e.size());
    const int first = e.front().a.l, last = e.back().b.l;
    const bool ends = !eol.empty();
    std::vector<std::wstring> out;
    std::vector<uint8_t> out_eol, out_mark;
    std::wstring cur;
    uint8_t cur_mark = 0;
    bool touched = false;   // an edit set the mark of this line
    TextPos at = {first, 0};
    const auto line_done = [&](uint8_t kind) {
        out.push_back(std::move(cur));
        cur.clear();
        out_mark.push_back(cur_mark);
        cur_mark = 0;
        touched = false;
        if (ends) out_eol.push_back(kind);
    };
    const auto copy_to = [&](TextPos p) {
        while (at.l < p.l) {
            std::wstring& s = lines[static_cast<size_t>(at.l)];
            if (at.c == 0 && cur.empty()) cur = std::move(s);
            else cur.append(s, static_cast<size_t>(at.c), std::wstring::npos);
            if (!touched) cur_mark = mark[static_cast<size_t>(at.l)];
            line_done(ends ? eol[static_cast<size_t>(at.l)] : 0);
            ++at.l;
            at.c = 0;
        }
        if (p.c > at.c) cur.append(lines[static_cast<size_t>(p.l)], static_cast<size_t>(at.c), static_cast<size_t>(p.c - at.c));
        at = p;
    };
    const auto here = [&] { return TextPos{first + static_cast<int>(out.size()), static_cast<int>(cur.size())}; };
    for (size_t i = 0; i < e.size(); ++i) {
        copy_to(e[i].a);
        TextEdit& b = back[i];
        b.a = here();
        b.text = range(e[i].a, e[i].b, &b.ends);
        b.marks.assign(mark.begin() + e[i].a.l, mark.begin() + e[i].b.l + 1);
        const std::wstring& t = e[i].text;
        const std::vector<uint8_t>& m = e[i].marks;
        size_t line = 0, from = 0;
        cur_mark = m.empty() ? uint8_t(1) : m[0];
        for (size_t k = 0; k < t.size(); ++k) {
            if (t[k] != L'\n') continue;
            cur.append(t, from, k - from);
            line_done(line < e[i].ends.size() ? e[i].ends[line] : nl);
            ++line;
            cur_mark = line < m.size() ? m[line] : uint8_t(1);
            from = k + 1;
        }
        cur.append(t, from, std::wstring::npos);
        touched = true;
        b.b = here();
        at = e[i].b;
    }
    cur.append(lines[static_cast<size_t>(last)], static_cast<size_t>(at.c), std::wstring::npos);
    line_done(ends ? eol[static_cast<size_t>(last)] : 0);

    const auto put = [first, last](auto& to, auto& from) {
        const size_t had = static_cast<size_t>(last - first + 1), both = std::min(had, from.size());
        std::move(from.begin(), from.begin() + static_cast<ptrdiff_t>(both), to.begin() + first);
        if (from.size() > had) {
            to.insert(to.begin() + last + 1, std::make_move_iterator(from.begin() + static_cast<ptrdiff_t>(both)), std::make_move_iterator(from.end()));
        } else {
            to.erase(to.begin() + first + static_cast<ptrdiff_t>(both), to.begin() + last + 1);
        }
    };
    put(lines, out);
    put(mark, out_mark);
    if (ends) put(eol, out_eol);
    changed_from = changed_from < 0 ? first : std::min(changed_from, first);
    return back;
}

// Typing goes on: the step before takes the new one in. Each caret types or deletes right where it did the last time.
bool TextDoc::join(const std::vector<TextEdit>& e, std::vector<TextEdit>& back, Kind kind) {
    if (!typing_ || undo_.empty() || kind == K_OTHER || undo_.back().kind != kind || undo_.back().back.size() != e.size() ||
        saved_at_ == static_cast<long long>(undo_.size())) {
        return false;
    }
    std::vector<TextEdit>& was = undo_.back().back;
    for (size_t i = 0; i < e.size(); ++i) {
        const bool goes_on = kind == K_BACK ? e[i].b == was[i].a : e[i].a == was[i].b;
        if (!goes_on || was[i].a.l != was[i].b.l || e[i].a.l != e[i].b.l || back[i].a.l != back[i].b.l) return false;
    }
    size_t grown = 0;
    for (size_t i = 0; i < e.size(); ++i) {
        const int typed = was[i].b.c - was[i].a.c;
        was[i].a = {back[i].a.l, back[i].a.c - typed};
        was[i].b = back[i].b;
        grown += back[i].text.size() * sizeof(wchar_t);
        if (kind == K_BACK) was[i].text.insert(0, back[i].text);
        else was[i].text += back[i].text;
    }
    undo_.back().bytes += grown;
    undo_bytes_ += grown;
    return true;
}

bool TextDoc::run(std::vector<TextEdit> e, Kind kind, const std::function<void(const std::vector<TextEdit>&, const std::vector<TextEdit>&)>& place) {
    const bool any = std::any_of(e.begin(), e.end(), [](const TextEdit& x) { return x.a != x.b || !x.text.empty(); });
    if (!any) return false;
    Step s;
    s.before = carets(&s.main_before);
    s.kind = kind;
    std::vector<TextEdit> back = apply(e);
    place(e, back);
    if (saved_at_ > static_cast<long long>(undo_.size())) saved_at_ = -1;
    redo_.clear();
    if (join(e, back, kind)) {
        undo_.back().after = carets(&undo_.back().main_after);
    } else {
        s.back = std::move(back);
        s.after = carets(&s.main_after);
        for (const TextEdit& x : s.back) s.bytes += sizeof(TextEdit) + x.text.size() * sizeof(wchar_t) + x.marks.size() + x.ends.size();
        s.bytes += (s.before.size() + s.after.size()) * sizeof(TextCaret);
        undo_bytes_ += s.bytes;
        undo_.push_back(std::move(s));
        size_t drop = 0;
        while (undo_bytes_ > kUndoBytes && drop + 1 < undo_.size()) undo_bytes_ -= undo_[drop++].bytes;
        if (drop) {
            undo_.erase(undo_.begin(), undo_.begin() + static_cast<ptrdiff_t>(drop));
            if (saved_at_ >= 0) saved_at_ = saved_at_ >= static_cast<long long>(drop) ? saved_at_ - static_cast<long long>(drop) : -1;
        }
    }
    typing_ = kind != K_OTHER;
    dirty = true;
    return true;
}

bool TextDoc::step(std::vector<Step>& from, std::vector<Step>& to, bool redo) {
    if (from.empty()) return false;
    Step s = std::move(from.back());
    from.pop_back();
    if (!redo) undo_bytes_ -= std::min(undo_bytes_, s.bytes);
    // Marks tell the difference to the file: beyond the saved step the kept ones do not.
    const long long now = static_cast<long long>(undo_.size()) + (redo ? 1 : 0);
    if (redo || (saved_at_ >= 0 && now < saved_at_)) {
        for (TextEdit& x : s.back) x.marks.clear();
    }
    s.back = apply(s.back);
    if (redo) set_carets(s.after, s.main_after);
    else set_carets(s.before, s.main_before);
    if (redo) undo_bytes_ += s.bytes;
    to.push_back(std::move(s));
    typing_ = false;
    const bool as_saved = saved_at_ == static_cast<long long>(undo_.size());
    if (as_saved) clear_marks();
    dirty = format_ || !as_saved;
    return true;
}

bool TextDoc::undo() { return step(undo_, redo_, false); }
bool TextDoc::redo() { return step(redo_, undo_, true); }

// One edit for each caret, in their order; each ends up behind its text.
bool TextDoc::at_carets(std::vector<TextEdit> e, Kind kind) {
    size_t main = 0;
    (void)carets(&main);
    return run(std::move(e), kind, [this, main](const std::vector<TextEdit>&, const std::vector<TextEdit>& back) {
        std::vector<TextCaret> all;
        for (const TextEdit& b : back) all.push_back({b.b, b.b});
        set_carets(std::move(all), main);
    });
}

// Edits of lines: the carets and the selections stay on their text.
bool TextDoc::lines_edit(std::vector<TextEdit> e) {
    size_t main = 0;
    std::vector<TextCaret> all = carets(&main);
    return run(std::move(e), K_OTHER, [&](const std::vector<TextEdit>& ed, const std::vector<TextEdit>& back) {
        for (TextCaret& c : all) {
            const bool one = c.empty(), fwd = c.from < c.at;
            const TextPos lo = moved(c.lo(), ed, back, one), hi = one ? lo : moved(c.hi(), ed, back, true);
            c = fwd ? TextCaret{hi, lo} : TextCaret{lo, hi};
        }
        set_carets(all, main);
    });
}

bool TextDoc::edit(std::vector<TextEdit> e, bool keep_carets) {
    if (e.empty()) return false;
    for (TextEdit& x : e) x.text = one_break(x.text);
    if (keep_carets) return lines_edit(std::move(e));
    return run(std::move(e), K_OTHER, [this](const std::vector<TextEdit>&, const std::vector<TextEdit>& back) { set_caret(back.back().b); });
}

bool TextDoc::insert(const std::wstring& s, bool typed) {
    const std::vector<TextCaret> all = carets();
    std::vector<std::wstring> parts;
    const std::wstring own = one_break(s);
    if (all.size() > 1 && !typed) {   // as many lines as carets: a line for each
        std::wstring cur;
        for (wchar_t c : own) {
            if (c == L'\n') {
                parts.push_back(std::move(cur));
                cur.clear();
            } else {
                cur.push_back(c);
            }
        }
        if (!cur.empty()) parts.push_back(std::move(cur));
        if (parts.size() != all.size()) parts.clear();
    }
    std::vector<TextEdit> e;
    for (size_t i = 0; i < all.size(); ++i) e.push_back({all[i].lo(), all[i].hi(), parts.empty() ? own : parts[i], {}, {}});
    if (typed && !s.empty() && !blank_ch(s[0])) {   // a word is a step, with the spaces after it
        const TextPos p = all[0].lo();
        if (p.c > 0 && blank_ch(lines[static_cast<size_t>(p.l)][static_cast<size_t>(p.c) - 1])) typing_ = false;
    }
    if (typed && has_selection()) typing_ = false;
    return at_carets(std::move(e), typed ? K_TYPE : K_OTHER);
}

bool TextDoc::new_line() {
    std::vector<TextEdit> e;
    for (const TextCaret& c : carets()) {
        const TextPos a = c.lo();
        const std::wstring& s = lines[static_cast<size_t>(a.l)];
        e.push_back({a, c.hi(), L"\n" + s.substr(0, static_cast<size_t>(std::min(indent_of(s), a.c))), {}, {}});
    }
    return at_carets(std::move(e), K_OTHER);
}

bool TextDoc::erase(bool back, bool word) {
    const bool sel = has_selection();
    std::vector<TextEdit> e;
    TextPos done = {-1, 0};
    for (const TextCaret& c : carets()) {
        TextPos a = c.lo(), b = c.hi();
        if (!sel && back) a = word ? word_left(a) : left(a);
        else if (!sel) b = word ? word_right(b) : right(b);
        a = std::max(a, done);   // two carets in one word
        b = std::max(a, b);
        done = b;
        e.push_back({a, b, std::wstring(), {}, {}});
    }
    return at_carets(std::move(e), sel || word ? K_OTHER : back ? K_BACK : K_DEL);
}

// --- commands for lines ---

// The lines of the carets, [first, last], those that touch as one. A selection that ends at the start of a line does not
// reach into it.
std::vector<std::pair<int, int>> TextDoc::blocks(bool or_all) const {
    if (or_all && !has_selection()) return {{0, static_cast<int>(lines.size()) - 1}};
    std::vector<std::pair<int, int>> out;
    for (const TextCaret& c : carets()) {
        const int a = c.lo().l;
        int b = c.hi().l;
        if (b > a && c.hi().c == 0) --b;
        if (!out.empty() && a <= out.back().second + 1) out.back().second = std::max(out.back().second, b);
        else out.emplace_back(a, b);
    }
    return out;
}

bool TextDoc::tab() {
    for (const TextCaret& c : carets()) {
        if (c.at.l != c.from.l) return indent();
    }
    std::vector<TextEdit> e;
    for (const TextCaret& c : carets()) {
        std::wstring t = L"\t";
        if (unit_ > 0) {
            int v = 0;
            const std::wstring& s = lines[static_cast<size_t>(c.lo().l)];
            for (int i = 0; i < c.lo().c; ++i) v = s[static_cast<size_t>(i)] == L'\t' ? (v / 4 + 1) * 4 : v + 1;
            t.assign(static_cast<size_t>(unit_ - v % unit_), L' ');
        }
        e.push_back({c.lo(), c.hi(), t, {}, {}});
    }
    return at_carets(std::move(e), K_OTHER);
}

bool TextDoc::indent() {
    std::vector<TextEdit> e;
    const std::wstring unit = indent_unit();
    const std::vector<std::pair<int, int>> all = blocks(false);
    const bool one = all.size() == 1 && all[0].first == all[0].second;
    for (const auto& b : all) {
        for (int l = b.first; l <= b.second; ++l) {
            if (one || len(l) > 0) e.push_back({{l, 0}, {l, 0}, unit, {}, {}});
        }
    }
    return !e.empty() && lines_edit(std::move(e));
}

bool TextDoc::outdent() {
    std::vector<TextEdit> e;
    const int wide = unit_ > 0 ? unit_ : 4;
    for (const auto& b : blocks(false)) {
        for (int l = b.first; l <= b.second; ++l) {
            const std::wstring& s = lines[static_cast<size_t>(l)];
            int n = 0;
            while (n < len(l) && n < wide && s[static_cast<size_t>(n)] == L' ') ++n;
            if (n < wide && n < len(l) && s[static_cast<size_t>(n)] == L'\t') ++n;
            if (n > 0) e.push_back({{l, 0}, {l, n}, std::wstring(), {}, {}});
        }
    }
    return !e.empty() && lines_edit(std::move(e));
}

bool TextDoc::comment(const TextComment& how) {
    if (!how.any()) return false;
    const bool wrap = *how.line == 0;
    const std::wstring open = wrap ? how.open : how.line, close = how.close;
    const bool word = !wrap && iswalpha(open.back());   // rem
    struct Row {
        int l, in, end;
    };
    std::vector<Row> rows;
    int least = INT_MAX;
    bool all_on = true;
    for (const auto& b : blocks(false)) {
        for (int l = b.first; l <= b.second; ++l) {
            const std::wstring& s = lines[static_cast<size_t>(l)];
            const int in = indent_of(s);
            if (in == len(l)) continue;
            int end = len(l);
            while (end > in && blank_ch(s[static_cast<size_t>(end) - 1])) --end;
            rows.push_back({l, in, end});
            least = std::min(least, in);
            const size_t after = static_cast<size_t>(in) + open.size();
            bool on = same_ci(s, static_cast<size_t>(in), open) && (!word || after == s.size() || blank_ch(s[after]));
            if (on && wrap) {
                on = end - in >= static_cast<int>(open.size() + close.size()) && same_ci(s, static_cast<size_t>(end) - close.size(), close);
            }
            all_on = all_on && on;
        }
    }
    if (rows.empty()) return false;
    std::vector<TextEdit> e;
    for (const Row& r : rows) {
        const std::wstring& s = lines[static_cast<size_t>(r.l)];
        if (all_on) {
            int a = r.in + static_cast<int>(open.size()), z = r.end - static_cast<int>(wrap ? close.size() : 0);
            if (a < z && s[static_cast<size_t>(a)] == L' ') ++a;
            if (wrap && z > a && s[static_cast<size_t>(z) - 1] == L' ') --z;
            e.push_back({{r.l, r.in}, {r.l, a}, std::wstring(), {}, {}});
            if (wrap) e.push_back({{r.l, z}, {r.l, r.end}, std::wstring(), {}, {}});
        } else {
            const int at = wrap ? r.in : least;
            e.push_back({{r.l, at}, {r.l, at}, open + L" ", {}, {}});
            if (wrap) e.push_back({{r.l, r.end}, {r.l, r.end}, L" " + close, {}, {}});
        }
    }
    return lines_edit(std::move(e));
}

bool TextDoc::move_lines(bool up) {
    const std::vector<std::pair<int, int>> all = blocks(false);
    const int n = static_cast<int>(lines.size());
    if (up ? all.front().first == 0 : all.back().second == n - 1) return false;
    std::vector<TextEdit> e;
    for (const auto& b : all) {   // the line beside the block goes to its other side
        if (up) {
            e.push_back({{b.first - 1, 0}, {b.first, 0}, std::wstring(), {}, {}});
            e.push_back({{b.second, len(b.second)}, {b.second, len(b.second)}, L"\n" + lines[static_cast<size_t>(b.first) - 1], {}, {}});
        } else {
            e.push_back({{b.first, 0}, {b.first, 0}, lines[static_cast<size_t>(b.second) + 1] + L"\n", {}, {}});
            e.push_back({{b.second, len(b.second)}, {b.second + 1, len(b.second + 1)}, std::wstring(), {}, {}});
        }
    }
    size_t main = 0;
    std::vector<TextCaret> cs = carets(&main);
    return run(std::move(e), K_OTHER, [&](const std::vector<TextEdit>&, const std::vector<TextEdit>&) {
        for (TextCaret& c : cs) {
            c.at.l += up ? -1 : 1;
            c.from.l += up ? -1 : 1;
            c.at = clamp(c.at);   // a selection up to the start of the line below the block
            c.from = clamp(c.from);
        }
        set_carets(cs, main);
    });
}

bool TextDoc::duplicate_lines() {
    std::vector<TextEdit> e;
    std::vector<std::pair<int, int>> all = blocks(false);
    for (const auto& b : all) {
        const TextPos end = {b.second, len(b.second)};
        e.push_back({end, end, L"\n" + range({b.first, 0}, end), {}, {}});
    }
    size_t main = 0;
    std::vector<TextCaret> cs = carets(&main);
    return run(std::move(e), K_OTHER, [&](const std::vector<TextEdit>&, const std::vector<TextEdit>&) {
        for (TextCaret& c : cs) {   // on the copy
            int down = 0;
            for (const auto& b : all) {
                if (b.first <= c.lo().l) down += b.second - b.first + 1;
            }
            c.at.l += down;
            c.from.l += down;
            c.at = clamp(c.at);
            c.from = clamp(c.from);
        }
        set_carets(cs, main);
    });
}

bool TextDoc::delete_lines() {
    std::vector<TextEdit> e;
    const int n = static_cast<int>(lines.size());
    for (const auto& b : blocks(false)) {
        if (b.second + 1 < n) e.push_back({{b.first, 0}, {b.second + 1, 0}, std::wstring(), {}, {}});
        else if (b.first > 0) e.push_back({{b.first - 1, len(b.first - 1)}, {b.second, len(b.second)}, std::wstring(), {}, {}});
        else e.push_back({{0, 0}, {b.second, len(b.second)}, std::wstring(), {}, {}});
    }
    const int col = cc;
    size_t main = 0;
    (void)carets(&main);
    return run(std::move(e), K_OTHER, [&](const std::vector<TextEdit>&, const std::vector<TextEdit>& back) {
        std::vector<TextCaret> cs;
        for (const TextEdit& b : back) {
            const TextPos p = clamp({b.a.l, col});
            cs.push_back({p, p});
        }
        set_carets(cs, main);
    });
}

bool TextDoc::sort_lines() {
    std::vector<TextEdit> e;
    for (const auto& b : blocks(true)) {
        std::vector<std::wstring> v(lines.begin() + b.first, lines.begin() + b.second + 1);
        std::stable_sort(v.begin(), v.end(), [](const std::wstring& x, const std::wstring& y) {
            return CompareStringEx(LOCALE_NAME_USER_DEFAULT, LINGUISTIC_IGNORECASE, x.c_str(), static_cast<int>(x.size()), y.c_str(),
                                   static_cast<int>(y.size()), nullptr, nullptr, 0) == CSTR_LESS_THAN;
        });
        if (std::equal(v.begin(), v.end(), lines.begin() + b.first)) continue;
        std::wstring t;
        for (size_t i = 0; i < v.size(); ++i) t += (i ? L"\n" : L"") + v[i];
        e.push_back({{b.first, 0}, {b.second, len(b.second)}, std::move(t), {}, {}});
    }
    return !e.empty() && lines_edit(std::move(e));
}

bool TextDoc::unique_lines() {
    std::vector<TextEdit> e;
    for (const auto& b : blocks(true)) {
        std::unordered_set<std::wstring> seen;
        for (int l = b.first; l <= b.second; ++l) {
            // The first of a block stays, so there is a line before
            if (!seen.insert(lines[static_cast<size_t>(l)]).second) e.push_back({{l - 1, len(l - 1)}, {l, len(l)}, std::wstring(), {}, {}});
        }
    }
    return !e.empty() && lines_edit(std::move(e));
}

bool TextDoc::trim_lines() {
    std::vector<TextEdit> e;
    for (const auto& b : blocks(true)) {
        for (int l = b.first; l <= b.second; ++l) {
            const std::wstring& s = lines[static_cast<size_t>(l)];
            int end = len(l);
            while (end > 0 && blank_ch(s[static_cast<size_t>(end) - 1])) --end;
            if (end < len(l)) e.push_back({{l, end}, {l, len(l)}, std::wstring(), {}, {}});
        }
    }
    return !e.empty() && lines_edit(std::move(e));
}

bool TextDoc::change_case(bool upper) {
    size_t main = 0;
    std::vector<TextCaret> cs = carets(&main);
    const bool sel = has_selection();
    std::vector<TextEdit> e;
    for (const TextCaret& c : cs) {
        TextPos a = c.lo(), b = c.hi();
        if (!sel) {
            const std::pair<int, int> w = word_at(a);
            a.c = w.first;
            b.c = w.second;
        }
        if (a == b || (!e.empty() && a < e.back().b)) continue;
        std::wstring t = range(a, b);
        std::wstring to(t.size(), L'\0');
        if (LCMapStringEx(LOCALE_NAME_INVARIANT, upper ? LCMAP_UPPERCASE : LCMAP_LOWERCASE, t.c_str(), static_cast<int>(t.size()), &to[0],
                          static_cast<int>(to.size()), nullptr, nullptr, 0) != static_cast<int>(t.size()) ||
            to == t) {
            continue;
        }
        e.push_back({a, b, std::move(to), {}, {}});
    }
    return !e.empty() && run(std::move(e), K_OTHER, [&](const std::vector<TextEdit>&, const std::vector<TextEdit>&) { set_carets(cs, main); });
}

// --- search ---

namespace {

const wchar_t* folds() {
    static const std::vector<wchar_t> table = [] {
        std::vector<wchar_t> t(65536);
        for (size_t i = 0; i < t.size(); ++i) t[i] = text_search::fold(static_cast<wchar_t>(i));
        return t;
    }();
    return table.data();
}

std::wstring folded(const std::wstring& s) {
    const wchar_t* f = folds();
    std::wstring out = s;
    for (wchar_t& c : out) c = f[c];
    return out;
}

bool whole_word(const std::wstring& s, size_t at, size_t n) {
    return n > 0 && (at == 0 || !word_ch(s[at - 1]) || !word_ch(s[at])) &&
           (at + n >= s.size() || !word_ch(s[at + n]) || !word_ch(s[at + n - 1]));
}

// The library ignores case only for A-Z: the pattern and the lines are folded instead, but not \W, \S, \u0041.
bool compile(const TextQuery& q, std::wregex& re, std::wstring& err) {
    std::wstring p = q.what;
    if (!q.match_case) {
        const wchar_t* f = folds();
        for (size_t i = 0; i < p.size(); ++i) {
            if (p[i] == L'\\') ++i;
            else p[i] = f[p[i]];
        }
    }
    try {
        re.assign(p, std::regex_constants::ECMAScript | std::regex_constants::optimize);
    } catch (const std::regex_error&) {
        err = L"Not a valid expression";
        return false;
    }
    return true;
}

}  // namespace

bool text_find(const std::vector<std::wstring>& lines, const TextQuery& q, std::vector<TextMatch>& out, std::wstring& err) {
    out.clear();
    err.clear();
    if (q.what.empty()) return true;
    if (!q.regex) {
        const wchar_t* f = folds();
        const std::wstring want = q.match_case ? q.what : folded(q.what);
        const size_t m = want.size();
        for (size_t l = 0; l < lines.size(); ++l) {
            const std::wstring& s = lines[l];
            if (s.size() < m) continue;
            for (size_t c = 0; c + m <= s.size();) {
                size_t k = 0;
                if (q.match_case) {
                    while (k < m && s[c + k] == want[k]) ++k;
                } else {
                    while (k < m && f[s[c + k]] == want[k]) ++k;
                }
                if (k == m && (!q.word || whole_word(s, c, m))) {
                    out.push_back({static_cast<int>(l), static_cast<int>(c), static_cast<int>(m)});
                    c += m;
                } else {
                    ++c;
                }
            }
        }
        return true;
    }
    std::wregex re;
    if (!compile(q, re, err)) return false;
    const ULONGLONG t0 = GetTickCount64();
    std::wstring low;
    for (size_t l = 0; l < lines.size(); ++l) {
        if ((l & 63u) == 0 && GetTickCount64() - t0 > 1500) {
            err = L"Too slow: not all places are found";
            return false;
        }
        const std::wstring* s = &lines[l];
        if (!q.match_case) {
            low = folded(*s);
            s = &low;
        }
        try {
            for (std::wsregex_iterator it(s->begin(), s->end(), re), end; it != end; ++it) {
                const size_t c = static_cast<size_t>(it->position()), n = static_cast<size_t>(it->length());
                if (q.word && !whole_word(*s, c, n)) continue;
                out.push_back({static_cast<int>(l), static_cast<int>(c), static_cast<int>(n)});
            }
        } catch (const std::regex_error&) {   // the line is too hard for it
            err = L"Too complex: not all places are found";
        }
    }
    return err.empty();
}

bool text_replacement(const std::vector<std::wstring>& lines, const TextQuery& q, const TextMatch& m, const std::wstring& with, std::wstring& out) {
    out = with;
    if (!q.regex) return true;
    static std::wregex re;   // of the last query: Replace all asks for every match
    static TextQuery of;
    if (of.what != q.what || of.match_case != q.match_case || !of.regex) {
        std::wstring err;
        of.regex = false;
        if (!compile(q, re, err)) return false;
        of = q;
    }
    const std::wstring& s = lines[static_cast<size_t>(m.l)];
    const std::wstring low = q.match_case ? s : folded(s);
    std::wsmatch g;
    try {
        const auto flags = m.c > 0 ? std::regex_constants::match_prev_avail | std::regex_constants::match_continuous : std::regex_constants::match_continuous;
        if (!std::regex_search(low.begin() + m.c, low.end(), g, re, flags)) return false;
    } catch (const std::regex_error&) {
        return false;
    }
    const auto group = [&](size_t n) {
        if (n < g.size() && g[n].matched) out.append(s, static_cast<size_t>(m.c) + static_cast<size_t>(g.position(n)), static_cast<size_t>(g.length(n)));
    };
    out.clear();
    for (size_t i = 0; i < with.size(); ++i) {
        const wchar_t c = with[i], d = i + 1 < with.size() ? with[i + 1] : L'\0';
        if (c == L'\\' && (d == L'n' || d == L't' || d == L'\\')) {
            out.push_back(d == L'n' ? L'\n' : d == L't' ? L'\t' : L'\\');
            ++i;
        } else if (c == L'$' && d == L'$') {
            out.push_back(L'$');
            ++i;
        } else if (c == L'$' && d == L'&') {
            group(0);
            ++i;
        } else if (c == L'$' && d >= L'0' && d <= L'9') {
            size_t n = static_cast<size_t>(d - L'0');
            ++i;
            if (i + 1 < with.size() && with[i + 1] >= L'0' && with[i + 1] <= L'9') {
                const size_t two = n * 10 + static_cast<size_t>(with[i + 1] - L'0');
                if (two < g.size()) {
                    n = two;
                    ++i;
                }
            }
            group(n);
        } else {
            out.push_back(c);
        }
    }
    return true;
}
