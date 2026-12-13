#pragma once
#include <string>

enum class TextEncoding {
    Utf8 = 0,
    Utf8Bom,
    Utf16Le,
    Utf16Be,
    Ansi1251
};

enum class LineEnding {
    CRLF = 0,
    LF
};

struct LoadedFile {
    bool ok = false;
    std::wstring text;
    TextEncoding encoding = TextEncoding::Utf8;
    LineEnding lineEnding = LineEnding::CRLF;
};

const wchar_t* GetEncodingDisplayName(TextEncoding enc);
const wchar_t* GetLineEndingDisplayName(LineEnding le);
LoadedFile LoadTextFile(const std::wstring& path);
bool SaveTextFile(const std::wstring& path, const std::wstring& text, TextEncoding enc, LineEnding le);
