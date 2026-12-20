#include "TextBuffer.h"
#include <windows.h>
#include <algorithm>
#include <cstring>

namespace litepad {

namespace {
constexpr int kInitialGap = 4096;
constexpr uint64_t kCoalesceWindowMs = 600;
} // namespace

TextBuffer::TextBuffer() {
    buf_.resize(kInitialGap);
    gapStart_ = 0;
    gapEnd_ = kInitialGap;
    lineOffsets_ = {0};
    lineVersions_ = {1};
}

std::wstring TextBuffer::NormalizeNewlines(std::wstring_view raw) {
    std::wstring out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        wchar_t c = raw[i];
        if (c == L'\r') {
            out.push_back(L'\n');
            if (i + 1 < raw.size() && raw[i + 1] == L'\n') ++i;
        } else {
            out.push_back(c);
        }
    }
    return out;
}

void TextBuffer::SetText(std::wstring_view raw) {
    std::wstring norm = NormalizeNewlines(raw);
    const int n = static_cast<int>(norm.size());
    buf_.resize(static_cast<size_t>(n) + kInitialGap);
    if (n > 0) {
        std::memcpy(buf_.data(), norm.data(), static_cast<size_t>(n) * sizeof(wchar_t));
    }
    gapStart_ = n;
    gapEnd_ = n + kInitialGap;

    lineOffsets_.clear();
    lineOffsets_.push_back(0);
    for (int i = 0; i < n; ++i) {
        if (norm[i] == L'\n') lineOffsets_.push_back(i + 1);
    }
    ++version_;
    lineVersions_.assign(lineOffsets_.size(), version_);

    ClearUndo();
    MarkSaved();
}

int TextBuffer::Length() const noexcept {
    return static_cast<int>(buf_.size()) - (gapEnd_ - gapStart_);
}

wchar_t TextBuffer::CharAt(int pos) const noexcept {
    if (pos < 0 || pos >= Length()) return L'\0';
    if (pos < gapStart_) return buf_[pos];
    return buf_[pos + (gapEnd_ - gapStart_)];
}

int TextBuffer::LineCount() const noexcept {
    return static_cast<int>(lineOffsets_.size());
}

int TextBuffer::LineStart(int line) const noexcept {
    if (line <= 0) return 0;
    if (line >= LineCount()) return Length();
    return lineOffsets_[line];
}

int TextBuffer::LineLength(int line) const noexcept {
    if (line < 0 || line >= LineCount()) return 0;
    int start = lineOffsets_[line];
    int end = (line + 1 < LineCount()) ? (lineOffsets_[line + 1] - 1) : Length();
    return std::max(0, end - start);
}

int TextBuffer::LineFromOffset(int offset) const noexcept {
    if (offset <= 0) return 0;
    int len = Length();
    if (offset >= len) return LineCount() - 1;
    auto it = std::upper_bound(lineOffsets_.begin(), lineOffsets_.end(), offset);
    return std::max(0, static_cast<int>(it - lineOffsets_.begin()) - 1);
}

int TextBuffer::OffsetFromLineCol(int line, int col) const noexcept {
    if (line < 0) line = 0;
    if (line >= LineCount()) line = LineCount() - 1;
    int start = LineStart(line);
    int maxCol = LineLength(line);
    return start + std::clamp(col, 0, maxCol);
}

void TextBuffer::GetLine(int line, std::wstring& out) const {
    out.clear();
    if (line < 0 || line >= LineCount()) return;
    int start = LineStart(line);
    int len = LineLength(line);
    if (len <= 0) return;
    out = GetRange(start, len);
}

std::wstring TextBuffer::GetRange(int pos, int len) const {
    int total = Length();
    pos = std::clamp(pos, 0, total);
    len = std::clamp(len, 0, total - pos);
    if (len == 0) return {};

    std::wstring out;
    out.resize(static_cast<size_t>(len));
    int end = pos + len;
    if (end <= gapStart_) {
        std::memcpy(out.data(), buf_.data() + pos, static_cast<size_t>(len) * sizeof(wchar_t));
    } else if (pos >= gapStart_) {
        int gapLen = gapEnd_ - gapStart_;
        std::memcpy(out.data(), buf_.data() + pos + gapLen, static_cast<size_t>(len) * sizeof(wchar_t));
    } else {
        int first = gapStart_ - pos;
        int second = len - first;
        std::memcpy(out.data(), buf_.data() + pos, static_cast<size_t>(first) * sizeof(wchar_t));
        std::memcpy(out.data() + first, buf_.data() + gapEnd_, static_cast<size_t>(second) * sizeof(wchar_t));
    }
    return out;
}

