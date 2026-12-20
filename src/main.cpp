#include <windows.h>
#include <dwmapi.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <uxtheme.h>
#include <wingdi.h>

#include <algorithm>
#include <unordered_set>
#include <cwctype>
#include <regex>
#include <string>
#include <vector>

#include "D2DHelper.h"
#include "FileAssoc.h"
#include "FileIO.h"
#include "Syntax.h"
#include "Theme.h"
#include "SettingsStore.h"
#include "engine/GpuEditorView.h"
#include "resource.h"

namespace {

const wchar_t* kAppName = L"LitePad";
const wchar_t* kMainWndClass = L"LitePadMainWindow";
const wchar_t* kGutterWndClass = L"LitePadGutter";
const wchar_t* kStatusWndClass = L"LitePadStatus";
const wchar_t* kMinimapWndClass = L"LitePadMinimap";
const wchar_t* kTabsWndClass = L"LitePadTabs";
const wchar_t* kFindWndClass = L"LitePadFindBar";
const wchar_t* kPathWndClass = L"LitePadPathBar";
const wchar_t* kSplitterWndClass = L"LitePadSplitter";
const wchar_t* kScrollWndClass = L"LitePadVScroll";
const wchar_t* kHScrollWndClass = L"LitePadHScroll";
const wchar_t* kAboutWndClass = L"LitePadAbout";
const UINT_PTR IDT_TAB_ANIM = 1;
const UINT_PTR IDT_MM_DEBOUNCE = 4;
const int kPathHeight = 26;
const int kMaxRecent = 5;
const int kTabsHeight = 40;
const int kBaseFontPt = 11;
const int kStatusHeight = 24;

struct Doc {
    litepad::GpuEditorView* view = nullptr;
    HWND hEdit = nullptr;
    std::wstring path;
    bool modified = false;
    SyntaxMode syntax = SyntaxMode::PlainText;
    TextEncoding encoding = TextEncoding::Utf8;
    LineEnding lineEnding = LineEnding::CRLF;
    std::vector<SyntaxSpan> cachedSpans;
    bool spansDirty = true;
    int cachedTextLen = 0;
    FILETIME lastWriteTime{};
    bool hasWriteTime = false;
};

struct Pane {
    HWND hTabs = nullptr, hPathBar = nullptr, hPathEdit = nullptr, hGutter = nullptr, hMinimap = nullptr, hVScroll = nullptr, hHScroll = nullptr;
    D2DTarget rtTabs, rtGutter, rtMinimap;
    std::vector<Doc*> docs;
    int activeDoc = -1;

    bool mmDirty = true, mmDragging = false;
    std::vector<int> mmLineStart;
    std::vector<unsigned char> mmCls;
    int maxLineCols = 0;
    ID2D1Bitmap* mmBitmap = nullptr;
    bool mmBmpDirty = true;
    int mmBmpW = 0, mmBmpH = 0, mmBmpOffset = -1;
    void DiscardMinimapBmp() {
        if (mmBitmap) { mmBitmap->Release(); mmBitmap = nullptr; }
        mmBmpDirty = true;
    }

    bool sbDragging = false, sbHover = false;
    int sbDragOffsetY = 0;
    bool hsbDragging = false, hsbHover = false;
    int hsbDragOffsetX = 0;

    int tabHoverIdx = -1;
    bool tabHoverClose = false, tabHoverPlus = false, tabHoverSplit = false, tabHoverMinimap = false, tabHoverMenu = false;
    int tabHoverCap = -1; // 0=min, 1=max, 2=close
    int pbHoverBtn = -1; // 0=RO, 1=Copy, 2=Explorer
    int tabDragIdx = -1, tabDragStartX = 0, tabDragX = 0, tabDragOffsetX = 0;
    bool tabDragging = false;
    std::vector<float> tabAnimX;
};

struct AppState {
    Pane panes[2];
    int activePane = 0;
    HINSTANCE hInst = nullptr;
    HWND hMain = nullptr;
    HANDLE hSingleMutex = nullptr;
    IDWriteTextFormat* fmtIcon10 = nullptr;
    HMENU hMainMenu = nullptr;
    litepad::GpuEditorView* curView = nullptr;
    HWND hEdit = nullptr;
    HWND hStatus = nullptr;
    bool showMinimap = true;
    bool showColorSwatches = true;

    std::wstring filePath;
    bool modified = false;
    SyntaxMode syntax = SyntaxMode::PlainText;
    TextEncoding encoding = TextEncoding::Utf8;
    LineEnding lineEnding = LineEnding::CRLF;
    ThemeMode themeMode = ThemeMode::Dark;
    ThemePalette palette{};

    bool wordWrap = false;
    bool showLineNumbers = true;
    bool showWhitespace = false;
    int tabSize = 4;
    bool useSpaces = true;
    std::wstring editorFont = L"Consolas";
    int zoomPercent = 100;

    // Embedded find/replace bar
    HWND hFind = nullptr, hFindEdit = nullptr, hReplaceEdit = nullptr;
    HWND hBtnPrev = nullptr, hBtnNext = nullptr, hBtnCase = nullptr, hBtnWord = nullptr;
    HWND hBtnClose = nullptr, hBtnReplOne = nullptr, hBtnReplAll = nullptr;
    HWND hBtnToggleRepl = nullptr, hBtnRegex = nullptr, hTooltip = nullptr, hoverBtn = nullptr;
    WNDPROC origFlatBtnProc = nullptr;
    HFONT uiFont = nullptr;
    HFONT pathFont = nullptr;
    UINT pathFontDpi = 0;
    HFONT statusFont = nullptr;
    HBRUSH findEditBrush = nullptr;
    HBRUSH pathEditBrush = nullptr;
    WNDPROC origFindEditProc = nullptr;
    bool findVisible = false, findReplaceMode = false, findCase = false, findWord = false, findRegex = false, findDirty = true;
    std::wstring findQuery, findStatus;
    std::vector<int> matches;
    std::vector<int> matchLens;
    int findSepX = 0;
    RECT findCountRc{}, findBoxRc{}, replBoxRc{};

    // Recent files / session
    std::vector<std::wstring> recent;
    bool restoringSession = false;

    // Interactive status bar
    RECT stPosRc{}, stRoRc{}, stSyntaxRc{}, stEncRc{}, stEolRc{}, stZoomRc{};
    int stHoverSeg = -1; // 0=Pos, 1=RO, 2=Syntax, 3=Enc, 4=EOL, 5=Zoom

    // Split view
    HWND hSplitter = nullptr;
    bool splitView = false;
    bool splitDiffActive = false;
    float splitRatio = 0.5f;
    bool splitDragging = false;

