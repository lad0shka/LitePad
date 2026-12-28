// app_backdrop.cpp - see app_backdrop.h.
#include "app_backdrop.h"
#include <unknwn.h>
#include <initguid.h>       // the names of the effects of Direct2D are defined here
#include <d2d1_1.h>
#include <d2d1effects.h>
#include <DispatcherQueue.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.Numerics.h>
#include <winrt/Windows.Graphics.Effects.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.Composition.h>
#include <winrt/Windows.UI.Composition.Desktop.h>
#include <windows.graphics.effects.interop.h>
#include <windows.ui.composition.interop.h>
#include <cwchar>
#include <new>
#include <vector>

namespace wf = winrt::Windows::Foundation;
namespace wge = winrt::Windows::Graphics::Effects;
namespace wuc = winrt::Windows::UI::Composition;
namespace fxi = ABI::Windows::Graphics::Effects;

namespace {

constexpr wchar_t kBlurAmount[] = L"Blur.BlurAmount";
constexpr float kSaturation = 1.25f;

// One Direct2D effect with one source, described for the compositor.
struct Effect : winrt::implements<Effect, wge::IGraphicsEffect, wge::IGraphicsEffectSource, fxi::IGraphicsEffectD2D1Interop> {
    GUID id = {};
    std::vector<wf::IInspectable> props;
    wge::IGraphicsEffectSource source{nullptr};
    winrt::hstring name;

    winrt::hstring Name() const { return name; }
    void Name(const winrt::hstring& n) { name = n; }