std::wstring TextBuffer::GetAllText() const {
    return GetRange(0, Length());
}

uint64_t TextBuffer::LineVersion(int line) const noexcept {
    if (line < 0 || line >= LineCount()) return 0;
    return lineVersions_[line];
}

void TextBuffer::MoveGap(int pos) {
    if (pos == gapStart_) return;
    if (pos < gapStart_) {
        int count = gapStart_ - pos;
        std::memmove(buf_.data() + gapEnd_ - count, buf_.data() + pos, static_cast<size_t>(count) * sizeof(wchar_t));
        gapStart_ = pos;
        gapEnd_ -= count;
    } else {
        int count = pos - gapStart_;
        std::memmove(buf_.data() + gapStart_, buf_.data() + gapEnd_, static_cast<size_t>(count) * sizeof(wchar_t));
        gapStart_ += count;
        gapEnd_ += count;
    }
}

void TextBuffer::EnsureGap(int needed) {
    int avail = gapEnd_ - gapStart_;
    if (avail >= needed) return;

    int grow = std::max(needed - avail, std::max(kInitialGap, Length() / 4));
    std::vector<wchar_t> next(buf_.size() + static_cast<size_t>(grow));
    int tailCount = static_cast<int>(buf_.size()) - gapEnd_;
    if (gapStart_ > 0) {
        std::memcpy(next.data(), buf_.data(), static_cast<size_t>(gapStart_) * sizeof(wchar_t));
    }
    if (tailCount > 0) {
        std::memcpy(next.data() + gapEnd_ + grow, buf_.data() + gapEnd_, static_cast<size_t>(tailCount) * sizeof(wchar_t));
    }
    buf_.swap(next);
    gapEnd_ += grow;
}

void TextBuffer::ApplyRawReplace(int pos, int removeLen, std::wstring_view normalizedInsert) {
    const int insLen = static_cast<int>(normalizedInsert.size());
    int startLine = LineFromOffset(pos);
    int endLine = LineFromOffset(pos + removeLen);

    // Update gap buffer
    MoveGap(pos);
    gapEnd_ += removeLen;
    if (insLen > 0) {
        EnsureGap(insLen);
        std::memcpy(buf_.data() + gapStart_, normalizedInsert.data(), static_cast<size_t>(insLen) * sizeof(wchar_t));
        gapStart_ += insLen;
    }

    // Collect new line starts inside inserted text
    std::vector<int> newLineStarts;
    for (int i = 0; i < insLen; ++i) {
        if (normalizedInsert[i] == L'\n') {
            newLineStarts.push_back(pos + i + 1);
        }
    }

    int delta = insLen - removeLen;
    int eraseBegin = startLine + 1;
    int eraseEnd = endLine + 1;
    if (eraseEnd > eraseBegin) {
        lineOffsets_.erase(lineOffsets_.begin() + eraseBegin, lineOffsets_.begin() + eraseEnd);
        lineVersions_.erase(lineVersions_.begin() + eraseBegin, lineVersions_.begin() + eraseEnd);
    }

    ++version_;
    lineVersions_[startLine] = version_;

    if (!newLineStarts.empty()) {
        lineOffsets_.insert(lineOffsets_.begin() + eraseBegin, newLineStarts.begin(), newLineStarts.end());
        lineVersions_.insert(lineVersions_.begin() + eraseBegin, newLineStarts.size(), version_);
    }

    int shiftStart = eraseBegin + static_cast<int>(newLineStarts.size());
    for (int k = shiftStart; k < static_cast<int>(lineOffsets_.size()); ++k) {
        lineOffsets_[k] += delta;
    }
}

