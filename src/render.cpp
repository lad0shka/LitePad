// render.cpp - D3D11 batch renderer presented through DirectComposition (premultiplied-alpha swapchain).
#include "render.h"

#include <cmath>
#include <cstring>

#include "shader_vs.h"
#include "shader_ps.h"

namespace {

const size_t kMaxVerts = 65536;

template <typename T>
void release_com(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

// 0xAARRGGBB straight alpha -> premultiplied float rgba.
void premultiply(uint32_t c, float out[4]) {
    const float a = static_cast<float>((c >> 24) & 255) / 255.0f;
    out[0] = static_cast<float>((c >> 16) & 255) / 255.0f * a;
    out[1] = static_cast<float>((c >> 8) & 255) / 255.0f * a;
    out[2] = static_cast<float>(c & 255) / 255.0f * a;
    out[3] = a;
}

void apply_color(Vertex& v, uint32_t c) {
    float p[4];
    premultiply(c, p);
    v.r = p[0];
    v.g = p[1];
    v.b = p[2];
    v.a = p[3];
}

// Rounds to the nearest integer and clamps to [lo, hi] (NaN -> lo).
LONG round_clamp(float v, LONG lo, LONG hi) {
    const float r = std::floor(v + 0.5f);
    if (!(r > static_cast<float>(lo))) return lo;
    if (r > static_cast<float>(hi)) return hi;
    return static_cast<LONG>(r);
}

bool create_backbuffer_rtv(ID3D11Device* dev, IDXGISwapChain1* swap, ID3D11RenderTargetView** out,
                           ID3D11Texture2D** out_tex = nullptr) {
    ID3D11Texture2D* back = nullptr;
    if (FAILED(swap->GetBuffer(0, IID_PPV_ARGS(&back)))) return false;
    const HRESULT hr = dev->CreateRenderTargetView(back, nullptr, out);
    if (SUCCEEDED(hr) && out_tex) {
        *out_tex = back;
    } else {
        back->Release();
    }
    return SUCCEEDED(hr);
}

}  // namespace

namespace {

// Every object that lives on a particular D3D11 device. Built by create_objects(), moved into the Renderer.
struct Objects {
    IDXGISwapChain1* swap = nullptr;
    ID3D11Texture2D* backbuffer = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;
    ID3D11VertexShader* vs = nullptr;
    ID3D11PixelShader* ps = nullptr;
    ID3D11InputLayout* layout = nullptr;
    ID3D11Buffer* vb = nullptr;
    ID3D11Buffer* cb = nullptr;
    ID3D11BlendState* blend = nullptr;
    ID3D11RasterizerState* raster = nullptr;
    ID3D11SamplerState* sampler = nullptr;
    ID3D11Texture2D* atlas = nullptr;
    ID3D11ShaderResourceView* atlas_srv = nullptr;
};

void release_objects(Objects& o) {
    release_com(o.rtv);
    release_com(o.backbuffer);
    release_com(o.atlas_srv);
    release_com(o.atlas);
    release_com(o.sampler);
    release_com(o.raster);
    release_com(o.blend);
    release_com(o.cb);
    release_com(o.vb);
    release_com(o.layout);
    release_com(o.ps);
    release_com(o.vs);
    release_com(o.swap);
}

// Creates the swapchain and all D3D11 pipeline objects on `dev`.
bool create_objects(ID3D11Device* dev, UINT w, UINT h, Objects& o) {
    IDXGIDevice* dxgi_dev = nullptr;
    HRESULT hr = dev->QueryInterface(IID_PPV_ARGS(&dxgi_dev));
    if (SUCCEEDED(hr)) {
        // Input latency: queue at most one frame ahead (the default 3 adds ~2 refreshes of lag to clicks).
        IDXGIDevice1* d1 = nullptr;
        if (SUCCEEDED(dxgi_dev->QueryInterface(IID_PPV_ARGS(&d1)))) {
            d1->SetMaximumFrameLatency(1);
            d1->Release();
        }
    }
    release_com(dxgi_dev);
    IDXGIFactory2* factory = nullptr;
    if (SUCCEEDED(hr)) hr = CreateDXGIFactory2(0, IID_PPV_ARGS(&factory));
    if (SUCCEEDED(hr)) {
        DXGI_SWAP_CHAIN_DESC1 sd = {};
        sd.Width = w;
        sd.Height = h;
        sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        sd.SampleDesc.Count = 1;
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.BufferCount = 2;
        sd.Scaling = DXGI_SCALING_STRETCH;
        sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        sd.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
        hr = factory->CreateSwapChainForComposition(dev, &sd, nullptr, &o.swap);
    }
    release_com(factory);
    if (FAILED(hr) || !o.swap || !create_backbuffer_rtv(dev, o.swap, &o.rtv, &o.backbuffer)) {
        release_objects(o);
        return false;
    }

    // Shaders and input layout (order matches struct Vertex, stride 52).
    if (SUCCEEDED(hr)) hr = dev->CreateVertexShader(g_vs, sizeof(g_vs), nullptr, &o.vs);
    if (SUCCEEDED(hr)) hr = dev->CreatePixelShader(g_ps, sizeof(g_ps), nullptr, &o.ps);
    if (SUCCEEDED(hr)) {
        static const D3D11_INPUT_ELEMENT_DESC kLayout[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 1, DXGI_FORMAT_R32G32_FLOAT, 0, 32, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 2, DXGI_FORMAT_R32G32_FLOAT, 0, 40, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 3, DXGI_FORMAT_R32_FLOAT, 0, 48, D3D11_INPUT_PER_VERTEX_DATA, 0},
        };
        hr = dev->CreateInputLayout(kLayout, 6, g_vs, sizeof(g_vs), &o.layout);
    }

