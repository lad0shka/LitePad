// text_search.h - search inside the text files of a folder and its subfolders, on worker threads.
//
// Text is read as the preview pane reads it (decode), so a line found here is the same line there: UTF-8, UTF-16,
// else a code page (text_file.h tells which); a file with NUL bytes or many control characters is not text. Hidden
// items (unless asked for), links to folders, files kept only in the cloud and files over kMaxFile are passed over.
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "core.h"

namespace text_search {

constexpr uint64_t kMaxFile = 16ull << 20;   // the preview shows larger files only in part
constexpr size_t kMaxHits = 1000;            // files; the search stops there
constexpr size_t kMinNeedle = 2;             // characters

// One character for comparing without case, in every script (towlower knows only A-Z in the "C" locale).
wchar_t fold(wchar_t c);

// "TODO ext:cpp size<1M" -> the text to look for ("TODO") and the filter for the files (file_query.h). Only ext:,
// type:, size and modified are filters; a part in quotes is always text, the quotes around a phrase are dropped.
void split_query(const std::wstring& text, std::wstring& needle, std::wstring& filter);

// Bytes of a file -> text. enc: text_file::Enc or a code page. False: not a text file.
bool decode(const char* bytes, size_t n, std::wstring& out, int& enc);

struct Place {
    int line = 0, col = 0;   // from 0; columns are UTF-16 units
    std::wstring text;       // the line, cut to what is worth showing
};
bool find(const std::wstring& text, const std::wstring& needle, Place& out);   // the first match, any case

struct Hit {
    FileEntry file;   // parse: the full path
    Place place;
};

struct Params {
    std::wstring folder, needle, filter;
    bool hidden = false;
};

// Runs until it is done, full, or destroyed (which only tells the threads to stop). `notify` is called on a worker
// thread: there are new hits, or the search has ended; not again before take().
class Job {
public:
    Job(const Params& p, std::function<void()> notify);
    ~Job();
    Job(const Job&) = delete;
    Job& operator=(const Job&) = delete;
    void take(std::vector<Hit>& out);   // the hits since the last call
    bool done() const;                  // ask before take(): then nothing is missed
    bool full() const;                  // stopped at kMaxHits
    uint64_t too_big() const;           // files over kMaxFile

    struct State;

private:
    std::shared_ptr<State> s_;
};

}  // namespace text_search
