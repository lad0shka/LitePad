// text_diff.cpp - line diff of two texts (Myers, in linear memory), for the comparison of files.
#include "elfilesdata.h"
#include <algorithm>
#include <climits>
#include <unordered_map>

namespace {

// Finds which lines are gone and which are new. Two texts with little in common would take very long to be compared as
// well as possible: after `cap` steps the way that got farthest is taken, the result is right but may be longer.
struct Differ {
    const std::vector<int>&a, &b;                 // the numbers of the lines: equal ones have the same
    std::vector<char>&gone, &added;
    const std::vector<int>&ia, &ib;               // where they are in the whole texts
    std::vector<int> fw, bw;
    int zero = 0, cap = 256;

    void run(int a0, int a1, int b0, int b1) {
        for (;;) {
            while (a0 < a1 && b0 < b1 && a[static_cast<size_t>(a0)] == b[static_cast<size_t>(b0)]) ++a0, ++b0;
            while (a0 < a1 && b0 < b1 && a[static_cast<size_t>(a1 - 1)] == b[static_cast<size_t>(b1 - 1)]) --a1, --b1;
            if (a0 == a1) {
                for (; b0 < b1; ++b0) added[static_cast<size_t>(ib[static_cast<size_t>(b0)])] = 1;
                return;
            }
            if (b0 == b1) {
                for (; a0 < a1; ++a0) gone[static_cast<size_t>(ia[static_cast<size_t>(a0)])] = 1;
                return;
            }
            int x = 0, y = 0;
            middle(a0, a1, b0, b1, x, y);
            run(a0, x, b0, y);
            a0 = x;
            b0 = y;
        }
    }

    int& f(int d) { return fw[static_cast<size_t>(d + zero)]; }
    int& r(int d) { return bw[static_cast<size_t>(d + zero)]; }

    // A point the best way goes through. d = x - y.
    void middle(int a0, int a1, int b0, int b1, int& ox, int& oy) {
        const int dmin = a0 - b1, dmax = a1 - b0, fmid = a0 - b0, bmid = a1 - b1;
        int fmin = fmid, fmax = fmid, bmin = bmid, bmax = bmid;
        const bool odd = ((fmid - bmid) & 1) != 0;
        f(fmid) = a0;
        r(bmid) = a1;
        for (int c = 1;; ++c) {
            if (fmin > dmin) f(--fmin - 1) = -1;
            else ++fmin;
            if (fmax < dmax) f(++fmax + 1) = -1;
            else --fmax;
            for (int d = fmax; d >= fmin; d -= 2) {
                const int lo = f(d - 1), hi = f(d + 1);
                int x = lo >= hi ? lo + 1 : hi, y = x - d;
                while (x < a1 && y < b1 && a[static_cast<size_t>(x)] == b[static_cast<size_t>(y)]) ++x, ++y;
                f(d) = x;
                if (odd && bmin <= d && d <= bmax && r(d) <= x) {
                    ox = x;
                    oy = y;
                    return;
                }
            }
            if (bmin > dmin) r(--bmin - 1) = INT_MAX;
            else ++bmin;
            if (bmax < dmax) r(++bmax + 1) = INT_MAX;
            else --bmax;
            for (int d = bmax; d >= bmin; d -= 2) {
                const int lo = r(d - 1), hi = r(d + 1);
                int x = lo < hi ? lo : hi - 1, y = x - d;
                while (x > a0 && y > b0 && a[static_cast<size_t>(x - 1)] == b[static_cast<size_t>(y - 1)]) --x, --y;
                r(d) = x;
                if (!odd && fmin <= d && d <= fmax && x <= f(d)) {
                    ox = x;
                    oy = y;
                    return;
                }
            }
            if (c < cap) continue;
            int fbest = -1, fx = a0, bbest = INT_MAX, bx = a1;
            for (int d = fmax; d >= fmin; d -= 2) {
                int x = std::min(f(d), a1), y = x - d;
                if (y > b1) x = b1 + d, y = b1;
                if (x + y > fbest) fbest = x + y, fx = x;
            }
            for (int d = bmax; d >= bmin; d -= 2) {
                int x = std::max(a0, r(d)), y = x - d;
                if (y < b0) x = b0 + d, y = b0;
                if (x + y < bbest) bbest = x + y, bx = x;
            }
            if (a1 + b1 - bbest < fbest - (a0 + b0)) ox = fx, oy = fbest - fx;
            else ox = bx, oy = bbest - bx;
            return;
        }
    }
};

}  // namespace