    // Dynamic vertex buffer (kMaxVerts vertices).
    if (SUCCEEDED(hr)) {
        D3D11_BUFFER_DESC bd = {};
        bd.ByteWidth = static_cast<UINT>(kMaxVerts * sizeof(Vertex));
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        hr = dev->CreateBuffer(&bd, nullptr, &o.vb);
    }

    // Constant buffer: float2 viewport + float2 pad = 16 bytes.
    if (SUCCEEDED(hr)) {
        D3D11_BUFFER_DESC bd = {};
        bd.ByteWidth = 16;
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        hr = dev->CreateBuffer(&bd, nullptr, &o.cb);
    }

    // Premultiplied "over": dst = src + dst * (1 - src.a).
    if (SUCCEEDED(hr)) {
        D3D11_BLEND_DESC bl = {};
        D3D11_RENDER_TARGET_BLEND_DESC& rt = bl.RenderTarget[0];
        rt.BlendEnable = TRUE;
        rt.SrcBlend = D3D11_BLEND_ONE;
        rt.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        rt.BlendOp = D3D11_BLEND_OP_ADD;
        rt.SrcBlendAlpha = D3D11_BLEND_ONE;
        rt.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        rt.RenderTargetWriteMask = static_cast<UINT8>(D3D11_COLOR_WRITE_ENABLE_ALL);
        hr = dev->CreateBlendState(&bl, &o.blend);
    }

    if (SUCCEEDED(hr)) {
        D3D11_RASTERIZER_DESC rd = {};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        rd.DepthClipEnable = TRUE;
        rd.ScissorEnable = TRUE;
        hr = dev->CreateRasterizerState(&rd, &o.raster);
    }

    if (SUCCEEDED(hr)) {
        D3D11_SAMPLER_DESC sm = {};
        sm.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sm.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        sm.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        sm.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sm.ComparisonFunc = D3D11_COMPARISON_NEVER;
        sm.MaxAnisotropy = 1;
        sm.MaxLOD = D3D11_FLOAT32_MAX;
        hr = dev->CreateSamplerState(&sm, &o.sampler);
    }

    // Glyph atlas: R8_UNORM, zero-filled.
    if (SUCCEEDED(hr)) {
        const std::vector<uint8_t> zeros(static_cast<size_t>(Renderer::ATLAS_SIZE) * Renderer::ATLAS_SIZE, 0);
        D3D11_TEXTURE2D_DESC td = {};
        td.Width = Renderer::ATLAS_SIZE;
        td.Height = Renderer::ATLAS_SIZE;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA sub = {};
        sub.pSysMem = zeros.data();
        sub.SysMemPitch = Renderer::ATLAS_SIZE;
        hr = dev->CreateTexture2D(&td, &sub, &o.atlas);
        if (SUCCEEDED(hr)) hr = dev->CreateShaderResourceView(o.atlas, nullptr, &o.atlas_srv);
    }

    if (FAILED(hr)) {
        release_objects(o);
        return false;
    }
    return true;
}

HRESULT create_device(D3D_DRIVER_TYPE type, ID3D11Device** dev, ID3D11DeviceContext** ctx) {
    // The hardware device also decodes video for the preview pane (Media Foundation), when the driver can.
    if (type == D3D_DRIVER_TYPE_HARDWARE &&
        SUCCEEDED(D3D11CreateDevice(nullptr, type, nullptr,
                                    D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT, nullptr, 0,
                                    D3D11_SDK_VERSION, dev, nullptr, ctx))) {
        return S_OK;
    }
    return D3D11CreateDevice(nullptr, type, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                             D3D11_SDK_VERSION, dev, nullptr, ctx);
}

HANDLE g_warp_thread = nullptr;   // prepare_warp_device(); started and taken by the UI thread
ID3D11Device* g_warp_dev = nullptr;
ID3D11DeviceContext* g_warp_ctx = nullptr;

DWORD WINAPI warp_device_thread(void*) {
    if (FAILED(create_device(D3D_DRIVER_TYPE_WARP, &g_warp_dev, &g_warp_ctx))) {
        release_com(g_warp_ctx);
        release_com(g_warp_dev);
    }
    return 0;
}

struct HwJob {
    HWND hwnd;
    UINT msg;
};

DWORD WINAPI hw_device_thread(void* param) {
    HwJob* job = static_cast<HwJob*>(param);
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    if (SUCCEEDED(create_device(D3D_DRIVER_TYPE_HARDWARE, &dev, &ctx)) && dev && ctx) {
        if (!PostMessageW(job->hwnd, job->msg, reinterpret_cast<WPARAM>(dev), reinterpret_cast<LPARAM>(ctx))) {
            ctx->Release();
            dev->Release();
        }
    } else {
        release_com(ctx);
        release_com(dev);
        PostMessageW(job->hwnd, job->msg, 0, 0);
    }
    delete job;
    return 0;
}

}  // namespace

#define RENDERER_TAKE_OBJECTS(o)        \
    swap_ = (o).swap;                   \
    backbuffer_ = (o).backbuffer;       \
    rtv_ = (o).rtv;                     \
    vs_ = (o).vs;                       \
    ps_ = (o).ps;                       \
    layout_ = (o).layout;               \
    vb_ = (o).vb;                       \
    cb_ = (o).cb;                       \
    blend_ = (o).blend;                 \
    raster_ = (o).raster;               \
    sampler_ = (o).sampler;             \
    atlas_ = (o).atlas;                 \
    atlas_srv_ = (o).atlas_srv

