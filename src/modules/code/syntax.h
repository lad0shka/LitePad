// syntax.h - language detection and per-line tokenizer for the preview pane's text editor.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct TextComment;

enum SynTok : uint8_t {
    SYN_TEXT = 0,
    SYN_KEYWORD,
    SYN_TYPE,
    SYN_STRING,
    SYN_NUMBER,
    SYN_COMMENT,
    SYN_PREPROC,
    SYN_TAG,
    SYN_ATTR,
    SYN_PUNCT,
    SYN_COUNT
};

struct SynSpan {
    int start;   // first character of the span (not a tab-expanded column)
    int len;     // characters
    SynTok tok;
};

enum SynLang : uint8_t {
    LANG_NONE = 0,
    LANG_C,
    LANG_PY,
    LANG_JS,
    LANG_SHELL,
    LANG_PS,
    LANG_BAT,
    LANG_INI,
    LANG_JSON,
    LANG_XML,
    LANG_CSS,
    LANG_SQL,
    LANG_LUA,
    LANG_MD,
    LANG_CS,
    LANG_JAVA,
    LANG_GO,
    LANG_RUST,
    LANG_YAML,
    LANG_COUNT
};

// Language by file extension (case-insensitive).
SynLang syn_lang_for_path(const std::wstring& path);
// Language of a fenced code block by the text after ```: a name ("python", "C#") or an extension ("py"), in any case.
// Only the first word counts: "js title=...", "rust,ignore", "{.python .numberLines}".
SynLang syn_lang_for_name(const std::wstring& info);

// How lines of this file are commented out, and what its language is called ("C++").
TextComment syn_comment_for_path(const std::wstring& path);
const wchar_t* syn_name_for_path(const std::wstring& path);

// Tokenizes one line. `state` is the multi-line state at the start of the line (0 = normal) and is updated
// to the state at its end (block comments /* */, <!-- -->, Python triple-quoted strings, Lua --[[ ]], ...).
// Spans cover only non-SYN_TEXT ranges, sorted and non-overlapping.
void syn_line(SynLang lang, const std::wstring& line, uint8_t& state, std::vector<SynSpan>& out);
