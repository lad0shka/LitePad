// ta_files.cpp - open files: loading, saving, what other programs do to them, texts that were not saved, the last session,
// settings (HKCU\Software\LitePad\App).
#include "ta.h"
#include "diff_view.h"
#include <commdlg.h>
#include <shellapi.h>
#include <algorithm>

namespace {

constexpr uint64_t kMostBytes = 1ull << 30;
constexpr uint64_t kDraftBytes = 16ull << 20;   // of a larger file no draft is kept: closing asks

bool read_file(const std::wstring& path, uint64_t from, std::string& out, DWORD& err) {
    const HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        err = GetLastError();
        return false;
    }
    LARGE_INTEGER size = {}, at = {};
    bool ok = GetFileSizeEx(h, &size) != 0;
    err = GetLastError();
    out.clear();
    if (ok && static_cast<uint64_t>(size.QuadPart) > kMostBytes) {
        err = ERROR_FILE_TOO_LARGE;
        ok = false;
    }
    if (ok && static_cast<uint64_t>(size.QuadPart) > from) {
        at.QuadPart = static_cast<LONGLONG>(from);
        SetFilePointerEx(h, at, nullptr, FILE_BEGIN);
        out.resize(static_cast<size_t>(size.QuadPart) - static_cast<size_t>(from));
        size_t done = 0;
        while (done < out.size()) {
            DWORD got = 0;
            if (!ReadFile(h, &out[done], static_cast<DWORD>(std::min<size_t>(out.size() - done, 64u << 20)), &got, nullptr)) {
                err = GetLastError();
                ok = false;
                break;
            }
            if (!got) break;
            done += got;
        }
        out.resize(done);
    }
    CloseHandle(h);
    return ok;
}

std::wstring error_text(DWORD e) {
    if (e == ERROR_FILE_TOO_LARGE) return L"The file is larger than 1 GB.";
    wchar_t buf[400];
    DWORD n = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, e, 0, buf, 400, nullptr);
    while (n && buf[n - 1] <= L' ') --n;
    return n ? std::wstring(buf, n) : L"Error " + std::to_wstring(e) + L".";
}

bool same(const std::wstring& a, const std::wstring& b) { return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL; }

std::wstring full(const std::wstring& p) {
    wchar_t buf[2048];
    const DWORD n = GetFullPathNameW(p.c_str(), 2048, buf, nullptr);
    return n && n < 2048 ? std::wstring(buf, n) : p;
}

void put(HKEY k, const wchar_t* name, int v) {
    const DWORD d = static_cast<DWORD>(v);
    RegSetValueExW(k, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&d), sizeof(d));
}
void put(HKEY k, const wchar_t* name, const std::wstring& v) {
    RegSetValueExW(k, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(v.c_str()), static_cast<DWORD>((v.size() + 1) * sizeof(wchar_t)));
}
void put(HKEY k, const wchar_t* name, const std::vector<std::wstring>& v) {
    std::wstring s;
    for (const std::wstring& x : v) s += x + L'\0';
    s += L'\0';
    RegSetValueExW(k, name, 0, REG_MULTI_SZ, reinterpret_cast<const BYTE*>(s.data()), static_cast<DWORD>(s.size() * sizeof(wchar_t)));
}
int get(const wchar_t* name, int or_, int lo, int hi) {
    DWORD v = 0, n = sizeof(v);
    if (RegGetValueW(HKEY_CURRENT_USER, g_app.reg.c_str(), name, RRF_RT_REG_DWORD, nullptr, &v, &n) != ERROR_SUCCESS) return or_;
    return static_cast<int>(v) < lo || static_cast<int>(v) > hi ? or_ : static_cast<int>(v);
}
std::vector<std::wstring> get_list(const wchar_t* name) {
    std::vector<std::wstring> out;
    DWORD n = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, g_app.reg.c_str(), name, RRF_RT_REG_MULTI_SZ, nullptr, nullptr, &n) != ERROR_SUCCESS || n < 4) return out;
    std::wstring s(n / sizeof(wchar_t) + 1, L'\0');
    if (RegGetValueW(HKEY_CURRENT_USER, g_app.reg.c_str(), name, RRF_RT_REG_MULTI_SZ, nullptr, &s[0], &n) != ERROR_SUCCESS) return out;
    for (const wchar_t* p = s.c_str(); *p; p += wcslen(p) + 1) out.emplace_back(p);
    return out;
}

