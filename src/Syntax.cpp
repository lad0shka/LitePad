#include "Syntax.h"
#include <algorithm>
#include <cwctype>
#include <unordered_set>

namespace {

std::wstring ToLower(std::wstring_view s) {
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t c : s) {
        out.push_back(static_cast<wchar_t>(std::towlower(c)));
    }
    return out;
}

bool IsIdentStart(wchar_t c) {
    return std::iswalpha(c) || c == L'_';
}

bool IsIdentChar(wchar_t c) {
    return std::iswalnum(c) || c == L'_';
}

bool IsXmlNameChar(wchar_t c) {
    return std::iswalnum(c) || c == L'_' || c == L'-' || c == L':' || c == L'.';
}

const std::unordered_set<std::wstring_view>& PythonKeywords() {
    static const std::unordered_set<std::wstring_view> kw = {
        L"False", L"None", L"True", L"and", L"as", L"assert", L"async", L"await",
        L"break", L"class", L"continue", L"def", L"del", L"elif", L"else",
        L"except", L"finally", L"for", L"from", L"global", L"if", L"import",
        L"in", L"is", L"lambda", L"nonlocal", L"not", L"or", L"pass", L"raise",
        L"return", L"try", L"while", L"with", L"yield", L"match", L"case"
    };
    return kw;
}

const std::unordered_set<std::wstring_view>& PythonBuiltins() {
    static const std::unordered_set<std::wstring_view> bi = {
        L"abs", L"all", L"any", L"ascii", L"bin", L"bool", L"breakpoint",
        L"bytearray", L"bytes", L"callable", L"chr", L"classmethod", L"compile",
        L"complex", L"delattr", L"dict", L"dir", L"divmod", L"enumerate", L"eval",
        L"exec", L"filter", L"float", L"format", L"frozenset", L"getattr",
        L"globals", L"hasattr", L"hash", L"help", L"hex", L"id", L"input",
        L"int", L"isinstance", L"issubclass", L"iter", L"len", L"list", L"locals",
        L"map", L"max", L"memoryview", L"min", L"next", L"object", L"oct",
        L"open", L"ord", L"pow", L"print", L"property", L"range", L"repr",
        L"reversed", L"round", L"set", L"setattr", L"slice", L"sorted",
        L"staticmethod", L"str", L"sum", L"super", L"tuple", L"type", L"vars",
        L"zip", L"__import__", L"self", L"cls", L"Exception", L"ValueError",
        L"TypeError", L"KeyError", L"IndexError", L"RuntimeError", L"OSError"
    };
    return bi;
}

void TokenizePython(std::wstring_view text, std::vector<SyntaxSpan>& spans) {
    const int n = static_cast<int>(text.size());
    int i = 0;

    while (i < n) {
        wchar_t c = text[i];

        // Comment
        if (c == L'#') {
            int start = i;
            while (i < n && text[i] != L'\r' && text[i] != L'\n') {
                ++i;
            }
            spans.push_back({start, i - start, SyntaxToken::Comment});
            continue;
        }

        // String prefix (f, r, b, u, fr, rf, br, rb) followed by quote
        int strStart = i;
        int quotePos = i;
        if ((c == L'f' || c == L'F' || c == L'r' || c == L'R' ||
             c == L'b' || c == L'B' || c == L'u' || c == L'U')) {
            if (i + 1 < n && (text[i + 1] == L'"' || text[i + 1] == L'\'')) {
                quotePos = i + 1;
            } else if (i + 2 < n &&
                       (text[i + 1] == L'f' || text[i + 1] == L'F' ||
                        text[i + 1] == L'r' || text[i + 1] == L'R' ||
                        text[i + 1] == L'b' || text[i + 1] == L'B') &&
                       (text[i + 2] == L'"' || text[i + 2] == L'\'')) {
                quotePos = i + 2;
            }
        }

        if (quotePos < n && (text[quotePos] == L'"' || text[quotePos] == L'\'')) {
            wchar_t q = text[quotePos];
            bool triple = (quotePos + 2 < n && text[quotePos + 1] == q && text[quotePos + 2] == q);
            i = quotePos + (triple ? 3 : 1);
            while (i < n) {
                if (text[i] == L'\\' && i + 1 < n) {
                    i += 2;
                    continue;
                }
                if (triple) {
                    if (i + 2 < n && text[i] == q && text[i + 1] == q && text[i + 2] == q) {
                        i += 3;
                        break;
                    }
                } else {
                    if (text[i] == q || text[i] == L'\r' || text[i] == L'\n') {
                        if (text[i] == q) ++i;
                        break;
                    }
                }
                ++i;
            }
            spans.push_back({strStart, i - strStart, SyntaxToken::String});
            continue;
        }

        // Decorator
        if (c == L'@') {
            int start = i++;
            while (i < n && (IsIdentChar(text[i]) || text[i] == L'.')) {
                ++i;
            }
            if (i > start + 1) {
                spans.push_back({start, i - start, SyntaxToken::Decorator});
            }
            continue;
        }

        // Number
        if (std::iswdigit(c) || (c == L'.' && i + 1 < n && std::iswdigit(text[i + 1]))) {
            int start = i;
            if (c == L'0' && i + 1 < n && (text[i + 1] == L'x' || text[i + 1] == L'X' ||
                                           text[i + 1] == L'b' || text[i + 1] == L'B' ||
                                           text[i + 1] == L'o' || text[i + 1] == L'O')) {
                i += 2;
                while (i < n && (std::iswxdigit(text[i]) || text[i] == L'_')) ++i;
            } else {
                while (i < n && (std::iswdigit(text[i]) || text[i] == L'_' || text[i] == L'.')) ++i;
                if (i < n && (text[i] == L'e' || text[i] == L'E')) {
                    ++i;
                    if (i < n && (text[i] == L'+' || text[i] == L'-')) ++i;
                    while (i < n && (std::iswdigit(text[i]) || text[i] == L'_')) ++i;
                }
                if (i < n && (text[i] == L'j' || text[i] == L'J')) ++i;
            }
            spans.push_back({start, i - start, SyntaxToken::Number});
            continue;
        }

        // Identifier / Keyword / Builtin
        if (IsIdentStart(c)) {
            int start = i++;
            while (i < n && IsIdentChar(text[i])) ++i;
            std::wstring_view word = text.substr(start, i - start);
            if (PythonKeywords().count(word)) {
                spans.push_back({start, i - start, SyntaxToken::Keyword});
            } else if (PythonBuiltins().count(word)) {
                spans.push_back({start, i - start, SyntaxToken::Builtin});
            }
            continue;
        }

        ++i;
    }
}