void vdata_diff_lines(const std::vector<std::wstring>& a, const std::vector<std::wstring>& b,
                      std::vector<VDataDiffLine>& out, int& out_added, int& out_removed) {
    out.clear();
    out_added = out_removed = 0;
    const size_t n = a.size(), m = b.size();
    std::vector<int> na(n), nb(m);
    std::vector<char> gone(n, 0), added(m, 0);
    {
        struct Text {
            size_t operator()(const std::wstring* s) const { return std::hash<std::wstring>()(*s); }
            bool operator()(const std::wstring* x, const std::wstring* y) const { return *x == *y; }
        };
        std::unordered_map<const std::wstring*, int, Text, Text> ids;
        ids.reserve(n);
        for (size_t i = 0; i < n; ++i) na[i] = ids.emplace(&a[i], static_cast<int>(ids.size())).first->second;
        std::vector<char> in_b(ids.size(), 0);
        for (size_t j = 0; j < m; ++j) {
            const auto it = ids.find(&b[j]);
            nb[j] = it == ids.end() ? -1 : it->second;
            if (nb[j] >= 0) in_b[static_cast<size_t>(nb[j])] = 1;
        }
        for (size_t i = 0; i < n; ++i) gone[i] = in_b[static_cast<size_t>(na[i])] ? 0 : 1;
        for (size_t j = 0; j < m; ++j) added[j] = nb[j] < 0 ? 1 : 0;
    }
    // Lines that are on one side only are settled; the rest is compared.
    std::vector<int> ka, kb, ia, ib;
    for (size_t i = 0; i < n; ++i) {
        if (!gone[i]) ka.push_back(na[i]), ia.push_back(static_cast<int>(i));
    }
    for (size_t j = 0; j < m; ++j) {
        if (!added[j]) kb.push_back(nb[j]), ib.push_back(static_cast<int>(j));
    }
    Differ d{ka, kb, gone, added, ia, ib, {}, {}};
    d.zero = static_cast<int>(kb.size()) + 1;
    d.fw.resize(ka.size() + kb.size() + 3);
    d.bw.resize(ka.size() + kb.size() + 3);
    for (size_t s = ka.size() + kb.size(); s > 262144; s >>= 2) d.cap <<= 1;
    d.cap = std::max(d.cap, 1024);
    d.run(0, static_cast<int>(ka.size()), 0, static_cast<int>(kb.size()));

    // Lines only added or only removed go down as far as they can: a function that came in starts with its first line,
    // not with the bracket of the one before.
    const auto slide = [](std::vector<char>& mark, const std::vector<int>& num, size_t from, size_t& to, const auto& free) {
        size_t s = from;
        while (to < mark.size() && !mark[to] && num[s] == num[to] && num[s] >= 0 && free(to - from)) {
            mark[s++] = 0;
            mark[to++] = 1;
        }
    };
    for (size_t i = 0, j = 0; i < n || j < m;) {
        const size_t i0 = i, j0 = j;
        while (i < n && gone[i]) ++i;
        while (j < m && added[j]) ++j;
        if (i == i0 && j > j0) {
            const size_t len = j - j0;
            slide(added, nb, j0, j, [&](size_t w) { return i + (w - len) < n && !gone[i + (w - len)]; });
            i += j - j0 - len;
        } else if (j == j0 && i > i0) {
            const size_t len = i - i0;
            slide(gone, na, i0, i, [&](size_t w) { return j + (w - len) < m && !added[j + (w - len)]; });
            j += i - i0 - len;
        }
        if (i == i0 && j == j0) {
            ++i;
            ++j;
        }
    }
    for (size_t i = 0, j = 0; i < n || j < m;) {
        if (i < n && gone[i]) {
            out.push_back({2, static_cast<int>(i + 1), 0, a[i]});
            ++out_removed;
            ++i;
        } else if (j < m && added[j]) {
            out.push_back({1, 0, static_cast<int>(j + 1), b[j]});
            ++out_added;
            ++j;
        } else {
            out.push_back({0, static_cast<int>(i + 1), static_cast<int>(j + 1), a[i]});
            ++i;
            ++j;
        }
    }
}