bool has_indent(const std::vector<std::wstring>& lines) {
    for (size_t i = 0; i < std::min<size_t>(lines.size(), 2000); ++i) {
        const std::wstring& s = lines[i];
        if (s.size() > 2 && (s[0] == L'\t' || (s[0] == L' ' && s[1] == L' ')) && s.find_first_not_of(L" \t") != std::wstring::npos) return true;
    }
    return false;
}

}  // namespace

std::wstring file_name(const std::wstring& p) {
    const size_t i = p.find_last_of(L"\\/");
    return i == std::wstring::npos || i + 1 >= p.size() ? p : p.substr(i + 1);
}
std::wstring file_dir(const std::wstring& p) {
    const size_t i = p.find_last_of(L"\\/");
    return i == std::wstring::npos ? L"" : p.substr(0, i <= 2 ? i + 1 : i);
}

std::wstring* g_test_clip = nullptr;
std::wstring* g_test_path = nullptr;

std::wstring clip_get(HWND h) {
    std::wstring s;
    if (g_test_clip) return *g_test_clip;
    if (!OpenClipboard(h)) return s;
    if (const HANDLE g = GetClipboardData(CF_UNICODETEXT)) {
        if (const wchar_t* p = static_cast<const wchar_t*>(GlobalLock(g))) {
            s.assign(p, wcsnlen(p, GlobalSize(g) / sizeof(wchar_t)));
            GlobalUnlock(g);
        }
    }
    CloseClipboard();
    return s;
}
void clip_set(HWND h, const std::wstring& s) {
    if (g_test_clip) {
        *g_test_clip = s;
        return;
    }
    const HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (s.size() + 1) * sizeof(wchar_t));
    if (!g) return;
    memcpy(GlobalLock(g), s.c_str(), (s.size() + 1) * sizeof(wchar_t));
    GlobalUnlock(g);
    if (OpenClipboard(h)) {
        EmptyClipboard();
        if (!SetClipboardData(CF_UNICODETEXT, g)) GlobalFree(g);
        CloseClipboard();
    } else {
        GlobalFree(g);
    }
}

// --- loading and saving ---

// The indentation of the settings is for texts that show none of their own. TextDoc learns it from the lines it is given, so
// it is given a sample first and the text after it.
void App::set_text(Doc& d, const std::wstring& text) {
    std::vector<std::wstring> lines;
    std::vector<uint8_t> eol;
    uint8_t nl = static_cast<uint8_t>(set.nl);
    bool last = false;
    text_file::split(text, lines, eol, nl, last);
    if (text.find_first_of(L"\r\n") == std::wstring::npos) nl = static_cast<uint8_t>(set.nl);
    if (lines.empty()) lines.emplace_back();
    if (has_indent(lines)) {
        d.t.load(std::move(lines), std::move(eol), nl, last);
    } else {
        d.t.load({L"a", set.tabs_ind ? L"\tb" : std::wstring(static_cast<size_t>(set.ind), L' ') + L"b"}, {}, nl, last);
        d.t.lines = std::move(lines);
        if (eol.size() == d.t.lines.size()) d.t.eol = std::move(eol);
        d.t.mark.assign(d.t.lines.size(), 0);
    }
    d.syn_n = 0;
    d.syn.assign(1, 0);
    d.rows_cols = -1;
    d.max_cols = 0;
    ++d.ver;
    d.t.changed_from = -1;
    d.draft_due = false;
}

bool App::load(Doc& d, const std::wstring& path, std::wstring& err) {
    std::string bytes;
    DWORD e = 0;
    const text_file::Stamp st = text_file::stamp(path);
    if (!read_file(path, 0, bytes, e)) {
        err = error_text(e);
        return false;
    }
    std::wstring text;
    int enc = set.enc;
    if (!bytes.empty()) {
        enc = text_file::read(bytes.data(), bytes.size(), text);
        if (enc < 0) {
            err = L"This file is not a text.";
            return false;
        }
    }
    d.lossy = false;
    if (!bytes.empty() && bytes.size() < (64u << 20)) {
        bool exact = true;
        std::wstring again;
        text_file::decode(bytes.data(), bytes.size(), enc, again, &exact);
        d.lossy = !exact;
    }
    d.path = d.key = path;
    d.name = file_name(path);
    d.enc = enc;
    d.stamp = st;
    d.used = bytes.size();
    d.lang = bytes.size() > (32u << 20) ? LANG_NONE : syn_lang_for_path(path);
    d.patch = diff_view::is_patch_name(path);
    d.strip = Doc::NONE;
    set_text(d, text);
    return true;
}