void TokenizeXml(std::wstring_view text, std::vector<SyntaxSpan>& spans) {
    const int n = static_cast<int>(text.size());
    int i = 0;

    while (i < n) {
        if (text[i] != L'<') {
            ++i;
            continue;
        }

        // XML comment <!-- ... -->
        if (i + 3 < n && text.substr(i, 4) == L"<!--") {
            int start = i;
            i += 4;
            while (i + 2 < n && !(text[i] == L'-' && text[i + 1] == L'-' && text[i + 2] == L'>')) {
                ++i;
            }
            i = (i + 2 < n) ? i + 3 : n;
            spans.push_back({start, i - start, SyntaxToken::Comment});
            continue;
        }

        // CDATA <![CDATA[ ... ]]>
        if (i + 8 < n && text.substr(i, 9) == L"<![CDATA[") {
            int start = i;
            i += 9;
            while (i + 2 < n && !(text[i] == L']' && text[i + 1] == L']' && text[i + 2] == L'>')) {
                ++i;
            }
            i = (i + 2 < n) ? i + 3 : n;
            spans.push_back({start, i - start, SyntaxToken::XmlProc});
            continue;
        }

        // Processing instruction <? ... ?> or <!DOCTYPE ...>
        if (i + 1 < n && (text[i + 1] == L'?' || text[i + 1] == L'!')) {
            int start = i;
            bool isPi = (text[i + 1] == L'?');
            i += 2;
            while (i < n) {
                if (isPi && i + 1 < n && text[i] == L'?' && text[i + 1] == L'>') {
                    i += 2;
                    break;
                }
                if (!isPi && text[i] == L'>') {
                    ++i;
                    break;
                }
                ++i;
            }
            spans.push_back({start, i - start, SyntaxToken::XmlProc});
            continue;
        }

        // Regular tag <tag ...> or </tag>
        int tagOpenStart = i++;
        if (i < n && text[i] == L'/') ++i;
        int nameStart = i;
        while (i < n && IsXmlNameChar(text[i])) ++i;
        if (i > nameStart) {
            spans.push_back({tagOpenStart, i - tagOpenStart, SyntaxToken::XmlTag});
        } else {
            continue;
        }

        // Inside tag attributes
        while (i < n) {
            while (i < n && std::iswspace(text[i])) ++i;
            if (i >= n) break;

            if (text[i] == L'>') {
                spans.push_back({i, 1, SyntaxToken::XmlTag});
                ++i;
                break;
            }
            if (i + 1 < n && text[i] == L'/' && text[i + 1] == L'>') {
                spans.push_back({i, 2, SyntaxToken::XmlTag});
                i += 2;
                break;
            }

            // Attribute name
            if (IsXmlNameChar(text[i])) {
                int attrStart = i++;
                while (i < n && IsXmlNameChar(text[i])) ++i;
                spans.push_back({attrStart, i - attrStart, SyntaxToken::XmlAttr});
                continue;
            }

            // Attribute value
            if (text[i] == L'"' || text[i] == L'\'') {
                wchar_t q = text[i];
                int valStart = i++;
                while (i < n && text[i] != q && text[i] != L'<') ++i;
                if (i < n && text[i] == q) ++i;
                spans.push_back({valStart, i - valStart, SyntaxToken::String});
                continue;
            }

            ++i;
        }
    }
}

// ---------------------------------------------------------------------------
// Generic, data-driven tokenizer for C-like / scripting languages
// ---------------------------------------------------------------------------

struct LangDef {
    std::vector<std::wstring> lineComments;
    std::wstring blockStart, blockEnd;
    std::wstring longStrStart, longStrEnd;
    std::wstring quotes;
    std::wstring multilineQuotes;
    bool ci = false;
    bool preproc = false;
    bool dollarVars = false;
    bool percentVars = false;
    bool atAnnot = false;
    bool escapes = true;
    bool strictChar = false;
    bool dq = false;      // doubled quote escapes ('' / "")
    bool batch = false;
    bool ps = false;
    bool jsonKeys = false;
    std::unordered_set<std::wstring> kw, bi;
};

void AddWords(std::unordered_set<std::wstring>& s, const wchar_t* words) {
    std::wstring w;
    for (const wchar_t* p = words;; ++p) {
        if (*p == L' ' || *p == 0) {
            if (!w.empty()) s.insert(w);
            w.clear();
            if (*p == 0) break;
        } else {
            w.push_back(*p);
        }
    }
}

bool StartsAt(std::wstring_view text, int i, const std::wstring& s) {
    return !s.empty() && i + static_cast<int>(s.size()) <= static_cast<int>(text.size()) &&
           text.compare(static_cast<size_t>(i), s.size(), s) == 0;
}

