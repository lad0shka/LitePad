// file_query.cpp - see file_query.h.
#include "file_query.h"
#include <windows.h>
#include <algorithm>
#include <cwchar>
#include <cwctype>
#include <regex>

namespace file_query {

struct Query::Node {
    enum Kind { AND, OR, NOT, TEXT, GLOB, REGEX, SIZE, AGE, TIME, EXT, TYPE } kind = TEXT;
    int a = -1, b = -1;                    // AND, OR: both; NOT: a
    std::wstring text;                     // TEXT; GLOB (lower case)
    std::shared_ptr<std::wregex> re;       // REGEX
    wchar_t op = L'=';                     // SIZE, AGE: '<' '>' 'l' (<=) 'g' (>=) '='
    uint64_t v = 0, v2 = 0;                // SIZE: bytes; AGE: 100 ns ticks; TIME: [v, v2)
    std::vector<std::wstring> list;        // EXT (lower case, no dot)
    int type = 0;                          // TYPE: an index of kTypes, or -1 folder, -2 file
};

namespace {

constexpr uint64_t kTick = 10000000ull;   // FILETIME ticks per second
constexpr uint64_t kDay = 86400ull * kTick;

struct TypeDef {
    const wchar_t* names;   // '|' separated
    const wchar_t* exts;    // ' ' separated
};
const TypeDef kTypes[] = {
    {L"pictures|picture|images|image|photos|photo",
     L"jpg jpeg jpe jfif png gif bmp dib tif tiff webp heic heif avif jxl jxr wdp ico svg svgz psd psb exr hdr dds tga "
     L"qoi dng cr2 cr3 crw nef nrw arw srf sr2 raf orf rw2 rwl pef srw erf 3fr iiq mef mos mrw kdc dcr x3f"},
    {L"videos|video|movies|movie", L"mp4 m4v mkv avi mov wmv webm mpg mpeg mpe m2ts mts ts flv 3gp ogv vob"},
    {L"music|audio|sounds|sound", L"mp3 flac wav ogg oga opus m4a aac wma aiff aif ape alac mka mid midi"},
    {L"documents|document|docs|doc",
     L"pdf djvu djv doc docx docm odt rtf txt md markdown xls xlsx xlsm ods csv tsv ppt pptx odp epub fb2 mobi xps "
     L"cbz cbt cbr cb7 oxps one pages numbers key"},
    {L"archives|archive", L"zip 7z rar tar gz tgz bz2 tbz2 xz txz zst lz4 lzma cab iso wim arj lzh cpio z"},
    {L"code|source",
     L"c cc cpp cxx h hh hpp hxx inl cs java kt kts py pyw js mjs cjs ts tsx jsx rs go rb php pl lua swift m mm "
     L"scala dart zig nim hs ml fs sql sh bash zsh ps1 psm1 bat cmd html htm css scss less json jsonc xml yml yaml "
     L"toml ini cfg cmake mk gradle vue svelte"},
    {L"apps|app|programs|program|executables", L"exe msi msix appx com scr lnk"},
};
constexpr int kTypeCount = static_cast<int>(sizeof(kTypes) / sizeof(kTypes[0]));

std::wstring lower(std::wstring s) {
    if (!s.empty()) CharLowerBuffW(&s[0], static_cast<DWORD>(s.size()));
    return s;
}

bool contains(const std::wstring& hay, const std::wstring& needle) {
    if (needle.empty()) return true;
    return FindNLSStringEx(LOCALE_NAME_USER_DEFAULT, FIND_FROMSTART | LINGUISTIC_IGNORECASE, hay.c_str(),
                           static_cast<int>(hay.size()), needle.c_str(), static_cast<int>(needle.size()), nullptr,
                           nullptr, nullptr, 0) >= 0;
}

bool in_list(const wchar_t* spaced, const std::wstring& word, wchar_t sep) {
    const size_t n = word.size();
    if (n == 0) return false;
    for (const wchar_t* p = spaced; *p;) {
        const wchar_t* e = wcschr(p, sep);
        const size_t len = e ? static_cast<size_t>(e - p) : wcslen(p);
        if (len == n && wcsncmp(p, word.c_str(), n) == 0) return true;
        if (!e) break;
        p = e + 1;
    }
    return false;
}

std::wstring ext_of(const std::wstring& name) {
    const size_t d = name.rfind(L'.');
    return d == std::wstring::npos || d == 0 ? std::wstring() : lower(name.substr(d + 1));
}

enum TokKind { T_WORD, T_PHRASE, T_REGEX, T_LP, T_RP, T_OR, T_NOT };
struct Tok {
    TokKind kind;
    std::wstring text;
};

bool tokenize(const std::wstring& s, std::vector<Tok>& out, std::wstring& err) {
    size_t i = 0;
    const size_t n = s.size();
    auto quoted = [&](std::wstring& into) {   // at '"': up to the next one
        const size_t end = s.find(L'"', i + 1);
        if (end == std::wstring::npos) {
            err = L"A quote is not closed";
            return false;
        }
        into += s.substr(i + 1, end - i - 1);
        i = end + 1;
        return true;
    };
    while (i < n) {
        const wchar_t c = s[i];
        if (iswspace(c)) {
            ++i;
        } else if (c == L'(') {
            out.push_back({T_LP, L""});
            ++i;
        } else if (c == L')') {
            out.push_back({T_RP, L""});
            ++i;
        } else if (c == L'|') {
            out.push_back({T_OR, L""});
            ++i;
        } else if (c == L'"') {
            std::wstring t;
            if (!quoted(t)) return false;
            out.push_back({T_PHRASE, t});
        } else if (c == L'/' && i + 1 < n) {
            size_t j = i + 1;
            std::wstring pat;
            for (; j < n && s[j] != L'/'; ++j) {
                if (s[j] == L'\\' && j + 1 < n) pat.push_back(s[j++]);
                pat.push_back(s[j]);
            }
            if (j >= n) {
                err = L"A regular expression is not closed with /";
                return false;
            }
            out.push_back({T_REGEX, pat});
            i = j + 1;
        } else if (c == L'-' && i + 1 < n && !iswspace(s[i + 1]) && s[i + 1] != L')') {
            out.push_back({T_NOT, L""});
            ++i;
        } else {
            std::wstring w;
            while (i < n && !iswspace(s[i]) && s[i] != L'(' && s[i] != L')' && s[i] != L'|') {
                if (s[i] == L'"') {
                    if (!quoted(w)) return false;
                } else {
                    w.push_back(s[i++]);
                }
            }
            if (w == L"OR") out.push_back({T_OR, L""});
            else if (w == L"NOT") out.push_back({T_NOT, L""});
            else if (w != L"AND") out.push_back({T_WORD, w});
        }
    }
    return true;
}

// Local midnight of a day as FILETIME (UTC); false for a day that does not exist.
bool local_day(int y, int m, int d, uint64_t& out) {
    SYSTEMTIME lt = {};
    lt.wYear = static_cast<WORD>(y);
    lt.wMonth = static_cast<WORD>(m);
    lt.wDay = static_cast<WORD>(d);
    SYSTEMTIME ut = {};
    FILETIME ft = {};
    if (y < 1601 || y > 30827 || m < 1 || m > 12 || d < 1 || d > 31) return false;
    if (!TzSpecificLocalTimeToSystemTime(nullptr, &lt, &ut) || !SystemTimeToFileTime(&ut, &ft)) return false;
    // SystemTimeToFileTime accepts 31 February: check the day by going back
    FILETIME back_ft = ft;
    SYSTEMTIME back_ut = {}, back_lt = {};
    if (!FileTimeToSystemTime(&back_ft, &back_ut) || !SystemTimeToTzSpecificLocalTime(nullptr, &back_ut, &back_lt) ||
        back_lt.wDay != d) {
        return false;
    }
    out = (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
    return true;
}

bool parse_uint(const std::wstring& s, size_t& i, int digits_max, int& out) {
    const size_t start = i;
    int v = 0;
    while (i < s.size() && iswdigit(s[i]) && static_cast<int>(i - start) < digits_max) v = v * 10 + (s[i++] - L'0');
    out = v;
    return i > start;
}

// "2024", "2024-05", "2024-05-01", "today", "yesterday": [lo, hi)
bool parse_date(const std::wstring& v, uint64_t& lo, uint64_t& hi) {
    if (v == L"today" || v == L"yesterday") {
        SYSTEMTIME now = {};
        GetLocalTime(&now);
        uint64_t today = 0;
        if (!local_day(now.wYear, now.wMonth, now.wDay, today)) return false;
        lo = v == L"today" ? today : today - kDay;
        hi = lo + kDay;
        return true;
    }
    size_t i = 0;
    int y = 0, m = 0, d = 0;
    if (!parse_uint(v, i, 4, y) || i != 4) return false;
    if (i == v.size()) return local_day(y, 1, 1, lo) && local_day(y + 1, 1, 1, hi);
    if (v[i] != L'-' && v[i] != L'.') return false;
    ++i;
    if (!parse_uint(v, i, 2, m)) return false;
    if (i == v.size()) {
        return local_day(y, m, 1, lo) && local_day(m == 12 ? y + 1 : y, m == 12 ? 1 : m + 1, 1, hi);
    }
    if (v[i] != L'-' && v[i] != L'.') return false;
    ++i;
    if (!parse_uint(v, i, 2, d) || i != v.size()) return false;
    if (!local_day(y, m, d, lo)) return false;
    hi = lo + kDay + 2ull * 3600ull * kTick;   // a day of a clock change is up to 25 hours: the next midnight below
    uint64_t next = 0;
    SYSTEMTIME probe = {};
    FILETIME ft = {};
    ft.dwLowDateTime = static_cast<DWORD>(hi);
    ft.dwHighDateTime = static_cast<DWORD>(hi >> 32);
    SYSTEMTIME ut = {};
    if (FileTimeToSystemTime(&ft, &ut) && SystemTimeToTzSpecificLocalTime(nullptr, &ut, &probe) &&
        local_day(probe.wYear, probe.wMonth, probe.wDay, next) && next > lo) {
        hi = next;
    } else {
        hi = lo + kDay;
    }
    return true;
}

bool parse_number(const std::wstring& v, size_t& i, double& out) {
    const size_t start = i;
    bool dot = false;
    while (i < v.size() && (iswdigit(v[i]) || (v[i] == L'.' && !dot) || v[i] == L',')) {
        if (v[i] == L'.' || v[i] == L',') dot = true;
        ++i;
    }
    if (i == start) return false;
    std::wstring num = v.substr(start, i - start);
    std::replace(num.begin(), num.end(), L',', L'.');
    out = _wtof(num.c_str());
    return true;
}

bool parse_size(const std::wstring& v, uint64_t& out) {
    size_t i = 0;
    double n = 0;
    if (!parse_number(v, i, n)) return false;
    std::wstring unit = v.substr(i);
    double k = 1;
    if (unit.empty() || unit == L"b" || unit == L"bytes") k = 1;
    else if (unit == L"k" || unit == L"kb" || unit == L"kib") k = 1024.0;
    else if (unit == L"m" || unit == L"mb" || unit == L"mib") k = 1024.0 * 1024.0;
    else if (unit == L"g" || unit == L"gb" || unit == L"gib") k = 1024.0 * 1024.0 * 1024.0;
    else if (unit == L"t" || unit == L"tb" || unit == L"tib") k = 1024.0 * 1024.0 * 1024.0 * 1024.0;
    else return false;
    const double bytes = n * k;
    if (bytes < 0 || bytes > 1.8e19) return false;
    out = static_cast<uint64_t>(bytes + 0.5);
    return true;
}

bool parse_age(const std::wstring& v, uint64_t& out) {
    size_t i = 0;
    double n = 0;
    if (!parse_number(v, i, n)) return false;
    const std::wstring unit = v.substr(i);
    double sec = 0;
    if (unit == L"s" || unit == L"sec") sec = 1;
    else if (unit == L"min") sec = 60;
    else if (unit == L"h" || unit == L"hr" || unit == L"hours" || unit == L"hour") sec = 3600;
    else if (unit == L"d" || unit == L"days" || unit == L"day") sec = 86400;
    else if (unit == L"w" || unit == L"weeks" || unit == L"week") sec = 7 * 86400;
    else if (unit == L"m" || unit == L"mo" || unit == L"months" || unit == L"month") sec = 30 * 86400;
    else if (unit == L"y" || unit == L"years" || unit == L"year") sec = 365 * 86400;
    else return false;
    out = static_cast<uint64_t>(n * sec * static_cast<double>(kTick));
    return true;
}

bool wild(const wchar_t* s, const wchar_t* p) {
    const wchar_t *star = nullptr, *back = nullptr;
    while (*s) {
        if (*p == L'*') {
            star = p++;
            back = s;
        } else if (*p == L'?' || *p == *s) {
            ++p;
            ++s;
        } else if (star) {
            p = star + 1;
            s = ++back;
        } else {
            return false;
        }
    }
    while (*p == L'*') ++p;
    return *p == 0;
}

class Parser {
public:
    Parser(const std::vector<Tok>& t, std::vector<Query::Node>& nodes, std::wstring& err)
        : t_(t), nodes_(nodes), err_(err) {}
    int run() {
        if (t_.empty()) return -1;
        const int r = expr();
        if (r >= 0 && pos_ < t_.size()) return fail(L"A bracket is closed that was not opened");
        return r;
    }
    bool plain = true;

private:
    const std::vector<Tok>& t_;
    std::vector<Query::Node>& nodes_;
    std::wstring& err_;
    size_t pos_ = 0;

    int fail(const wchar_t* why) {
        if (err_.empty()) err_ = why;
        return -1;
    }
    int add(Query::Node&& n) {
        nodes_.push_back(std::move(n));
        return static_cast<int>(nodes_.size()) - 1;
    }
    int pair(Query::Node::Kind k, int a, int b) {
        Query::Node n;
        n.kind = k;
        n.a = a;
        n.b = b;
        return add(std::move(n));
    }
    bool at(TokKind k) const { return pos_ < t_.size() && t_[pos_].kind == k; }

    int expr() {
        int left = and_expr();
        while (left >= 0 && at(T_OR)) {
            ++pos_;
            plain = false;
            const int right = and_expr();
            if (right < 0) return fail(L"OR needs something on both sides");
            left = pair(Query::Node::OR, left, right);
        }
        return left;
    }
    int and_expr() {
        int left = unary();
        while (left >= 0 && pos_ < t_.size() && !at(T_OR) && !at(T_RP)) {
            const int right = unary();
            if (right < 0) return -1;
            left = pair(Query::Node::AND, left, right);
        }
        return left;
    }
    int unary() {
        if (pos_ >= t_.size()) return fail(L"Something is missing at the end");
        const Tok& tk = t_[pos_++];
        switch (tk.kind) {
        case T_NOT: {
            plain = false;
            const int a = unary();
            return a < 0 ? fail(L"NOT needs something after it") : pair(Query::Node::NOT, a, -1);
        }
        case T_LP: {
            plain = false;
            const int e = expr();
            if (e < 0) return -1;
            if (!at(T_RP)) return fail(L"A bracket is not closed");
            ++pos_;
            return e;
        }
        case T_RP: return fail(L"A bracket is closed that was not opened");
        case T_OR: return fail(L"OR needs something on both sides");
        case T_PHRASE: {
            Query::Node n;
            n.text = tk.text;
            return add(std::move(n));
        }
        case T_REGEX: {
            plain = false;
            Query::Node n;
            n.kind = Query::Node::REGEX;
            try {
                n.re = std::make_shared<std::wregex>(tk.text, std::regex_constants::ECMAScript | std::regex_constants::icase);
            } catch (...) {
                return fail(L"The regular expression is not valid");
            }
            return add(std::move(n));
        }
        case T_WORD: return term(tk.text);
        }
        return -1;
    }

    int text_or_glob(const std::wstring& w) {
        Query::Node n;
        if (w.find_first_of(L"*?") != std::wstring::npos) {
            plain = false;
            n.kind = Query::Node::GLOB;
            n.text = lower(w);
        } else {
            n.text = w;
        }
        return add(std::move(n));
    }

    int term(const std::wstring& w) {
        const size_t opos = w.find_first_of(L":<>=");
        if (opos == std::wstring::npos || opos == 0) return text_or_glob(w);
        const std::wstring field = lower(w.substr(0, opos));
        wchar_t op = w[opos];
        size_t vpos = opos + 1;
        if ((op == L'<' || op == L'>') && vpos < w.size() && w[vpos] == L'=') {
            op = op == L'<' ? L'l' : L'g';
            ++vpos;
        }
        const std::wstring value = lower(w.substr(vpos));
        const bool is_size = field == L"size";
        const bool is_time = field == L"modified" || field == L"date" || field == L"mtime" || field == L"changed";
        const bool is_ext = field == L"ext" || field == L"extension";
        const bool is_type = field == L"type" || field == L"kind" || field == L"is";
        const bool is_name = field == L"name";
        if (!is_size && !is_time && !is_ext && !is_type && !is_name) return text_or_glob(w);   // "C:", "a=b"
        if (value.empty()) return fail(L"A condition has no value");
        if (is_name) return text_or_glob(w.substr(vpos));
        plain = false;
        Query::Node n;
        if (is_size) {
            n.kind = Query::Node::SIZE;
            n.op = op == L':' ? L'=' : op;
            if (!parse_size(value, n.v)) return fail(L"The size is not understood (100K, 5M, 1.5G)");
        } else if (is_time) {
            if (parse_age(value, n.v)) {
                n.kind = Query::Node::AGE;
                n.op = op == L':' || op == L'=' ? L'<' : op;
            } else if (parse_date(value, n.v, n.v2)) {
                n.kind = Query::Node::TIME;
                const uint64_t lo = n.v, hi = n.v2;
                switch (op) {   // to a range [v, v2)
                case L'>': n.v = hi; n.v2 = UINT64_MAX; break;
                case L'g': n.v = lo; n.v2 = UINT64_MAX; break;
                case L'<': n.v = 1; n.v2 = lo; break;
                case L'l': n.v = 1; n.v2 = hi; break;
                default: break;   // = and :: that day
                }
            } else {
                return fail(L"The time is not understood (7d, 2w, 1y, 2024-05-01, today)");
            }
        } else if (is_ext) {
            if (op != L':' && op != L'=') return fail(L"ext: takes a list: ext:jpg,png");
            n.kind = Query::Node::EXT;
            size_t s = 0;
            while (s <= value.size()) {
                size_t e = value.find(L',', s);
                if (e == std::wstring::npos) e = value.size();
                std::wstring x = value.substr(s, e - s);
                while (!x.empty() && x.front() == L'.') x.erase(x.begin());
                if (!x.empty()) n.list.push_back(x);
                s = e + 1;
            }
            if (n.list.empty()) return fail(L"ext: takes a list: ext:jpg,png");
        } else {
            if (op != L':' && op != L'=') return fail(L"type: takes a name: type:pictures");
            n.kind = Query::Node::TYPE;
            if (value == L"folder" || value == L"folders" || value == L"dir" || value == L"directory") {
                n.type = -1;
            } else if (value == L"file" || value == L"files") {
                n.type = -2;
            } else {
                n.type = kTypeCount;
                for (int k = 0; k < kTypeCount; ++k) {
                    if (in_list(kTypes[k].names, value, L'|')) n.type = k;
                }
                if (n.type == kTypeCount) {
                    return fail(L"Types: pictures, videos, music, documents, archives, code, apps, folder, file");
                }
            }
        }
        return add(std::move(n));
    }
};

bool eval(const std::vector<Query::Node>& nodes, int i, const FileEntry& e, const std::wstring& name, uint64_t now) {
    const Query::Node& n = nodes[static_cast<size_t>(i)];
    switch (n.kind) {
    case Query::Node::AND: return eval(nodes, n.a, e, name, now) && eval(nodes, n.b, e, name, now);
    case Query::Node::OR: return eval(nodes, n.a, e, name, now) || eval(nodes, n.b, e, name, now);
    case Query::Node::NOT: return !eval(nodes, n.a, e, name, now);
    case Query::Node::TEXT: return contains(name, n.text);
    case Query::Node::GLOB: return wild(lower(name).c_str(), n.text.c_str());
    case Query::Node::REGEX:
        try {
            return std::regex_search(name, *n.re);
        } catch (...) {   // too complex for this name
            return false;
        }
    case Query::Node::SIZE:
        if (e.is_dir) return false;
        switch (n.op) {
        case L'<': return e.size < n.v;
        case L'>': return e.size > n.v;
        case L'l': return e.size <= n.v;
        case L'g': return e.size >= n.v;
        default: return e.size == n.v;
        }
    case Query::Node::AGE: {
        if (e.mtime == 0) return false;
        const uint64_t limit = now > n.v ? now - n.v : 0;   // changed after this: younger than the age
        return n.op == L'<' || n.op == L'l' ? e.mtime >= limit : e.mtime < limit;
    }
    case Query::Node::TIME: return e.mtime != 0 && e.mtime >= n.v && e.mtime < n.v2;
    case Query::Node::EXT: {
        if (e.is_dir) return false;
        const std::wstring x = ext_of(name);
        return std::find(n.list.begin(), n.list.end(), x) != n.list.end();
    }
    case Query::Node::TYPE:
        if (n.type == -1) return e.is_dir;
        if (n.type == -2) return !e.is_dir;
        return !e.is_dir && in_list(kTypes[n.type].exts, ext_of(name), L' ');
    }
    return false;
}

std::wstring anchor_of(const std::vector<Query::Node>& nodes, int i) {
    const Query::Node& n = nodes[static_cast<size_t>(i)];
    switch (n.kind) {
    case Query::Node::TEXT: return n.text;
    case Query::Node::GLOB: {
        std::wstring best, cur;
        for (wchar_t c : n.text + L"*") {
            if (c == L'*' || c == L'?') {
                if (cur.size() > best.size()) best = cur;
                cur.clear();
            } else {
                cur.push_back(c);
            }
        }
        return best;
    }
    case Query::Node::EXT: return n.list.size() == 1 ? L"." + n.list[0] : std::wstring();
    case Query::Node::AND: {
        std::wstring a = anchor_of(nodes, n.a), b = anchor_of(nodes, n.b);
        return a.size() >= b.size() ? a : b;
    }
    default: return std::wstring();
    }
}

}  // namespace

Query::Query() = default;
Query::~Query() = default;

bool Query::parse(const std::wstring& text, std::wstring* err) {
    nodes_.clear();
    root_ = -1;
    plain_ = true;
    fallback_.clear();
    std::wstring why;
    std::vector<Tok> toks;
    bool ok = tokenize(text, toks, why);
    if (ok) {
        Parser p(toks, nodes_, why);
        root_ = p.run();
        plain_ = p.plain;
        ok = why.empty();
    }
    if (!ok) {
        nodes_.clear();
        root_ = -1;
        plain_ = true;
        fallback_ = text;
        if (err) *err = why;
        return false;
    }
    if (err) err->clear();
    return true;
}

bool Query::match(const FileEntry& e, const std::wstring& name, uint64_t now) const {
    if (!fallback_.empty()) return contains(name, fallback_);
    return root_ < 0 || eval(nodes_, root_, e, name, now);
}

bool Query::empty() const { return root_ < 0 && fallback_.empty(); }
bool Query::plain() const { return plain_; }

std::wstring Query::anchor() const {
    if (!fallback_.empty()) return fallback_;
    return root_ < 0 ? std::wstring() : anchor_of(nodes_, root_);
}

uint64_t now_filetime() {
    FILETIME ft = {};
    GetSystemTimeAsFileTime(&ft);
    return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}

}  // namespace file_query