bool Renderer::init(HWND hwnd, int width, int height, bool use_warp) {
    hwnd_ = hwnd;
    width_ = width > 0 ? width : 0;
    height_ = height > 0 ? height : 0;

    HRESULT hr = E_FAIL;
    if (!use_warp) hr = create_device(D3D_DRIVER_TYPE_HARDWARE, &device_, &ctx_);
    warp_ = FAILED(hr);
    if (warp_) {
        release_com(ctx_);
        release_com(device_);
        if (g_warp_thread) {
            WaitForSingleObject(g_warp_thread, INFINITE);
            CloseHandle(g_warp_thread);
            g_warp_thread = nullptr;
            std::swap(device_, g_warp_dev);
            std::swap(ctx_, g_warp_ctx);
        }
        hr = device_ && ctx_ ? S_OK : create_device(D3D_DRIVER_TYPE_WARP, &device_, &ctx_);
    }
    Objects o;
    if (FAILED(hr) ||
        !create_objects(device_, static_cast<UINT>(width > 0 ? width : 1), static_cast<UINT>(height > 0 ? height : 1), o)) {
        shutdown();
        return false;
    }
    RENDERER_TAKE_OBJECTS(o);
    glass_.init(device_);

    hr = DCompositionCreateDevice(nullptr, IID_PPV_ARGS(&dcomp_));
    // Not topmost: child windows (the Universal Viewer of the 3D preview) are shown over the picture of the window.
    if (SUCCEEDED(hr)) hr = dcomp_->CreateTargetForHwnd(hwnd, FALSE, &dtarget_);
    if (SUCCEEDED(hr)) hr = dcomp_->CreateVisual(&dvisual_);
    if (SUCCEEDED(hr)) hr = dtarget_->SetRoot(dvisual_);
    if (FAILED(hr)) {
        shutdown();
        return false;
    }
    dcomp_bind_pending_ = true;
    verts_.reserve(kMaxVerts);
    return true;
}

void Renderer::prepare_warp_device() {
    if (!g_warp_thread) g_warp_thread = CreateThread(nullptr, 0, warp_device_thread, nullptr, 0, nullptr);
}

void Renderer::create_hw_device_async(HWND notify, UINT msg) {
    HwJob* job = new HwJob{notify, msg};
    HANDLE t = CreateThread(nullptr, 0, hw_device_thread, job, 0, nullptr);
    if (t) {
        CloseHandle(t);
    } else {
        hw_device_thread(job);
    }
}

void Renderer::release_device_objects() {
    release_com(rtv_);
    release_com(backbuffer_);
    release_com(atlas_srv_);
    release_com(atlas_);
    release_com(thumb_srv_);
    release_com(thumb_tex_);
    release_com(icon_srv_);
    release_com(icon_tex_);
    release_com(image_srv_);
    release_com(image_tex_);
    release_com(sampler_);
    release_com(raster_);
    release_com(blend_);
    release_com(cb_);
    release_com(vb_);
    release_com(layout_);
    release_com(ps_);
    release_com(vs_);
}

void Renderer::trim() {
    if (!device_ || !ctx_ || warp_) return;
    IDXGIDevice3* d = nullptr;
    if (FAILED(device_->QueryInterface(IID_PPV_ARGS(&d))) || !d) return;
    ctx_->Flush();   // releases wait for the commands before them
    d->Trim();
    d->Release();
}

bool Renderer::adopt_device(ID3D11Device* device, ID3D11DeviceContext* ctx) {
    if (!device || !ctx || !device_) {
        release_com(ctx);
        release_com(device);
        return false;
    }
    verts_.clear();

    Objects o;
    if (!create_objects(device, static_cast<UINT>(width_ > 0 ? width_ : 1),
                        static_cast<UINT>(height_ > 0 ? height_ : 1), o)) {
        release_com(ctx);
        release_com(device);
        return false;
    }

    if (ctx_) {
        ctx_->ClearState();
        ctx_->Flush();
    }
    release_com(old_swap_);
    old_swap_ = swap_;
    swap_ = nullptr;
    glass_.shutdown();

    // Release everything that belongs to the old device, then take the new objects.
    // dcomp_, dtarget_, and dvisual_ are device-independent and stay intact until end_frame()
    // presents the first frame on the new swapchain and commits SetContent(swap_).
    release_device_objects();
    release_com(ctx_);
    release_com(device_);

    device_ = device;
    ctx_ = ctx;
    RENDERER_TAKE_OBJECTS(o);
    glass_.init(device_);
    warp_ = false;
    dcomp_bind_pending_ = true;
    return true;
}

#undef RENDERER_TAKE_OBJECTS

void Renderer::shutdown() {
    verts_.clear();
    glass_.shutdown();
    if (ctx_) {
        ctx_->ClearState();
        ctx_->Flush();
    }
    release_device_objects();
    delete back_;
    back_ = nullptr;
    back_refused_ = false;
    release_com(dvisual_);
    release_com(dtarget_);
    release_com(dcomp_);
    release_com(old_swap_);
    release_com(swap_);
    release_com(ctx_);
    release_com(device_);
    dcomp_bind_pending_ = false;
    width_ = 0;
    height_ = 0;
    warp_ = false;
}

void Renderer::resize(int width, int height) {
    if (width < 1 || height < 1) {
        width_ = 0;
        height_ = 0;
        return;
    }
    if (width == width_ && height == height_ && rtv_ != nullptr) return;
    width_ = width;
    height_ = height;
    if (!swap_ || !ctx_) return;

    ctx_->OMSetRenderTargets(0, nullptr, nullptr);
    release_com(rtv_);
    release_com(backbuffer_);
    if (FAILED(swap_->ResizeBuffers(0, static_cast<UINT>(width), static_cast<UINT>(height), DXGI_FORMAT_UNKNOWN, 0))) {
        return;  // rtv_ stays null; begin_frame returns false
    }
    create_backbuffer_rtv(device_, swap_, &rtv_, &backbuffer_);
}

