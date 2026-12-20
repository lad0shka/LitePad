#include "FileIO.h"
#include <windows.h>
#include <vector>

namespace {

bool IsValidUtf8(const char* data, size_t len) {
    size_t i = 0;
    while (i < len) {
        unsigned char c = static_cast<unsigned char>(data[i]);
        if (c <= 0x7F) {
            ++i;
            continue;
        }
        size_t extra = 0;
        if ((c & 0xE0) == 0xC0) {
            if (c < 0xC2) return false;
            extra = 1;
        } else if ((c & 0xF0) == 0xE0) {
            extra = 2;
        } else if ((c & 0xF8) == 0xF0) {
            if (c > 0xF4) return false;
            extra = 3;
        } else {
            return false;
        }
        if (i + extra >= len) return false;
        for (size_t j = 1; j <= extra; ++j) {
            if ((static_cast<unsigned char>(data[i + j]) & 0xC0) != 0x80) return false;
        }
        i += extra + 1;
    }
    return true;
}

std::wstring MultiByteToWide(UINT codePage, const char* data, int len) {
    if (len <= 0) return {};
    int wlen = MultiByteToWideChar(codePage, 0, data, len, nullptr, 0);
    if (wlen <= 0) return {};
    std::wstring out(wlen, L'\0');
    MultiByteToWideChar(codePage, 0, data, len, &out[0], wlen);
    return out;
}

std::string WideToMultiByte(UINT codePage, const std::wstring& text) {
    if (text.empty()) return {};
    int len = WideCharToMultiByte(codePage, 0, text.data(), static_cast<int>(text.size()),
                                  nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(len, '\0');
    WideCharToMultiByte(codePage, 0, text.data(), static_cast<int>(text.size()),
                        &out[0], len, nullptr, nullptr);
    return out;
}

LineEnding DetectLineEnding(const std::wstring& s) {
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == L'\r') {
            if (i + 1 < s.size() && s[i + 1] == L'\n') return LineEnding::CRLF;
        } else if (s[i] == L'\n') {
            return LineEnding::LF;
        }
    }
    return LineEnding::CRLF;
}

