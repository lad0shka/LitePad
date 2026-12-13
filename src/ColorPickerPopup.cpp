#include "ColorPickerPopup.h"
#include "D2DHelper.h"

#include <dwmapi.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace litepad {
namespace {

const wchar_t* kPickerClass = L"LitePadColorPickerPopup";
const wchar_t* kOverlayClass = L"LitePadColorPickerOverlay";
constexpr int kPickerWidth = 240;
constexpr UINT kSvBmpSize = 128;
constexpr DWORD kDwmwaWindowCornerPreference = 33;
constexpr DWORD kDwmwcpRound = 2;

void RgbToHsv(COLORREF c, float& h, float& s, float& v) {
    float r = GetRValue(c) / 255.0f;
    float g = GetGValue(c) / 255.0f;
    float b = GetBValue(c) / 255.0f;
    float mx = std::max({r, g, b});
    float mn = std::min({r, g, b});
    float d = mx - mn;
    v = mx;
    s = (mx > 0.0f) ? (d / mx) : 0.0f;
    if (d <= 0.0f) {
        h = 0.0f;
    } else if (mx == r) {
        h = 60.0f * std::fmod((g - b) / d + (g < b ? 6.0f : 0.0f), 6.0f);
    } else if (mx == g) {
        h = 60.0f * ((b - r) / d + 2.0f);
    } else {
        h = 60.0f * ((r - g) / d + 4.0f);
    }
    if (h < 0.0f) h += 360.0f;
    if (h >= 360.0f) h -= 360.0f;
}

COLORREF HsvToRgb(float h, float s, float v) {
    h = std::fmod(h, 360.0f);
    if (h < 0.0f) h += 360.0f;
    s = std::clamp(s, 0.0f, 1.0f);
    v = std::clamp(v, 0.0f, 1.0f);

    float c = v * s;
    float x = c * (1.0f - std::abs(std::fmod(h / 60.0f, 2.0f) - 1.0f));
    float m = v - c;
    float r = 0.0f, g = 0.0f, b = 0.0f;
    if (h < 60.0f) { r = c; g = x; b = 0; }
    else if (h < 120.0f) { r = x; g = c; b = 0; }
    else if (h < 180.0f) { r = 0; g = c; b = x; }
    else if (h < 240.0f) { r = 0; g = x; b = c; }
    else if (h < 300.0f) { r = x; g = 0; b = c; }
    else { r = c; g = 0; b = x; }

    return RGB(
        static_cast<int>(std::round((r + m) * 255.0f)),
        static_cast<int>(std::round((g + m) * 255.0f)),
        static_cast<int>(std::round((b + m) * 255.0f)));
}

bool PtInRectF(const D2D1_RECT_F& r, float x, float y) {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

void DrawCheckerboard(D2DTarget& target, const D2D1_RECT_F& rc, float cell) {
    target.rt->PushAxisAlignedClip(rc, D2D1_ANTIALIAS_MODE_ALIASED);
    COLORREF c1 = RGB(204, 204, 204);
    COLORREF c2 = RGB(255, 255, 255);
    target.Fill(rc, c2);
    int rows = static_cast<int>(std::ceil((rc.bottom - rc.top) / cell));
    int cols = static_cast<int>(std::ceil((rc.right - rc.left) / cell));
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
            if ((r + c) & 1) {
                float x = rc.left + static_cast<float>(c) * cell;
                float y = rc.top + static_cast<float>(r) * cell;
                target.Fill(D2D1::RectF(x, y, x + cell, y + cell), c1);
            }
        }
    }
    target.rt->PopAxisAlignedClip();
}

void DrawSliderThumb(D2DTarget& target, float cx, float cy, COLORREF fill) {
    D2D1_ELLIPSE thumb = D2D1::Ellipse(D2D1::Point2F(cx, cy), 7.0f, 7.0f);
    target.brush->SetColor(ToD2DColor(fill));
    target.rt->FillEllipse(thumb, target.brush);
    target.brush->SetColor(D2D1::ColorF(1, 1, 1, 1.0f));
    target.rt->DrawEllipse(thumb, target.brush, 2.0f);
}