bool Renderer::set_backdrop(bool on, float blur_px) {
    if (!on) {
        if (back_) back_->set_blur(-1.0f);
        return true;
    }
    if (!back_) {
        if (back_refused_ || !dcomp_ || !dvisual_) return false;
        // A window has one place for a picture under its child windows: the old one must be gone first.
        if (dtarget_) (void)dtarget_->SetRoot(nullptr);
        release_com(dtarget_);
        (void)dcomp_->Commit();
        (void)dcomp_->WaitForCommitCompletion();
        back_ = WindowBackdrop::create(hwnd_);
        if (back_ && !dcomp_bind_pending_ && !back_->set_content(swap_)) {
            delete back_;
            back_ = nullptr;
        }
        if (!back_) {
            back_refused_ = true;
            if (SUCCEEDED(dcomp_->CreateTargetForHwnd(hwnd_, FALSE, &dtarget_))) (void)dtarget_->SetRoot(dvisual_);
            (void)dcomp_->Commit();
            return false;
        }
        (void)dvisual_->SetContent(nullptr);
        (void)dcomp_->Commit();
    }
    back_->set_blur(blur_px);
    return true;
}

bool Renderer::backdrop_shown() const { return !back_ || back_->shown(); }

bool Renderer::begin_frame(uint32_t clear) {
    verts_.clear();
    if (width_ < 1 || height_ < 1 || !rtv_ || !ctx_) return false;
    has_clip_ = false;
    clip_rect_ = {0, 0, width_, height_};

    float c[4];
    premultiply(clear, c);
    ctx_->ClearRenderTargetView(rtv_, c);
    restore_state();
    return true;
}

void Renderer::restore_state() {
    if (!ctx_ || !rtv_) return;
    ctx_->OMSetRenderTargets(1, &rtv_, nullptr);

    D3D11_VIEWPORT vp = {};
    vp.Width = static_cast<float>(width_);
    vp.Height = static_cast<float>(height_);
    vp.MaxDepth = 1.0f;
    ctx_->RSSetViewports(1, &vp);

    RECT full = {0, 0, width_, height_};
    ctx_->RSSetScissorRects(1, &full);

    const float vpsize[4] = {static_cast<float>(width_), static_cast<float>(height_), 0.0f, 0.0f};
    ctx_->UpdateSubresource(cb_, 0, nullptr, vpsize, 0, 0);

    const UINT stride = sizeof(Vertex);
    const UINT offset = 0;
    ctx_->IASetVertexBuffers(0, 1, &vb_, &stride, &offset);
    ctx_->IASetInputLayout(layout_);
    ctx_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx_->VSSetShader(vs_, nullptr, 0);
    ctx_->PSSetShader(ps_, nullptr, 0);
    ctx_->VSSetConstantBuffers(0, 1, &cb_);
    ID3D11ShaderResourceView* srvs[4] = {atlas_srv_, thumb_srv_, icon_srv_, image_srv_};
    ctx_->PSSetShaderResources(0, 4, srvs);
    ctx_->PSSetSamplers(0, 1, &sampler_);
    ctx_->OMSetBlendState(blend_, nullptr, 0xFFFFFFFFu);
    ctx_->RSSetState(raster_);
}

void Renderer::end_frame() {
    if (width_ < 1 || height_ < 1 || !swap_ || !ctx_) {
        verts_.clear();
        return;
    }
    flush();
    if (cap_bgra_ && backbuffer_ && device_) {
        D3D11_TEXTURE2D_DESC td = {};
        backbuffer_->GetDesc(&td);
        td.Usage = D3D11_USAGE_STAGING;
        td.BindFlags = 0;
        td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        td.MiscFlags = 0;
        ID3D11Texture2D* staging = nullptr;
        if (SUCCEEDED(device_->CreateTexture2D(&td, nullptr, &staging)) && staging) {
            ctx_->CopyResource(staging, backbuffer_);
            D3D11_MAPPED_SUBRESOURCE mapped = {};
            if (SUCCEEDED(ctx_->Map(staging, 0, D3D11_MAP_READ, 0, &mapped))) {
                const int w = static_cast<int>(td.Width);
                const int h = static_cast<int>(td.Height);
                cap_bgra_->resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u);
                for (int y = 0; y < h; ++y) {
                    const uint8_t* src = static_cast<const uint8_t*>(mapped.pData) + static_cast<size_t>(y) * mapped.RowPitch;
                    uint8_t* dst = &(*cap_bgra_)[static_cast<size_t>(y) * static_cast<size_t>(w) * 4u];
                    std::memcpy(dst, src, static_cast<size_t>(w) * 4u);
                    for (int x = 0; x < w && !cap_alpha_; ++x) dst[x * 4 + 3] = 0xFFu;
                }
                ctx_->Unmap(staging, 0);
                if (cap_w_) *cap_w_ = w;
                if (cap_h_) *cap_h_ = h;
            }
            staging->Release();
        }
        cap_bgra_ = nullptr;
        cap_w_ = nullptr;
        cap_h_ = nullptr;
    }
    (void)swap_->Present(dcomp_bind_pending_ ? 0 : 1, 0);  // device-removed is ignored in this prototype
    // The old swapchain of WindowBackdrop: until the new one is on screen.
    if (back_ && old_swap_ && !dcomp_bind_pending_ && back_->shown()) release_com(old_swap_);
    if (dcomp_bind_pending_ && back_) {
        ctx_->Flush();
        (void)back_->set_content(swap_);
        dcomp_bind_pending_ = false;
    } else if (dcomp_bind_pending_) {
        ctx_->Flush();
        if (dvisual_ && dcomp_) {
            (void)dvisual_->SetContent(swap_);
            (void)dcomp_->Commit();
            // The old swapchain must stay until the new one is on screen. At startup there is none, and main.cpp
            // waits for the first frame itself.
            if (old_swap_) (void)dcomp_->WaitForCommitCompletion();
        }
        dcomp_bind_pending_ = false;
        release_com(old_swap_);
    }
}

