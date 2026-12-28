// file_query.h - the filter of the search field as a small query language.
//
//   photo            the name contains "photo" (any case); words are all required: "tax 2024"
//   "tax return"     a phrase, spaces included
//   *.rs  IMG_????   wildcards: the whole name matches
//   /^IMG_\d+/       a regular expression (ECMAScript, any case)
//   size>100M        files larger than 100 MB; also <, >=, <=, = and ":"; units B, K, M, G, T (1024), KB ...
//   modified<7d      changed within 7 days (min, h, d, w, mo / m, y); modified>1y: longer ago
//   modified>2024-05-01   after that day; <, <=, >=, = for a date; modified:today, modified:yesterday
//   ext:jpg,png      by extension; type:pictures, videos, music, documents, archives, code, apps, folder, file
//   name:size        a word that would read as a condition
//   a OR b   a | b   either;  -word  NOT word   without;  ( ... )   groups
//
// A text that is not a valid query (an unclosed bracket, a wrong regular expression, size>abc) is matched as plain
// text, as before: the whole text is a part of the name.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "core.h"

namespace file_query {

class Query {
public:
    Query();
    ~Query();
    Query(const Query&) = delete;
    Query& operator=(const Query&) = delete;

    // False when the text is not a query; `err` (optional) says why. The Query then matches the whole text as a
    // part of the name. An empty text matches everything.
    bool parse(const std::wstring& text, std::wstring* err = nullptr);
    // `name`: what the row shows (Recent: without ".lnk"); `now`: FILETIME of now (now_filetime()).
    bool match(const FileEntry& e, const std::wstring& name, uint64_t now) const;
    bool empty() const;
    bool plain() const;   // only words and phrases: the old substring search
    // A text every name that matches contains (the longest one), for the disk index; empty when there is none.
    std::wstring anchor() const;

    struct Node;

private:
    std::vector<Node> nodes_;
    int root_ = -1;
    bool plain_ = true;
    std::wstring fallback_;   // parse failed: substring of the whole text
};

uint64_t now_filetime();

}  // namespace file_query