void App::go(int i) {
    if (i < 0 || i >= static_cast<int>(docs.size())) return;
    cur = i;
    say.clear();
    hit_doc = nullptr;
    sel_ver = 0;
    sel_text[0].clear();
    tabs_show = true;
    if (focus != FO_CON) focus = FO_TEXT;
    if (find == 1 && doc()->read) find = 0;
    check_disk();
    redraw();
}

bool App::open(const std::wstring& given, bool quiet) {
    const std::wstring path = full(given);
    for (size_t i = 0; i < docs.size(); ++i) {
        if (!docs[i]->is_new() && same(docs[i]->path, path)) {
            go(static_cast<int>(i));
            return true;
        }
    }
    auto d = std::make_unique<Doc>();
    std::wstring err;
    if (!load(*d, path, err)) {
        if (!quiet) question({L"The file was not opened", L"\"" + file_name(path) + L"\": " + err, L"!", {{L"OK", nullptr}}});
        recent.erase(std::remove_if(recent.begin(), recent.end(), [&](const std::wstring& r0) { return same(r0, path); }), recent.end());
        return false;
    }
    d->read = d->md();
    // An empty new file that nobody wrote in makes room for it.
    if (Doc* o = doc(); o && o->is_new() && !o->dirty() && !o->diff && o->t.lines.size() == 1 && o->t.lines[0].empty()) docs[static_cast<size_t>(cur)] = std::move(d);
    else {
        docs.push_back(std::move(d));
        cur = static_cast<int>(docs.size()) - 1;
    }
    add_recent(path);
    go(cur);
    if (focus == FO_CON) focus = FO_TEXT;
    return true;
}

void App::fresh() {
    auto d = std::make_unique<Doc>();
    d->name = L"Untitled " + std::to_wstring(untitled++);
    d->key = L"new:" + std::to_wstring(GetTickCount64()) + L"." + std::to_wstring(untitled);
    d->enc = set.enc;
    set_text(*d, L"");
    docs.push_back(std::move(d));
    focus = FO_TEXT;
    go(static_cast<int>(docs.size()) - 1);
}

bool App::save(Doc& d, bool force, bool unlock) {
    if (d.is_new() || d.diff) return save_as(d);
    if (!d.dirty() && !force) return true;
    Doc* p = &d;
    auto still = [this, p] {   // the question may be answered after the file was closed
        return std::any_of(docs.begin(), docs.end(), [&](const std::unique_ptr<Doc>& q) { return q.get() == p; });
    };
    const text_file::Stamp now = text_file::stamp(d.path);
    if (!force && now.exists && !(now == d.stamp)) {
        question({L"Another program changed this file", L"Saving puts your text in place of what is in \"" + d.name + L"\" now.", L"!",
                  {{L"Save my text", [this, p, still] { if (still()) { p->lossy = false; save(*p, true); } }}, {L"Cancel", nullptr}}});
        return false;
    }
    if (d.lossy) {
        question({L"Some bytes are not text", L"\"" + d.name + L"\" has bytes that cannot be shown as text. Saving changes them.", L"!",
                  {{L"Save as\x2026", [this, p, still] { if (still()) save_as(*p); }}, {L"Save anyway", [this, p, still] { if (still()) { p->lossy = false; save(*p, true); } }}, {L"Cancel", nullptr}}});
        return false;
    }
    std::string bytes;
    if (!text_file::encode(d.t.text(), d.enc, bytes)) {
        question({L"This encoding has not all the characters", text_file::enc_name(d.enc) + L" cannot keep some characters of this text.", L"!",
                  {{L"Save as UTF-8", [this, p, still] { if (still()) { p->enc = text_file::UTF8; save(*p, true); } }}, {L"Cancel", nullptr}}});
        return false;
    }
    // Marked read-only: asked first. The mark is taken off for the writing only.
    const DWORD attrs = GetFileAttributesW(d.path.c_str());
    const bool marked = attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_READONLY);
    if (marked && !unlock) {
        const std::wstring path = d.path;
        question({L"This file is read-only", L"\"" + d.name + L"\" is protected from changes. Overwrite it anyway? It stays read-only afterwards.", L"!",
                  {{L"Overwrite", [this, p, still, path] {
                        if (!still()) return;
                        if (p->path == path) save(*p, true, true);
                        else save_as(*p);   // it was chosen in "Save as" and that was undone: never the old file
                    }},
                   {L"Save as\x2026", [this, p, still] { if (still()) save_as(*p); }}, {L"Cancel", nullptr}}});
        return false;
    }
    std::wstring kept;
    if (marked) SetFileAttributesW(d.path.c_str(), attrs & ~static_cast<DWORD>(FILE_ATTRIBUTE_READONLY));
    const unsigned long e = text_file::write(d.path, bytes, kept);
    if (marked) SetFileAttributesW(d.path.c_str(), attrs);
    if (e) {
        question({L"The file was not saved", error_text(e) + (kept.empty() ? L"" : L" Your text is in " + kept), L"!",
                  {{L"Save as\x2026", [this, p, still] { if (still()) save_as(*p); }}, {L"Cancel", nullptr}}});
        return false;
    }
    d.stamp = text_file::stamp(d.path);
    d.used = bytes.size();
    d.t.saved();
    d.strip = Doc::NONE;
    d.draft_due = false;
    draft_gone(d.key);
    say = L"Saved";
    redraw();
    return true;
}

