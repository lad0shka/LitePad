// text_file.h - how a text lies in its file: the encoding, the line ends, writing without a loss, and the copies of
// text that was not saved. The preview and the search inside files read by the same rules (text_search::decode).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace text_file {

// Encodings: these, or the number of a code page.
enum Enc { UTF8 = 0, UTF8_BOM = 1, UTF16_LE = 2, UTF16_BE = 3, ANSI = 4, UTF16_LE_RAW = 5, UTF16_BE_RAW = 6 };   // _RAW: no byte order mark

const std::vector<int>& offered();          // the encodings to choose from
std::wstring enc_name(int enc);             // "UTF-8", "Windows-1251"
bool same_enc(int a, int b);                // ANSI is the code page of this computer
bool looks_text(const char* bytes, size_t n);   // by the first 64 KB
int read(const char* bytes, size_t n, std::wstring& out);   // finds out the encoding and returns it; -1: not a text
// Bytes -> text by this encoding. exact: encode() gives the same bytes back.
bool decode(const char* bytes, size_t n, int enc, std::wstring& out, bool* exact = nullptr);
bool encode(const std::wstring& text, int enc, std::string& out);   // false: it has characters this encoding does not

// Lines without their ends (TextNl of text_doc.h); `eol` stays empty when all are the same.
void split(const std::wstring& text, std::vector<std::wstring>& lines, std::vector<uint8_t>& eol, uint8_t& nl, bool& final_nl);

// To see that another program changed the file.
struct Stamp {
    bool exists = false;
    uint64_t size = 0, mtime = 0;
};
inline bool operator==(const Stamp& a, const Stamp& b) { return a.exists == b.exists && a.size == b.size && a.mtime == b.mtime; }
Stamp stamp(const std::wstring& path);

// Replaces what is in the file. The new text is on the disk before the old one goes; attributes, rights and streams
// stay, a link keeps its target and a file with several names (hard links) stays one file. 0 or the error; when the
// file was hurt, `kept` is where the new text is.
unsigned long write(const std::wstring& path, const std::string& bytes, std::wstring& kept);

// --- text that was not saved: %LOCALAPPDATA%\ELFiles\Unsaved, readable only for this user of Windows (DPAPI) ---

struct Draft {
    std::wstring path, text;     // text: with its line ends
    int enc = 0;
    Stamp file;                  // the file it was made from
    uint64_t when = 0;           // FILETIME
    uint32_t pid = 0;            // the program that keeps it
    uint64_t started = 0;
};
std::wstring drafts_dir();
bool draft_save(const std::wstring& dir, Draft d);   // sets when, pid, started
bool draft_load(const std::wstring& dir, const std::wstring& path, Draft& out);   // false also when another ELFiles works on it now
void draft_remove(const std::wstring& dir, const std::wstring& path);
void drafts_purge(const std::wstring& dir, int days);   // those nobody asked for

}  // namespace text_file