    // Cached DirectWrite text formats & layout cache
    IDWriteTextFormat* fmtGutter = nullptr;
    IDWriteTextFormat* fmtGutterBold = nullptr;
    IDWriteTextFormat* fmtTab = nullptr;
    float fmtGutterPx = 0.0f;
    float fmtTabPx = 0.0f;
    int lastGutterW = -1;
};

AppState g;

void EnsureGutterFormats(float px) {
    if (g.fmtGutter && std::abs(g.fmtGutterPx - px) < 0.1f) return;
    if (g.fmtGutter) { g.fmtGutter->Release(); g.fmtGutter = nullptr; }
    if (g.fmtGutterBold) { g.fmtGutterBold->Release(); g.fmtGutterBold = nullptr; }
    g.fmtGutterPx = px;
    g.fmtGutter = MakeTextFormat(L"Consolas", px, DWRITE_FONT_WEIGHT_NORMAL);
    g.fmtGutterBold = MakeTextFormat(L"Consolas", px, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    if (g.fmtGutter) g.fmtGutter->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
    if (g.fmtGutterBold) g.fmtGutterBold->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
}

void EnsureTabFormat(float px) {
    if (g.fmtTab && std::abs(g.fmtTabPx - px) < 0.1f) return;
    if (g.fmtTab) { g.fmtTab->Release(); g.fmtTab = nullptr; }
    g.fmtTabPx = px;
    g.fmtTab = MakeTextFormat(L"Segoe UI", px);
    if (g.fmtTab) {
        g.fmtTab->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        g.fmtTab->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        g.fmtTab->SetTrimming(&trim, nullptr);
    }
}

Pane& CurPane() { return g.panes[g.activePane]; }

Doc* PaneActiveDoc(const Pane& p) {
    if (p.activeDoc < 0 || p.activeDoc >= static_cast<int>(p.docs.size())) return nullptr;
    return p.docs[p.activeDoc];
}

int PaneIdxFromHwnd(HWND hwnd) {
    for (int i = 0; i < 2; ++i) {
        const Pane& p = g.panes[i];
        if (hwnd == p.hTabs || hwnd == p.hPathBar || hwnd == p.hGutter ||
            hwnd == p.hMinimap || hwnd == p.hVScroll || hwnd == p.hHScroll) return i;
        for (Doc* d : p.docs) {
            if (d->hEdit == hwnd) return i;
        }
    }
    return g.activePane;
}

// Forward declarations
void UpdateTitle();

void UpdateStatusBar();
void UpdateMenuChecks();
void LayoutChildren();
void ApplyThemeToAll();
void ApplyEditorFontAndColors();
void ApplySyntaxHighlighting(bool preserveModifyFlag = true, bool fullDoc = false);

bool ConfirmDiscardChanges();
bool DoFileSave(bool saveAs);
void DoFileOpenPath(const std::wstring& path);
void ToggleComment();
void PrepareMatches();
void HideFindBar();
void LayoutFindBar(int w, int rowH);
void AddRecent(const std::wstring& path);
void RebuildRecentMenu();
int DpiScale(HWND hwnd, int px) {
    UINT dpi = GetDpiForWindow(hwnd);
    return MulDiv(px, static_cast<int>(dpi), 96);
}

void LoadSettings() {
    DWORD tm = litepad::settings::ReadDword(L"ThemeMode", static_cast<DWORD>(g.themeMode));
    if (tm <= 2) g.themeMode = static_cast<ThemeMode>(tm);
    g.wordWrap = litepad::settings::ReadDword(L"WordWrap", 0) != 0;
    g.showLineNumbers = litepad::settings::ReadDword(L"LineNumbers", 1) != 0;
    g.showMinimap = litepad::settings::ReadDword(L"Minimap", 1) != 0;
    g.showColorSwatches = litepad::settings::ReadDword(L"ColorSwatches", 1) != 0;
    g.showWhitespace = litepad::settings::ReadDword(L"ShowWhitespace", 0) != 0;
    int ts = static_cast<int>(litepad::settings::ReadDword(L"TabSize", 4));
    g.tabSize = (ts == 2) ? 2 : 4;
    g.useSpaces = litepad::settings::ReadDword(L"UseSpaces", 1) != 0;
    g.zoomPercent = std::clamp(static_cast<int>(litepad::settings::ReadDword(L"ZoomPercent", 100)), 50, 300);
    g.splitView = litepad::settings::ReadDword(L"SplitView", 0) != 0;
    std::wstring ef = litepad::settings::ReadString(L"EditorFont", L"Consolas");
    if (!ef.empty()) g.editorFont = ef;
}

void SaveSettings() {
    litepad::settings::WriteDword(L"Minimap", g.showMinimap ? 1 : 0);
    litepad::settings::WriteDword(L"ColorSwatches", g.showColorSwatches ? 1 : 0);
    litepad::settings::WriteDword(L"ThemeMode", static_cast<DWORD>(g.themeMode));
    litepad::settings::WriteDword(L"WordWrap", g.wordWrap ? 1 : 0);
    litepad::settings::WriteDword(L"LineNumbers", g.showLineNumbers ? 1 : 0);
    litepad::settings::WriteDword(L"ShowWhitespace", g.showWhitespace ? 1 : 0);
    litepad::settings::WriteDword(L"TabSize", static_cast<DWORD>(g.tabSize));
    litepad::settings::WriteDword(L"UseSpaces", g.useSpaces ? 1 : 0);
    litepad::settings::WriteDword(L"ZoomPercent", static_cast<DWORD>(g.zoomPercent));
    litepad::settings::WriteDword(L"SplitView", g.splitView ? 1 : 0);
    litepad::settings::WriteString(L"EditorFont", g.editorFont);
}

std::wstring GetEditorText() {
    return g.curView ? g.curView->Buffer().GetAllText() : std::wstring{};
}

void SetEditorText(const std::wstring& text) {
    if (g.curView) g.curView->SetText(text);
}

void GetCursorLineCol(int& outLine, int& outCol) {
    if (g.curView) g.curView->GetCursorLineCol(outLine, outCol);
    else { outLine = 1; outCol = 1; }
}

int GetGutterWidth(HWND hEdit) {
    if (!g.showLineNumbers || !hEdit) return 0;
    int lineCount = 1;
    for (int p = 0; p < 2; ++p) {
        for (const auto& d : g.panes[p].docs) {
            if (d->hEdit == hEdit && d->view) {
                lineCount = std::max(1, d->view->Buffer().LineCount());
                break;
            }
        }
    }
    int digits = 2;
    int tmp = std::max(1, lineCount);
    while (tmp >= 100) {
        tmp /= 10;
        ++digits;
    }
    int charW = DpiScale(g.hMain, 9) * g.zoomPercent / 100;
    return std::max(DpiScale(g.hMain, 38), digits * charW + DpiScale(g.hMain, 18));
}

void SyncPathEdit(int pi);

void UpdateTitle() {
    SetWindowTextW(g.hMain, kAppName);
    SyncPathEdit(0);
    SyncPathEdit(1);
    for (int i = 0; i < 2; ++i) {
        if (g.panes[i].hTabs) InvalidateRect(g.panes[i].hTabs, nullptr, FALSE);
        if (g.panes[i].hPathBar) InvalidateRect(g.panes[i].hPathBar, nullptr, FALSE);
    }
}

void UpdateStatusBar() {
    if (g.hStatus) InvalidateRect(g.hStatus, nullptr, FALSE);
    for (int i = 0; i < 2; ++i) {
        if (i == 1 && !g.splitView) continue;
        Pane& p = g.panes[i];
        if (p.hGutter) InvalidateRect(p.hGutter, nullptr, FALSE);
        if (p.hMinimap) InvalidateRect(p.hMinimap, nullptr, FALSE);
        if (p.hVScroll) InvalidateRect(p.hVScroll, nullptr, FALSE);
        if (p.hHScroll && !g.wordWrap) InvalidateRect(p.hHScroll, nullptr, FALSE);
    }
    if (g.hFind && g.findVisible) InvalidateRect(g.hFind, nullptr, FALSE);
}

void UpdateMenuChecks() {
    HMENU hMenu = g.hMainMenu;
    if (!hMenu) return;

    CheckMenuRadioItem(hMenu, IDM_VIEW_THEME_DARK, IDM_VIEW_THEME_SYSTEM,
                       IDM_VIEW_THEME_DARK + static_cast<int>(g.themeMode), MF_BYCOMMAND);
    CheckMenuItem(hMenu, IDM_VIEW_WORDWRAP, MF_BYCOMMAND | (g.wordWrap ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(hMenu, IDM_VIEW_MINIMAP, MF_BYCOMMAND | (g.showMinimap ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(hMenu, IDM_VIEW_SPLIT, MF_BYCOMMAND | (g.splitView ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(hMenu, IDM_VIEW_DIFF, MF_BYCOMMAND | (g.splitDiffActive ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(hMenu, IDM_VIEW_COLORS, MF_BYCOMMAND | (g.showColorSwatches ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(hMenu, IDM_VIEW_WHITESPACE, MF_BYCOMMAND | (g.showWhitespace ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(hMenu, IDM_VIEW_TAB_2, MF_BYCOMMAND | (g.useSpaces && g.tabSize == 2 ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(hMenu, IDM_VIEW_TAB_4, MF_BYCOMMAND | (g.useSpaces && g.tabSize == 4 ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(hMenu, IDM_VIEW_TAB_REAL, MF_BYCOMMAND | (!g.useSpaces ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(hMenu, IDM_VIEW_LINENUMS, MF_BYCOMMAND | (g.showLineNumbers ? MF_CHECKED : MF_UNCHECKED));

    CheckMenuRadioItem(hMenu, IDM_SYNTAX_TEXT, IDM_SYNTAX_LAST,
                       IDM_SYNTAX_TEXT + static_cast<int>(g.syntax), MF_BYCOMMAND);
    CheckMenuRadioItem(hMenu, IDM_ENC_UTF8, IDM_ENC_ANSI1251,
                       IDM_ENC_UTF8 + static_cast<int>(g.encoding), MF_BYCOMMAND);
    CheckMenuRadioItem(hMenu, IDM_EOL_CRLF, IDM_EOL_LF,
                       IDM_EOL_CRLF + static_cast<int>(g.lineEnding), MF_BYCOMMAND);
}

void ApplyEditorFontAndColors() {
    if (!g.curView) return;
    g.curView->SetTheme(g.palette);
    g.curView->SetZoom(g.zoomPercent);
    g.curView->SetWordWrap(g.wordWrap);
    g.curView->SetColorSwatches(g.showColorSwatches);
    g.curView->SetShowWhitespace(g.showWhitespace);
    g.curView->SetTabSettings(g.tabSize, g.useSpaces);
    g.curView->SetFontFamily(g.editorFont);
}

void ClearSearchBackColor() {
    if (g.curView) g.curView->ClearSearchHighlights();
}

void ApplySyntaxHighlighting(bool /*preserveModifyFlag*/, bool /*fullDoc*/) {
    if (!g.curView) return;
    Doc* d = PaneActiveDoc(CurPane());
    if (!d) return;
    g.curView->SetSyntax(g.syntax);
    bool hasSearch = g.findVisible && !g.findQuery.empty();
    if (hasSearch && !g.matches.empty()) {
        g.curView->SetSearchHighlights(g.matches, g.matchLens);
    } else {
        g.curView->ClearSearchHighlights();
    }
    d->cachedSpans = g.curView->Spans();
    d->spansDirty = false;
}

int FindDocPane(HWND hwnd) {
    for (int pi = 0; pi < 2; ++pi) {
        for (const Doc* d : g.panes[pi].docs) {
            if (d->hEdit == hwnd) return pi;
        }
    }
    return -1;
}

// ---------------- Documents (tabs) ----------------

void StoreActive() {
    Doc* d = PaneActiveDoc(CurPane());
    if (!d) return;
    d->path = g.filePath;
    d->modified = g.modified;
    d->syntax = g.syntax;
    d->encoding = g.encoding;
    d->lineEnding = g.lineEnding;
}

void LoadActive(Doc* d) {
    g.filePath = d->path;
    g.modified = d->modified;
    g.syntax = d->syntax;
    g.encoding = d->encoding;
    g.lineEnding = d->lineEnding;
    g.curView = d->view;
    g.hEdit = d->hEdit;
}

// Re-applies font/colors/highlighting to every open document.
void RefreshAllEditors(bool chrome) {
    StoreActive();
    int prevPane = g.activePane;
    for (int pi = 0; pi < 2; ++pi) {
        Pane& p = g.panes[pi];
        int prevDoc = p.activeDoc;
        g.activePane = pi;
        for (int di = 0; di < static_cast<int>(p.docs.size()); ++di) {
            p.activeDoc = di;
            LoadActive(p.docs[di]);
            if (chrome) ApplyWindowThemeChrome(g.hEdit, g.palette.isDark);
            ApplyEditorFontAndColors();
            ApplySyntaxHighlighting(true, true);
        }
        p.activeDoc = prevDoc;
    }
    g.activePane = prevPane;
    if (Doc* cur = PaneActiveDoc(CurPane())) LoadActive(cur);
}

void FocusPane(int pane) {
    if (pane < 0 || pane > 1 || (!g.splitView && pane != 0) || pane == g.activePane) return;
    if (g.panes[pane].docs.empty()) return;
    StoreActive();
    g.activePane = pane;
    LoadActive(PaneActiveDoc(CurPane()));
    g.findDirty = true;
    LayoutChildren();
    UpdateTitle();
    UpdateStatusBar();
    UpdateMenuChecks();
}

void NewDocTab() {
    Pane& p = CurPane();
    if (!p.docs.empty()) {
        StoreActive();
        ShowWindow(g.hEdit, SW_HIDE);
    }
    Doc* d = new Doc();
    d->view = new litepad::GpuEditorView();
    d->view->Create(g.hMain, g.hInst, 0, 0, 400, 400);
    d->hEdit = d->view->Hwnd();

    d->view->onScroll = [d]() {
        int pi = FindDocPane(d->hEdit);
        if (pi >= 0) {
            if (g.panes[pi].hGutter) InvalidateRect(g.panes[pi].hGutter, nullptr, FALSE);
            if (g.panes[pi].hMinimap && g.showMinimap) InvalidateRect(g.panes[pi].hMinimap, nullptr, FALSE);
            if (g.panes[pi].hVScroll) InvalidateRect(g.panes[pi].hVScroll, nullptr, FALSE);
            if (g.panes[pi].hHScroll) InvalidateRect(g.panes[pi].hHScroll, nullptr, FALSE);
        }
    };
    d->view->onSelection = [d]() {
        int pi = FindDocPane(d->hEdit);
        if (pi >= 0 && pi == g.activePane) UpdateStatusBar();
    };
    d->view->onTextChanged = [d]() {
        int pi = FindDocPane(d->hEdit);
        if (pi < 0) return;
        d->modified = d->view->Buffer().IsModified();
        d->cachedSpans = d->view->Spans();
        if (pi == g.activePane) {
            g.modified = d->modified;
            g.findDirty = true;
            if (GetGutterWidth(d->hEdit) != g.lastGutterW) LayoutChildren();
            UpdateTitle();
            UpdateStatusBar();
        }
        SetTimer(g.hMain, IDT_MM_DEBOUNCE, 150, nullptr);
        if (g.panes[pi].hTabs) InvalidateRect(g.panes[pi].hTabs, nullptr, FALSE);
        if (g.panes[pi].hGutter) InvalidateRect(g.panes[pi].hGutter, nullptr, FALSE);
        if (g.panes[pi].hVScroll) InvalidateRect(g.panes[pi].hVScroll, nullptr, FALSE);
    };
    d->view->onFocus = [d]() {
        int pi = FindDocPane(d->hEdit);
        if (pi >= 0 && pi != g.activePane) FocusPane(pi);
    };
    d->view->onZoomWheel = [](int delta) {
        g.zoomPercent = std::clamp(g.zoomPercent + (delta > 0 ? 10 : -10), 50, 300);
        ApplyEditorFontAndColors();
        LayoutChildren();
        UpdateStatusBar();
    };
    d->view->onEscape = []() {
        if (g.findVisible) HideFindBar();
    };
    d->view->onSyntaxUpdated = [d]() {
        int pi = FindDocPane(d->hEdit);
        if (pi >= 0) {
            d->cachedSpans = d->view->Spans();
            g.panes[pi].mmDirty = true;
            if (g.panes[pi].hMinimap && g.showMinimap) InvalidateRect(g.panes[pi].hMinimap, nullptr, FALSE);
        }
    };
    d->view->onContextMenu = [](POINT pt) {
        HMENU pop = CreatePopupMenu();
        AppendMenuW(pop, MF_STRING, IDM_EDIT_UNDO, L"Undo\tCtrl+Z");
        AppendMenuW(pop, MF_STRING, IDM_EDIT_REDO, L"Redo\tCtrl+Y");
        AppendMenuW(pop, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(pop, MF_STRING, IDM_EDIT_CUT, L"Cut\tCtrl+X");
        AppendMenuW(pop, MF_STRING, IDM_EDIT_COPY, L"Copy\tCtrl+C");
        AppendMenuW(pop, MF_STRING, IDM_EDIT_PASTE, L"Paste\tCtrl+V");
        AppendMenuW(pop, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(pop, MF_STRING, IDM_EDIT_SELECTALL, L"Select All\tCtrl+A");
        AppendMenuW(pop, MF_STRING, IDM_EDIT_COMMENT, L"Toggle Comment\tCtrl+/");
        TrackPopupMenuEx(pop, TPM_RIGHTBUTTON, pt.x, pt.y, g.hMain, nullptr);
        DestroyMenu(pop);
    };

    p.docs.push_back(d);
    p.tabAnimX.clear();
    p.activeDoc = static_cast<int>(p.docs.size()) - 1;
    LoadActive(d);
    ApplyEditorFontAndColors();
    ShowWindow(g.hEdit, SW_SHOW);
    p.mmDirty = true;
    g.findDirty = true;
    if (g.findVisible && !g.findQuery.empty()) ApplySyntaxHighlighting(true);
    else ClearSearchBackColor();
    LayoutChildren();
    UpdateTitle();
    UpdateStatusBar();
    UpdateMenuChecks();
    SetFocus(g.hEdit);
}

void SwitchToDoc(int pi, int idx) {
    Pane& p = g.panes[pi];
    if (idx < 0 || idx >= static_cast<int>(p.docs.size())) return;
    if (pi != g.activePane) FocusPane(pi);
    if (idx == p.activeDoc) {
        SetFocus(g.hEdit);
        return;
    }
    StoreActive();
    ShowWindow(g.hEdit, SW_HIDE);
    p.activeDoc = idx;
    LoadActive(p.docs[idx]);
    ShowWindow(g.hEdit, SW_SHOW);
    p.mmDirty = true;
    g.findDirty = true;
    if (g.findVisible && !g.findQuery.empty()) ApplySyntaxHighlighting(true);
    else ClearSearchBackColor();
    LayoutChildren();
    UpdateTitle();
    UpdateStatusBar();
    UpdateMenuChecks();
    SetFocus(g.hEdit);
}

void SwitchToDoc(int idx) {
    SwitchToDoc(g.activePane, idx);
}

bool CloseDoc(int pi, int idx) {
    Pane& p = g.panes[pi];
    if (idx < 0 || idx >= static_cast<int>(p.docs.size())) return false;
    SwitchToDoc(pi, idx);
    if (!ConfirmDiscardChanges()) return false;

    Doc* d = p.docs[idx];
    p.docs.erase(p.docs.begin() + idx);
    p.tabAnimX.clear();
    DestroyWindow(d->hEdit);
    delete d->view;
    delete d;
    g.curView = nullptr;
    g.hEdit = nullptr;

    if (p.docs.empty()) {
        p.activeDoc = -1;
        if (g.splitView) {
            if (pi == 1) {
                g.splitView = false;
                g.activePane = 0;
            } else if (!g.panes[1].docs.empty()) {
                g.panes[0].docs = std::move(g.panes[1].docs);
                g.panes[0].activeDoc = g.panes[1].activeDoc;
                g.panes[1].activeDoc = -1;
                g.splitView = false;
                g.activePane = 0;
            } else {
                g.splitView = false;
                g.activePane = 0;
                NewDocTab();
                return true;
            }
            LoadActive(PaneActiveDoc(CurPane()));
            ShowWindow(g.hEdit, SW_SHOW);
        } else {
            NewDocTab();
            return true;
        }
    } else {
        p.activeDoc = std::min(idx, static_cast<int>(p.docs.size()) - 1);
        LoadActive(p.docs[p.activeDoc]);
        ShowWindow(g.hEdit, SW_SHOW);
    }
    CurPane().mmDirty = true;
    LayoutChildren();
    UpdateTitle();
    UpdateStatusBar();
    UpdateMenuChecks();
    SetFocus(g.hEdit);
    return true;
}

bool CloseDoc(int idx) {
    return CloseDoc(g.activePane, idx);
}

void ToggleSplitView() {
    StoreActive();
    if (!g.splitView) {
        if (g.panes[1].docs.empty()) {
            if (g.panes[0].docs.size() >= 2) {
                int moveIdx = (g.panes[0].activeDoc == static_cast<int>(g.panes[0].docs.size()) - 1) ? 0 : static_cast<int>(g.panes[0].docs.size()) - 1;
                Doc* moved = g.panes[0].docs[moveIdx];
                g.panes[0].docs.erase(g.panes[0].docs.begin() + moveIdx);
                if (g.panes[0].activeDoc > moveIdx) --g.panes[0].activeDoc;
                g.panes[1].docs.push_back(moved);
                g.panes[1].activeDoc = 0;
            } else {
                g.splitView = true;
                g.activePane = 1;
                NewDocTab();
                ShowWindow(g.panes[0].docs[g.panes[0].activeDoc]->hEdit, SW_SHOW);
                LayoutChildren();
            SyncPathEdit(0);
            SyncPathEdit(1);
                UpdateTitle();
                UpdateStatusBar();
                UpdateMenuChecks();
                return;
            }
        }
        g.splitView = true;
        ShowWindow(g.panes[0].docs[g.panes[0].activeDoc]->hEdit, SW_SHOW);
        ShowWindow(g.panes[1].docs[g.panes[1].activeDoc]->hEdit, SW_SHOW);
        g.panes[1].mmDirty = true;
    } else {
        Doc* keep = PaneActiveDoc(CurPane());
        for (Doc* d : g.panes[1].docs) {
            ShowWindow(d->hEdit, SW_HIDE);
            g.panes[0].docs.push_back(d);
        }
        g.panes[1].docs.clear();
        g.panes[1].activeDoc = -1;
        g.splitView = false;
        g.activePane = 0;
        for (int i = 0; i < static_cast<int>(g.panes[0].docs.size()); ++i) {
            if (g.panes[0].docs[i] == keep) g.panes[0].activeDoc = i;
            else ShowWindow(g.panes[0].docs[i]->hEdit, SW_HIDE);
        }
        LoadActive(PaneActiveDoc(g.panes[0]));
        ShowWindow(g.hEdit, SW_SHOW);
        g.panes[0].mmDirty = true;
    }
    g.panes[0].tabAnimX.clear();
    g.panes[1].tabAnimX.clear();
    LayoutChildren();
    UpdateTitle();
    UpdateStatusBar();
    UpdateMenuChecks();
    SetFocus(g.hEdit);
}

void GetDocTabInfo(const Pane& p, int pi, int i, std::wstring& title, bool& modified) {
    bool isCur = (pi == g.activePane && i == p.activeDoc);
    const std::wstring& path = isCur ? g.filePath : p.docs[i]->path;
    modified = isCur ? g.modified : p.docs[i]->modified;
    title = path.empty() ? L"Untitled" : path;
    size_t slash = title.find_last_of(L"\\/");
    if (slash != std::wstring::npos) title = title.substr(slash + 1);
}

void ApplyThemeToAll() {
    g.palette = GetThemePalette(g.themeMode);
    if (g.pathEditBrush) DeleteObject(g.pathEditBrush);
    g.pathEditBrush = CreateSolidBrush(g.palette.editorBg);
    for (int i = 0; i < 2; ++i) {
        if (g.panes[i].hPathEdit) InvalidateRect(g.panes[i].hPathEdit, nullptr, TRUE);
    }
    if (g.findEditBrush) DeleteObject(g.findEditBrush);
    g.findEditBrush = CreateSolidBrush(g.palette.isDark ? RGB(24, 24, 24) : RGB(255, 255, 255));
    if (g.hFindEdit) ApplyWindowThemeChrome(g.hFindEdit, g.palette.isDark);
    if (g.hReplaceEdit) ApplyWindowThemeChrome(g.hReplaceEdit, g.palette.isDark);
    if (g.hTooltip) ApplyWindowThemeChrome(g.hTooltip, g.palette.isDark);
    if (g.hFind) InvalidateRect(g.hFind, nullptr, TRUE);
    SetAppMenuDarkMode(g.palette.isDark);
    ApplyWindowThemeChrome(g.hMain, g.palette.isDark);
    DrawMenuBar(g.hMain);
    RefreshAllEditors(true);
    for (int i = 0; i < 2; ++i) {
        Pane& p = g.panes[i];
        p.DiscardMinimapBmp();
        if (p.hGutter) InvalidateRect(p.hGutter, nullptr, FALSE);
        if (p.hTabs) InvalidateRect(p.hTabs, nullptr, FALSE);
        if (p.hPathBar) InvalidateRect(p.hPathBar, nullptr, FALSE);
        if (p.hMinimap) InvalidateRect(p.hMinimap, nullptr, FALSE);
        if (p.hVScroll) InvalidateRect(p.hVScroll, nullptr, FALSE);
        if (p.hHScroll && !g.wordWrap) InvalidateRect(p.hHScroll, nullptr, FALSE);
    }
    InvalidateRect(g.hStatus, nullptr, FALSE);
    UpdateMenuChecks();
}

void ApplyWordWrap() {
    for (int i = 0; i < 2; ++i) {
        for (Doc* d : g.panes[i].docs) {
            if (d->view) d->view->SetWordWrap(g.wordWrap);
        }
        if (g.panes[i].hGutter) InvalidateRect(g.panes[i].hGutter, nullptr, FALSE);
    }
    UpdateMenuChecks();
}

void ApplyColorSwatches() {
    for (int i = 0; i < 2; ++i) {
        for (Doc* d : g.panes[i].docs) {
            if (d->view) d->view->SetColorSwatches(g.showColorSwatches);
        }
    }
    UpdateMenuChecks();
}

void LayoutPane(int pi, int x, int y, int w, int h) {
    Pane& p = g.panes[pi];
    int tabsH = DpiScale(g.hMain, kTabsHeight);
    int pathH = DpiScale(g.hMain, kPathHeight);
    int findRowH = DpiScale(g.hMain, 34);
    bool showFind = (pi == g.activePane && g.findVisible);
    int findH = showFind ? findRowH * (g.findReplaceMode ? 2 : 1) : 0;
    int top = y + tabsH + pathH + findH;
    int editH = std::max(0, y + h - top);

    ShowWindow(p.hTabs, SW_SHOW);
    MoveWindow(p.hTabs, x, y, w, tabsH, TRUE);
    if (p.hPathBar) {
        ShowWindow(p.hPathBar, SW_SHOW);
        MoveWindow(p.hPathBar, x, y + tabsH, w, pathH, TRUE);
    }

    if (showFind && g.hFind) {
        ShowWindow(g.hFind, SW_SHOW);
        SetWindowRgn(g.hFind, nullptr, FALSE);
        MoveWindow(g.hFind, x, y + tabsH + pathH, w, findH, TRUE);
        LayoutFindBar(w, findRowH);
    }

    Doc* d = PaneActiveDoc(p);
    int gutterW = GetGutterWidth(d ? d->hEdit : g.hEdit);
    if (pi == g.activePane) g.lastGutterW = gutterW;
    int mmW = g.showMinimap ? DpiScale(g.hMain, 84) : 0;
    int sbW = DpiScale(g.hMain, 10);
    int hsbH = g.wordWrap ? 0 : DpiScale(g.hMain, 10);
    int editW = std::max(0, w - gutterW - mmW - sbW);
    top = y + tabsH + pathH + findH;
    int fullH = std::max(0, y + h - top);
    editH = std::max(0, fullH - hsbH);

    ShowWindow(p.hGutter, g.showLineNumbers ? SW_SHOW : SW_HIDE);
    if (g.showLineNumbers) MoveWindow(p.hGutter, x, top, gutterW, fullH, TRUE);

    if (Doc* d2 = PaneActiveDoc(p)) {
        ShowWindow(d2->hEdit, SW_SHOW);
        MoveWindow(d2->hEdit, x + gutterW, top, editW, editH, TRUE);
    }

    ShowWindow(p.hMinimap, g.showMinimap ? SW_SHOW : SW_HIDE);
    if (g.showMinimap) MoveWindow(p.hMinimap, x + gutterW + editW, top, mmW, fullH, TRUE);

    ShowWindow(p.hVScroll, SW_SHOW);
    MoveWindow(p.hVScroll, x + gutterW + editW + mmW, top, sbW, fullH, TRUE);

    if (p.hHScroll) {
        ShowWindow(p.hHScroll, g.wordWrap ? SW_HIDE : SW_SHOW);
        if (!g.wordWrap) MoveWindow(p.hHScroll, x + gutterW, top + editH, editW, hsbH, TRUE);
    }
}

void HidePane(int pi) {
    Pane& p = g.panes[pi];
    if (p.hTabs) ShowWindow(p.hTabs, SW_HIDE);
    if (p.hPathBar) ShowWindow(p.hPathBar, SW_HIDE);
    if (p.hGutter) ShowWindow(p.hGutter, SW_HIDE);
    if (p.hMinimap) ShowWindow(p.hMinimap, SW_HIDE);
    if (p.hVScroll) ShowWindow(p.hVScroll, SW_HIDE);
    if (p.hHScroll) ShowWindow(p.hHScroll, SW_HIDE);
    for (Doc* d : p.docs) ShowWindow(d->hEdit, SW_HIDE);
}

void LayoutChildren() {
    if (!g.hMain || !g.hStatus) return;
    RECT rc{};
    GetClientRect(g.hMain, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    int statusH = DpiScale(g.hMain, kStatusHeight);
    int bodyH = std::max(0, h - statusH);

    if (g.hFind && !g.findVisible) ShowWindow(g.hFind, SW_HIDE);

    if (g.splitView && !g.panes[0].docs.empty() && !g.panes[1].docs.empty()) {
        int splitW = DpiScale(g.hMain, 5);
        int minPane = DpiScale(g.hMain, 180);
        int leftW = std::clamp(static_cast<int>(w * g.splitRatio), minPane,
                               std::max(minPane, w - minPane - splitW));
        LayoutPane(0, 0, 0, leftW, bodyH);
        int tabsH = DpiScale(g.hMain, kTabsHeight);
        if (g.panes[0].hTabs) MoveWindow(g.panes[0].hTabs, 0, 0, leftW + splitW, tabsH, TRUE);
        if (g.hSplitter) {
            ShowWindow(g.hSplitter, SW_SHOW);
            MoveWindow(g.hSplitter, leftW, tabsH, splitW, std::max(0, bodyH - tabsH), TRUE);
        }
        LayoutPane(1, leftW + splitW, 0, std::max(0, w - leftW - splitW), bodyH);
    } else {
        if (g.hSplitter) ShowWindow(g.hSplitter, SW_HIDE);
        HidePane(1);
        LayoutPane(0, 0, 0, w, bodyH);
    }
    MoveWindow(g.hStatus, 0, bodyH, w, statusH, TRUE);
}


LRESULT CALLBACK GutterWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        BeginPaint(hwnd, &ps);
        int pi = PaneIdxFromHwnd(hwnd);
        Pane& p = g.panes[pi];
        Doc* d = PaneActiveDoc(p);
        HWND targetEdit = d ? d->hEdit : nullptr;

        if (p.rtGutter.Ensure(hwnd)) {
            RECT rc{};
            GetClientRect(hwnd, &rc);
            p.rtGutter.rt->BeginDraw();
            p.rtGutter.rt->Clear(ToD2DColor(g.palette.gutterBg));

            if (d && d->view) {
                float fontPx = static_cast<float>(MulDiv(kBaseFontPt * g.zoomPercent / 100, GetDpiForWindow(hwnd), 72));
                EnsureGutterFormats(fontPx);
                if (g.fmtGutter && g.fmtGutterBold) {
                    int totalLines = d->view->Buffer().LineCount();
                    int firstLine = d->view->FirstVisibleLine();
                    int activeLine = d->view->Buffer().LineFromOffset(d->view->Caret());
                    float lineH = d->view->LineHeight();
                    float scrollY = d->view->ScrollY();
                    COLORREF activeCol = g.palette.isDark ? RGB(224, 228, 236) : RGB(30, 30, 30);
                    float rightPad = static_cast<float>(rc.right - DpiScale(hwnd, 8));

                    for (int line = firstLine; line < totalLines; ++line) {
                        float y = static_cast<float>(line) * lineH - scrollY;
                        if (y > static_cast<float>(rc.bottom)) break;
                        bool isAct = (line == activeLine);
                        if (d->view->Buffer().IsLineModified(line)) {
                            p.rtGutter.Fill(D2D1::RectF(0.0f, y, 3.0f, y + lineH),
                                            g.palette.isDark ? RGB(78, 175, 110) : RGB(46, 160, 67));
                        }
                        wchar_t num[16]{};
                        int len = wsprintfW(num, L"%d", line + 1);
                        p.rtGutter.brush->SetColor(ToD2DColor(isAct ? activeCol : g.palette.gutterText));
                        D2D1_RECT_F tr = D2D1::RectF(0.0f, y, rightPad, y + lineH);
                        p.rtGutter.rt->DrawText(num, len, isAct ? g.fmtGutterBold : g.fmtGutter, tr, p.rtGutter.brush);
                    }
                }
            }

            if (p.rtGutter.rt->EndDraw() == D2DERR_RECREATE_TARGET) p.rtGutter.Discard();
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// ---------------- Minimap ----------------

void RebuildMinimapCache(int pi) {
    Pane& p = g.panes[pi];
    p.mmDirty = false;
    p.mmBmpDirty = true;
    if (pi == g.activePane) g.findDirty = true;
    Doc* d = PaneActiveDoc(p);
    if (!d || !d->view) {
        p.mmLineStart = {0};
        p.mmCls.clear();
        return;
    }
    std::wstring text = d->view->Buffer().GetAllText();
    const int n = static_cast<int>(text.size());
    p.mmLineStart.clear();
    p.mmLineStart.push_back(0);
    p.mmCls.assign(static_cast<size_t>(n), 1);
    int lineStartIdx = 0;
    p.maxLineCols = 0;
    for (int i = 0; i < n; ++i) {
        wchar_t c = text[i];
        if (c == L'\r' || c == L'\n') {
            p.maxLineCols = std::max(p.maxLineCols, i - lineStartIdx);
            if (c == L'\r' && i + 1 < n && text[i + 1] == L'\n') {
                p.mmCls[i] = 0;
                ++i;
            }
            p.mmCls[i] = 0;
            lineStartIdx = i + 1;
            p.mmLineStart.push_back(lineStartIdx);
        } else if (c == L' ' || c == L'\t') {
            p.mmCls[i] = 0;
        }
    }
    p.maxLineCols = std::max(p.maxLineCols, n - lineStartIdx);
    SyntaxMode mode = (pi == g.activePane) ? g.syntax : d->syntax;
    if (mode != SyntaxMode::PlainText && n > 0 && n < 4 * 1024 * 1024) {
        if (d->spansDirty) {
            d->cachedSpans = TokenizeText(text, mode);
            d->cachedTextLen = n;
            d->spansDirty = false;
        }
        for (const auto& sp : d->cachedSpans) {
            int e = std::min(n, sp.start + sp.length);
            for (int i = std::max(0, sp.start); i < e; ++i) {
                if (p.mmCls[i] != 0) p.mmCls[i] = static_cast<unsigned char>(2 + static_cast<int>(sp.type));
            }
        }
    }
}

int MinimapLineFromChar(const Pane& p, int ch) {
    auto it = std::upper_bound(p.mmLineStart.begin(), p.mmLineStart.end(), ch);
    return std::max(0, static_cast<int>(it - p.mmLineStart.begin()) - 1);
}

struct MinimapMetrics {
    int lineH, charW, offsetPx, firstL, lastL, lines;
};

MinimapMetrics GetMinimapMetrics(const Pane& p, int h) {
    MinimapMetrics m{};
    m.lineH = std::max(2, DpiScale(g.hMain, 2));
    m.charW = std::max(1, DpiScale(g.hMain, 1));
    m.lines = static_cast<int>(p.mmLineStart.size());
    Doc* d = PaneActiveDoc(p);
    if (!d || !d->view) return m;

    m.firstL = d->view->FirstVisibleLine();
    m.lastL = std::min(std::max(0, m.lines - 1), m.firstL + std::max(0, d->view->VisibleLineCount() - 1));

    int totalH = m.lines * m.lineH;
    if (totalH > h) {
        int visCount = m.lastL - m.firstL + 1;
        int denom = std::max(1, m.lines - visCount);
        double frac = std::min(1.0, static_cast<double>(m.firstL) / denom);
        m.offsetPx = static_cast<int>(frac * (totalH - h));
    }
    return m;
}

void MinimapScrollToY(int pi, int y) {
    Pane& p = g.panes[pi];
    Doc* d = PaneActiveDoc(p);
    if (!d || !d->view) return;
    RECT rc{};
    GetClientRect(p.hMinimap, &rc);
    if (p.mmDirty) RebuildMinimapCache(pi);
    MinimapMetrics m = GetMinimapMetrics(p, rc.bottom);
    int visCount = m.lastL - m.firstL + 1;
    int target = 0;
    if (m.lines * m.lineH > rc.bottom) {
        double frac = std::clamp(static_cast<double>(y) / std::max(1, static_cast<int>(rc.bottom)), 0.0, 1.0);
        target = static_cast<int>(frac * std::max(0, m.lines - visCount));
    } else {
        int line = std::clamp(y / m.lineH, 0, std::max(0, m.lines - 1));
        target = std::max(0, line - visCount / 2);
    }
        d->view->SetScrollY(static_cast<float>(target) * d->view->LineHeight(), true);
        UpdateWindow(d->hEdit);
        if (p.hGutter) { InvalidateRect(p.hGutter, nullptr, FALSE); UpdateWindow(p.hGutter); }
        if (p.hMinimap) { InvalidateRect(p.hMinimap, nullptr, FALSE); UpdateWindow(p.hMinimap); }
        if (p.hVScroll) { InvalidateRect(p.hVScroll, nullptr, FALSE); UpdateWindow(p.hVScroll); }
}

COLORREF BlendColor(COLORREF a, COLORREF b, int pctA) {
    int r = (GetRValue(a) * pctA + GetRValue(b) * (100 - pctA)) / 100;
    int gg = (GetGValue(a) * pctA + GetGValue(b) * (100 - pctA)) / 100;
    int bl = (GetBValue(a) * pctA + GetBValue(b) * (100 - pctA)) / 100;
    return RGB(r, gg, bl);
}

LRESULT CALLBACK MinimapWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    int pi = PaneIdxFromHwnd(hwnd);
    Pane& p = g.panes[pi];
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_LBUTTONDOWN:
            if (pi != g.activePane) FocusPane(pi);
            SetCapture(hwnd);
            p.mmDragging = true;
            MinimapScrollToY(pi, static_cast<short>(HIWORD(lParam)));
            return 0;
        case WM_MOUSEMOVE:
            if (p.mmDragging) MinimapScrollToY(pi, static_cast<short>(HIWORD(lParam)));
            return 0;
        case WM_LBUTTONUP:
        case WM_CAPTURECHANGED:
            p.mmDragging = false;
            if (msg == WM_LBUTTONUP) ReleaseCapture();
            return 0;
        case WM_MOUSEWHEEL:
            if (Doc* d = PaneActiveDoc(p)) SendMessageW(d->hEdit, WM_MOUSEWHEEL, wParam, lParam);
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd, &ps);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            if (p.mmDirty) RebuildMinimapCache(pi);

            if (p.rtMinimap.Ensure(hwnd)) {
                MinimapMetrics m = GetMinimapMetrics(p, rc.bottom);
                if (!p.mmBitmap || p.mmBmpDirty || p.mmBmpW != rc.right || p.mmBmpH != rc.bottom || p.mmBmpOffset != m.offsetPx) {
                    p.DiscardMinimapBmp();
                    ID2D1BitmapRenderTarget* compat = nullptr;
                    if (SUCCEEDED(p.rtMinimap.rt->CreateCompatibleRenderTarget(
                            D2D1::SizeF(static_cast<float>(std::max<int>(1, rc.right)),
                                        static_cast<float>(std::max<int>(1, rc.bottom))), &compat)) && compat) {
                        ID2D1SolidColorBrush* cb = nullptr;
                        compat->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1), &cb);
                        compat->BeginDraw();
                        compat->Clear(ToD2DColor(g.palette.editorBg));
                        if (cb) {
                            COLORREF tokColors[18]{};
                            tokColors[1] = BlendColor(g.palette.editorText, g.palette.editorBg, 55);
                            for (int t = 0; t < 16; ++t) {
                                COLORREF c = (t <= static_cast<int>(SyntaxToken::Operator))
                                                 ? GetTokenColor(g.palette, static_cast<SyntaxToken>(t)) : g.palette.editorText;
                                tokColors[2 + t] = BlendColor(c, g.palette.editorBg, 70);
                            }
                            const int n = static_cast<int>(p.mmCls.size());
                            int l0 = m.offsetPx / m.lineH;
                            int l1 = std::min(m.lines - 1, (m.offsetPx + static_cast<int>(rc.bottom)) / m.lineH + 1);
                            int maxCols = rc.right / m.charW;
                            float barH = static_cast<float>(std::max(1, m.lineH - 1));
                            for (int l = l0; l <= l1; ++l) {
                                float y = static_cast<float>(l * m.lineH - m.offsetPx);
                                int s = p.mmLineStart[l];
                                int e = (l + 1 < m.lines) ? p.mmLineStart[l + 1] : n;
                                int col = 0;
                                int i = s;
                                while (i < e && col < maxCols) {
                                    unsigned char c = p.mmCls[i];
                                    if (c == 0) { ++col; ++i; continue; }
                                    int runStart = col;
                                    while (i < e && p.mmCls[i] == c && col < maxCols) { ++col; ++i; }
                                    cb->SetColor(ToD2DColor(tokColors[std::min<int>(c, 17)]));
                                    compat->FillRectangle(D2D1::RectF(static_cast<float>(runStart * m.charW), y,
                                                                      static_cast<float>(col * m.charW), y + barH), cb);
                                }
                            }
                            cb->Release();
                        }
                        if (SUCCEEDED(compat->EndDraw())) {
                            compat->GetBitmap(&p.mmBitmap);
                            p.mmBmpW = rc.right;
                            p.mmBmpH = rc.bottom;
                            p.mmBmpOffset = m.offsetPx;
                            p.mmBmpDirty = false;
                        }
                        compat->Release();
                    }
                }

                p.rtMinimap.rt->BeginDraw();
                if (p.mmBitmap) {
                    p.rtMinimap.rt->DrawBitmap(p.mmBitmap);
                } else {
                    p.rtMinimap.rt->Clear(ToD2DColor(g.palette.editorBg));
                }

                if (pi == g.activePane && g.findVisible && !g.findQuery.empty()) {
                    PrepareMatches();
                    COLORREF tickCol = g.palette.isDark ? RGB(76, 168, 232) : RGB(0, 120, 215);
                    float markW = static_cast<float>(DpiScale(hwnd, 4));
                    float markH = static_cast<float>(std::max(2, DpiScale(hwnd, 3)));
                    float inset = static_cast<float>(DpiScale(hwnd, 2));
                    int lastLine = -1;
                    for (int pos : g.matches) {
                        int l = MinimapLineFromChar(p, pos);
                        if (l == lastLine) continue;
                        lastLine = l;
                        float y = static_cast<float>(l * m.lineH - m.offsetPx);
                        if (y + markH < 0 || y > rc.bottom) continue;
                        p.rtMinimap.Fill(D2D1::RectF(rc.right - inset - markW, y, rc.right - inset, y + markH), tickCol);
                    }
                }

                if (Doc* d = PaneActiveDoc(p); d && d->view) {
                    int curLine = d->view->Buffer().LineFromOffset(d->view->Caret());
                    float cy = static_cast<float>(curLine * m.lineH - m.offsetPx);
                    if (cy >= 0 && cy < rc.bottom) {
                        COLORREF cc = g.palette.isDark ? RGB(215, 220, 230) : RGB(60, 60, 65);
                        p.rtMinimap.Fill(D2D1::RectF(static_cast<float>(rc.right - DpiScale(hwnd, 10)), cy,
                                                      static_cast<float>(rc.right), cy + std::max(2, DpiScale(hwnd, 2))), cc);
                    }
                }

                float y1 = std::max(0.0f, static_cast<float>(m.firstL * m.lineH - m.offsetPx));
                float y2 = std::min(static_cast<float>(rc.bottom),
                                    std::max(y1 + 6.0f, static_cast<float>((m.lastL + 1) * m.lineH - m.offsetPx)));
                if (y2 > y1) {
                    p.rtMinimap.Fill(D2D1::RectF(0.0f, y1, static_cast<float>(rc.right), y2),
                                     g.palette.isDark ? RGB(255, 255, 255) : RGB(0, 0, 0), 0.08f);
                }

                if (p.rtMinimap.rt->EndDraw() == D2DERR_RECREATE_TARGET) {
                    p.DiscardMinimapBmp();
                    p.rtMinimap.Discard();
                }
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// ---------------- Custom Vertical Scrollbar (right of minimap) ----------------

struct ScrollMetrics { int total, vis, first, thumbY, thumbH; };

ScrollMetrics GetScrollMetrics(const Pane& p, int h) {
    ScrollMetrics s{1, 1, 0, 0, h};
    Doc* d = PaneActiveDoc(p);
    if (!d || !d->view || h <= 0) return s;
    s.total = std::max(1, d->view->Buffer().LineCount());
    s.first = d->view->FirstVisibleLine();
    s.vis = std::max(1, d->view->VisibleLineCount());
    if (s.total <= s.vis) return s;
    s.thumbH = std::max(DpiScale(g.hMain, 24), static_cast<int>(static_cast<double>(s.vis) / s.total * h));
    int track = std::max(1, h - s.thumbH);
    int maxFirst = std::max(1, s.total - s.vis);
    s.thumbY = std::clamp(static_cast<int>(static_cast<double>(s.first) / maxFirst * track), 0, track);
    return s;
}

LRESULT CALLBACK VScrollWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    int pi = PaneIdxFromHwnd(hwnd);
    Pane& p = g.panes[pi];
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_LBUTTONDOWN: {
            if (pi != g.activePane) FocusPane(pi);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            int y = static_cast<short>(HIWORD(lParam));
            ScrollMetrics s = GetScrollMetrics(p, rc.bottom);
            if (y >= s.thumbY && y <= s.thumbY + s.thumbH) {
                p.sbDragOffsetY = y - s.thumbY;
            } else {
                p.sbDragOffsetY = s.thumbH / 2;
                int track = std::max(1, static_cast<int>(rc.bottom) - s.thumbH);
                int newY = std::clamp(y - p.sbDragOffsetY, 0, track);
                int maxFirst = std::max(0, s.total - s.vis);
                int target = static_cast<int>(static_cast<double>(newY) / track * maxFirst);
                if (Doc* d = PaneActiveDoc(p); d && d->view) {
                    d->view->SetScrollY(static_cast<float>(target) * d->view->LineHeight(), true);
                    if (p.hGutter) { InvalidateRect(p.hGutter, nullptr, FALSE); UpdateWindow(p.hGutter); }
                    if (p.hMinimap) { InvalidateRect(p.hMinimap, nullptr, FALSE); UpdateWindow(p.hMinimap); }
                }
            }
            p.sbDragging = true;
            SetCapture(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (!p.sbHover) {
                p.sbHover = true;
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tme);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            if (p.sbDragging && (wParam & MK_LBUTTON)) {
                RECT rc{};
                GetClientRect(hwnd, &rc);
                int y = static_cast<short>(HIWORD(lParam));
                ScrollMetrics s = GetScrollMetrics(p, rc.bottom);
                int track = std::max(1, static_cast<int>(rc.bottom) - s.thumbH);
                int newY = std::clamp(y - p.sbDragOffsetY, 0, track);
                int maxFirst = std::max(0, s.total - s.vis);
                int target = static_cast<int>(static_cast<double>(newY) / track * maxFirst);
                if (Doc* d = PaneActiveDoc(p); d && d->view) {
                    if (target != d->view->FirstVisibleLine()) {
                        d->view->SetScrollY(static_cast<float>(target) * d->view->LineHeight(), true);
                        UpdateWindow(d->hEdit);
                        if (p.hGutter) { InvalidateRect(p.hGutter, nullptr, FALSE); UpdateWindow(p.hGutter); }
                        if (p.hMinimap) { InvalidateRect(p.hMinimap, nullptr, FALSE); UpdateWindow(p.hMinimap); }
                        if (p.hVScroll) { InvalidateRect(p.hVScroll, nullptr, FALSE); UpdateWindow(p.hVScroll); }
                    }
                }
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            if (p.sbHover) { p.sbHover = false; InvalidateRect(hwnd, nullptr, FALSE); }
            return 0;
        case WM_LBUTTONUP:
        case WM_CAPTURECHANGED:
            p.sbDragging = false;
            if (msg == WM_LBUTTONUP) ReleaseCapture();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_MOUSEWHEEL:
            if (Doc* d = PaneActiveDoc(p)) SendMessageW(d->hEdit, WM_MOUSEWHEEL, wParam, lParam);
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            int w = std::max(1, static_cast<int>(rc.right));
            int h = std::max(1, static_cast<int>(rc.bottom));
            HDC mem = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
            HGDIOBJ oldBmp = SelectObject(mem, bmp);
            HBRUSH bgBr = CreateSolidBrush(g.palette.editorBg);
            FillRect(mem, &rc, bgBr);
            DeleteObject(bgBr);
            ScrollMetrics s = GetScrollMetrics(p, h);
            if (s.total > s.vis) {
                int pct = (p.sbDragging || p.sbHover) ? 56 : 31;
                COLORREF thumbCol = BlendColor(g.palette.editorText, g.palette.editorBg, pct);
                HBRUSH tb = CreateSolidBrush(thumbCol);
                HPEN np = CreatePen(PS_SOLID, 1, thumbCol);
                HGDIOBJ ob = SelectObject(mem, tb);
                HGDIOBJ op = SelectObject(mem, np);
                int thick = DpiScale(hwnd, (p.sbDragging || p.sbHover) ? 7 : 4);
                int x1 = std::max(0, w - thick - DpiScale(hwnd, 2));
                int x2 = x1 + thick;
                int th = std::max(DpiScale(hwnd, 32), s.thumbH);
                int ty = std::min(s.thumbY, std::max(0, h - th));
                RoundRect(mem, x1, ty + 1, x2, ty + th - 1, thick, thick);
                SelectObject(mem, ob);
                SelectObject(mem, op);
                DeleteObject(tb);
                DeleteObject(np);
            }
            BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
            SelectObject(mem, oldBmp);
            DeleteObject(bmp);
            DeleteDC(mem);
            EndPaint(hwnd, &ps);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

struct HScrollMetrics { int contentW, viewW, scrollX, thumbX, thumbW; };

HScrollMetrics GetHScrollMetrics(const Pane& p, int w) {
    HScrollMetrics s{1, 1, 0, 0, w};
    Doc* d = PaneActiveDoc(p);
    if (!d || w <= 0) return s;
    RECT er{};
    GetClientRect(d->hEdit, &er);
    s.viewW = std::max(1, static_cast<int>(er.right));
    int charW = std::max(1, MulDiv(kBaseFontPt * g.zoomPercent / 100, GetDpiForWindow(d->hEdit), 72) * 56 / 100);
    s.contentW = std::max(s.viewW, p.maxLineCols * charW + DpiScale(g.hMain, 24));
    s.scrollX = d->view ? static_cast<int>(d->view->ScrollX()) : 0;
    if (s.contentW <= s.viewW) return s;
    s.thumbW = std::max(DpiScale(g.hMain, 24), static_cast<int>(static_cast<double>(s.viewW) / s.contentW * w));
    int track = std::max(1, w - s.thumbW);
    int maxX = std::max(1, s.contentW - s.viewW);
    s.thumbX = std::clamp(static_cast<int>(static_cast<double>(s.scrollX) / maxX * track), 0, track);
    return s;
}

LRESULT CALLBACK HScrollWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    int pi = PaneIdxFromHwnd(hwnd);
    Pane& p = g.panes[pi];
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_LBUTTONDOWN: {
            if (pi != g.activePane) FocusPane(pi);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            int x = static_cast<short>(LOWORD(lParam));
            HScrollMetrics s = GetHScrollMetrics(p, rc.right);
            if (x >= s.thumbX && x <= s.thumbX + s.thumbW) {
                p.hsbDragOffsetX = x - s.thumbX;
            } else {
                p.hsbDragOffsetX = s.thumbW / 2;
                int track = std::max(1, static_cast<int>(rc.right) - s.thumbW);
                int newX = std::clamp(x - p.hsbDragOffsetX, 0, track);
                int maxX = std::max(0, s.contentW - s.viewW);
                int targetX = static_cast<int>(static_cast<double>(newX) / track * maxX);
                if (Doc* d = PaneActiveDoc(p); d && d->view) {
                    d->view->SetScrollX(static_cast<float>(targetX));
                    UpdateWindow(d->hEdit);
                }
            }
            p.hsbDragging = true;
            SetCapture(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (!p.hsbHover) {
                p.hsbHover = true;
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tme);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            if (p.hsbDragging && (wParam & MK_LBUTTON)) {
                RECT rc{};
                GetClientRect(hwnd, &rc);
                int x = static_cast<short>(LOWORD(lParam));
                HScrollMetrics s = GetHScrollMetrics(p, rc.right);
                int track = std::max(1, static_cast<int>(rc.right) - s.thumbW);
                int newX = std::clamp(x - p.hsbDragOffsetX, 0, track);
                int maxX = std::max(0, s.contentW - s.viewW);
                int targetX = static_cast<int>(static_cast<double>(newX) / track * maxX);
                if (Doc* d = PaneActiveDoc(p); d && d->view) {
                    if (targetX != static_cast<int>(d->view->ScrollX())) {
                        d->view->SetScrollX(static_cast<float>(targetX));
                        UpdateWindow(d->hEdit);
                        InvalidateRect(hwnd, nullptr, FALSE);
                        UpdateWindow(hwnd);
                    }
                }
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            if (p.hsbHover) { p.hsbHover = false; InvalidateRect(hwnd, nullptr, FALSE); }
            return 0;
        case WM_LBUTTONUP:
        case WM_CAPTURECHANGED:
            p.hsbDragging = false;
            if (msg == WM_LBUTTONUP) ReleaseCapture();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            int w = std::max(1, static_cast<int>(rc.right));
            int h = std::max(1, static_cast<int>(rc.bottom));
            HDC mem = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
            HGDIOBJ oldBmp = SelectObject(mem, bmp);
            HBRUSH bgBr = CreateSolidBrush(g.palette.editorBg);
            FillRect(mem, &rc, bgBr);
            DeleteObject(bgBr);
            HScrollMetrics s = GetHScrollMetrics(p, w);
            if (s.contentW > s.viewW) {
                int pct = (p.hsbDragging || p.hsbHover) ? 56 : 31;
                COLORREF thumbCol = BlendColor(g.palette.editorText, g.palette.editorBg, pct);
                HBRUSH tb = CreateSolidBrush(thumbCol);
                HPEN np = CreatePen(PS_SOLID, 1, thumbCol);
                HGDIOBJ ob = SelectObject(mem, tb);
                HGDIOBJ op = SelectObject(mem, np);
                int thick = DpiScale(hwnd, (p.hsbDragging || p.hsbHover) ? 7 : 4);
                int y1 = std::max(0, h - thick - DpiScale(hwnd, 2));
                int y2 = y1 + thick;
                int tw = std::max(DpiScale(hwnd, 32), s.thumbW);
                int tx = std::min(s.thumbX, std::max(0, w - tw));
                RoundRect(mem, tx + 1, y1, tx + tw - 1, y2, thick, thick);
                SelectObject(mem, ob);
                SelectObject(mem, op);
                DeleteObject(tb);
                DeleteObject(np);
            }
            BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
            SelectObject(mem, oldBmp);
            DeleteObject(bmp);
            DeleteDC(mem);
            EndPaint(hwnd, &ps);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// ---------------- Find / Replace bar ----------------

const int IDC_FIND_EDIT = 2001;
const int IDC_REPL_EDIT = 2002;
const int IDC_FIND_PREV = 2003;
const int IDC_FIND_NEXT = 2004;
const int IDC_FIND_CASE = 2005;
const int IDC_FIND_WORD = 2006;
const int IDC_FIND_CLOSE = 2007;
const int IDC_REPL_ONE = 2008;
const int IDC_REPL_ALL = 2009;
const int IDC_FIND_TOGGLE_REPL = 2010;
const int IDC_FIND_REGEX = 2011;

bool IsWordCh(wchar_t c) {
    return std::iswalnum(c) || c == L'_';
}

void PrepareMatches() {
    if (CurPane().mmDirty) RebuildMinimapCache(g.activePane);
    if (!g.findDirty) return;
    g.findDirty = false;
    g.matches.clear();
    g.matchLens.clear();
    if (!g.findVisible || g.findQuery.empty()) return;

    std::wstring text = GetEditorText();
    if (g.findRegex) {
        try {
            auto flags = std::regex_constants::ECMAScript;
            if (!g.findCase) flags |= std::regex_constants::icase;
            std::wregex re(g.findQuery, flags);
            for (std::wsregex_iterator it(text.begin(), text.end(), re), end; it != end; ++it) {
                if (it->length() <= 0) continue;
                g.matches.push_back(static_cast<int>(it->position()));
                g.matchLens.push_back(static_cast<int>(it->length()));
                if (g.matches.size() > 200000) break;
            }
        } catch (const std::regex_error&) {
        }
        return;
    }

    std::wstring hay = text;
    std::wstring needle = g.findQuery;
    if (!g.findCase) {
        for (auto& ch : hay) ch = static_cast<wchar_t>(std::towlower(ch));
        for (auto& ch : needle) ch = static_cast<wchar_t>(std::towlower(ch));
    }
    size_t pos = 0;
    while ((pos = hay.find(needle, pos)) != std::wstring::npos) {
        bool ok = true;
        if (g.findWord) {
            size_t e = pos + needle.size();
            bool lb = (pos == 0) || !IsWordCh(text[pos - 1]);
            bool rb = (e >= text.size()) || !IsWordCh(text[e]);
            ok = lb && rb;
        }
        if (ok) {
            g.matches.push_back(static_cast<int>(pos));
            g.matchLens.push_back(static_cast<int>(needle.size()));
            if (g.matches.size() > 200000) break;
            pos += needle.size();
        } else {
            pos += 1;
        }
    }
}

void SelectRange(int s, int e) {
    if (g.curView) g.curView->SetSelection(s, e, true);
    ApplySyntaxHighlighting(true);
    UpdateStatusBar();
}

bool FindNextMatch(bool forward, bool fromSelStart) {
    g.findStatus.clear();
    PrepareMatches();
    if (g.matches.empty()) {
        if (g.hFind) InvalidateRect(g.hFind, nullptr, FALSE);
        return false;
    }
    int selMin = g.curView ? std::min(g.curView->Anchor(), g.curView->Caret()) : 0;
    int selMax = g.curView ? std::max(g.curView->Anchor(), g.curView->Caret()) : 0;
    int idx = 0;
    if (forward) {
        int base = fromSelStart ? selMin : selMax;
        auto it = std::lower_bound(g.matches.begin(), g.matches.end(), base);
        idx = (it == g.matches.end()) ? 0 : static_cast<int>(it - g.matches.begin());
    } else {
        auto it = std::lower_bound(g.matches.begin(), g.matches.end(), selMin);
        idx = (it == g.matches.begin()) ? static_cast<int>(g.matches.size()) - 1
                                        : static_cast<int>(it - g.matches.begin()) - 1;
    }
    SelectRange(g.matches[idx], g.matches[idx] + g.matchLens[idx]);
    return true;
}

std::wstring FindCountText() {
    if (!g.findStatus.empty()) return g.findStatus;
    if (g.findQuery.empty()) return L"0/0";
    PrepareMatches();
    if (g.matches.empty()) return L"0/0";
    int selMin = g.curView ? std::min(g.curView->Anchor(), g.curView->Caret()) : 0;
    int selMax = g.curView ? std::max(g.curView->Anchor(), g.curView->Caret()) : 0;
    auto it = std::lower_bound(g.matches.begin(), g.matches.end(), selMin);
    wchar_t buf[64]{};
    if (it != g.matches.end() && *it == selMin) {
        size_t i = static_cast<size_t>(it - g.matches.begin());
        if (selMax - selMin == g.matchLens[i]) {
            wsprintfW(buf, L"%d/%d", static_cast<int>(i) + 1, static_cast<int>(g.matches.size()));
            return buf;
        }
    }
    wsprintfW(buf, L"0/%d", static_cast<int>(g.matches.size()));
    return buf;
}

std::wstring GetEditText(HWND h) {
    int len = GetWindowTextLengthW(h);
    std::wstring s(static_cast<size_t>(len) + 1, L'\0');
    GetWindowTextW(h, &s[0], len + 1);
    s.resize(static_cast<size_t>(len));
    return s;
}

void ReplaceOne() {
    if (!g.curView) return;
    PrepareMatches();
    std::wstring repl = GetEditText(g.hReplaceEdit);
    int selMin = std::min(g.curView->Anchor(), g.curView->Caret());
    int selMax = std::max(g.curView->Anchor(), g.curView->Caret());
    auto it = std::lower_bound(g.matches.begin(), g.matches.end(), selMin);
    if (it != g.matches.end() && *it == selMin) {
        size_t i = static_cast<size_t>(it - g.matches.begin());
        if (selMax - selMin == g.matchLens[i] && g.matchLens[i] > 0) {
            g.curView->ReplaceSelection(repl);
            g.findDirty = true;
            CurPane().mmDirty = true;
            if (Doc* d = PaneActiveDoc(CurPane())) d->spansDirty = true;
        }
    }
    FindNextMatch(true, false);
}

void ReplaceAll() {
    if (!g.curView) return;
    PrepareMatches();
    if (g.matches.empty()) return;
    std::wstring repl = GetEditText(g.hReplaceEdit);
    int count = 0;
    if (!g.findRegex) {
        count = g.curView->ReplaceAll(g.findQuery, repl, g.findCase, g.findWord);
    } else {
        auto& buf = g.curView->Buffer();
        int cur = g.curView->Caret();
        buf.BeginGroup();
        for (size_t i = g.matches.size(); i-- > 0;) {
            buf.Replace(g.matches[i], g.matchLens[i], repl, cur, g.matches[i] + static_cast<int>(repl.size()), false);
        }
        buf.EndGroup();
        count = static_cast<int>(g.matches.size());
        g.curView->SetText(buf.GetAllText());
    }
    g.modified = g.curView->Buffer().IsModified();
    CurPane().mmDirty = true;
    if (Doc* d = PaneActiveDoc(CurPane())) d->spansDirty = true;
    g.findDirty = true;
    wchar_t buf[64]{};
    wsprintfW(buf, L"Replaced: %d", count);
    g.findStatus = buf;
    ApplySyntaxHighlighting(false);
    LayoutChildren();
    UpdateTitle();
    UpdateStatusBar();
}

void OnFindQueryChanged() {
    g.findQuery = GetEditText(g.hFindEdit);
    g.findStatus.clear();
    g.findDirty = true;
    if (!g.findQuery.empty()) {
        if (!FindNextMatch(true, true)) ApplySyntaxHighlighting(true);
    } else {
        ClearSearchBackColor();
    }
    if (g.hFind) InvalidateRect(g.hFind, nullptr, FALSE);
    if (CurPane().hMinimap) InvalidateRect(CurPane().hMinimap, nullptr, FALSE);
}

void ShowFindBar(bool replace) {
    bool wasVisible = g.findVisible;
    g.findVisible = true;
    g.findReplaceMode = replace || (wasVisible && g.findReplaceMode);

    // Prefill from a single-line selection
    if (g.curView) {
        std::wstring s = g.curView->GetSelectedText();
        if (!s.empty() && s.size() <= 200 &&
            s.find(L'\r') == std::wstring::npos && s.find(L'\n') == std::wstring::npos) {
            SetWindowTextW(g.hFindEdit, s.c_str());
            g.findQuery = s;
        }
    }
    g.findStatus.clear();
    g.findDirty = true;
    if (g.hBtnToggleRepl) {
        SetWindowTextW(g.hBtnToggleRepl, g.findReplaceMode ? L"\u25BE" : L"\u25B8");
    }
    LayoutChildren();
    SetFocus(g.hFindEdit);
    SendMessageW(g.hFindEdit, EM_SETSEL, 0, -1);
    RedrawWindow(g.hFind, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
    if (!g.findQuery.empty()) ApplySyntaxHighlighting(true);
    if (CurPane().hMinimap) InvalidateRect(CurPane().hMinimap, nullptr, FALSE);
}

void HideFindBar() {
    if (!g.findVisible) return;
    g.findVisible = false;
    g.findDirty = true;
    ClearSearchBackColor();
    LayoutChildren();
    if (CurPane().hMinimap) InvalidateRect(CurPane().hMinimap, nullptr, FALSE);
    SetFocus(g.hEdit);
}

void LayoutFindBar(int w, int rowH) {
    int pad = DpiScale(g.hMain, 8);
    int ctlH = DpiScale(g.hMain, 26);
    int btnH = DpiScale(g.hMain, 24);
    int innerH = DpiScale(g.hMain, 20);
    int textH = DpiScale(g.hMain, 16);
    int y1 = (rowH - ctlH) / 2;
    int by1 = (rowH - btnH) / 2;
    int iy1 = y1 + (ctlH - innerH) / 2;

    int closeW = DpiScale(g.hMain, 24);
    int navW = DpiScale(g.hMain, 22);
    int togW = DpiScale(g.hMain, 26);
    int countW = DpiScale(g.hMain, 42);

    int rx = w - pad;
    MoveWindow(g.hBtnClose, rx - closeW, by1, closeW, btnH, TRUE);
    rx -= closeW + DpiScale(g.hMain, 10);
    g.findCountRc = RECT{rx - countW, 0, rx, rowH};
    rx -= countW + DpiScale(g.hMain, 4);
    MoveWindow(g.hBtnNext, rx - navW, by1, navW, btnH, TRUE);
    rx -= navW;
    MoveWindow(g.hBtnPrev, rx - navW, by1, navW, btnH, TRUE);
    rx -= navW + DpiScale(g.hMain, 6);
    g.findSepX = rx;
    rx -= DpiScale(g.hMain, 6);
    MoveWindow(g.hBtnToggleRepl, rx - togW, by1, togW, btnH, TRUE);
    rx -= togW + DpiScale(g.hMain, 8);

    int boxRight = std::max(pad + DpiScale(g.hMain, 140), rx);
    g.findBoxRc = RECT{pad, y1, boxRight, y1 + ctlH};

    int regW = DpiScale(g.hMain, 24);
    int wdW = DpiScale(g.hMain, 26);
    int caseW = DpiScale(g.hMain, 24);
    int irx = boxRight - DpiScale(g.hMain, 4);
    MoveWindow(g.hBtnRegex, irx - regW, iy1, regW, innerH, TRUE);
    irx -= regW + 2;
    MoveWindow(g.hBtnWord, irx - wdW, iy1, wdW, innerH, TRUE);
    irx -= wdW + 2;
    MoveWindow(g.hBtnCase, irx - caseW, iy1, caseW, innerH, TRUE);
    irx -= caseW + DpiScale(g.hMain, 4);

    int insetX = DpiScale(g.hMain, 8);
    int insetY = (ctlH - textH) / 2;
    MoveWindow(g.hFindEdit, g.findBoxRc.left + insetX, g.findBoxRc.top + insetY,
               std::max<int>(40, irx - (g.findBoxRc.left + insetX)), textH, TRUE);

    bool rep = g.findReplaceMode;
    ShowWindow(g.hReplaceEdit, rep ? SW_SHOW : SW_HIDE);
    ShowWindow(g.hBtnReplOne, rep ? SW_SHOW : SW_HIDE);
    ShowWindow(g.hBtnReplAll, rep ? SW_SHOW : SW_HIDE);
    if (rep) {
        int y2 = rowH + y1;
        int by2 = rowH + by1;
        g.replBoxRc = RECT{g.findBoxRc.left, y2, g.findBoxRc.right, y2 + ctlH};
        MoveWindow(g.hReplaceEdit, g.replBoxRc.left + insetX, g.replBoxRc.top + insetY,
                   std::max<int>(40, (g.replBoxRc.right - g.replBoxRc.left) - insetX * 2), textH, TRUE);
        int bx = g.replBoxRc.right + DpiScale(g.hMain, 8);
        int rw = DpiScale(g.hMain, 26);
        MoveWindow(g.hBtnReplOne, bx, by2, rw, btnH, TRUE);
        bx += rw + DpiScale(g.hMain, 4);
        MoveWindow(g.hBtnReplAll, bx, by2, rw, btnH, TRUE);
    } else {
        g.replBoxRc = RECT{};
    }
    if (g.hFind) InvalidateRect(g.hFind, nullptr, FALSE);
}

LRESULT CALLBACK FindEditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_SETFOCUS || msg == WM_KILLFOCUS) {
        if (g.hFind) InvalidateRect(g.hFind, nullptr, FALSE);
    } else if (msg == WM_KEYDOWN) {
        bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        if (ctrl && wParam == 'A') {
            SendMessageW(hwnd, EM_SETSEL, 0, -1);
            return 0;
        }
        if (wParam == VK_RETURN) {
            if (hwnd == g.hReplaceEdit) {
                if (ctrl) ReplaceAll();
                else ReplaceOne();
            } else {
                FindNextMatch(!shift, false);
            }
            return 0;
        }
        if (wParam == VK_ESCAPE) {
            HideFindBar();
            return 0;
        }
        if (wParam == VK_TAB) {
            if (g.findReplaceMode) {
                HWND other = (hwnd == g.hFindEdit) ? g.hReplaceEdit : g.hFindEdit;
                SetFocus(other);
                SendMessageW(other, EM_SETSEL, 0, -1);
            }
            return 0;
        }
    } else if (msg == WM_CHAR && (wParam == VK_RETURN || wParam == VK_ESCAPE || wParam == VK_TAB)) {
        return 0;
    }
    return CallWindowProcW(g.origFindEditProc, hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK FlatBtnProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_MOUSEMOVE) {
        if (g.hoverBtn != hwnd) {
            g.hoverBtn = hwnd;
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&tme);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
    } else if (msg == WM_MOUSELEAVE) {
        if (g.hoverBtn == hwnd) {
            g.hoverBtn = nullptr;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
    }
    return CallWindowProcW(g.origFlatBtnProc, hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK FindBarWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_SIZE:
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            int w = std::max<int>(1, rc.right);
            int h = std::max<int>(1, rc.bottom);
            HDC memDc = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
            HBITMAP oldBmp = static_cast<HBITMAP>(SelectObject(memDc, bmp));

            HBRUSH bg = CreateSolidBrush(g.palette.panelBg);
            FillRect(memDc, &rc, bg);
            DeleteObject(bg);
            RECT line{0, rc.bottom - 1, rc.right, rc.bottom};
            HBRUSH lb = CreateSolidBrush(g.palette.gutterBorder);
            FillRect(memDc, &line, lb);
            DeleteObject(lb);

            COLORREF inputBg = g.palette.isDark ? RGB(24, 24, 26) : RGB(255, 255, 255);
            HWND focused = GetFocus();
            int rad = DpiScale(hwnd, 6);
            auto drawBox = [&](const RECT& br, HWND targetEdit) {
                if (br.right <= br.left) return;
                COLORREF borderCol = (focused == targetEdit)
                    ? g.palette.accent
                    : (g.palette.isDark ? RGB(64, 64, 70) : RGB(205, 208, 214));
                HBRUSH ib = CreateSolidBrush(inputBg);
                HPEN ip = CreatePen(PS_SOLID, 1, borderCol);
                HBRUSH ob = static_cast<HBRUSH>(SelectObject(memDc, ib));
                HPEN op = static_cast<HPEN>(SelectObject(memDc, ip));
                RoundRect(memDc, br.left, br.top, br.right, br.bottom, rad, rad);
                SelectObject(memDc, ob);
                SelectObject(memDc, op);
                DeleteObject(ib);
                DeleteObject(ip);
            };
            drawBox(g.findBoxRc, g.hFindEdit);
            if (g.findReplaceMode) drawBox(g.replBoxRc, g.hReplaceEdit);

            if (g.findSepX > 0) {
                HPEN sp = CreatePen(PS_SOLID, 1, g.palette.gutterBorder);
                HPEN op = static_cast<HPEN>(SelectObject(memDc, sp));
                MoveToEx(memDc, g.findSepX, g.findBoxRc.top + DpiScale(hwnd, 4), nullptr);
                LineTo(memDc, g.findSepX, g.findBoxRc.bottom - DpiScale(hwnd, 4));
                SelectObject(memDc, op);
                DeleteObject(sp);
            }

            HFONT old = static_cast<HFONT>(SelectObject(memDc, g.uiFont));
            SetBkMode(memDc, TRANSPARENT);
            std::wstring txt = FindCountText();
            SetTextColor(memDc, g.palette.statusText);
            RECT cr = g.findCountRc;
            DrawTextW(memDc, txt.c_str(), -1, &cr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            SelectObject(memDc, old);

            BitBlt(hdc, 0, 0, w, h, memDc, 0, 0, SRCCOPY);
            SelectObject(memDc, oldBmp);
            DeleteObject(bmp);
            DeleteDC(memDc);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_CTLCOLOREDIT: {
            HDC dc = reinterpret_cast<HDC>(wParam);
            SetTextColor(dc, g.palette.editorText);
            SetBkColor(dc, g.palette.isDark ? RGB(24, 24, 26) : RGB(255, 255, 255));
            return reinterpret_cast<LRESULT>(g.findEditBrush);
        }
        case WM_DRAWITEM: {
            auto* di = reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
            bool hovered = (g.hoverBtn == di->hwndItem);
            bool pressed = (di->itemState & ODS_SELECTED) != 0;
            bool inner = (di->CtlID == IDC_FIND_CASE || di->CtlID == IDC_FIND_WORD || di->CtlID == IDC_FIND_REGEX);
            bool toggled = (di->CtlID == IDC_FIND_CASE && g.findCase) ||
                           (di->CtlID == IDC_FIND_WORD && g.findWord) ||
                           (di->CtlID == IDC_FIND_REGEX && g.findRegex) ||
                           (di->CtlID == IDC_FIND_TOGGLE_REPL && g.findReplaceMode);
            bool isClose = (di->CtlID == IDC_FIND_CLOSE);

            COLORREF idleBg = inner ? (g.palette.isDark ? RGB(24, 24, 26) : RGB(255, 255, 255)) : g.palette.panelBg;
            COLORREF bgc = idleBg;
            if (isClose && (hovered || pressed)) {
                bgc = pressed ? RGB(150, 42, 42) : RGB(196, 55, 55);
            } else if (toggled) {
                if (g.palette.isDark) bgc = pressed ? RGB(54, 84, 118) : (hovered ? RGB(48, 75, 106) : RGB(42, 66, 94));
                else bgc = pressed ? RGB(186, 214, 244) : (hovered ? RGB(200, 224, 248) : RGB(214, 232, 250));
            } else if (pressed) {
                bgc = g.palette.isDark ? RGB(72, 72, 72) : RGB(198, 204, 214);
            } else if (hovered) {
                bgc = g.palette.isDark ? RGB(52, 52, 52) : RGB(220, 224, 232);
            }

            COLORREF fg = (isClose && (hovered || pressed))
                ? RGB(255, 255, 255)
                : (toggled ? (g.palette.isDark ? RGB(112, 184, 255) : RGB(0, 102, 204))
                           : ((hovered || pressed) ? g.palette.editorText : g.palette.statusText));

            HBRUSH clearBr = CreateSolidBrush(idleBg);
            FillRect(di->hDC, &di->rcItem, clearBr);
            DeleteObject(clearBr);

            if (bgc != idleBg) {
                HBRUSH pb = CreateSolidBrush(bgc);
                HPEN np = CreatePen(PS_NULL, 0, 0);
                HBRUSH ob = static_cast<HBRUSH>(SelectObject(di->hDC, pb));
                HPEN op = static_cast<HPEN>(SelectObject(di->hDC, np));
                int rad = DpiScale(hwnd, 5);
                RoundRect(di->hDC, di->rcItem.left, di->rcItem.top, di->rcItem.right, di->rcItem.bottom, rad, rad);
                SelectObject(di->hDC, ob);
                SelectObject(di->hDC, op);
                DeleteObject(pb);
                DeleteObject(np);
            }

            int cx = (di->rcItem.left + di->rcItem.right) / 2;
            int cy = (di->rcItem.top + di->rcItem.bottom) / 2 + (pressed ? 1 : 0);
            int sw = std::max(1, DpiScale(hwnd, 1));

            if (isClose) {
                int r = DpiScale(hwnd, 4);
                HPEN pen = CreatePen(PS_SOLID, sw, fg);
                HPEN op = static_cast<HPEN>(SelectObject(di->hDC, pen));
                MoveToEx(di->hDC, cx - r, cy - r, nullptr); LineTo(di->hDC, cx + r + 1, cy + r + 1);
                MoveToEx(di->hDC, cx + r, cy - r, nullptr); LineTo(di->hDC, cx - r - 1, cy + r + 1);
                SelectObject(di->hDC, op);
                DeleteObject(pen);
            } else if (di->CtlID == IDC_FIND_TOGGLE_REPL) {
                HPEN pen = CreatePen(PS_SOLID, sw, fg);
                HPEN op = static_cast<HPEN>(SelectObject(di->hDC, pen));
                int hw = DpiScale(hwnd, 5);
                int yTop = cy - DpiScale(hwnd, 2);
                int yBot = cy + DpiScale(hwnd, 3);
                MoveToEx(di->hDC, cx - hw, yTop, nullptr); LineTo(di->hDC, cx + hw, yTop);
                MoveToEx(di->hDC, cx + hw - 2, yTop - 2, nullptr); LineTo(di->hDC, cx + hw + 1, yTop + 1);
                MoveToEx(di->hDC, cx + hw - 2, yTop + 2, nullptr); LineTo(di->hDC, cx + hw + 1, yTop - 1);
                MoveToEx(di->hDC, cx + hw, yBot, nullptr); LineTo(di->hDC, cx - hw, yBot);
                MoveToEx(di->hDC, cx - hw + 2, yBot - 2, nullptr); LineTo(di->hDC, cx - hw - 1, yBot + 1);
                MoveToEx(di->hDC, cx - hw + 2, yBot + 2, nullptr); LineTo(di->hDC, cx - hw - 1, yBot - 1);
                SelectObject(di->hDC, op);
                DeleteObject(pen);
            } else {
                wchar_t text[32]{};
                GetWindowTextW(di->hwndItem, text, 31);
                HFONT old = static_cast<HFONT>(SelectObject(di->hDC, g.uiFont));
                SetBkMode(di->hDC, TRANSPARENT);
                SetTextColor(di->hDC, fg);
                RECT textRc = di->rcItem;
                if (pressed) OffsetRect(&textRc, 0, 1);
                DrawTextW(di->hDC, text, -1, &textRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                SelectObject(di->hDC, old);
                if (di->CtlID == IDC_FIND_WORD) {
                    HPEN pen = CreatePen(PS_SOLID, sw, fg);
                    HPEN op = static_cast<HPEN>(SelectObject(di->hDC, pen));
                    int uy = cy + DpiScale(hwnd, 6);
                    MoveToEx(di->hDC, cx - DpiScale(hwnd, 6), uy, nullptr);
                    LineTo(di->hDC, cx + DpiScale(hwnd, 7), uy);
                    SelectObject(di->hDC, op);
                    DeleteObject(pen);
                }
            }
            return TRUE;
        }
        case WM_COMMAND: {
            int id = LOWORD(wParam);
            int code = HIWORD(wParam);
            if (id == IDC_FIND_EDIT && code == EN_CHANGE) {
                OnFindQueryChanged();
                return 0;
            }
            if (code != BN_CLICKED) return 0;
            switch (id) {
                case IDC_FIND_PREV:  FindNextMatch(false, false); break;
                case IDC_FIND_NEXT:  FindNextMatch(true, false); break;
                case IDC_FIND_CASE:
                    g.findCase = !g.findCase;
                    g.findDirty = true;
                    InvalidateRect(g.hBtnCase, nullptr, FALSE);
                    OnFindQueryChanged();
                    break;
                case IDC_FIND_WORD:
                    g.findWord = !g.findWord;
                    g.findDirty = true;
                    InvalidateRect(g.hBtnWord, nullptr, FALSE);
                    OnFindQueryChanged();
                    break;
                case IDC_FIND_REGEX:
                    g.findRegex = !g.findRegex;
                    g.findDirty = true;
                    InvalidateRect(g.hBtnRegex, nullptr, FALSE);
                    OnFindQueryChanged();
                    break;
                case IDC_FIND_CLOSE: HideFindBar(); break;
                case IDC_REPL_ONE:   ReplaceOne(); break;
                case IDC_REPL_ALL:   ReplaceAll(); break;
                case IDC_FIND_TOGGLE_REPL:
                    g.findReplaceMode = !g.findReplaceMode;
                    SetWindowTextW(g.hBtnToggleRepl, g.findReplaceMode ? L"\u25BE" : L"\u25B8");
                    LayoutChildren();
            SyncPathEdit(0);
            SyncPathEdit(1);
                    RedrawWindow(g.hFind, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
                    break;
            }
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void CreateFindBar() {
    g.hFind = CreateWindowExW(0, kFindWndClass, L"", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                              0, 0, 100, 32, g.hMain, nullptr, g.hInst, nullptr);
    auto mkEdit = [&](int id) {
        return CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                               0, 0, 100, 18, g.hFind, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), g.hInst, nullptr);
    };
    auto mkBtn = [&](int id, const wchar_t* t) {
        return CreateWindowExW(0, L"BUTTON", t, WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                               0, 0, 28, 24, g.hFind, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), g.hInst, nullptr);
    };
    g.hBtnToggleRepl = mkBtn(IDC_FIND_TOGGLE_REPL, L"");
    g.hFindEdit = mkEdit(IDC_FIND_EDIT);
    g.hReplaceEdit = mkEdit(IDC_REPL_EDIT);
    g.hBtnPrev = mkBtn(IDC_FIND_PREV, L"<");
    g.hBtnNext = mkBtn(IDC_FIND_NEXT, L">");
    g.hBtnCase = mkBtn(IDC_FIND_CASE, L"Aa");
    g.hBtnWord = mkBtn(IDC_FIND_WORD, L"wd");
    g.hBtnRegex = mkBtn(IDC_FIND_REGEX, L".*");
    g.hBtnClose = mkBtn(IDC_FIND_CLOSE, L"\u00D7");
    g.hBtnReplOne = mkBtn(IDC_REPL_ONE, L"R\u2193");
    g.hBtnReplAll = mkBtn(IDC_REPL_ALL, L"R*");

    g.uiFont = CreateFontW(-DpiScale(g.hMain, 13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    for (HWND h : {g.hBtnToggleRepl, g.hFindEdit, g.hReplaceEdit, g.hBtnPrev, g.hBtnNext,
                   g.hBtnCase, g.hBtnWord, g.hBtnRegex, g.hBtnClose, g.hBtnReplOne, g.hBtnReplAll}) {
        SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(g.uiFont), TRUE);
    }
    for (HWND b : {g.hBtnToggleRepl, g.hBtnPrev, g.hBtnNext, g.hBtnCase, g.hBtnWord,
                   g.hBtnRegex, g.hBtnClose, g.hBtnReplOne, g.hBtnReplAll}) {
        WNDPROC prev = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrW(b, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(FlatBtnProc)));
        if (!g.origFlatBtnProc) g.origFlatBtnProc = prev;
    }

    g.hTooltip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr,
                                 WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
                                 CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                                 g.hMain, nullptr, g.hInst, nullptr);
    if (g.hTooltip) {
        auto addTip = [&](HWND target, const wchar_t* txt) {
            TTTOOLINFOW ti{};
            ti.cbSize = sizeof(ti);
            ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
            ti.hwnd = g.hMain;
            ti.uId = reinterpret_cast<UINT_PTR>(target);
            ti.lpszText = const_cast<wchar_t*>(txt);
            SendMessageW(g.hTooltip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&ti));
        };
        addTip(g.hBtnToggleRepl, L"Toggle Replace (Ctrl+H)");
        addTip(g.hBtnCase,       L"Match Case (Aa)");
        addTip(g.hBtnWord,       L"Whole Word (wd)");
        addTip(g.hBtnRegex,      L"Regular Expression (.*)");
        addTip(g.hBtnPrev,       L"Previous Match (Shift+F3)");
        addTip(g.hBtnNext,       L"Next Match (F3)");
        addTip(g.hBtnClose,      L"Close (Esc)");
        addTip(g.hBtnReplOne,    L"Replace Match (Enter)");
        addTip(g.hBtnReplAll,    L"Replace All Matches (Ctrl+Enter)");
    }
    SendMessageW(g.hFindEdit, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Find..."));
    SendMessageW(g.hReplaceEdit, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Replace with..."));
    g.origFindEditProc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(g.hFindEdit, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(FindEditProc)));
    SetWindowLongPtrW(g.hReplaceEdit, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(FindEditProc));
}

// ---------------- Recent files & session ----------------

std::wstring RegReadStr(HKEY k, const wchar_t* name) {
    DWORD type = 0, size = 0;
    if (RegQueryValueExW(k, name, nullptr, &type, nullptr, &size) != ERROR_SUCCESS || type != REG_SZ || size < 2) return {};
    std::wstring s(size / sizeof(wchar_t), L'\0');
    RegQueryValueExW(k, name, nullptr, &type, reinterpret_cast<LPBYTE>(&s[0]), &size);
    while (!s.empty() && s.back() == L'\0') s.pop_back();
    return s;
}

void RegWriteStr(HKEY k, const wchar_t* name, const std::wstring& v) {
    RegSetValueExW(k, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(v.c_str()),
                   static_cast<DWORD>((v.size() + 1) * sizeof(wchar_t)));
}

DWORD RegReadDw(HKEY k, const wchar_t* name, DWORD def) {
    DWORD v = def, sz = sizeof(v), type = 0;
    if (RegQueryValueExW(k, name, nullptr, &type, reinterpret_cast<LPBYTE>(&v), &sz) != ERROR_SUCCESS || type != REG_DWORD) return def;
    return v;
}

void RegWriteDw(HKEY k, const wchar_t* name, DWORD v) {
    RegSetValueExW(k, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&v), sizeof(v));
}

std::wstring Indexed(const wchar_t* prefix, int i) {
    return std::wstring(prefix) + std::to_wstring(i);
}

void LoadRecent() {
    g.recent.clear();
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\LitePad", 0, KEY_READ, &k) != ERROR_SUCCESS) return;
    for (int i = 0; i < kMaxRecent; ++i) {
        std::wstring p = RegReadStr(k, Indexed(L"Recent", i).c_str());
        if (!p.empty()) g.recent.push_back(p);
    }
    RegCloseKey(k);
}

void SaveRecent() {
    HKEY k = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\LitePad", 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS) return;
    for (int i = 0; i < kMaxRecent; ++i) {
        std::wstring name = Indexed(L"Recent", i);
        if (i < static_cast<int>(g.recent.size())) RegWriteStr(k, name.c_str(), g.recent[i]);
        else RegDeleteValueW(k, name.c_str());
    }
    RegCloseKey(k);
}

void RebuildRecentMenu() {
    HMENU menu = g.hMainMenu;
    if (!menu) return;
    HMENU file = GetSubMenu(menu, 0);
    if (!file) return;
    HMENU recent = nullptr;
    for (int i = 0; i < GetMenuItemCount(file); ++i) {
        HMENU s = GetSubMenu(file, i);
        if (s) { recent = s; break; }
    }
    if (!recent) return;
    while (GetMenuItemCount(recent) > 0) DeleteMenu(recent, 0, MF_BYPOSITION);

    if (g.recent.empty()) {
        AppendMenuW(recent, MF_STRING | MF_GRAYED, IDM_RECENT_EMPTY, L"(empty)");
    } else {
        for (int i = 0; i < static_cast<int>(g.recent.size()); ++i) {
            std::wstring label = g.recent[i];
            if (label.size() > 60) label = L"\u2026" + label.substr(label.size() - 58);
            std::wstring esc;
            for (wchar_t c : label) {
                esc.push_back(c);
                if (c == L'&') esc.push_back(L'&');
            }
            std::wstring text = L"&" + std::to_wstring(i + 1) + L" " + esc;
            AppendMenuW(recent, MF_STRING, IDM_RECENT_BASE + i, text.c_str());
        }
        AppendMenuW(recent, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(recent, MF_STRING, IDM_RECENT_CLEAR, L"Clear Recent");
    }
    DrawMenuBar(g.hMain);
}

void AddRecent(const std::wstring& path) {
    if (path.empty()) return;
    for (size_t i = 0; i < g.recent.size();) {
        if (_wcsicmp(g.recent[i].c_str(), path.c_str()) == 0) g.recent.erase(g.recent.begin() + i);
        else ++i;
    }
    g.recent.insert(g.recent.begin(), path);
    if (g.recent.size() > static_cast<size_t>(kMaxRecent)) g.recent.resize(kMaxRecent);
    SaveRecent();
    RebuildRecentMenu();
}

void OpenRecent(int idx) {
    if (idx < 0 || idx >= static_cast<int>(g.recent.size())) return;
    std::wstring path = g.recent[idx];
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        MessageBoxW(g.hMain, L"File not found and will be removed from the list.", kAppName, MB_OK | MB_ICONWARNING);
        g.recent.erase(g.recent.begin() + idx);
        SaveRecent();
        RebuildRecentMenu();
        return;
    }
    DoFileOpenPath(path);
}

void SaveSession(int activeIdx) {
    HKEY k = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\LitePad", 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS) return;
    int count = 0;
    int activeSaved = 0;
    for (int pi = 0; pi < 2; ++pi) {
        const Pane& p = g.panes[pi];
        for (int i = 0; i < static_cast<int>(p.docs.size()); ++i) {
            Doc* d = p.docs[i];
            if (d->path.empty()) continue;
            DWORD caret = d->view ? static_cast<DWORD>(d->view->Caret()) : 0;
            RegWriteStr(k, Indexed(L"SessionFile", count).c_str(), d->path);
            RegWriteDw(k, Indexed(L"SessionCaret", count).c_str(), caret);
            if (pi == g.activePane && i == activeIdx) activeSaved = count;
            ++count;
        }
    }
    RegWriteDw(k, L"SessionCount", static_cast<DWORD>(count));
    RegWriteDw(k, L"SessionActive", static_cast<DWORD>(activeSaved));

    bool isMax = IsZoomed(g.hMain) != 0;
    RECT wr{};
    if (!isMax && !IsIconic(g.hMain)) {
        GetWindowRect(g.hMain, &wr);
    } else {
        WINDOWPLACEMENT wp{};
        wp.length = sizeof(wp);
        if (GetWindowPlacement(g.hMain, &wp)) {
            wr = wp.rcNormalPosition;
            if (IsIconic(g.hMain)) isMax = (wp.flags & WPF_RESTORETOMAXIMIZED) != 0;
        }
    }
    if (wr.right - wr.left >= 300 && wr.bottom - wr.top >= 200) {
        RegWriteDw(k, L"WinLeft", static_cast<DWORD>(wr.left));
        RegWriteDw(k, L"WinTop", static_cast<DWORD>(wr.top));
        RegWriteDw(k, L"WinWidth", static_cast<DWORD>(wr.right - wr.left));
        RegWriteDw(k, L"WinHeight", static_cast<DWORD>(wr.bottom - wr.top));
        RegWriteDw(k, L"WinMax", isMax ? 1u : 0u);
    }
    RegCloseKey(k);
}

void ClearCrashBackups() {
    std::wstring dir = litepad::settings::GetBackupDir();
    std::wstring manifest = dir + L"\\manifest.txt";
    WIN32_FIND_DATAW fd{};
    HANDLE hf = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (hf != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                DeleteFileW((dir + L"\\" + fd.cFileName).c_str());
            }
        } while (FindNextFileW(hf, &fd));
        FindClose(hf);
    }
    DeleteFileW(manifest.c_str());
}

void SaveCrashBackups() {
    std::wstring dir = litepad::settings::GetBackupDir();
    CreateDirectoryW(dir.c_str(), nullptr);
    std::wstring manifest;
    int idx = 0;
    for (int pi = 0; pi < 2; ++pi) {
        for (Doc* d : g.panes[pi].docs) {
            if (!d->modified || !d->view) continue;
            wchar_t name[64]{};
            swprintf_s(name, L"bak_%d.txt", idx);
            std::wstring bakPath = dir + L"\\" + name;
            SaveTextFile(bakPath, d->view->Buffer().GetAllText(), d->encoding, d->lineEnding);
            manifest += name;
            manifest += L"\t";
            manifest += d->path.empty() ? L"" : d->path;
            manifest += L"\n";
            ++idx;
        }
    }
    if (idx == 0) {
        ClearCrashBackups();
        return;
    }
    SaveTextFile(dir + L"\\manifest.txt", manifest, TextEncoding::Utf8, LineEnding::LF);
}

void RestoreCrashBackups() {
    std::wstring dir = litepad::settings::GetBackupDir();
    std::wstring manifestPath = dir + L"\\manifest.txt";
    if (GetFileAttributesW(manifestPath.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    LoadedFile mf = LoadTextFile(manifestPath);
    if (!mf.ok || mf.text.empty()) {
        ClearCrashBackups();
        return;
    }
    size_t pos = 0;
    while (pos < mf.text.size()) {
        size_t nl = mf.text.find(L'\n', pos);
        if (nl == std::wstring::npos) nl = mf.text.size();
        std::wstring line = mf.text.substr(pos, nl - pos);
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        pos = nl + 1;
        size_t tab = line.find(L'\t');
        if (tab == std::wstring::npos) continue;
        std::wstring bakName = line.substr(0, tab);
        std::wstring origPath = line.substr(tab + 1);
        LoadedFile bf = LoadTextFile(dir + L"\\" + bakName);
        if (!bf.ok) continue;
        NewDocTab();
        if (g.curView) {
            g.curView->SetText(bf.text);
            g.filePath = origPath;
            g.modified = true;
            g.syntax = origPath.empty() ? SyntaxMode::PlainText : DetectSyntaxFromPath(origPath);
            g.curView->SetSyntax(g.syntax);
            StoreActive();
        }
    }
    ClearCrashBackups();
}

void ChooseEditorFont() {
    LOGFONTW lf{};
    lf.lfHeight = -MulDiv(11, GetDeviceCaps(GetDC(g.hMain), LOGPIXELSY), 72);
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfPitchAndFamily = FIXED_PITCH | FF_MODERN;
    wcsncpy_s(lf.lfFaceName, g.editorFont.c_str(), _TRUNCATE);

    CHOOSEFONTW cf{};
    cf.lStructSize = sizeof(cf);
    cf.hwndOwner = g.hMain;
    cf.lpLogFont = &lf;
    cf.Flags = CF_SCREENFONTS | CF_FIXEDPITCHONLY | CF_INITTOLOGFONTSTRUCT;
    if (ChooseFontW(&cf)) {
        g.editorFont = lf.lfFaceName;
        SaveSettings();
        RefreshAllEditors(false);
        LayoutChildren();
    }
}

void TransformLines(int mode) {
    if (!g.curView) return;
    auto& buf = g.curView->Buffer();
    int a = g.curView->Anchor();
    int c = g.curView->Caret();
    int s = (std::min)(a, c);
    int e = (std::max)(a, c);

    if (mode == 5 || mode == 6) {
        if (s == e) {
            int ln = buf.LineFromOffset(c);
            s = buf.LineStart(ln);
            e = s + buf.LineLength(ln);
        }
        if (s >= e) return;
        std::wstring txt = buf.GetRange(s, e - s);
        for (wchar_t& ch : txt) {
            ch = (mode == 5) ? static_cast<wchar_t>(towupper(ch)) : static_cast<wchar_t>(towlower(ch));
        }
        buf.Replace(s, e - s, txt, c, s + static_cast<int>(txt.size()), false);
        g.curView->SetSelection(s, s + static_cast<int>(txt.size()), true);
        return;
    }

    int startLine = (s < e) ? buf.LineFromOffset(s) : 0;
    int endLine = (s < e) ? buf.LineFromOffset(e) : (buf.LineCount() - 1);
    if (s < e && e == buf.LineStart(endLine) && endLine > startLine) --endLine;

    int rangeStart = buf.LineStart(startLine);
    int rangeEnd = buf.LineStart(endLine) + buf.LineLength(endLine);
    std::vector<std::wstring> lines;
    lines.reserve(static_cast<size_t>(endLine - startLine + 1));
    std::wstring tmp;
    for (int ln = startLine; ln <= endLine; ++ln) {
        buf.GetLine(ln, tmp);
        lines.push_back(tmp);
    }

    if (mode == 1) {
        std::sort(lines.begin(), lines.end());
    } else if (mode == 2) {
        std::sort(lines.begin(), lines.end(), std::greater<std::wstring>{});
    } else if (mode == 3) {
        std::unordered_set<std::wstring> seen;
        std::vector<std::wstring> uniq;
        uniq.reserve(lines.size());
        for (const auto& l : lines) {
            if (seen.insert(l).second) uniq.push_back(l);
        }
        lines = std::move(uniq);
    } else if (mode == 4) {
        for (auto& l : lines) {
            while (!l.empty() && (l.back() == L' ' || l.back() == L'\t')) l.pop_back();
        }
    }

    std::wstring out;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (i > 0) out.push_back(L'\n');
        out += lines[i];
    }
    buf.Replace(rangeStart, rangeEnd - rangeStart, out, c, rangeStart, false);
    g.curView->SetSelection(rangeStart, rangeStart, true);
}

void ToggleSplitDiff() {
    if (g.splitDiffActive) {
        g.splitDiffActive = false;
        for (int pi = 0; pi < 2; ++pi) {
            for (Doc* d : g.panes[pi].docs) {
                if (d->view) d->view->ClearDiffLines();
            }
        }
        UpdateMenuChecks();
        return;
    }
    if (!g.splitView) ToggleSplitView();
    Doc* d0 = PaneActiveDoc(g.panes[0]);
    Doc* d1 = PaneActiveDoc(g.panes[1]);
    if (!d0 || !d1 || !d0->view || !d1->view) return;

    const auto& b0 = d0->view->Buffer();
    const auto& b1 = d1->view->Buffer();
    int n0 = b0.LineCount();
    int n1 = b1.LineCount();
    std::vector<std::wstring> l0(n0), l1(n1);
    std::unordered_set<std::wstring> s0, s1;
    for (int i = 0; i < n0; ++i) { b0.GetLine(i, l0[i]); s0.insert(l0[i]); }
    for (int i = 0; i < n1; ++i) { b1.GetLine(i, l1[i]); s1.insert(l1[i]); }

    std::vector<uint8_t> m0(n0, 0), m1(n1, 0);
    for (int i = 0; i < n0; ++i) {
        if (i < n1 && l0[i] == l1[i]) continue;
        m0[i] = s1.count(l0[i]) ? 2 : 1;
    }
    for (int i = 0; i < n1; ++i) {
        if (i < n0 && l1[i] == l0[i]) continue;
        m1[i] = s0.count(l1[i]) ? 2 : 1;
    }
    d0->view->SetDiffLines(std::move(m0));
    d1->view->SetDiffLines(std::move(m1));
    g.splitDiffActive = true;
    UpdateMenuChecks();
}

void ShowCommandPalette() {
    struct CmdItem { const wchar_t* label; UINT id; };
    static const CmdItem kCmds[] = {
        {L"View: Theme Dark",                     IDM_VIEW_THEME_DARK},
        {L"View: Theme Light",                    IDM_VIEW_THEME_LIGHT},
        {L"View: Theme System",                   IDM_VIEW_THEME_SYSTEM},
        {L"View: Toggle Word Wrap (Alt+Z)",       IDM_VIEW_WORDWRAP},
        {L"View: Toggle Line Numbers",            IDM_VIEW_LINENUMS},
        {L"View: Toggle Minimap (Ctrl+Shift+M)",  IDM_VIEW_MINIMAP},
        {L"View: Toggle Split View (Ctrl+\\)",    IDM_VIEW_SPLIT},
        {L"View: Compare Split Panes (Diff)",     IDM_VIEW_DIFF},
        {L"View: Toggle Color Swatches",          IDM_VIEW_COLORS},
        {L"View: Toggle Show Whitespace",         IDM_VIEW_WHITESPACE},
        {L"View: Tab Size - 2 Spaces",            IDM_VIEW_TAB_2},
        {L"View: Tab Size - 4 Spaces",            IDM_VIEW_TAB_4},
        {L"View: Tab Size - Real Tabs (4)",       IDM_VIEW_TAB_REAL},
        {L"View: Choose Font...",                 IDM_VIEW_FONT},
        {L"View: Zoom In (Ctrl++)",               IDM_VIEW_ZOOMIN},
        {L"View: Zoom Out (Ctrl+-)",              IDM_VIEW_ZOOMOUT},
        {L"View: Reset Zoom (Ctrl+0)",            IDM_VIEW_ZOOMRESET},
        {L"Search: Find (Ctrl+F)",                IDM_SEARCH_FIND},
        {L"Search: Replace (Ctrl+H)",             IDM_SEARCH_REPLACE},
        {L"Search: Find in Open Tabs (Ctrl+Shift+F)", IDM_SEARCH_FINDALL},
        {L"Search: Go to Line (Ctrl+G)",          IDM_SEARCH_GOTO},
        {L"Search: Go to Symbol (Ctrl+Shift+O)",  IDM_SEARCH_SYMBOL},
        {L"Edit: Toggle Comment (Ctrl+/)",        IDM_EDIT_COMMENT},
        {L"Edit: Add Next Occurrence (Alt+D)",    IDM_EDIT_NEXTOCC},
        {L"Edit: Sort Lines Ascending",           IDM_EDIT_SORT_ASC},
        {L"Edit: Sort Lines Descending",          IDM_EDIT_SORT_DESC},
        {L"Edit: Remove Duplicate Lines",         IDM_EDIT_DEDUP},
        {L"Edit: Trim Trailing Whitespace",       IDM_EDIT_TRIM},
        {L"Edit: UPPERCASE",                      IDM_EDIT_UPPER},
        {L"Edit: lowercase",                      IDM_EDIT_LOWER},
        {L"File: New Tab (Ctrl+N)",               IDM_FILE_NEW},
        {L"File: Open (Ctrl+O)",                  IDM_FILE_OPEN},
        {L"File: Save (Ctrl+S)",                  IDM_FILE_SAVE},
        {L"File: Save As (Ctrl+Shift+S)",         IDM_FILE_SAVEAS},
        {L"File: Associate Files with LitePad",   IDM_FILE_ASSOC_REG},
        {L"File: Remove LitePad Associations",    IDM_FILE_ASSOC_UNREG},
        {L"Help: About LitePad",                  IDM_HELP_ABOUT},
    };

    struct State {
        HWND hwnd = nullptr, hEdit = nullptr, hList = nullptr;
        std::vector<UINT> shownIds;
        bool done = false;
    } st;

    auto rebuild = [&](const std::wstring& q) {
        SendMessageW(st.hList, LB_RESETCONTENT, 0, 0);
        st.shownIds.clear();
        std::wstring lq = q;
        for (wchar_t& c : lq) c = static_cast<wchar_t>(towlower(c));
        for (const auto& item : kCmds) {
            std::wstring low = item.label;
            for (wchar_t& c : low) c = static_cast<wchar_t>(towlower(c));
            if (lq.empty() || low.find(lq) != std::wstring::npos) {
                st.shownIds.push_back(item.id);
                SendMessageW(st.hList, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(item.label));
            }
        }
        if (!st.shownIds.empty()) SendMessageW(st.hList, LB_SETCURSEL, 0, 0);
    };

    auto runSelected = [&]() {
        int sel = static_cast<int>(SendMessageW(st.hList, LB_GETCURSEL, 0, 0));
        if (sel >= 0 && sel < static_cast<int>(st.shownIds.size())) {
            UINT cmd = st.shownIds[sel];
            st.done = true;
            PostMessageW(g.hMain, WM_COMMAND, cmd, 0);
        }
    };

    static bool reg = false;
    const wchar_t* cls = L"LitePadCmdPaletteDlg";
    if (!reg) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.hInstance = g.hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
        wc.lpszClassName = cls;
        wc.lpfnWndProc = [](HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) -> LRESULT {
            State* s = reinterpret_cast<State*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            if (msg == WM_NCCREATE) {
                s = static_cast<State*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
                SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(s));
                return TRUE;
            }
            if (msg == WM_CLOSE && s) { s->done = true; return 0; }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        };
        RegisterClassExW(&wc);
        reg = true;
    }

    RECT mr{};
    GetWindowRect(g.hMain, &mr);
    int w = DpiScale(g.hMain, 480), h = DpiScale(g.hMain, 320);
    int x = mr.left + (mr.right - mr.left - w) / 2;
    int y = mr.top + DpiScale(g.hMain, 64);
    st.hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, cls, L"Command Palette",
                              WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
                              x, y, w, h, g.hMain, nullptr, g.hInst, &st);
    if (!st.hwnd) return;
    ApplyWindowThemeChrome(st.hwnd, g.palette.isDark);

    RECT cr{};
    GetClientRect(st.hwnd, &cr);
    int pad = DpiScale(st.hwnd, 8);
    int editH = DpiScale(st.hwnd, 24);
    st.hEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                               pad, pad, cr.right - pad * 2, editH, st.hwnd, reinterpret_cast<HMENU>(1), g.hInst, nullptr);
    st.hList = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOTIFY,
                               pad, pad * 2 + editH, cr.right - pad * 2, cr.bottom - pad * 3 - editH,
                               st.hwnd, reinterpret_cast<HMENU>(2), g.hInst, nullptr);
    if (g.uiFont) {
        SendMessageW(st.hEdit, WM_SETFONT, reinterpret_cast<WPARAM>(g.uiFont), TRUE);
        SendMessageW(st.hList, WM_SETFONT, reinterpret_cast<WPARAM>(g.uiFont), TRUE);
    }
    rebuild(L"");
    SetFocus(st.hEdit);
    EnableWindow(g.hMain, FALSE);

    MSG msg{};
    while (!st.done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.hwnd == st.hEdit && msg.message == WM_KEYDOWN) {
            if (msg.wParam == VK_ESCAPE) { st.done = true; continue; }
            if (msg.wParam == VK_RETURN) { runSelected(); continue; }
            if (msg.wParam == VK_DOWN || msg.wParam == VK_UP) {
                SendMessageW(st.hList, WM_KEYDOWN, msg.wParam, msg.lParam);
                continue;
            }
        }
        if (msg.hwnd == st.hList && msg.message == WM_LBUTTONDBLCLK) {
            runSelected();
            continue;
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) { st.done = true; continue; }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) { runSelected(); continue; }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
        if (msg.hwnd == st.hEdit && (msg.message == WM_CHAR || msg.message == WM_KEYUP)) {
            wchar_t buf[256]{};
            GetWindowTextW(st.hEdit, buf, 256);
            rebuild(buf);
        }
    }

    EnableWindow(g.hMain, TRUE);
    DestroyWindow(st.hwnd);
    SetForegroundWindow(g.hMain);
}

void ShowFindInTabsDialog() {
    struct Hit { int pane; int doc; int offset; int len; std::wstring label; };
    struct State {
        HWND hwnd = nullptr, hEdit = nullptr, hList = nullptr;
        std::vector<Hit> hits;
        bool done = false;
    } st;

    auto rebuild = [&](const std::wstring& q) {
        SendMessageW(st.hList, LB_RESETCONTENT, 0, 0);
        st.hits.clear();
        if (q.empty()) return;
        std::wstring lq = q;
        for (wchar_t& c : lq) c = static_cast<wchar_t>(towlower(c));
        for (int pi = 0; pi < 2; ++pi) {
            for (int di = 0; di < static_cast<int>(g.panes[pi].docs.size()); ++di) {
                Doc* d = g.panes[pi].docs[di];
                if (!d->view) continue;
                std::wstring title = d->path.empty() ? L"Untitled" : d->path.substr(d->path.find_last_of(L"\\/") + 1);
                const auto& buf = d->view->Buffer();
                int lines = buf.LineCount();
                std::wstring lineText;
                for (int ln = 0; ln < lines && st.hits.size() < 500; ++ln) {
                    buf.GetLine(ln, lineText);
                    std::wstring low = lineText;
                    for (wchar_t& c : low) c = static_cast<wchar_t>(towlower(c));
                    size_t p = low.find(lq);
                    if (p != std::wstring::npos) {
                        std::wstring trimmed = lineText;
                        size_t first = trimmed.find_first_not_of(L" \t");
                        if (first != std::wstring::npos) trimmed = trimmed.substr(first);
                        if (trimmed.size() > 80) trimmed.resize(80);
                        wchar_t hdr[128]{};
                        swprintf_s(hdr, L"%s:%d  ", title.c_str(), ln + 1);
                        std::wstring lbl = std::wstring(hdr) + trimmed;
                        st.hits.push_back({pi, di, buf.LineStart(ln) + static_cast<int>(p), static_cast<int>(q.size()), lbl});
                        SendMessageW(st.hList, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(lbl.c_str()));
                    }
                }
            }
        }
        if (!st.hits.empty()) SendMessageW(st.hList, LB_SETCURSEL, 0, 0);
    };

    auto jumpSelected = [&]() {
        int sel = static_cast<int>(SendMessageW(st.hList, LB_GETCURSEL, 0, 0));
        if (sel >= 0 && sel < static_cast<int>(st.hits.size())) {
            const Hit& h = st.hits[sel];
            if (h.pane != g.activePane) FocusPane(h.pane);
            SwitchToDoc(h.doc);
            if (g.curView) {
                g.curView->SetSelection(h.offset, h.offset + h.len, true);
                SetFocus(g.hEdit);
            }
            st.done = true;
        }
    };

    static bool reg = false;
    const wchar_t* cls = L"LitePadFindInTabsDlg";
    if (!reg) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.hInstance = g.hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
        wc.lpszClassName = cls;
        wc.lpfnWndProc = [](HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) -> LRESULT {
            State* s = reinterpret_cast<State*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            if (msg == WM_NCCREATE) {
                s = static_cast<State*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
                SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(s));
                return TRUE;
            }
            if (msg == WM_CLOSE && s) { s->done = true; return 0; }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        };
        RegisterClassExW(&wc);
        reg = true;
    }

    RECT mr{};
    GetWindowRect(g.hMain, &mr);
    int w = DpiScale(g.hMain, 540), h = DpiScale(g.hMain, 340);
    int x = mr.left + (mr.right - mr.left - w) / 2;
    int y = mr.top + (mr.bottom - mr.top - h) / 2;
    st.hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, cls, L"Find in Open Tabs",
                              WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
                              x, y, w, h, g.hMain, nullptr, g.hInst, &st);
    if (!st.hwnd) return;
    ApplyWindowThemeChrome(st.hwnd, g.palette.isDark);

    RECT cr{};
    GetClientRect(st.hwnd, &cr);
    int pad = DpiScale(st.hwnd, 8);
    int editH = DpiScale(st.hwnd, 24);
    st.hEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                               pad, pad, cr.right - pad * 2, editH, st.hwnd, reinterpret_cast<HMENU>(1), g.hInst, nullptr);
    st.hList = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOTIFY,
                               pad, pad * 2 + editH, cr.right - pad * 2, cr.bottom - pad * 3 - editH,
                               st.hwnd, reinterpret_cast<HMENU>(2), g.hInst, nullptr);
    if (g.uiFont) {
        SendMessageW(st.hEdit, WM_SETFONT, reinterpret_cast<WPARAM>(g.uiFont), TRUE);
        SendMessageW(st.hList, WM_SETFONT, reinterpret_cast<WPARAM>(g.uiFont), TRUE);
    }
    SetFocus(st.hEdit);
    EnableWindow(g.hMain, FALSE);

    MSG msg{};
    while (!st.done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.hwnd == st.hEdit && msg.message == WM_KEYDOWN) {
            if (msg.wParam == VK_ESCAPE) { st.done = true; continue; }
            if (msg.wParam == VK_RETURN) { jumpSelected(); continue; }
            if (msg.wParam == VK_DOWN || msg.wParam == VK_UP) {
                SendMessageW(st.hList, WM_KEYDOWN, msg.wParam, msg.lParam);
                continue;
            }
        }
        if (msg.hwnd == st.hList && msg.message == WM_LBUTTONDBLCLK) {
            jumpSelected();
            continue;
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) { st.done = true; continue; }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) { jumpSelected(); continue; }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
        if (msg.hwnd == st.hEdit && (msg.message == WM_CHAR || msg.message == WM_KEYUP)) {
            wchar_t buf[256]{};
            GetWindowTextW(st.hEdit, buf, 256);
            rebuild(buf);
        }
    }

    EnableWindow(g.hMain, TRUE);
    DestroyWindow(st.hwnd);
    SetForegroundWindow(g.hMain);
}

void RestoreSession() {
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\LitePad", 0, KEY_READ, &k) != ERROR_SUCCESS) return;
    int count = static_cast<int>(RegReadDw(k, L"SessionCount", 0));
    int active = static_cast<int>(RegReadDw(k, L"SessionActive", 0));
    std::wstring activePath;
    g.restoringSession = true;
    for (int i = 0; i < count && i < 100; ++i) {
        std::wstring path = RegReadStr(k, Indexed(L"SessionFile", i).c_str());
        if (path.empty() || GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        DWORD caret = RegReadDw(k, Indexed(L"SessionCaret", i).c_str(), 0);
        DoFileOpenPath(path);
        if (_wcsicmp(g.filePath.c_str(), path.c_str()) != 0) continue;
        int len = g.curView ? g.curView->Buffer().Length() : 0;
        int pos = static_cast<int>(std::min<DWORD>(caret, static_cast<DWORD>(len)));
        if (g.curView) g.curView->SetSelection(pos, pos, true);
        ApplySyntaxHighlighting(true);
        if (i == active) activePath = path;
    }
    RegCloseKey(k);
    if (!activePath.empty()) {
        StoreActive();
        for (int i = 0; i < static_cast<int>(CurPane().docs.size()); ++i) {
            if (_wcsicmp(CurPane().docs[i]->path.c_str(), activePath.c_str()) == 0) {
                SwitchToDoc(i);
                break;
            }
        }
    }
    g.restoringSession = false;
    RestoreCrashBackups();
    UpdateStatusBar();
}

// ---------------- Tab bar ----------------

LRESULT CALLBACK SplitterWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_LBUTTONDOWN:
            SetCapture(hwnd);
            g.splitDragging = true;
            return 0;
        case WM_MOUSEMOVE:
            if (g.splitDragging && (wParam & MK_LBUTTON)) {
                POINT pt{static_cast<short>(LOWORD(lParam)), 0};
                ClientToScreen(hwnd, &pt);
                ScreenToClient(g.hMain, &pt);
                RECT rc{};
                GetClientRect(g.hMain, &rc);
                int availW = std::max(1, static_cast<int>(rc.right));
                g.splitRatio = std::clamp(static_cast<float>(pt.x) / availW, 0.15f, 0.85f);
                LayoutChildren();
            SyncPathEdit(0);
            SyncPathEdit(1);
            }
            return 0;
        case WM_LBUTTONUP:
        case WM_CAPTURECHANGED:
            g.splitDragging = false;
            if (msg == WM_LBUTTONUP) ReleaseCapture();
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            HBRUSH bg = CreateSolidBrush(g.palette.editorBg);
            FillRect(hdc, &rc, bg);
            DeleteObject(bg);
            int mid = rc.right / 2;
            RECT line{mid, 0, mid + 1, rc.bottom};
            HBRUSH lb = CreateSolidBrush(g.palette.gutterBorder);
            FillRect(hdc, &line, lb);
            DeleteObject(lb);
            EndPaint(hwnd, &ps);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool PaneShowsRightIcons(int pi) {
    return (!g.splitView && pi == 0) || (g.splitView && pi == 1);
}

struct TabBarLayout {
    int tw = 120;
    int pad = 8;
    int closeBox = 18;
    int closeTop = 6;
    int tabsStartX = 0;
    int tabsEnd = 0;
    bool hasRightIcons = false;
    RECT menuRc{};
    RECT plusRc{};
    RECT minimapRc{};
    RECT splitRc{};
    RECT capMinRc{};
    RECT capMaxRc{};
    RECT capCloseRc{};

    RECT TabRect(int i) const { return RECT{tabsStartX + i * tw, 0, tabsStartX + (i + 1) * tw, closeTop * 2 + closeBox}; }
    int tabTop = 0;
    RECT CloseRect(int i) const {
        int r = tabsStartX + (i + 1) * tw - pad;
        return RECT{r - closeBox, closeTop, r, closeTop + closeBox};
    }
};

void EnsureCaptionIconFormat(HWND hwnd);

TabBarLayout ComputeTabBarLayout(const Pane& p, int pi, const RECT& rc) {
    TabBarLayout L{};
    L.hasRightIcons = PaneShowsRightIcons(pi);
    L.pad = DpiScale(g.hMain, 10);
    L.tabTop = DpiScale(g.hMain, 5);
    int tabH = std::max(1, static_cast<int>(rc.bottom) - L.tabTop);
    L.closeBox = DpiScale(g.hMain, 18);
    L.closeTop = L.tabTop + (tabH - L.closeBox) / 2;
    int btnSz = DpiScale(g.hMain, 28);
    int btnTop = L.tabTop + (tabH - btnSz) / 2;
    if (pi == 0) {
        L.menuRc = RECT{DpiScale(g.hMain, 6), btnTop, DpiScale(g.hMain, 6) + btnSz, btnTop + btnSz};
        L.tabsStartX = L.menuRc.right + DpiScale(g.hMain, 6);
    }
    int rightLimit = static_cast<int>(rc.right);
    if (L.hasRightIcons) {
        int capW = DpiScale(g.hMain, 44);
        int capH = static_cast<int>(rc.bottom);
        L.capCloseRc = RECT{rightLimit - capW, 0, rightLimit, capH};
        L.capMaxRc   = RECT{L.capCloseRc.left - capW, 0, L.capCloseRc.left, capH};
        L.capMinRc   = RECT{L.capMaxRc.left - capW, 0, L.capMaxRc.left, capH};
        int rx = L.capMinRc.left - DpiScale(g.hMain, 6);
        L.minimapRc = RECT{rx - btnSz, btnTop, rx, btnTop + btnSz};
        rx = L.minimapRc.left - DpiScale(g.hMain, 4);
        L.splitRc   = RECT{rx - btnSz, btnTop, rx, btnTop + btnSz};
        rightLimit  = L.splitRc.left - DpiScale(g.hMain, 8);
    }
    int plusW = btnSz + DpiScale(g.hMain, 4);
    int availForTabs = std::max(0, rightLimit - L.tabsStartX - plusW);
    int n = std::max<int>(1, static_cast<int>(p.docs.size()));
    L.tw = std::clamp(availForTabs / n, DpiScale(g.hMain, 72), DpiScale(g.hMain, 200));
    L.tabsEnd = std::min(std::max(L.tabsStartX, rightLimit - plusW), L.tabsStartX + static_cast<int>(p.docs.size()) * L.tw);
    L.plusRc = RECT{L.tabsEnd + DpiScale(g.hMain, 4), btnTop,
                    L.tabsEnd + DpiScale(g.hMain, 4) + btnSz, btnTop + btnSz};
    return L;
}

LRESULT CALLBACK TabsWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    int pi = PaneIdxFromHwnd(hwnd);
    Pane& p = g.panes[pi];
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_SIZE:
            p.tabAnimX.clear();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_NCHITTEST: {
            POINT pt{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
            ScreenToClient(hwnd, &pt);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            TabBarLayout L = ComputeTabBarLayout(p, pi, rc);
            if ((pi == 0 && PtInRect(&L.menuRc, pt)) || PtInRect(&L.plusRc, pt) ||
                (L.hasRightIcons && (PtInRect(&L.splitRc, pt) || PtInRect(&L.minimapRc, pt) ||
                                     PtInRect(&L.capMinRc, pt) || PtInRect(&L.capMaxRc, pt) || PtInRect(&L.capCloseRc, pt))) ||
                (pt.x >= L.tabsStartX && pt.x < L.tabsEnd)) {
                return HTCLIENT;
            }
            return HTTRANSPARENT;
        }
        case WM_TIMER: {
            if (wParam == IDT_TAB_ANIM) {
                RECT rc{};
                GetClientRect(hwnd, &rc);
                TabBarLayout L = ComputeTabBarLayout(p, pi, rc);
                bool any = p.tabDragging;
                for (size_t i = 0; i < p.tabAnimX.size(); ++i) {
                    if (p.tabDragging && static_cast<int>(i) == p.tabDragIdx) continue;
                    float target = static_cast<float>(L.tabsStartX + static_cast<int>(i) * L.tw);
                    float dx = target - p.tabAnimX[i];
                    if (std::abs(dx) < 0.5f) p.tabAnimX[i] = target;
                    else { p.tabAnimX[i] += dx * 0.28f; any = true; }
                }
                InvalidateRect(hwnd, nullptr, FALSE);
                if (!any) KillTimer(hwnd, IDT_TAB_ANIM);
            }
            return 0;
        }
        case WM_MOUSEMOVE: {
            POINT pt{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
            RECT rc{};
            GetClientRect(hwnd, &rc);
            TabBarLayout L = ComputeTabBarLayout(p, pi, rc);

            if (p.tabDragIdx >= 0 && (wParam & MK_LBUTTON)) {
                p.tabDragX = pt.x;
                if (!p.tabDragging && std::abs(pt.x - p.tabDragStartX) > DpiScale(hwnd, 5)) {
                    p.tabDragging = true;
                    p.tabAnimX.resize(p.docs.size());
                    for (size_t i = 0; i < p.docs.size(); ++i) p.tabAnimX[i] = static_cast<float>(L.tabsStartX + static_cast<int>(i) * L.tw);
                    SetTimer(hwnd, IDT_TAB_ANIM, 16, nullptr);
                }
                if (p.tabDragging && !p.docs.empty()) {
                    int center = pt.x - p.tabDragOffsetX + L.tw / 2 - L.tabsStartX;
                    int target = std::clamp(center / std::max(1, L.tw), 0, static_cast<int>(p.docs.size()) - 1);
                    if (target != p.tabDragIdx) {
                        Doc* actPtr = PaneActiveDoc(p);
                        Doc* moved = p.docs[p.tabDragIdx];
                        float movedX = p.tabAnimX[p.tabDragIdx];
                        p.docs.erase(p.docs.begin() + p.tabDragIdx);
                        p.docs.insert(p.docs.begin() + target, moved);
                        p.tabAnimX.erase(p.tabAnimX.begin() + p.tabDragIdx);
                        p.tabAnimX.insert(p.tabAnimX.begin() + target, movedX);
                        for (int k = 0; k < static_cast<int>(p.docs.size()); ++k) {
                            if (p.docs[k] == actPtr) { p.activeDoc = k; break; }
                        }
                        p.tabDragIdx = target;
                        p.tabHoverIdx = target;
                        SetTimer(hwnd, IDT_TAB_ANIM, 16, nullptr);
                    }
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }

            int capH = -1;
            if (L.hasRightIcons) {
                if (PtInRect(&L.capMinRc, pt)) capH = 0;
                else if (PtInRect(&L.capMaxRc, pt)) capH = 1;
                else if (PtInRect(&L.capCloseRc, pt)) capH = 2;
            }
            bool menuH  = (pi == 0) && PtInRect(&L.menuRc, pt) != 0;
            bool splitH = (capH < 0) && L.hasRightIcons && PtInRect(&L.splitRc, pt) != 0;
            bool miniH  = (capH < 0) && L.hasRightIcons && !splitH && PtInRect(&L.minimapRc, pt) != 0;
            bool plus   = (capH < 0) && !menuH && !splitH && !miniH && PtInRect(&L.plusRc, pt) != 0;
            bool ch = false;
            int idx = -1;
            if (!menuH && !splitH && !miniH && !plus && pt.x >= L.tabsStartX && pt.x < L.tabsEnd && pt.y >= 0 && pt.y < rc.bottom) {
                int cand = (pt.x - L.tabsStartX) / std::max(1, L.tw);
                if (cand >= 0 && cand < static_cast<int>(p.docs.size())) {
                    idx = cand;
                    RECT cr = L.CloseRect(idx);
                    ch = PtInRect(&cr, pt) != 0;
                }
            }
            if (idx != p.tabHoverIdx || ch != p.tabHoverClose || plus != p.tabHoverPlus ||
                splitH != p.tabHoverSplit || miniH != p.tabHoverMinimap || menuH != p.tabHoverMenu || capH != p.tabHoverCap) {
                p.tabHoverIdx = idx;
                p.tabHoverClose = ch;
                p.tabHoverPlus = plus;
                p.tabHoverSplit = splitH;
                p.tabHoverMinimap = miniH;
                p.tabHoverMenu = menuH;
                p.tabHoverCap = capH;
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tme);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            if (p.tabHoverIdx != -1 || p.tabHoverClose || p.tabHoverPlus || p.tabHoverSplit ||
                p.tabHoverMinimap || p.tabHoverMenu || p.tabHoverCap != -1) {
                p.tabHoverIdx = -1;
                p.tabHoverClose = false;
                p.tabHoverPlus = false;
                p.tabHoverSplit = false;
                p.tabHoverMinimap = false;
                p.tabHoverMenu = false;
                p.tabHoverCap = -1;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_LBUTTONDOWN: {
            POINT pt{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
            RECT rc{};
            GetClientRect(hwnd, &rc);
            TabBarLayout L = ComputeTabBarLayout(p, pi, rc);
            if (pi != g.activePane) FocusPane(pi);
            if (L.hasRightIcons && PtInRect(&L.capMinRc, pt)) {
                SendMessageW(g.hMain, WM_SYSCOMMAND, SC_MINIMIZE, 0);
                return 0;
            }
            if (L.hasRightIcons && PtInRect(&L.capMaxRc, pt)) {
                SendMessageW(g.hMain, WM_SYSCOMMAND, IsZoomed(g.hMain) ? SC_RESTORE : SC_MAXIMIZE, 0);
                return 0;
            }
            if (L.hasRightIcons && PtInRect(&L.capCloseRc, pt)) {
                SendMessageW(g.hMain, WM_CLOSE, 0, 0);
                return 0;
            }
            if (pi == 0 && PtInRect(&L.menuRc, pt) && g.hMainMenu) {
                HMENU pop = CreatePopupMenu();
                int cnt = GetMenuItemCount(g.hMainMenu);
                for (int i = 0; i < cnt; ++i) {
                    if (i == 4 || i == 5) continue; // Syntax & Encoding live in the bottom status bar
                    wchar_t buf[64]{};
                    GetMenuStringW(g.hMainMenu, i, buf, 64, MF_BYPOSITION);
                    HMENU sub = GetSubMenu(g.hMainMenu, i);
                    if (sub) AppendMenuW(pop, MF_POPUP, reinterpret_cast<UINT_PTR>(sub), buf);
                }
                POINT sp{L.menuRc.left, L.menuRc.bottom};
                ClientToScreen(hwnd, &sp);
                TrackPopupMenuEx(pop, TPM_LEFTALIGN | TPM_TOPALIGN, sp.x, sp.y, g.hMain, nullptr);
                while (GetMenuItemCount(pop) > 0) RemoveMenu(pop, 0, MF_BYPOSITION);
                DestroyMenu(pop);
                return 0;
            }
            if (L.hasRightIcons && PtInRect(&L.splitRc, pt)) {
                ToggleSplitView();
                return 0;
            }
            if (L.hasRightIcons && PtInRect(&L.minimapRc, pt)) {
                g.showMinimap = !g.showMinimap;
                SaveSettings();
                LayoutChildren();
            SyncPathEdit(0);
            SyncPathEdit(1);
                UpdateMenuChecks();
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (PtInRect(&L.plusRc, pt)) {
                NewDocTab();
                return 0;
            }
            if (pt.x >= L.tabsStartX && pt.x < L.tabsEnd && pt.y >= 0 && pt.y < rc.bottom) {
                int idx = (pt.x - L.tabsStartX) / std::max(1, L.tw);
                if (idx >= 0 && idx < static_cast<int>(p.docs.size())) {
                    RECT cr = L.CloseRect(idx);
                    if (PtInRect(&cr, pt)) {
                        CloseDoc(pi, idx);
                    } else {
                        SwitchToDoc(pi, idx);
                        p.tabDragIdx = idx;
                        p.tabDragStartX = pt.x;
                        p.tabDragX = pt.x;
                        p.tabDragOffsetX = pt.x - (L.tabsStartX + idx * L.tw);
                        p.tabDragging = false;
                        SetCapture(hwnd);
                    }
                }
                return 0;
            }
            ReleaseCapture();
            SendMessageW(g.hMain, WM_NCLBUTTONDOWN, HTCAPTION, 0);
            return 0;
        }
        case WM_LBUTTONUP:
        case WM_CAPTURECHANGED:
            p.tabDragIdx = -1;
            p.tabDragging = false;
            if (msg == WM_LBUTTONUP) ReleaseCapture();
            SetTimer(hwnd, IDT_TAB_ANIM, 16, nullptr);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_RBUTTONUP: {
            POINT pt{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
            RECT rc{};
            GetClientRect(hwnd, &rc);
            TabBarLayout L = ComputeTabBarLayout(p, pi, rc);
            if (pt.x >= L.tabsStartX && pt.x < L.tabsEnd && pt.y >= 0 && pt.y < rc.bottom) {
                int idx = (pt.x - L.tabsStartX) / std::max(1, L.tw);
                if (idx >= 0 && idx < static_cast<int>(p.docs.size())) {
                    std::wstring docPath = p.docs[idx]->path;
                    HMENU pop = CreatePopupMenu();
                    AppendMenuW(pop, MF_STRING, 1, L"Close");
                    AppendMenuW(pop, MF_STRING | (p.docs.size() <= 1 ? MF_GRAYED : 0), 2, L"Close Others");
                    AppendMenuW(pop, MF_STRING, 3, L"Close All");
                    AppendMenuW(pop, MF_SEPARATOR, 0, nullptr);
                    AppendMenuW(pop, MF_STRING | (docPath.empty() ? MF_GRAYED : 0), 4, L"Copy Path");
                    AppendMenuW(pop, MF_STRING | (docPath.empty() ? MF_GRAYED : 0), 5, L"Reveal in File Explorer");
                    POINT sp = pt;
                    ClientToScreen(hwnd, &sp);
                    int cmd = TrackPopupMenuEx(pop, TPM_RETURNCMD | TPM_RIGHTBUTTON, sp.x, sp.y, g.hMain, nullptr);
                    DestroyMenu(pop);
                    if (cmd == 1) CloseDoc(pi, idx);
                    else if (cmd == 2) {
                        for (int k = static_cast<int>(p.docs.size()) - 1; k >= 0; --k) {
                            if (k != idx) CloseDoc(pi, k);
                        }
                    } else if (cmd == 3) {
                        for (int k = static_cast<int>(p.docs.size()) - 1; k >= 0; --k) CloseDoc(pi, k);
                    } else if (cmd == 4 && !docPath.empty()) {
                        if (OpenClipboard(g.hMain)) {
                            EmptyClipboard();
                            HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, (docPath.size() + 1) * sizeof(wchar_t));
                            if (hg) {
                                memcpy(GlobalLock(hg), docPath.c_str(), (docPath.size() + 1) * sizeof(wchar_t));
                                GlobalUnlock(hg);
                                SetClipboardData(CF_UNICODETEXT, hg);
                            }
                            CloseClipboard();
                        }
                    } else if (cmd == 5 && !docPath.empty()) {
                        std::wstring arg = L"/select,\"" + docPath + L"\"";
                        ShellExecuteW(nullptr, L"open", L"explorer.exe", arg.c_str(), nullptr, SW_SHOWNORMAL);
                    }
                }
            }
            return 0;
        }
        case WM_MBUTTONUP: {
            POINT pt{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
            RECT rc{};
            GetClientRect(hwnd, &rc);
            TabBarLayout L = ComputeTabBarLayout(p, pi, rc);
            if (pt.x >= L.tabsStartX && pt.x < L.tabsEnd && pt.y >= 0 && pt.y < rc.bottom) {
                int idx = (pt.x - L.tabsStartX) / std::max(1, L.tw);
                if (idx >= 0 && idx < static_cast<int>(p.docs.size())) CloseDoc(pi, idx);
            }
            return 0;
        }
        case WM_LBUTTONDBLCLK: {
            POINT pt{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
            RECT rc{};
            GetClientRect(hwnd, &rc);
            TabBarLayout L = ComputeTabBarLayout(p, pi, rc);
            if (L.hasRightIcons && PtInRect(&L.splitRc, pt)) { ToggleSplitView(); return 0; }
            if (L.hasRightIcons && PtInRect(&L.minimapRc, pt)) {
                g.showMinimap = !g.showMinimap;
                SaveSettings(); LayoutChildren(); UpdateMenuChecks();
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (PtInRect(&L.plusRc, pt)) { if (pi != g.activePane) FocusPane(pi); NewDocTab(); return 0; }
            if (pt.x >= L.tabsEnd) {
                SendMessageW(g.hMain, WM_SYSCOMMAND, IsZoomed(g.hMain) ? SC_RESTORE : SC_MAXIMIZE, 0);
            }
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd, &ps);
            RECT rc{};
            GetClientRect(hwnd, &rc);

            if (p.rtTabs.Ensure(hwnd)) {
                EnsureCaptionIconFormat(hwnd);
                p.rtTabs.rt->BeginDraw();
                p.rtTabs.rt->Clear(ToD2DColor(g.palette.sideBg));
                p.rtTabs.Fill(D2D1::RectF(0.0f, static_cast<float>(rc.bottom - 1),
                                          static_cast<float>(rc.right), static_cast<float>(rc.bottom)),
                              g.palette.gutterBorder, 0.7f);

                float fontPx = static_cast<float>(DpiScale(hwnd, 13));
                EnsureTabFormat(fontPx);
                IDWriteTextFormat* fmt = g.fmtTab;

                TabBarLayout L = ComputeTabBarLayout(p, pi, rc);
                int tw = L.tw;
                float pad = static_cast<float>(L.pad);
                float closeBox = static_cast<float>(L.closeBox);
                float closeTop = static_cast<float>(L.closeTop);
                COLORREF hoverBg = g.palette.isDark ? RGB(48, 48, 48) : RGB(228, 232, 238);
                COLORREF pillBg  = g.palette.isDark ? RGB(64, 64, 64) : RGB(212, 217, 226);

                auto drawTab = [&](int i, float xPos, bool floating) {
                    std::wstring title;
                    bool modified = false;
                    GetDocTabInfo(p, pi, i, title, modified);
                    bool active = (i == p.activeDoc);
                    bool hovTab = (!p.tabDragging && i == p.tabHoverIdx);

                    COLORREF hovBg = g.palette.isDark ? RGB(49, 49, 54) : RGB(226, 226, 230);
                    float topInset = static_cast<float>(L.tabTop);
                    float rad = static_cast<float>(DpiScale(hwnd, 7));
                    if (floating) {
                        D2D1_ROUNDED_RECT shRr = D2D1::RoundedRect(
                            D2D1::RectF(xPos - 2.0f, topInset - 1.0f, xPos + tw + 2.0f, static_cast<float>(rc.bottom) + rad),
                            rad + 1.0f, rad + 1.0f);
                        p.rtTabs.FillRound(shRr, RGB(0, 0, 0), g.palette.isDark ? 0.28f : 0.10f);
                    }
                    if (active || floating) {
                        D2D1_ROUNDED_RECT topRr = D2D1::RoundedRect(
                            D2D1::RectF(xPos, topInset, xPos + tw, static_cast<float>(rc.bottom) + rad), rad, rad);
                        p.rtTabs.FillRound(topRr, g.palette.editorBg);
                    } else if (hovTab) {
                        float inset = static_cast<float>(DpiScale(hwnd, 3));
                        D2D1_ROUNDED_RECT hovRr = D2D1::RoundedRect(
                            D2D1::RectF(xPos + inset, topInset + 1.0f, xPos + tw - inset, static_cast<float>(rc.bottom) - inset),
                            static_cast<float>(DpiScale(hwnd, 6)), static_cast<float>(DpiScale(hwnd, 6)));
                        p.rtTabs.FillRound(hovRr, hovBg);
                    }

                    D2D1_RECT_F closeRc = D2D1::RectF(xPos + tw - pad - closeBox, closeTop,
                                                      xPos + tw - pad, closeTop + closeBox);
                    D2D1_RECT_F textRc = D2D1::RectF(xPos + pad + DpiScale(hwnd, 2), topInset,
                                                     closeRc.left - DpiScale(hwnd, 4), static_cast<float>(rc.bottom));
                    if (fmt) {
                        COLORREF tc = (active || floating) ? g.palette.editorText
                                                           : (hovTab ? g.palette.statusText : g.palette.gutterText);
                        p.rtTabs.brush->SetColor(ToD2DColor(tc));
                        p.rtTabs.rt->DrawText(title.c_str(), static_cast<UINT32>(title.size()), fmt, textRc, p.rtTabs.brush);
                    }

                    if (hovTab && p.tabHoverClose) {
                        p.rtTabs.FillRound(D2D1::RoundedRect(closeRc, 3.0f, 3.0f), pillBg);
                    }
                    float cx = (closeRc.left + closeRc.right) * 0.5f;
                    float cy = (closeRc.top + closeRc.bottom) * 0.5f;
                    COLORREF gc = (hovTab && p.tabHoverClose) ? g.palette.editorText
                                                              : (active ? g.palette.statusText : g.palette.gutterText);
                    p.rtTabs.brush->SetColor(ToD2DColor(gc));
                    if (modified && !(hovTab && p.tabHoverClose)) {
                        float r = static_cast<float>(std::max(3, DpiScale(hwnd, 3)));
                        p.rtTabs.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r, r), p.rtTabs.brush);
                    } else {
                        float r = static_cast<float>(DpiScale(hwnd, 4));
                        float sw = static_cast<float>(std::max(1, DpiScale(hwnd, 1)));
                        p.rtTabs.rt->DrawLine(D2D1::Point2F(cx - r, cy - r), D2D1::Point2F(cx + r, cy + r), p.rtTabs.brush, sw);
                        p.rtTabs.rt->DrawLine(D2D1::Point2F(cx + r, cy - r), D2D1::Point2F(cx - r, cy + r), p.rtTabs.brush, sw);
                    }
                };

                for (int i = 0; i < static_cast<int>(p.docs.size()); ++i) {
                    if (p.tabDragging && i == p.tabDragIdx) continue;
                    float xPos = (i < static_cast<int>(p.tabAnimX.size())) ? p.tabAnimX[i] : static_cast<float>(L.tabsStartX + i * L.tw);
                    drawTab(i, xPos, false);
                }
                if (p.tabDragging && p.tabDragIdx >= 0 && p.tabDragIdx < static_cast<int>(p.docs.size())) {
                    int maxX = L.tabsStartX + std::max(0, (static_cast<int>(p.docs.size()) - 1) * L.tw);
                    float dragX = static_cast<float>(std::clamp(p.tabDragX - p.tabDragOffsetX, L.tabsStartX, maxX));
                    drawTab(p.tabDragIdx, dragX, true);
                }

                if (pi == 0) {
                    D2D1_RECT_F mRc = D2D1::RectF(static_cast<float>(L.menuRc.left), static_cast<float>(L.menuRc.top),
                                                  static_cast<float>(L.menuRc.right), static_cast<float>(L.menuRc.bottom));
                    if (p.tabHoverMenu) p.rtTabs.FillRound(D2D1::RoundedRect(mRc, 3.0f, 3.0f), pillBg);
                    float cx = (mRc.left + mRc.right) * 0.5f;
                    float cy = (mRc.top + mRc.bottom) * 0.5f;
                    float hw = static_cast<float>(DpiScale(hwnd, 6));
                    float dy = static_cast<float>(DpiScale(hwnd, 4));
                    float sw = static_cast<float>(std::max(1, DpiScale(hwnd, 1)));
                    p.rtTabs.brush->SetColor(ToD2DColor(p.tabHoverMenu ? g.palette.editorText : g.palette.gutterText));
                    p.rtTabs.rt->DrawLine(D2D1::Point2F(cx - hw, cy - dy), D2D1::Point2F(cx + hw, cy - dy), p.rtTabs.brush, sw);
                    p.rtTabs.rt->DrawLine(D2D1::Point2F(cx - hw, cy),      D2D1::Point2F(cx + hw, cy),      p.rtTabs.brush, sw);
                    p.rtTabs.rt->DrawLine(D2D1::Point2F(cx - hw, cy + dy), D2D1::Point2F(cx + hw, cy + dy), p.rtTabs.brush, sw);
                }

                // '+' new-tab button
                {
                    D2D1_RECT_F plusRc = D2D1::RectF(static_cast<float>(L.plusRc.left), static_cast<float>(L.plusRc.top),
                                                     static_cast<float>(L.plusRc.right), static_cast<float>(L.plusRc.bottom));
                    if (p.tabHoverPlus) p.rtTabs.FillRound(D2D1::RoundedRect(plusRc, 3.0f, 3.0f), pillBg);
                    float cx = (plusRc.left + plusRc.right) * 0.5f;
                    float cy = (plusRc.top + plusRc.bottom) * 0.5f;
                    float r = static_cast<float>(DpiScale(hwnd, 4));
                    float sw = static_cast<float>(std::max(1, DpiScale(hwnd, 1)));
                    p.rtTabs.brush->SetColor(ToD2DColor(p.tabHoverPlus ? g.palette.editorText : g.palette.gutterText));
                    p.rtTabs.rt->DrawLine(D2D1::Point2F(cx - r, cy), D2D1::Point2F(cx + r, cy), p.rtTabs.brush, sw);
                    p.rtTabs.rt->DrawLine(D2D1::Point2F(cx, cy - r), D2D1::Point2F(cx, cy + r), p.rtTabs.brush, sw);
                }

                // Minimap & Split view toggle buttons (only on the rightmost pane)
                if (L.hasRightIcons) {
                    COLORREF accentBg = g.palette.isDark ? RGB(42, 66, 94) : RGB(214, 232, 250);
                    COLORREF accentFg = g.palette.isDark ? RGB(112, 184, 255) : RGB(0, 102, 204);
                    D2D1_RECT_F miniRc = D2D1::RectF(static_cast<float>(L.minimapRc.left), static_cast<float>(L.minimapRc.top),
                                                     static_cast<float>(L.minimapRc.right), static_cast<float>(L.minimapRc.bottom));
                    if (g.showMinimap || p.tabHoverMinimap) {
                        p.rtTabs.FillRound(D2D1::RoundedRect(miniRc, 5.0f, 5.0f), g.showMinimap ? accentBg : pillBg);
                    }
                    {
                        float cx = (miniRc.left + miniRc.right) * 0.5f;
                        float cy = (miniRc.top + miniRc.bottom) * 0.5f;
                        float hw = static_cast<float>(DpiScale(hwnd, 6));
                        float hh = static_cast<float>(DpiScale(hwnd, 5));
                        float sw = static_cast<float>(std::max(1, DpiScale(hwnd, 1)));
                        COLORREF mc = g.showMinimap ? accentFg : (p.tabHoverMinimap ? g.palette.editorText : g.palette.gutterText);
                        p.rtTabs.brush->SetColor(ToD2DColor(mc));
                        p.rtTabs.rt->DrawRectangle(D2D1::RectF(cx - hw, cy - hh, cx + hw, cy + hh), p.rtTabs.brush, sw);
                        p.rtTabs.rt->DrawLine(D2D1::Point2F(cx + hw * 0.3f, cy - hh), D2D1::Point2F(cx + hw * 0.3f, cy + hh), p.rtTabs.brush, sw);
                    }

                    D2D1_RECT_F splitRc = D2D1::RectF(static_cast<float>(L.splitRc.left), static_cast<float>(L.splitRc.top),
                                                      static_cast<float>(L.splitRc.right), static_cast<float>(L.splitRc.bottom));
                    if (g.splitView || p.tabHoverSplit) {
                        p.rtTabs.FillRound(D2D1::RoundedRect(splitRc, 5.0f, 5.0f), g.splitView ? accentBg : pillBg);
                    }
                    float cx = (splitRc.left + splitRc.right) * 0.5f;
                    float cy = (splitRc.top + splitRc.bottom) * 0.5f;
                    float hw = static_cast<float>(DpiScale(hwnd, 6));
                    float hh = static_cast<float>(DpiScale(hwnd, 5));
                    float sw = static_cast<float>(std::max(1, DpiScale(hwnd, 1)));
                    COLORREF sc = g.splitView ? accentFg : (p.tabHoverSplit ? g.palette.editorText : g.palette.gutterText);
                    p.rtTabs.brush->SetColor(ToD2DColor(sc));
                    p.rtTabs.rt->DrawRectangle(D2D1::RectF(cx - hw, cy - hh, cx + hw, cy + hh), p.rtTabs.brush, sw);
                    p.rtTabs.rt->DrawLine(D2D1::Point2F(cx, cy - hh), D2D1::Point2F(cx, cy + hh), p.rtTabs.brush, sw);

                    auto drawCap = [&](const RECT& r, int id, const wchar_t* glyph, bool isClose) {
                        bool hov = (p.tabHoverCap == id);
                        D2D1_RECT_F fr = D2D1::RectF(static_cast<float>(r.left), static_cast<float>(r.top),
                                                     static_cast<float>(r.right), static_cast<float>(r.bottom));
                        if (isClose && hov) {
                            p.rtTabs.Fill(fr, RGB(196, 43, 28));
                            p.rtTabs.brush->SetColor(ToD2DColor(RGB(255, 255, 255)));
                        } else {
                            if (hov) p.rtTabs.Fill(fr, pillBg);
                            p.rtTabs.brush->SetColor(ToD2DColor(g.palette.editorText));
                        }
                        if (g.fmtIcon10) p.rtTabs.rt->DrawText(glyph, 1, g.fmtIcon10, fr, p.rtTabs.brush);
                    };
                    drawCap(L.capMinRc,   0, L"\uE921", false);
                    drawCap(L.capMaxRc,   1, IsZoomed(g.hMain) ? L"\uE923" : L"\uE922", false);
                    drawCap(L.capCloseRc, 2, L"\uE8BB", true);
                }

                if (p.rtTabs.rt->EndDraw() == D2DERR_RECREATE_TARGET) p.rtTabs.Discard();
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void ToggleFileReadOnly(const std::wstring& path) {
    if (!ToggleFileReadOnlyAttr(path)) return;
    for (int i = 0; i < 2; ++i) {
        if (g.panes[i].hPathBar) InvalidateRect(g.panes[i].hPathBar, nullptr, FALSE);
    }
    UpdateStatusBar();
}

void EnsurePathFont(HWND hwnd) {
    UINT dpi = hwnd ? GetDpiForWindow(hwnd) : 96;
    if (dpi == 0) dpi = 96;
    if (g.pathFont && g.pathFontDpi == dpi) return;
    if (g.pathFont) {
        DeleteObject(g.pathFont);
        g.pathFont = nullptr;
    }
    g.pathFontDpi = dpi;
    int px = MulDiv(13, static_cast<int>(dpi), 96);
    g.pathFont = CreateFontW(-px, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    for (int i = 0; i < 2; ++i) {
        if (g.panes[i].hPathEdit && g.pathFont) {
            SendMessageW(g.panes[i].hPathEdit, WM_SETFONT, reinterpret_cast<WPARAM>(g.pathFont), TRUE);
        }
    }
}

void SyncPathEdit(int pi) {
    if (pi < 0 || pi > 1) return;
    Pane& p = g.panes[pi];
    if (!p.hPathEdit || !p.hPathBar) return;
    EnsurePathFont(p.hPathBar);
    const std::wstring& path = (pi == g.activePane) ? g.filePath : (PaneActiveDoc(p) ? PaneActiveDoc(p)->path : std::wstring{});
    const wchar_t* want = path.empty() ? L"Untitled" : path.c_str();
    wchar_t cur[MAX_PATH + 4]{};
    GetWindowTextW(p.hPathEdit, cur, MAX_PATH + 4);
    if (wcscmp(cur, want) != 0) SetWindowTextW(p.hPathEdit, want);
    RECT rc{};
    GetClientRect(p.hPathBar, &rc);
    int btnW = DpiScale(p.hPathBar, 22);
    int rx = static_cast<int>(rc.right) - DpiScale(p.hPathBar, 6);
    int expLeft = rx - btnW;
    int roW = DpiScale(p.hPathBar, 28);
    int roLeft = expLeft - DpiScale(p.hPathBar, 4) - roW;
    int rightLim = IsFileReadOnly(path) ? roLeft : expLeft;
    int x = DpiScale(p.hPathBar, 10);
    int textH = DpiScale(p.hPathBar, 21);
    if (g.pathFont) {
        HDC dc = GetDC(p.hPathEdit);
        if (dc) {
            HGDIOBJ old = SelectObject(dc, g.pathFont);
            TEXTMETRICW tm{};
            if (GetTextMetricsW(dc, &tm)) {
                textH = tm.tmHeight + 2;
            }
            SelectObject(dc, old);
            ReleaseDC(p.hPathEdit, dc);
        }
    }
    textH = std::min<int>(std::max<int>(1, static_cast<int>(rc.bottom) - 2), textH);
    int y = std::max(1, (static_cast<int>(rc.bottom) - textH) / 2);
    MoveWindow(p.hPathEdit, x, y, std::max<int>(20, rightLim - DpiScale(p.hPathBar, 6) - x), textH, TRUE);
}

LRESULT CALLBACK PathBarWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_ERASEBKGND) return 1;
    int pi = PaneIdxFromHwnd(hwnd);
    if (msg == WM_SIZE) {
        SyncPathEdit(pi);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    if (msg == WM_CTLCOLORSTATIC) {
        HDC dc = reinterpret_cast<HDC>(wParam);
        SetTextColor(dc, g.palette.statusText);
        SetBkColor(dc, g.palette.editorBg);
        return reinterpret_cast<LRESULT>(g.pathEditBrush);
    }
    Pane& p = g.panes[pi];
    const std::wstring& path = (pi == g.activePane) ? g.filePath : (PaneActiveDoc(p) ? PaneActiveDoc(p)->path : std::wstring{});

    auto getBtnRects = [&](const RECT& rc, RECT& roRc, RECT& expRc) {
        int btnW = DpiScale(hwnd, 22);
        int btnH = DpiScale(hwnd, 18);
        int top = (static_cast<int>(rc.bottom) - btnH) / 2;
        int rx = static_cast<int>(rc.right) - DpiScale(hwnd, 6);
        expRc = RECT{rx - btnW, top, rx, top + btnH};
        int roW = DpiScale(hwnd, 28);
        roRc = RECT{expRc.left - DpiScale(hwnd, 4) - roW, top, expRc.left - DpiScale(hwnd, 4), top + btnH};
    };

    if (msg == WM_MOUSEMOVE) {
        RECT rc{}, roRc{}, expRc{};
        GetClientRect(hwnd, &rc);
        getBtnRects(rc, roRc, expRc);
        POINT pt{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
        int hov = -1;
        if (!path.empty()) {
            if (IsFileReadOnly(path) && PtInRect(&roRc, pt)) hov = 0;
            else if (PtInRect(&expRc, pt)) hov = 2;
        }
        if (hov != p.pbHoverBtn) {
            p.pbHoverBtn = hov;
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&tme);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    if (msg == WM_MOUSELEAVE) {
        if (p.pbHoverBtn != -1) {
            p.pbHoverBtn = -1;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    if (msg == WM_LBUTTONDOWN) {
        if (pi != g.activePane) FocusPane(pi);
        if (!path.empty()) {
            RECT rc{}, roRc{}, expRc{};
            GetClientRect(hwnd, &rc);
            getBtnRects(rc, roRc, expRc);
            POINT pt{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
            if (IsFileReadOnly(path) && PtInRect(&roRc, pt)) {
                ToggleFileReadOnly(path);
                return 0;
            }
            if (PtInRect(&expRc, pt)) {
                std::wstring arg = L"/select,\"" + path + L"\"";
                ShellExecuteW(nullptr, L"open", L"explorer.exe", arg.c_str(), nullptr, SW_SHOWNORMAL);
                return 0;
            }
        }
        return 0;
    }
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc{};
        GetClientRect(hwnd, &rc);

        HDC memDc = CreateCompatibleDC(hdc);
        HBITMAP bmp = CreateCompatibleBitmap(hdc, std::max<int>(1, rc.right), std::max<int>(1, rc.bottom));
        HBITMAP oldBmp = static_cast<HBITMAP>(SelectObject(memDc, bmp));

        HBRUSH bg = CreateSolidBrush(g.palette.editorBg);
        FillRect(memDc, &rc, bg);
        DeleteObject(bg);

        RECT line{0, rc.bottom - 1, rc.right, rc.bottom};
        HBRUSH lb = CreateSolidBrush(g.palette.gutterBorder);
        FillRect(memDc, &line, lb);
        DeleteObject(lb);

        RECT roRc{}, expRc{};
        getBtnRects(rc, roRc, expRc);
        bool ro = IsFileReadOnly(path);

        HFONT old = static_cast<HFONT>(SelectObject(memDc, g.uiFont));
        SetBkMode(memDc, TRANSPARENT);
        COLORREF pill = BlendColor(g.palette.editorText, g.palette.editorBg, 10);
        auto drawPill = [&](const RECT& r, bool hov) {
            if (!hov) return;
            HBRUSH pb = CreateSolidBrush(pill);
            HPEN np = CreatePen(PS_SOLID, 1, pill);
            HGDIOBJ ob = SelectObject(memDc, pb);
            HGDIOBJ op = SelectObject(memDc, np);
            RoundRect(memDc, r.left, r.top, r.right, r.bottom, 4, 4);
            SelectObject(memDc, ob);
            SelectObject(memDc, op);
            DeleteObject(pb);
            DeleteObject(np);
        };

        if (!path.empty()) {
            if (ro) {
                drawPill(roRc, p.pbHoverBtn == 0);
                SetTextColor(memDc, g.palette.isDark ? RGB(230, 175, 90) : RGB(180, 95, 20));
                DrawTextW(memDc, L"RO", 2, &roRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }
            // Explorer folder icon
            drawPill(expRc, p.pbHoverBtn == 2);
            {
                HPEN pen = CreatePen(PS_SOLID, 1, p.pbHoverBtn == 2 ? g.palette.editorText : g.palette.gutterText);
                HGDIOBJ op = SelectObject(memDc, pen);
                HGDIOBJ ob = SelectObject(memDc, GetStockObject(NULL_BRUSH));
                int cx = (expRc.left + expRc.right) / 2;
                int cy = (expRc.top + expRc.bottom) / 2;
                int hw = DpiScale(hwnd, 5);
                int hh = DpiScale(hwnd, 4);
                Rectangle(memDc, cx - hw, cy - hh + 1, cx + hw, cy + hh);
                MoveToEx(memDc, cx - hw, cy - hh + 1, nullptr);
                LineTo(memDc, cx - hw + 4, cy - hh - 1);
                LineTo(memDc, cx, cy - hh - 1);
                LineTo(memDc, cx + 2, cy - hh + 1);
                SelectObject(memDc, ob);
                SelectObject(memDc, op);
                DeleteObject(pen);
            }
        }
        SelectObject(memDc, old);

        BitBlt(hdc, 0, 0, rc.right, rc.bottom, memDc, 0, 0, SRCCOPY);
        SelectObject(memDc, oldBmp);
        DeleteObject(bmp);
        DeleteDC(memDc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK StatusWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_SIZE) { InvalidateRect(hwnd, nullptr, FALSE); return 0; }
    if (msg == WM_MOUSEMOVE) {
        POINT pt{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
        int hov = -1;
        if (PtInRect(&g.stPosRc, pt)) hov = 0;
        else if (!IsRectEmpty(&g.stRoRc) && PtInRect(&g.stRoRc, pt)) hov = 1;
        else if (PtInRect(&g.stSyntaxRc, pt)) hov = 2;
        else if (PtInRect(&g.stEncRc, pt)) hov = 3;
        else if (PtInRect(&g.stEolRc, pt)) hov = 4;
        else if (PtInRect(&g.stZoomRc, pt)) hov = 5;
        if (hov != g.stHoverSeg) {
            g.stHoverSeg = hov;
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&tme);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    if (msg == WM_MOUSELEAVE) {
        if (g.stHoverSeg != -1) {
            g.stHoverSeg = -1;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    if (msg == WM_LBUTTONDOWN) {
        POINT pt{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
        if (PtInRect(&g.stPosRc, pt)) {
            SendMessageW(g.hMain, WM_COMMAND, IDM_SEARCH_GOTO, 0);
        } else if (!IsRectEmpty(&g.stRoRc) && PtInRect(&g.stRoRc, pt)) {
            ToggleFileReadOnly(g.filePath);
        } else if (PtInRect(&g.stSyntaxRc, pt) && g.hMainMenu) {
            HMENU sub = GetSubMenu(g.hMainMenu, 4);
            if (sub) {
                POINT sp{g.stSyntaxRc.left, g.stSyntaxRc.top};
                ClientToScreen(hwnd, &sp);
                TrackPopupMenuEx(sub, TPM_LEFTALIGN | TPM_BOTTOMALIGN, sp.x, sp.y, g.hMain, nullptr);
            }
        } else if ((PtInRect(&g.stEncRc, pt) || PtInRect(&g.stEolRc, pt)) && g.hMainMenu) {
            HMENU sub = GetSubMenu(g.hMainMenu, 5);
            if (sub) {
                POINT sp{g.stEncRc.left, g.stEncRc.top};
                ClientToScreen(hwnd, &sp);
                TrackPopupMenuEx(sub, TPM_LEFTALIGN | TPM_BOTTOMALIGN, sp.x, sp.y, g.hMain, nullptr);
            }
        } else if (PtInRect(&g.stZoomRc, pt)) {
            SendMessageW(g.hMain, WM_COMMAND, IDM_VIEW_ZOOMRESET, 0);
        }
        return 0;
    }
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc{};
        GetClientRect(hwnd, &rc);

        HDC memDc = CreateCompatibleDC(hdc);
        HBITMAP bmp = CreateCompatibleBitmap(hdc, std::max<int>(1, rc.right), std::max<int>(1, rc.bottom));
        HBITMAP oldBmp = static_cast<HBITMAP>(SelectObject(memDc, bmp));

        HBRUSH bgBrush = CreateSolidBrush(g.palette.statusBg);
        FillRect(memDc, &rc, bgBrush);
        DeleteObject(bgBrush);

        HPEN borderPen = CreatePen(PS_SOLID, 1, g.palette.statusBorder);
        HPEN oldPen = static_cast<HPEN>(SelectObject(memDc, borderPen));
        MoveToEx(memDc, 0, 0, nullptr);
        LineTo(memDc, rc.right, 0);
        SelectObject(memDc, oldPen);
        DeleteObject(borderPen);

        if (!g.statusFont) {
            int fontPx = DpiScale(hwnd, 13);
            g.statusFont = CreateFontW(-fontPx, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                       CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        }
        HFONT oldFont = static_cast<HFONT>(SelectObject(memDc, g.statusFont));
        SetBkMode(memDc, TRANSPARENT);
        SetTextColor(memDc, g.palette.statusText);

        COLORREF pill = BlendColor(g.palette.editorText, g.palette.statusBg, 14);
        auto drawHover = [&](const RECT& r, int seg) {
            if (g.stHoverSeg != seg) return;
            HBRUSH pb = CreateSolidBrush(pill);
            HPEN np = CreatePen(PS_SOLID, 1, pill);
            HGDIOBJ ob = SelectObject(memDc, pb);
            HGDIOBJ op = SelectObject(memDc, np);
            RoundRect(memDc, r.left, r.top + 2, r.right, r.bottom - 2, 4, 4);
            SelectObject(memDc, ob);
            SelectObject(memDc, op);
            DeleteObject(pb);
            DeleteObject(np);
        };

        int line = 1, col = 1;
        if (g.hEdit) GetCursorLineCol(line, col);

        wchar_t leftText[128]{};
        wsprintfW(leftText, L"Ln %d, Col %d", line, col);
        SIZE szPos{};
        GetTextExtentPoint32W(memDc, leftText, lstrlenW(leftText), &szPos);
        int pad = DpiScale(hwnd, 8);
        g.stPosRc = RECT{DpiScale(hwnd, 6), 1, DpiScale(hwnd, 6) + szPos.cx + pad * 2, rc.bottom};
        drawHover(g.stPosRc, 0);
        DrawTextW(memDc, leftText, -1, &g.stPosRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        if (IsFileReadOnly(g.filePath)) {
            SIZE szRo{};
            GetTextExtentPoint32W(memDc, L"RO", 2, &szRo);
            g.stRoRc = RECT{g.stPosRc.right + DpiScale(hwnd, 4), 1, g.stPosRc.right + DpiScale(hwnd, 4) + szRo.cx + pad * 2, rc.bottom};
            drawHover(g.stRoRc, 1);
            SetTextColor(memDc, g.palette.isDark ? RGB(230, 175, 90) : RGB(180, 95, 20));
            DrawTextW(memDc, L"RO", 2, &g.stRoRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SetTextColor(memDc, g.palette.statusText);
        } else {
            g.stRoRc = RECT{};
        }

        const wchar_t* synTxt = GetSyntaxDisplayName(g.syntax);
        const wchar_t* encTxt = GetEncodingDisplayName(g.encoding);
        const wchar_t* eolTxt = GetLineEndingDisplayName(g.lineEnding);
        wchar_t zoomTxt[32]{};
        wsprintfW(zoomTxt, L"%d%%", g.zoomPercent);

        auto measureW = [&](const wchar_t* s) {
            SIZE sz{};
            GetTextExtentPoint32W(memDc, s, lstrlenW(s), &sz);
            return sz.cx + pad * 2;
        };
        int rx = rc.right - DpiScale(hwnd, 6);
        int zw = measureW(zoomTxt);
        g.stZoomRc = RECT{rx - zw, 1, rx, rc.bottom};
        rx = g.stZoomRc.left - DpiScale(hwnd, 2);
        int ew = measureW(eolTxt);
        g.stEolRc = RECT{rx - ew, 1, rx, rc.bottom};
        rx = g.stEolRc.left - DpiScale(hwnd, 2);
        int cw = measureW(encTxt);
        g.stEncRc = RECT{rx - cw, 1, rx, rc.bottom};
        rx = g.stEncRc.left - DpiScale(hwnd, 2);
        int sw = measureW(synTxt);
        g.stSyntaxRc = RECT{rx - sw, 1, rx, rc.bottom};

        drawHover(g.stSyntaxRc, 2);
        DrawTextW(memDc, synTxt, -1, &g.stSyntaxRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        drawHover(g.stEncRc, 3);
        DrawTextW(memDc, encTxt, -1, &g.stEncRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        drawHover(g.stEolRc, 4);
        DrawTextW(memDc, eolTxt, -1, &g.stEolRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        drawHover(g.stZoomRc, 5);
        DrawTextW(memDc, zoomTxt, -1, &g.stZoomRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        SelectObject(memDc, oldFont);
        BitBlt(hdc, 0, 0, rc.right, rc.bottom, memDc, 0, 0, SRCCOPY);
        SelectObject(memDc, oldBmp);
        DeleteObject(bmp);
        DeleteDC(memDc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

INT_PTR CALLBACK GoToLineDlgProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM) {
    if (msg == WM_INITDIALOG) {
        int line = 1, col = 1;
        GetCursorLineCol(line, col);
        SetDlgItemInt(hDlg, IDC_GOTOLINE_EDIT, static_cast<UINT>(line), FALSE);
        SendDlgItemMessageW(hDlg, IDC_GOTOLINE_EDIT, EM_SETSEL, 0, -1);
        return TRUE;
    }
    if (msg == WM_COMMAND) {
        if (LOWORD(wParam) == IDOK) {
            BOOL ok = FALSE;
            UINT target = GetDlgItemInt(hDlg, IDC_GOTOLINE_EDIT, &ok, FALSE);
            if (ok && target >= 1) {
                if (g.curView) {
                    int maxLine = std::max(1, g.curView->Buffer().LineCount());
                    int lineIdx = std::clamp(static_cast<int>(target) - 1, 0, maxLine - 1);
                    int charIdx = g.curView->Buffer().LineStart(lineIdx);
                    g.curView->SetSelection(charIdx, charIdx, true);
                    UpdateStatusBar();
                }
            }
            EndDialog(hDlg, IDOK);
            return TRUE;
        }
        if (LOWORD(wParam) == IDCANCEL) {
            EndDialog(hDlg, IDCANCEL);
            return TRUE;
        }
    }
    return FALSE;
}

bool ConfirmDiscardChanges() {
    if (!g.modified) return true;
    int r = MessageBoxW(g.hMain, L"Save changes to file?", kAppName,
                        MB_YESNOCANCEL | MB_ICONQUESTION);
    if (r == IDCANCEL) return false;
    if (r == IDYES) return DoFileSave(false);
    return true;
}

void DoFileNew() {
    NewDocTab();
}

bool QueryFileWriteTime(const std::wstring& path, FILETIME& out) {
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) return false;
    out = fad.ftLastWriteTime;
    return true;
}

void DoFileOpenPath(const std::wstring& path) {
    StoreActive();
    for (int pi = 0; pi < 2; ++pi) {
        for (int i = 0; i < static_cast<int>(g.panes[pi].docs.size()); ++i) {
            if (_wcsicmp(g.panes[pi].docs[i]->path.c_str(), path.c_str()) == 0) {
                SwitchToDoc(pi, i);
                return;
            }
        }
    }
    LoadedFile lf = LoadTextFile(path);
    if (!lf.ok) {
        MessageBoxW(g.hMain, L"Failed to open file.", kAppName, MB_OK | MB_ICONERROR);
        return;
    }
    bool reuse = g.filePath.empty() && !g.modified && g.curView && g.curView->Buffer().Length() == 0;
    if (!reuse) NewDocTab();
    g.filePath = path;
    g.encoding = lf.encoding;
    g.lineEnding = lf.lineEnding;
    g.syntax = DetectSyntaxFromPath(path);
    if (!g.restoringSession) AddRecent(path);

    SetEditorText(lf.text);
    CurPane().mmDirty = true;
    if (Doc* d = PaneActiveDoc(CurPane())) d->spansDirty = true;
    if (g.curView) {
        g.curView->Buffer().ClearUndo();
        g.curView->Buffer().MarkSaved();
    }
    g.modified = false;

    if (Doc* d = PaneActiveDoc(CurPane())) {
        d->spansDirty = true;
        d->hasWriteTime = QueryFileWriteTime(path, d->lastWriteTime);
    }
    ApplyEditorFontAndColors();
    ApplySyntaxHighlighting(true, true);
    LayoutChildren();
    UpdateTitle();
    UpdateStatusBar();
    UpdateMenuChecks();
}

void DoFileOpen() {
    wchar_t path[MAX_PATH]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g.hMain;
    ofn.lpstrFilter =
        L"All Supported\0*.txt;*.log;*.md;*.ini;*.cfg;*.conf;*.reg;*.toml;*.xml;*.html;*.htm;*.svg;*.config;*.py;*.pyw;*.c;*.cpp;*.cc;*.h;*.hpp;*.cs;*.java;*.js;*.ts;*.jsx;*.tsx;*.json;*.lua;*.bat;*.cmd;*.ps1;*.psm1;*.css;*.sql;*.yml;*.yaml;*.sh;*.go;*.rs\0"
        L"Text Files (*.txt;*.log;*.md)\0*.txt;*.log;*.md;*.ini\0"
        L"XML / HTML (*.xml;*.html;*.svg;*.config)\0*.xml;*.xsd;*.xsl;*.html;*.htm;*.svg;*.config\0"
        L"Python (*.py;*.pyw)\0*.py;*.pyw;*.pyi\0"
        L"All Files (*.*)\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
    if (GetOpenFileNameW(&ofn)) {
        DoFileOpenPath(path);
    }
}

bool DoFileSave(bool saveAs) {
    std::wstring targetPath = g.filePath;
    if (saveAs || targetPath.empty()) {
        wchar_t path[MAX_PATH]{};
        if (!targetPath.empty()) wcscpy_s(path, targetPath.c_str());
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = g.hMain;
        ofn.lpstrFilter =
            L"Text Files (*.txt)\0*.txt\0"
            L"XML Files (*.xml)\0*.xml\0"
            L"Python Files (*.py)\0*.py\0"
            L"All Files (*.*)\0*.*\0";
        ofn.lpstrFile = path;
        ofn.nMaxFile = MAX_PATH;
        ofn.lpstrDefExt = L"txt";
        ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
        if (!GetSaveFileNameW(&ofn)) return false;
        targetPath = path;
    }

    std::wstring text = GetEditorText();
    DWORD origAttrs = GetFileAttributesW(targetPath.c_str());
    bool wasReadOnly = origAttrs != INVALID_FILE_ATTRIBUTES && (origAttrs & FILE_ATTRIBUTE_READONLY);
    if (wasReadOnly) {
        int r = MessageBoxW(g.hMain,
                            L"File is read-only.\nOverwrite it?\n\n"
                            L"(The read-only attribute will be temporarily cleared and restored after saving.)",
                            kAppName, MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2);
        if (r != IDYES) return false;
        if (!SetFileAttributesW(targetPath.c_str(), origAttrs & ~static_cast<DWORD>(FILE_ATTRIBUTE_READONLY))) {
            MessageBoxW(g.hMain, L"Failed to clear read-only attribute (insufficient permissions).",
                        kAppName, MB_OK | MB_ICONERROR);
            return false;
        }
    }
    bool saved = SaveTextFile(targetPath, text, g.encoding, g.lineEnding);
    if (wasReadOnly) SetFileAttributesW(targetPath.c_str(), origAttrs);
    if (!saved) {
        MessageBoxW(g.hMain, L"Failed to save file.", kAppName, MB_OK | MB_ICONERROR);
        return false;
    }

    g.filePath = targetPath;
    AddRecent(targetPath);
    SyntaxMode detected = DetectSyntaxFromPath(targetPath);
    if (detected != g.syntax) {
        g.syntax = detected;
        if (Doc* d = PaneActiveDoc(CurPane())) {
            d->syntax = g.syntax;
            d->spansDirty = true;
    
        }
        CurPane().mmDirty = true;
        ApplyEditorFontAndColors();
        ApplySyntaxHighlighting(true);
    }
    if (g.curView) g.curView->Buffer().MarkSaved();
    if (Doc* d = PaneActiveDoc(CurPane())) d->hasWriteTime = QueryFileWriteTime(g.filePath, d->lastWriteTime);
    g.modified = false;
    UpdateTitle();
    UpdateStatusBar();
    UpdateMenuChecks();
    return true;
}

// Undocumented menu-bar custom draw messages (used for dark menu bar)
// ---------------- Modern About Dialog ----------------

struct AboutState {
    bool open = false;
    bool btnHover = false;
    bool btnPress = false;
    RECT okRc{};
};
AboutState gAbout;

LRESULT CALLBACK AboutWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE || wParam == VK_RETURN) {
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        case WM_MOUSEMOVE: {
            POINT pt{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
            bool hov = PtInRect(&gAbout.okRc, pt) != 0;
            if (hov != gAbout.btnHover) {
                gAbout.btnHover = hov;
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tme);
                InvalidateRect(hwnd, &gAbout.okRc, FALSE);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            if (gAbout.btnHover || gAbout.btnPress) {
                gAbout.btnHover = false;
                gAbout.btnPress = false;
                InvalidateRect(hwnd, &gAbout.okRc, FALSE);
            }
            return 0;
        case WM_LBUTTONDOWN: {
            POINT pt{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
            if (PtInRect(&gAbout.okRc, pt)) {
                gAbout.btnPress = true;
                SetCapture(hwnd);
                InvalidateRect(hwnd, &gAbout.okRc, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            POINT pt{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
            bool hit = gAbout.btnPress && PtInRect(&gAbout.okRc, pt);
            gAbout.btnPress = false;
            ReleaseCapture();
            if (hit) DestroyWindow(hwnd);
            else InvalidateRect(hwnd, &gAbout.okRc, FALSE);
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc{};
            GetClientRect(hwnd, &rc);

            HDC memDc = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, std::max<int>(1, rc.right), std::max<int>(1, rc.bottom));
            HBITMAP oldBmp = static_cast<HBITMAP>(SelectObject(memDc, bmp));

            int hdrH = DpiScale(hwnd, 76);
            int pad = DpiScale(hwnd, 20);
            RECT hdrRc{0, 0, rc.right, hdrH};
            RECT bodyRc{0, hdrH, rc.right, rc.bottom};

            HBRUSH hb = CreateSolidBrush(g.palette.statusBg);
            FillRect(memDc, &hdrRc, hb);
            DeleteObject(hb);

            HBRUSH bb = CreateSolidBrush(g.palette.editorBg);
            FillRect(memDc, &bodyRc, bb);
            DeleteObject(bb);

            RECT sep{0, hdrH - 1, rc.right, hdrH};
            HBRUSH sb = CreateSolidBrush(g.palette.gutterBorder);
            FillRect(memDc, &sep, sb);
            DeleteObject(sb);

            // Monochrome app icon
            int iconSz = DpiScale(hwnd, 40);
            int ix = pad;
            int iy = (hdrH - iconSz) / 2;
            HICON hIcon = static_cast<HICON>(LoadImageW(g.hInst, MAKEINTRESOURCEW(IDI_APPICON),
                                                        IMAGE_ICON, iconSz, iconSz, LR_DEFAULTCOLOR));
            if (hIcon) {
                DrawIconEx(memDc, ix, iy, hIcon, iconSz, iconSz, 0, nullptr, DI_NORMAL);
                DestroyIcon(hIcon);
            }

            HFONT fTitle = CreateFontW(-DpiScale(hwnd, 20), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                       CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
            HFONT fSub = CreateFontW(-DpiScale(hwnd, 12), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                     DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                     CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");

            SetBkMode(memDc, TRANSPARENT);
            HFONT oldF = static_cast<HFONT>(SelectObject(memDc, fTitle));
            SetTextColor(memDc, g.palette.editorText);
            RECT tRc{ix + iconSz + DpiScale(hwnd, 14), iy + DpiScale(hwnd, 2), rc.right - pad, iy + DpiScale(hwnd, 26)};
            DrawTextW(memDc, L"LitePad", -1, &tRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            SelectObject(memDc, fSub);
            SetTextColor(memDc, g.palette.statusText);
            RECT sRc{ix + iconSz + DpiScale(hwnd, 14), iy + DpiScale(hwnd, 24), rc.right - pad, iy + iconSz};
            DrawTextW(memDc, L"v1.5  \u2022  Native C++20 / Win32 / Direct2D", -1, &sRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            // OK button
            int btnW = DpiScale(hwnd, 88);
            int btnH = DpiScale(hwnd, 28);
            gAbout.okRc = RECT{rc.right - pad - btnW, rc.bottom - DpiScale(hwnd, 16) - btnH, rc.right - pad, rc.bottom - DpiScale(hwnd, 16)};
            COLORREF btnCol = gAbout.btnPress ? RGB(0, 96, 168) : (gAbout.btnHover ? RGB(20, 138, 224) : RGB(0, 122, 204));
            HBRUSH okBr = CreateSolidBrush(btnCol);
            HPEN okPen = CreatePen(PS_NULL, 0, 0);
            HBRUSH oob = static_cast<HBRUSH>(SelectObject(memDc, okBr));
            HPEN oop = static_cast<HPEN>(SelectObject(memDc, okPen));
            RoundRect(memDc, gAbout.okRc.left, gAbout.okRc.top, gAbout.okRc.right, gAbout.okRc.bottom,
                      DpiScale(hwnd, 6), DpiScale(hwnd, 6));
            SelectObject(memDc, oob);
            SelectObject(memDc, oop);
            DeleteObject(okBr);
            DeleteObject(okPen);

            SetTextColor(memDc, RGB(255, 255, 255));
            RECT okTxtRc = gAbout.okRc;
            if (gAbout.btnPress) OffsetRect(&okTxtRc, 0, 1);
            DrawTextW(memDc, L"OK", -1, &okTxtRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

            SelectObject(memDc, oldF);
            DeleteObject(fTitle);
            DeleteObject(fSub);
            BitBlt(hdc, 0, 0, rc.right, rc.bottom, memDc, 0, 0, SRCCOPY);
            SelectObject(memDc, oldBmp);
            DeleteObject(bmp);
            DeleteDC(memDc);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            gAbout.open = false;
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void ShowAboutDialog(HWND parent) {
    if (gAbout.open) return;
    gAbout = AboutState{};
    gAbout.open = true;

    int w = DpiScale(parent, 340);
    int h = DpiScale(parent, 160);
    RECT pr{};
    GetWindowRect(parent, &pr);
    int x = pr.left + (pr.right - pr.left - w) / 2;
    int y = pr.top + (pr.bottom - pr.top - h) / 2;

    HWND hAbout = CreateWindowExW(WS_EX_DLGMODALFRAME, kAboutWndClass, L"About LitePad",
                                  WS_POPUP | WS_CAPTION | WS_SYSMENU,
                                  x, y, w, h, parent, nullptr, g.hInst, nullptr);
    if (!hAbout) { gAbout.open = false; return; }
    ApplyWindowThemeChrome(hAbout, g.palette.isDark);
    EnableWindow(parent, FALSE);
    ShowWindow(hAbout, SW_SHOW);
    UpdateWindow(hAbout);

    MSG msg{};
    while (gAbout.open && GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    EnableWindow(parent, TRUE);
    SetForegroundWindow(parent);
    if (g.hEdit) SetFocus(g.hEdit);
}

void EnsureCaptionIconFormat(HWND hwnd) {
    if (!gDWriteFactory || g.fmtIcon10) return;
    gDWriteFactory->CreateTextFormat(L"Segoe Fluent Icons", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                     static_cast<float>(DpiScale(hwnd, 10)), L"en-us", &g.fmtIcon10);
    if (g.fmtIcon10) {
        g.fmtIcon10->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        g.fmtIcon10->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
}

LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
            int n0 = std::max<int>(1, static_cast<int>(g.panes[0].docs.size()));
            int minLogicalW = 40 + n0 * 72 + 32 + 206 + 16;
            if (g.splitView) {
                int n1 = std::max<int>(1, static_cast<int>(g.panes[1].docs.size()));
                minLogicalW = (40 + n0 * 72 + 32) + 5 + (n1 * 72 + 32 + 206) + 16;
            }
            minLogicalW = std::max(minLogicalW, g.splitView ? 560 : 420);
            int minW = DpiScale(hwnd, minLogicalW);
            MONITORINFO mi{};
            mi.cbSize = sizeof(mi);
            if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi)) {
                int maxMinW = static_cast<int>((mi.rcWork.right - mi.rcWork.left) * 3 / 4);
                minW = std::min(minW, maxMinW);
            }
            mmi->ptMinTrackSize.x = minW;
            mmi->ptMinTrackSize.y = DpiScale(hwnd, 300);
            return 0;
        }
        case WM_NCCALCSIZE: {
            if (wParam == TRUE) {
                NCCALCSIZE_PARAMS* p = reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam);
                UINT dpi = GetDpiForWindow(hwnd);
                if (dpi == 0) dpi = 96;
                int pad = GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
                int cx = GetSystemMetricsForDpi(SM_CXFRAME, dpi) + pad;
                int cy = GetSystemMetricsForDpi(SM_CYFRAME, dpi) + pad;
                p->rgrc[0].left += cx;
                p->rgrc[0].right -= cx;
                p->rgrc[0].bottom -= cy;
                if (IsZoomed(hwnd)) p->rgrc[0].top += cy;
                return 0;
            }
            break;
        }
        case WM_NCACTIVATE: {
            if (IsIconic(hwnd)) break;
            return DefWindowProcW(hwnd, msg, wParam, -1);
        }
        case WM_DPICHANGED: {
            if (g.uiFont) { DeleteObject(g.uiFont); g.uiFont = nullptr; }
            g.uiFont = CreateFontW(-DpiScale(hwnd, 13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                   DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                   CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
            for (HWND h : {g.hBtnToggleRepl, g.hFindEdit, g.hReplaceEdit, g.hBtnPrev, g.hBtnNext,
                           g.hBtnCase, g.hBtnWord, g.hBtnRegex, g.hBtnClose, g.hBtnReplOne, g.hBtnReplAll}) {
                if (h && g.uiFont) SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(g.uiFont), TRUE);
            }
            if (g.statusFont) { DeleteObject(g.statusFont); g.statusFont = nullptr; }
            if (g.fmtIcon10) { g.fmtIcon10->Release(); g.fmtIcon10 = nullptr; }
            EnsurePathFont(hwnd);
            for (int i = 0; i < 2; ++i) {
                for (Doc* d : g.panes[i].docs) {
                    if (d->view) d->view->RefreshDpi();
                }
                g.panes[i].DiscardMinimapBmp();
                g.panes[i].mmDirty = true;
            }
            const RECT* prc = reinterpret_cast<const RECT*>(lParam);
            if (prc) {
                SetWindowPos(hwnd, nullptr, prc->left, prc->top,
                             prc->right - prc->left, prc->bottom - prc->top,
                             SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
            }
            LayoutChildren();
            SyncPathEdit(0);
            SyncPathEdit(1);
            if (g.hStatus) InvalidateRect(g.hStatus, nullptr, FALSE);
            if (g.hFind) InvalidateRect(g.hFind, nullptr, FALSE);
            for (int i = 0; i < 2; ++i) {
                Pane& p = g.panes[i];
                for (HWND h : {p.hTabs, p.hPathBar, p.hGutter, p.hMinimap, p.hVScroll, p.hHScroll}) {
                    if (h) InvalidateRect(h, nullptr, FALSE);
                }
            }
            return 0;
        }
        case WM_NCHITTEST: {
            LRESULT hit = DefWindowProcW(hwnd, msg, wParam, lParam);
            if (hit == HTCLIENT) {
                POINT pt{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
                if (!IsZoomed(hwnd)) {
                    RECT wr{};
                    GetWindowRect(hwnd, &wr);
                    int b = DpiScale(hwnd, 6);
                    bool left = pt.x < wr.left + b;
                    bool right = pt.x >= wr.right - b;
                    bool top = pt.y < wr.top + b;
                    bool bottom = pt.y >= wr.bottom - b;
                    if (top && left) return HTTOPLEFT;
                    if (top && right) return HTTOPRIGHT;
                    if (bottom && left) return HTBOTTOMLEFT;
                    if (bottom && right) return HTBOTTOMRIGHT;
                    if (top) return HTTOP;
                    if (bottom) return HTBOTTOM;
                    if (left) return HTLEFT;
                    if (right) return HTRIGHT;
                }
                ScreenToClient(hwnd, &pt);
                if (pt.y >= 0 && pt.y < DpiScale(hwnd, kTabsHeight)) return HTCAPTION;
            }
            return hit;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            HBRUSH br = CreateSolidBrush(g.palette.editorBg);
            FillRect(hdc, &ps.rcPaint, br);
            DeleteObject(br);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_CREATE: {
            g.hMain = hwnd;
            g.hMainMenu = LoadMenuW(g.hInst, MAKEINTRESOURCEW(IDR_MAINMENU));
            InitD2D();
            litepad::GpuEditorView::RegisterClass(g.hInst);

            for (int i = 0; i < 2; ++i) {
                Pane& p = g.panes[i];
                DWORD vis = (i == 0) ? WS_VISIBLE : 0;
                p.hGutter = CreateWindowExW(0, kGutterWndClass, L"", WS_CHILD | vis, 0, 0, 40, 100, hwnd, nullptr, g.hInst, nullptr);
                p.hMinimap = CreateWindowExW(0, kMinimapWndClass, L"", WS_CHILD | vis, 0, 0, 84, 100, hwnd, nullptr, g.hInst, nullptr);
                p.hVScroll = CreateWindowExW(0, kScrollWndClass, L"", WS_CHILD | vis, 0, 0, 12, 100, hwnd, nullptr, g.hInst, nullptr);
                p.hHScroll = CreateWindowExW(0, kHScrollWndClass, L"", WS_CHILD | vis, 0, 0, 100, 12, hwnd, nullptr, g.hInst, nullptr);
                p.hTabs = CreateWindowExW(0, kTabsWndClass, L"", WS_CHILD | vis, 0, 0, 100, kTabsHeight, hwnd, nullptr, g.hInst, nullptr);
                p.hPathBar = CreateWindowExW(0, kPathWndClass, L"", WS_CHILD | vis | WS_CLIPCHILDREN, 0, 0, 100, kPathHeight, hwnd, nullptr, g.hInst, nullptr);
                p.hPathEdit = CreateWindowExW(0, L"EDIT", L"Untitled",
                                              WS_CHILD | WS_VISIBLE | ES_READONLY | ES_AUTOHSCROLL,
                                              0, 0, 100, 16, p.hPathBar, nullptr, g.hInst, nullptr);
            }
            g.hSplitter = CreateWindowExW(0, kSplitterWndClass, L"", WS_CHILD, 0, 0, 5, 100, hwnd, nullptr, g.hInst, nullptr);
            g.hStatus = CreateWindowExW(0, kStatusWndClass, L"", WS_CHILD | WS_VISIBLE, 0, 0, 100, kStatusHeight, hwnd, nullptr, g.hInst, nullptr);

            g.palette = GetThemePalette(g.themeMode);
            CreateFindBar();
            EnsurePathFont(hwnd);
            NewDocTab();

            DragAcceptFiles(hwnd, TRUE);
            ApplyThemeToAll();
            ApplyWordWrap();
            ApplyColorSwatches();
            LayoutChildren();
            SyncPathEdit(0);
            SyncPathEdit(1);
            UpdateTitle();
            RebuildRecentMenu();
            SetFocus(g.hEdit);
            SetTimer(hwnd, 501, 30000, nullptr);
            return 0;
        }
        case WM_TIMER:
            if (wParam == 501) {
                SaveCrashBackups();
                return 0;
            }
            break;

        case WM_SETFOCUS:
            if (g.hEdit) SetFocus(g.hEdit);
            return 0;

        case WM_SIZE:
            LayoutChildren();
            SyncPathEdit(0);
            SyncPathEdit(1);
            return 0;

        case WM_DROPFILES: {
            HDROP hDrop = reinterpret_cast<HDROP>(wParam);
            UINT count = DragQueryFileW(hDrop, 0xFFFFFFFF, nullptr, 0);
            for (UINT i = 0; i < count; ++i) {
                wchar_t path[MAX_PATH]{};
                if (DragQueryFileW(hDrop, i, path, MAX_PATH)) DoFileOpenPath(path);
            }
            DragFinish(hDrop);
            return 0;
        }

        case WM_SETTINGCHANGE:
            if (g.themeMode == ThemeMode::System) {
                ApplyThemeToAll();
            }
            return 0;

        case WM_COMMAND: {
            switch (LOWORD(wParam)) {
                case IDM_FILE_NEW:      DoFileNew(); break;
                case IDM_FILE_CLOSE:    CloseDoc(g.activePane, CurPane().activeDoc); break;
                case IDM_TAB_NEXT:
                    if (CurPane().docs.size() > 1) SwitchToDoc((CurPane().activeDoc + 1) % static_cast<int>(CurPane().docs.size()));
                    break;
                case IDM_TAB_PREV:
                    if (CurPane().docs.size() > 1) SwitchToDoc((CurPane().activeDoc + static_cast<int>(CurPane().docs.size()) - 1) % static_cast<int>(CurPane().docs.size()));
                    break;
                case IDM_FILE_OPEN:     DoFileOpen(); break;
                case IDM_FILE_SAVE:     DoFileSave(false); break;
                case IDM_FILE_SAVEAS:   DoFileSave(true); break;
                case IDM_FILE_ASSOC_REG:
                    if (RegisterFileAssociations()) {
                        MessageBoxW(hwnd, L"File associations and \"Open with LitePad\" registered for current user.", kAppName, MB_OK | MB_ICONINFORMATION);
                    }
                    break;
                case IDM_FILE_ASSOC_UNREG:
                    if (UnregisterFileAssociations()) {
                        MessageBoxW(hwnd, L"LitePad file associations removed.", kAppName, MB_OK | MB_ICONINFORMATION);
                    }
                    break;
                case IDM_FILE_EXIT:     SendMessageW(hwnd, WM_CLOSE, 0, 0); break;

                case IDM_EDIT_UNDO:
                case IDM_EDIT_REDO: {
                    HWND f = GetFocus();
                    if (f && (f == g.hFindEdit || f == g.hReplaceEdit)) {
                        SendMessageW(f, EM_UNDO, 0, 0);
                    } else if (g.curView) {
                        if (LOWORD(wParam) == IDM_EDIT_UNDO) g.curView->Undo();
                        else g.curView->Redo();
                    }
                    break;
                }
                case IDM_EDIT_CUT:      if (g.curView) g.curView->CutSelection(); break;
                case IDM_EDIT_COPY:     if (g.curView) g.curView->CopySelection(); break;
                case IDM_EDIT_PASTE:    if (g.curView) g.curView->PasteClipboard(); break;
                case IDM_EDIT_SELECTALL:if (g.curView) g.curView->SelectAll(); break;
                case IDM_EDIT_COMMENT:  if (g.curView) g.curView->ToggleComment(); break;
                case IDM_EDIT_NEXTOCC:  if (g.curView) g.curView->SelectNextOccurrence(); break;
                case IDM_EDIT_SORT_ASC: TransformLines(1); break;
                case IDM_EDIT_SORT_DESC:TransformLines(2); break;
                case IDM_EDIT_DEDUP:    TransformLines(3); break;
                case IDM_EDIT_TRIM:     TransformLines(4); break;
                case IDM_EDIT_UPPER:    TransformLines(5); break;
                case IDM_EDIT_LOWER:    TransformLines(6); break;

                case IDM_SEARCH_FIND: {
                    bool hasNewSel = false;
                    if (g.curView && GetFocus() != g.hFindEdit && GetFocus() != g.hReplaceEdit) {
                        std::wstring sel = g.curView->GetSelectedText();
                        if (!sel.empty() && sel.size() <= 200 &&
                            sel.find(L'\r') == std::wstring::npos && sel.find(L'\n') == std::wstring::npos &&
                            sel != g.findQuery) {
                            hasNewSel = true;
                        }
                    }
                    if (g.findVisible && !g.findReplaceMode && !hasNewSel) HideFindBar();
                    else ShowFindBar(false);
                    break;
                }
                case IDM_SEARCH_FINDALL: ShowFindInTabsDialog(); break;
                case IDM_CMD_PALETTE:    ShowCommandPalette(); break;
                case IDM_SEARCH_REPLACE: {
                    bool hasNewSel = false;
                    if (g.curView && GetFocus() != g.hFindEdit && GetFocus() != g.hReplaceEdit) {
                        std::wstring sel = g.curView->GetSelectedText();
                        if (!sel.empty() && sel.size() <= 200 &&
                            sel.find(L'\r') == std::wstring::npos && sel.find(L'\n') == std::wstring::npos &&
                            sel != g.findQuery) {
                            hasNewSel = true;
                        }
                    }
                    if (g.findVisible && g.findReplaceMode && !hasNewSel) HideFindBar();
                    else ShowFindBar(true);
                    break;
                }
                case IDM_SEARCH_NEXT:
                    if (g.findQuery.empty()) ShowFindBar(false);
                    else FindNextMatch(true, false);
                    break;
                case IDM_SEARCH_PREV:
                    if (g.findQuery.empty()) ShowFindBar(false);
                    else FindNextMatch(false, false);
                    break;
                case IDM_RECENT_BASE:
                case IDM_RECENT_BASE + 1:
                case IDM_RECENT_BASE + 2:
                case IDM_RECENT_BASE + 3:
                case IDM_RECENT_BASE + 4:
                    OpenRecent(LOWORD(wParam) - IDM_RECENT_BASE);
                    break;
                case IDM_RECENT_CLEAR:
                    g.recent.clear();
                    SaveRecent();
                    RebuildRecentMenu();
                    break;
                default:
                    if (LOWORD(wParam) >= IDM_TAB_1 && LOWORD(wParam) <= IDM_TAB_9) {
                        int idx = LOWORD(wParam) - IDM_TAB_1;
                        int count = static_cast<int>(CurPane().docs.size());
                        if (count > 0) {
                            if (LOWORD(wParam) == IDM_TAB_9) idx = count - 1;
                            if (idx < count) SwitchToDoc(idx);
                        }
                    }
                    break;
                case IDM_SEARCH_GOTO:
                    DialogBoxW(g.hInst, MAKEINTRESOURCEW(IDD_GOTOLINE), hwnd, GoToLineDlgProc);
                    break;
                case IDM_SEARCH_SYMBOL: {
                    if (!g.curView) break;
                    const auto& buf = g.curView->Buffer();
                    std::vector<std::pair<int, std::wstring>> syms;
                    int lc = buf.LineCount();
                    for (int ln = 0; ln < lc && syms.size() < 500; ++ln) {
                        std::wstring lt;
                        buf.GetLine(ln, lt);
                        size_t p = lt.find_first_not_of(L" \t");
                        if (p == std::wstring::npos) continue;
                        std::wstring_view sv(lt.c_str() + p, lt.size() - p);
                        bool hit = false;
                        if (g.syntax == SyntaxMode::Python) {
                            hit = sv.starts_with(L"def ") || sv.starts_with(L"class ") || sv.starts_with(L"async def ");
                        } else if (g.syntax == SyntaxMode::Markdown) {
                            hit = sv.starts_with(L"#");
                        } else if (g.syntax == SyntaxMode::Xml) {
                            hit = (sv.size() >= 2 && sv[0] == L'<' && sv[1] != L'/' && sv[1] != L'!' && sv[1] != L'?');
                        } else {
                            hit = sv.starts_with(L"class ") || sv.starts_with(L"struct ") ||
                                  sv.starts_with(L"function ") || sv.starts_with(L"fn ") ||
                                  sv.starts_with(L"func ") || sv.starts_with(L"void ") ||
                                  sv.starts_with(L"int ") || sv.starts_with(L"bool ");
                        }
                        if (hit) {
                            std::wstring label = std::to_wstring(ln + 1) + L": " + std::wstring(sv.substr(0, std::min<size_t>(sv.size(), 72)));
                            syms.emplace_back(ln, std::move(label));
                        }
                    }
                    if (syms.empty()) {
                        MessageBoxW(hwnd, L"No symbols found in this file.", kAppName, MB_OK | MB_ICONINFORMATION);
                        break;
                    }
                    HMENU pop = CreatePopupMenu();
                    for (size_t i = 0; i < syms.size(); ++i) {
                        AppendMenuW(pop, MF_STRING, static_cast<UINT_PTR>(i + 1), syms[i].second.c_str());
                    }
                    RECT wr{};
                    GetWindowRect(g.hEdit, &wr);
                    int sel = TrackPopupMenuEx(pop, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN,
                                               wr.left + DpiScale(hwnd, 40), wr.top + DpiScale(hwnd, 12), hwnd, nullptr);
                    DestroyMenu(pop);
                    if (sel >= 1 && sel <= static_cast<int>(syms.size())) {
                        int pos = buf.LineStart(syms[static_cast<size_t>(sel - 1)].first);
                        g.curView->SetSelection(pos, pos, true);
                        UpdateStatusBar();
                    }
                    break;
                }

                case IDM_VIEW_THEME_DARK:
                    g.themeMode = ThemeMode::Dark;
                    SaveSettings();
                    ApplyThemeToAll();
                    break;
                case IDM_VIEW_THEME_LIGHT:
                    g.themeMode = ThemeMode::Light;
                    SaveSettings();
                    ApplyThemeToAll();
                    break;
                case IDM_VIEW_THEME_SYSTEM:
                    g.themeMode = ThemeMode::System;
                    SaveSettings();
                    ApplyThemeToAll();
                    break;

                case IDM_VIEW_WORDWRAP:
                    g.wordWrap = !g.wordWrap;
                    SaveSettings();
                    ApplyWordWrap();
            ApplyColorSwatches();
                    break;
                case IDM_VIEW_MINIMAP:
                    g.showMinimap = !g.showMinimap;
                    SaveSettings();
                    LayoutChildren();
            SyncPathEdit(0);
            SyncPathEdit(1);
                    UpdateMenuChecks();
                    break;
                case IDM_VIEW_SPLIT:
                    ToggleSplitView();
                    break;
                case IDM_VIEW_COLORS:
                    g.showColorSwatches = !g.showColorSwatches;
                    SaveSettings();
                    ApplyColorSwatches();
                    break;
                case IDM_VIEW_WHITESPACE:
                    g.showWhitespace = !g.showWhitespace;
                    SaveSettings();
                    RefreshAllEditors(false);
                    UpdateMenuChecks();
                    break;
                case IDM_VIEW_TAB_2:
                    g.tabSize = 2; g.useSpaces = true;
                    SaveSettings();
                    RefreshAllEditors(false);
                    UpdateMenuChecks();
                    break;
                case IDM_VIEW_TAB_4:
                    g.tabSize = 4; g.useSpaces = true;
                    SaveSettings();
                    RefreshAllEditors(false);
                    UpdateMenuChecks();
                    break;
                case IDM_VIEW_TAB_REAL:
                    g.tabSize = 4; g.useSpaces = false;
                    SaveSettings();
                    RefreshAllEditors(false);
                    UpdateMenuChecks();
                    break;
                case IDM_VIEW_FONT:
                    ChooseEditorFont();
                    break;
                case IDM_VIEW_DIFF:
                    ToggleSplitDiff();
                    break;
                case IDM_VIEW_LINENUMS:
                    g.showLineNumbers = !g.showLineNumbers;
                    SaveSettings();
                    LayoutChildren();
            SyncPathEdit(0);
            SyncPathEdit(1);
                    UpdateMenuChecks();
                    break;
                case IDM_VIEW_ZOOMIN:
                    g.zoomPercent = std::min(300, g.zoomPercent + 10);
                    RefreshAllEditors(false);
                    LayoutChildren();
            SyncPathEdit(0);
            SyncPathEdit(1);
                    UpdateStatusBar();
                    break;
                case IDM_VIEW_ZOOMOUT:
                    g.zoomPercent = std::max(50, g.zoomPercent - 10);
                    RefreshAllEditors(false);
                    LayoutChildren();
            SyncPathEdit(0);
            SyncPathEdit(1);
                    UpdateStatusBar();
                    break;
                case IDM_VIEW_ZOOMRESET:
                    g.zoomPercent = 100;
                    RefreshAllEditors(false);
                    LayoutChildren();
            SyncPathEdit(0);
            SyncPathEdit(1);
                    UpdateStatusBar();
                    break;

                case IDM_SYNTAX_TEXT:
                case IDM_SYNTAX_XML:
                case IDM_SYNTAX_PYTHON:
                case IDM_SYNTAX_CPP:
                case IDM_SYNTAX_CSHARP:
                case IDM_SYNTAX_JAVA:
                case IDM_SYNTAX_JS:
                case IDM_SYNTAX_JSON:
                case IDM_SYNTAX_LUA:
                case IDM_SYNTAX_BATCH:
                case IDM_SYNTAX_PS:
                case IDM_SYNTAX_INI:
                case IDM_SYNTAX_MD:
                case IDM_SYNTAX_CSS:
                case IDM_SYNTAX_SQL:
                case IDM_SYNTAX_YAML:
                case IDM_SYNTAX_SHELL:
                case IDM_SYNTAX_GO:
                case IDM_SYNTAX_RUST:
                    CurPane().mmDirty = true;
                    g.syntax = static_cast<SyntaxMode>(LOWORD(wParam) - IDM_SYNTAX_TEXT);
                    if (Doc* d = PaneActiveDoc(CurPane())) {
                        d->syntax = g.syntax;
                        d->spansDirty = true;
                
                    }
                    ApplyEditorFontAndColors();
                    ApplySyntaxHighlighting(true, true);
                    UpdateStatusBar();
                    UpdateMenuChecks();
                    break;

                case IDM_ENC_UTF8:
                case IDM_ENC_UTF8BOM:
                case IDM_ENC_UTF16LE:
                case IDM_ENC_UTF16BE:
                case IDM_ENC_ANSI1251:
                    g.encoding = static_cast<TextEncoding>(LOWORD(wParam) - IDM_ENC_UTF8);
                    UpdateStatusBar();
                    UpdateMenuChecks();
                    break;

                case IDM_EOL_CRLF:
                    g.lineEnding = LineEnding::CRLF;
                    UpdateStatusBar();
                    UpdateMenuChecks();
                    break;
                case IDM_EOL_LF:
                    g.lineEnding = LineEnding::LF;
                    UpdateStatusBar();
                    UpdateMenuChecks();
                    break;

                case IDM_HELP_ABOUT:
                    ShowAboutDialog(hwnd);
                    break;
            }
            return 0;
        }

        case WM_COPYDATA: {
            const COPYDATASTRUCT* cds = reinterpret_cast<const COPYDATASTRUCT*>(lParam);
            if (cds && cds->dwData == 0x4C504144 && cds->cbData >= sizeof(wchar_t) && cds->lpData) {
                std::wstring path(reinterpret_cast<const wchar_t*>(cds->lpData));
                if (!path.empty()) DoFileOpenPath(path);
                if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
                SetForegroundWindow(hwnd);
                return TRUE;
            }
            return FALSE;
        }

        case WM_ACTIVATE:
            if (LOWORD(wParam) != WA_INACTIVE) {
                Doc* d = PaneActiveDoc(CurPane());
                if (d && !d->path.empty() && d->hasWriteTime && d->view) {
                    FILETIME ft{};
                    if (QueryFileWriteTime(d->path, ft) && CompareFileTime(&ft, &d->lastWriteTime) != 0) {
                        d->lastWriteTime = ft;
                        bool reload = !d->modified;
                        if (d->modified) {
                            reload = (MessageBoxW(hwnd, L"This file has been modified by another program. Reload from disk?",
                                                  kAppName, MB_YESNO | MB_ICONQUESTION) == IDYES);
                        }
                        if (reload) {
                            LoadedFile lf = LoadTextFile(d->path);
                            if (lf.ok) {
                                int oldCaret = d->view->Caret();
                                d->view->SetText(lf.text);
                                d->view->Buffer().MarkSaved();
                                int newCaret = std::min(oldCaret, d->view->Buffer().Length());
                                d->view->SetSelection(newCaret, newCaret, false);
                                d->modified = false;
                                g.modified = false;
                                CurPane().mmDirty = true;
                                ApplySyntaxHighlighting(true, true);
                                LayoutChildren();
            SyncPathEdit(0);
            SyncPathEdit(1);
                                UpdateTitle();
                                UpdateStatusBar();
                            }
                        }
                    }
                }
            }
            break;

        case WM_NOTIFY:
            return 0;

        case WM_CLOSE: {
            StoreActive();
            int origActive = CurPane().activeDoc;
            for (int pi = 0; pi < 2; ++pi) {
                for (int i = 0; i < static_cast<int>(g.panes[pi].docs.size()); ++i) {
                    if (g.panes[pi].docs[i]->modified) {
                        SwitchToDoc(pi, i);
                        if (!ConfirmDiscardChanges()) return 0;
                    }
                }
            }
            SaveSession(origActive);
            SaveSettings();
            ClearCrashBackups();
            ShowWindow(hwnd, SW_HIDE);
            if (g.hSingleMutex) {
                CloseHandle(g.hSingleMutex);
                g.hSingleMutex = nullptr;
            }
            DestroyWindow(hwnd);
            return 0;
        }

        case WM_DESTROY:
            for (int pi = 0; pi < 2; ++pi) {
                Pane& p = g.panes[pi];
                p.DiscardMinimapBmp();
                p.rtTabs.Discard();
                p.rtGutter.Discard();
                p.rtMinimap.Discard();
                for (Doc* d : p.docs) {
                    delete d->view;
                    delete d;
                }
                p.docs.clear();
            }
            if (g.fmtIcon10) { g.fmtIcon10->Release(); g.fmtIcon10 = nullptr; }
            if (g.fmtGutter) { g.fmtGutter->Release(); g.fmtGutter = nullptr; }
            if (g.fmtGutterBold) { g.fmtGutterBold->Release(); g.fmtGutterBold = nullptr; }
            if (g.fmtTab) { g.fmtTab->Release(); g.fmtTab = nullptr; }
            g.curView = nullptr;
            if (g.uiFont) {
                DeleteObject(g.uiFont);
                g.uiFont = nullptr;
            }
            if (g.pathFont) {
                DeleteObject(g.pathFont);
                g.pathFont = nullptr;
            }
            if (g.statusFont) {
                DeleteObject(g.statusFont);
                g.statusFont = nullptr;
            }
            if (g.findEditBrush) {
                DeleteObject(g.findEditBrush);
                g.findEditBrush = nullptr;
            }
            if (g.pathEditBrush) {
                DeleteObject(g.pathEditBrush);
                g.pathEditBrush = nullptr;
            }
            ShutdownD2D();
            if (g.hMainMenu) { DestroyMenu(g.hMainMenu); g.hMainMenu = nullptr; }
            PostQuitMessage(0);
            return 0;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, LPWSTR lpCmdLine, int nCmdShow) {
    if (lpCmdLine && wcsstr(lpCmdLine, L"--register")) {
        RegisterFileAssociations();
        return 0;
    }
    if (lpCmdLine && wcsstr(lpCmdLine, L"--unregister")) {
        UnregisterFileAssociations();
        return 0;
    }

    g.hSingleMutex = CreateMutexW(nullptr, FALSE, L"Local\\LitePadSingleInstanceMutex");
    if (g.hSingleMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(kMainWndClass, nullptr);
        if (existing && IsWindowVisible(existing)) {
            bool ok = true;
            int argc = 0;
            LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
            if (argv && argc > 1 && argv[1][0] != L'-') {
                std::wstring path(argv[1]);
                COPYDATASTRUCT cds{};
                cds.dwData = 0x4C504144;
                cds.cbData = static_cast<DWORD>((path.size() + 1) * sizeof(wchar_t));
                cds.lpData = const_cast<wchar_t*>(path.c_str());
                DWORD_PTR res = 0;
                ok = SendMessageTimeoutW(existing, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&cds),
                                         SMTO_ABORTIFHUNG, 500, &res) != 0;
            }
            if (argv) LocalFree(argv);
            if (ok) {
                if (IsIconic(existing)) ShowWindow(existing, SW_RESTORE);
                SetForegroundWindow(existing);
                CloseHandle(g.hSingleMutex);
                g.hSingleMutex = nullptr;
                return 0;
            }
        }
    }
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    // Try to enable visual styles (Common Controls v6) at runtime.
    // If the side-by-side assembly is unavailable, continue with classic controls.
    ULONG_PTR actCookie = 0;
    HANDLE hActCtx = INVALID_HANDLE_VALUE;
    {
        ACTCTXW act{};
        act.cbSize = sizeof(act);
        act.dwFlags = ACTCTX_FLAG_HMODULE_VALID | ACTCTX_FLAG_RESOURCE_NAME_VALID;
        act.hModule = hInstance;
        act.lpResourceName = MAKEINTRESOURCEW(IDR_COMCTL6_MANIFEST);
        hActCtx = CreateActCtxW(&act);
        if (hActCtx != INVALID_HANDLE_VALUE) {
            if (!ActivateActCtx(hActCtx, &actCookie)) {
                ReleaseActCtx(hActCtx);
                hActCtx = INVALID_HANDLE_VALUE;
            }
        }
    }
    InitCommonControls();

    g.hInst = hInstance;
    LoadSettings();
    g.palette = GetThemePalette(g.themeMode);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = MainWndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(g.palette.editorBg);
    wc.hIcon = static_cast<HICON>(LoadImageW(hInstance, MAKEINTRESOURCEW(IDI_APPICON), IMAGE_ICON, 32, 32, LR_DEFAULTCOLOR));
    wc.hIconSm = static_cast<HICON>(LoadImageW(hInstance, MAKEINTRESOURCEW(IDI_APPICON), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR));
    wc.lpszMenuName = nullptr;
    wc.lpszClassName = kMainWndClass;
    RegisterClassExW(&wc);

    WNDCLASSEXW wcGutter{};
    wcGutter.cbSize = sizeof(wcGutter);
    wcGutter.style = CS_HREDRAW | CS_VREDRAW;
    wcGutter.lpfnWndProc = GutterWndProc;
    wcGutter.hInstance = hInstance;
    wcGutter.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wcGutter.lpszClassName = kGutterWndClass;
    RegisterClassExW(&wcGutter);

    WNDCLASSEXW wcStatus{};
    wcStatus.cbSize = sizeof(wcStatus);
    wcStatus.style = CS_HREDRAW | CS_VREDRAW;
    wcStatus.lpfnWndProc = StatusWndProc;
    wcStatus.hInstance = hInstance;
    wcStatus.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wcStatus.lpszClassName = kStatusWndClass;
    RegisterClassExW(&wcStatus);

    WNDCLASSEXW wcMini{};
    wcMini.cbSize = sizeof(wcMini);
    wcMini.style = CS_HREDRAW | CS_VREDRAW;
    wcMini.lpfnWndProc = MinimapWndProc;
    wcMini.hInstance = hInstance;
    wcMini.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wcMini.lpszClassName = kMinimapWndClass;
    RegisterClassExW(&wcMini);

    WNDCLASSEXW wcTabs{};
    wcTabs.cbSize = sizeof(wcTabs);
    wcTabs.style = CS_DBLCLKS | CS_HREDRAW | CS_VREDRAW;
    wcTabs.lpfnWndProc = TabsWndProc;
    wcTabs.hInstance = hInstance;
    wcTabs.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wcTabs.lpszClassName = kTabsWndClass;
    RegisterClassExW(&wcTabs);

    WNDCLASSEXW wcFind{};
    wcFind.cbSize = sizeof(wcFind);
    wcFind.style = CS_HREDRAW | CS_VREDRAW;
    wcFind.lpfnWndProc = FindBarWndProc;
    wcFind.hInstance = hInstance;
    wcFind.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wcFind.lpszClassName = kFindWndClass;
    RegisterClassExW(&wcFind);

    WNDCLASSEXW wcPath{};
    wcPath.cbSize = sizeof(wcPath);
    wcPath.style = CS_HREDRAW | CS_VREDRAW;
    wcPath.lpfnWndProc = PathBarWndProc;
    wcPath.hInstance = hInstance;
    wcPath.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wcPath.lpszClassName = kPathWndClass;
    RegisterClassExW(&wcPath);

    WNDCLASSEXW wcSplit{};
    wcSplit.cbSize = sizeof(wcSplit);
    wcSplit.lpfnWndProc = SplitterWndProc;
    wcSplit.hInstance = hInstance;
    wcSplit.hCursor = LoadCursorW(nullptr, IDC_SIZEWE);
    wcSplit.lpszClassName = kSplitterWndClass;
    RegisterClassExW(&wcSplit);

    WNDCLASSEXW wcScroll{};
    wcScroll.cbSize = sizeof(wcScroll);
    wcScroll.style = CS_HREDRAW | CS_VREDRAW;
    wcScroll.lpfnWndProc = VScrollWndProc;
    wcScroll.hInstance = hInstance;
    wcScroll.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wcScroll.lpszClassName = kScrollWndClass;
    RegisterClassExW(&wcScroll);

    WNDCLASSEXW wcHScroll{};
    wcHScroll.cbSize = sizeof(wcHScroll);
    wcHScroll.style = CS_HREDRAW | CS_VREDRAW;
    wcHScroll.lpfnWndProc = HScrollWndProc;
    wcHScroll.hInstance = hInstance;
    wcHScroll.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wcHScroll.lpszClassName = kHScrollWndClass;
    RegisterClassExW(&wcHScroll);

    WNDCLASSEXW wcAbout{};
    wcAbout.cbSize = sizeof(wcAbout);
    wcAbout.lpfnWndProc = AboutWndProc;
    wcAbout.hInstance = hInstance;
    wcAbout.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wcAbout.lpszClassName = kAboutWndClass;
    RegisterClassExW(&wcAbout);

    LoadRecent();

    int winX = CW_USEDEFAULT, winY = CW_USEDEFAULT, winW = 1000, winH = 700;
    int showCmd = nCmdShow;
    {
        int l = static_cast<int>(litepad::settings::ReadDword(L"WinLeft", 0));
        int t = static_cast<int>(litepad::settings::ReadDword(L"WinTop", 0));
        int w = static_cast<int>(litepad::settings::ReadDword(L"WinWidth", 0));
        int h = static_cast<int>(litepad::settings::ReadDword(L"WinHeight", 0));
        bool max = litepad::settings::ReadDword(L"WinMax", 0) != 0;
        RECT savedRc{l, t, l + w, t + h};
        if (w >= 300 && h >= 200 && MonitorFromRect(&savedRc, MONITOR_DEFAULTTONULL)) {
            winX = l; winY = t; winW = w; winH = h;
            showCmd = max ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
        }
    }

    HWND hwnd = CreateWindowExW(
        0, kMainWndClass, kAppName,
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        winX, winY, winW, winH,
        nullptr, nullptr, hInstance, nullptr);

    if (!hwnd) return 1;

    BOOL cloak = TRUE;
    DwmSetWindowAttribute(hwnd, 13 /* DWMWA_CLOAK */, &cloak, sizeof(cloak));

    RestoreSession();

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; argv && i < argc; ++i) {
        DoFileOpenPath(argv[i]);
    }
    if (argv) LocalFree(argv);

    ShowWindow(hwnd, showCmd);
    UpdateWindow(hwnd);
    cloak = FALSE;
    DwmSetWindowAttribute(hwnd, 13 /* DWMWA_CLOAK */, &cloak, sizeof(cloak));

    HACCEL hAccel = LoadAcceleratorsW(hInstance, MAKEINTRESOURCEW(IDR_ACCEL));
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        if (hAccel && TranslateAcceleratorW(hwnd, hAccel, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (hActCtx != INVALID_HANDLE_VALUE) {
        DeactivateActCtx(0, actCookie);
        ReleaseActCtx(hActCtx);
    }
    if (g.hSingleMutex) {
        CloseHandle(g.hSingleMutex);
        g.hSingleMutex = nullptr;
    }
    CoUninitialize();
    return static_cast<int>(msg.wParam);
}