const std::vector<LangDef>& Langs() {
    static std::vector<LangDef> defs = [] {
        std::vector<LangDef> d(static_cast<size_t>(SyntaxMode::Count));
        auto at = [&](SyntaxMode m) -> LangDef& { return d[static_cast<size_t>(m)]; };

        {   // C / C++
            LangDef& l = at(SyntaxMode::Cpp);
            l.lineComments = {L"//"}; l.blockStart = L"/*"; l.blockEnd = L"*/";
            l.quotes = L"\"'"; l.preproc = true;
            AddWords(l.kw, L"alignas alignof and and_eq asm auto bitand bitor bool break case catch char char8_t char16_t char32_t class compl concept const consteval constexpr constinit const_cast continue co_await co_return co_yield decltype default delete do double dynamic_cast else enum explicit export extern false final float for friend goto if inline int long mutable namespace new noexcept not not_eq nullptr operator or or_eq override private protected public register reinterpret_cast requires return short signed sizeof static static_assert static_cast struct switch template this thread_local throw true try typedef typeid typename union unsigned using virtual void volatile wchar_t while xor xor_eq");
            AddWords(l.bi, L"std string wstring vector map unordered_map set size_t ptrdiff_t uint8_t uint16_t uint32_t uint64_t int8_t int16_t int32_t int64_t NULL HWND DWORD LPARAM WPARAM HINSTANCE HMODULE BOOL BYTE WORD LPCWSTR LPWSTR LPCSTR LPSTR UINT LRESULT HANDLE FILE printf scanf malloc free memcpy memset strlen");
        }
        {   // C#
            LangDef& l = at(SyntaxMode::CSharp);
            l.lineComments = {L"//"}; l.blockStart = L"/*"; l.blockEnd = L"*/";
            l.quotes = L"\"'"; l.preproc = true;
            AddWords(l.kw, L"abstract as base bool break byte case catch char checked class const continue decimal default delegate do double else enum event explicit extern false finally fixed float for foreach goto if implicit in int interface internal is lock long namespace new null object operator out override params private protected public readonly ref return sbyte sealed short sizeof stackalloc static string struct switch this throw true try typeof uint ulong unchecked unsafe ushort using virtual void volatile while var async await record init get set yield partial where");
            AddWords(l.bi, L"String Console List Dictionary Task Exception Math Array Object DateTime Action Func IEnumerable");
        }
        {   // Java
            LangDef& l = at(SyntaxMode::Java);
            l.lineComments = {L"//"}; l.blockStart = L"/*"; l.blockEnd = L"*/";
            l.quotes = L"\"'"; l.atAnnot = true;
            AddWords(l.kw, L"abstract assert boolean break byte case catch char class const continue default do double else enum extends final finally float for goto if implements import instanceof int interface long native new package private protected public return short static strictfp super switch synchronized this throw throws transient try void volatile while var record true false null");
            AddWords(l.bi, L"String Integer Long Double List Map ArrayList HashMap Set System Object Exception Math Optional");
        }
        {   // JavaScript / TypeScript
            LangDef& l = at(SyntaxMode::JavaScript);
            l.lineComments = {L"//"}; l.blockStart = L"/*"; l.blockEnd = L"*/";
            l.quotes = L"\"'`"; l.multilineQuotes = L"`"; l.atAnnot = true;
            AddWords(l.kw, L"async await break case catch class const continue debugger default delete do else export extends finally for function if import in instanceof let new of return static super switch this throw try typeof var void while with yield true false null undefined interface type enum implements public private protected readonly abstract namespace declare as from get set");
            AddWords(l.bi, L"console document window Math JSON Object Array String Number Boolean Promise Map Set Date RegExp Error require module exports process fetch parseInt parseFloat setTimeout setInterval string number boolean any void never unknown");
        }
        {   // JSON
            LangDef& l = at(SyntaxMode::Json);
            l.quotes = L"\""; l.jsonKeys = true;
            l.lineComments = {L"//"}; l.blockStart = L"/*"; l.blockEnd = L"*/";
            AddWords(l.kw, L"true false null");
        }
        {   // Lua
            LangDef& l = at(SyntaxMode::Lua);
            l.lineComments = {L"--"}; l.blockStart = L"--[["; l.blockEnd = L"]]";
            l.longStrStart = L"[["; l.longStrEnd = L"]]";
            l.quotes = L"\"'";
            AddWords(l.kw, L"and break do else elseif end false for function goto if in local nil not or repeat return then true until while");
            AddWords(l.bi, L"print pairs ipairs require type tostring tonumber table string math os io pcall xpcall error assert setmetatable getmetatable select next unpack rawget rawset self coroutine load dofile");
        }
        {   // Batch
            LangDef& l = at(SyntaxMode::Batch);
            l.lineComments = {L"::"}; l.quotes = L"\""; l.escapes = false;
            l.ci = true; l.batch = true; l.percentVars = true;
            AddWords(l.kw, L"if else exist not defined goto call for in do echo set setlocal endlocal enabledelayedexpansion enableextensions off on exit errorlevel equ neq lss leq gtr geq nul pause shift start cd chdir md mkdir rd rmdir del erase copy xcopy move ren rename type cls title");
            AddWords(l.bi, L"path pushd popd robocopy taskkill tasklist findstr find sort more attrib reg sc net ping ipconfig systeminfo where");
        }
        {   // PowerShell
            LangDef& l = at(SyntaxMode::PowerShell);
            l.lineComments = {L"#"}; l.blockStart = L"<#"; l.blockEnd = L"#>";
            l.quotes = L"\"'"; l.multilineQuotes = L"\"'"; l.escapes = false; l.dq = true;
            l.ci = true; l.dollarVars = true; l.ps = true;
            AddWords(l.kw, L"begin break catch class continue data do dynamicparam else elseif end enum exit filter finally for foreach from function if in param process return switch throw trap try until using var while workflow parallel sequence");
            AddWords(l.bi, L"get set new remove add write read invoke start stop import export select where foreach out test copy move rename clear format join split measure compare sort group enable disable install uninstall restart resume suspend wait find convert update show hide push pop enter register unregister send receive connect disconnect grant revoke lock unlock open close save search debug trace");
        }
        {   // SQL
            LangDef& l = at(SyntaxMode::Sql);
            l.lineComments = {L"--"}; l.blockStart = L"/*"; l.blockEnd = L"*/";
            l.quotes = L"\"'"; l.escapes = false; l.dq = true; l.ci = true;
            AddWords(l.kw, L"select from where insert into values update set delete create alter drop table index view database join inner left right outer full cross on group by order having limit offset union all distinct as and or not in is null like between exists case when then else end primary key foreign references default constraint unique check begin commit rollback transaction declare procedure function trigger top asc desc with if");
            AddWords(l.bi, L"count sum avg min max int integer varchar nvarchar char text date datetime timestamp bit float decimal numeric boolean coalesce isnull cast convert upper lower len substring replace");
        }
        {   // Shell
            LangDef& l = at(SyntaxMode::Shell);
            l.lineComments = {L"#"}; l.quotes = L"\"'`"; l.multilineQuotes = L"\"'`"; l.dollarVars = true;
            AddWords(l.kw, L"if then else elif fi for while until do done case esac in function select time return exit break continue local export readonly declare unset source true false");
            AddWords(l.bi, L"echo cd ls cat grep sed awk cp mv rm mkdir chmod chown sudo apt git curl wget test read printf eval exec set shift trap");
        }
        {   // Go
            LangDef& l = at(SyntaxMode::Go);
            l.lineComments = {L"//"}; l.blockStart = L"/*"; l.blockEnd = L"*/";
            l.quotes = L"\"'`"; l.multilineQuotes = L"`";
            AddWords(l.kw, L"break case chan const continue default defer else fallthrough for func go goto if import interface map package range return select struct switch type var true false nil iota");
            AddWords(l.bi, L"string int int8 int16 int32 int64 uint uint8 uint16 uint32 uint64 float32 float64 bool byte rune error any len cap make new append copy delete panic recover print println fmt");
        }
        {   // Rust
            LangDef& l = at(SyntaxMode::Rust);
            l.lineComments = {L"//"}; l.blockStart = L"/*"; l.blockEnd = L"*/";
            l.quotes = L"\"'"; l.strictChar = true; l.multilineQuotes = L"\"";
            AddWords(l.kw, L"as async await break const continue crate dyn else enum extern false fn for if impl in let loop match mod move mut pub ref return self Self static struct super trait true type unsafe use where while");
            AddWords(l.bi, L"i8 i16 i32 i64 i128 isize u8 u16 u32 u64 u128 usize f32 f64 bool char str String Vec Option Some None Result Ok Err Box println print format vec");
        }
        return d;
    }();
    return defs;
}

