// core.h - pure logic, no GUI. Only kernel32 APIs allowed in core.cpp.
#pragma once
#include <windows.h>
#include <stdint.h>
#include <string>
#include <vector>
#include <cwctype>

// Text helpers shared by the program and its modules (Windows' UTF-8 conversion: bad bytes become U+FFFD).
std::wstring utf8_to_wide(const char* s, size_t len);
std::wstring utf8_to_wide(const char* s);   // NUL-terminated
inline std::wstring utf8_to_wide(const std::string& s) { return utf8_to_wide(s.data(), s.size()); }
std::string wide_to_utf8(const std::wstring& w);
// false: the code page has no place for some character (it would become "?" or a lookalike); out is empty then.
inline std::wstring to_lower_w(std::wstring s) {   // towlower, the C locale
    for (wchar_t& ch : s) ch = static_cast<wchar_t>(towlower(ch));
    return s;
}
inline std::string to_lower_ascii(std::string s) {   // A-Z only
    for (char& ch : s) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return s;
}

struct FileEntry {
    std::wstring name;     // file name only, no path
    uint64_t size = 0;     // bytes (0 for directories)
    uint64_t mtime = 0;    // FILETIME (UTC) packed as (high<<32)|low; 0 = unknown
    uint32_t attrs = 0;    // FILE_ATTRIBUTE_* flags
    bool is_dir = false;
    bool selected = false; // UI selection state (travels with the entry when sorting)
    std::wstring parse;    // Trash: the item's shell parsing name; Recent: the shortcut's target path;
                           // Computer: where the item leads (pinned folder, volume without a letter)
    int group = -1;        // Computer view: section (0 = pinned folders, then VolGroup)
};

// Items of a list by name; search results are given with their full path (App::selected_names).
inline bool is_full_path(const std::wstring& s) {
    return s.size() > 2 && ((s[1] == L':' && s[2] == L'\\') || (s[0] == L'\\' && s[1] == L'\\'));
}
std::vector<std::wstring> item_paths(const std::wstring& folder, const std::vector<std::wstring>& names);

// The Recycle Bin, as a location ("Trash"): its desktop parsing name. Listed through the shell (fs.cpp).
extern const wchar_t kTrashPath[];
bool is_trash_path(const std::wstring& path);
extern const wchar_t kTorrentsPath[];   // the Torrents place (modules/torrents): it has no entries
bool is_torrents_path(const std::wstring& path);
inline bool is_virtual_path(const std::wstring& path) { return is_trash_path(path) || is_torrents_path(path); }

// Type orders files by extension (then name); directories by name, like Size.
enum class SortKey { Name = 0, Modified = 1, Size = 2, Type = 3 };

// Natural, case-insensitive compare using CompareStringEx(LOCALE_NAME_USER_DEFAULT,
// NORM_IGNORECASE | SORT_DIGITSASNUMBERS, ...). Returns <0, 0, >0.
// "file2" < "file10".
int compare_names(const std::wstring& a, const std::wstring& b);

// Sorts in place. Directories ALWAYS come before files regardless of `descending`.
// Within each group sort by key; ties are broken by compare_names ascending.
// For SortKey::Size directories are ordered by name (ascending; descending flag applies to name).
// Must be stable and deterministic.
void sort_entries(std::vector<FileEntry>& entries, SortKey key, bool descending);

// Groups with a title in the file list ("Group by", as in Explorer). Name, Modified, Size and Type match SortKey + 1.
enum class GroupKey { None = 0, Name = 1, Modified = 2, Size = 3, Type = 4 };

struct EntryGroup {
    int first = 0;         // entries [first, first + count)
    int count = 0;
    std::wstring title;    // "Today", "A \u2013 H", "Large (128 MB \u2013 1 GB)", "File folder"
};

// Where the date groups start, as FILETIMEs (UTC): from[g] is the first moment of group g, newest group first.
// `now` is local time; `first_day` is the first day of the week (0 = Sunday, as SYSTEMTIME::wDayOfWeek).
struct DateGroups {
    enum { FUTURE, TODAY, YESTERDAY, THIS_WEEK, LAST_WEEK, THIS_MONTH, LAST_MONTH, THIS_YEAR, LONG_AGO, UNKNOWN };
    uint64_t from[LONG_AGO] = {};
    DateGroups(const SYSTEMTIME& now, int first_day);
    int of(uint64_t mtime) const;
};

// Name of an entry's type ("JPEG File"); used for GroupKey::Type.
typedef std::wstring (*TypeNameFn)(const FileEntry& e);

// Puts sorted entries group by group (the order inside a group stays) and stores the group in FileEntry::group.
// `descending` turns the order of the groups; folders stay first when grouped by size or type, entries without a
// date stay last. GroupKey::None only resets FileEntry::group.
void group_entries(std::vector<FileEntry>& entries, GroupKey key, bool descending, TypeNameFn type_name);
// The groups of entries that group_entries() ordered (some may have been filtered out since).
std::vector<EntryGroup> entry_groups(const std::vector<FileEntry>& entries, GroupKey key, TypeNameFn type_name);

// Size formatting, base 1024, units B, KB, MB, GB, TB, PB.
//   bytes < 1024           -> "<n> B"          e.g. "0 B", "1023 B"
//   else value v in unit:  v < 10  -> one decimal  "1.0 KB", "9.9 MB"
//                          v >= 10 -> no decimals  "10 KB", "1023 MB"
//   Rounding: standard printf rounding. If rounding would print "1024 <unit>",
//   move to the next unit instead ("1.0 <next>").
std::wstring format_size(uint64_t bytes);

// FILETIME (UTC, packed) -> local time "YYYY-MM-DD HH:MM". 0 -> L"".
std::wstring format_time(uint64_t filetime);

// Path helpers. Paths use backslashes; forward slashes in input are treated as backslashes.
// The empty path L"" means the virtual "Computer" root (pinned folders and drives).
//   path_parent(L"C:\\a\\b")      == L"C:\\a"
//   path_parent(L"C:\\a\\b\\")    == L"C:\\a"
//   path_parent(L"C:\\a")         == L"C:\\"
//   path_parent(L"C:\\")          == L""
//   path_parent(L"C:")            == L""
//   path_parent(L"\\\\srv\\share\\x") == L"\\\\srv\\share"
//   path_parent(L"\\\\srv\\share")    == L""
//   path_parent(L"")              == L""
std::wstring path_parent(const std::wstring& path);

//   path_join(L"C:\\a", L"b")   == L"C:\\a\\b"
//   path_join(L"C:\\",  L"b")   == L"C:\\b"
//   path_join(L"",      L"C:")  == L"C:\\"      (Computer -> drive root)
std::wstring path_join(const std::wstring& dir, const std::wstring& name);

// Last component for display: L"C:\\a\\b" -> L"b"; L"C:\\" -> L"C:"; L"" -> L"Computer"; kTrashPath -> L"Trash".
std::wstring path_display_name(const std::wstring& path);

// Type-to-find: returns index of the first entry at or after `start` (wrapping around)
// whose name starts with `prefix` case-insensitively (CompareStringEx NORM_IGNORECASE on
// the prefix-length substring). Returns -1 if none or prefix empty.
int find_prefix(const std::vector<FileEntry>& entries, const std::wstring& prefix, int start);

// Index of entry with exactly this name (case-insensitive, ordinal ignore case), -1 if none.
int find_by_name(const std::vector<FileEntry>& entries, const std::wstring& name);
