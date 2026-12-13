#pragma once
#include <string>
#include <string_view>
#include <vector>

enum class SyntaxMode {
    PlainText = 0,
    Xml = 1,
    Python = 2,
    Cpp = 3,
    CSharp = 4,
    Java = 5,
    JavaScript = 6,
    Json = 7,
    Lua = 8,
    Batch = 9,
    PowerShell = 10,
    Ini = 11,
    Markdown = 12,
    Css = 13,
    Sql = 14,
    Yaml = 15,
    Shell = 16,
    Go = 17,
    Rust = 18,
    Count = 19
};

enum class SyntaxToken {
    Default = 0,
    Keyword,
    Builtin,
    String,
    Comment,
    Number,
    Decorator,
    XmlTag,
    XmlAttr,
    XmlProc,
    Operator
};

struct SyntaxSpan {
    int start;
    int length;
    SyntaxToken type;
};

SyntaxMode DetectSyntaxFromPath(const std::wstring& path);
const wchar_t* GetSyntaxDisplayName(SyntaxMode mode);
std::vector<SyntaxSpan> TokenizeText(std::wstring_view text, SyntaxMode mode);

// Line-comment prefix for the language (nullptr if none), e.g. L"//" or L"#".
const wchar_t* GetLineCommentPrefix(SyntaxMode mode);
// Block comment delimiters (for languages without line comments, e.g. XML, CSS).
bool GetBlockComment(SyntaxMode mode, const wchar_t** open, const wchar_t** close);
// True for brace-style languages (auto-indent after '{').
bool SyntaxUsesBraces(SyntaxMode mode);
