// text_file.cpp - how a text lies in its file (text_file.h).
#include "text_file.h"
#include "text_doc.h"
#include <windows.h>
#include <wincrypt.h>
#include <algorithm>
#include <cstring>
#include <iterator>

namespace text_file {

namespace {

constexpr UINT kKoi8 = 20866;

UINT code_page(int enc) {
    if (enc != ANSI) return static_cast<UINT>(enc);
    const UINT acp = GetACP();
    return acp == CP_UTF8 ? 1252 : acp;
}

bool from_cp(const char* p, size_t n, UINT cp, std::wstring& out) {
    out.clear();
    if (n == 0) return true;
    out.resize(n);   // no more units than bytes
    const int len = static_cast<int>(n);
    int got = MultiByteToWideChar(cp, cp == CP_UTF8 ? MB_ERR_INVALID_CHARS : 0, p, len, &out[0], len);
    if (got <= 0 && cp != CP_UTF8) {
        got = MultiByteToWideChar(cp, 0, p, len, nullptr, 0);
        out.resize(static_cast<size_t>(std::max(0, got)));
        if (got > 0) got = MultiByteToWideChar(cp, 0, p, len, &out[0], got);
    }
    out.resize(static_cast<size_t>(std::max(0, got)));
    return got > 0;
}

bool to_cp(const std::wstring& s, UINT cp, std::string& out) {
    out.clear();
    if (s.empty()) return true;
    const bool utf8 = cp == CP_UTF8;
    BOOL lost = FALSE;
    const DWORD flags = utf8 ? WC_ERR_INVALID_CHARS : WC_NO_BEST_FIT_CHARS;
    const int len = static_cast<int>(s.size());
    const int need = WideCharToMultiByte(cp, flags, s.c_str(), len, nullptr, 0, nullptr, utf8 ? nullptr : &lost);
    if (need <= 0 || lost) return false;
    out.resize(static_cast<size_t>(need));
    return WideCharToMultiByte(cp, flags, s.c_str(), len, &out[0], need, nullptr, utf8 ? nullptr : &lost) == need && !lost;
}

// How much bytes over 0x7F look like Russian text in this code page: small letters in words, the frequent ones above
// all; not capitals after small ones and not next to Latin letters. Per such byte, about 2 for real text.
double cyrillic(const unsigned char* p, size_t n, UINT cp) {
    wchar_t to[128];
    char from[128];
    for (int i = 0; i < 128; ++i) from[i] = static_cast<char>(128 + i);
    if (MultiByteToWideChar(cp, 0, from, 128, to, 128) != 128) return 0;
    const std::wstring often = L"\x43E\x435\x430\x438\x43D\x442\x441\x440\x432\x43B";   // the ten letters used most
    long long score = 0, high = 0;
    enum { OTHER, SMALL, BIG, LATIN } last = OTHER;
    for (size_t i = 0; i < n; ++i) {
        const unsigned char b = p[i];
        if (b < 0x80) {
            const bool latin = (b >= 'a' && b <= 'z') || (b >= 'A' && b <= 'Z');
            if (latin && (last == SMALL || last == BIG)) score -= 3;
            last = latin ? LATIN : OTHER;
            continue;
        }
        ++high;
        const wchar_t c = to[b - 128];
        const bool small = (c >= 0x430 && c <= 0x44F) || c == 0x451, big = (c >= 0x410 && c <= 0x42F) || c == 0x401;
        if (last == LATIN && (small || big)) score -= 3;
        if (small) score += often.find(c) != std::wstring::npos ? 3 : 1;
        else if (big) score += last == SMALL ? -3 : last == BIG ? (often.find(static_cast<wchar_t>(c + 32)) != std::wstring::npos ? 2 : 0) : 1;
        else if (c != 0xA0 && c != 0xAB && c != 0xBB && c != 0x2013 && c != 0x2014 && c != 0x2116 && c != 0x2026) score -= 2;
        last = small ? SMALL : big ? BIG : OTHER;
    }
    return high ? static_cast<double>(score) / static_cast<double>(high) : 0;
}

// Letters of 16 bits without a byte order mark: in Latin text every other byte is 0.
int raw_utf16(const unsigned char* p, size_t n) {
    if (n < 4 || n % 2 != 0) return -1;
    const size_t m = std::min<size_t>(n, 4096) & ~size_t(1);
    size_t even = 0, odd = 0, breaks_le = 0, breaks_be = 0;
    for (size_t i = 0; i < m; i += 2) {
        if (p[i] == 0 && p[i + 1] == 0) return -1;
        if (p[i] == 0) {
            ++even;
            if (p[i + 1] == '\n' || p[i + 1] == ' ') ++breaks_be;
        }
        if (p[i + 1] == 0) {
            ++odd;
            if (p[i] == '\n' || p[i] == ' ') ++breaks_le;
        }
    }
    const size_t units = m / 2;
    const auto fits = [units](size_t zeros, size_t others, size_t breaks) { return others == 0 && (zeros * 10 >= units * 7 || (breaks > 0 && zeros * 20 >= units)); };
    const int enc = fits(odd, even, breaks_le) ? UTF16_LE_RAW : fits(even, odd, breaks_be) ? UTF16_BE_RAW : -1;
    if (enc < 0) return -1;
    for (size_t i = 0; i < m; i += 2) {   // binary data has control characters too
        const unsigned c = enc == UTF16_LE_RAW ? static_cast<unsigned>(p[i] | (p[i + 1] << 8)) : static_cast<unsigned>(p[i + 1] | (p[i] << 8));
        if ((c < 32 && c != '\t' && c != '\n' && c != '\r' && c != 12) || c >= 0xFFFE) return -1;
    }
    return enc;
}

// The first 64 KB: no NUL, few control characters.
bool plain(const unsigned char* b, size_t n) {
    const size_t probe = std::min<size_t>(n, 65536);
    size_t ctl = 0;
    for (size_t i = 0; i < probe; ++i) {
        if (b[i] == 0) return false;
        if (b[i] < 9 || (b[i] > 13 && b[i] < 32 && b[i] != 27)) ++ctl;
    }
    return ctl * 100 <= probe;
}

}  // namespace

const std::vector<int>& offered() {
    static const std::vector<int> all = {UTF8, UTF8_BOM, UTF16_LE, UTF16_BE, 1251, 866, static_cast<int>(kKoi8), 1252, 1250, 932, 936, 949, 950};
    return all;
}

std::wstring enc_name(int enc) {
    switch (enc) {
    case UTF8: return L"UTF-8";
    case UTF8_BOM: return L"UTF-8 with BOM";
    case UTF16_LE: return L"UTF-16 LE";
    case UTF16_BE: return L"UTF-16 BE";
    case UTF16_LE_RAW: return L"UTF-16 LE without BOM";
    case UTF16_BE_RAW: return L"UTF-16 BE without BOM";
    default: break;
    }
    const UINT cp = code_page(enc);
    switch (cp) {
    case 866: return L"DOS 866";
    case kKoi8: return L"KOI8-R";
    case 932: return L"Shift JIS";
    case 936: return L"GBK";
    case 949: return L"Korean 949";
    case 950: return L"Big5";
    default: return (cp >= 1250 && cp <= 1258 ? L"Windows-" : L"Code page ") + std::to_wstring(cp);
    }
}

bool same_enc(int a, int b) { return a == b || (a > 3 && b > 3 && code_page(a) == code_page(b)); }

bool looks_text(const char* bytes, size_t n) {
    const unsigned char* b = reinterpret_cast<const unsigned char*>(bytes);
    return (n >= 2 && ((b[0] == 0xFF && b[1] == 0xFE) || (b[0] == 0xFE && b[1] == 0xFF))) || plain(b, n) || raw_utf16(b, n) >= 0;
}

// Not UTF-8, by what is in it.
static int detect_page(const char* bytes, size_t n) {
    const unsigned char* b = reinterpret_cast<const unsigned char*>(bytes);
    // A code page: Russian text tells which one, else that of this computer.
    const size_t m = std::min<size_t>(n, 256 * 1024);
    const double win = cyrillic(b, m, 1251), dos = cyrillic(b, m, 866), koi = cyrillic(b, m, kKoi8);
    const double best = std::max(win, std::max(dos, koi));
    CPINFO info = {};
    const bool wide = GetCPInfo(code_page(ANSI), &info) && info.MaxCharSize > 1;   // Chinese, Japanese: only what is surely Russian
    if (best < (wide ? 1.7 : 1.0)) return ANSI;
    const UINT cp = win * 1.15 >= best ? 1251 : dos >= koi ? 866 : kKoi8;
    return cp == code_page(ANSI) ? static_cast<int>(ANSI) : static_cast<int>(cp);
}

int read(const char* bytes, size_t n, std::wstring& out) {
    out.clear();
    const unsigned char* b = reinterpret_cast<const unsigned char*>(bytes);
    int enc = -1;
    if (n >= 2 && b[0] == 0xFF && b[1] == 0xFE) enc = UTF16_LE;
    else if (n >= 2 && b[0] == 0xFE && b[1] == 0xFF) enc = UTF16_BE;
    else enc = raw_utf16(b, n);
    if (enc < 0) {
        if (!plain(b, n)) return -1;
        const bool mark = n >= 3 && b[0] == 0xEF && b[1] == 0xBB && b[2] == 0xBF;
        if (from_cp(bytes + (mark ? 3 : 0), n - (mark ? 3 : 0), CP_UTF8, out)) return mark ? UTF8_BOM : UTF8;   // most files: read once
        enc = detect_page(bytes, n);
    }
    (void)decode(bytes, n, enc, out);
    return enc;
}

bool decode(const char* bytes, size_t n, int enc, std::wstring& out, bool* exact) {
    out.clear();
    const unsigned char* b = reinterpret_cast<const unsigned char*>(bytes);
    if (exact) *exact = true;
    if (enc == UTF8 || enc == UTF8_BOM) {
        const size_t skip = n >= 3 && b[0] == 0xEF && b[1] == 0xBB && b[2] == 0xBF ? 3 : 0;
        if (exact) *exact = (skip != 0) == (enc == UTF8_BOM);
        if (from_cp(bytes + skip, n - skip, CP_UTF8, out)) return true;
        // Chosen by hand for other bytes: the wrong ones are shown as such
        const int len = static_cast<int>(n - skip), need = MultiByteToWideChar(CP_UTF8, 0, bytes + skip, len, nullptr, 0);
        out.resize(static_cast<size_t>(std::max(0, need)));
        if (need > 0) MultiByteToWideChar(CP_UTF8, 0, bytes + skip, len, &out[0], need);
        if (exact) *exact = false;
        return need > 0;
    }
    if (enc == UTF16_LE || enc == UTF16_BE || enc == UTF16_LE_RAW || enc == UTF16_BE_RAW) {
        const bool be = enc == UTF16_BE || enc == UTF16_BE_RAW, mark = n >= 2 && b[be ? 0 : 1] == 0xFE && b[be ? 1 : 0] == 0xFF;
        const size_t skip = mark ? 2 : 0;
        out.resize((n - skip) / 2);
        for (size_t i = 0; i < out.size(); ++i) {
            const unsigned char lo = b[skip + i * 2 + (be ? 1 : 0)], hi = b[skip + i * 2 + (be ? 0 : 1)];
            out[i] = static_cast<wchar_t>(lo | (hi << 8));
        }
        if (exact) *exact = n % 2 == 0 && mark == (enc == UTF16_LE || enc == UTF16_BE);
        return true;
    }
    if (!from_cp(bytes, n, code_page(enc), out)) return false;
    if (exact) {
        std::string again;
        *exact = encode(out, enc, again) && again.size() == n && memcmp(again.data(), bytes, n) == 0;
    }
    return true;
}

bool encode(const std::wstring& text, int enc, std::string& out) {
    out.clear();
    if (enc == UTF16_LE || enc == UTF16_BE || enc == UTF16_LE_RAW || enc == UTF16_BE_RAW) {
        const bool be = enc == UTF16_BE || enc == UTF16_BE_RAW;
        out.reserve(text.size() * 2 + 2);
        const auto put = [&](wchar_t c) {
            const char lo = static_cast<char>(c & 0xFF), hi = static_cast<char>((c >> 8) & 0xFF);
            out.push_back(be ? hi : lo);
            out.push_back(be ? lo : hi);
        };
        if (enc == UTF16_LE || enc == UTF16_BE) put(L'\xFEFF');
        for (wchar_t c : text) put(c);
        return true;
    }
    if (enc == UTF8 || enc == UTF8_BOM) {
        if (!to_cp(text, CP_UTF8, out)) return false;
        if (enc == UTF8_BOM) out.insert(0, "\xEF\xBB\xBF");
        return true;
    }
    return to_cp(text, code_page(enc), out);
}

void split(const std::wstring& text, std::vector<std::wstring>& lines, std::vector<uint8_t>& eol, uint8_t& nl, bool& final_nl) {
    lines.clear();
    eol.clear();
    size_t from = 0, kinds[4] = {};
    for (size_t i = 0; i < text.size(); ++i) {
        const wchar_t c = text[i];
        if (c != L'\r' && c != L'\n') continue;
        const uint8_t kind = c == L'\n' ? NL_LF : i + 1 < text.size() && text[i + 1] == L'\n' ? NL_CRLF : NL_CR;
        lines.emplace_back(text, from, i - from);
        if (kind == NL_CRLF) ++i;
        from = i + 1;
        eol.push_back(kind);
        ++kinds[kind];
    }
    final_nl = !lines.empty() && from == text.size();
    if (!final_nl) lines.emplace_back(text, from, std::wstring::npos);
    if (!eol.empty()) nl = static_cast<uint8_t>(std::max_element(std::begin(kinds), std::end(kinds)) - std::begin(kinds));   // new lines go with the most
    if (!eol.empty() && kinds[nl] != eol.size()) eol.resize(lines.size(), nl);
    else eol.clear();
}

// --- files ---

Stamp stamp(const std::wstring& path) {
    Stamp s;
    const HANDLE h = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                 FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        const DWORD e = GetLastError();   // a file that only cannot be asked now is still there
        s.exists = e != ERROR_FILE_NOT_FOUND && e != ERROR_PATH_NOT_FOUND;
        return s;
    }
    BY_HANDLE_FILE_INFORMATION f = {};
    s.exists = true;
    if (GetFileInformationByHandle(h, &f)) {
        s.size = (static_cast<uint64_t>(f.nFileSizeHigh) << 32) | f.nFileSizeLow;
        s.mtime = (static_cast<uint64_t>(f.ftLastWriteTime.dwHighDateTime) << 32) | f.ftLastWriteTime.dwLowDateTime;
    }
    CloseHandle(h);
    return s;
}