enum class DragMode { None, SV, Hue, Alpha };
enum class HoverBtn { None, Orig, Apply };

struct PopupState {
    HWND hwnd = nullptr;
    ThemePalette pal{};
    COLORREF initColor = 0;
    int initAlpha = 255;
    bool hasAlpha = false;

    float h = 0.0f;
    float s = 1.0f;
    float v = 1.0f;
    int alpha = 255;

    DragMode drag = DragMode::None;
    HoverBtn hover = HoverBtn::None;
    bool outsideSampling = false;
    bool initialized = false;
    bool committed = false;
    bool done = false;

    D2DTarget target{};
    ID2D1Bitmap* svBmp = nullptr;
    ID2D1LinearGradientBrush* hueBrush = nullptr;
    ID2D1LinearGradientBrush* alphaBrush = nullptr;
    COLORREF cachedAlphaRgb = CLR_INVALID;
    std::vector<UINT32> svPixels;
    float cachedHue = -1.0f;
    IDWriteTextFormat* textFmt = nullptr;

    HBITMAP snapBmp = nullptr;
    const uint32_t* snapBits = nullptr;
    int snapX = 0;
    int snapY = 0;
    int snapW = 0;
    int snapH = 0;
    COLORREF lastSampled = CLR_INVALID;

    D2D1_RECT_F svRect{10.0f, 10.0f, 230.0f, 150.0f};
    D2D1_RECT_F hueRect{10.0f, 160.0f, 230.0f, 174.0f};
    D2D1_RECT_F alphaRect{};
    D2D1_RECT_F origSwatchRect{};
    D2D1_RECT_F currSwatchRect{};
    D2D1_RECT_F eyedropperRect{};
    D2D1_RECT_F labelRect{};
    D2D1_RECT_F applyRect{};
    int totalH = 220;

    void InitLayout() {
        float bottomY = hasAlpha ? 208.0f : 184.0f;
        totalH = hasAlpha ? 244 : 220;
        alphaRect = hasAlpha ? D2D1::RectF(10.0f, 184.0f, 230.0f, 198.0f) : D2D1::RectF(0, 0, 0, 0);
        origSwatchRect = D2D1::RectF(10.0f, bottomY, 32.0f, bottomY + 26.0f);
        currSwatchRect = D2D1::RectF(32.0f, bottomY, 54.0f, bottomY + 26.0f);
        eyedropperRect = D2D1::RectF(62.0f, bottomY, 88.0f, bottomY + 26.0f);
        labelRect      = D2D1::RectF(94.0f, bottomY, 198.0f, bottomY + 26.0f);
        applyRect      = D2D1::RectF(202.0f, bottomY, 230.0f, bottomY + 26.0f);
    }

    void Finish(bool commit) noexcept {
        if (!done) {
            committed = commit;
            done = true;
        }
    }