bool App::save_as(Doc& d) {
    wchar_t buf[2048] = L"";
    std::wstring name = d.is_new() && !d.diff ? d.name + L".txt" : d.name;
    for (wchar_t& c : name) if (wcschr(L"<>:\"/\\|?*", c)) c = L' ';
    wcsncpy_s(buf, name.c_str(), _TRUNCATE);
    OPENFILENAMEW o = {};
    o.lStructSize = sizeof(o);
    o.hwndOwner = hwnd;
    o.lpstrFilter = L"All files\0*.*\0Text (*.txt)\0*.txt\0";
    o.lpstrFile = buf;
    o.nMaxFile = 2048;
    const std::wstring dir = d.is_new() ? L"" : file_dir(d.path);
    o.lpstrInitialDir = dir.empty() ? nullptr : dir.c_str();
    o.Flags = OFN_OVERWRITEPROMPT | OFN_NOREADONLYRETURN | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR | OFN_EXPLORER;
    if (g_test_path) wcsncpy_s(buf, g_test_path->c_str(), _TRUNCATE);
    else if (!GetSaveFileNameW(&o)) return false;
    const std::wstring old = d.key, path = full(buf);
    d.path = path;
    const std::wstring was = d.name;
    const bool cmp = d.diff;
    d.name = file_name(path);
    d.diff = false;
    d.lossy = false;
    if (!save(d, true)) {
        if (cmp || old.compare(0, 4, L"new:") == 0) d.path.clear();
        else d.path = old;
        d.name = was;
        d.diff = cmp;
        return false;
    }
    draft_gone(old);
    d.key = path;
    d.patch = diff_view::is_patch_name(path);
    d.lang = d.used > (32u << 20) ? LANG_NONE : syn_lang_for_path(path);
    d.syn_n = 0;
    ++d.ver;
    add_recent(path);
    return true;
}

void App::save_all() {
    int n = 0;
    for (auto& d : docs) {
        if (!d->dirty()) continue;
        if (!save(*d)) return;
        ++n;
    }
    say = n ? L"All saved" : L"Nothing to save";
    redraw();
}

void App::close(int i, bool sure) {
    if (i < 0 || i >= static_cast<int>(docs.size())) return;
    Doc* p = docs[static_cast<size_t>(i)].get();
    if (p->dirty() && !sure && !(p->is_new() && p->t.lines.size() == 1 && p->t.lines[0].empty())) {
        go(i);
        const size_t dot = p->name.rfind(L'.');
        std::wstring ext = dot == std::wstring::npos || p->name.size() - dot > 6 ? L"TXT" : p->name.substr(dot + 1);
        for (wchar_t& c : ext) c = static_cast<wchar_t>(towupper(c));
        auto at = [this, p] {
            for (size_t k = 0; k < docs.size(); ++k) if (docs[k].get() == p) return static_cast<int>(k);
            return -1;
        };
        question({L"Save changes?", L"\"" + p->name + L"\" was changed.", ext,
                  {{L"Save", [this, at] { const int k = at(); if (k >= 0 && save(*docs[static_cast<size_t>(k)])) close(k, true); }}, {L"Don't save", [this, at] { close(at(), true); }}, {L"Cancel", nullptr}}});
        return;
    }
    draft_gone(p->key);
    if (hit_doc == p) hit_doc = nullptr;
    if (md_doc == p) md_doc = nullptr;
    if (p->used < (16u << 20)) {
        closed.push_back(std::move(docs[static_cast<size_t>(i)]));
        if (closed.size() > 10) closed.erase(closed.begin());
    }
    docs.erase(docs.begin() + i);
    if (cur > i || cur >= static_cast<int>(docs.size())) --cur;
    if (cur < 0 && !docs.empty()) cur = 0;
    if (docs.empty()) find = 0;
    if (focus != FO_CON) focus = FO_TEXT;
    go(cur);
    save_session();
    redraw();
}