void TokenizeGeneric(std::wstring_view text, const LangDef& L, std::vector<SyntaxSpan>& spans) {
    const int n = static_cast<int>(text.size());
    int i = 0;
    bool lineStart = true;

    auto toEol = [&](int from) {
        int j = from;
        while (j < n && text[j] != L'\r' && text[j] != L'\n') ++j;
        return j;
    };
    auto inSet = [&](const std::unordered_set<std::wstring>& s, std::wstring_view w) {
        std::wstring key = L.ci ? ToLower(w) : std::wstring(w);
        return s.count(key) != 0;
    };

    while (i < n) {
        wchar_t c = text[i];
        if (c == L'\r' || c == L'\n') { ++i; lineStart = true; continue; }
        if (c == L' ' || c == L'\t') { ++i; continue; }
        bool atLineStart = lineStart;
        lineStart = false;

        // Block comment
        if (StartsAt(text, i, L.blockStart)) {
            int start = i;
            i += static_cast<int>(L.blockStart.size());
            while (i < n && !StartsAt(text, i, L.blockEnd)) ++i;
            i = (i < n) ? i + static_cast<int>(L.blockEnd.size()) : n;
            spans.push_back({start, i - start, SyntaxToken::Comment});
            continue;
        }
        // Line comment
        bool matched = false;
        for (const auto& lc : L.lineComments) {
            if (StartsAt(text, i, lc)) {
                int e = toEol(i);
                spans.push_back({i, e - i, SyntaxToken::Comment});
                i = e;
                matched = true;
                break;
            }
        }
        if (matched) continue;

        // Batch: REM comments and :labels
        if (L.batch && atLineStart) {
            if ((c == L'r' || c == L'R') && i + 3 <= n && ToLower(text.substr(i, 3)) == L"rem" &&
                (i + 3 == n || !IsIdentChar(text[i + 3]))) {
                int e = toEol(i);
                spans.push_back({i, e - i, SyntaxToken::Comment});
                i = e;
                continue;
            }
            if (c == L':' && i + 1 < n && IsIdentChar(text[i + 1])) {
                int e = i + 1;
                while (e < n && !std::iswspace(text[e])) ++e;
                spans.push_back({i, e - i, SyntaxToken::Decorator});
                i = e;
                continue;
            }
        }
        // Preprocessor
        if (L.preproc && c == L'#' && atLineStart) {
            int e = toEol(i);
            spans.push_back({i, e - i, SyntaxToken::Decorator});
            i = e;
            continue;
        }
        // Long strings (Lua)
        if (StartsAt(text, i, L.longStrStart)) {
            int start = i;
            i += static_cast<int>(L.longStrStart.size());
            while (i < n && !StartsAt(text, i, L.longStrEnd)) ++i;
            i = (i < n) ? i + static_cast<int>(L.longStrEnd.size()) : n;
            spans.push_back({start, i - start, SyntaxToken::String});
            continue;
        }
        // Strings
        if (L.quotes.find(c) != std::wstring::npos) {
            wchar_t q = c;
            int start = i++;
            if (L.strictChar && q == L'\'') {
                bool isChar = (i < n && text[i] == L'\\') || (i + 1 < n && text[i + 1] == L'\'');
                if (!isChar) continue;
            }
            bool multi = L.multilineQuotes.find(q) != std::wstring::npos;
            while (i < n) {
                wchar_t ch = text[i];
                if (L.escapes && ch == L'\\' && i + 1 < n) { i += 2; continue; }
                if (L.ps && ch == L'`' && i + 1 < n) { i += 2; continue; }
                if (ch == q) {
                    if (L.dq && i + 1 < n && text[i + 1] == q) { i += 2; continue; }
                    ++i;
                    break;
                }
                if (!multi && (ch == L'\r' || ch == L'\n')) break;
                ++i;
            }
            SyntaxToken type = SyntaxToken::String;
            if (L.jsonKeys) {
                int j = i;
                while (j < n && std::iswspace(text[j])) ++j;
                if (j < n && text[j] == L':') type = SyntaxToken::XmlAttr;
            }
            spans.push_back({start, i - start, type});
            continue;
        }
        // $variables
        if (L.dollarVars && c == L'$') {
            int start = i++;
            if (i < n && text[i] == L'{') {
                while (i < n && text[i] != L'}' && text[i] != L'\r' && text[i] != L'\n') ++i;
                if (i < n && text[i] == L'}') ++i;
            } else {
                while (i < n && (IsIdentChar(text[i]) || text[i] == L':' || text[i] == L'?' || text[i] == L'@' || text[i] == L'*')) {
                    if (text[i] == L':' && !(i + 1 < n && IsIdentChar(text[i + 1]))) break;
                    ++i;
                    if (text[i - 1] == L'?' || text[i - 1] == L'@' || text[i - 1] == L'*') break;
                }
            }
            if (i - start > 1) spans.push_back({start, i - start, SyntaxToken::Builtin});
            continue;
        }
        // %variables% (batch)
        if (L.percentVars && c == L'%') {
            int start = i++;
            if (i < n && text[i] == L'%') {
                ++i;
                if (i < n && std::iswalnum(text[i])) ++i;
            } else if (i < n && (std::iswdigit(text[i]) || text[i] == L'*')) {
                ++i;
            } else {
                int j = i;
                while (j < n && j - i < 64 && text[j] != L'%' && text[j] != L'\r' && text[j] != L'\n') ++j;
                if (j < n && text[j] == L'%') i = j + 1;
            }
            if (i - start > 1) spans.push_back({start, i - start, SyntaxToken::Builtin});
            continue;
        }
        // @annotations
        if (L.atAnnot && c == L'@' && i + 1 < n && IsIdentStart(text[i + 1])) {
            int start = i++;
            while (i < n && (IsIdentChar(text[i]) || text[i] == L'.')) ++i;
            spans.push_back({start, i - start, SyntaxToken::Decorator});
            continue;
        }
        // PowerShell operators like -eq, -and
        if (L.ps && c == L'-' && i + 1 < n && std::iswalpha(text[i + 1]) &&
            (i == 0 || std::iswspace(text[i - 1]))) {
            int start = i++;
            while (i < n && std::iswalpha(text[i])) ++i;
            spans.push_back({start, i - start, SyntaxToken::Keyword});
            continue;
        }
        // Numbers
        if (std::iswdigit(c) || (c == L'.' && i + 1 < n && std::iswdigit(text[i + 1]))) {
            int start = i++;
            bool hex = (c == L'0' && i < n && (text[i] == L'x' || text[i] == L'X'));
            while (i < n) {
                wchar_t ch = text[i];
                if (std::iswalnum(ch) || ch == L'_' || ch == L'.') {
                    ++i;
                } else if (!hex && (ch == L'+' || ch == L'-') && (text[i - 1] == L'e' || text[i - 1] == L'E')) {
                    ++i;
                } else {
                    break;
                }
            }
            spans.push_back({start, i - start, SyntaxToken::Number});
            continue;
        }
        // Identifiers
        if (IsIdentStart(c) || c == L'$') {
            int start = i++;
            while (i < n && (IsIdentChar(text[i]) || text[i] == L'$')) ++i;
            std::wstring_view word = text.substr(static_cast<size_t>(start), static_cast<size_t>(i - start));
            // PowerShell cmdlets: Verb-Noun
            if (L.ps && i + 1 < n && text[i] == L'-' && std::iswalpha(text[i + 1]) && inSet(L.bi, word)) {
                ++i;
                while (i < n && IsIdentChar(text[i])) ++i;
                spans.push_back({start, i - start, SyntaxToken::Builtin});
                continue;
            }
            if (inSet(L.kw, word)) {
                spans.push_back({start, i - start, SyntaxToken::Keyword});
            } else if (!L.ps && inSet(L.bi, word)) {
                spans.push_back({start, i - start, SyntaxToken::Builtin});
            }
            continue;
        }
        ++i;
    }
}