    HRESULT __stdcall GetEffectId(GUID* out) noexcept override {
        *out = id;
        return S_OK;
    }
    HRESULT __stdcall GetNamedPropertyMapping(LPCWSTR prop, UINT* index, fxi::GRAPHICS_EFFECT_PROPERTY_MAPPING* mapping) noexcept override {
        if (id != CLSID_D2D1GaussianBlur || !prop || wcscmp(prop, L"BlurAmount") != 0) return E_INVALIDARG;
        *index = D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION;
        *mapping = fxi::GRAPHICS_EFFECT_PROPERTY_MAPPING_DIRECT;
        return S_OK;
    }
    HRESULT __stdcall GetPropertyCount(UINT* count) noexcept override {
        *count = static_cast<UINT>(props.size());
        return S_OK;
    }
    HRESULT __stdcall GetProperty(UINT index, ABI::Windows::Foundation::IPropertyValue** out) noexcept override {
        if (index >= props.size()) return E_BOUNDS;
        return props[index].as(winrt::guid_of<wf::IPropertyValue>(), reinterpret_cast<void**>(out));
    }
    HRESULT __stdcall GetSource(UINT index, fxi::IGraphicsEffectSource** out) noexcept override {
        if (index != 0) return E_BOUNDS;
        winrt::copy_to_abi(source, *reinterpret_cast<void**>(out));
        return S_OK;
    }
    HRESULT __stdcall GetSourceCount(UINT* count) noexcept override {
        *count = 1;
        return S_OK;
    }
};

wge::IGraphicsEffect blur_and_saturation() {
    auto blur = winrt::make_self<Effect>();
    blur->id = CLSID_D2D1GaussianBlur;
    blur->name = L"Blur";
    blur->props = {wf::PropertyValue::CreateSingle(0.0f), wf::PropertyValue::CreateUInt32(D2D1_GAUSSIANBLUR_OPTIMIZATION_BALANCED),
                   wf::PropertyValue::CreateUInt32(D2D1_BORDER_MODE_HARD)};
    blur->source = wuc::CompositionEffectSourceParameter(L"back");
    auto sat = winrt::make_self<Effect>();
    sat->id = CLSID_D2D1Saturation;
    sat->name = L"Saturation";
    sat->props = {wf::PropertyValue::CreateSingle(kSaturation)};
    sat->source = blur.as<wge::IGraphicsEffectSource>();
    return sat.as<wge::IGraphicsEffect>();
}

// The compositor needs a dispatcher queue on its thread. One for the life of the program.
bool ensure_queue() {
    static winrt::Windows::System::DispatcherQueueController queue{nullptr};
    if (queue || winrt::Windows::System::DispatcherQueue::GetForCurrentThread()) return true;
    using Create = HRESULT(WINAPI*)(DispatcherQueueOptions, ABI::Windows::System::IDispatcherQueueController**);
    const HMODULE dll = LoadLibraryExW(L"CoreMessaging.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    const Create create = dll ? reinterpret_cast<Create>(reinterpret_cast<void*>(GetProcAddress(dll, "CreateDispatcherQueueController"))) : nullptr;
    if (!create) return false;
    const DispatcherQueueOptions o = {sizeof(o), DQTYPE_THREAD_CURRENT, DQTAT_COM_NONE};
    return SUCCEEDED(create(o, reinterpret_cast<ABI::Windows::System::IDispatcherQueueController**>(winrt::put_abi(queue))));
}

}  // namespace

struct WindowBackdrop::Parts {
    wuc::Compositor compositor{nullptr};
    wuc::Desktop::DesktopWindowTarget target{nullptr};
    wuc::SpriteVisual behind{nullptr};    // what is under the window
    wuc::SpriteVisual picture{nullptr};   // the window itself
    wuc::CompositionEffectBrush brush{nullptr};
    wf::IAsyncAction commit{nullptr};
    float blur = -1.0f;
};

WindowBackdrop* WindowBackdrop::create(HWND hwnd) {
    WindowBackdrop* w = new (std::nothrow) WindowBackdrop();
    if (!w) return nullptr;
    try {
        w->p_ = new Parts();
        Parts& p = *w->p_;
        if (!ensure_queue()) {
            delete w;
            return nullptr;
        }
        p.compositor = wuc::Compositor();
        // Not topmost: child windows (the Universal Viewer of the 3D preview) are shown over the picture of the window.
        winrt::check_hresult(p.compositor.as<ABI::Windows::UI::Composition::Desktop::ICompositorDesktopInterop>()->CreateDesktopWindowTarget(
            hwnd, FALSE, reinterpret_cast<ABI::Windows::UI::Composition::Desktop::IDesktopWindowTarget**>(winrt::put_abi(p.target))));
        const auto root = p.compositor.CreateContainerVisual();
        root.RelativeSizeAdjustment({1.0f, 1.0f});
        p.brush = p.compositor.CreateEffectFactory(blur_and_saturation(), {kBlurAmount}).CreateBrush();
        p.brush.SetSourceParameter(L"back", p.compositor.CreateBackdropBrush());
        p.behind = p.compositor.CreateSpriteVisual();
        p.behind.RelativeSizeAdjustment({1.0f, 1.0f});
        p.behind.Brush(p.brush);
        p.behind.IsVisible(false);
        p.picture = p.compositor.CreateSpriteVisual();
        p.picture.RelativeSizeAdjustment({1.0f, 1.0f});
        root.Children().InsertAtTop(p.behind);
        root.Children().InsertAtTop(p.picture);
        p.target.Root(root);
        return w;
    } catch (...) {   // an old or a cut-down Windows
        delete w;
        return nullptr;
    }
}

WindowBackdrop::~WindowBackdrop() {
    if (!p_) return;
    try {
        if (p_->target) p_->target.Close();
        if (p_->compositor) p_->compositor.Close();
    } catch (...) {
    }
    delete p_;
}

bool WindowBackdrop::set_content(IDXGISwapChain1* swap) {
    try {
        wuc::ICompositionSurface surface{nullptr};
        winrt::check_hresult(p_->compositor.as<ABI::Windows::UI::Composition::ICompositorInterop>()->CreateCompositionSurfaceForSwapChain(
            swap, reinterpret_cast<ABI::Windows::UI::Composition::ICompositionSurface**>(winrt::put_abi(surface))));
        const auto brush = p_->compositor.CreateSurfaceBrush(surface);
        brush.Stretch(wuc::CompositionStretch::None);
        brush.HorizontalAlignmentRatio(0.0f);
        brush.VerticalAlignmentRatio(0.0f);
        brush.BitmapInterpolationMode(wuc::CompositionBitmapInterpolationMode::NearestNeighbor);
        p_->picture.Brush(brush);
        p_->commit = p_->compositor.RequestCommitAsync();
        return true;
    } catch (...) {
        return false;
    }
}

void WindowBackdrop::set_blur(float px) {
    if (px == p_->blur) return;
    try {
        if (px >= 0.0f) p_->brush.Properties().InsertScalar(kBlurAmount, px);
        if ((px >= 0.0f) != (p_->blur >= 0.0f)) p_->behind.IsVisible(px >= 0.0f);
        p_->blur = px;
    } catch (...) {
    }
}

bool WindowBackdrop::shown() const {
    try {
        return !p_->commit || p_->commit.Status() != wf::AsyncStatus::Started;
    } catch (...) {
        return true;
    }
}