void App::close_others() {
    Doc* keep = doc();
    for (int i = static_cast<int>(docs.size()) - 1; i >= 0; --i) {
        if (docs[static_cast<size_t>(i)].get() != keep && !docs[static_cast<size_t>(i)]->dirty()) close(i, true);
    }
    for (size_t i = 0; i < docs.size(); ++i) if (docs[i].get() == keep) go(static_cast<int>(i));
    if (docs.size() > 1) say = L"Files with unsaved changes stay open";
}

void App::reopen() {
    if (closed.empty()) return;
    std::unique_ptr<Doc> d = std::move(closed.back());
    closed.pop_back();
    for (size_t i = 0; i < docs.size(); ++i) {
        if (!d->is_new() && same(docs[i]->path, d->path)) {
            go(static_cast<int>(i));
            return;
        }
    }
    docs.push_back(std::move(d));
    go(static_cast<int>(docs.size()) - 1);
}

void App::choose_open() {
    std::wstring buf(32768, L'\0');
    OPENFILENAMEW o = {};
    o.lStructSize = sizeof(o);
    o.hwndOwner = hwnd;
    o.lpstrFilter = L"All files\0*.*\0Text (*.txt)\0*.txt\0";
    o.lpstrFile = &buf[0];
    o.nMaxFile = 32768;
    const std::wstring dir = doc() && !doc()->is_new() ? file_dir(doc()->path) : L"";
    o.lpstrInitialDir = dir.empty() ? nullptr : dir.c_str();
    o.Flags = OFN_FILEMUSTEXIST | OFN_ALLOWMULTISELECT | OFN_EXPLORER | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&o)) return;
    const wchar_t* p = buf.c_str();
    const std::wstring first = p;
    p += first.size() + 1;
    if (!*p) {
        open(first);
        return;
    }
    for (; *p; p += wcslen(p) + 1) open(first + (first.back() == L'\\' ? L"" : L"\\") + p);
}

// --- what other programs do to the open file ---

void App::check_disk() {
    Doc* d = doc();
    if (!d || d->is_new() || d->diff || d->strip == Doc::CHANGED) return;
    const text_file::Stamp now = text_file::stamp(d->path);
    if (now == d->stamp) return;
    if (!now.exists) {
        if (d->strip != Doc::GONE && d->stamp.exists) {
            d->strip = Doc::GONE;
            d->stamp = now;
            redraw();
        }
        return;
    }
    if (d->strip == Doc::GONE) d->strip = Doc::NONE;
    redraw();
    // More bytes at the end and the same ones before them: a log.
    bool grows = !d->dirty() && now.size > d->used && d->used > 0 && d->enc != text_file::UTF16_BE && d->enc != text_file::UTF16_BE_RAW && d->t.eol.empty();
    if (grows) {
        std::string tail, want;
        DWORD e = 0;
        const std::wstring last = d->t.lines.back().substr(d->t.lines.back().size() > 200 ? d->t.lines.back().size() - 200 : 0) +
                                  (d->t.final_nl ? (d->t.nl == NL_CRLF ? L"\r\n" : d->t.nl == NL_CR ? L"\r" : L"\n") : L"");
        const int enc = d->enc == text_file::UTF8_BOM ? text_file::UTF8 : d->enc == text_file::UTF16_LE ? text_file::UTF16_LE_RAW : d->enc;
        grows = text_file::encode(last, enc, want) && want.size() <= d->used && read_file(d->path, d->used - want.size(), tail, e) && tail.compare(0, want.size(), want) == 0;
    }
    if (d->follow && grows) grow(*d);
    else if (grows) d->strip = Doc::GROWS;
    else {
        d->follow = false;
        d->strip = Doc::CHANGED;
    }
}