namespace {

bool put_all(HANDLE h, const std::string& bytes) {
    size_t done = 0;
    while (done < bytes.size()) {
        const DWORD part = static_cast<DWORD>(std::min<size_t>(bytes.size() - done, 8u << 20));
        DWORD wrote = 0;
        if (!WriteFile(h, bytes.data() + done, part, &wrote, nullptr) || wrote == 0) return false;
        done += wrote;
    }
    return true;
}

// The file a link leads to.
std::wstring target_of(const std::wstring& path) {
    const DWORD a = GetFileAttributesW(path.c_str());
    if (a == INVALID_FILE_ATTRIBUTES || !(a & FILE_ATTRIBUTE_REPARSE_POINT)) return path;
    const HANDLE h = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return path;
    std::wstring to(1024, L'\0');
    DWORD n = GetFinalPathNameByHandleW(h, &to[0], static_cast<DWORD>(to.size()), 0);
    if (n >= to.size()) {
        to.resize(n + 1);
        n = GetFinalPathNameByHandleW(h, &to[0], static_cast<DWORD>(to.size()), 0);
    }
    CloseHandle(h);
    if (n == 0 || n >= to.size()) return path;
    to.resize(n);
    return to;
}

bool several_names(const std::wstring& path) {
    const HANDLE h = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    BY_HANDLE_FILE_INFORMATION f = {};
    const bool many = GetFileInformationByHandle(h, &f) && f.nNumberOfLinks > 1;
    CloseHandle(h);
    return many;
}

}  // namespace

