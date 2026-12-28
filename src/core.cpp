// core.cpp - pure logic: sorting, formatting, path helpers. Kernel32 only.
#include "core.h"

#include <algorithm>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <unordered_map>

std::wstring utf8_to_wide(const char* s, size_t len) {
    if (!s || len == 0) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s, static_cast<int>(len), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, static_cast<int>(len), &w[0], n);
    return w;
}

std::wstring utf8_to_wide(const char* s) {
    if (!s || !*s) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    if (n <= 1) return {};
    std::wstring w(static_cast<size_t>(n - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, -1, &w[0], n);
    return w;
}

std::string wide_to_utf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), &s[0], n, nullptr, nullptr);
    return s;
}

namespace {

std::wstring normalize_slashes(std::wstring s) {
    for (wchar_t& c : s) {
        if (c == L'/') c = L'\\';
    }
    return s;
}

std::wstring trim_trailing_backslashes(std::wstring s) {
    while (!s.empty() && s.back() == L'\\') s.pop_back();
    return s;
}

// "C:" (drive designator without slash)
bool is_drive_designator(const std::wstring& s) {
    if (s.size() != 2 || s[1] != L':') return false;
    const wchar_t c = s[0];
    return (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z');
}

}  // namespace

int compare_names(const std::wstring& a, const std::wstring& b) {
    const int r = CompareStringEx(LOCALE_NAME_USER_DEFAULT, NORM_IGNORECASE | SORT_DIGITSASNUMBERS,
                                  a.c_str(), static_cast<int>(a.size()),
                                  b.c_str(), static_cast<int>(b.size()),
                                  nullptr, nullptr, 0);
    if (r == CSTR_LESS_THAN) return -1;
    if (r == CSTR_GREATER_THAN) return 1;
    return 0;
}

namespace {
std::wstring ext_of(const std::wstring& n) {
    const size_t d = n.rfind(L'.');
    return (d == std::wstring::npos || d == 0) ? std::wstring() : n.substr(d + 1);
}
}  // namespace

namespace {
// compare_names() for a whole list: one sort key per string, compared with memcmp. The keys order exactly like
// CompareStringEx with the same flags, and a 20000 file folder needs 20000 of them instead of 300000 comparisons.
class NameKeys {
public:
    // False: some key could not be made (the caller compares the strings instead).
    bool build(const std::vector<FileEntry>& entries, bool ext) {
        at_.reserve(entries.size() + 1);
        at_.push_back(0);
        std::vector<uint8_t> buf(2048);
        for (const FileEntry& e : entries) {
            const std::wstring s = ext ? ext_of(e.name) : std::wstring();
            const std::wstring& t = ext ? s : e.name;
            if (!t.empty()) {   // an empty string has an empty key: before everything else
                int n = map(t, buf);
                if (n == 0 && GetLastError() == ERROR_INSUFFICIENT_BUFFER) {
                    buf.resize(t.size() * 32 + 64);
                    n = map(t, buf);
                }
                if (n <= 0) return false;
                bytes_.insert(bytes_.end(), buf.begin(), buf.begin() + n);
            }
            at_.push_back(bytes_.size());
        }
        return true;
    }
    int compare(uint32_t a, uint32_t b) const {
        const size_t la = at_[a + 1] - at_[a], lb = at_[b + 1] - at_[b], n = std::min(la, lb);
        const int c = n ? std::memcmp(bytes_.data() + at_[a], bytes_.data() + at_[b], n) : 0;
        return c != 0 ? c : (la < lb ? -1 : (la > lb ? 1 : 0));
    }

private:
    static int map(const std::wstring& s, std::vector<uint8_t>& buf) {
        return LCMapStringEx(LOCALE_NAME_USER_DEFAULT, LCMAP_SORTKEY | NORM_IGNORECASE | SORT_DIGITSASNUMBERS, s.c_str(),
                             static_cast<int>(s.size()), reinterpret_cast<LPWSTR>(buf.data()),
                             static_cast<int>(buf.size()), nullptr, nullptr, 0);
    }
    std::vector<uint8_t> bytes_;
    std::vector<size_t> at_;   // key i = bytes_[at_[i] .. at_[i + 1])
};
}  // namespace

void sort_entries(std::vector<FileEntry>& entries, SortKey key, bool descending) {
    if (entries.size() < 2) return;
    NameKeys names, exts;
    // By date only ties look at the names: not worth a key for every file.
    const bool by_key = key != SortKey::Modified && names.build(entries, false);
    const bool ext_key = key == SortKey::Type && exts.build(entries, true);
    auto name_cmp = [&](uint32_t a, uint32_t b) {
        return by_key ? names.compare(a, b) : compare_names(entries[a].name, entries[b].name);
    };
    std::vector<uint32_t> order(entries.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = static_cast<uint32_t>(i);
    std::sort(order.begin(), order.end(), [&](uint32_t ia, uint32_t ib) {
        const FileEntry &a = entries[ia], &b = entries[ib];
        // Directories always first, regardless of direction.
        if (a.is_dir != b.is_dir) return a.is_dir;

        // Name key, and directories under the Size and Type keys, order by name.
        if (key == SortKey::Name || ((key == SortKey::Size || key == SortKey::Type) && a.is_dir)) {
            const int c = name_cmp(ia, ib);
            if (c != 0) return descending ? c > 0 : c < 0;
            return ia < ib;   // equal: input order
        }
        if (key == SortKey::Type) {
            const int c = ext_key ? exts.compare(ia, ib) : compare_names(ext_of(a.name), ext_of(b.name));
            if (c != 0) return descending ? c > 0 : c < 0;
        } else if (key == SortKey::Modified) {
            if (a.mtime != b.mtime) return descending ? a.mtime > b.mtime : a.mtime < b.mtime;
        } else {
            if (a.size != b.size) return descending ? a.size > b.size : a.size < b.size;
        }
        // Ties: name ascending.
        const int c = name_cmp(ia, ib);
        return c != 0 ? c < 0 : ia < ib;
    });
    std::vector<FileEntry> sorted;
    sorted.reserve(entries.size());
    for (const uint32_t i : order) sorted.push_back(std::move(entries[i]));
    entries.swap(sorted);
}

// --- groups ---

namespace {
const int kNameGroups = 8;
const wchar_t* const kNameGroup[kNameGroups] = {L"0 \u2013 9", L"A \u2013 H", L"I \u2013 P", L"Q \u2013 Z",
                                                L"\u0410 \u2013 \u0417", L"\u0418 \u2013 \u041F",
                                                L"\u0420 \u2013 \u042F", L"Other"};
const int kSizeGroups = 8;
const wchar_t* const kSizeGroup[kSizeGroups] = {
    L"Folders", L"Empty (0 KB)", L"Tiny (0 \u2013 16 KB)", L"Small (16 KB \u2013 1 MB)", L"Medium (1 \u2013 128 MB)",
    L"Large (128 MB \u2013 1 GB)", L"Huge (1 \u2013 4 GB)", L"Gigantic (> 4 GB)"};
const wchar_t* const kDateGroup[DateGroups::UNKNOWN + 1] = {
    L"In the future", L"Today", L"Yesterday", L"Earlier this week", L"Last week", L"Earlier this month",
    L"Last month", L"Earlier this year", L"A long time ago", L"Unspecified"};

int name_group(const std::wstring& name) {
    if (name.empty()) return kNameGroups - 1;
    wchar_t c = name[0];
    if (c >= 0x00C0 && c != 0x0401 && c != 0x0451) {   // accented letters count as their base letter
        wchar_t parts[8] = {};
        if (FoldStringW(MAP_COMPOSITE, &c, 1, parts, 8) > 0) c = parts[0];
    }
    c = static_cast<wchar_t>(towupper(c));
    if (c >= L'0' && c <= L'9') return 0;
    if (c >= L'A' && c <= L'Z') return c <= L'H' ? 1 : (c <= L'P' ? 2 : 3);
    if (c == 0x0401 || c == 0x0451) return 4;   // Yo sorts next to Ye
    if (c >= 0x0430 && c <= 0x044F) c = static_cast<wchar_t>(c - 0x20);   // towupper leaves Cyrillic in the C locale
    if (c >= 0x0410 && c <= 0x042F) return c <= 0x0417 ? 4 : (c <= 0x041F ? 5 : 6);
    return kNameGroups - 1;
}

int size_group(const FileEntry& e) {
    if (e.is_dir) return 0;
    const uint64_t kb = 1024, mb = kb * 1024, gb = mb * 1024;
    const uint64_t s = e.size;
    return s == 0 ? 1 : s <= 16 * kb ? 2 : s <= mb ? 3 : s <= 128 * mb ? 4 : s <= gb ? 5 : s <= 4 * gb ? 6 : 7;
}

uint64_t pack_time(const FILETIME& f) { return (static_cast<uint64_t>(f.dwHighDateTime) << 32) | f.dwLowDateTime; }

const uint64_t kDayTicks = 24ull * 60 * 60 * 10000000;
}  // namespace

DateGroups::DateGroups(const SYSTEMTIME& now, int first_day) {
    SYSTEMTIME day = now;
    day.wHour = day.wMinute = day.wSecond = day.wMilliseconds = 0;
    auto ticks = [](const SYSTEMTIME& st) {   // local days counted as if they were UTC: every day has 24 hours
        FILETIME f{};
        SystemTimeToFileTime(&st, &f);
        return pack_time(f);
    };
    auto to_utc = [](uint64_t local) {
        FILETIME f{static_cast<DWORD>(local), static_cast<DWORD>(local >> 32)}, u{};
        SYSTEMTIME st{}, ut{};
        FileTimeToSystemTime(&f, &st);
        if (!TzSpecificLocalTimeToSystemTime(nullptr, &st, &ut)) ut = st;
        SystemTimeToFileTime(&ut, &u);
        return pack_time(u);
    };
    const uint64_t today = ticks(day);
    const uint64_t week = today - static_cast<uint64_t>((day.wDayOfWeek + 7 - first_day) % 7) * kDayTicks;
    SYSTEMTIME month = day, prev = day, year = day;
    month.wDay = prev.wDay = year.wDay = year.wMonth = 1;
    if (day.wMonth > 1) {
        prev.wMonth = static_cast<WORD>(day.wMonth - 1);
    } else {
        prev.wMonth = 12;
        prev.wYear = static_cast<WORD>(day.wYear - 1);
    }
    from[FUTURE] = to_utc(today + kDayTicks);
    from[TODAY] = to_utc(today);
    from[YESTERDAY] = to_utc(today - kDayTicks);
    from[THIS_WEEK] = to_utc(week);
    from[LAST_WEEK] = to_utc(week - 7 * kDayTicks);
    from[THIS_MONTH] = to_utc(ticks(month));
    from[LAST_MONTH] = to_utc(ticks(prev));
    from[THIS_YEAR] = to_utc(ticks(year));
}

int DateGroups::of(uint64_t mtime) const {
    if (mtime == 0) return UNKNOWN;
    for (int g = 0; g < LONG_AGO; ++g) {
        if (mtime >= from[g]) return g;   // a group whose days all belong to the ones before it stays empty
    }
    return LONG_AGO;
}

void group_entries(std::vector<FileEntry>& entries, GroupKey key, bool descending, TypeNameFn type_name) {
    if (key == GroupKey::None || (key == GroupKey::Type && !type_name)) {
        for (FileEntry& e : entries) e.group = -1;
        return;
    }
    int count = 0;
    bool dirs = false;   // by type: group 0 holds the folders
    if (key == GroupKey::Name) {
        for (FileEntry& e : entries) e.group = name_group(e.name);
        count = kNameGroups;
    } else if (key == GroupKey::Size) {
        for (FileEntry& e : entries) e.group = size_group(e);
        count = kSizeGroups;
    } else if (key == GroupKey::Modified) {
        SYSTEMTIME now{};
        GetLocalTime(&now);
        DWORD first = 6;   // LOCALE_IFIRSTDAYOFWEEK: 0 = Monday ... 6 = Sunday
        GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_IFIRSTDAYOFWEEK | LOCALE_RETURN_NUMBER,
                        reinterpret_cast<LPWSTR>(&first), sizeof(first) / sizeof(wchar_t));
        const DateGroups dates(now, static_cast<int>((first + 1) % 7));
        for (FileEntry& e : entries) e.group = dates.of(e.mtime);
        count = DateGroups::UNKNOWN + 1;
    } else {
        std::unordered_map<std::wstring, int> ids;   // type name -> a number, then its place in the alphabet
        std::vector<std::wstring> names;
        std::vector<char> dir;
        for (FileEntry& e : entries) {
            const auto at = ids.emplace(type_name(e), static_cast<int>(names.size()));
            if (at.second) {
                names.push_back(at.first->first);
                dir.push_back(e.is_dir ? 1 : 0);
            }
            e.group = at.first->second;
        }
        std::vector<int> order(names.size()), place(names.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = static_cast<int>(i);
        std::sort(order.begin(), order.end(), [&](int a, int b) {
            const size_t x = static_cast<size_t>(a), y = static_cast<size_t>(b);
            if (dir[x] != dir[y]) return dir[x] > dir[y];
            const int c = compare_names(names[x], names[y]);
            return c != 0 ? c < 0 : names[x] < names[y];
        });
        for (size_t i = 0; i < order.size(); ++i) place[static_cast<size_t>(order[i])] = static_cast<int>(i);
        for (FileEntry& e : entries) e.group = place[static_cast<size_t>(e.group)];
        count = static_cast<int>(names.size());
        dirs = !order.empty() && dir[static_cast<size_t>(order[0])] != 0;
    }

    // Where each group goes; date groups are numbered from the newest, so "ascending" turns them around.
    auto slot = [&](int g) {
        int lo = 0, hi = count;   // the groups that change places
        if (key == GroupKey::Modified) --hi;
        else if (key == GroupKey::Size) lo = 1;
        else if (key == GroupKey::Type && dirs) lo = 1;
        if (g < lo || g >= hi) return g;
        const bool turn = key == GroupKey::Modified ? !descending : descending;
        return turn ? lo + hi - 1 - g : g;
    };
    std::vector<size_t> at(static_cast<size_t>(count) + 1, 0);   // counting sort: stable
    for (const FileEntry& e : entries) ++at[static_cast<size_t>(slot(e.group)) + 1];
    for (size_t i = 1; i < at.size(); ++i) at[i] += at[i - 1];
    std::vector<FileEntry> out(entries.size());
    for (FileEntry& e : entries) out[at[static_cast<size_t>(slot(e.group))]++] = std::move(e);
    entries.swap(out);
}

std::vector<EntryGroup> entry_groups(const std::vector<FileEntry>& entries, GroupKey key, TypeNameFn type_name) {
    std::vector<EntryGroup> out;
    if (key == GroupKey::None) return out;
    for (size_t i = 0; i < entries.size(); ++i) {
        const FileEntry& e = entries[i];
        if (e.group < 0) return std::vector<EntryGroup>();   // not grouped
        if (i > 0 && entries[i - 1].group == e.group) {
            ++out.back().count;
            continue;
        }
        EntryGroup g;
        g.first = static_cast<int>(i);
        g.count = 1;
        if (key == GroupKey::Type) g.title = type_name ? type_name(e) : std::wstring();
        else if (key == GroupKey::Name) g.title = kNameGroup[std::min(e.group, kNameGroups - 1)];
        else if (key == GroupKey::Size) g.title = kSizeGroup[std::min(e.group, kSizeGroups - 1)];
        else g.title = kDateGroup[std::min<int>(e.group, DateGroups::UNKNOWN)];
        out.push_back(std::move(g));
    }
    return out;
}

std::wstring format_size(uint64_t bytes) {
    if (bytes < 1024) return std::to_wstring(bytes) + L" B";

    static const wchar_t* const units[] = { L"KB", L"MB", L"GB", L"TB", L"PB" };
    const size_t unit_count = sizeof(units) / sizeof(units[0]);

    double v = static_cast<double>(bytes) / 1024.0;
    size_t u = 0;
    wchar_t buf[64];
    for (;;) {
        const bool one_decimal = v < 10.0;
        swprintf(buf, 64, one_decimal ? L"%.1f" : L"%.0f", v);
        // If rounding produced "1024 <unit>", use the next unit instead.
        if (u + 1 < unit_count && wcstod(buf, nullptr) >= 1024.0) {
            v /= 1024.0;
            ++u;
            continue;
        }
        break;
    }
    return std::wstring(buf) + L" " + units[u];
}

std::wstring format_time(uint64_t filetime) {
    if (filetime == 0) return L"";

    FILETIME ft;
    ft.dwLowDateTime = static_cast<DWORD>(filetime & 0xFFFFFFFFu);
    ft.dwHighDateTime = static_cast<DWORD>(filetime >> 32);

    SYSTEMTIME utc{}, local{};
    if (!FileTimeToSystemTime(&ft, &utc)) return L"";
    if (!SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local)) return L"";

    wchar_t buf[32];
    swprintf(buf, 32, L"%04u-%02u-%02u %02u:%02u",
             static_cast<unsigned>(local.wYear), static_cast<unsigned>(local.wMonth),
             static_cast<unsigned>(local.wDay), static_cast<unsigned>(local.wHour),
             static_cast<unsigned>(local.wMinute));
    return buf;
}

const wchar_t kTrashPath[] = L"::{645FF040-5081-101B-9F08-00AA002F954E}";

bool is_trash_path(const std::wstring& path) {
    return CompareStringOrdinal(path.c_str(), static_cast<int>(path.size()), kTrashPath, -1, TRUE) == CSTR_EQUAL;
}

const wchar_t kTorrentsPath[] = L"::Torrents";

bool is_torrents_path(const std::wstring& path) {
    return CompareStringOrdinal(path.c_str(), static_cast<int>(path.size()), kTorrentsPath, -1, TRUE) == CSTR_EQUAL;
}

std::wstring path_parent(const std::wstring& path) {
    if (is_virtual_path(path)) return L"";
    std::wstring t = trim_trailing_backslashes(normalize_slashes(path));
    if (t.empty() || is_drive_designator(t)) return L"";

    if (t.size() >= 2 && t[0] == L'\\' && t[1] == L'\\') {
        // UNC: \\server\share[\...]
        const size_t p1 = t.find(L'\\', 2);          // end of server name
        if (p1 == std::wstring::npos) return L"";
        const size_t p2 = t.find(L'\\', p1 + 1);     // end of share name
        if (p2 == std::wstring::npos) return L"";    // \\server\share is a root
        const size_t last = t.rfind(L'\\');
        return t.substr(0, last <= p2 ? p2 : last);
    }

    const size_t last = t.rfind(L'\\');
    if (last == std::wstring::npos) return L"";
    std::wstring parent = t.substr(0, last);
    if (is_drive_designator(parent)) parent += L'\\';   // "C:\a" -> "C:\"
    return parent;
}

std::wstring path_join(const std::wstring& dir, const std::wstring& name) {
    const std::wstring n = normalize_slashes(name);
    if (dir.empty()) {
        // This PC -> drive root
        if (is_drive_designator(n)) return n + L"\\";
        return n;
    }
    std::wstring d = normalize_slashes(dir);
    if (!d.empty() && d.back() != L'\\') d += L'\\';
    return d + n;
}

std::vector<std::wstring> item_paths(const std::wstring& folder, const std::vector<std::wstring>& names) {
    std::vector<std::wstring> out;
    out.reserve(names.size());
    for (const std::wstring& n : names) out.push_back(is_full_path(n) ? n : path_join(folder, n));
    return out;
}

std::wstring path_display_name(const std::wstring& path) {
    if (path.empty()) return L"Computer";
    if (is_trash_path(path)) return L"Trash";
    if (is_torrents_path(path)) return L"Torrents";
    const std::wstring t = trim_trailing_backslashes(normalize_slashes(path));
    if (t.empty()) return normalize_slashes(path);
    const size_t last = t.rfind(L'\\');
    if (last == std::wstring::npos) return t;
    return t.substr(last + 1);
}

int find_prefix(const std::vector<FileEntry>& entries, const std::wstring& prefix, int start) {
    if (prefix.empty() || entries.empty()) return -1;

    const int n = static_cast<int>(entries.size());
    const size_t plen = prefix.size();
    int s = start % n;
    if (s < 0) s += n;

    for (int i = 0; i < n; ++i) {
        const int idx = (s + i) % n;
        const std::wstring& name = entries[static_cast<size_t>(idx)].name;
        if (name.size() < plen) continue;
        const int r = CompareStringEx(LOCALE_NAME_USER_DEFAULT, NORM_IGNORECASE,
                                      name.c_str(), static_cast<int>(plen),
                                      prefix.c_str(), static_cast<int>(plen),
                                      nullptr, nullptr, 0);
        if (r == CSTR_EQUAL) return idx;
    }
    return -1;
}

int find_by_name(const std::vector<FileEntry>& entries, const std::wstring& name) {
    for (size_t i = 0; i < entries.size(); ++i) {
        const std::wstring& e = entries[i].name;
        if (e.size() != name.size()) continue;
        const int r = CompareStringOrdinal(e.c_str(), static_cast<int>(e.size()),
                                           name.c_str(), static_cast<int>(name.size()), TRUE);
        if (r == CSTR_EQUAL) return static_cast<int>(i);
    }
    return -1;
}