void TextBuffer::Replace(int pos, int removeLen, std::wstring_view insertText,
                         int caretBefore, int caretAfter, bool allowCoalesce) {
    int total = Length();
    pos = std::clamp(pos, 0, total);
    removeLen = std::clamp(removeLen, 0, total - pos);
    std::wstring normIns = NormalizeNewlines(insertText);
    if (removeLen == 0 && normIns.empty()) return;

    std::wstring removed = GetRange(pos, removeLen);
    if (caretBefore < 0) caretBefore = pos + removeLen;
    if (caretAfter < 0) caretAfter = pos + static_cast<int>(normIns.size());

    ApplyRawReplace(pos, removeLen, normIns);

    // Truncate redo history
    if (undoIdx_ < static_cast<int>(undoStack_.size())) {
        if (savedUndoIdx_ > undoIdx_) savedUndoIdx_ = -1;
        undoStack_.resize(static_cast<size_t>(undoIdx_));
    }

    uint64_t now = GetTickCount64();
    bool coalesced = false;
    if (allowCoalesce && groupDepth_ == 0 && undoIdx_ > 0) {
        UndoOp& prev = undoStack_[undoIdx_ - 1];
        if (prev.coalesceable && prev.groupId == 0 && (now - prev.timestampMs) <= kCoalesceWindowMs) {
            // Coalesce consecutive single-char typing
            if (removeLen == 0 && normIns.size() == 1 && normIns[0] != L'\n' &&
                prev.removed.empty() && prev.pos + static_cast<int>(prev.inserted.size()) == pos) {
                prev.inserted.push_back(normIns[0]);
                prev.caretAfter = caretAfter;
                prev.timestampMs = now;
                coalesced = true;
            }
            // Coalesce consecutive single-char backspace
            else if (normIns.empty() && removeLen == 1 && removed[0] != L'\n' &&
                     prev.inserted.empty() && pos + 1 == prev.pos) {
                prev.pos = pos;
                prev.removed.insert(prev.removed.begin(), removed[0]);
                prev.caretAfter = caretAfter;
                prev.timestampMs = now;
                coalesced = true;
            }
        }
    }

    if (!coalesced) {
        UndoOp op;
        op.pos = pos;
        op.removed = std::move(removed);
        op.inserted = std::move(normIns);
        op.caretBefore = caretBefore;
        op.caretAfter = caretAfter;
        op.timestampMs = now;
        op.groupId = activeGroupId_;
        op.coalesceable = allowCoalesce && (op.inserted.size() <= 1 && op.removed.size() <= 1);
        undoStack_.push_back(std::move(op));
        ++undoIdx_;
    }
}

void TextBuffer::BeginGroup() {
    if (groupDepth_ == 0) {
        activeGroupId_ = nextGroupId_++;
    }
    ++groupDepth_;
}

void TextBuffer::EndGroup() {
    if (groupDepth_ > 0) {
        --groupDepth_;
        if (groupDepth_ == 0) activeGroupId_ = 0;
    }
}

bool TextBuffer::CanUndo() const noexcept {
    return undoIdx_ > 0;
}

bool TextBuffer::CanRedo() const noexcept {
    return undoIdx_ < static_cast<int>(undoStack_.size());
}

bool TextBuffer::Undo(int& outCaret) {
    if (!CanUndo()) return false;
    int grp = undoStack_[undoIdx_ - 1].groupId;
    while (undoIdx_ > 0) {
        const UndoOp& op = undoStack_[undoIdx_ - 1];
        if (grp == 0 ? false : (op.groupId != grp)) break;
        ApplyRawReplace(op.pos, static_cast<int>(op.inserted.size()), op.removed);
        outCaret = op.caretBefore;
        --undoIdx_;
        if (grp == 0) break;
    }
    return true;
}

bool TextBuffer::Redo(int& outCaret) {
    if (!CanRedo()) return false;
    int grp = undoStack_[undoIdx_].groupId;
    while (undoIdx_ < static_cast<int>(undoStack_.size())) {
        const UndoOp& op = undoStack_[undoIdx_];
        if (grp == 0 ? false : (op.groupId != grp)) break;
        ApplyRawReplace(op.pos, static_cast<int>(op.removed.size()), op.inserted);
        outCaret = op.caretAfter;
        ++undoIdx_;
        if (grp == 0) break;
    }
    return true;
}

bool TextBuffer::IsModified() const noexcept {
    return undoIdx_ != savedUndoIdx_;
}

void TextBuffer::MarkSaved() noexcept {
    savedUndoIdx_ = undoIdx_;
    savedVersion_ = version_;
}

void TextBuffer::ClearUndo() noexcept {
    undoStack_.clear();
    undoIdx_ = 0;
    savedUndoIdx_ = 0;
    groupDepth_ = 0;
    activeGroupId_ = 0;
}

} // namespace litepad