unsigned long write(const std::wstring& path, const std::string& bytes, std::wstring& kept) {
    kept.clear();
    const std::wstring to = target_of(path);
    const bool there = GetFileAttributesW(to.c_str()) != INVALID_FILE_ATTRIBUTES;
    if (there) {   // not to be written: say so before anything is made
        const HANDLE h = CreateFileW(to.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) return GetLastError();
        CloseHandle(h);
    }
    std::wstring tmp;
    HANDLE h = INVALID_HANDLE_VALUE;
    for (int i = 0; i < 50 && h == INVALID_HANDLE_VALUE; ++i) {   // never over a file that is there
        tmp = to + L".elfiles-save" + (i ? std::to_wstring(i) : std::wstring());
        h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE && GetLastError() != ERROR_FILE_EXISTS) break;
    }
    const bool beside = h != INVALID_HANDLE_VALUE;   // else no files may be made in this folder: the file itself is written
    if (!beside && !there) return GetLastError();
    if (beside) {
        const bool ok = put_all(h, bytes) && FlushFileBuffers(h);
        const DWORD e = ok ? 0 : GetLastError();
        CloseHandle(h);
        if (!ok) {
            DeleteFileW(tmp.c_str());
            return e ? e : static_cast<DWORD>(ERROR_WRITE_FAULT);
        }
        if (!there) {
            if (MoveFileExW(tmp.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH)) return 0;
            const DWORD me = GetLastError();
            DeleteFileW(tmp.c_str());
            return me;
        }
        if (!several_names(to)) {
            if (ReplaceFileW(to.c_str(), tmp.c_str(), nullptr, REPLACEFILE_IGNORE_MERGE_ERRORS, nullptr, nullptr)) return 0;
            const DWORD re = GetLastError();
            if (GetFileAttributesW(to.c_str()) == INVALID_FILE_ATTRIBUTES) {   // the old one is gone, the new one not yet there
                if (MoveFileExW(tmp.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH)) return 0;
                kept = tmp;
                return re;
            }
        }
    }
    // In place: the new text lies beside until all of it is written.
    h = CreateFileW(to.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        const DWORD e = GetLastError();
        if (beside) DeleteFileW(tmp.c_str());
        return e;
    }
    const bool ok = put_all(h, bytes) && SetEndOfFile(h) && FlushFileBuffers(h);
    const DWORD e = ok ? 0 : GetLastError();
    CloseHandle(h);
    if (ok && beside) DeleteFileW(tmp.c_str());
    if (!ok && beside) kept = tmp;
    return ok ? 0 : e ? e : static_cast<DWORD>(ERROR_WRITE_FAULT);
}

