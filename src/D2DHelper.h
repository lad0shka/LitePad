#pragma once
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>

inline ID2D1Factory* gD2DFactory = nullptr;
inline IDWriteFactory* gDWriteFactory = nullptr;

inline void InitD2D() {
    if (!gD2DFactory) {
        D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &gD2DFactory);
    }
    if (!gDWriteFactory) {
        DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                            reinterpret_cast<IUnknown**>(&gDWriteFactory));
    }
}

inline void ShutdownD2D() {
    if (gDWriteFactory) { gDWriteFactory->Release(); gDWriteFactory = nullptr; }
    if (gD2DFactory) { gD2DFactory->Release(); gD2DFactory = nullptr; }
}

inline D2D1_COLOR_F ToD2DColor(COLORREF c, float alpha = 1.0f) {
    return D2D1::ColorF(GetRValue(c) / 255.0f, GetGValue(c) / 255.0f, GetBValue(c) / 255.0f, alpha);
}

struct D2DTarget {
    ID2D1HwndRenderTarget* rt = nullptr;
    ID2D1SolidColorBrush* brush = nullptr;

    bool Ensure(HWND hwnd) {
        if (!gD2DFactory || !hwnd) return false;
        RECT rc{};
        GetClientRect(hwnd, &rc);
        UINT w = static_cast<UINT>(rc.right > 0 ? rc.right : 1);
        UINT h = static_cast<UINT>(rc.bottom > 0 ? rc.bottom : 1);
        if (!rt) {
            D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
                D2D1_RENDER_TARGET_TYPE_DEFAULT,
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
                96.0f, 96.0f);
            D2D1_HWND_RENDER_TARGET_PROPERTIES hwndProps =
                D2D1::HwndRenderTargetProperties(hwnd, D2D1::SizeU(w, h), D2D1_PRESENT_OPTIONS_IMMEDIATELY);
            if (FAILED(gD2DFactory->CreateHwndRenderTarget(props, hwndProps, &rt))) return false;
            rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
            if (FAILED(rt->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1), &brush))) {
                rt->Release();
                rt = nullptr;
                return false;
            }
        } else {
            D2D1_SIZE_U sz = rt->GetPixelSize();
            if (sz.width != w || sz.height != h) {
                rt->Resize(D2D1::SizeU(w, h));
            }
        }
        return true;
    }

    void Discard() {
        if (brush) { brush->Release(); brush = nullptr; }
        if (rt) { rt->Release(); rt = nullptr; }
    }

    void Fill(const D2D1_RECT_F& r, COLORREF c, float a = 1.0f) {
        brush->SetColor(ToD2DColor(c, a));
        rt->FillRectangle(r, brush);
    }

    void FillRound(const D2D1_ROUNDED_RECT& r, COLORREF c, float a = 1.0f) {
        brush->SetColor(ToD2DColor(c, a));
        rt->FillRoundedRectangle(r, brush);
    }
};

inline IDWriteTextFormat* MakeTextFormat(const wchar_t* face, float sizePx,
                                          DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL) {
    if (!gDWriteFactory) return nullptr;
    IDWriteTextFormat* fmt = nullptr;
    gDWriteFactory->CreateTextFormat(face, nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, sizePx, L"", &fmt);
    return fmt;
}