    void EnsureResources() {
        if (!textFmt) {
            textFmt = MakeTextFormat(L"Consolas", 11.5f);
            if (textFmt) {
                textFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                textFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            }
        }
        if (!hueBrush && target.rt) {
            D2D1_GRADIENT_STOP stops[7]{
                {0.0f / 6.0f, D2D1::ColorF(1, 0, 0, 1)},
                {1.0f / 6.0f, D2D1::ColorF(1, 1, 0, 1)},
                {2.0f / 6.0f, D2D1::ColorF(0, 1, 0, 1)},
                {3.0f / 6.0f, D2D1::ColorF(0, 1, 1, 1)},
                {4.0f / 6.0f, D2D1::ColorF(0, 0, 1, 1)},
                {5.0f / 6.0f, D2D1::ColorF(1, 0, 1, 1)},
                {6.0f / 6.0f, D2D1::ColorF(1, 0, 0, 1)},
            };
            ID2D1GradientStopCollection* gsc = nullptr;
            if (SUCCEEDED(target.rt->CreateGradientStopCollection(stops, 7, &gsc))) {
                target.rt->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(
                        D2D1::Point2F(hueRect.left, hueRect.top),
                        D2D1::Point2F(hueRect.right, hueRect.top)),
                    gsc, &hueBrush);
                gsc->Release();
            }
        }
    }

    void EnsureSvBitmap() {
        if (!target.rt) return;
        if (svBmp && std::abs(cachedHue - h) < 0.05f) return;
        if (!svBmp) {
            D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
            if (FAILED(target.rt->CreateBitmap(D2D1::SizeU(kSvBmpSize, kSvBmpSize), nullptr, 0, bp, &svBmp))) {
                return;
            }
        }
        if (svPixels.size() != static_cast<size_t>(kSvBmpSize) * kSvBmpSize) {
            svPixels.resize(static_cast<size_t>(kSvBmpSize) * kSvBmpSize);
        }
        COLORREF pure = HsvToRgb(h, 1.0f, 1.0f);
        float pr = static_cast<float>(GetRValue(pure));
        float pg = static_cast<float>(GetGValue(pure));
        float pb = static_cast<float>(GetBValue(pure));
        for (UINT y = 0; y < kSvBmpSize; ++y) {
            float vv = 1.0f - static_cast<float>(y) / static_cast<float>(kSvBmpSize - 1);
            for (UINT x = 0; x < kSvBmpSize; ++x) {
                float ss = static_cast<float>(x) / static_cast<float>(kSvBmpSize - 1);
                float invS = 1.0f - ss;
                UINT32 r = static_cast<UINT32>((255.0f * invS + pr * ss) * vv + 0.5f);
                UINT32 g = static_cast<UINT32>((255.0f * invS + pg * ss) * vv + 0.5f);
                UINT32 b = static_cast<UINT32>((255.0f * invS + pb * ss) * vv + 0.5f);
                svPixels[y * kSvBmpSize + x] = 0xFF000000u | (r << 16) | (g << 8) | b;
            }
        }
        svBmp->CopyFromMemory(nullptr, svPixels.data(), kSvBmpSize * 4);
        cachedHue = h;
    }

    void DrawSvSquare() {
        if (svBmp) {
            target.rt->DrawBitmap(svBmp, svRect, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        }
        target.brush->SetColor(ToD2DColor(pal.gutterBorder, 0.7f));
        target.rt->DrawRectangle(svRect, target.brush, 1.0f);

        float svX = svRect.left + s * (svRect.right - svRect.left);
        float svY = svRect.top + (1.0f - v) * (svRect.bottom - svRect.top);
        D2D1_ELLIPSE svRing = D2D1::Ellipse(D2D1::Point2F(svX, svY), 5.5f, 5.5f);
        target.brush->SetColor(D2D1::ColorF(0, 0, 0, 0.65f));
        target.rt->DrawEllipse(svRing, target.brush, 2.5f);
        target.brush->SetColor(D2D1::ColorF(1, 1, 1, 1.0f));
        target.rt->DrawEllipse(svRing, target.brush, 1.5f);
    }

    void DrawHueBar() {
        if (hueBrush) {
            target.rt->FillRoundedRectangle(D2D1::RoundedRect(hueRect, 4.0f, 4.0f), hueBrush);
        }
        float hx = hueRect.left + (h / 360.0f) * (hueRect.right - hueRect.left);
        float hy = (hueRect.top + hueRect.bottom) * 0.5f;
        DrawSliderThumb(target, hx, hy, HsvToRgb(h, 1.0f, 1.0f));
    }

    void DrawAlphaBar(COLORREF currRgb) {
        if (!hasAlpha) return;
        DrawCheckerboard(target, alphaRect, 5.0f);
        if (!alphaBrush || cachedAlphaRgb != currRgb) {
            if (alphaBrush) { alphaBrush->Release(); alphaBrush = nullptr; }
            D2D1_GRADIENT_STOP stops[2]{
                {0.0f, ToD2DColor(currRgb, 0.0f)},
                {1.0f, ToD2DColor(currRgb, 1.0f)},
            };
            ID2D1GradientStopCollection* gsc = nullptr;
            if (SUCCEEDED(target.rt->CreateGradientStopCollection(stops, 2, &gsc))) {
                target.rt->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(
                        D2D1::Point2F(alphaRect.left, alphaRect.top),
                        D2D1::Point2F(alphaRect.right, alphaRect.top)),
                    gsc, &alphaBrush);
                gsc->Release();
            }
            cachedAlphaRgb = currRgb;
        }
        if (alphaBrush) {
            target.rt->FillRectangle(alphaRect, alphaBrush);
        }
        target.brush->SetColor(ToD2DColor(pal.gutterBorder, 0.6f));
        target.rt->DrawRectangle(alphaRect, target.brush, 1.0f);

        float ax = alphaRect.left + (static_cast<float>(alpha) / 255.0f) * (alphaRect.right - alphaRect.left);
        float ay = (alphaRect.top + alphaRect.bottom) * 0.5f;
        DrawSliderThumb(target, ax, ay, currRgb);
    }

    void DrawBottomRow(COLORREF currRgb) {
        DrawCheckerboard(target, origSwatchRect, 5.0f);
        target.Fill(origSwatchRect, initColor, static_cast<float>(initAlpha) / 255.0f);
        DrawCheckerboard(target, currSwatchRect, 5.0f);
        target.Fill(currSwatchRect, currRgb, hasAlpha ? (static_cast<float>(alpha) / 255.0f) : 1.0f);
        target.brush->SetColor(ToD2DColor(pal.gutterBorder));
        target.rt->DrawRectangle(D2D1::RectF(origSwatchRect.left, origSwatchRect.top,
                                             currSwatchRect.right, currSwatchRect.bottom),
                                 target.brush, 1.0f);

        bool active = outsideSampling;
        COLORREF bg = active ? pal.accent : pal.sideBg;
        target.FillRound(D2D1::RoundedRect(eyedropperRect, 4.0f, 4.0f), bg, active ? 1.0f : 0.85f);
        if (!active) {
            target.brush->SetColor(ToD2DColor(pal.accent, 0.55f));
            target.rt->DrawRoundedRectangle(D2D1::RoundedRect(eyedropperRect, 4.0f, 4.0f), target.brush, 1.0f);
        }
        target.brush->SetColor(ToD2DColor(active ? RGB(255, 255, 255) : pal.editorText));
        float ex = (eyedropperRect.left + eyedropperRect.right) * 0.5f;
        float ey = (eyedropperRect.top + eyedropperRect.bottom) * 0.5f;
        target.rt->DrawLine(D2D1::Point2F(ex - 5.0f, ey + 5.0f), D2D1::Point2F(ex + 2.0f, ey - 2.0f), target.brush, 1.6f);
        target.rt->DrawLine(D2D1::Point2F(ex + 0.5f, ey - 3.5f), D2D1::Point2F(ex + 3.5f, ey - 0.5f), target.brush, 1.6f);
        target.rt->DrawLine(D2D1::Point2F(ex + 2.0f, ey - 2.0f), D2D1::Point2F(ex + 5.0f, ey - 5.0f), target.brush, 3.0f);

        if (textFmt) {
            wchar_t hexBuf[16]{};
            if (hasAlpha) {
                swprintf_s(hexBuf, L"#%02X%02X%02X%02X",
                           GetRValue(currRgb), GetGValue(currRgb), GetBValue(currRgb), alpha);
            } else {
                swprintf_s(hexBuf, L"#%02X%02X%02X",
                           GetRValue(currRgb), GetGValue(currRgb), GetBValue(currRgb));
            }
            target.brush->SetColor(ToD2DColor(pal.editorText));
            target.rt->DrawText(hexBuf, static_cast<UINT32>(wcslen(hexBuf)), textFmt, labelRect, target.brush);
        }

        target.FillRound(D2D1::RoundedRect(applyRect, 4.0f, 4.0f), pal.accent,
                         hover == HoverBtn::Apply ? 0.85f : 1.0f);
        target.brush->SetColor(D2D1::ColorF(1, 1, 1, 1.0f));
        float ax = (applyRect.left + applyRect.right) * 0.5f;
        float ay = (applyRect.top + applyRect.bottom) * 0.5f;
        target.rt->DrawLine(D2D1::Point2F(ax - 5.0f, ay + 0.5f), D2D1::Point2F(ax - 1.5f, ay + 4.0f), target.brush, 1.8f);
        target.rt->DrawLine(D2D1::Point2F(ax - 1.5f, ay + 4.0f), D2D1::Point2F(ax + 5.5f, ay - 4.0f), target.brush, 1.8f);
    }

    void Paint() {
        if (!target.Ensure(hwnd)) return;
        EnsureResources();
        EnsureSvBitmap();

        target.rt->BeginDraw();
        RECT rc{};
        GetClientRect(hwnd, &rc);
        float w = static_cast<float>(rc.right);
        float ht = static_cast<float>(rc.bottom);

        target.Fill(D2D1::RectF(0, 0, w, ht), pal.panelBg);
        target.brush->SetColor(ToD2DColor(pal.gutterBorder));
        target.rt->DrawRectangle(D2D1::RectF(0.5f, 0.5f, w - 0.5f, ht - 0.5f), target.brush, 1.0f);

        COLORREF currRgb = HsvToRgb(h, s, v);
        DrawSvSquare();
        DrawHueBar();
        DrawAlphaBar(currRgb);
        DrawBottomRow(currRgb);

        if (target.rt->EndDraw() == D2DERR_RECREATE_TARGET) {
            if (alphaBrush) { alphaBrush->Release(); alphaBrush = nullptr; cachedAlphaRgb = CLR_INVALID; }
            if (hueBrush) { hueBrush->Release(); hueBrush = nullptr; }
            if (svBmp) { svBmp->Release(); svBmp = nullptr; }
            target.Discard();
        }
    }

    void UpdateFromDrag(float x, float y) {
        if (drag == DragMode::SV) {
            s = std::clamp((x - svRect.left) / (svRect.right - svRect.left), 0.0f, 1.0f);
            v = 1.0f - std::clamp((y - svRect.top) / (svRect.bottom - svRect.top), 0.0f, 1.0f);
            InvalidateRect(hwnd, nullptr, FALSE);
        } else if (drag == DragMode::Hue) {
            float t = std::clamp((x - hueRect.left) / (hueRect.right - hueRect.left), 0.0f, 1.0f);
            h = t * 359.99f;
            InvalidateRect(hwnd, nullptr, FALSE);
        } else if (drag == DragMode::Alpha && hasAlpha) {
            float t = std::clamp((x - alphaRect.left) / (alphaRect.right - alphaRect.left), 0.0f, 1.0f);
            alpha = static_cast<int>(std::round(t * 255.0f));
            InvalidateRect(hwnd, nullptr, FALSE);
        }
    }

    void CaptureScreen() {
        snapX = GetSystemMetrics(SM_XVIRTUALSCREEN);
        snapY = GetSystemMetrics(SM_YVIRTUALSCREEN);
        snapW = GetSystemMetrics(SM_CXVIRTUALSCREEN);
        snapH = GetSystemMetrics(SM_CYVIRTUALSCREEN);
        if (snapW <= 0 || snapH <= 0) return;

        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = snapW;
        bmi.bmiHeader.biHeight = -snapH;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        HDC sdc = GetDC(nullptr);
        if (!sdc) return;
        HDC mdc = CreateCompatibleDC(sdc);
        if (mdc) {
            void* bits = nullptr;
            snapBmp = CreateDIBSection(mdc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
            if (snapBmp && bits) {
                HGDIOBJ old = SelectObject(mdc, snapBmp);
                BitBlt(mdc, 0, 0, snapW, snapH, sdc, snapX, snapY, SRCCOPY);
                SelectObject(mdc, old);
                snapBits = static_cast<const uint32_t*>(bits);
            }
            DeleteDC(mdc);
        }
        ReleaseDC(nullptr, sdc);
    }

    void SampleScreenPixel() {
        POINT sp{};
        GetCursorPos(&sp);
        if (!snapBits) return;
        int bx = sp.x - snapX;
        int by = sp.y - snapY;
        if (bx < 0 || bx >= snapW || by < 0 || by >= snapH) return;
        uint32_t px = snapBits[static_cast<size_t>(by) * static_cast<size_t>(snapW) + static_cast<size_t>(bx)];
        COLORREF c = RGB((px >> 16) & 0xFF, (px >> 8) & 0xFF, px & 0xFF);
        if (c != lastSampled) {
            lastSampled = c;
            RgbToHsv(c, h, s, v);
            InvalidateRect(hwnd, nullptr, FALSE);
            UpdateWindow(hwnd);
        }
    }

    void Cleanup() {
        if (snapBmp) { DeleteObject(snapBmp); snapBmp = nullptr; snapBits = nullptr; }
        if (alphaBrush) { alphaBrush->Release(); alphaBrush = nullptr; cachedAlphaRgb = CLR_INVALID; }
        if (hueBrush) { hueBrush->Release(); hueBrush = nullptr; }
        if (svBmp) { svBmp->Release(); svBmp = nullptr; }
        if (textFmt) { textFmt->Release(); textFmt = nullptr; }
        target.Discard();
    }
};