bool App::grow(Doc& d) {
    const text_file::Stamp now = text_file::stamp(d.path);
    std::string more;
    DWORD e = 0;
    if (!read_file(d.path, d.used, more, e)) return false;
    // Whole lines only: the rest of a line, or half of a character, comes with the next look.
    const bool wide = d.enc == text_file::UTF16_LE || d.enc == text_file::UTF16_LE_RAW;
    size_t n = 0;
    for (size_t i = more.size(); i > 0 && !n; --i) {
        if (more[i - 1] != '\n') continue;
        if (!wide) n = i;
        else if (((d.used + i - 1) & 1) == 0 && i < more.size() && more[i] == 0) n = i + 1;
    }
    d.stamp = now;
    if (!n) return false;
    std::wstring text;
    const int enc = d.enc == text_file::UTF8_BOM ? text_file::UTF8 : wide ? text_file::UTF16_LE_RAW : d.enc;
    text_file::decode(more.data(), n, enc, text);
    std::vector<std::wstring> lines;
    std::vector<uint8_t> eol;
    uint8_t nl = d.t.nl;
    bool last = false;
    text_file::split(text, lines, eol, nl, last);
    const size_t old = d.t.lines.size();
    const bool at_end = d.t.cl == static_cast<int>(old) - 1 && !d.t.has_selection();
    size_t i = 0;
    if (!d.t.final_nl && !lines.empty()) d.t.lines.back() += lines[i++];
    for (; i < lines.size(); ++i) d.t.lines.push_back(std::move(lines[i]));
    d.t.final_nl = last;
    d.t.mark.resize(d.t.lines.size(), 0);
    d.t.changed_from = static_cast<int>(old) - 1;
    d.touched();
    d.draft_due = false;
    d.used += n;
    if (at_end) d.t.set_caret({static_cast<int>(d.t.lines.size()) - 1, 0});
    redraw();
    return true;
}

void App::reload(Doc& d) {
    const double top = d.top;
    const TextPos p = d.t.caret().at;
    std::wstring err;
    if (!load(d, d.path, err)) {
        question({L"The file was not opened", err, L"!", {{L"OK", nullptr}}});
        return;
    }
    d.top = top;
    d.t.set_caret(d.t.clamp(p));
    draft_gone(d.key);
    hit_doc = nullptr;
    redraw();
}

// The differences as the text of a .diff in a tab of its own.
void App::compare(Doc& d) {
    Doc disk;
    std::wstring err;
    if (!load(disk, d.path, err)) {
        question({L"The file was not opened", err, L"!", {{L"OK", nullptr}}});
        return;
    }
    std::vector<VDataDiffLine> lines;
    int added = 0, removed = 0;
    vdata_diff_lines(d.t.lines, disk.t.lines, lines, added, removed);
    auto c = std::make_unique<Doc>();
    c->name = d.name + L" (my text and the disk).diff";
    c->key = L"diff:" + d.name;
    c->diff = c->patch = true;
    set_text(*c, added + removed ? diff_view::unified(lines, d.name + L" (my text)", d.name + L" (on the disk)") : L"The text is the same.");
    docs.push_back(std::move(c));
    go(static_cast<int>(docs.size()) - 1);
}

// --- drafts, session, settings ---

void App::draft_wait() { if (draft_job.joinable()) draft_job.join(); }

void App::draft_gone(const std::wstring& key) {
    draft_wait();
    text_file::draft_remove(drafts, key);
}

void App::save_drafts() {
    if (!store || second || !set.rest) return;
    if (draft_busy) {   // the last ones are still being written: a little later
        SetTimer(hwnd, TM_DRAFT, 500, nullptr);
        return;
    }
    std::vector<text_file::Draft> work;
    for (auto& d : docs) {
        if (!d->draft_due || d->diff || d->used > kDraftBytes) continue;
        d->draft_due = false;
        if (!d->dirty()) draft_gone(d->key);
        else {
            text_file::Draft q;
            q.path = d->key;
            q.text = d->t.text();
            q.enc = d->enc;
            q.file = d->stamp;
            work.push_back(std::move(q));
        }
    }
    if (!work.empty()) {
        draft_wait();
        draft_busy = true;
        draft_job = std::thread([this, dir = drafts, work = std::move(work)]() mutable {
            for (text_file::Draft& q : work) text_file::draft_save(dir, std::move(q));
            draft_busy = false;
        });
    }
    save_session();
}

