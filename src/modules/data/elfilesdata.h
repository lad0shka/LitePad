// elfilesdata.h - the readers of the Data module: CSV / TSV files (csv_load.cpp) and SQLite databases (sqlite_load.cpp).
// They only read, on the thread of the caller, and bring the rows in parts (GridSink).
#pragma once
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

#include "grid_table.h"

struct VDataDiffLine {
    int kind = 0;   // 0 = context, 1 = added (+), 2 = removed (-)
    int line_a = 0;
    int line_b = 0;
    std::wstring text;
};

bool vdata_is_hex_ext(const std::wstring& path);
bool vdata_is_table_ext(const std::wstring& path);
bool vdata_is_sqlite_ext(const std::wstring& path);

// How a reading ended.
struct VDataEnd {
    std::wstring error;                   // empty: well
    bool cut = false;                     // there is more than kVDataMost
};
constexpr uint64_t kVDataMost = 512ull << 20;   // bytes of cells kept in memory
constexpr uint32_t kVDataCell = 1u << 20;       // bytes of one value of a database; vdata_sql_value reads the whole

struct CsvOptions {
    wchar_t delim = 0;                    // 0: found out
    int enc = -1;                         // text_file::Enc; -1: found out
};
bool vdata_csv(const std::wstring& path, const CsvOptions& o, GridSink& to, VDataEnd& end);

struct SqlColumn {
    std::wstring name, type, key, refs;
    bool required = false;
};
struct SqlTable {
    std::wstring name, sql;               // sql: with its indexes and triggers
    bool view = false, system = false;
    int64_t rows = -1;                    // not counted yet
    std::vector<SqlColumn> cols;
};
struct SqlInfo {
    std::vector<SqlTable> tables;
    std::wstring error;
    bool not_a_database = false;
};
bool vdata_sql_info(const std::wstring& path, const std::atomic<bool>& cancel, SqlInfo& out);
// Rows of any query that only reads. typed: by the user (one statement, nothing but reading).
bool vdata_sql_rows(const std::wstring& path, const std::wstring& sql, bool typed, GridSink& to, VDataEnd& end);
// One whole value: the row and the column of the same query.
bool vdata_sql_value(const std::wstring& path, const std::wstring& sql, uint64_t row, int col, size_t most,
                     const std::atomic<bool>& cancel, std::string& out);
int64_t vdata_sql_count(const std::wstring& path, const std::wstring& table, uint32_t ms, const std::atomic<bool>& cancel);   // -1: not in this time
inline std::wstring vdata_sql_all(const std::wstring& table) {   // the query for a whole table
    std::wstring s = L"SELECT * FROM \"";
    for (wchar_t c : table) s += c == L'"' ? std::wstring(L"\"\"") : std::wstring(1, c);
    return s + L"\"";
}

// The comparison of files belongs to the Code module: modules\code\text_diff.cpp.
void vdata_diff_lines(const std::vector<std::wstring>& a, const std::vector<std::wstring>& b,
                      std::vector<VDataDiffLine>& out, int& out_added, int& out_removed);