void TokenizeIni(std::wstring_view text, std::vector<SyntaxSpan>& spans) {
    const int n = static_cast<int>(text.size());
    int pos = 0;
    while (pos < n) {
        int s = pos;
        int e = s;
        while (e < n && text[e] != L'\r' && text[e] != L'\n') ++e;
        pos = e;
        while (pos < n && (text[pos] == L'\r' || text[pos] == L'\n')) ++pos;

        int p = s;
        while (p < e && (text[p] == L' ' || text[p] == L'\t')) ++p;
        if (p >= e) continue;

        if (text[p] == L';' || text[p] == L'#') {
            spans.push_back({p, e - p, SyntaxToken::Comment});
        } else if (text[p] == L'[') {
            int close = p;
            while (close < e && text[close] != L']') ++close;
            int end = (close < e) ? close + 1 : e;
            spans.push_back({p, end - p, SyntaxToken::XmlTag});
        } else {
            int eq = p;
            bool inQ = false;
            while (eq < e && (inQ || text[eq] != L'=')) {
                if (text[eq] == L'"') inQ = !inQ;
                ++eq;
            }
            int vstart = p;
            if (eq < e) {
                int kend = eq;
                while (kend > p && (text[kend - 1] == L' ' || text[kend - 1] == L'\t')) --kend;
                if (kend > p) spans.push_back({p, kend - p, SyntaxToken::XmlAttr});
                vstart = eq + 1;
            }
            int i = vstart;
            while (i < e) {
                wchar_t c = text[i];
                if (c == L'"') {
                    int st = i++;
                    while (i < e && text[i] != L'"') ++i;
                    if (i < e) ++i;
                    spans.push_back({st, i - st, SyntaxToken::String});
                } else if (std::iswdigit(c)) {
                    int st = i;
                    while (i < e && (std::iswalnum(text[i]) || text[i] == L'.')) ++i;
                    spans.push_back({st, i - st, SyntaxToken::Number});
                } else if (std::iswalpha(c)) {
                    int st = i;
                    while (i < e && (std::iswalnum(text[i]) || text[i] == L'_')) ++i;
                    std::wstring w = ToLower(text.substr(static_cast<size_t>(st), static_cast<size_t>(i - st)));
                    if (eq < e && (w == L"true" || w == L"false" || w == L"yes" || w == L"no" || w == L"on" || w == L"off")) {
                        spans.push_back({st, i - st, SyntaxToken::Keyword});
                    }
                } else {
                    ++i;
                }
            }
        }
    }
}