// True: the window may go. With "Restore last session" unsaved texts wait for the next start and nothing is asked.
bool App::may_close() {
    if (ask) return false;
    std::vector<Doc*> left;
    for (auto& d : docs) {
        if (!d->dirty() || d->diff) continue;
        if (d->is_new() && d->t.lines.size() == 1 && d->t.lines[0].empty()) continue;
        if (store && set.rest && !second && d->used <= kDraftBytes) {
            text_file::Draft q;
            q.path = d->key;
            q.text = d->t.text();
            q.enc = d->enc;
            q.file = d->stamp;
            draft_wait();
            if (text_file::draft_save(drafts, std::move(q))) {
                d->draft_due = false;
                continue;
            }
        }
        left.push_back(d.get());
    }
    if (left.empty()) {
        save_session();
        save_settings();
        return true;
    }
    question({L"Save changes?", left.size() == 1 ? L"\"" + left[0]->name + L"\" was changed." : std::to_wstring(left.size()) + L" files were changed.", L"TXT",
              {{left.size() == 1 ? L"Save" : L"Save all",
                [this] {
                    for (auto& d : docs) if (d->dirty() && !d->diff && !save(*d)) return;
                    PostMessageW(hwnd, WM_CLOSE, 0, 0);
                }},
               {L"Don't save", [this] {
                    for (auto& d : docs) {
                        draft_gone(d->key);
                        d->t.dirty = false;
                    }
                    docs.erase(std::remove_if(docs.begin(), docs.end(), [](const std::unique_ptr<Doc>& d) { return d->is_new(); }), docs.end());
                    cur = std::min(cur, static_cast<int>(docs.size()) - 1);
                    hit_doc = md_doc = nullptr;
                    PostMessageW(hwnd, WM_CLOSE, 0, 0);
                }},
               {L"Cancel", nullptr}}});
    return false;
}

void App::save_session() {
    if (!store || second) return;
    std::vector<std::wstring> v;
    int at = 0;
    for (size_t i = 0; i < docs.size() && set.rest; ++i) {
        const Doc& d = *docs[i];
        if (d.diff || (d.is_new() && !d.dirty())) continue;
        if (static_cast<int>(i) == cur) at = static_cast<int>(v.size());
        v.push_back(d.is_new() ? d.key + L"|" + d.name : d.path);
    }
    HKEY k = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, g_app.reg.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return;
    put(k, L"Files", v);
    put(k, L"File", at);
    put(k, L"Recent", recent);
    RegCloseKey(k);
}

void App::restore_session() {
    if (!store) return;
    recent = get_list(L"Recent");
    text_file::drafts_purge(drafts, 90);
    if (!set.rest || second) return;
    const std::vector<std::wstring> v = get_list(L"Files");
    const int at = get(L"File", 0, 0, 10000);
    int now = -1;
    for (size_t i = 0; i < v.size(); ++i) {
        auto d = std::make_unique<Doc>();
        text_file::Draft q;
        std::wstring err;
        if (v[i].compare(0, 4, L"new:") == 0) {
            const size_t bar = v[i].find(L'|');
            d->key = v[i].substr(0, bar);
            d->name = bar == std::wstring::npos ? L"Untitled" : v[i].substr(bar + 1);
            if (!text_file::draft_load(drafts, d->key, q)) continue;
            set_text(*d, q.text);
            d->enc = q.enc;
            d->t.format_changed();
            untitled = std::max(untitled, _wtoi(d->name.c_str() + std::min<size_t>(d->name.size(), 9)) + 1);
        } else {
            const bool there = load(*d, v[i], err), kept = text_file::draft_load(drafts, v[i], q);
            if (!there && !kept) continue;
            if (!there) {
                d->path = d->key = v[i];
                d->name = file_name(v[i]);
                d->lang = syn_lang_for_path(v[i]);
            }
            if (kept) {
                if (there && !(q.file == d->stamp)) d->strip = Doc::CHANGED;
                if (!there) d->strip = Doc::GONE;
                const uint64_t used = d->used;
                set_text(*d, q.text);
                d->used = used;
                d->enc = q.enc;
                d->t.format_changed();
            }
            d->read = d->md() && !kept;
        }
        if (static_cast<int>(i) <= at) now = static_cast<int>(docs.size());
        docs.push_back(std::move(d));
    }
    if (now >= 0) go(now);
}

void App::add_recent(const std::wstring& path) {
    recent.erase(std::remove_if(recent.begin(), recent.end(), [&](const std::wstring& r0) { return same(r0, path); }), recent.end());
    recent.insert(recent.begin(), path);
    if (recent.size() > 8) recent.resize(8);
    save_session();
}

