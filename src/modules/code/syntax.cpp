// syntax.cpp - small, dependency-free syntax tokenizer for the preview pane.
#include "syntax.h"

#include <cstddef>

namespace {

bool is_space(wchar_t c) {
    return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n' || c == L'\f' || c == L'\v';
}

bool is_digit(wchar_t c) { return c >= L'0' && c <= L'9'; }

bool is_hex(wchar_t c) {
    return is_digit(c) || (c >= L'a' && c <= L'f') || (c >= L'A' && c <= L'F');
}

bool is_alpha(wchar_t c) {
    return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z');
}

bool is_id_start(wchar_t c) { return is_alpha(c) || c == L'_' || c == L'$'; }

bool is_id_char(wchar_t c) { return is_id_start(c) || is_digit(c); }

wchar_t lower_ch(wchar_t c) {
    if (c >= L'A' && c <= L'Z') return static_cast<wchar_t>(c + (L'a' - L'A'));
    return c;
}

bool kw_is(const wchar_t* p, int start, int len, const wchar_t* kw, bool ci) {
    if (!kw) return false;
    int klen = 0;
    while (kw[klen] != L'\0') ++klen;
    if (klen != len) return false;
    for (int i = 0; i < len; ++i) {
        wchar_t a = p[start + i];
        wchar_t b = kw[i];
        if (ci) {
            a = lower_ch(a);
            b = lower_ch(b);
        }
        if (a != b) return false;
    }
    return true;
}

template <size_t N>
bool kw_in(const wchar_t* p, int start, int len, const wchar_t* const (&list)[N], bool ci) {
    for (size_t i = 0; i < N; ++i) {
        if (kw_is(p, start, len, list[i], ci)) return true;
    }
    return false;
}

bool ends_with_t(const wchar_t* p, int start, int len) {
    return len >= 3 && p[start + len - 2] == L'_' && p[start + len - 1] == L't';
}

int first_nonspace(const wchar_t* p, int n) {
    for (int i = 0; i < n; ++i) {
        if (!is_space(p[i])) return i;
    }
    return -1;
}

int find_char(const wchar_t* p, int n, int from, wchar_t ch) {
    if (from < 0) from = 0;
    for (int i = from; i < n; ++i) {
        if (p[i] == ch) return i;
    }
    return -1;
}

int find_seq(const wchar_t* p, int n, int from, const wchar_t* seq) {
    if (from < 0) from = 0;
    int len = 0;
    while (seq[len] != L'\0') ++len;
    for (int i = from; i + len <= n; ++i) {
        bool ok = true;
        for (int k = 0; k < len; ++k) {
            if (p[i + k] != seq[k]) {
                ok = false;
                break;
            }
        }
        if (ok) return i;
    }
    return -1;
}

int scan_quoted(const wchar_t* p, int n, int i, wchar_t quote, wchar_t esc) {
    int e = i + 1;
    while (e < n) {
        const wchar_t c = p[e];
        if (esc != static_cast<wchar_t>(0) && c == esc) {
            if (e + 1 < n) {
                e += 2;
            } else {
                ++e;
            }
            continue;
        }
        if (c == quote) {
            ++e;
            break;
        }
        ++e;
    }
    return e;
}

int scan_entity(const wchar_t* p, int n, int i) {
    int e = i + 1;
    while (e < n && p[e] != L';' && !is_space(p[e])) ++e;
    if (e < n && p[e] == L';') ++e;
    return e;
}

int scan_number(const wchar_t* p, int n, int i) {
    int e = i;
    if (e < n && (p[e] == L'+' || p[e] == L'-')) ++e;
    if (e + 1 < n && p[e] == L'0' && (p[e + 1] == L'x' || p[e + 1] == L'X')) {
        e += 2;
        while (e < n && is_hex(p[e])) ++e;
    } else {
        while (e < n && is_digit(p[e])) ++e;
        if (e < n && p[e] == L'.') {
            ++e;
            while (e < n && is_digit(p[e])) ++e;
        }
        if (e < n && (p[e] == L'e' || p[e] == L'E')) {
            const int save = e;
            ++e;
            if (e < n && (p[e] == L'+' || p[e] == L'-')) ++e;
            if (e < n && is_digit(p[e])) {
                while (e < n && is_digit(p[e])) ++e;
            } else {
                e = save;
            }
        }
    }
    while (e < n && (p[e] == L'u' || p[e] == L'U' || p[e] == L'l' || p[e] == L'L' ||
                     p[e] == L'f' || p[e] == L'F' || p[e] == L'd' || p[e] == L'D')) {
        ++e;
    }
    return e;
}

int scan_css_number(const wchar_t* p, int n, int i) {
    int e = i;
    if (e < n && (p[e] == L'+' || p[e] == L'-')) ++e;
    while (e < n && is_digit(p[e])) ++e;
    if (e < n && p[e] == L'.') {
        ++e;
        while (e < n && is_digit(p[e])) ++e;
    }
    if (e < n && (p[e] == L'e' || p[e] == L'E')) {
        const int save = e;
        ++e;
        if (e < n && (p[e] == L'+' || p[e] == L'-')) ++e;
        if (e < n && is_digit(p[e])) {
            while (e < n && is_digit(p[e])) ++e;
        } else {
            e = save;
        }
    }
    while (e < n && (is_alpha(p[e]) || p[e] == L'%')) ++e;
    return e;
}

int scan_var_sh(const wchar_t* p, int n, int i) {
    int e = i + 1;
    if (e < n && p[e] == L'{') {
        ++e;
        while (e < n && p[e] != L'}') ++e;
        if (e < n) ++e;
        return e;
    }
    while (e < n && is_id_char(p[e])) ++e;
    return e;
}

int scan_var_ps(const wchar_t* p, int n, int i) {
    int e = i + 1;
    if (e < n && p[e] == L'{') {
        ++e;
        while (e < n && p[e] != L'}') ++e;
        if (e < n) ++e;
        return e;
    }
    while (e < n && (is_id_char(p[e]) || p[e] == L':' || p[e] == L'.')) ++e;
    return e;
}

void emit(std::vector<SynSpan>& out, int start, int len, SynTok tok) {
    if (len <= 0 || tok == SYN_TEXT) return;
    if (!out.empty()) {
        SynSpan& last = out.back();
        if (last.tok == tok && last.start + last.len == start) {
            last.len += len;
            return;
        }
    }
    out.push_back(SynSpan{start, len, tok});
}

const wchar_t* const kCKeywords[] = {
    L"if", L"else", L"for", L"while", L"do", L"switch", L"case", L"default", L"break", L"continue",
    L"return", L"goto", L"struct", L"class", L"enum", L"union", L"typedef", L"namespace", L"using",
    L"template", L"typename", L"public", L"private", L"protected", L"virtual", L"override", L"const",
    L"constexpr", L"static", L"inline", L"extern", L"volatile", L"mutable", L"new", L"delete", L"this",
    L"true", L"false", L"nullptr", L"null", L"sizeof", L"auto", L"void", L"bool", L"char", L"int",
    L"short", L"long", L"float", L"double", L"unsigned", L"signed", L"fn", L"let", L"mut", L"impl",
    L"trait", L"pub", L"use", L"mod", L"match", L"func", L"package", L"import", L"var", L"val", L"fun",
    L"interface", L"extends", L"implements", L"throw", L"throws", L"try", L"catch", L"finally", L"async",
    L"await", L"yield", L"self", L"super", L"static_assert", L"operator", L"friend", L"explicit",
    L"noexcept", L"decltype", L"concept", L"requires", L"co_await", L"co_return"
};

const wchar_t* const kCTypes[] = {
    L"int8_t", L"int16_t", L"int32_t", L"int64_t", L"uint8_t", L"uint16_t", L"uint32_t", L"uint64_t",
    L"size_t", L"std", L"string", L"wstring", L"vector", L"String", L"Vec", L"Option", L"i32", L"u32",
    L"i64", L"u64", L"f32", L"f64", L"usize"
};

const wchar_t* const kCsKeywords[] = {
    L"abstract", L"as", L"async", L"await", L"base", L"bool", L"break", L"byte", L"case", L"catch", L"char",
    L"checked", L"class", L"const", L"continue", L"decimal", L"default", L"delegate", L"do", L"double", L"else",
    L"enum", L"event", L"explicit", L"extern", L"false", L"finally", L"fixed", L"float", L"for", L"foreach",
    L"get", L"goto", L"if", L"implicit", L"in", L"init", L"int", L"interface", L"internal", L"is", L"lock",
    L"long", L"nameof", L"namespace", L"new", L"null", L"object", L"operator", L"out", L"override", L"params",
    L"partial", L"private", L"protected", L"public", L"readonly", L"record", L"ref", L"return", L"sbyte",
    L"sealed", L"set", L"short", L"sizeof", L"stackalloc", L"static", L"string", L"struct", L"switch", L"this",
    L"throw", L"true", L"try", L"typeof", L"uint", L"ulong", L"unchecked", L"unsafe", L"ushort", L"using",
    L"var", L"virtual", L"void", L"volatile", L"when", L"where", L"while", L"with", L"yield"
};

const wchar_t* const kJavaKeywords[] = {
    L"abstract", L"assert", L"boolean", L"break", L"byte", L"case", L"catch", L"char", L"class", L"const",
    L"continue", L"default", L"do", L"double", L"else", L"enum", L"extends", L"false", L"final", L"finally",
    L"float", L"for", L"goto", L"if", L"implements", L"import", L"instanceof", L"int", L"interface", L"long",
    L"native", L"new", L"null", L"package", L"permits", L"private", L"protected", L"public", L"record",
    L"return", L"sealed", L"short", L"static", L"strictfp", L"super", L"switch", L"synchronized", L"this",
    L"throw", L"throws", L"transient", L"true", L"try", L"var", L"void", L"volatile", L"while", L"yield"
};

const wchar_t* const kGoKeywords[] = {
    L"break", L"case", L"chan", L"const", L"continue", L"default", L"defer", L"else", L"fallthrough", L"false",
    L"for", L"func", L"go", L"goto", L"if", L"import", L"interface", L"iota", L"map", L"nil", L"package",
    L"range", L"return", L"select", L"struct", L"switch", L"true", L"type", L"var"
};

const wchar_t* const kRustKeywords[] = {
    L"as", L"async", L"await", L"break", L"const", L"continue", L"crate", L"dyn", L"else", L"enum", L"extern",
    L"false", L"fn", L"for", L"if", L"impl", L"in", L"let", L"loop", L"match", L"mod", L"move", L"mut", L"pub",
    L"ref", L"return", L"self", L"Self", L"static", L"struct", L"super", L"trait", L"true", L"type", L"unsafe",
    L"use", L"where", L"while"
};

const wchar_t* const kMoreTypes[] = {
    L"String", L"Object", L"Integer", L"Boolean", L"List", L"Map", L"Task", L"DateTime", L"Exception", L"any",
    L"error", L"byte", L"rune", L"int", L"int8", L"int16", L"int32", L"int64", L"uint", L"uint8", L"uint16",
    L"uint32", L"uint64", L"uintptr", L"float32", L"float64", L"bool", L"char", L"str", L"i8", L"u8", L"i16",
    L"u16", L"i32", L"u32", L"i64", L"u64", L"i128", L"u128", L"isize", L"usize", L"f32", L"f64", L"Vec",
    L"Option", L"Result", L"Box", L"Rc", L"Arc", L"HashMap"
};

const wchar_t* const kJsKeywords[] = {
    L"function", L"const", L"let", L"var", L"class", L"import", L"export", L"from", L"return", L"if",
    L"else", L"for", L"while", L"new", L"this", L"typeof", L"instanceof", L"async", L"await", L"null",
    L"undefined", L"true", L"false", L"switch", L"case", L"default", L"break", L"continue", L"do",
    L"try", L"catch", L"finally", L"throw", L"delete", L"in", L"of", L"void", L"yield", L"static",
    L"super", L"extends"
};

const wchar_t* const kPyKeywords[] = {
    L"def", L"class", L"return", L"if", L"elif", L"else", L"for", L"while", L"in", L"not", L"and",
    L"or", L"is", L"None", L"True", L"False", L"import", L"from", L"as", L"with", L"try", L"except",
    L"finally", L"raise", L"lambda", L"yield", L"pass", L"break", L"continue", L"global", L"nonlocal",
    L"async", L"await", L"self"
};

const wchar_t* const kShKeywords[] = {
    L"if", L"then", L"else", L"elif", L"fi", L"for", L"do", L"done", L"while", L"case", L"esac",
    L"function", L"in", L"return", L"export", L"local"
};

const wchar_t* const kPsKeywords[] = {
    L"function", L"param", L"if", L"else", L"elseif", L"foreach", L"for", L"while", L"return",
    L"switch", L"try", L"catch", L"finally", L"throw", L"begin", L"process", L"end"
};

const wchar_t* const kBatKeywords[] = {
    L"echo", L"set", L"if", L"else", L"goto", L"call", L"exit", L"for", L"in", L"do", L"not",
    L"exist", L"errorlevel", L"setlocal", L"endlocal"
};

const wchar_t* const kSqlKeywords[] = {
    L"select", L"from", L"where", L"insert", L"into", L"values", L"update", L"set", L"delete",
    L"create", L"table", L"index", L"view", L"drop", L"alter", L"join", L"left", L"right", L"inner",
    L"outer", L"on", L"group", L"by", L"order", L"having", L"limit", L"as", L"and", L"or", L"not",
    L"null", L"is", L"in", L"like", L"between", L"distinct", L"union", L"all", L"primary", L"key",
    L"foreign", L"references", L"default"
};

const wchar_t* const kLuaKeywords[] = {
    L"and", L"break", L"do", L"else", L"elseif", L"end", L"false", L"for", L"function", L"goto",
    L"if", L"in", L"local", L"nil", L"not", L"or", L"repeat", L"return", L"then", L"true", L"until",
    L"while"
};

// A string that may go on in the next lines, from `at` with its text at `text`. kind, also the state: 2 Go `...`,
// 3 C# @"..." with "" inside, 4 """...""". Returns where it ends.
int long_string(const wchar_t* p, int n, int at, int text, uint8_t kind, uint8_t& state, std::vector<SynSpan>& out) {
    int e = text;
    for (;; ++e) {
        e = kind == 2 ? find_char(p, n, e, L'`') : kind == 3 ? find_char(p, n, e, L'"') : find_seq(p, n, e, L"\"\"\"");
        if (e < 0) break;
        if (kind == 3 && e + 1 < n && p[e + 1] == L'"') {
            ++e;
            continue;
        }
        break;
    }
    state = e < 0 ? kind : static_cast<uint8_t>(0);
    e = e < 0 ? n : e + (kind == 4 ? 3 : 1);
    emit(out, at, e - at, SYN_STRING);
    return e;
}

bool c_keyword(SynLang lang, const wchar_t* p, int at, int len) {
    switch (lang) {
    case LANG_CS: return kw_in(p, at, len, kCsKeywords, false);
    case LANG_JAVA: return kw_in(p, at, len, kJavaKeywords, false);
    case LANG_GO: return kw_in(p, at, len, kGoKeywords, false);
    case LANG_RUST: return kw_in(p, at, len, kRustKeywords, false);
    default: return kw_in(p, at, len, kCKeywords, false);
    }
}

// C and what is written like it.
void syn_c(SynLang lang, const wchar_t* p, int n, uint8_t& state, std::vector<SynSpan>& out) {
    int i = 0;
    if (state >= 2) i = long_string(p, n, 0, 0, state, state, out);
    if (state == 1) {
        const int e = find_seq(p, n, 0, L"*/");
        if (e < 0) {
            emit(out, 0, n, SYN_COMMENT);
            return;
        }
        emit(out, 0, e + 2, SYN_COMMENT);
        state = static_cast<uint8_t>(0);
        i = e + 2;
    }
    const int first = first_nonspace(p, n);
    while (i < n) {
        const wchar_t c = p[i];
        if (is_space(c)) {
            ++i;
            continue;
        }
        if (c == L'/' && i + 1 < n && p[i + 1] == L'/') {
            emit(out, i, n - i, SYN_COMMENT);
            return;
        }
        if (c == L'/' && i + 1 < n && p[i + 1] == L'*') {
            const int e = find_seq(p, n, i + 2, L"*/");
            if (e < 0) {
                emit(out, i, n - i, SYN_COMMENT);
                state = static_cast<uint8_t>(1);
                return;
            }
            emit(out, i, e + 2 - i, SYN_COMMENT);
            i = e + 2;
            continue;
        }
        if (lang == LANG_RUST && c == L'\'' && !(i + 1 < n && p[i + 1] == L'\\') && !(i + 2 < n && p[i + 2] == L'\'')) {   // a lifetime
            int e = i + 1;
            while (e < n && is_id_char(p[e])) ++e;
            emit(out, i, e - i, SYN_TYPE);
            i = e;
            continue;
        }
        if (lang == LANG_RUST && c == L'#' && i + 1 < n && (p[i + 1] == L'[' || p[i + 1] == L'!')) {
            const int e = find_char(p, n, i, L']');
            emit(out, i, (e < 0 ? n : e + 1) - i, SYN_PREPROC);
            i = e < 0 ? n : e + 1;
            continue;
        }
        if (lang == LANG_JAVA && c == L'@' && i + 1 < n && is_id_start(p[i + 1])) {
            int e = i + 1;
            while (e < n && is_id_char(p[e])) ++e;
            emit(out, i, e - i, SYN_PREPROC);
            i = e;
            continue;
        }
        if (lang == LANG_GO && c == L'`') {
            i = long_string(p, n, i, i + 1, 2, state, out);
            continue;
        }
        if (lang == LANG_CS && (c == L'@' || c == L'$')) {
            int q = i;
            bool at = false;
            for (; q < n && (p[q] == L'@' || p[q] == L'$'); ++q) at = at || p[q] == L'@';
            if (q < n && p[q] == L'"' && at) {
                i = long_string(p, n, i, q + 1, 3, state, out);
                continue;
            }
        }
        if ((lang == LANG_CS || lang == LANG_JAVA) && c == L'"' && find_seq(p, n, i, L"\"\"\"") == i) {
            i = long_string(p, n, i, i + 3, 4, state, out);
            continue;
        }
        if (c == L'"' || c == L'\'') {
            const int e = scan_quoted(p, n, i, c, L'\\');
            emit(out, i, e - i, SYN_STRING);
            i = e;
            continue;
        }
        if (i == first && c == L'#') {
            emit(out, i, n - i, SYN_PREPROC);
            return;
        }
        if (is_digit(c) || (c == L'.' && i + 1 < n && is_digit(p[i + 1]))) {
            int e = scan_number(p, n, i);
            while (lang == LANG_C && e + 1 < n && p[e] == L'\'' && is_hex(p[e + 1])) e = scan_number(p, n, e + 1);   // 1'000
            emit(out, i, e - i, SYN_NUMBER);
            i = e;
            continue;
        }
        if (is_id_start(c)) {
            int e = i + 1;
            while (e < n && is_id_char(p[e])) ++e;
            const int len = e - i;
            if (c_keyword(lang, p, i, len)) {
                emit(out, i, len, SYN_KEYWORD);
            } else if (lang == LANG_C ? kw_in(p, i, len, kCTypes, false) || ends_with_t(p, i, len) : kw_in(p, i, len, kMoreTypes, false)) {
                emit(out, i, len, SYN_TYPE);
            }
            i = e;
            continue;
        }
        ++i;
    }
}

void syn_js(const wchar_t* p, int n, uint8_t& state, std::vector<SynSpan>& out) {
    int i = 0;
    if (state == 1) {
        const int e = find_seq(p, n, 0, L"*/");
        if (e < 0) {
            emit(out, 0, n, SYN_COMMENT);
            return;
        }
        emit(out, 0, e + 2, SYN_COMMENT);
        state = static_cast<uint8_t>(0);
        i = e + 2;
    }
    while (i < n) {
        const wchar_t c = p[i];
        if (is_space(c)) {
            ++i;
            continue;
        }
        if (c == L'/' && i + 1 < n && p[i + 1] == L'/') {
            emit(out, i, n - i, SYN_COMMENT);
            return;
        }
        if (c == L'/' && i + 1 < n && p[i + 1] == L'*') {
            const int e = find_seq(p, n, i + 2, L"*/");
            if (e < 0) {
                emit(out, i, n - i, SYN_COMMENT);
                state = static_cast<uint8_t>(1);
                return;
            }
            emit(out, i, e + 2 - i, SYN_COMMENT);
            i = e + 2;
            continue;
        }
        if (c == L'"' || c == L'\'' || c == L'`') {
            const int e = scan_quoted(p, n, i, c, L'\\');
            emit(out, i, e - i, SYN_STRING);
            i = e;
            continue;
        }
        if (is_digit(c) || (c == L'.' && i + 1 < n && is_digit(p[i + 1]))) {
            const int e = scan_number(p, n, i);
            emit(out, i, e - i, SYN_NUMBER);
            i = e;
            continue;
        }
        if (is_id_start(c)) {
            int e = i + 1;
            while (e < n && is_id_char(p[e])) ++e;
            const int len = e - i;
            if (kw_in(p, i, len, kJsKeywords, false)) emit(out, i, len, SYN_KEYWORD);
            i = e;
            continue;
        }
        ++i;
    }
}

void syn_py(const wchar_t* p, int n, uint8_t& state, std::vector<SynSpan>& out) {
    int i = 0;
    if (state == 1 || state == 2) {
        const wchar_t* seq = state == 1 ? L"\"\"\"" : L"'''";
        const int e = find_seq(p, n, 0, seq);
        if (e < 0) {
            emit(out, 0, n, SYN_STRING);
            return;
        }
        emit(out, 0, e + 3, SYN_STRING);
        state = static_cast<uint8_t>(0);
        i = e + 3;
    }
    while (i < n) {
        const wchar_t c = p[i];
        if (is_space(c)) {
            ++i;
            continue;
        }
        if (c == L'#') {
            emit(out, i, n - i, SYN_COMMENT);
            return;
        }
        if (c == L'"' && i + 2 < n && p[i + 1] == L'"' && p[i + 2] == L'"') {
            const int e = find_seq(p, n, i + 3, L"\"\"\"");
            if (e < 0) {
                emit(out, i, n - i, SYN_STRING);
                state = static_cast<uint8_t>(1);
                return;
            }
            emit(out, i, e + 3 - i, SYN_STRING);
            i = e + 3;
            continue;
        }
        if (c == L'\'' && i + 2 < n && p[i + 1] == L'\'' && p[i + 2] == L'\'') {
            const int e = find_seq(p, n, i + 3, L"'''");
            if (e < 0) {
                emit(out, i, n - i, SYN_STRING);
                state = static_cast<uint8_t>(2);
                return;
            }
            emit(out, i, e + 3 - i, SYN_STRING);
            i = e + 3;
            continue;
        }
        if (c == L'"' || c == L'\'') {
            const int e = scan_quoted(p, n, i, c, L'\\');
            emit(out, i, e - i, SYN_STRING);
            i = e;
            continue;
        }
        if (c == L'@') {
            int e = i + 1;
            while (e < n && is_id_char(p[e])) ++e;
            if (e > i + 1) {
                emit(out, i, e - i, SYN_PREPROC);
                i = e;
            } else {
                ++i;
            }
            continue;
        }
        if (is_digit(c) || (c == L'.' && i + 1 < n && is_digit(p[i + 1]))) {
            const int e = scan_number(p, n, i);
            emit(out, i, e - i, SYN_NUMBER);
            i = e;
            continue;
        }
        if (is_id_start(c)) {
            int e = i + 1;
            while (e < n && is_id_char(p[e])) ++e;
            const int len = e - i;
            if (kw_in(p, i, len, kPyKeywords, false)) emit(out, i, len, SYN_KEYWORD);
            i = e;
            continue;
        }
        ++i;
    }
}

void syn_sh(const wchar_t* p, int n, uint8_t& state, std::vector<SynSpan>& out) {
    (void)state;
    int i = 0;
    while (i < n) {
        const wchar_t c = p[i];
        if (is_space(c)) {
            ++i;
            continue;
        }
        if (c == L'#') {
            emit(out, i, n - i, SYN_COMMENT);
            return;
        }
        if (c == L'"') {
            const int e = scan_quoted(p, n, i, c, L'\\');
            emit(out, i, e - i, SYN_STRING);
            i = e;
            continue;
        }
        if (c == L'\'') {
            const int e = scan_quoted(p, n, i, c, static_cast<wchar_t>(0));
            emit(out, i, e - i, SYN_STRING);
            i = e;
            continue;
        }
        if (c == L'$') {
            const int e = scan_var_sh(p, n, i);
            if (e > i + 1) {
                emit(out, i, e - i, SYN_TYPE);
                i = e;
            } else {
                ++i;
            }
            continue;
        }
        if (is_digit(c)) {
            const int e = scan_number(p, n, i);
            emit(out, i, e - i, SYN_NUMBER);
            i = e;
            continue;
        }
        if (is_id_start(c)) {
            int e = i + 1;
            while (e < n && is_id_char(p[e])) ++e;
            const int len = e - i;
            if (kw_in(p, i, len, kShKeywords, false)) emit(out, i, len, SYN_KEYWORD);
            i = e;
            continue;
        }
        ++i;
    }
}

void syn_ps(const wchar_t* p, int n, uint8_t& state, std::vector<SynSpan>& out) {
    int i = 0;
    if (state == 1) {
        const int e = find_seq(p, n, 0, L"#>");
        if (e < 0) {
            emit(out, 0, n, SYN_COMMENT);
            return;
        }
        emit(out, 0, e + 2, SYN_COMMENT);
        state = static_cast<uint8_t>(0);
        i = e + 2;
    }
    while (i < n) {
        const wchar_t c = p[i];
        if (is_space(c)) {
            ++i;
            continue;
        }
        if (c == L'#') {
            emit(out, i, n - i, SYN_COMMENT);
            return;
        }
        if (c == L'<' && i + 1 < n && p[i + 1] == L'#') {
            const int e = find_seq(p, n, i + 2, L"#>");
            if (e < 0) {
                emit(out, i, n - i, SYN_COMMENT);
                state = static_cast<uint8_t>(1);
                return;
            }
            emit(out, i, e + 2 - i, SYN_COMMENT);
            i = e + 2;
            continue;
        }
        if (c == L'"') {
            const int e = scan_quoted(p, n, i, c, L'`');
            emit(out, i, e - i, SYN_STRING);
            i = e;
            continue;
        }
        if (c == L'\'') {
            const int e = scan_quoted(p, n, i, c, static_cast<wchar_t>(0));
            emit(out, i, e - i, SYN_STRING);
            i = e;
            continue;
        }
        if (c == L'$') {
            const int e = scan_var_ps(p, n, i);
            if (e > i + 1) {
                emit(out, i, e - i, SYN_TYPE);
                i = e;
            } else {
                ++i;
            }
            continue;
        }
        if (is_digit(c) || (c == L'.' && i + 1 < n && is_digit(p[i + 1]))) {
            const int e = scan_number(p, n, i);
            emit(out, i, e - i, SYN_NUMBER);
            i = e;
            continue;
        }
        if (is_id_start(c)) {
            int e = i + 1;
            while (e < n && is_id_char(p[e])) ++e;
            const int len = e - i;
            if (kw_in(p, i, len, kPsKeywords, true)) emit(out, i, len, SYN_KEYWORD);
            i = e;
            continue;
        }
        ++i;
    }
}

void syn_bat(const wchar_t* p, int n, uint8_t& state, std::vector<SynSpan>& out) {
    (void)state;
    const int first = first_nonspace(p, n);
    if (first >= 0 && first + 1 < n && p[first] == L':' && p[first + 1] == L':') {
        emit(out, 0, n, SYN_COMMENT);
        return;
    }
    if (first >= 0 && first + 3 <= n && kw_is(p, first, 3, L"rem", true) &&
        (first + 3 >= n || !is_id_char(p[first + 3]))) {
        emit(out, 0, n, SYN_COMMENT);
        return;
    }
    int i = 0;
    while (i < n) {
        const wchar_t c = p[i];
        if (is_space(c)) {
            ++i;
            continue;
        }
        if (i == first && c == L':') {
            int e = i + 1;
            while (e < n && (is_id_char(p[e]) || p[e] == L'-')) ++e;
            emit(out, i, e - i, SYN_PREPROC);
            i = e;
            continue;
        }
        if (c == L'%') {
            const int e = find_char(p, n, i + 1, L'%');
            if (e >= 0) {
                emit(out, i, e + 1 - i, SYN_TYPE);
                i = e + 1;
            } else {
                int j = i + 1;
                while (j < n && is_id_char(p[j])) ++j;
                if (j > i + 1) {
                    emit(out, i, j - i, SYN_TYPE);
                    i = j;
                } else {
                    ++i;
                }
            }
            continue;
        }
        if (c == L'!') {
            const int e = find_char(p, n, i + 1, L'!');
            if (e >= 0) {
                emit(out, i, e + 1 - i, SYN_TYPE);
                i = e + 1;
            } else {
                int j = i + 1;
                while (j < n && is_id_char(p[j])) ++j;
                if (j > i + 1) {
                    emit(out, i, j - i, SYN_TYPE);
                    i = j;
                } else {
                    ++i;
                }
            }
            continue;
        }
        if (c == L'"') {
            const int e = scan_quoted(p, n, i, c, static_cast<wchar_t>(0));
            emit(out, i, e - i, SYN_STRING);
            i = e;
            continue;
        }
        if (is_digit(c)) {
            const int e = scan_number(p, n, i);
            emit(out, i, e - i, SYN_NUMBER);
            i = e;
            continue;
        }
        if (is_id_start(c)) {
            int e = i + 1;
            while (e < n && is_id_char(p[e])) ++e;
            const int len = e - i;
            if (kw_in(p, i, len, kBatKeywords, true)) emit(out, i, len, SYN_KEYWORD);
            i = e;
            continue;
        }
        ++i;
    }
}

void syn_ini(const wchar_t* p, int n, uint8_t& state, std::vector<SynSpan>& out) {
    (void)state;
    int i = 0;
    const int first = first_nonspace(p, n);
    if (first >= 0 && p[first] != L';' && p[first] != L'#' && p[first] != L'[') {
        int j = first;
        while (j < n && p[j] != L'=' && p[j] != L':') ++j;
        if (j < n) {
            int ke = j;
            while (ke > first && is_space(p[ke - 1])) --ke;
            if (ke > first) emit(out, first, ke - first, SYN_ATTR);
            i = j + 1;
        } else {
            i = first;
        }
    }
    while (i < n) {
        const wchar_t c = p[i];
        if (is_space(c)) {
            ++i;
            continue;
        }
        if (c == L';' || c == L'#') {
            emit(out, i, n - i, SYN_COMMENT);
            return;
        }
        if (c == L'[') {
            const int e = find_char(p, n, i + 1, L']');
            if (e < 0) {
                emit(out, i, n - i, SYN_TAG);
                return;
            }
            emit(out, i, e + 1 - i, SYN_TAG);
            i = e + 1;
            continue;
        }
        if (c == L'"' || c == L'\'') {
            const int e = scan_quoted(p, n, i, c, L'\\');
            emit(out, i, e - i, SYN_STRING);
            i = e;
            continue;
        }
        if (is_digit(c) || ((c == L'-' || c == L'+') && i + 1 < n && is_digit(p[i + 1]))) {
            const int e = scan_number(p, n, i);
            emit(out, i, e - i, SYN_NUMBER);
            i = e;
            continue;
        }
        ++i;
    }
}

// key: value, comments only after a space, so "http://a#b" is one word.
void syn_yaml(const wchar_t* p, int n, uint8_t& state, std::vector<SynSpan>& out) {
    (void)state;
    int i = first_nonspace(p, n);
    if (i < 0) return;
    if (n - i >= 3 && (find_seq(p, n, i, L"---") == i || find_seq(p, n, i, L"...") == i)) {
        emit(out, i, 3, SYN_TAG);
        i += 3;
    }
    while (i < n) {
        const wchar_t c = p[i];
        if (is_space(c)) {
            ++i;
            continue;
        }
        const bool after_space = i == 0 || is_space(p[i - 1]);
        if (c == L'#' && after_space) {
            emit(out, i, n - i, SYN_COMMENT);
            return;
        }
        if (c == L'-' && (i + 1 >= n || is_space(p[i + 1]))) {
            ++i;
            continue;
        }
        if (find_seq(p, n, i, L"[]") == i || find_seq(p, n, i, L"{}") == i || c == L'[' || c == L']' || c == L'{' || c == L'}' || c == L',') {
            ++i;
            continue;
        }
        int e = i;
        if (c == L'"' || c == L'\'') {
            e = scan_quoted(p, n, i, c, c == L'"' ? L'\\' : L'\0');
        } else {   // a word, or a key of several words
            while (e < n && !(p[e] == L':' && (e + 1 >= n || is_space(p[e + 1]))) && !(p[e] == L'#' && e > i && is_space(p[e - 1])) && p[e] != L',' &&
                   p[e] != L']' && p[e] != L'}') {
                ++e;
            }
            while (e > i && is_space(p[e - 1])) --e;
        }
        if (e <= i) {
            ++i;
            continue;
        }
        int after = e;
        while (after < n && is_space(p[after])) ++after;
        if (after < n && p[after] == L':' && (after + 1 >= n || is_space(p[after + 1]))) {
            emit(out, i, e - i, SYN_ATTR);
            i = after + 1;
            continue;
        }
        static const wchar_t* const kWords[] = {L"true", L"false", L"null", L"yes", L"no", L"on", L"off", L"~"};
        if (c == L'"' || c == L'\'') {
            emit(out, i, e - i, SYN_STRING);
        } else if (c == L'&' || c == L'*' || c == L'!') {
            emit(out, i, e - i, SYN_TYPE);
        } else if (kw_in(p, i, e - i, kWords, true)) {
            emit(out, i, e - i, SYN_KEYWORD);
        } else if (is_digit(c) || ((c == L'-' || c == L'+') && i + 1 < e && is_digit(p[i + 1]))) {
            const int from = is_digit(c) ? i : i + 1;
            if (scan_number(p, n, from) == e) emit(out, i, e - i, SYN_NUMBER);
        }
        i = e;
    }
}

void syn_json(const wchar_t* p, int n, uint8_t& state, std::vector<SynSpan>& out) {
    (void)state;
    int i = 0;
    while (i < n) {
        const wchar_t c = p[i];
        if (is_space(c)) {
            ++i;
            continue;
        }
        if (c == L'/' && i + 1 < n && p[i + 1] == L'/') {
            emit(out, i, n - i, SYN_COMMENT);
            return;
        }
        if (c == L'"') {
            const int e = scan_quoted(p, n, i, c, L'\\');
            int j = e;
            while (j < n && is_space(p[j])) ++j;
            const SynTok tok = (j < n && p[j] == L':') ? SYN_ATTR : SYN_STRING;
            emit(out, i, e - i, tok);
            i = e;
            continue;
        }
        if (is_digit(c) || (c == L'-' && i + 1 < n && is_digit(p[i + 1]))) {
            const int e = scan_number(p, n, i);
            emit(out, i, e - i, SYN_NUMBER);
            i = e;
            continue;
        }
        if (is_id_start(c)) {
            int e = i + 1;
            while (e < n && is_id_char(p[e])) ++e;
            const int len = e - i;
            if (kw_is(p, i, len, L"true", false) || kw_is(p, i, len, L"false", false) ||
                kw_is(p, i, len, L"null", false)) {
                emit(out, i, len, SYN_KEYWORD);
            }
            i = e;
            continue;
        }
        ++i;
    }
}

// An entity (&amp; &#169;) at p[i] as a number span; returns where scanning goes on.
int xml_entity(const wchar_t* p, int n, int i, std::vector<SynSpan>& out) {
    const int e = scan_entity(p, n, i);
    if (e > i + 1) {
        emit(out, i, e - i, SYN_NUMBER);
        return e;
    }
    return i + 1;
}

// A quoted attribute value starting at p[i]; an unclosed one runs to the end of the line and leaves state 3 / 4
// for the next line. False when the line ended inside it.
bool xml_quoted(const wchar_t* p, int n, int& i, uint8_t& state, std::vector<SynSpan>& out) {
    const wchar_t c = p[i];
    const int e = find_char(p, n, i + 1, c);
    if (e < 0) {
        emit(out, i, n - i, SYN_STRING);
        state = static_cast<uint8_t>(c == L'"' ? 3 : 4);
        i = n;
        return false;
    }
    emit(out, i, e + 1 - i, SYN_STRING);
    i = e + 1;
    return true;
}

// The inside of a tag after its name: attributes, values, entities, up to '>' / '/>' / '?>'. state 3 / 4: the line
// starts inside a value left open. True when the tag closed (state 0), false at the end of the line (state 2-4).
bool xml_tag_interior(const wchar_t* p, int n, int& i, uint8_t& state, std::vector<SynSpan>& out) {
    while (i < n) {
        if (state == 3 || state == 4) {
            const wchar_t q = state == 3 ? L'"' : L'\'';
            const int e = find_char(p, n, i, q);
            if (e < 0) {
                emit(out, i, n - i, SYN_STRING);
                i = n;
                return false;
            }
            emit(out, i, e + 1 - i, SYN_STRING);
            state = static_cast<uint8_t>(2);
            i = e + 1;
            continue;
        }
        const wchar_t c = p[i];
        if (c == L'>') {
            emit(out, i, 1, SYN_PUNCT);
            ++i;
            state = static_cast<uint8_t>(0);
            return true;
        }
        if ((c == L'/' || c == L'?') && i + 1 < n && p[i + 1] == L'>') {
            emit(out, i, 2, SYN_PUNCT);
            i += 2;
            state = static_cast<uint8_t>(0);
            return true;
        }
        if (c == L'=') {
            emit(out, i, 1, SYN_PUNCT);
            ++i;
        } else if (c == L'"' || c == L'\'') {
            if (!xml_quoted(p, n, i, state, out)) return false;
        } else if (c == L'&') {
            i = xml_entity(p, n, i, out);
        } else if (is_id_start(c)) {
            int e = i + 1;
            while (e < n && (is_id_char(p[e]) || p[e] == L'-' || p[e] == L':' || p[e] == L'.')) ++e;
            emit(out, i, e - i, SYN_ATTR);
            i = e;
        } else {
            ++i;
        }
    }
    return false;
}

// '<', '</', '<?' or '<!' and the tag name at p[i]; then the tag's inside (state 2).
bool xml_tag(const wchar_t* p, int n, int& i, uint8_t& state, std::vector<SynSpan>& out) {
    const int open_start = i;
    int open_len = 1;
    if (i + 1 < n && (p[i + 1] == L'/' || p[i + 1] == L'?' || p[i + 1] == L'!')) open_len = 2;
    emit(out, open_start, open_len, SYN_PUNCT);
    i = open_start + open_len;
    const int name_start = i;
    while (i < n && (is_id_char(p[i]) || p[i] == L'-' || p[i] == L':' || p[i] == L'.')) ++i;
    if (i > name_start) emit(out, name_start, i - name_start, SYN_TAG);
    state = static_cast<uint8_t>(2);
    return xml_tag_interior(p, n, i, state, out);
}

// XML / HTML line. state: 0 text, 1 inside a comment, 2 inside a tag, 3 / 4 inside a "..." / '...' value.
void syn_xml(const wchar_t* p, int n, uint8_t& state, std::vector<SynSpan>& out) {
    int i = 0;
    if (state == 1) {
        const int e = find_seq(p, n, 0, L"-->");
        if (e < 0) {
            emit(out, 0, n, SYN_COMMENT);
            return;
        }
        emit(out, 0, e + 3, SYN_COMMENT);
        state = static_cast<uint8_t>(0);
        i = e + 3;
    } else if (state == 2 || state == 3 || state == 4) {
        if (!xml_tag_interior(p, n, i, state, out)) return;
    }
    while (i < n) {
        if (p[i] == L'<' && i + 3 < n && p[i + 1] == L'!' && p[i + 2] == L'-' && p[i + 3] == L'-') {
            const int e = find_seq(p, n, i + 4, L"-->");
            if (e < 0) {
                emit(out, i, n - i, SYN_COMMENT);
                state = static_cast<uint8_t>(1);
                return;
            }
            emit(out, i, e + 3 - i, SYN_COMMENT);
            i = e + 3;
        } else if (p[i] == L'<') {
            if (!xml_tag(p, n, i, state, out)) return;
        } else if (p[i] == L'&') {
            i = xml_entity(p, n, i, out);
        } else {
            ++i;
        }
    }
}

void syn_css(const wchar_t* p, int n, uint8_t& state, std::vector<SynSpan>& out) {
    int i = 0;
    if (state == 1) {
        const int e = find_seq(p, n, 0, L"*/");
        if (e < 0) {
            emit(out, 0, n, SYN_COMMENT);
            return;
        }
        emit(out, 0, e + 2, SYN_COMMENT);
        state = static_cast<uint8_t>(0);
        i = e + 2;
    }
    const int first = first_nonspace(p, n);
    const int brace = find_char(p, n, 0, L'{');
    if (first >= 0 && brace >= 0 && first < brace) {
        const bool comment_first = first + 1 < n && p[first] == L'/' && p[first + 1] == L'*';
        if (!comment_first) {
            int se = brace;
            while (se > first && is_space(p[se - 1])) --se;
            if (se > first) emit(out, first, se - first, SYN_TAG);
            i = brace + 1;
        }
    }
    while (i < n) {
        const wchar_t c = p[i];
        if (is_space(c)) {
            ++i;
            continue;
        }
        if (c == L'/' && i + 1 < n && p[i + 1] == L'*') {
            const int e = find_seq(p, n, i + 2, L"*/");
            if (e < 0) {
                emit(out, i, n - i, SYN_COMMENT);
                state = static_cast<uint8_t>(1);
                return;
            }
            emit(out, i, e + 2 - i, SYN_COMMENT);
            i = e + 2;
            continue;
        }
        if (c == L'"' || c == L'\'') {
            const int e = scan_quoted(p, n, i, c, L'\\');
            emit(out, i, e - i, SYN_STRING);
            i = e;
            continue;
        }
        if (c == L'#' && i + 1 < n && is_hex(p[i + 1])) {
            int e = i + 1;
            while (e < n && is_hex(p[e]) && e - i < 9) ++e;
            emit(out, i, e - i, SYN_NUMBER);
            i = e;
            continue;
        }
        if (is_digit(c) || ((c == L'-' || c == L'+') && i + 1 < n && is_digit(p[i + 1])) ||
            (c == L'.' && i + 1 < n && is_digit(p[i + 1]))) {
            const int e = scan_css_number(p, n, i);
            emit(out, i, e - i, SYN_NUMBER);
            i = e;
            continue;
        }
        if (is_id_start(c)) {
            int e = i + 1;
            while (e < n && (is_id_char(p[e]) || p[e] == L'-')) ++e;
            int j = e;
            while (j < n && is_space(p[j])) ++j;
            if (j < n && p[j] == L':') emit(out, i, e - i, SYN_ATTR);
            i = e;
            continue;
        }
        ++i;
    }
}

void syn_sql(const wchar_t* p, int n, uint8_t& state, std::vector<SynSpan>& out) {
    int i = 0;
    if (state == 1) {
        const int e = find_seq(p, n, 0, L"*/");
        if (e < 0) {
            emit(out, 0, n, SYN_COMMENT);
            return;
        }
        emit(out, 0, e + 2, SYN_COMMENT);
        state = static_cast<uint8_t>(0);
        i = e + 2;
    }
    while (i < n) {
        const wchar_t c = p[i];
        if (is_space(c)) {
            ++i;
            continue;
        }
        if (c == L'-' && i + 1 < n && p[i + 1] == L'-') {
            emit(out, i, n - i, SYN_COMMENT);
            return;
        }
        if (c == L'/' && i + 1 < n && p[i + 1] == L'*') {
            const int e = find_seq(p, n, i + 2, L"*/");
            if (e < 0) {
                emit(out, i, n - i, SYN_COMMENT);
                state = static_cast<uint8_t>(1);
                return;
            }
            emit(out, i, e + 2 - i, SYN_COMMENT);
            i = e + 2;
            continue;
        }
        if (c == L'\'') {
            int e = i + 1;
            while (e < n) {
                if (p[e] == L'\'') {
                    if (e + 1 < n && p[e + 1] == L'\'') {
                        e += 2;
                        continue;
                    }
                    ++e;
                    break;
                }
                ++e;
            }
            emit(out, i, e - i, SYN_STRING);
            i = e;
            continue;
        }
        if (is_digit(c) || ((c == L'-' || c == L'+') && i + 1 < n && is_digit(p[i + 1]))) {
            const int e = scan_number(p, n, i);
            emit(out, i, e - i, SYN_NUMBER);
            i = e;
            continue;
        }
        if (is_id_start(c)) {
            int e = i + 1;
            while (e < n && is_id_char(p[e])) ++e;
            const int len = e - i;
            if (kw_in(p, i, len, kSqlKeywords, true)) emit(out, i, len, SYN_KEYWORD);
            i = e;
            continue;
        }
        ++i;
    }
}

void syn_lua(const wchar_t* p, int n, uint8_t& state, std::vector<SynSpan>& out) {
    int i = 0;
    if (state == 1) {
        const int e = find_seq(p, n, 0, L"]]");
        if (e < 0) {
            emit(out, 0, n, SYN_COMMENT);
            return;
        }
        emit(out, 0, e + 2, SYN_COMMENT);
        state = static_cast<uint8_t>(0);
        i = e + 2;
    }
    while (i < n) {
        const wchar_t c = p[i];
        if (is_space(c)) {
            ++i;
            continue;
        }
        if (c == L'-' && i + 1 < n && p[i + 1] == L'-') {
            if (i + 3 < n && p[i + 2] == L'[' && p[i + 3] == L'[') {
                const int e = find_seq(p, n, i + 4, L"]]");
                if (e < 0) {
                    emit(out, i, n - i, SYN_COMMENT);
                    state = static_cast<uint8_t>(1);
                    return;
                }
                emit(out, i, e + 2 - i, SYN_COMMENT);
                i = e + 2;
            } else {
                emit(out, i, n - i, SYN_COMMENT);
                return;
            }
            continue;
        }
        if (c == L'"' || c == L'\'') {
            const int e = scan_quoted(p, n, i, c, L'\\');
            emit(out, i, e - i, SYN_STRING);
            i = e;
            continue;
        }
        if (is_digit(c) || (c == L'.' && i + 1 < n && is_digit(p[i + 1]))) {
            const int e = scan_number(p, n, i);
            emit(out, i, e - i, SYN_NUMBER);
            i = e;
            continue;
        }
        if (is_id_start(c)) {
            int e = i + 1;
            while (e < n && is_id_char(p[e])) ++e;
            const int len = e - i;
            if (kw_in(p, i, len, kLuaKeywords, false)) emit(out, i, len, SYN_KEYWORD);
            i = e;
            continue;
        }
        ++i;
    }
}

bool md_fence(const wchar_t* p, int n, int first) {
    return first >= 0 && first + 2 < n && p[first] == L'`' && p[first + 1] == L'`' && p[first + 2] == L'`';
}

void syn_md(const wchar_t* p, int n, uint8_t& state, std::vector<SynSpan>& out) {
    const int first = first_nonspace(p, n);
    if (state == 1) {
        const bool close = md_fence(p, n, first);
        emit(out, 0, n, SYN_STRING);
        state = close ? static_cast<uint8_t>(0) : static_cast<uint8_t>(1);
        return;
    }
    if (md_fence(p, n, first)) {
        emit(out, 0, n, SYN_STRING);
        state = static_cast<uint8_t>(1);
        return;
    }
    if (first >= 0 && p[first] == L'#') {
        emit(out, first, n - first, SYN_KEYWORD);
        return;
    }
    int i = 0;
    while (i < n) {
        const wchar_t c = p[i];
        if (c == L'`') {
            const int e = find_char(p, n, i + 1, L'`');
            if (e < 0) {
                emit(out, i, n - i, SYN_STRING);
                return;
            }
            emit(out, i, e + 1 - i, SYN_STRING);
            i = e + 1;
            continue;
        }
        if (c == L'*' && i + 1 < n && p[i + 1] == L'*') {
            const int e = find_seq(p, n, i + 2, L"**");
            if (e >= 0) {
                emit(out, i, e + 2 - i, SYN_ATTR);
                i = e + 2;
                continue;
            }
        }
        if (c == L'[') {
            const int e = find_seq(p, n, i + 1, L"](");
            if (e >= 0) {
                const int close = find_char(p, n, e + 2, L')');
                if (close >= 0) {
                    emit(out, i, close + 1 - i, SYN_ATTR);
                    i = close + 1;
                    continue;
                }
            }
        }
        ++i;
    }
}

}  // namespace

