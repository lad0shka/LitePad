// text_search.cpp - see text_search.h.
#include "text_search.h"
#include "file_query.h"
#include "text_file.h"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <deque>
#include <thread>

namespace text_search {

namespace {

struct FoldTable {
    wchar_t to[65536];
    FoldTable() {
        wchar_t from[256];
        for (unsigned page = 0; page < 256; ++page) {
            for (unsigned i = 0; i < 256; ++i) from[i] = to[page * 256 + i] = static_cast<wchar_t>(page * 256 + i);
            if (page >= 0xD8 && page <= 0xDF) continue;   // surrogates
            LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, from, 256, to + page * 256, 256, nullptr, nullptr, 0);
        }
    }
};

const wchar_t* fold_table() {
    static const FoldTable t;
    return t.to;
}

bool is_filter(const std::wstring& tok) {
    auto starts = [&](const wchar_t* p) { return _wcsnicmp(tok.c_str(), p, wcslen(p)) == 0; };
    if (starts(L"ext:") || starts(L"type:")) return tok.back() != L':';
    const size_t n = starts(L"size") ? 4 : starts(L"modified") ? 8 : 0;
    return n != 0 && tok.size() > n + 1 && wcschr(L"<>=:", tok[n]) != nullptr;
}

std::wstring long_path(const std::wstring& p) {
    if (p.size() < 240 || p.compare(0, 4, L"\\\\?\\") == 0) return p;
    return p.compare(0, 2, L"\\\\") == 0 ? L"\\\\?\\UNC\\" + p.substr(2) : L"\\\\?\\" + p;
}

}  // namespace

wchar_t fold(wchar_t c) { return fold_table()[c]; }

void split_query(const std::wstring& text, std::wstring& needle, std::wstring& filter) {
    needle.clear();
    filter.clear();
    size_t i = 0;
    bool quoted = false;
    while (i < text.size()) {
        const bool word_start = !quoted && (i == 0 || text[i - 1] == L' ');
        if (word_start && text[i] != L' ') {
            size_t e = text.find(L' ', i);
            if (e == std::wstring::npos) e = text.size();
            const std::wstring tok = text.substr(i, e - i);
            if (is_filter(tok)) {
                if (!filter.empty()) filter += L' ';
                filter += tok;
                i = std::min(text.size(), e + 1);
                continue;
            }
        }
        if (text[i] == L'"') quoted = !quoted;
        needle.push_back(text[i++]);
    }
    const size_t a = needle.find_first_not_of(L' ');
    needle = a == std::wstring::npos ? std::wstring() : needle.substr(a, needle.find_last_not_of(L' ') - a + 1);
    if (needle.size() > 2 && needle.front() == L'"' && needle.back() == L'"' &&
        needle.find(L'"', 1) == needle.size() - 1) {
        needle = needle.substr(1, needle.size() - 2);
    }
}

bool decode(const char* bytes, size_t n, std::wstring& out, int& enc) {
    enc = text_file::read(bytes, n, out);
    if (enc >= 0) return true;
    enc = 0;
    return false;
}

bool find(const std::wstring& text, const std::wstring& needle, Place& out) {
    const wchar_t* lower = fold_table();
    std::wstring want = needle;
    for (wchar_t& c : want) c = lower[c];
    if (want.empty() || text.size() < want.size()) return false;
    const wchar_t* t = text.data();
    const size_t last = text.size() - want.size(), m = want.size();
    const wchar_t first = want[0];
    size_t at = std::wstring::npos;
    for (size_t i = 0; i <= last; ++i) {
        if (lower[t[i]] != first) continue;
        size_t k = 1;
        while (k < m && lower[t[i + k]] == want[k]) ++k;
        if (k == m) {
            at = i;
            break;
        }
    }
    if (at == std::wstring::npos) return false;
    // Lines end with CRLF, LF or CR, as in the preview.
    int line = 0;
    size_t begin = 0;
    for (size_t i = 0; i < at; ++i) {
        if (t[i] != L'\n' && t[i] != L'\r') continue;
        if (t[i] == L'\r' && i + 1 < text.size() && t[i + 1] == L'\n') ++i;
        ++line;
        begin = i + 1;
    }
    size_t end = text.find_first_of(L"\r\n", at);
    if (end == std::wstring::npos) end = text.size();
    out.line = line;
    out.col = static_cast<int>(at - begin);
    size_t from = begin;
    while (from < at && (t[from] == L' ' || t[from] == L'\t')) ++from;
    const bool cut = at - from > 60;   // a long line: from a little before the match
    if (cut) from = at - 30;
    if (cut && (t[from] & 0xFC00) == 0xDC00) ++from;
    size_t len = std::min<size_t>(end - from, 200);
    if (len > 0 && (t[from + len - 1] & 0xFC00) == 0xD800) --len;
    out.text = (cut ? L"\u2026" : L"") + text.substr(from, len);
    for (wchar_t& c : out.text) {
        if (c < 32) c = L' ';
    }
    return true;
}

