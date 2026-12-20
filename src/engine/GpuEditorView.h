#pragma once
#include <windows.h>
#include <functional>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "../ColorLiterals.h"
#include "../D2DHelper.h"
#include "../Syntax.h"
#include "../Theme.h"
#include "TextBuffer.h"

namespace litepad {

class GpuEditorView {
public:
    static void RegisterClass(HINSTANCE hInst);
    bool Create(HWND parent, HINSTANCE hInst, int x, int y, int w, int h);
    HWND Hwnd() const noexcept { return hwnd_; }

    TextBuffer& Buffer() noexcept { return buf_; }
    const TextBuffer& Buffer() const noexcept { return buf_; }

    void SetText(std::wstring_view raw);
    void SetTheme(const ThemePalette& pal);
    void SetSyntax(SyntaxMode mode);
    void SetZoom(int zoomPercent);
    void SetWordWrap(bool wrap);
    void SetColorSwatches(bool enabled);
    void SetShowWhitespace(bool show);
    void SetTabSettings(int tabSize, bool useSpaces);
    void SetFontFamily(std::wstring face);
    void RefreshDpi();

    void SetSearchHighlights(std::vector<int> starts, std::vector<int> lens);
    void ClearSearchHighlights();
    void SetDiffLines(std::vector<uint8_t> lineMarks);
    void ClearDiffLines();

    float ScrollY() const noexcept { return scrollY_; }
    float ScrollX() const noexcept { return scrollX_; }
    void SetScrollY(float y, bool immediate = true);
    void SetScrollX(float x);
    float LineHeight() const noexcept { return lineH_; }
    float CharWidth() const noexcept { return charW_; }
    float MaxScrollY() const noexcept;
    float MaxScrollX() const noexcept;
    int FirstVisibleLine() const noexcept;
    int VisibleLineCount() const noexcept;
    void EnsureCaretVisible();

    int Caret() const noexcept { return caret_; }
    int Anchor() const noexcept { return anchor_; }
    void SetSelection(int anchor, int caret, bool ensureVisible = true);
    void SelectNextOccurrence();
    void ClearExtraCarets();
    void SelectAll();
    bool CopySelection() const;
    int OffsetFromPoint(float x, float y);
    void GetCursorLineCol(int& line1Based, int& col1Based) const;
    std::wstring GetSelectedText() const;

    // Editing
    void InsertText(std::wstring_view text, bool allowCoalesce = false);
    void Backspace(bool byWord = false);
    void DeleteForward(bool byWord = false);
    bool CutSelection();
    bool PasteClipboard();
    bool Undo();
    bool Redo();
    void IndentSelection(bool unindent);
    void HandleAutoIndent();
    void ToggleComment();
    void DuplicateLine();
    void MoveLines(int delta);
    void DeleteLines();
    void ReplaceSelection(std::wstring_view replacement);
    int ReplaceAll(std::wstring_view needle, std::wstring_view replacement,
                   bool matchCase, bool wholeWord);

    const std::vector<SyntaxSpan>& Spans() const noexcept { return spans_; }
    int MaxLineCols() const noexcept { return maxLineCols_; }

    std::function<void()> onScroll;
    std::function<void()> onSelection;
    std::function<void()> onTextChanged;
    std::function<void()> onFocus;
    std::function<void(int delta)> onZoomWheel;
    std::function<void()> onEscape;
    std::function<void()> onSyntaxUpdated;
    std::function<void(POINT ptScreen)> onContextMenu;

private:
    struct LayoutEntry {
        uint64_t version = 0;
        float maxWidth = 0.0f;
        IDWriteTextLayout* layout = nullptr;
        std::vector<ColorMatch> colors;
    };

    struct SwatchHit {
        D2D1_RECT_F rc{};
        int absStart = 0;
        int absLen = 0;
        ColorMatch match{};
    };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    void UpdateMetrics();
    void RebuildSyntax();
    void ClearLayouts();
    void DiscardResources();
    bool EnsureBrushes();
    LayoutEntry* GetLineEntry(int line);
    void DrawRangeRects(IDWriteTextLayout* layout, const std::vector<ColorMatch>& colors,
                        int lineStart, int lineLen,
                        int rStart, int rEnd, float originX, float originY,
                        COLORREF color, float alpha, bool isSelection = false);
    void OnPaint();
    void MoveCaretHorizontal(int delta, bool extend, bool byWord);
    void MoveCaretVertical(int lineDelta, bool extend);
    void ResetCaretBlink();
    void OnBufferMutated(int newCaret, bool ensureVisible = true);
    bool FindMatchingBracket(int pos, int& outA, int& outB) const;

    HWND hwnd_ = nullptr;
    TextBuffer buf_;
    ThemePalette palette_{};
    SyntaxMode syntax_ = SyntaxMode::PlainText;
    int zoomPercent_ = 100;
    bool wordWrap_ = false;
    bool colorSwatches_ = true;
    bool showWhitespace_ = false;
    int tabSize_ = 4;
    bool useSpaces_ = true;
    std::wstring fontFamily_ = L"Consolas";

    D2DTarget target_;
    IDWriteTextFormat* textFmt_ = nullptr;
    ID2D1SolidColorBrush* tokenBrushes_[16]{};
    std::unordered_map<int, LayoutEntry> layouts_;
    uint64_t syntaxEpoch_ = 1;

    std::vector<SyntaxSpan> spans_;
    uint64_t spansVersion_ = 0;
    SyntaxMode spansMode_ = SyntaxMode::PlainText;
    bool spansDirty_ = true;

    std::vector<int> matchStarts_;
    std::vector<int> matchLens_;
    std::vector<uint8_t> diffLines_;

    float lineH_ = 19.0f;
    float charW_ = 8.0f;
    float scrollY_ = 0.0f;
    float targetScrollY_ = 0.0f;
    float scrollX_ = 0.0f;
    int maxLineCols_ = 0;

    struct CaretRange {
        int anchor = 0;
        int caret = 0;
    };

    int anchor_ = 0;
    int caret_ = 0;
    std::vector<CaretRange> extraCarets_;
    int preferredCol_ = -1;
    bool dragging_ = false;
    bool dragTimerActive_ = false;
    bool caretVisible_ = true;
    LARGE_INTEGER qpcFreq_{};
    LARGE_INTEGER lastScrollTick_{};
    LARGE_INTEGER lastDragTick_{};
    uint64_t lastClickMs_ = 0;
    int clickCount_ = 0;
    std::vector<SwatchHit> swatches_;
};

} // namespace litepad