void TokenizeMarkdown(std::wstring_view text, std::vector<SyntaxSpan>& spans) {
    const int n = static_cast<int>(text.size());
    int pos = 0;
    bool inFence = false;
    while (pos < n) {
        int s = pos;
        int e = s;
        while (e < n && text[e] != L'\r' && text[e] != L'\n') ++e;
        pos = e;
        while (pos < n && (text[pos] == L'\r' || text[pos] == L'\n')) ++pos;

        int p = s;
        while (p < e && (text[p] == L' ' || text[p] == L'\t')) ++p;
        if (p >= e) continue;

        bool fence = (p + 2 < e) && ((text[p] == L'`' && text[p + 1] == L'`' && text[p + 2] == L'`') ||
                                     (text[p] == L'~' && text[p + 1] == L'~' && text[p + 2] == L'~'));
        if (fence) {
            inFence = !inFence;
            spans.push_back({s, e - s, SyntaxToken::String});
            continue;
        }
        if (inFence) {
            spans.push_back({s, e - s, SyntaxToken::String});
            continue;
        }
        if (text[p] == L'#') {
            int h = p;
            while (h < e && text[h] == L'#') ++h;
            if (h - p <= 6 && (h == e || text[h] == L' ')) {
                spans.push_back({p, e - p, SyntaxToken::Keyword});
                continue;
            }
        }
        if (text[p] == L'>') {
            spans.push_back({p, e - p, SyntaxToken::Comment});
            continue;
        }
        if (e - p >= 3 && (text[p] == L'-' || text[p] == L'*' || text[p] == L'_')) {
            bool hr = true;
            for (int k = p; k < e; ++k) {
                if (text[k] != text[p] && text[k] != L' ') { hr = false; break; }
            }
            if (hr) {
                spans.push_back({p, e - p, SyntaxToken::XmlProc});
                continue;
            }
        }
        int i = p;
        // List markers
        if ((text[i] == L'-' || text[i] == L'*' || text[i] == L'+') && i + 1 < e && text[i + 1] == L' ') {
            spans.push_back({i, 1, SyntaxToken::Decorator});
            i += 2;
        } else if (std::iswdigit(text[i])) {
            int d = i;
            while (d < e && std::iswdigit(text[d])) ++d;
            if (d + 1 < e && (text[d] == L'.' || text[d] == L')') && text[d + 1] == L' ') {
                spans.push_back({i, d + 1 - i, SyntaxToken::Decorator});
                i = d + 2;
            }
        }
        // Inline elements
        while (i < e) {
            wchar_t c = text[i];
            if (c == L'`') {
                int st = i++;
                while (i < e && text[i] != L'`') ++i;
                if (i < e) ++i;
                spans.push_back({st, i - st, SyntaxToken::String});
            } else if (c == L'*' && i + 1 < e && text[i + 1] == L'*') {
                int st = i;
                int j = i + 2;
                while (j + 1 < e && !(text[j] == L'*' && text[j + 1] == L'*')) ++j;
                if (j + 1 < e) {
                    i = j + 2;
                    spans.push_back({st, i - st, SyntaxToken::Builtin});
                } else {
                    i += 2;
                }
            } else if (c == L'[') {
                int st = i;
                int j = i + 1;
                while (j < e && text[j] != L']') ++j;
                if (j + 1 < e && text[j] == L']' && text[j + 1] == L'(') {
                    int k = j + 2;
                    while (k < e && text[k] != L')') ++k;
                    spans.push_back({st, j + 1 - st, SyntaxToken::XmlAttr});
                    int urlEnd = (k < e) ? k + 1 : e;
                    spans.push_back({j + 1, urlEnd - (j + 1), SyntaxToken::XmlTag});
                    i = urlEnd;
                } else {
                    ++i;
                }
            } else {
                ++i;
            }
        }
    }
}

void TokenizeYaml(std::wstring_view text, std::vector<SyntaxSpan>& spans) {
    const int n = static_cast<int>(text.size());
    int pos = 0;
    while (pos < n) {
        int s = pos;
        int e = s;
        while (e < n && text[e] != L'\r' && text[e] != L'\n') ++e;
        pos = e;
        while (pos < n && (text[pos] == L'\r' || text[pos] == L'\n')) ++pos;

        int p = s;
        while (p < e && (text[p] == L' ' || text[p] == L'\t')) ++p;
        if (p >= e) continue;
        if (text[p] == L'#') {
            spans.push_back({p, e - p, SyntaxToken::Comment});
            continue;
        }
        if (e - p >= 3 && (text.substr(static_cast<size_t>(p), 3) == L"---" || text.substr(static_cast<size_t>(p), 3) == L"...") &&
            p == s) {
            spans.push_back({p, 3, SyntaxToken::XmlProc});
            continue;
        }
        int i = p;
        while (i + 1 < e && text[i] == L'-' && text[i + 1] == L' ') {
            spans.push_back({i, 1, SyntaxToken::Decorator});
            i += 2;
            while (i < e && text[i] == L' ') ++i;
        }
        // Key
        {
            int k = i;
            if (k < e && (text[k] == L'"' || text[k] == L'\'')) {
                wchar_t q = text[k++];
                while (k < e && text[k] != q) ++k;
                if (k < e) ++k;
            } else {
                while (k < e && text[k] != L':' && text[k] != L'#') ++k;
            }
            if (k < e && text[k] == L':' && (k + 1 == e || text[k + 1] == L' ')) {
                int kend = k;
                while (kend > i && text[kend - 1] == L' ') --kend;
                if (kend > i) spans.push_back({i, kend - i, SyntaxToken::XmlAttr});
                i = k + 1;
            }
        }
        // Value
        while (i < e) {
            wchar_t c = text[i];
            if (c == L' ' || c == L'\t') { ++i; continue; }
            if (c == L'#' && (i == s || text[i - 1] == L' ' || text[i - 1] == L'\t')) {
                spans.push_back({i, e - i, SyntaxToken::Comment});
                break;
            }
            if (c == L'"' || c == L'\'') {
                wchar_t q = c;
                int st = i++;
                while (i < e && text[i] != q) {
                    if (q == L'"' && text[i] == L'\\' && i + 1 < e) ++i;
                    ++i;
                }
                if (i < e) ++i;
                spans.push_back({st, i - st, SyntaxToken::String});
            } else if (std::iswdigit(c)) {
                int st = i;
                while (i < e && (std::iswalnum(text[i]) || text[i] == L'.' || text[i] == L'_')) ++i;
                spans.push_back({st, i - st, SyntaxToken::Number});
            } else if (c == L'&' || c == L'*' || c == L'!') {
                int st = i++;
                while (i < e && !std::iswspace(text[i])) ++i;
                spans.push_back({st, i - st, SyntaxToken::Decorator});
            } else if (std::iswalpha(c)) {
                int st = i;
                while (i < e && (std::iswalnum(text[i]) || text[i] == L'_')) ++i;
                std::wstring w = ToLower(text.substr(static_cast<size_t>(st), static_cast<size_t>(i - st)));
                if (w == L"true" || w == L"false" || w == L"null" || w == L"yes" || w == L"no" || w == L"on" || w == L"off") {
                    spans.push_back({st, i - st, SyntaxToken::Keyword});
                }
            } else {
                ++i;
            }
        }
    }
}