LRESULT CALLBACK OverlayWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    PopupState* st = reinterpret_cast<PopupState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        st = static_cast<PopupState*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        return TRUE;
    }
    if (!st) return DefWindowProcW(hwnd, msg, wParam, lParam);

    switch (msg) {
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_SETCURSOR:
            SetCursor(LoadCursorW(nullptr, IDC_CROSS));
            return TRUE;
        case WM_MOUSEMOVE:
            if (!st->outsideSampling) {
                st->outsideSampling = true;
                InvalidateRect(st->hwnd, nullptr, FALSE);
            }
            st->SampleScreenPixel();
            return 0;
        case WM_LBUTTONDOWN:
            st->SampleScreenPixel();
            st->Finish(true);
            return 0;
        case WM_RBUTTONDOWN:
            st->Finish(false);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK PickerWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    PopupState* st = reinterpret_cast<PopupState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        st = static_cast<PopupState*>(cs->lpCreateParams);
        st->hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        return TRUE;
    }
    if (!st) return DefWindowProcW(hwnd, msg, wParam, lParam);

    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd, &ps);
            st->Paint();
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_SETCURSOR: {
            if (st->hover != HoverBtn::None) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            SetCursor(LoadCursorW(nullptr, IDC_ARROW));
            return TRUE;
        }
        case WM_LBUTTONDOWN: {
            float x = static_cast<float>(static_cast<short>(LOWORD(lParam)));
            float y = static_cast<float>(static_cast<short>(HIWORD(lParam)));
            if (PtInRectF(st->svRect, x, y)) {
                st->drag = DragMode::SV;
                SetCapture(hwnd);
                st->UpdateFromDrag(x, y);
            } else if (PtInRectF(st->hueRect, x, y)) {
                st->drag = DragMode::Hue;
                SetCapture(hwnd);
                st->UpdateFromDrag(x, y);
            } else if (st->hasAlpha && PtInRectF(st->alphaRect, x, y)) {
                st->drag = DragMode::Alpha;
                SetCapture(hwnd);
                st->UpdateFromDrag(x, y);
            } else if (PtInRectF(st->origSwatchRect, x, y)) {
                RgbToHsv(st->initColor, st->h, st->s, st->v);
                st->alpha = st->initAlpha;
                st->lastSampled = CLR_INVALID;
                InvalidateRect(hwnd, nullptr, FALSE);
            } else if (PtInRectF(st->applyRect, x, y)) {
                st->Finish(true);
            }
            return 0;
        }
        case WM_MOUSEMOVE: {
            float x = static_cast<float>(static_cast<short>(LOWORD(lParam)));
            float y = static_cast<float>(static_cast<short>(HIWORD(lParam)));
            if (st->drag != DragMode::None) {
                st->UpdateFromDrag(x, y);
                return 0;
            }
            if (st->outsideSampling) {
                st->outsideSampling = false;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            HoverBtn nh = HoverBtn::None;
            if (PtInRectF(st->origSwatchRect, x, y)) nh = HoverBtn::Orig;
            else if (PtInRectF(st->applyRect, x, y)) nh = HoverBtn::Apply;
            if (nh != st->hover) {
                st->hover = nh;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONUP:
            if (st->drag != DragMode::None) {
                st->drag = DragMode::None;
                ReleaseCapture();
            }
            return 0;
        case WM_RBUTTONDOWN:
            st->Finish(false);
            return 0;
        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) {
                st->Finish(false);
                return 0;
            }
            if (wParam == VK_RETURN) {
                st->Finish(true);
                return 0;
            }
            break;
        case WM_ACTIVATE:
            if (st->initialized && LOWORD(wParam) == WA_INACTIVE) {
                st->Finish(false);
            }
            return 0;
        case WM_DESTROY:
            st->Cleanup();
            st->done = true;
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void EnsurePickerClass(HINSTANCE hInst) {
    static bool registered = false;
    if (registered) return;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = PickerWndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kPickerClass;
    RegisterClassExW(&wc);

    WNDCLASSEXW owc{};
    owc.cbSize = sizeof(owc);
    owc.lpfnWndProc = OverlayWndProc;
    owc.hInstance = hInst;
    owc.hCursor = LoadCursorW(nullptr, IDC_CROSS);
    owc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    owc.lpszClassName = kOverlayClass;
    RegisterClassExW(&owc);

    registered = true;
}

}  // namespace

bool ColorPickerPopup::Pick(HWND owner, POINT screenAnchor, int anchorHeight,
                            const ThemePalette& pal, COLORREF initColor, int initAlpha,
                            bool hasAlpha, COLORREF& outColor, int& outAlpha) {
    HINSTANCE hInst = owner ? reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(owner, GWLP_HINSTANCE)) : GetModuleHandleW(nullptr);
    EnsurePickerClass(hInst);

    PopupState state{};
    state.pal = pal;
    state.initColor = initColor;
    state.initAlpha = std::clamp(initAlpha, 0, 255);
    state.hasAlpha = hasAlpha;
    state.alpha = state.initAlpha;
    RgbToHsv(initColor, state.h, state.s, state.v);
    state.InitLayout();

    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    HMONITOR hMon = MonitorFromPoint(screenAnchor, MONITOR_DEFAULTTONEAREST);
    GetMonitorInfoW(hMon, &mi);
    RECT work = mi.rcWork;

    int x = std::clamp(static_cast<int>(screenAnchor.x), static_cast<int>(work.left),
                       static_cast<int>(work.right) - kPickerWidth);
    int y = screenAnchor.y + anchorHeight + 4;
    if (y + state.totalH > work.bottom) {
        y = screenAnchor.y - state.totalH - 4;
    }
    y = std::clamp(y, static_cast<int>(work.top), static_cast<int>(work.bottom) - state.totalH);

    state.CaptureScreen();

    HWND overlayHwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        kOverlayClass, L"",
        WS_POPUP | WS_VISIBLE,
        state.snapX, state.snapY, state.snapW, state.snapH,
        owner, nullptr, hInst, &state);
    if (overlayHwnd) {
        SetLayeredWindowAttributes(overlayHwnd, 0, 1, LWA_ALPHA);
    }

    HWND hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        kPickerClass, L"",
        WS_POPUP | WS_VISIBLE,
        x, y, kPickerWidth, state.totalH,
        owner, nullptr, hInst, &state);
    if (!hwnd) {
        if (overlayHwnd && IsWindow(overlayHwnd)) DestroyWindow(overlayHwnd);
        state.Cleanup();
        return false;
    }

    DWORD cornerPref = kDwmwcpRound;
    DwmSetWindowAttribute(hwnd, kDwmwaWindowCornerPreference, &cornerPref, sizeof(cornerPref));
    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    state.initialized = true;
    SetFocus(hwnd);

    MSG msg{};
    while (!state.done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (GetCapture() == hwnd) ReleaseCapture();
    if (IsWindow(hwnd)) {
        DestroyWindow(hwnd);
    }
    if (overlayHwnd && IsWindow(overlayHwnd)) {
        DestroyWindow(overlayHwnd);
    }
    state.Cleanup();
    if (owner && IsWindow(owner)) SetFocus(owner);

    if (state.committed) {
        outColor = HsvToRgb(state.h, state.s, state.v);
        outAlpha = state.alpha;
        return true;
    }
    return false;
}

}  // namespace litepad
