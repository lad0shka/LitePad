#include "GpuEditorView.h"
#include "../ColorPickerPopup.h"
#include <shellapi.h>
#include <algorithm>
#include <cmath>
#include <cwctype>

namespace litepad {

namespace {
const wchar_t* kGpuViewClass = L"LitePadGpuView";
constexpr UINT_PTR IDT_SMOOTH_SCROLL = 101;
constexpr UINT_PTR IDT_CARET_BLINK   = 102;
constexpr float kLeftPad = 8.0f;
constexpr float kBaseFontPt = 11.0f;
constexpr int kSwatchSlotCols = 2;

bool IsWordChar(wchar_t c) {
    return std::iswalnum(c) || c == L'_';
}

int BufToDisp(const std::vector<ColorMatch>& colors, int bufCol) {
    int shift = 0;
    for (const auto& cm : colors) {
        if (cm.start <= bufCol) shift += kSwatchSlotCols;
        else break;
    }
    return bufCol + shift;
}

int DispToBuf(const std::vector<ColorMatch>& colors, int dispCol) {
    int shift = 0;
    for (const auto& cm : colors) {
        int dispStart = cm.start + shift;
        if (dispCol <= dispStart) break;
        if (dispCol <= dispStart + kSwatchSlotCols) return cm.start;
        shift += kSwatchSlotCols;
    }
    return dispCol - shift;
}
} // namespace

void GpuEditorView::RegisterClass(HINSTANCE hInst) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_IBEAM);
    wc.lpszClassName = kGpuViewClass;
    RegisterClassExW(&wc);
}

bool GpuEditorView::Create(HWND parent, HINSTANCE hInst, int x, int y, int w, int h) {
    QueryPerformanceFrequency(&qpcFreq_);
    hwnd_ = CreateWindowExW(0, kGpuViewClass, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                            x, y, w, h, parent, nullptr, hInst, this);
    return hwnd_ != nullptr;
}

