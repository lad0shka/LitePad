// grid_table.h - the cells of a table as they were read: whole rows in blocks of bytes, a cell is decoded when it is
// asked for. A 100 MB CSV takes 100 MB and 4 bytes a row. Read by elfilesdata.dll, shown by app_table.cpp.
#pragma once
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "grid_core.h"

// Rows that go together. Never changed once made, so threads share them.
struct GridBlock {
    std::string bytes;
    std::vector<uint32_t> at;             // where each row starts, and the end: rows + 1
    bool records = false;                 // rows of values (grid_put); else rows of a CSV file
    size_t rows() const { return at.empty() ? 0 : at.size() - 1; }
};

enum GridKind : uint8_t { GK_TEXT = 0, GK_NULL = 1, GK_INT = 2, GK_REAL = 3, GK_BLOB = 4, GK_MISSING = 5 };

// How the bytes of a CSV file are read.
struct GridFormat {
    char delim = ',';
    int enc = 0;                          // text_file::Enc of the bytes; UTF-16 was made UTF-8 when read
};

struct GridCell {
    GridKind kind = GK_TEXT;
    bool quoted = false, cut = false;     // cut: the bytes are only the start
    const char* p = nullptr;
    size_t n = 0;
    uint64_t full = 0;                    // the whole size
};

void grid_put(std::string& row, GridKind kind, const void* p, size_t n, uint64_t full);
// A block of ready texts (the columns of a table and the like).
std::shared_ptr<const GridBlock> grid_block(const std::vector<std::vector<std::wstring>>& rows);
std::wstring grid_blob_name(const char* head, size_t n, uint64_t full);   // "PNG, 12 KB"
const wchar_t* grid_blob_ext(const char* head, size_t n);                 // L"png"; L"bin": not known

// What a reading brings in. The calls come from its thread; false: nobody waits for it any more.
struct GridSink {
    virtual ~GridSink() = default;
    virtual bool head(const std::vector<std::wstring>& names, const std::vector<std::wstring>& types, const GridFormat& f) = 0;
    virtual bool block(std::shared_ptr<const GridBlock> b, int cols, uint64_t done, uint64_t total) = 0;   // total 0: not known
    virtual bool wanted() const = 0;
};

// What of it is shown: the rows so far.
struct GridTable {
    std::vector<std::shared_ptr<const GridBlock>> blocks;
    std::vector<uint64_t> first;          // number of the first row of each block
    GridFormat fmt;
    int cols = 0;
    uint64_t rows = 0;

    void add(std::shared_ptr<const GridBlock> b, int cols_now);
    bool locate(uint64_t row, size_t& block, size_t& in) const;
    void cells(uint64_t row, std::vector<GridCell>& out) const;
    std::wstring text(const GridCell& c, size_t limit = 0) const;   // limit: bytes, for showing
    std::wstring text(uint64_t row, int col, size_t limit = 0) const;
    // Exactly one cell, without looking at the rest
    GridCell cell(uint64_t row, int col) const;

private:
    mutable size_t last_ = 0;             // the block found last (one thread at a time: copy the table for another)
};

struct GridView {
    int sort = -1;                        // column
    bool desc = false;
    std::wstring filter;
    int filter_col = -1;                  // -1: all
    uint64_t skip = 0;                    // the first rows that are not data (the names)
    bool plain() const { return sort < 0 && filter.empty(); }
};
// The rows to show, in their order. False: cancelled.
bool grid_order(const GridTable& t, const GridView& v, const std::atomic<bool>& cancel, std::vector<uint32_t>& out);
// order: null - as in the file, from `skip` on. cols: the columns of the table in the order they are shown.
bool grid_stats(const GridTable& t, const std::vector<uint32_t>* order, uint64_t skip, const std::vector<int>& cols,
                const grid::Range& r, const std::atomic<bool>& cancel, grid::Stats& out);

enum GridSave { SAVE_CSV_EXCEL, SAVE_CSV, SAVE_JSON };
// Writes the rows as shown. 0 or the error of Windows. The file is there only when all of it is written.
unsigned long grid_save(const std::wstring& path, GridSave how, const GridTable& t, const std::vector<uint32_t>* order,
                        uint64_t skip, const std::vector<int>& cols, const std::vector<std::wstring>& names,
                        const std::atomic<bool>& cancel, uint64_t& cut);