void syn_line(SynLang lang, const std::wstring& line, uint8_t& state, std::vector<SynSpan>& out) {
    out.clear();
    const wchar_t* p = line.data();
    const int n = static_cast<int>(line.size());
    switch (lang) {
    case LANG_C:
    case LANG_CS:
    case LANG_JAVA:
    case LANG_GO:
    case LANG_RUST: syn_c(lang, p, n, state, out); break;
    case LANG_YAML: syn_yaml(p, n, state, out); break;
    case LANG_JS: syn_js(p, n, state, out); break;
    case LANG_PY: syn_py(p, n, state, out); break;
    case LANG_SHELL: syn_sh(p, n, state, out); break;
    case LANG_PS: syn_ps(p, n, state, out); break;
    case LANG_BAT: syn_bat(p, n, state, out); break;
    case LANG_INI: syn_ini(p, n, state, out); break;
    case LANG_JSON: syn_json(p, n, state, out); break;
    case LANG_XML: syn_xml(p, n, state, out); break;
    case LANG_CSS: syn_css(p, n, state, out); break;
    case LANG_SQL: syn_sql(p, n, state, out); break;
    case LANG_LUA: syn_lua(p, n, state, out); break;
    case LANG_MD: syn_md(p, n, state, out); break;
    default: state = static_cast<uint8_t>(0); break;
    }
}
