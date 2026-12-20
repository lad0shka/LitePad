#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace litepad {

class TextBuffer {
public:
    TextBuffer();

    void SetText(std::wstring_view raw);

    // Read API
    int Length() const noexcept;
    wchar_t CharAt(int pos) const noexcept;
    int LineCount() const noexcept;
    int LineStart(int line) const noexcept;
    int LineLength(int line) const noexcept; // excluding '\n'
    int LineFromOffset(int offset) const noexcept;
    int OffsetFromLineCol(int line, int col) const noexcept;
    void GetLine(int line, std::wstring& out) const;
    std::wstring GetRange(int pos, int len) const;
    std::wstring GetAllText() const;

    uint64_t Version() const noexcept { return version_; }
    uint64_t LineVersion(int line) const noexcept;
    bool IsLineModified(int line) const noexcept { return LineVersion(line) > savedVersion_; }

    // Edit & Undo/Redo API
    void Replace(int pos, int removeLen, std::wstring_view insertText,
                 int caretBefore = -1, int caretAfter = -1, bool allowCoalesce = false);
    void BeginGroup();
    void EndGroup();

    bool CanUndo() const noexcept;
    bool CanRedo() const noexcept;
    bool Undo(int& outCaret);
    bool Redo(int& outCaret);

    bool IsModified() const noexcept;
    void MarkSaved() noexcept;
    void ClearUndo() noexcept;

private:
    struct UndoOp {
        int pos = 0;
        std::wstring removed;
        std::wstring inserted;
        int caretBefore = 0;
        int caretAfter = 0;
        uint64_t timestampMs = 0;
        int groupId = 0;
        bool coalesceable = false;
    };

    void MoveGap(int pos);
    void EnsureGap(int needed);
    void ApplyRawReplace(int pos, int removeLen, std::wstring_view normalizedInsert);
    static std::wstring NormalizeNewlines(std::wstring_view raw);

    std::vector<wchar_t> buf_;
    int gapStart_ = 0;
    int gapEnd_ = 0;

    std::vector<int> lineOffsets_;
    std::vector<uint64_t> lineVersions_;
    uint64_t version_ = 1;
    uint64_t savedVersion_ = 1;

    std::vector<UndoOp> undoStack_;
    int undoIdx_ = 0;
    int savedUndoIdx_ = 0;
    int groupDepth_ = 0;
    int activeGroupId_ = 0;
    int nextGroupId_ = 1;
};

} // namespace litepad