void TokenizeCss(std::wstring_view text, std::vector<SyntaxSpan>& spans) {
    const int n = static_cast<int>(text.size());
    int i = 0;
    int depth = 0;
    while (i < n) {
        wchar_t c = text[i];
        if (c == L'/' && i + 1 < n && text[i + 1] == L'*') {
            int st = i;
            i += 2;
            while (i + 1 < n && !(text[i] == L'*' && text[i + 1] == L'/')) ++i;
            i = (i + 1 < n) ? i + 2 : n;
            spans.push_back({st, i - st, SyntaxToken::Comment});
        } else if (c == L'"' || c == L'\'') {
            int st = i++;
            while (i < n && text[i] != c && text[i] != L'\r' && text[i] != L'\n') {
                if (text[i] == L'\\' && i + 1 < n) ++i;
                ++i;
            }
            if (i < n && text[i] == c) ++i;
            spans.push_back({st, i - st, SyntaxToken::String});
        } else if (c == L'{') {
            ++depth;
            ++i;
        } else if (c == L'}') {
            depth = std::max(0, depth - 1);
            ++i;
        } else if (c == L'@' && i + 1 < n && std::iswalpha(text[i + 1])) {
            int st = i++;
            while (i < n && (std::iswalnum(text[i]) || text[i] == L'-')) ++i;
            spans.push_back({st, i - st, SyntaxToken::Keyword});
        } else if (c == L'#' && depth > 0) {
            int st = i++;
            while (i < n && std::iswxdigit(text[i])) ++i;
            if (i - st > 1) spans.push_back({st, i - st, SyntaxToken::Number});
        } else if ((c == L'.' || c == L'#') && depth == 0 && i + 1 < n && (IsIdentStart(text[i + 1]) || text[i + 1] == L'-')) {
            int st = i++;
            while (i < n && (IsIdentChar(text[i]) || text[i] == L'-')) ++i;
            spans.push_back({st, i - st, SyntaxToken::XmlTag});
        } else if (std::iswdigit(c) || (c == L'.' && i + 1 < n && std::iswdigit(text[i + 1])) ||
                   (c == L'-' && i + 1 < n && std::iswdigit(text[i + 1]) && depth > 0)) {
            int st = i++;
            while (i < n && (std::iswalnum(text[i]) || text[i] == L'.' || text[i] == L'%')) ++i;
            spans.push_back({st, i - st, SyntaxToken::Number});
        } else if (IsIdentStart(c) || (c == L'-' && i + 1 < n && IsIdentStart(text[i + 1]))) {
            int st = i++;
            while (i < n && (IsIdentChar(text[i]) || text[i] == L'-')) ++i;
            int j = i;
            while (j < n && (text[j] == L' ' || text[j] == L'\t')) ++j;
            if (depth > 0 && j < n && text[j] == L':') {
                spans.push_back({st, i - st, SyntaxToken::XmlAttr});
            } else if (depth == 0) {
                bool pseudo = (st > 0 && text[st - 1] == L':');
                spans.push_back({st, i - st, pseudo ? SyntaxToken::Builtin : SyntaxToken::XmlTag});
            }
        } else {
            ++i;
        }
    }
}

} // namespace

const wchar_t* GetLineCommentPrefix(SyntaxMode mode) {
    switch (mode) {
        case SyntaxMode::Python:
        case SyntaxMode::PowerShell:
        case SyntaxMode::Yaml:
        case SyntaxMode::Shell:      return L"#";
        case SyntaxMode::Cpp:
        case SyntaxMode::CSharp:
        case SyntaxMode::Java:
        case SyntaxMode::JavaScript:
        case SyntaxMode::Json:
        case SyntaxMode::Go:
        case SyntaxMode::Rust:       return L"//";
        case SyntaxMode::Lua:
        case SyntaxMode::Sql:        return L"--";
        case SyntaxMode::Batch:      return L"REM ";
        case SyntaxMode::Ini:        return L";";
        default:                     return nullptr;
    }
}

bool GetBlockComment(SyntaxMode mode, const wchar_t** open, const wchar_t** close) {
    if (mode == SyntaxMode::Xml || mode == SyntaxMode::Markdown) {
        *open = L"<!--"; *close = L"-->";
        return true;
    }
    if (mode == SyntaxMode::Css) {
        *open = L"/*"; *close = L"*/";
        return true;
    }
    return false;
}

bool SyntaxUsesBraces(SyntaxMode mode) {
    switch (mode) {
        case SyntaxMode::Cpp:
        case SyntaxMode::CSharp:
        case SyntaxMode::Java:
        case SyntaxMode::JavaScript:
        case SyntaxMode::Json:
        case SyntaxMode::PowerShell:
        case SyntaxMode::Css:
        case SyntaxMode::Go:
        case SyntaxMode::Rust:       return true;
        default:                     return false;
    }
}