void Renderer::fill_round_rect(float x, float y, float w, float h, float radius, uint32_t color) {
    if (!(w > 0.0f && h > 0.0f)) return;
    float r = radius < 0.0f ? 0.0f : radius;
    const float lim = (w < h ? w : h) * 0.5f;
    if (r > lim) r = lim;

    const float hw = w * 0.5f;
    const float hh = h * 0.5f;
    Vertex tl = {};
    tl.x = x;
    tl.y = y;
    tl.lx = -hw;
    tl.ly = -hh;
    tl.hw = hw;
    tl.hh = hh;
    tl.radius = r;
    apply_color(tl, color);

    Vertex br = tl;
    br.x = x + w;
    br.y = y + h;
    br.lx = hw;
    br.ly = hh;
    push_quad(tl, br);
}

void Renderer::fill_rect(float x, float y, float w, float h, uint32_t color) {
    fill_round_rect(x, y, w, h, 0.0f, color);
}

void Renderer::stroke_round_rect(float x, float y, float w, float h, float radius, float thickness, uint32_t color) {
    if (!(w > 0.0f && h > 0.0f) || !(thickness > 0.0f)) return;
    float r = radius < 0.0f ? 0.0f : radius;
    const float lim = (w < h ? w : h) * 0.5f;
    if (r > lim) r = lim;

    const float hw = w * 0.5f;
    const float hh = h * 0.5f;
    Vertex tl = {};
    tl.x = x;
    tl.y = y;
    tl.u = thickness < 0.5f ? 0.5f : thickness;
    tl.lx = -hw;
    tl.ly = -hh;
    tl.hw = hw;
    tl.hh = hh;
    tl.radius = r;
    apply_color(tl, color);

    Vertex br = tl;
    br.x = x + w;
    br.y = y + h;
    br.lx = hw;
    br.ly = hh;
    push_quad(tl, br);
}

void Renderer::draw_glyph(float x, float y, float w, float h, float u0, float v0, float u1, float v1, uint32_t color) {
    if (!(w > 0.0f && h > 0.0f)) return;
    Vertex tl = {};
    tl.x = x;
    tl.y = y;
    tl.u = u0;
    tl.v = v0;
    tl.radius = -1.0f;
    apply_color(tl, color);

    Vertex br = tl;
    br.x = x + w;
    br.y = y + h;
    br.u = u1;
    br.v = v1;
    push_quad(tl, br);
}

bool Renderer::draw_glass(const GlassSurface& surf, float scale) {
    if (!(surf.w > 0.0f && surf.h > 0.0f) || surf.opacity <= 0.001f) return true;
    const GlassConfig cfg = surf.config.clamped();
    const float px = surf.x * scale;
    const float py = surf.y * scale;
    const float pw = surf.w * scale;
    const float ph = surf.h * scale;
    const float pr = surf.radius * scale;
    const float op = std::min(1.0f, std::max(0.0f, surf.opacity));

    auto draw_fallback = [&](float fill_alpha) {
        const uint32_t fa = static_cast<uint32_t>(std::lround(fill_alpha * op * 255.0f));
        const uint32_t ba = static_cast<uint32_t>(std::lround(cfg.border_opacity * op * 255.0f));
        const uint32_t border_c = 0x00FFFFFFu | (ba << 24);
        if (ba > 0) fill_round_rect(px, py, pw, ph, pr, border_c);
        const float t = ba > 0 ? 1.0f : 0.0f;
        fill_round_rect(px + t, py + t, std::max(0.0f, pw - 2.0f * t), std::max(0.0f, ph - 2.0f * t),
                        std::max(0.0f, pr - t), (cfg.tint_color & 0x00FFFFFFu) | (fa << 24));
    };

    flush();
    if (!glass_.ready() || !backbuffer_ || (cfg.blur_radius <= 0.5f && !surf.cut)) {
        const float fb_a = (!glass_.ready() || !backbuffer_) ? 0.94f : std::max(cfg.background_opacity, surf.min_unblurred_opacity);
        draw_fallback(fb_a);
        return cfg.blur_radius <= 0.5f;
    }

    const bool was_clipped = has_clip_;
    const RECT saved_clip = clip_rect_;
    const RECT active_scissor = has_clip_ ? clip_rect_ : RECT{0, 0, width_, height_};
    const bool ok = glass_.blur_and_composite(ctx_, backbuffer_, rtv_, width_, height_, active_scissor, surf, scale, warp_);
    restore_state();
    if (was_clipped) {
        has_clip_ = true;
        clip_rect_ = saved_clip;
        ctx_->RSSetScissorRects(1, &clip_rect_);
    }
    if (!ok) {
        draw_fallback(0.94f);
        return false;
    }
    return true;
}