struct Job::State {
    Params p;
    std::function<void()> notify;
    std::atomic<bool> stop{false}, full{false};
    std::atomic<int> running{0};
    std::atomic<uint64_t> too_big{0};
    SRWLOCK lock = SRWLOCK_INIT;              // the rest
    CONDITION_VARIABLE more = CONDITION_VARIABLE_INIT, room = CONDITION_VARIABLE_INIT;
    std::deque<FileEntry> queue;              // files to read
    bool walked = false;                      // no more will come
    std::vector<Hit> hits;
    size_t found = 0;
    bool told = false;                        // notify was called, take() was not

    void walk();
    void read();
    void look(const FileEntry& f, std::string& buf, std::wstring& text);
    void tell() {   // with the lock held it only decides; the call itself is made outside
        AcquireSRWLockExclusive(&lock);
        const bool call = !told && !stop.load();
        if (call) told = true;
        ReleaseSRWLockExclusive(&lock);
        if (call) notify();
    }
    void leave() {
        if (--running == 0) {
            // The end is always told: `told` may be from before the last hits were there.
            if (!stop.load() || full.load()) notify();
        }
    }
};

void Job::State::walk() {
    file_query::Query q;
    q.parse(p.filter);
    const uint64_t now = file_query::now_filetime();
    std::deque<std::wstring> dirs(1, p.folder);
    while (!dirs.empty() && !stop.load()) {
        const std::wstring dir = std::move(dirs.front());
        dirs.pop_front();
        WIN32_FIND_DATAW fd;
        const HANDLE h = FindFirstFileExW(long_path(path_join(dir, L"*")).c_str(), FindExInfoBasic, &fd,
                                          FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            if (stop.load()) break;
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            const DWORD a = fd.dwFileAttributes;
            if (!p.hidden && (a & FILE_ATTRIBUTE_HIDDEN)) continue;
            const bool cloud = (a & (FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_OPEN |
                                     FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS)) != 0;   // reading would download it
            if (a & FILE_ATTRIBUTE_DIRECTORY) {
                const bool link = (a & FILE_ATTRIBUTE_REPARSE_POINT) != 0 &&
                                  (fd.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT || fd.dwReserved0 == IO_REPARSE_TAG_SYMLINK);
                if (!link && !(a & FILE_ATTRIBUTE_RECALL_ON_OPEN)) dirs.push_back(path_join(dir, fd.cFileName));
                continue;
            }
            if (cloud) continue;
            FileEntry e;
            e.name = fd.cFileName;
            e.size = (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
            e.mtime = (static_cast<uint64_t>(fd.ftLastWriteTime.dwHighDateTime) << 32) | fd.ftLastWriteTime.dwLowDateTime;
            e.attrs = a;
            if (!p.filter.empty() && !q.match(e, e.name, now)) continue;
            if (e.size > kMaxFile) {
                ++too_big;
                continue;
            }
            e.parse = path_join(dir, e.name);
            AcquireSRWLockExclusive(&lock);
            while (queue.size() >= 4096 && !stop.load()) SleepConditionVariableSRW(&room, &lock, 200, 0);
            queue.push_back(std::move(e));
            ReleaseSRWLockExclusive(&lock);
            WakeConditionVariable(&more);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
}

void Job::State::look(const FileEntry& f, std::string& buf, std::wstring& text) {
    const HANDLE h = CreateFileW(long_path(f.parse).c_str(), GENERIC_READ,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                 FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER size = {};
    bool ok = GetFileType(h) == FILE_TYPE_DISK && GetFileSizeEx(h, &size) && size.QuadPart > 0;
    if (ok && static_cast<uint64_t>(size.QuadPart) > kMaxFile) {
        ++too_big;
        ok = false;
    }
    size_t have = 0;
    if (ok) {
        const size_t want = static_cast<size_t>(size.QuadPart);
        if (buf.size() < want) buf.resize(want);
        DWORD got = 0;
        // Pictures, programs ... are known by their start: the rest is not read.
        ok = ReadFile(h, &buf[0], static_cast<DWORD>(std::min<size_t>(want, 65536)), &got, nullptr) &&
             text_file::looks_text(buf.data(), got);
        have = got;
        if (ok && have == 65536 && want > have) {
            ok = ReadFile(h, &buf[have], static_cast<DWORD>(want - have), &got, nullptr) != 0;
            have += got;
        }
    }
    CloseHandle(h);
    Hit hit;
    int enc = 0;
    if (!ok || !decode(buf.data(), have, text, enc) || !find(text, p.needle, hit.place)) return;
    hit.file = f;
    AcquireSRWLockExclusive(&lock);
    const bool room_left = found < kMaxHits;
    if (room_left) {
        hits.push_back(std::move(hit));
        ++found;
    }
    const bool last = found >= kMaxHits;
    ReleaseSRWLockExclusive(&lock);
    if (room_left) tell();
    if (last) {
        full = true;
        stop = true;
        WakeAllConditionVariable(&more);
        WakeAllConditionVariable(&room);
    }
}

void Job::State::read() {
    std::string buf;
    std::wstring text;
    for (;;) {
        AcquireSRWLockExclusive(&lock);
        while (queue.empty() && !walked && !stop.load()) SleepConditionVariableSRW(&more, &lock, 200, 0);
        if (stop.load() || queue.empty()) {
            ReleaseSRWLockExclusive(&lock);
            return;
        }
        const FileEntry f = std::move(queue.front());
        queue.pop_front();
        ReleaseSRWLockExclusive(&lock);
        WakeConditionVariable(&room);
        try {
            look(f, buf, text);
        } catch (...) {   // not enough memory for this file
        }
    }
}

Job::Job(const Params& p, std::function<void()> notify) : s_(std::make_shared<State>()) {
    s_->p = p;
    s_->notify = std::move(notify);
    const int readers = static_cast<int>(std::min(6u, std::max(2u, std::thread::hardware_concurrency() / 2)));
    s_->running = readers + 1;
    for (int i = 0; i <= readers; ++i) {
        std::shared_ptr<State> s = s_;
        auto body = [s, i] {
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
            if (i == 0) {
                try {
                    s->walk();
                } catch (...) {
                }
                AcquireSRWLockExclusive(&s->lock);
                s->walked = true;
                ReleaseSRWLockExclusive(&s->lock);
                WakeAllConditionVariable(&s->more);
            } else {
                s->read();
            }
            s->leave();
        };
        try {
            std::thread(body).detach();
        } catch (...) {   // no thread: the others do it (without the walk there is nothing to read)
            if (i == 0) {
                AcquireSRWLockExclusive(&s->lock);
                s->walked = true;
                ReleaseSRWLockExclusive(&s->lock);
            }
            s->leave();
        }
    }
}

Job::~Job() {
    s_->full = false;   // no more calls of notify for a search nobody waits for
    s_->stop = true;
    WakeAllConditionVariable(&s_->more);
    WakeAllConditionVariable(&s_->room);
}

void Job::take(std::vector<Hit>& out) {
    out.clear();
    AcquireSRWLockExclusive(&s_->lock);
    out.swap(s_->hits);
    s_->told = false;
    ReleaseSRWLockExclusive(&s_->lock);
}

bool Job::done() const { return s_->running.load() == 0; }
bool Job::full() const { return s_->full.load(); }
uint64_t Job::too_big() const { return s_->too_big.load(); }

}  // namespace text_search