// --- text that was not saved ---

namespace {

constexpr char kMagic[8] = {'E', 'L', 'D', 'R', 'A', 'F', 'T', '1'};

struct Head {   // of the protected part; the path and the text follow
    uint32_t path = 0, enc = 0, exists = 0, pid = 0;
    uint64_t text = 0, size = 0, mtime = 0, when = 0, started = 0;
};

uint64_t as_u64(FILETIME t) { return (static_cast<uint64_t>(t.dwHighDateTime) << 32) | t.dwLowDateTime; }

uint64_t started(HANDLE process) {
    FILETIME a = {}, b = {}, c = {}, d = {};
    return GetProcessTimes(process, &a, &b, &c, &d) ? as_u64(a) : 0;
}

std::wstring draft_name(const std::wstring& dir, const std::wstring& path) {
    std::wstring low(path.size(), L'\0');
    if (path.empty() || LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, path.c_str(), static_cast<int>(path.size()), &low[0], static_cast<int>(low.size()),
                                      nullptr, nullptr, 0) <= 0) {
        low = path;
    }
    uint64_t h = 1469598103934665603ull;
    for (wchar_t c : low) h = (h ^ c) * 1099511628211ull;
    wchar_t name[32];
    swprintf_s(name, L"\\%016llx.draft", static_cast<unsigned long long>(h));
    return dir + name;
}

}  // namespace