void Renderer::set_clip(float x, float y, float w, float h) {
    flush();
    if (!ctx_) return;
    RECT r;
    r.left = round_clamp(x, 0, width_);
    r.top = round_clamp(y, 0, height_);
    r.right = round_clamp(x + w, 0, width_);
    r.bottom = round_clamp(y + h, 0, height_);
    if (r.right < r.left) r.right = r.left;
    if (r.bottom < r.top) r.bottom = r.top;
    has_clip_ = true;
    clip_rect_ = r;
    ctx_->RSSetScissorRects(1, &r);
}

void Renderer::clear_clip() {
    flush();
    if (!ctx_) return;
    RECT full = {0, 0, width_, height_};
    has_clip_ = false;
    clip_rect_ = full;
    ctx_->RSSetScissorRects(1, &full);
}

void Renderer::upload_atlas_append(int x, int y, int w, int h, const uint8_t* pixels, int pitch) {
    if (!ctx_ || !atlas_ || !pixels || w <= 0 || h <= 0 || pitch <= 0 || x < 0 || y < 0 ||
        x + w > ATLAS_SIZE || y + h > ATLAS_SIZE) {
        return;
    }
    D3D11_BOX box = {};
    box.left = static_cast<UINT>(x);
    box.right = static_cast<UINT>(x + w);
    box.top = static_cast<UINT>(y);
    box.bottom = static_cast<UINT>(y + h);
    box.front = 0;
    box.back = 1;
    ctx_->UpdateSubresource(atlas_, 0, &box, pixels, static_cast<UINT>(pitch), 0);
}

void Renderer::clear_atlas() {
    flush();
    if (!ctx_ || !atlas_) return;
    const std::vector<uint8_t> zeros(static_cast<size_t>(ATLAS_SIZE) * ATLAS_SIZE, 0);
    ctx_->UpdateSubresource(atlas_, 0, nullptr, zeros.data(), ATLAS_SIZE, 0);
}