namespace {
SyntaxMode LookupExtendedExt(const std::wstring& ext) {
    struct E { const wchar_t* ext; SyntaxMode mode; };
    static const E table[] = {
        {L".c", SyntaxMode::Cpp}, {L".cc", SyntaxMode::Cpp}, {L".cpp", SyntaxMode::Cpp}, {L".cxx", SyntaxMode::Cpp},
        {L".h", SyntaxMode::Cpp}, {L".hh", SyntaxMode::Cpp}, {L".hpp", SyntaxMode::Cpp}, {L".hxx", SyntaxMode::Cpp},
        {L".inl", SyntaxMode::Cpp}, {L".rc", SyntaxMode::Cpp}, {L".ino", SyntaxMode::Cpp},
        {L".cs", SyntaxMode::CSharp}, {L".java", SyntaxMode::Java},
        {L".js", SyntaxMode::JavaScript}, {L".jsx", SyntaxMode::JavaScript}, {L".mjs", SyntaxMode::JavaScript},
        {L".cjs", SyntaxMode::JavaScript}, {L".ts", SyntaxMode::JavaScript}, {L".tsx", SyntaxMode::JavaScript},
        {L".json", SyntaxMode::Json}, {L".jsonc", SyntaxMode::Json}, {L".webmanifest", SyntaxMode::Json},
        {L".lua", SyntaxMode::Lua},
        {L".bat", SyntaxMode::Batch}, {L".cmd", SyntaxMode::Batch},
        {L".ps1", SyntaxMode::PowerShell}, {L".psm1", SyntaxMode::PowerShell}, {L".psd1", SyntaxMode::PowerShell},
        {L".ini", SyntaxMode::Ini}, {L".inf", SyntaxMode::Ini}, {L".cfg", SyntaxMode::Ini}, {L".conf", SyntaxMode::Ini},
        {L".reg", SyntaxMode::Ini}, {L".toml", SyntaxMode::Ini}, {L".properties", SyntaxMode::Ini},
        {L".editorconfig", SyntaxMode::Ini},
        {L".md", SyntaxMode::Markdown}, {L".markdown", SyntaxMode::Markdown},
        {L".css", SyntaxMode::Css}, {L".scss", SyntaxMode::Css}, {L".less", SyntaxMode::Css},
        {L".sql", SyntaxMode::Sql},
        {L".yml", SyntaxMode::Yaml}, {L".yaml", SyntaxMode::Yaml},
        {L".sh", SyntaxMode::Shell}, {L".bash", SyntaxMode::Shell}, {L".zsh", SyntaxMode::Shell},
        {L".go", SyntaxMode::Go}, {L".rs", SyntaxMode::Rust},
    };
    for (const auto& e : table) {
        if (ext == e.ext) return e.mode;
    }
    return SyntaxMode::PlainText;
}
} // namespace

SyntaxMode DetectSyntaxFromPath(const std::wstring& path) {
    size_t dot = path.find_last_of(L'.');
    if (dot == std::wstring::npos) return SyntaxMode::PlainText;
    std::wstring ext = ToLower(std::wstring_view(path).substr(dot));

    if (ext == L".py" || ext == L".pyw" || ext == L".pyi") {
        return SyntaxMode::Python;
    }
    if (ext == L".xml" || ext == L".xsd" || ext == L".xsl" || ext == L".xslt" ||
        ext == L".svg" || ext == L".html" || ext == L".htm" || ext == L".xhtml" ||
        ext == L".config" || ext == L".manifest" || ext == L".csproj" ||
        ext == L".vcxproj" || ext == L".props" || ext == L".targets" ||
        ext == L".resx" || ext == L".xaml" || ext == L".plist") {
        return SyntaxMode::Xml;
    }
    return LookupExtendedExt(ext);
}

const wchar_t* GetSyntaxDisplayName(SyntaxMode mode) {
    switch (mode) {
        case SyntaxMode::Xml: return L"XML";
        case SyntaxMode::Python: return L"Python";
        case SyntaxMode::Cpp: return L"C / C++";
        case SyntaxMode::CSharp: return L"C#";
        case SyntaxMode::Java: return L"Java";
        case SyntaxMode::JavaScript: return L"JavaScript / TypeScript";
        case SyntaxMode::Json: return L"JSON";
        case SyntaxMode::Lua: return L"Lua";
        case SyntaxMode::Batch: return L"Batch";
        case SyntaxMode::PowerShell: return L"PowerShell";
        case SyntaxMode::Ini: return L"INI / Config";
        case SyntaxMode::Markdown: return L"Markdown";
        case SyntaxMode::Css: return L"CSS";
        case SyntaxMode::Sql: return L"SQL";
        case SyntaxMode::Yaml: return L"YAML";
        case SyntaxMode::Shell: return L"Shell";
        case SyntaxMode::Go: return L"Go";
        case SyntaxMode::Rust: return L"Rust";
        default: return L"Text";
    }
}

std::vector<SyntaxSpan> TokenizeText(std::wstring_view text, SyntaxMode mode) {
    std::vector<SyntaxSpan> spans;
    if (mode == SyntaxMode::Python) {
        TokenizePython(text, spans);
    } else if (mode == SyntaxMode::Xml) {
        TokenizeXml(text, spans);
    } else if (mode == SyntaxMode::Ini) {
        TokenizeIni(text, spans);
    } else if (mode == SyntaxMode::Markdown) {
        TokenizeMarkdown(text, spans);
    } else if (mode == SyntaxMode::Yaml) {
        TokenizeYaml(text, spans);
    } else if (mode == SyntaxMode::Css) {
        TokenizeCss(text, spans);
    } else if (mode != SyntaxMode::PlainText && static_cast<size_t>(mode) < Langs().size()) {
        TokenizeGeneric(text, Langs()[static_cast<size_t>(mode)], spans);
    }
    return spans;
}