std::wstring NormalizeToCrlf(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size() + s.size() / 16);
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == L'\r') {
            out.push_back(L'\r');
            out.push_back(L'\n');
            if (i + 1 < s.size() && s[i + 1] == L'\n') ++i;
        } else if (s[i] == L'\n') {
            out.push_back(L'\r');
            out.push_back(L'\n');
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

std::wstring ConvertLineEndings(const std::wstring& s, LineEnding le) {
    std::wstring out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == L'\r') {
            if (le == LineEnding::CRLF) out.push_back(L'\r');
            out.push_back(L'\n');
            if (i + 1 < s.size() && s[i + 1] == L'\n') ++i;
        } else if (s[i] == L'\n') {
            if (le == LineEnding::CRLF) out.push_back(L'\r');
            out.push_back(L'\n');
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

} // namespace

const wchar_t* GetEncodingDisplayName(TextEncoding enc) {
    switch (enc) {
        case TextEncoding::Utf8:     return L"UTF-8";
        case TextEncoding::Utf8Bom:  return L"UTF-8 BOM";
        case TextEncoding::Utf16Le:  return L"UTF-16 LE";
        case TextEncoding::Utf16Be:  return L"UTF-16 BE";
        case TextEncoding::Ansi1251: return L"ANSI (1251)";
        default:                     return L"UTF-8";
    }
}

const wchar_t* GetLineEndingDisplayName(LineEnding le) {
    return le == LineEnding::LF ? L"LF" : L"CRLF";
}

LoadedFile LoadTextFile(const std::wstring& path) {
    LoadedFile res;
    HANDLE hFile = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return res;

    LARGE_INTEGER fileSize{};
    if (!GetFileSizeEx(hFile, &fileSize) || fileSize.QuadPart > 512LL * 1024 * 1024) {
        CloseHandle(hFile);
        return res;
    }

    size_t sz = static_cast<size_t>(fileSize.QuadPart);
    const unsigned char* data = nullptr;
    HANDLE hMap = nullptr;
    void* view = nullptr;
    if (sz > 0) {
        hMap = CreateFileMappingW(hFile, nullptr, PAGE_READONLY, 0, 0, nullptr);
        if (!hMap) {
            CloseHandle(hFile);
            return res;
        }
        view = MapViewOfFile(hMap, FILE_MAP_READ, 0, 0, 0);
        if (!view) {
            CloseHandle(hMap);
            CloseHandle(hFile);
            return res;
        }
        data = static_cast<const unsigned char*>(view);
    }

    std::wstring raw;
    if (sz >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF) {
        res.encoding = TextEncoding::Utf8Bom;
        raw = MultiByteToWide(CP_UTF8, reinterpret_cast<const char*>(data + 3),
                              static_cast<int>(sz - 3));
    } else if (sz >= 2 && data[0] == 0xFF && data[1] == 0xFE) {
        res.encoding = TextEncoding::Utf16Le;
        size_t wcount = (sz - 2) / 2;
        raw.resize(wcount);
        if (wcount > 0) memcpy(&raw[0], data + 2, wcount * 2);
    } else if (sz >= 2 && data[0] == 0xFE && data[1] == 0xFF) {
        res.encoding = TextEncoding::Utf16Be;
        size_t wcount = (sz - 2) / 2;
        raw.resize(wcount);
        for (size_t i = 0; i < wcount; ++i) {
            raw[i] = static_cast<wchar_t>((data[2 + i * 2] << 8) | data[2 + i * 2 + 1]);
        }
    } else if (IsValidUtf8(reinterpret_cast<const char*>(data), sz)) {
        res.encoding = TextEncoding::Utf8;
        raw = MultiByteToWide(CP_UTF8, reinterpret_cast<const char*>(data),
                              static_cast<int>(sz));
    } else {
        res.encoding = TextEncoding::Ansi1251;
        raw = MultiByteToWide(1251, reinterpret_cast<const char*>(data),
                              static_cast<int>(sz));
    }

    if (view) UnmapViewOfFile(view);
    if (hMap) CloseHandle(hMap);
    CloseHandle(hFile);

    res.lineEnding = DetectLineEnding(raw);
    res.text = std::move(raw);
    res.ok = true;
    return res;
}

bool SaveTextFile(const std::wstring& path, const std::wstring& text, TextEncoding enc, LineEnding le) {
    std::wstring converted = ConvertLineEndings(text, le);

    HANDLE hFile = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;

    std::vector<unsigned char> out;
    if (enc == TextEncoding::Utf8 || enc == TextEncoding::Utf8Bom) {
        if (enc == TextEncoding::Utf8Bom) {
            out.push_back(0xEF);
            out.push_back(0xBB);
            out.push_back(0xBF);
        }
        std::string bytes = WideToMultiByte(CP_UTF8, converted);
        out.insert(out.end(), bytes.begin(), bytes.end());
    } else if (enc == TextEncoding::Utf16Le) {
        out.push_back(0xFF);
        out.push_back(0xFE);
        const unsigned char* p = reinterpret_cast<const unsigned char*>(converted.data());
        out.insert(out.end(), p, p + converted.size() * 2);
    } else if (enc == TextEncoding::Utf16Be) {
        out.push_back(0xFE);
        out.push_back(0xFF);
        for (wchar_t ch : converted) {
            out.push_back(static_cast<unsigned char>((ch >> 8) & 0xFF));
            out.push_back(static_cast<unsigned char>(ch & 0xFF));
        }
    } else {
        std::string bytes = WideToMultiByte(1251, converted);
        out.insert(out.end(), bytes.begin(), bytes.end());
    }

    DWORD written = 0;
    BOOL ok = TRUE;
    if (!out.empty()) {
        ok = WriteFile(hFile, out.data(), static_cast<DWORD>(out.size()), &written, nullptr) &&
             written == out.size();
    }
    CloseHandle(hFile);
    return ok == TRUE;
}