void Renderer::flush() {
    if (verts_.empty() || !ctx_ || !vb_) {
        verts_.clear();
        return;
    }
    D3D11_MAPPED_SUBRESOURCE m = {};
    if (SUCCEEDED(ctx_->Map(vb_, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        std::memcpy(m.pData, verts_.data(), verts_.size() * sizeof(Vertex));
        ctx_->Unmap(vb_, 0);
        ctx_->Draw(static_cast<UINT>(verts_.size()), 0);
    }
    verts_.clear();
}

// tl/br are the top-left and bottom-right corners. Per-corner fields that vary across the quad
// (x/u/lx on the horizontal axis, y/v/ly on the vertical axis) are picked from tl or br; the rest
// (color, hw, hh, radius) is shared.
void Renderer::push_quad(const Vertex& tl, const Vertex& br) {
    if (verts_.size() + 6 > kMaxVerts) flush();

    Vertex c[4];  // 0 = tl, 1 = tr, 2 = bl, 3 = br
    for (int i = 0; i < 4; ++i) {
        const bool right = (i & 1) != 0;
        const bool bottom = (i & 2) != 0;
        Vertex v = tl;
        v.x = right ? br.x : tl.x;
        v.u = right ? br.u : tl.u;
        v.lx = right ? br.lx : tl.lx;
        v.y = bottom ? br.y : tl.y;
        v.v = bottom ? br.v : tl.v;
        v.ly = bottom ? br.ly : tl.ly;
        c[i] = v;
    }
    verts_.push_back(c[0]);
    verts_.push_back(c[1]);
    verts_.push_back(c[3]);
    verts_.push_back(c[0]);
    verts_.push_back(c[3]);
    verts_.push_back(c[2]);
}

void Renderer::upload_thumb(int slot, int w, int h, const uint8_t* bgra, int pitch) {
    if (slot < 0 || slot >= THUMB_SLOTS || w > THUMB_SLOT || h > THUMB_SLOT) return;
    upload_thumb_rect((slot % THUMB_GRID) * THUMB_SLOT, (slot / THUMB_GRID) * THUMB_SLOT, w, h, bgra, pitch);
}

void Renderer::upload_thumb_rect(int ax, int ay, int w, int h, const uint8_t* bgra, int pitch) {
    const int size = THUMB_SLOT * THUMB_GRID;
    if (!ctx_ || !device_ || !bgra || ax < 0 || ay < 0 || w < 1 || h < 1 || ax + w > size || ay + h > size + PREVIEW_MAX ||
        pitch < w * 4) {
        return;
    }
    flush();
    if (!thumb_tex_) {
        D3D11_TEXTURE2D_DESC td = {};
        td.Width = static_cast<UINT>(size);
        td.Height = static_cast<UINT>(size + PREVIEW_MAX);
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(device_->CreateTexture2D(&td, nullptr, &thumb_tex_)) ||
            FAILED(device_->CreateShaderResourceView(thumb_tex_, nullptr, &thumb_srv_))) {
            release_com(thumb_srv_);
            release_com(thumb_tex_);
            return;
        }
    }
    D3D11_BOX box = {};
    box.left = static_cast<UINT>(ax);
    box.top = static_cast<UINT>(ay);
    box.right = box.left + static_cast<UINT>(w);
    box.bottom = box.top + static_cast<UINT>(h);
    box.front = 0;
    box.back = 1;
    ctx_->UpdateSubresource(thumb_tex_, 0, &box, bgra, static_cast<UINT>(pitch), 0);
    ID3D11ShaderResourceView* srvs[4] = {atlas_srv_, thumb_srv_, icon_srv_, image_srv_};
    ctx_->PSSetShaderResources(0, 4, srvs);
}

void Renderer::draw_thumb(int slot, int w, int h, float x, float y, float dw, float dh, float opacity) {
    if (slot < 0 || slot >= THUMB_SLOTS || w > THUMB_SLOT || h > THUMB_SLOT) return;
    draw_thumb_rect((slot % THUMB_GRID) * THUMB_SLOT, (slot / THUMB_GRID) * THUMB_SLOT, w, h, x, y, dw, dh, opacity);
}

void Renderer::draw_thumb_rect(int ax, int ay, int w, int h, float x, float y, float dw, float dh, float opacity) {
    if (!thumb_srv_ || w < 1 || h < 1 || !(dw > 0.0f) || !(dh > 0.0f)) return;
    if (opacity < 0.0f) opacity = 0.0f;
    if (opacity > 1.0f) opacity = 1.0f;
    const float inv = 1.0f / static_cast<float>(THUMB_SLOT * THUMB_GRID);
    const float invV = 1.0f / static_cast<float>(THUMB_SLOT * THUMB_GRID + PREVIEW_MAX);
    Vertex tl = {};
    tl.x = x;
    tl.y = y;
    tl.u = static_cast<float>(ax) * inv;
    tl.v = static_cast<float>(ay) * invV;
    tl.r = tl.g = tl.b = tl.a = opacity;
    tl.radius = -2.0f;
    Vertex br = tl;
    br.x = x + dw;
    br.y = y + dh;
    br.u = static_cast<float>(ax + w) * inv;
    br.v = static_cast<float>(ay + h) * invV;
    push_quad(tl, br);
}

bool Renderer::set_icon_atlas(int w, int h, const uint8_t* bgra) {
    if (!device_ || !ctx_ || !bgra || w < 1 || h < 1 || w > 4096 || h > 4096) return false;
    flush();
    release_com(icon_srv_);
    release_com(icon_tex_);
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = static_cast<UINT>(w);
    td.Height = static_cast<UINT>(h);
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init = {};
    init.pSysMem = bgra;
    init.SysMemPitch = static_cast<UINT>(w) * 4;
    if (FAILED(device_->CreateTexture2D(&td, &init, &icon_tex_)) ||
        FAILED(device_->CreateShaderResourceView(icon_tex_, nullptr, &icon_srv_))) {
        release_com(icon_srv_);
        release_com(icon_tex_);
        return false;
    }
    icon_w_ = w;
    icon_h_ = h;
    ID3D11ShaderResourceView* srvs[4] = {atlas_srv_, thumb_srv_, icon_srv_, image_srv_};
    ctx_->PSSetShaderResources(0, 4, srvs);
    return true;
}

void Renderer::update_icon_rect(int x, int y, int w, int h, const uint8_t* bgra, int pitch) {
    if (!icon_tex_ || !ctx_ || !bgra || x < 0 || y < 0 || w < 1 || h < 1 || x + w > icon_w_ || y + h > icon_h_) return;
    flush();
    const D3D11_BOX box = {static_cast<UINT>(x), static_cast<UINT>(y), 0, static_cast<UINT>(x + w), static_cast<UINT>(y + h), 1};
    ctx_->UpdateSubresource(icon_tex_, 0, &box, bgra, static_cast<UINT>(pitch), 0);
}

void Renderer::draw_icon_tinted(int ax, int ay, int w, int h, float x, float y, float dw, float dh, uint32_t color) {
    if (!icon_srv_ || w < 1 || h < 1 || !(dw > 0.0f) || !(dh > 0.0f)) return;
    const float iu = 1.0f / static_cast<float>(icon_w_), iv = 1.0f / static_cast<float>(icon_h_);
    Vertex tl = {};
    tl.x = x;
    tl.y = y;
    tl.u = static_cast<float>(ax) * iu;
    tl.v = static_cast<float>(ay) * iv;
    tl.radius = -4.0f;
    apply_color(tl, color);
    Vertex br = tl;
    br.x = x + dw;
    br.y = y + dh;
    br.u = static_cast<float>(ax + w) * iu;
    br.v = static_cast<float>(ay + h) * iv;
    push_quad(tl, br);
}

void Renderer::draw_icon_rect(int ax, int ay, int w, int h, float x, float y, float dw, float dh, float opacity) {
    if (!icon_srv_ || w < 1 || h < 1 || !(dw > 0.0f) || !(dh > 0.0f)) return;
    if (opacity < 0.0f) opacity = 0.0f;
    if (opacity > 1.0f) opacity = 1.0f;
    const float iu = 1.0f / static_cast<float>(icon_w_), iv = 1.0f / static_cast<float>(icon_h_);
    Vertex tl = {};
    tl.x = x;
    tl.y = y;
    tl.u = static_cast<float>(ax) * iu;
    tl.v = static_cast<float>(ay) * iv;
    tl.r = tl.g = tl.b = tl.a = opacity;
    tl.radius = -3.0f;
    Vertex br = tl;
    br.x = x + dw;
    br.y = y + dh;
    br.u = static_cast<float>(ax + w) * iu;
    br.v = static_cast<float>(ay + h) * iv;
    push_quad(tl, br);
}
void Renderer::release_texture(GpuTex& t) {
    release_com(t.srv);
    release_com(t.tex);
    t.w = t.h = 0;
}

bool Renderer::create_texture(int w, int h, const uint8_t* bgra, bool mips, GpuTex& out) {
    release_texture(out);
    if (!device_ || !ctx_ || !bgra || w < 1 || h < 1 || w > 8192 || h > 8192) return false;
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = static_cast<UINT>(w);
    td.Height = static_cast<UINT>(h);
    td.MipLevels = mips ? 0u : 1u;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = mips ? (D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET) : D3D11_BIND_SHADER_RESOURCE;
    td.MiscFlags = mips ? D3D11_RESOURCE_MISC_GENERATE_MIPS : 0u;
    if (FAILED(device_->CreateTexture2D(&td, nullptr, &out.tex)) ||
        FAILED(device_->CreateShaderResourceView(out.tex, nullptr, &out.srv))) {
        release_texture(out);
        return false;
    }
    ctx_->UpdateSubresource(out.tex, 0, nullptr, bgra, static_cast<UINT>(w) * 4, 0);
    if (mips) ctx_->GenerateMips(out.srv);
    out.w = w;
    out.h = h;
    return true;
}

bool Renderer::set_image(int w, int h, const uint8_t* bgra) {
    if (!device_ || !ctx_ || !bgra || w < 1 || h < 1 || w > 8192 || h > 8192) return false;
    flush();
    GpuTex gt;
    if (!create_texture(w, h, bgra, true, gt)) return false;
    release_com(image_srv_);
    release_com(image_tex_);
    image_tex_ = gt.tex;
    image_srv_ = gt.srv;
    image_w_ = w;
    image_h_ = h;
    image_video_ = false;
    ID3D11ShaderResourceView* srvs[4] = {atlas_srv_, thumb_srv_, icon_srv_, image_srv_};
    ctx_->PSSetShaderResources(0, 4, srvs);
    return true;
}

ID3D11Texture2D* Renderer::video_target(int w, int h, bool* fresh) {
    if (fresh) *fresh = false;
    if (!device_ || !ctx_ || w < 1 || h < 1 || w > 8192 || h > 8192) return nullptr;
    if (image_tex_ && image_w_ == w && image_h_ == h && image_video_) return image_tex_;
    flush();
    release_com(image_srv_);
    release_com(image_tex_);
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = static_cast<UINT>(w);
    td.Height = static_cast<UINT>(h);
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    if (FAILED(device_->CreateTexture2D(&td, nullptr, &image_tex_)) ||
        FAILED(device_->CreateShaderResourceView(image_tex_, nullptr, &image_srv_))) {
        release_com(image_srv_);
        release_com(image_tex_);
        return nullptr;
    }
    image_w_ = w;
    image_h_ = h;
    image_video_ = true;
    ID3D11ShaderResourceView* srvs[4] = {atlas_srv_, thumb_srv_, icon_srv_, image_srv_};
    ctx_->PSSetShaderResources(0, 4, srvs);
    if (fresh) *fresh = true;
    return image_tex_;
}

void Renderer::clear_image() {
    if (!image_srv_) return;
    flush();
    release_com(image_srv_);
    release_com(image_tex_);
    if (ctx_) {
        ID3D11ShaderResourceView* srvs[4] = {atlas_srv_, thumb_srv_, icon_srv_, nullptr};
        ctx_->PSSetShaderResources(0, 4, srvs);
    }
}

void Renderer::push_picture(int tex_w, int tex_h, float sx, float sy, float sw, float sh, float x, float y, float dw, float dh, float opacity) {
    if (opacity < 0.0f) opacity = 0.0f;
    if (opacity > 1.0f) opacity = 1.0f;
    const float iu = 1.0f / static_cast<float>(tex_w), iv = 1.0f / static_cast<float>(tex_h);
    Vertex tl = {};
    tl.x = x;
    tl.y = y;
    tl.u = sx * iu;
    tl.v = sy * iv;
    tl.r = tl.g = tl.b = tl.a = opacity;
    tl.radius = -5.0f;
    Vertex br = tl;
    br.x = x + dw;
    br.y = y + dh;
    br.u = (sx + sw) * iu;
    br.v = (sy + sh) * iv;
    push_quad(tl, br);
}

void Renderer::draw_image(float sx, float sy, float sw, float sh, float x, float y, float dw, float dh, float opacity) {
    if (!image_srv_ || image_w_ < 1 || image_h_ < 1 || !(sw > 0.0f) || !(sh > 0.0f) || !(dw > 0.0f) ||
        !(dh > 0.0f)) {
        return;
    }
    push_picture(image_w_, image_h_, sx, sy, sw, sh, x, y, dw, dh, opacity);
}

void Renderer::draw_texture(const GpuTex& t, float sx, float sy, float sw, float sh, float x, float y, float dw,
                            float dh, float opacity) {
    if (!ctx_ || !t.srv || t.w < 1 || t.h < 1 || !(sw > 0.0f) || !(sh > 0.0f) || !(dw > 0.0f) || !(dh > 0.0f)) {
        return;
    }
    flush();
    ID3D11ShaderResourceView* srv = t.srv;
    ctx_->PSSetShaderResources(3, 1, &srv);
    push_picture(t.w, t.h, sx, sy, sw, sh, x, y, dw, dh, opacity);
    flush();
    ctx_->PSSetShaderResources(3, 1, &image_srv_);
}

void Renderer::draw_texture_quad(const GpuTex& t, const float xy[8], float opacity) {
    if (!ctx_ || !t.srv || t.w < 1 || t.h < 1) return;
    flush();
    ID3D11ShaderResourceView* srv = t.srv;
    ctx_->PSSetShaderResources(3, 1, &srv);
    Vertex c[4] = {};
    for (int i = 0; i < 4; ++i) {
        c[i].x = xy[i * 2];
        c[i].y = xy[i * 2 + 1];
        c[i].u = static_cast<float>(i & 1);
        c[i].v = static_cast<float>(i >> 1);
        c[i].r = c[i].g = c[i].b = c[i].a = std::min(1.0f, std::max(0.0f, opacity));
        c[i].radius = -5.0f;
    }
    for (const int i : {0, 1, 3, 0, 3, 2}) verts_.push_back(c[i]);
    flush();
    ctx_->PSSetShaderResources(3, 1, &image_srv_);
}