void App::load_settings() {
    Settings& s = set;
    s.theme = get(L"Theme", s.theme, 0, 3);
    s.clr = get(L"Clear", s.clr, 0, 100);
    s.blr = get(L"Blur", s.blr, 0, 100);
    s.noi = get(L"Noise", s.noi, 0, 100);
    s.zoom = get(L"Zoom", s.zoom, 80, 200);
    s.side = get(L"SideTabs", s.side, 0, 1) != 0;
    s.mini = get(L"Minimap", s.mini, 0, 1) != 0;
    s.pen = get(L"Tools", s.pen, 0, 1) != 0;
    s.wrap = get(L"Wrap", s.wrap, 0, 1) != 0;
    s.num = get(L"Numbers", s.num, 0, 1) != 0;
    s.curl = get(L"CurrentLine", s.curl, 0, 1) != 0;
    s.ws = get(L"Spaces", s.ws, 0, 1) != 0;
    s.one = get(L"OneWindow", s.one, 0, 1) != 0;
    s.rest = get(L"Restore", s.rest, 0, 1) != 0;
    s.tabs_ind = get(L"IndentTabs", s.tabs_ind, 0, 1) != 0;
    s.ind = get(L"Indent", s.ind, 2, 8);
    s.enc = get(L"Encoding", s.enc, 0, 65535);
    s.nl = get(L"LineEnds", s.nl, NL_LF, NL_CRLF);
    s.side_w = get(L"SideWidth", s.side_w, 112, 360);
    s.con_h = get(L"ConsoleHeight", s.con_h, 110, 4000);
    wchar_t buf[128];
    DWORD n = sizeof(buf);
    if (RegGetValueW(HKEY_CURRENT_USER, g_app.reg.c_str(), L"Scheme", RRF_RT_REG_SZ, nullptr, buf, &n) == ERROR_SUCCESS) s.scheme = buf;
    n = sizeof(buf);
    if (RegGetValueW(HKEY_CURRENT_USER, g_app.reg.c_str(), L"ConsoleFont", RRF_RT_REG_SZ, nullptr, buf, &n) == ERROR_SUCCESS) s.con_font = buf;
    n = sizeof(buf);
    if (RegGetValueW(HKEY_CURRENT_USER, g_app.reg.c_str(), L"Font", RRF_RT_REG_SZ, nullptr, buf, &n) == ERROR_SUCCESS) s.font = buf;
}

void App::save_settings() {
    if (!store) return;
    HKEY k = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, g_app.reg.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return;
    const Settings& s = set;
    const std::pair<const wchar_t*, int> v[] = {
        {L"Theme", s.theme}, {L"Clear", s.clr}, {L"Blur", s.blr}, {L"Noise", s.noi}, {L"Zoom", s.zoom}, {L"SideTabs", s.side}, {L"Minimap", s.mini}, {L"Tools", s.pen},
        {L"Wrap", s.wrap}, {L"Numbers", s.num}, {L"CurrentLine", s.curl}, {L"Spaces", s.ws}, {L"OneWindow", s.one}, {L"Restore", s.rest}, {L"IndentTabs", s.tabs_ind},
        {L"Indent", s.ind}, {L"Encoding", s.enc}, {L"LineEnds", s.nl}, {L"SideWidth", s.side_w}, {L"ConsoleHeight", s.con_h}};
    for (const auto& p : v) put(k, p.first, p.second);
    put(k, L"Scheme", s.scheme);
    put(k, L"Font", s.font);
    put(k, L"ConsoleFont", s.con_font);
    RegCloseKey(k);
}

// Makes the program known to Windows for this user and opens the page of Windows where the choice is made.
void App::associate() {
    if (!store) return;
    wchar_t exe[2048];
    GetModuleFileNameW(nullptr, exe, 2048);
    auto write = [](const std::wstring& key, const wchar_t* name, const std::wstring& v) {
        RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), name, REG_SZ, v.c_str(), static_cast<DWORD>((v.size() + 1) * sizeof(wchar_t)));
    };
    const std::wstring id = TA_NAME L".Text", cls = L"Software\\Classes\\" + id, cap = L"Software\\" TA_NAME L"\\Capabilities";
    write(cls, nullptr, L"Text");
    write(cls + L"\\shell\\open\\command", nullptr, L"\"" + std::wstring(exe) + L"\" \"%1\"");
    write(cap, L"ApplicationName", TA_NAME);
    write(cap, L"ApplicationDescription", L"A light text editor");
    for (const wchar_t* e : {L".txt", L".md", L".log", L".ini", L".json", L".xml", L".csv", L".yml", L".yaml", L".c", L".cpp", L".h", L".cs", L".py", L".js", L".css", L".sql", L".lua", L".rs", L".go", L".java"}) {
        write(cap + L"\\FileAssociations", e, id);
    }
    write(L"Software\\RegisteredApplications", TA_NAME, cap);
    ShellExecuteW(hwnd, L"open", L"ms-settings:defaultapps?registeredAppUser=" TA_NAME, nullptr, nullptr, SW_SHOWNORMAL);
}

void App::show_in_folder(const Doc& d) {
    const std::wstring a = L"/select,\"" + d.path + L"\"";
    ShellExecuteW(hwnd, nullptr, L"explorer.exe", a.c_str(), nullptr, SW_SHOWNORMAL);
}