std::wstring drafts_dir() {
    wchar_t buf[MAX_PATH];
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
    return n > 0 && n < MAX_PATH ? std::wstring(buf, n) + L"\\ELFiles\\Unsaved" : std::wstring();
}

bool draft_save(const std::wstring& dir, Draft d) {
    if (dir.empty()) return false;
    FILETIME now = {};
    GetSystemTimeAsFileTime(&now);
    Head head;
    head.path = static_cast<uint32_t>(d.path.size());
    head.text = d.text.size();
    head.enc = static_cast<uint32_t>(d.enc);
    head.exists = d.file.exists ? 1u : 0u;
    head.size = d.file.size;
    head.mtime = d.file.mtime;
    head.when = as_u64(now);
    head.pid = GetCurrentProcessId();
    head.started = started(GetCurrentProcess());
    std::string plain_bytes(reinterpret_cast<const char*>(&head), sizeof(head));
    plain_bytes.append(reinterpret_cast<const char*>(d.path.data()), d.path.size() * sizeof(wchar_t));
    plain_bytes.append(reinterpret_cast<const char*>(d.text.data()), d.text.size() * sizeof(wchar_t));
    DATA_BLOB in = {static_cast<DWORD>(plain_bytes.size()), reinterpret_cast<BYTE*>(&plain_bytes[0])}, out = {};
    if (!CryptProtectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return false;
    std::string bytes(kMagic, sizeof(kMagic));
    bytes.append(reinterpret_cast<const char*>(out.pbData), out.cbData);
    LocalFree(out.pbData);
    const size_t up = dir.rfind(L'\\');
    if (up != std::wstring::npos) CreateDirectoryW(dir.substr(0, up).c_str(), nullptr);
    CreateDirectoryW(dir.c_str(), nullptr);
    const std::wstring name = draft_name(dir, d.path), tmp = name + L".tmp" + std::to_wstring(GetCurrentProcessId());
    const HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    const bool ok = put_all(h, bytes);
    CloseHandle(h);
    if (ok && MoveFileExW(tmp.c_str(), name.c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
    DeleteFileW(tmp.c_str());
    return false;
}

bool draft_load(const std::wstring& dir, const std::wstring& path, Draft& out) {
    if (dir.empty()) return false;
    const HANDLE h = CreateFileW(draft_name(dir, path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size = {};
    std::string bytes;
    DWORD got = 0;
    bool ok = GetFileSizeEx(h, &size) && size.QuadPart > static_cast<LONGLONG>(sizeof(kMagic)) && size.QuadPart < (256ll << 20);
    if (ok) {
        bytes.resize(static_cast<size_t>(size.QuadPart));
        ok = ReadFile(h, &bytes[0], static_cast<DWORD>(bytes.size()), &got, nullptr) && got == bytes.size() && memcmp(bytes.data(), kMagic, sizeof(kMagic)) == 0;
    }
    CloseHandle(h);
    if (!ok) return false;
    DATA_BLOB in = {static_cast<DWORD>(bytes.size() - sizeof(kMagic)), reinterpret_cast<BYTE*>(&bytes[sizeof(kMagic)])}, plain_bytes = {};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &plain_bytes)) return false;
    Head head;
    ok = plain_bytes.cbData >= sizeof(head);
    if (ok) {
        memcpy(&head, plain_bytes.pbData, sizeof(head));
        const uint64_t rest = plain_bytes.cbData - sizeof(head), units = head.path + head.text;
        ok = head.text < (1ull << 30) && units * sizeof(wchar_t) == rest;
    }
    if (ok) {
        const char* p = reinterpret_cast<const char*>(plain_bytes.pbData) + sizeof(head);
        out.path.resize(head.path);
        if (head.path) memcpy(&out.path[0], p, head.path * sizeof(wchar_t));
        out.text.resize(static_cast<size_t>(head.text));
        if (head.text) memcpy(&out.text[0], p + head.path * sizeof(wchar_t), static_cast<size_t>(head.text) * sizeof(wchar_t));
        out.enc = static_cast<int>(head.enc);
        out.file = {head.exists != 0, head.size, head.mtime};
        out.when = head.when;
        out.pid = head.pid;
        out.started = head.started;
        ok = CompareStringOrdinal(out.path.c_str(), -1, path.c_str(), -1, TRUE) == CSTR_EQUAL;
    }
    LocalFree(plain_bytes.pbData);
    if (ok && out.pid != GetCurrentProcessId()) {
        if (const HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, out.pid)) {
            DWORD code = 0;
            if (started(p) == out.started && GetExitCodeProcess(p, &code) && code == STILL_ACTIVE) ok = false;
            CloseHandle(p);
        }
    }
    return ok;
}

void draft_remove(const std::wstring& dir, const std::wstring& path) {
    if (!dir.empty()) DeleteFileW(draft_name(dir, path).c_str());
}

void drafts_purge(const std::wstring& dir, int days) {
    if (dir.empty()) return;
    FILETIME now = {};
    GetSystemTimeAsFileTime(&now);
    const uint64_t old = as_u64(now) - static_cast<uint64_t>(days) * 864000000000ull;
    WIN32_FIND_DATAW f = {};
    const HANDLE h = FindFirstFileW((dir + L"\\*.draft*").c_str(), &f);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!(f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && as_u64(f.ftLastWriteTime) < old) DeleteFileW((dir + L"\\" + f.cFileName).c_str());
    } while (FindNextFileW(h, &f));
    FindClose(h);
}

}  // namespace text_file