void GpuEditorView::SetText(std::wstring_view raw) {
    buf_.SetText(raw);
    anchor_ = 0;
    caret_ = 0;
    preferredCol_ = -1;
    scrollY_ = 0.0f;
    targetScrollY_ = 0.0f;
    scrollX_ = 0.0f;
    maxLineCols_ = 0;
    for (int i = 0; i < buf_.LineCount(); ++i) {
        maxLineCols_ = std::max(maxLineCols_, buf_.LineLength(i));
    }
    ClearLayouts();
    RebuildSyntax();
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void GpuEditorView::SetTheme(const ThemePalette& pal) {
    palette_ = pal;
    for (auto*& b : tokenBrushes_) {
        if (b) { b->Release(); b = nullptr; }
    }
    ClearLayouts();
    ++syntaxEpoch_;
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void GpuEditorView::SetSyntax(SyntaxMode mode) {
    if (syntax_ == mode) return;
    syntax_ = mode;
    RebuildSyntax();
    ClearLayouts();
    ++syntaxEpoch_;
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void GpuEditorView::SetZoom(int zoomPercent) {
    zoomPercent = std::clamp(zoomPercent, 50, 300);
    if (zoomPercent_ == zoomPercent) return;
    zoomPercent_ = zoomPercent;
    if (textFmt_) { textFmt_->Release(); textFmt_ = nullptr; }
    ClearLayouts();
    UpdateMetrics();
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void GpuEditorView::SetWordWrap(bool wrap) {
    if (wordWrap_ == wrap) return;
    wordWrap_ = wrap;
    if (wrap) scrollX_ = 0.0f;
    ClearLayouts();
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void GpuEditorView::SetColorSwatches(bool enabled) {
    if (colorSwatches_ == enabled) return;
    colorSwatches_ = enabled;
    swatches_.clear();
    ClearLayouts();
    ++syntaxEpoch_;
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void GpuEditorView::SetShowWhitespace(bool show) {
    if (showWhitespace_ == show) return;
    showWhitespace_ = show;
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void GpuEditorView::SetTabSettings(int tabSize, bool useSpaces) {
    tabSize = (tabSize == 2) ? 2 : 4;
    if (tabSize_ == tabSize && useSpaces_ == useSpaces) return;
    tabSize_ = tabSize;
    useSpaces_ = useSpaces;
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void GpuEditorView::SetFontFamily(std::wstring face) {
    if (face.empty()) face = L"Consolas";
    if (fontFamily_ == face) return;
    fontFamily_ = std::move(face);
    if (textFmt_) { textFmt_->Release(); textFmt_ = nullptr; }
    ClearLayouts();
    UpdateMetrics();
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void GpuEditorView::RefreshDpi() {
    if (textFmt_) { textFmt_->Release(); textFmt_ = nullptr; }
    ClearLayouts();
    UpdateMetrics();
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void GpuEditorView::SetSearchHighlights(std::vector<int> starts, std::vector<int> lens) {
    matchStarts_ = std::move(starts);
    matchLens_ = std::move(lens);
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void GpuEditorView::ClearSearchHighlights() {
    if (matchStarts_.empty()) return;
    matchStarts_.clear();
    matchLens_.clear();
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void GpuEditorView::SetDiffLines(std::vector<uint8_t> lineMarks) {
    diffLines_ = std::move(lineMarks);
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void GpuEditorView::ClearDiffLines() {
    if (diffLines_.empty()) return;
    diffLines_.clear();
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void GpuEditorView::UpdateMetrics() {
    UINT dpi = hwnd_ ? GetDpiForWindow(hwnd_) : 96;
    float px = kBaseFontPt * (zoomPercent_ / 100.0f) * (static_cast<float>(dpi) / 72.0f);
    if (!textFmt_) {
        textFmt_ = MakeTextFormat(fontFamily_.c_str(), px);
        if (textFmt_) {
            textFmt_->SetWordWrapping(wordWrap_ ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
        }
    }
    lineH_ = std::ceil(px * 1.38f);
    charW_ = std::max(4.0f, px * 0.55f);
}

void GpuEditorView::RebuildSyntax() {
    spans_.clear();
    spansVersion_ = buf_.Version();
    spansMode_ = syntax_;
    spansDirty_ = false;
    if (syntax_ != SyntaxMode::PlainText && buf_.Length() > 0) {
        if (buf_.Length() > 256 * 1024) {
            spansDirty_ = true;
            return;
        }
        std::wstring all = buf_.GetAllText();
        spans_ = TokenizeText(all, syntax_);
    }
}

void GpuEditorView::ClearLayouts() {
    for (auto& kv : layouts_) {
        if (kv.second.layout) kv.second.layout->Release();
    }
    layouts_.clear();
}

void GpuEditorView::DiscardResources() {
    ClearLayouts();
    for (auto*& b : tokenBrushes_) {
        if (b) { b->Release(); b = nullptr; }
    }
    if (textFmt_) { textFmt_->Release(); textFmt_ = nullptr; }
    target_.Discard();
}

bool GpuEditorView::EnsureBrushes() {
    if (!target_.rt) return false;
    if (tokenBrushes_[0]) return true;
    for (int t = 0; t <= static_cast<int>(SyntaxToken::Operator); ++t) {
        COLORREF c = GetTokenColor(palette_, static_cast<SyntaxToken>(t));
        if (FAILED(target_.rt->CreateSolidColorBrush(ToD2DColor(c), &tokenBrushes_[t]))) {
            return false;
        }
    }
    return true;
}

GpuEditorView::LayoutEntry* GpuEditorView::GetLineEntry(int line) {
    if (!gDWriteFactory) return nullptr;
    if (!textFmt_) UpdateMetrics();
    if (!textFmt_) return nullptr;

    RECT rc{};
    if (hwnd_) GetClientRect(hwnd_, &rc);
    float maxW = wordWrap_ ? std::max(40.0f, static_cast<float>(rc.right) - kLeftPad * 2.0f) : 100000.0f;
    uint64_t ver = buf_.LineVersion(line) ^ (syntaxEpoch_ << 32);

    auto it = layouts_.find(line);
    if (it != layouts_.end() && it->second.version == ver && std::abs(it->second.maxWidth - maxW) < 0.5f) {
        return &it->second;
    }

    if (layouts_.size() > 256) ClearLayouts();

    std::wstring text;
    buf_.GetLine(line, text);
    std::vector<ColorMatch> colors;
    if (colorSwatches_) {
        FindColorsInLine(text, colors);
    }

    const std::wstring* renderText = &text;
    std::wstring dispText;
    if (!colors.empty()) {
        dispText.reserve(text.size() + colors.size() * kSwatchSlotCols);
        int prev = 0;
        for (const auto& cm : colors) {
            dispText.append(text, prev, cm.start - prev);
            dispText.append(L"  ");
            prev = cm.start;
        }
        dispText.append(text, prev, text.size() - prev);
        renderText = &dispText;
    }

    IDWriteTextLayout* layout = nullptr;
    if (FAILED(gDWriteFactory->CreateTextLayout(renderText->c_str(), static_cast<UINT32>(renderText->size()),
                                                textFmt_, maxW, lineH_, &layout))) {
        return nullptr;
    }

    if (syntax_ != SyntaxMode::PlainText && !text.empty()) {
        if (!spansDirty_ && !spans_.empty()) {
            int lineStart = buf_.LineStart(line);
            int lineEnd = lineStart + static_cast<int>(text.size());
            auto sit = std::lower_bound(spans_.begin(), spans_.end(), lineStart,
                                        [](const SyntaxSpan& sp, int v) { return sp.start + sp.length <= v; });
            for (; sit != spans_.end(); ++sit) {
                if (sit->start >= lineEnd) break;
                int s = std::max(sit->start, lineStart) - lineStart;
                int e = std::min(sit->start + sit->length, lineEnd) - lineStart;
                if (s >= e) continue;
                int ds = BufToDisp(colors, s);
                int de = BufToDisp(colors, e);
                int ti = static_cast<int>(sit->type);
                if (ti >= 0 && ti <= static_cast<int>(SyntaxToken::Operator) && tokenBrushes_[ti] && ds < de) {
                    DWRITE_TEXT_RANGE tr{static_cast<UINT32>(ds), static_cast<UINT32>(de - ds)};
                    layout->SetDrawingEffect(tokenBrushes_[ti], tr);
                }
            }
        } else if (spansDirty_) {
            auto lineSpans = TokenizeText(text, syntax_);
            for (const auto& sp : lineSpans) {
                int ds = BufToDisp(colors, sp.start);
                int de = BufToDisp(colors, sp.start + sp.length);
                int ti = static_cast<int>(sp.type);
                if (ti >= 0 && ti <= static_cast<int>(SyntaxToken::Operator) && tokenBrushes_[ti] && ds < de) {
                    DWRITE_TEXT_RANGE tr{static_cast<UINT32>(ds), static_cast<UINT32>(de - ds)};
                    layout->SetDrawingEffect(tokenBrushes_[ti], tr);
                }
            }
        }
    }

    auto& entry = layouts_[line];
    if (entry.layout) entry.layout->Release();
    entry.version = ver;
    entry.maxWidth = maxW;
    entry.layout = layout;
    entry.colors = std::move(colors);
    return &entry;
}

float GpuEditorView::MaxScrollY() const noexcept {
    RECT rc{};
    if (hwnd_) GetClientRect(hwnd_, &rc);
    float totalH = static_cast<float>(buf_.LineCount()) * lineH_ + lineH_ * 2.0f;
    return std::max(0.0f, totalH - static_cast<float>(rc.bottom));
}

float GpuEditorView::MaxScrollX() const noexcept {
    if (wordWrap_) return 0.0f;
    RECT rc{};
    if (hwnd_) GetClientRect(hwnd_, &rc);
    float totalW = static_cast<float>(maxLineCols_) * charW_ + kLeftPad * 4.0f;
    return std::max(0.0f, totalW - static_cast<float>(rc.right));
}

int GpuEditorView::FirstVisibleLine() const noexcept {
    return std::clamp(static_cast<int>(scrollY_ / std::max(1.0f, lineH_)), 0, std::max(0, buf_.LineCount() - 1));
}

int GpuEditorView::VisibleLineCount() const noexcept {
    RECT rc{};
    if (hwnd_) GetClientRect(hwnd_, &rc);
    return std::max(1, static_cast<int>(std::ceil(static_cast<float>(rc.bottom) / std::max(1.0f, lineH_))));
}

void GpuEditorView::SetScrollY(float y, bool immediate) {
    y = std::clamp(y, 0.0f, MaxScrollY());
    targetScrollY_ = y;
    if (immediate) {
        if (hwnd_) KillTimer(hwnd_, IDT_SMOOTH_SCROLL);
        scrollY_ = y;
    } else if (hwnd_) {
        QueryPerformanceCounter(&lastScrollTick_);
        SetTimer(hwnd_, IDT_SMOOTH_SCROLL, 8, nullptr);
    }
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
    if (onScroll) onScroll();
}

void GpuEditorView::SetScrollX(float x) {
    scrollX_ = std::clamp(x, 0.0f, MaxScrollX());
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
    if (onScroll) onScroll();
}

void GpuEditorView::EnsureCaretVisible() {
    RECT rc{};
    if (!hwnd_) return;
    GetClientRect(hwnd_, &rc);
    int line = buf_.LineFromOffset(caret_);
    float y = static_cast<float>(line) * lineH_;
    if (y < scrollY_) SetScrollY(y, true);
    else if (y + lineH_ > scrollY_ + rc.bottom) SetScrollY(y + lineH_ - rc.bottom, true);

    if (!wordWrap_) {
        int col = caret_ - buf_.LineStart(line);
        float x = kLeftPad + static_cast<float>(col) * charW_;
        if (x - scrollX_ < kLeftPad) SetScrollX(std::max(0.0f, x - kLeftPad * 2.0f));
        else if (x - scrollX_ > rc.right - kLeftPad) SetScrollX(x - rc.right + kLeftPad * 4.0f);
    }
}

void GpuEditorView::SetSelection(int anchor, int caret, bool ensureVisible) {
    int len = buf_.Length();
    int newAnchor = std::clamp(anchor, 0, len);
    int newCaret = std::clamp(caret, 0, len);
    if (newAnchor == anchor_ && newCaret == caret_) {
        if (ensureVisible) EnsureCaretVisible();
        return;
    }
    anchor_ = newAnchor;
    caret_ = newCaret;
    if (!dragging_) ResetCaretBlink();
    if (ensureVisible) EnsureCaretVisible();
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
    if (onSelection) onSelection();
}

void GpuEditorView::SelectAll() {
    SetSelection(0, buf_.Length(), false);
}

bool GpuEditorView::CopySelection() const {
    int s = std::min(anchor_, caret_);
    int e = std::max(anchor_, caret_);
    if (s == e || !hwnd_) return false;
    std::wstring text = buf_.GetRange(s, e - s);
    if (!OpenClipboard(hwnd_)) return false;
    EmptyClipboard();
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, (text.size() + 1) * sizeof(wchar_t));
    if (hg) {
        void* p = GlobalLock(hg);
        std::memcpy(p, text.c_str(), (text.size() + 1) * sizeof(wchar_t));
        GlobalUnlock(hg);
        SetClipboardData(CF_UNICODETEXT, hg);
    }
    CloseClipboard();
    return hg != nullptr;
}

int GpuEditorView::OffsetFromPoint(float x, float y) {
    int line = std::clamp(static_cast<int>((y + scrollY_) / std::max(1.0f, lineH_)), 0, buf_.LineCount() - 1);
    LayoutEntry* entry = GetLineEntry(line);
    if (!entry || !entry->layout) return buf_.LineStart(line);

    BOOL trailing = FALSE, inside = FALSE;
    DWRITE_HIT_TEST_METRICS htm{};
    entry->layout->HitTestPoint(x - kLeftPad + scrollX_, 0.0f, &trailing, &inside, &htm);
    int dispCol = static_cast<int>(htm.textPosition) + (trailing ? 1 : 0);
    int col = DispToBuf(entry->colors, dispCol);
    return buf_.OffsetFromLineCol(line, col);
}

void GpuEditorView::DrawRangeRects(IDWriteTextLayout* layout, const std::vector<ColorMatch>& colors,
                                   int lineStart, int lineLen,
                                   int rStart, int rEnd, float originX, float originY,
                                   COLORREF color, float alpha, bool isSelection) {
    int s = std::max(rStart, lineStart) - lineStart;
    int e = std::min(rEnd, lineStart + lineLen) - lineStart;
    bool hasNewline = isSelection && (rEnd > lineStart + lineLen) && (rStart <= lineStart + lineLen);
    if (s >= e) {
        if (hasNewline) {
            target_.Fill(D2D1::RectF(originX, originY, originX + charW_ * 0.75f, originY + lineH_), color, alpha);
        }
        return;
    }
    int ds = BufToDisp(colors, s);
    int de = BufToDisp(colors, e);
    if (ds >= de) return;
    DWRITE_HIT_TEST_METRICS metrics[8]{};
    UINT32 count = 0;
    layout->HitTestTextRange(static_cast<UINT32>(ds), static_cast<UINT32>(de - ds),
                             originX, originY, metrics, 8, &count);
    UINT32 n = std::min<UINT32>(count, 8);
    bool singleLine = isSelection && !hasNewline && (rStart >= lineStart);
    for (UINT32 i = 0; i < n; ++i) {
        float left = metrics[i].left;
        float right = metrics[i].left + metrics[i].width;
        float top = isSelection ? originY : metrics[i].top;
        float bottom = isSelection ? (originY + lineH_) : (metrics[i].top + metrics[i].height);
        if (hasNewline && i + 1 == n) right += charW_ * 0.65f;
        D2D1_RECT_F rc = D2D1::RectF(left, top, right, bottom);
        if (singleLine && n == 1) {
            target_.FillRound(D2D1::RoundedRect(rc, 3.0f, 3.0f), color, alpha);
        } else {
            target_.Fill(rc, color, alpha);
        }
    }
}

void GpuEditorView::OnPaint() {
    PAINTSTRUCT ps{};
    BeginPaint(hwnd_, &ps);
    RECT rc{};
    GetClientRect(hwnd_, &rc);

    if (target_.Ensure(hwnd_) && EnsureBrushes()) {
        if (!textFmt_) UpdateMetrics();
        target_.rt->BeginDraw();
        target_.rt->Clear(ToD2DColor(palette_.editorBg));

        int firstLine = FirstVisibleLine();
        int lastLine = std::min(buf_.LineCount() - 1, firstLine + VisibleLineCount() + 1);
        int selS = std::min(anchor_, caret_);
        int selE = std::max(anchor_, caret_);
        int caretLine = buf_.LineFromOffset(caret_);

        // Active line highlight
        if (caretLine >= firstLine && caretLine <= lastLine) {
            float ay = static_cast<float>(caretLine) * lineH_ - scrollY_;
            target_.Fill(D2D1::RectF(0.0f, ay, static_cast<float>(rc.right), ay + lineH_),
                         palette_.isDark ? RGB(255, 255, 255) : RGB(0, 0, 0),
                         palette_.isDark ? 0.04f : 0.03f);
        }

        COLORREF selCol = palette_.isDark ? RGB(38, 102, 128) : RGB(173, 214, 255);
        COLORREF activeMatchCol = palette_.isDark ? RGB(74, 114, 88) : RGB(255, 210, 90);
        COLORREF otherMatchCol  = palette_.isDark ? RGB(54, 114, 146) : RGB(185, 222, 255);
        COLORREF wordOccCol     = palette_.isDark ? RGB(78, 92, 118) : RGB(190, 215, 245);
        COLORREF bracketCol     = palette_.isDark ? RGB(105, 130, 165) : RGB(160, 195, 235);

        std::wstring caretWord;
        if (selS == selE) {
            int ws = caret_, we = caret_, blen = buf_.Length();
            while (ws > 0 && IsWordChar(buf_.CharAt(ws - 1))) --ws;
            while (we < blen && IsWordChar(buf_.CharAt(we))) ++we;
            if (we - ws >= 2) caretWord = buf_.GetRange(ws, we - ws);
        }
        int brkA = -1, brkB = -1;
        bool hasBrk = (selS == selE) && FindMatchingBracket(caret_, brkA, brkB);
        std::wstring lineText;
        swatches_.clear();

        for (int line = firstLine; line <= lastLine; ++line) {
            LayoutEntry* entry = GetLineEntry(line);
            if (!entry || !entry->layout) continue;
            IDWriteTextLayout* layout = entry->layout;
            const auto& lineColors = entry->colors;
            float ox = kLeftPad - scrollX_;
            float oy = static_cast<float>(line) * lineH_ - scrollY_;
            int ls = buf_.LineStart(line);
            int ll = buf_.LineLength(line);
            buf_.GetLine(line, lineText);

            if (line < static_cast<int>(diffLines_.size()) && diffLines_[line] != 0) {
                COLORREF dc = (diffLines_[line] == 1) ? RGB(46, 160, 67) : RGB(210, 153, 34);
                target_.Fill(D2D1::RectF(0.0f, oy, static_cast<float>(rc.right), oy + lineH_), dc, 0.16f);
            }

            // Indent guides (every 4 columns)
            {
                int indentCols = 0;
                for (wchar_t ch : lineText) {
                    if (ch == L' ') ++indentCols;
                    else if (ch == L'\t') indentCols += 4;
                    else break;
                }
                for (int col = 4; col < indentCols; col += 4) {
                    float gx = ox + static_cast<float>(col) * charW_;
                    if (gx >= 0.0f && gx <= static_cast<float>(rc.right)) {
                        target_.Fill(D2D1::RectF(gx, oy, gx + 1.0f, oy + lineH_),
                                     palette_.gutterBorder, palette_.isDark ? 0.45f : 0.55f);
                    }
                }
            }

            // Word occurrences under caret
            if (!caretWord.empty() && ll >= static_cast<int>(caretWord.size())) {
                size_t pos = 0;
                while ((pos = lineText.find(caretWord, pos)) != std::wstring::npos) {
                    bool leftOk = (pos == 0) || !IsWordChar(lineText[pos - 1]);
                    bool rightOk = (pos + caretWord.size() >= lineText.size()) || !IsWordChar(lineText[pos + caretWord.size()]);
                    if (leftOk && rightOk) {
                        int absS = ls + static_cast<int>(pos);
                        DrawRangeRects(layout, lineColors, ls, ll, absS, absS + static_cast<int>(caretWord.size()),
                                       ox, oy, wordOccCol, palette_.isDark ? 0.35f : 0.45f);
                    }
                    pos += caretWord.size();
                }
            }

            // Matching brackets
            if (hasBrk) {
                if (brkA >= ls && brkA < ls + ll) {
                    DrawRangeRects(layout, lineColors, ls, ll, brkA, brkA + 1, ox, oy, bracketCol, palette_.isDark ? 0.50f : 0.65f);
                }
                if (brkB >= ls && brkB < ls + ll) {
                    DrawRangeRects(layout, lineColors, ls, ll, brkB, brkB + 1, ox, oy, bracketCol, palette_.isDark ? 0.50f : 0.65f);
                }
            }

            // Search matches on this line
            if (!matchStarts_.empty()) {
                size_t mi = static_cast<size_t>(
                    std::lower_bound(matchStarts_.begin(), matchStarts_.end(), ls) - matchStarts_.begin());
                if (mi > 0 && matchStarts_[mi - 1] + matchLens_[mi - 1] > ls) --mi;
                for (; mi < matchStarts_.size() && matchStarts_[mi] < ls + ll; ++mi) {
                    int ms = matchStarts_[mi];
                    int me = ms + matchLens_[mi];
                    bool active = (selS == ms && selE == me);
                    DrawRangeRects(layout, lineColors, ls, ll, ms, me, ox, oy, active ? activeMatchCol : otherMatchCol, 0.85f);
                }
            }

            // Selection
            if (selS < selE && selE >= ls && selS <= ls + ll) {
                DrawRangeRects(layout, lineColors, ls, ll, selS, selE, ox, oy, selCol, 0.80f, true);
            }
            for (const auto& ec : extraCarets_) {
                int es = (std::min)(ec.anchor, ec.caret);
                int ee = (std::max)(ec.anchor, ec.caret);
                if (es < ee && ee >= ls && es <= ls + ll) {
                    DrawRangeRects(layout, lineColors, ls, ll, es, ee, ox, oy, selCol, 0.80f, true);
                }
            }

            // Text
            target_.rt->DrawTextLayout(D2D1::Point2F(ox, oy), layout, tokenBrushes_[0]);
            if (showWhitespace_ && !lineText.empty()) {
                for (int ci = 0; ci < static_cast<int>(lineText.size()); ++ci) {
                    wchar_t wch = lineText[ci];
                    if (wch != L' ' && wch != L'\t') continue;
                    int dcol = BufToDisp(lineColors, ci);
                    FLOAT wx = 0.0f, wy = 0.0f;
                    DWRITE_HIT_TEST_METRICS whtm{};
                    layout->HitTestTextPosition(static_cast<UINT32>(dcol), FALSE, &wx, &wy, &whtm);
                    float px = ox + wx;
                    float py = oy + wy + lineH_ * 0.5f;
                    if (wch == L' ') {
                        float cx = px + charW_ * 0.5f;
                        target_.Fill(D2D1::RectF(cx - 1.0f, py - 1.0f, cx + 1.0f, py + 1.0f),
                                     palette_.gutterText, 0.45f);
                    } else {
                        target_.brush->SetColor(ToD2DColor(palette_.gutterText, 0.45f));
                        target_.rt->DrawLine(D2D1::Point2F(px + 2.0f, py),
                                            D2D1::Point2F(px + charW_ * 1.5f, py), target_.brush, 1.0f);
                    }
                }
            }
            // Inline clickable color swatch squares directly in front of each color literal
            if (colorSwatches_ && !lineColors.empty()) {
                float swatchSz = std::round(lineH_ * 0.62f);
                float sy = oy + (lineH_ - swatchSz) * 0.5f;
                COLORREF borderCol = palette_.isDark ? RGB(255, 255, 255) : RGB(0, 0, 0);
                for (const auto& cm : lineColors) {
                    int slotStart = BufToDisp(lineColors, cm.start) - kSwatchSlotCols;
                    FLOAT sx0 = 0.0f, sy0 = 0.0f;
                    DWRITE_HIT_TEST_METRICS htm{};
                    layout->HitTestTextPosition(static_cast<UINT32>(slotStart), FALSE, &sx0, &sy0, &htm);
                    float sx = ox + sx0;
                    D2D1_RECT_F sRect = D2D1::RectF(sx, sy, sx + swatchSz, sy + swatchSz);
                    if (cm.alpha < 255) {
                        float half = swatchSz * 0.5f;
                        COLORREF c1 = RGB(204, 204, 204);
                        COLORREF c2 = RGB(255, 255, 255);
                        target_.Fill(D2D1::RectF(sx, sy, sx + half, sy + half), c2);
                        target_.Fill(D2D1::RectF(sx + half, sy, sx + swatchSz, sy + half), c1);
                        target_.Fill(D2D1::RectF(sx, sy + half, sx + half, sy + swatchSz), c1);
                        target_.Fill(D2D1::RectF(sx + half, sy + half, sx + swatchSz, sy + swatchSz), c2);
                        target_.Fill(sRect, cm.color, static_cast<float>(cm.alpha) / 255.0f);
                    } else {
                        target_.Fill(sRect, cm.color);
                    }
                    if (target_.brush) {
                        target_.brush->SetColor(ToD2DColor(borderCol, palette_.isDark ? 0.45f : 0.40f));
                        target_.rt->DrawRectangle(sRect, target_.brush, 1.0f);
                    }
                    swatches_.push_back({sRect, ls + cm.start, cm.len, cm});
                }
            }
        }

        // Caret
        if (caretVisible_ && GetFocus() == hwnd_) {
            auto drawCaretAt = [&](int offset) {
                int clLine = buf_.LineFromOffset(offset);
                if (clLine < firstLine || clLine > lastLine) return;
                if (LayoutEntry* ce = GetLineEntry(clLine)) {
                    int col = BufToDisp(ce->colors, offset - buf_.LineStart(clLine));
                    float cx = 0.0f, cy = 0.0f;
                    DWRITE_HIT_TEST_METRICS htm{};
                    ce->layout->HitTestTextPosition(static_cast<UINT32>(col), FALSE, &cx, &cy, &htm);
                    float x = kLeftPad - scrollX_ + cx;
                    float y = static_cast<float>(clLine) * lineH_ - scrollY_ + cy;
                    target_.Fill(D2D1::RectF(x, y + 1.0f, x + 1.5f, y + lineH_ - 1.0f), palette_.editorText);
                }
            };
            drawCaretAt(caret_);
            for (const auto& ec : extraCarets_) {
                drawCaretAt(ec.caret);
            }
        }

        if (target_.rt->EndDraw() == D2DERR_RECREATE_TARGET) {
            DiscardResources();
        }
    }
    EndPaint(hwnd_, &ps);
}

void GpuEditorView::MoveCaretHorizontal(int delta, bool extend, bool byWord) {
    int pos = caret_;
    int len = buf_.Length();
    if (byWord) {
        if (delta < 0) {
            while (pos > 0 && !IsWordChar(buf_.CharAt(pos - 1))) --pos;
            while (pos > 0 && IsWordChar(buf_.CharAt(pos - 1))) --pos;
        } else {
            while (pos < len && IsWordChar(buf_.CharAt(pos))) ++pos;
            while (pos < len && !IsWordChar(buf_.CharAt(pos))) ++pos;
        }
    } else {
        pos = std::clamp(pos + delta, 0, len);
    }
    preferredCol_ = -1;
    SetSelection(extend ? anchor_ : pos, pos, true);
}

void GpuEditorView::MoveCaretVertical(int lineDelta, bool extend) {
    int line = buf_.LineFromOffset(caret_);
    if (preferredCol_ < 0) preferredCol_ = caret_ - buf_.LineStart(line);
    int targetLine = std::clamp(line + lineDelta, 0, buf_.LineCount() - 1);
    int pos = buf_.OffsetFromLineCol(targetLine, preferredCol_);
    SetSelection(extend ? anchor_ : pos, pos, true);
}

void GpuEditorView::ResetCaretBlink() {
    caretVisible_ = true;
    if (hwnd_) SetTimer(hwnd_, IDT_CARET_BLINK, 530, nullptr);
}

LRESULT CALLBACK GpuEditorView::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    GpuEditorView* self = reinterpret_cast<GpuEditorView*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<GpuEditorView*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    }
    if (self) return self->HandleMessage(msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static bool FindUrlAtOffset(const TextBuffer& buf, int offset, std::wstring& outUrl) {
    int line = buf.LineFromOffset(offset);
    int ls = buf.LineStart(line);
    int col = offset - ls;
    std::wstring text;
    buf.GetLine(line, text);
    auto isUrlStop = [](wchar_t c) {
        return c <= L' ' || c == L'"' || c == L'\'' || c == L'<' || c == L'>' ||
               c == L'(' || c == L')' || c == L'[' || c == L']' || c == L',';
    };
    size_t pos = 0;
    while (pos < text.size()) {
        size_t h1 = text.find(L"https://", pos);
        size_t h2 = text.find(L"http://", pos);
        size_t start = (std::min)(h1, h2);
        if (start == std::wstring::npos) break;
        size_t end = start + (text[start + 4] == L's' ? 8 : 7);
        while (end < text.size() && !isUrlStop(text[end])) ++end;
        if (end > start + 8 && col >= static_cast<int>(start) && col <= static_cast<int>(end)) {
            outUrl = text.substr(start, end - start);
            return true;
        }
        pos = end;
    }
    return false;
}

LRESULT GpuEditorView::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_ERASEBKGND: {
            if (!target_.rt) {
                HDC hdc = reinterpret_cast<HDC>(wParam);
                RECT rc{};
                GetClientRect(hwnd_, &rc);
                HBRUSH br = CreateSolidBrush(palette_.editorBg);
                FillRect(hdc, &rc, br);
                DeleteObject(br);
            }
            return 1;
        }
        case WM_SIZE:
            if (wordWrap_) ClearLayouts();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        case WM_SETFOCUS:
            ResetCaretBlink();
            InvalidateRect(hwnd_, nullptr, FALSE);
            if (onFocus) onFocus();
            return 0;
        case WM_KILLFOCUS:
            KillTimer(hwnd_, IDT_CARET_BLINK);
            caretVisible_ = false;
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        case WM_TIMER:
            if (wParam == IDT_SMOOTH_SCROLL) {
                LARGE_INTEGER now{};
                QueryPerformanceCounter(&now);
                float dt = (qpcFreq_.QuadPart > 0)
                    ? std::clamp(static_cast<float>(now.QuadPart - lastScrollTick_.QuadPart) / static_cast<float>(qpcFreq_.QuadPart), 0.001f, 0.05f)
                    : 0.008f;
                lastScrollTick_ = now;
                float diff = targetScrollY_ - scrollY_;
                if (std::abs(diff) < 0.35f) {
                    scrollY_ = targetScrollY_;
                    KillTimer(hwnd_, IDT_SMOOTH_SCROLL);
                } else {
                    float factor = 1.0f - std::exp(-20.0f * dt);
                    scrollY_ += diff * factor;
                }
                InvalidateRect(hwnd_, nullptr, FALSE);
                if (onScroll) onScroll();
                return 0;
            }
            if (wParam == IDT_CARET_BLINK) {
                caretVisible_ = !caretVisible_;
                InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            if (wParam == 3) {
                KillTimer(hwnd_, 3);
                if (spansDirty_) {
                    RebuildSyntax();
                    ++syntaxEpoch_;
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    if (onSyntaxUpdated) onSyntaxUpdated();
                }
                return 0;
            }
            if (wParam == 4) {
                if (!dragging_) {
                    KillTimer(hwnd_, 4);
                    dragTimerActive_ = false;
                    return 0;
                }
                LARGE_INTEGER now{};
                QueryPerformanceCounter(&now);
                float dt = (qpcFreq_.QuadPart > 0)
                    ? std::clamp(static_cast<float>(now.QuadPart - lastDragTick_.QuadPart) / static_cast<float>(qpcFreq_.QuadPart), 0.001f, 0.05f)
                    : 0.008f;
                lastDragTick_ = now;

                POINT pt{};
                GetCursorPos(&pt);
                ScreenToClient(hwnd_, &pt);
                RECT rc{};
                GetClientRect(hwnd_, &rc);
                float dist = 0.0f;
                int dir = 0;
                if (pt.y < 0) { dist = static_cast<float>(-pt.y); dir = -1; }
                else if (pt.y > rc.bottom) { dist = static_cast<float>(pt.y - rc.bottom); dir = 1; }
                if (dir != 0) {
                    float speed = std::clamp(dist / 40.0f, 0.5f, 8.0f) * lineH_ * 24.0f * dt;
                    SetScrollY(scrollY_ + dir * speed, true);
                }
                SetSelection(anchor_, OffsetFromPoint(static_cast<float>(pt.x), static_cast<float>(pt.y)), false);
                UpdateWindow(hwnd_);
                return 0;
            }
            break;
        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            if (GetKeyState(VK_CONTROL) & 0x8000) {
                if (onZoomWheel) onZoomWheel(delta);
                return 0;
            }
            if (GetKeyState(VK_SHIFT) & 0x8000) {
                SetScrollX(scrollX_ - static_cast<float>(delta) / WHEEL_DELTA * charW_ * 6.0f);
            } else {
                SetScrollY(targetScrollY_ - static_cast<float>(delta) / WHEEL_DELTA * lineH_ * 3.0f, false);
            }
            return 0;
        }
        case WM_MOUSEHWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            SetScrollX(scrollX_ + static_cast<float>(delta) / WHEEL_DELTA * charW_ * 6.0f);
            return 0;
        }
        case WM_SETCURSOR: {
            if (LOWORD(lParam) == HTCLIENT) {
                POINT pt{};
                GetCursorPos(&pt);
                ScreenToClient(hwnd_, &pt);
                if ((GetKeyState(VK_CONTROL) & 0x8000) != 0) {
                    std::wstring url;
                    if (FindUrlAtOffset(buf_, OffsetFromPoint(static_cast<float>(pt.x), static_cast<float>(pt.y)), url)) {
                        SetCursor(LoadCursorW(nullptr, IDC_HAND));
                        return TRUE;
                    }
                }
                if (colorSwatches_ && !swatches_.empty()) {
                    for (const auto& sw : swatches_) {
                        if (pt.x >= sw.rc.left && pt.x <= sw.rc.right && pt.y >= sw.rc.top && pt.y <= sw.rc.bottom) {
                            SetCursor(LoadCursorW(nullptr, IDC_HAND));
                            return TRUE;
                        }
                    }
                }
            }
            break;
        }
        case WM_LBUTTONDOWN: {
            SetFocus(hwnd_);
            float x = static_cast<float>(static_cast<short>(LOWORD(lParam)));
            float y = static_cast<float>(static_cast<short>(HIWORD(lParam)));
            if ((GetKeyState(VK_CONTROL) & 0x8000) != 0) {
                std::wstring url;
                if (FindUrlAtOffset(buf_, OffsetFromPoint(x, y), url)) {
                    ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                    return 0;
                }
            }
            if (colorSwatches_ && !swatches_.empty()) {
                for (const auto& sw : swatches_) {
                    if (x >= sw.rc.left && x <= sw.rc.right && y >= sw.rc.top && y <= sw.rc.bottom) {
                        POINT anchor{static_cast<LONG>(sw.rc.left), static_cast<LONG>(sw.rc.top)};
                        ClientToScreen(hwnd_, &anchor);
                        int anchorH = static_cast<int>(sw.rc.bottom - sw.rc.top);
                        bool hasAlpha = ColorHasAlpha(sw.match.fmt);
                        COLORREF newRgb = sw.match.color;
                        int newAlpha = sw.match.alpha;
                        if (ColorPickerPopup::Pick(hwnd_, anchor, anchorH, palette_, sw.match.color,
                                                   sw.match.alpha, hasAlpha, newRgb, newAlpha)) {
                            std::wstring repl = FormatColorLiteral(newRgb, newAlpha, sw.match);
                            buf_.Replace(sw.absStart, sw.absLen, repl, caret_, sw.absStart + static_cast<int>(repl.size()), false);
                            OnBufferMutated(sw.absStart + static_cast<int>(repl.size()));
                        }
                        return 0;
                    }
                }
            }
            int pos = OffsetFromPoint(x, y);
            uint64_t now = GetTickCount64();
            if (now - lastClickMs_ <= GetDoubleClickTime()) ++clickCount_;
            else clickCount_ = 1;
            lastClickMs_ = now;

            if ((GetKeyState(VK_MENU) & 0x8000) != 0) {
                auto it = std::find_if(extraCarets_.begin(), extraCarets_.end(),
                                       [pos](const CaretRange& r) { return r.caret == pos; });
                if (it != extraCarets_.end()) {
                    extraCarets_.erase(it);
                } else if (pos != caret_) {
                    extraCarets_.push_back({pos, pos});
                }
                InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            extraCarets_.clear();
            if (clickCount_ == 3) {
                int line = buf_.LineFromOffset(pos);
                SetSelection(buf_.LineStart(line), buf_.LineStart(line) + buf_.LineLength(line), false);
            } else {
                bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
                SetSelection(shift ? anchor_ : pos, pos, false);
                dragging_ = true;
                SetCapture(hwnd_);
            }
            return 0;
        }
        case WM_LBUTTONDBLCLK: {
            float x = static_cast<float>(static_cast<short>(LOWORD(lParam)));
            float y = static_cast<float>(static_cast<short>(HIWORD(lParam)));
            int pos = OffsetFromPoint(x, y);
            int s = pos, e = pos, len = buf_.Length();
            while (s > 0 && IsWordChar(buf_.CharAt(s - 1))) --s;
            while (e < len && IsWordChar(buf_.CharAt(e))) ++e;
            SetSelection(s, e, false);
            return 0;
        }
        case WM_MOUSEMOVE:
            if (dragging_ && (wParam & MK_LBUTTON)) {
                float x = static_cast<float>(static_cast<short>(LOWORD(lParam)));
                float y = static_cast<float>(static_cast<short>(HIWORD(lParam)));
                RECT rc{};
                GetClientRect(hwnd_, &rc);
                if (y < 0.0f || y > static_cast<float>(rc.bottom)) {
                    if (!dragTimerActive_) {
                        dragTimerActive_ = true;
                        QueryPerformanceCounter(&lastDragTick_);
                        SetTimer(hwnd_, 4, 8, nullptr);
                    }
                } else if (dragTimerActive_) {
                    dragTimerActive_ = false;
                    KillTimer(hwnd_, 4);
                }
                int oldA = anchor_, oldC = caret_;
                SetSelection(anchor_, OffsetFromPoint(x, y), false);
                if (anchor_ != oldA || caret_ != oldC) {
                    UpdateWindow(hwnd_);
                }
            }
            return 0;
        case WM_LBUTTONUP:
        case WM_CAPTURECHANGED:
            dragging_ = false;
            dragTimerActive_ = false;
            KillTimer(hwnd_, 4);
            if (msg == WM_LBUTTONUP) ReleaseCapture();
            return 0;
        case WM_RBUTTONUP: {
            SetFocus(hwnd_);
            float x = static_cast<float>(static_cast<short>(LOWORD(lParam)));
            float y = static_cast<float>(static_cast<short>(HIWORD(lParam)));
            int pos = OffsetFromPoint(x, y);
            int selS = (std::min)(anchor_, caret_);
            int selE = (std::max)(anchor_, caret_);
            if (pos < selS || pos > selE) {
                SetSelection(pos, pos, false);
            }
            if (onContextMenu) {
                POINT pt{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
                ClientToScreen(hwnd_, &pt);
                onContextMenu(pt);
            }
            return 0;
        }
        case WM_CONTEXTMENU: {
            if (lParam == -1 && onContextMenu) {
                int line = buf_.LineFromOffset(caret_);
                LayoutEntry* ce = GetLineEntry(line);
                float cx = kLeftPad - scrollX_;
                float cy = static_cast<float>(line) * lineH_ - scrollY_ + lineH_;
                if (ce && ce->layout) {
                    UINT32 col = static_cast<UINT32>(BufToDisp(ce->colors, caret_ - buf_.LineStart(line)));
                    FLOAT hx = 0.0f, hy = 0.0f;
                    DWRITE_HIT_TEST_METRICS htm{};
                    ce->layout->HitTestTextPosition(col, FALSE, &hx, &hy, &htm);
                    cx = kLeftPad - scrollX_ + hx;
                }
                POINT pt{static_cast<LONG>(cx), static_cast<LONG>(cy)};
                ClientToScreen(hwnd_, &pt);
                onContextMenu(pt);
                return 0;
            }
            break;
        }
        case WM_CHAR: {
            wchar_t ch = static_cast<wchar_t>(wParam);
            if (ch >= 0x20 && ch != 0x7F && !(GetKeyState(VK_CONTROL) & 0x8000)) {
                auto closingFor = [](wchar_t c) -> wchar_t {
                    switch (c) {
                        case L'(': return L')';
                        case L'[': return L']';
                        case L'{': return L'}';
                        case L'"': return L'"';
                        case L'\'': return L'\'';
                        default: return 0;
                    }
                };
                wchar_t closeCh = closingFor(ch);
                if (anchor_ != caret_ && closeCh != 0) {
                    int s = (std::min)(anchor_, caret_);
                    int e = (std::max)(anchor_, caret_);
                    std::wstring wrapped;
                    wrapped.reserve(static_cast<size_t>(e - s) + 2);
                    wrapped.push_back(ch);
                    wrapped += buf_.GetRange(s, e - s);
                    wrapped.push_back(closeCh);
                    buf_.Replace(s, e - s, wrapped, caret_, s + static_cast<int>(wrapped.size()) - 1, false);
                    OnBufferMutated(s + static_cast<int>(wrapped.size()) - 1);
                    SetSelection(s + 1, s + static_cast<int>(wrapped.size()) - 1, true);
                    return 0;
                }
                if (anchor_ == caret_ && (ch == L')' || ch == L']' || ch == L'}' || ch == L'"' || ch == L'\'')) {
                    if (caret_ < buf_.Length() && buf_.CharAt(caret_) == ch) {
                        SetSelection(caret_ + 1, caret_ + 1, true);
                        return 0;
                    }
                }
                if (anchor_ == caret_ && closeCh != 0) {
                    wchar_t next = (caret_ < buf_.Length()) ? buf_.CharAt(caret_) : L'\n';
                    if (next == L'\n' || next == L' ' || next == L'\t' || next == L')' || next == L']' || next == L'}' || next == L',' || next == L';') {
                        wchar_t pair[2]{ch, closeCh};
                        buf_.Replace(caret_, 0, std::wstring_view(pair, 2), caret_, caret_ + 1, false);
                        OnBufferMutated(caret_ + 1);
                        return 0;
                    }
                }
                InsertText(std::wstring_view(&ch, 1), true);
                return 0;
            }
            break;
        }
        case WM_KEYDOWN: {
            bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            switch (wParam) {
                case VK_LEFT:  MoveCaretHorizontal(-1, shift, ctrl); return 0;
                case VK_RIGHT: MoveCaretHorizontal(1, shift, ctrl); return 0;
                case VK_UP:    MoveCaretVertical(-1, shift); return 0;
                case VK_DOWN:  MoveCaretVertical(1, shift); return 0;
                case VK_PRIOR: MoveCaretVertical(-VisibleLineCount(), shift); return 0;
                case VK_NEXT:  MoveCaretVertical(VisibleLineCount(), shift); return 0;
                case VK_HOME: {
                    int pos = ctrl ? 0 : buf_.LineStart(buf_.LineFromOffset(caret_));
                    SetSelection(shift ? anchor_ : pos, pos, true);
                    return 0;
                }
                case VK_END: {
                    int line = buf_.LineFromOffset(caret_);
                    int pos = ctrl ? buf_.Length() : (buf_.LineStart(line) + buf_.LineLength(line));
                    SetSelection(shift ? anchor_ : pos, pos, true);
                    return 0;
                }
                case VK_RETURN: HandleAutoIndent(); return 0;
                case VK_TAB:
                    if (anchor_ != caret_ || shift) IndentSelection(shift);
                    else InsertText(useSpaces_ ? (tabSize_ == 2 ? L"  " : L"    ") : L"\t", false);
                    return 0;
                case VK_BACK:   Backspace(ctrl); return 0;
                case VK_DELETE: DeleteForward(ctrl); return 0;
                case VK_ESCAPE:
                    if (!extraCarets_.empty()) {
                        ClearExtraCarets();
                        return 0;
                    }
                    if (onEscape) onEscape();
                    return 0;
                case 'A': if (ctrl) { SelectAll(); return 0; } break;
                case 'C': if (ctrl) { CopySelection(); return 0; } break;
                case 'D': if (ctrl && !shift) { DuplicateLine(); return 0; } break;
                case 'K': if (ctrl && shift) { DeleteLines(); return 0; } break;
                case 'L':
                    if (ctrl && !shift) {
                        int s = (std::min)(anchor_, caret_);
                        int e = (std::max)(anchor_, caret_);
                        int line = buf_.LineFromOffset(e);
                        if (s == e) {
                            int ls = buf_.LineStart(line);
                            int le = (line + 1 < buf_.LineCount()) ? buf_.LineStart(line + 1) : buf_.Length();
                            SetSelection(ls, le, true);
                        } else {
                            int ls = buf_.LineStart(buf_.LineFromOffset(s));
                            int nextLine = (e > buf_.LineStart(line) || e == ls) ? (line + 1) : line;
                            int le = (nextLine < buf_.LineCount()) ? buf_.LineStart(nextLine) : buf_.Length();
                            SetSelection(ls, le, true);
                        }
                        return 0;
                    }
                    break;
                case 'X': if (ctrl) { CutSelection(); return 0; } break;
                case 'V': if (ctrl) { PasteClipboard(); return 0; } break;
                case 'Z': if (ctrl && shift) { Redo(); return 0; } if (ctrl) { Undo(); return 0; } break;
                case 'Y': if (ctrl) { Redo(); return 0; } break;
            }
            break;
        }
        case WM_SYSKEYDOWN: {
            bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
            if (alt && wParam == VK_UP)   { MoveLines(-1); return 0; }
            if (alt && wParam == VK_DOWN) { MoveLines(1); return 0; }
            break;
        }
        case WM_PAINT:
            OnPaint();
            return 0;
        case WM_DESTROY:
            DiscardResources();
            return 0;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

void GpuEditorView::GetCursorLineCol(int& line1Based, int& col1Based) const {
    int line = buf_.LineFromOffset(caret_);
    line1Based = line + 1;
    col1Based = (caret_ - buf_.LineStart(line)) + 1;
}

std::wstring GpuEditorView::GetSelectedText() const {
    int s = (std::min)(anchor_, caret_);
    int e = (std::max)(anchor_, caret_);
    if (s == e) return {};
    return buf_.GetRange(s, e - s);
}

void GpuEditorView::OnBufferMutated(int newCaret, bool ensureVisible) {
    int n = buf_.Length();
    newCaret = (std::max)(0, (std::min)(newCaret, n));
    anchor_ = caret_ = newCaret;
    preferredCol_ = -1;
    maxLineCols_ = (std::max)(maxLineCols_, buf_.LineLength(buf_.LineFromOffset(newCaret)));
    spansDirty_ = true;
    if (hwnd_) SetTimer(hwnd_, 3, 80, nullptr);
    ResetCaretBlink();
    if (ensureVisible) EnsureCaretVisible();
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
    if (onTextChanged) onTextChanged();
    if (onSelection) onSelection();
}

void GpuEditorView::ClearExtraCarets() {
    if (extraCarets_.empty()) return;
    extraCarets_.clear();
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void GpuEditorView::SelectNextOccurrence() {
    std::wstring needle;
    if (anchor_ != caret_) {
        int s = (std::min)(anchor_, caret_);
        int e = (std::max)(anchor_, caret_);
        needle = buf_.GetRange(s, e - s);
    } else {
        int len = buf_.Length();
        int s = caret_, e = caret_;
        while (s > 0 && IsWordChar(buf_.CharAt(s - 1))) --s;
        while (e < len && IsWordChar(buf_.CharAt(e))) ++e;
        if (s == e) return;
        SetSelection(s, e, true);
        return;
    }
    if (needle.empty()) return;

    int searchFrom = (std::max)(anchor_, caret_);
    for (const auto& ec : extraCarets_) {
        searchFrom = (std::max)(searchFrom, (std::max)(ec.anchor, ec.caret));
    }

    std::wstring all = buf_.GetAllText();
    size_t pos = all.find(needle, static_cast<size_t>(searchFrom));
    if (pos == std::wstring::npos) {
        pos = all.find(needle, 0);
    }
    if (pos == std::wstring::npos) return;
    int ns = static_cast<int>(pos);
    int ne = ns + static_cast<int>(needle.size());
    if (ns == (std::min)(anchor_, caret_) && ne == (std::max)(anchor_, caret_)) return;
    for (const auto& ec : extraCarets_) {
        if ((std::min)(ec.anchor, ec.caret) == ns && (std::max)(ec.anchor, ec.caret) == ne) return;
    }
    extraCarets_.push_back({ns, ne});
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void GpuEditorView::InsertText(std::wstring_view text, bool allowCoalesce) {
    if (!extraCarets_.empty()) {
        struct Item { int s, e; bool primary; size_t idx; };
        std::vector<Item> items;
        items.reserve(1 + extraCarets_.size());
        items.push_back({(std::min)(anchor_, caret_), (std::max)(anchor_, caret_), true, 0});
        for (size_t i = 0; i < extraCarets_.size(); ++i) {
            items.push_back({(std::min)(extraCarets_[i].anchor, extraCarets_[i].caret),
                             (std::max)(extraCarets_[i].anchor, extraCarets_[i].caret), false, i});
        }
        std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.s > b.s; });
        int insLen = static_cast<int>(text.size());
        for (const auto& it : items) {
            buf_.Replace(it.s, it.e - it.s, text, caret_, it.s + insLen, false);
            int delta = insLen - (it.e - it.s);
            auto shift = [&](int& v) { if (v > it.s) v += delta; };
            if (!it.primary) {
                shift(anchor_); shift(caret_);
                extraCarets_[it.idx] = {it.s + insLen, it.s + insLen};
            } else {
                anchor_ = caret_ = it.s + insLen;
            }
            for (size_t j = 0; j < extraCarets_.size(); ++j) {
                if (!it.primary && j == it.idx) continue;
                if (extraCarets_[j].anchor > it.s) extraCarets_[j].anchor += delta;
                if (extraCarets_[j].caret > it.s) extraCarets_[j].caret += delta;
            }
        }
        OnBufferMutated(caret_);
        return;
    }
    int s = (std::min)(anchor_, caret_);
    int e = (std::max)(anchor_, caret_);
    int oldCaret = caret_;
    buf_.Replace(s, e - s, text, oldCaret, s + static_cast<int>(text.size()), allowCoalesce && s == e);
    OnBufferMutated(s + static_cast<int>(text.size()));
}

void GpuEditorView::Backspace(bool byWord) {
    if (!extraCarets_.empty()) {
        struct Item { int s, e; bool primary; size_t idx; };
        std::vector<Item> items;
        items.reserve(1 + extraCarets_.size());
        auto makeRange = [&](int a, int c, bool prim, size_t idx) {
            int s = (std::min)(a, c), e = (std::max)(a, c);
            if (s == e && s > 0) --s;
            items.push_back({s, e, prim, idx});
        };
        makeRange(anchor_, caret_, true, 0);
        for (size_t i = 0; i < extraCarets_.size(); ++i) {
            makeRange(extraCarets_[i].anchor, extraCarets_[i].caret, false, i);
        }
        std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.s > b.s; });
        for (const auto& it : items) {
            if (it.s < it.e) {
                buf_.Replace(it.s, it.e - it.s, L"", caret_, it.s, false);
                int delta = -(it.e - it.s);
                if (!it.primary) {
                    if (anchor_ > it.s) anchor_ += delta;
                    if (caret_ > it.s) caret_ += delta;
                    extraCarets_[it.idx] = {it.s, it.s};
                } else {
                    anchor_ = caret_ = it.s;
                }
                for (size_t j = 0; j < extraCarets_.size(); ++j) {
                    if (!it.primary && j == it.idx) continue;
                    if (extraCarets_[j].anchor > it.s) extraCarets_[j].anchor += delta;
                    if (extraCarets_[j].caret > it.s) extraCarets_[j].caret += delta;
                }
            }
        }
        OnBufferMutated(caret_);
        return;
    }
    int s = (std::min)(anchor_, caret_);
    int e = (std::max)(anchor_, caret_);
    if (s != e) {
        buf_.Replace(s, e - s, L"", caret_, s, false);
        OnBufferMutated(s);
        return;
    }
    if (caret_ <= 0) return;
    if (!byWord && caret_ < buf_.Length()) {
        wchar_t prev = buf_.CharAt(caret_ - 1);
        wchar_t next = buf_.CharAt(caret_);
        bool isPair = (prev == L'(' && next == L')') || (prev == L'[' && next == L']') ||
                      (prev == L'{' && next == L'}') || (prev == L'"' && next == L'"') ||
                      (prev == L'\'' && next == L'\'');
        if (isPair) {
            buf_.Replace(caret_ - 1, 2, L"", caret_, caret_ - 1, false);
            OnBufferMutated(caret_ - 1);
            return;
        }
    }
    int delStart = caret_ - 1;
    if (byWord) {
        while (delStart > 0 && !IsWordChar(buf_.CharAt(delStart - 1))) --delStart;
        while (delStart > 0 && IsWordChar(buf_.CharAt(delStart - 1))) --delStart;
    }
    buf_.Replace(delStart, caret_ - delStart, L"", caret_, delStart, false);
    OnBufferMutated(delStart);
}

void GpuEditorView::DeleteForward(bool byWord) {
    int s = (std::min)(anchor_, caret_);
    int e = (std::max)(anchor_, caret_);
    if (s != e) {
        buf_.Replace(s, e - s, L"", caret_, s, false);
        OnBufferMutated(s);
        return;
    }
    int len = buf_.Length();
    if (caret_ >= len) return;
    int delEnd = caret_ + 1;
    if (byWord) {
        while (delEnd < len && IsWordChar(buf_.CharAt(delEnd))) ++delEnd;
        while (delEnd < len && !IsWordChar(buf_.CharAt(delEnd))) ++delEnd;
    }
    buf_.Replace(caret_, delEnd - caret_, L"", caret_, caret_, false);
    OnBufferMutated(caret_);
}

bool GpuEditorView::CutSelection() {
    if (anchor_ == caret_) return false;
    if (!CopySelection()) return false;
    int s = (std::min)(anchor_, caret_);
    int e = (std::max)(anchor_, caret_);
    buf_.Replace(s, e - s, L"", caret_, s, false);
    OnBufferMutated(s);
    return true;
}

bool GpuEditorView::PasteClipboard() {
    if (!OpenClipboard(hwnd_)) return false;
    HANDLE hData = GetClipboardData(CF_UNICODETEXT);
    std::wstring text;
    if (hData) {
        if (const wchar_t* p = static_cast<const wchar_t*>(GlobalLock(hData))) {
            text = p;
            GlobalUnlock(hData);
        }
    }
    CloseClipboard();
    if (text.empty()) return false;
    InsertText(text, false);
    return true;
}

bool GpuEditorView::Undo() {
    int newCaret = caret_;
    if (!buf_.Undo(newCaret)) return false;
    OnBufferMutated(newCaret);
    return true;
}

bool GpuEditorView::Redo() {
    int newCaret = caret_;
    if (!buf_.Redo(newCaret)) return false;
    OnBufferMutated(newCaret);
    return true;
}

void GpuEditorView::IndentSelection(bool unindent) {
    int s = (std::min)(anchor_, caret_);
    int e = (std::max)(anchor_, caret_);
    int firstLine = buf_.LineFromOffset(s);
    int lastLine = buf_.LineFromOffset(e);
    if (lastLine > firstLine && e == buf_.LineStart(lastLine)) --lastLine;

    buf_.BeginGroup();
    int totalDelta = 0;
    for (int ln = firstLine; ln <= lastLine; ++ln) {
        int ls = buf_.LineStart(ln);
        if (!unindent) {
            buf_.Replace(ls, 0, L"    ", ls, ls + 4, false);
            totalDelta += 4;
        } else {
            int llen = buf_.LineLength(ln);
            int remove = 0;
            if (llen > 0 && buf_.CharAt(ls) == L'\t') {
                remove = 1;
            } else {
                while (remove < 4 && remove < llen && buf_.CharAt(ls + remove) == L' ')
                    ++remove;
            }
            if (remove > 0) {
                buf_.Replace(ls, remove, L"", ls, ls, false);
                totalDelta -= remove;
            }
        }
    }
    buf_.EndGroup();

    int newS = buf_.LineStart(firstLine);
    int newE = buf_.LineStart(lastLine) + buf_.LineLength(lastLine);
    OnBufferMutated(newE);
    SetSelection(newS, newE, true);
    (void)totalDelta;
}

void GpuEditorView::HandleAutoIndent() {
    int s = (std::min)(anchor_, caret_);
    int line = buf_.LineFromOffset(s);
    std::wstring lineText;
    buf_.GetLine(line, lineText);
    int col = s - buf_.LineStart(line);

    std::wstring indent;
    for (int i = 0; i < col && i < static_cast<int>(lineText.size()); ++i) {
        if (lineText[i] == L' ' || lineText[i] == L'\t') indent += lineText[i];
        else break;
    }

    bool extraIndent = false;
    for (int i = col - 1; i >= 0 && i < static_cast<int>(lineText.size()); --i) {
        wchar_t ch = lineText[i];
        if (ch == L' ' || ch == L'\t') continue;
        if (ch == L':' && syntax_ == SyntaxMode::Python) extraIndent = true;
        else if (ch == L'{' && SyntaxUsesBraces(syntax_)) extraIndent = true;
        break;
    }
    if (extraIndent) indent += L"    ";

    std::wstring ins = L"\n" + indent;
    InsertText(ins, false);
}

void GpuEditorView::ToggleComment() {
    const wchar_t* prefix = GetLineCommentPrefix(syntax_);
    if (!prefix) return;
    std::wstring pfx(prefix);
    std::wstring pfxSpace = pfx + L" ";

    int s = (std::min)(anchor_, caret_);
    int e = (std::max)(anchor_, caret_);
    int firstLine = buf_.LineFromOffset(s);
    int lastLine = buf_.LineFromOffset(e);
    if (lastLine > firstLine && e == buf_.LineStart(lastLine)) --lastLine;

    bool allCommented = true;
    for (int ln = firstLine; ln <= lastLine; ++ln) {
        std::wstring lt;
        buf_.GetLine(ln, lt);
        size_t pos = lt.find_first_not_of(L" \t");
        if (pos == std::wstring::npos) continue;
        if (lt.compare(pos, pfx.size(), pfx) != 0) {
            allCommented = false;
            break;
        }
    }

    buf_.BeginGroup();
    for (int ln = firstLine; ln <= lastLine; ++ln) {
        int ls = buf_.LineStart(ln);
        std::wstring lt;
        buf_.GetLine(ln, lt);
        size_t pos = lt.find_first_not_of(L" \t");
        if (allCommented) {
            if (pos != std::wstring::npos && lt.compare(pos, pfx.size(), pfx) == 0) {
                int rem = static_cast<int>(pfx.size());
                if (pos + rem < lt.size() && lt[pos + rem] == L' ') ++rem;
                buf_.Replace(ls + static_cast<int>(pos), rem, L"", ls, ls, false);
            }
        } else {
            int insPos = (pos == std::wstring::npos) ? 0 : static_cast<int>(pos);
            buf_.Replace(ls + insPos, 0, pfxSpace, ls, ls, false);
        }
    }
    buf_.EndGroup();

    int newS = buf_.LineStart(firstLine);
    int newE = buf_.LineStart(lastLine) + buf_.LineLength(lastLine);
    OnBufferMutated(newE);
    SetSelection(newS, newE, true);
}

bool GpuEditorView::FindMatchingBracket(int pos, int& outA, int& outB) const {
    int n = buf_.Length();
    if (n <= 0) return false;
    auto matchPair = [](wchar_t c, wchar_t& open, wchar_t& close, int& dir) {
        switch (c) {
            case L'(': open = L'('; close = L')'; dir = 1; return true;
            case L'[': open = L'['; close = L']'; dir = 1; return true;
            case L'{': open = L'{'; close = L'}'; dir = 1; return true;
            case L')': open = L')'; close = L'('; dir = -1; return true;
            case L']': open = L']'; close = L'['; dir = -1; return true;
            case L'}': open = L'}'; close = L'{'; dir = -1; return true;
            default: return false;
        }
    };
    wchar_t open = 0, close = 0;
    int dir = 0;
    int idx = -1;
    if (pos < n && matchPair(buf_.CharAt(pos), open, close, dir)) idx = pos;
    else if (pos > 0 && matchPair(buf_.CharAt(pos - 1), open, close, dir)) idx = pos - 1;
    if (idx < 0) return false;

    int depth = 1;
    int limit = 8192;
    for (int i = idx + dir, steps = 0; i >= 0 && i < n && steps < limit; i += dir, ++steps) {
        wchar_t ch = buf_.CharAt(i);
        if (ch == open) ++depth;
        else if (ch == close) {
            if (--depth == 0) {
                outA = idx;
                outB = i;
                return true;
            }
        }
    }
    return false;
}

void GpuEditorView::DuplicateLine() {
    int line = buf_.LineFromOffset(caret_);
    int ls = buf_.LineStart(line);
    int ll = buf_.LineLength(line);
    std::wstring lt;
    buf_.GetLine(line, lt);
    int insPos = ls + ll;
    std::wstring ins = L"\n" + lt;
    buf_.Replace(insPos, 0, ins, caret_, caret_ + static_cast<int>(ins.size()), false);
    OnBufferMutated(caret_ + static_cast<int>(ins.size()));
}

void GpuEditorView::DeleteLines() {
    int s = (std::min)(anchor_, caret_);
    int e = (std::max)(anchor_, caret_);
    int firstLine = buf_.LineFromOffset(s);
    int lastLine = buf_.LineFromOffset(e);
    if (lastLine > firstLine && e == buf_.LineStart(lastLine)) --lastLine;

    int delStart = buf_.LineStart(firstLine);
    int delEnd = buf_.LineStart(lastLine) + buf_.LineLength(lastLine);
    if (delEnd < buf_.Length() && buf_.CharAt(delEnd) == L'\n') {
        ++delEnd;
    } else if (delStart > 0 && buf_.CharAt(delStart - 1) == L'\n') {
        --delStart;
    }
    buf_.Replace(delStart, delEnd - delStart, L"", caret_, delStart, false);
    OnBufferMutated(delStart);
}

void GpuEditorView::MoveLines(int delta) {
    int s = (std::min)(anchor_, caret_);
    int e = (std::max)(anchor_, caret_);
    int firstLine = buf_.LineFromOffset(s);
    int lastLine = buf_.LineFromOffset(e);
    if (lastLine > firstLine && e == buf_.LineStart(lastLine)) --lastLine;

    if (delta < 0 && firstLine == 0) return;
    if (delta > 0 && lastLine >= buf_.LineCount() - 1) return;

    int targetLine = (delta < 0) ? (firstLine - 1) : (lastLine + 1);
    std::wstring targetText;
    buf_.GetLine(targetLine, targetText);

    int blockStart = buf_.LineStart(firstLine);
    int blockEnd = buf_.LineStart(lastLine) + buf_.LineLength(lastLine);
    std::wstring blockText = buf_.GetRange(blockStart, blockEnd - blockStart);

    buf_.BeginGroup();
    if (delta < 0) {
        int tStart = buf_.LineStart(targetLine);
        std::wstring combined = blockText + L"\n" + targetText;
        buf_.Replace(tStart, blockEnd - tStart, combined, caret_, tStart, false);
        OnBufferMutated(tStart);
        SetSelection(tStart, tStart + static_cast<int>(blockText.size()), true);
    } else {
        int tEnd = buf_.LineStart(targetLine) + buf_.LineLength(targetLine);
        std::wstring combined = targetText + L"\n" + blockText;
        buf_.Replace(blockStart, tEnd - blockStart, combined, caret_, blockStart + static_cast<int>(targetText.size()) + 1, false);
        int newS = blockStart + static_cast<int>(targetText.size()) + 1;
        OnBufferMutated(newS);
        SetSelection(newS, newS + static_cast<int>(blockText.size()), true);
    }
    buf_.EndGroup();
}

void GpuEditorView::ReplaceSelection(std::wstring_view replacement) {
    InsertText(replacement, false);
}

int GpuEditorView::ReplaceAll(std::wstring_view needle, std::wstring_view replacement,
                              bool matchCase, bool wholeWord) {
    if (needle.empty()) return 0;
    std::wstring text = buf_.GetAllText();
    auto eqChar = [matchCase](wchar_t a, wchar_t b) {
        if (matchCase) return a == b;
        return towlower(a) == towlower(b);
    };

    std::vector<int> hits;
    int nLen = static_cast<int>(needle.size());
    int tLen = static_cast<int>(text.size());
    for (int i = 0; i <= tLen - nLen; ) {
        bool match = true;
        for (int j = 0; j < nLen; ++j) {
            if (!eqChar(text[i + j], needle[j])) { match = false; break; }
        }
        if (match && wholeWord) {
            bool leftOk = (i == 0) || !IsWordChar(text[i - 1]);
            bool rightOk = (i + nLen >= tLen) || !IsWordChar(text[i + nLen]);
            match = leftOk && rightOk;
        }
        if (match) {
            hits.push_back(i);
            i += nLen;
        } else {
            ++i;
        }
    }
    if (hits.empty()) return 0;

    buf_.BeginGroup();
    for (int k = static_cast<int>(hits.size()) - 1; k >= 0; --k) {
        buf_.Replace(hits[k], nLen, replacement, caret_, hits[k] + static_cast<int>(replacement.size()), false);
    }
    buf_.EndGroup();
    OnBufferMutated(hits.back() + static_cast<int>(replacement.size()));
    return static_cast<int>(hits.size());
}

} // namespace litepad
