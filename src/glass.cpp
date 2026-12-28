// glass.cpp - Reusable Frosted Glass / Backdrop Blur implementation (Dual Kawase + DWM backdrop).
#include "glass.h"
#include <dwmapi.h>
#include <algorithm>
#include <cmath>
#include <cstring>

#include "glass_vs.h"
#include "glass_down_ps.h"
#include "glass_up_ps.h"
#include "glass_comp_ps.h"

namespace {

template <typename T>
void release_com(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

struct KawaseCB {
    float uv_bounds[4];
    float step_info[4];
    float uv_scale[4];
};

uint32_t with_rgb_tint(uint32_t rgb, float darken_or_lighten) {
    // Adjust tint slightly per surface role while preserving hue.
    auto adj = [&](int shift) -> uint32_t {
        const float c = static_cast<float>((rgb >> shift) & 0xFFu) + darken_or_lighten * 255.0f;
        const int v = static_cast<int>(std::lround(std::min(255.0f, std::max(0.0f, c))));
        return static_cast<uint32_t>(v) << shift;
    };
    return 0xFF000000u | adj(16) | adj(8) | adj(0);
}

uint32_t effective_tint(const GlassConfig& c, bool dark, float offset) {
    // When tint_color uses the default dark slate, adapt cleanly to light theme.
    uint32_t base = c.tint_color;
    if (!dark && base == 0xFF1C1C20u) base = 0xFFF4F5F8u;
    return with_rgb_tint(base, dark ? offset : -offset);
}

// Panels above the content (menus, dialogs, the selection plate, tool bars of the preview): always the theme's color.
// The user's own tint is for the window itself.
uint32_t raised_tint(bool dark) { return dark ? 0xFF2E2E32u : 0xFFFAFAFBu; }

int round_up_64(int v) {
    if (v < 64) return 64;
    return ((v + 63) / 64) * 64;
}

}  // namespace

GlassConfig GlassConfig::clamped() const {
    GlassConfig c = *this;
    c.blur_radius = std::min(48.0f, std::max(0.0f, c.blur_radius));
    c.background_opacity = std::min(1.0f, std::max(0.0f, c.background_opacity));
    c.border_opacity = 0.0f;
    c.saturation = std::min(2.0f, std::max(0.50f, c.saturation));
    c.blur_quality = std::min(static_cast<int>(GLASS_HIGH), std::max(static_cast<int>(GLASS_LOW), c.blur_quality));
    return c;
}

GlassSurface GlassSurface::sheet(float x, float y, float w, float h, float radius, uint32_t tint, float tint_opacity, float noise, float opacity) {
    GlassSurface s;
    s.x = x;
    s.y = y;
    s.w = w;
    s.h = h;
    s.radius = radius;
    s.opacity = opacity;
    s.cut = true;
    s.preserve_alpha = true;
    s.noise = noise;
    s.config.tint_color = tint;
    s.config.background_opacity = tint_opacity;
    return s;
}

GlassSurface GlassSurface::navbar(float x, float y, float w, float h, const GlassConfig& base, bool dark,
                                  float radius, bool highlight, float opacity) {
    GlassSurface s;
    s.x = x;
    s.y = y;
    s.w = w;
    s.h = h;
    s.radius = radius;
    s.opacity = opacity;
    s.preserve_alpha = true;
    s.config = base.clamped();
    if (highlight) {
        const bool isDefault = s.config.tint_color == 0xFF1C1C20u || s.config.tint_color == 0xFFF4F5F8u;
        s.config.tint_color = isDefault ? (dark ? 0xFF1E1E20u : 0xFFFFFFFFu) : effective_tint(s.config, dark, 0.01f);
        s.config.background_opacity = std::min(0.92f, std::max(0.32f, s.config.background_opacity + 0.12f));
    } else {
        s.config.tint_color = effective_tint(s.config, dark, 0.01f);
        s.config.background_opacity = std::max(0.16f, s.config.background_opacity * (dark ? 0.44f : 0.30f));
    }
    return s;
}

GlassSurface GlassSurface::floating(float x, float y, float w, float h, float radius, const GlassConfig& base,
                                    bool dark, float opacity) {
    GlassSurface s;
    s.x = x;
    s.y = y;
    s.w = w;
    s.h = h;
    s.radius = radius;
    s.opacity = opacity;
    s.min_unblurred_opacity = 0.88f;
    s.preserve_alpha = true;
    s.config = base.clamped();
    s.config.tint_color = raised_tint(dark);
    s.config.background_opacity = std::min(0.94f, std::max(0.32f, s.config.background_opacity + 0.12f));
    return s;
}

bool glass_set_window_backdrop(HWND hwnd, bool enable) {
    if (!hwnd) return false;
    BOOL comp_enabled = FALSE;
    if (!enable || FAILED(DwmIsCompositionEnabled(&comp_enabled)) || !comp_enabled) {
        const DWORD none = 1;   // DWMSBT_NONE
        (void)DwmSetWindowAttribute(hwnd, static_cast<DWMWINDOWATTRIBUTE>(38), &none, sizeof(none));
        MARGINS m = {0, 0, 0, 0};
        (void)DwmExtendFrameIntoClientArea(hwnd, &m);
        return false;
    }
    MARGINS m = {-1, -1, -1, -1};
    if (FAILED(DwmExtendFrameIntoClientArea(hwnd, &m))) return false;
    const DWORD backdrop = 3;   // DWMSBT_TRANSIENTWINDOW (Windows 11 Acrylic backdrop)
    if (SUCCEEDED(DwmSetWindowAttribute(hwnd, static_cast<DWMWINDOWATTRIBUTE>(38), &backdrop, sizeof(backdrop)))) {
        return true;
    }
    MARGINS reset = {0, 0, 0, 0};
    (void)DwmExtendFrameIntoClientArea(hwnd, &reset);
    return false;
}

bool GlassPipeline::init(ID3D11Device* dev) {
    shutdown();
    if (!dev) return false;
    dev_ = dev;

    blur_fmt_ = DXGI_FORMAT_B8G8R8A8_UNORM;
    UINT fmt_support = 0;
    const UINT need = D3D11_FORMAT_SUPPORT_RENDER_TARGET | D3D11_FORMAT_SUPPORT_SHADER_SAMPLE;
    if (SUCCEEDED(dev->CheckFormatSupport(DXGI_FORMAT_R16G16B16A16_FLOAT, &fmt_support)) &&
        (fmt_support & need) == need) {
        blur_fmt_ = DXGI_FORMAT_R16G16B16A16_FLOAT;
    }

    HRESULT hr = dev->CreateVertexShader(g_glass_vs, sizeof(g_glass_vs), nullptr, &vs_);
    if (SUCCEEDED(hr)) hr = dev->CreatePixelShader(g_glass_down_ps, sizeof(g_glass_down_ps), nullptr, &ps_down_);
    if (SUCCEEDED(hr)) hr = dev->CreatePixelShader(g_glass_up_ps, sizeof(g_glass_up_ps), nullptr, &ps_up_);
    if (SUCCEEDED(hr)) hr = dev->CreatePixelShader(g_glass_comp_ps, sizeof(g_glass_comp_ps), nullptr, &ps_comp_);

    if (SUCCEEDED(hr)) {
        D3D11_BUFFER_DESC bd = {};
        bd.ByteWidth = sizeof(KawaseCB);
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        hr = dev->CreateBuffer(&bd, nullptr, &cb_kawase_);
    }
    if (SUCCEEDED(hr)) {
        D3D11_BUFFER_DESC bd = {};
        bd.ByteWidth = sizeof(CompCB);
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        hr = dev->CreateBuffer(&bd, nullptr, &cb_comp_);
    }
    if (SUCCEEDED(hr)) {
        D3D11_SAMPLER_DESC sm = {};
        sm.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        sm.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        sm.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        sm.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sm.ComparisonFunc = D3D11_COMPARISON_NEVER;
        sm.MaxAnisotropy = 1;
        sm.MaxLOD = D3D11_FLOAT32_MAX;
        hr = dev->CreateSamplerState(&sm, &sampler_);
    }
    if (SUCCEEDED(hr)) {
        D3D11_BLEND_DESC bl = {};
        bl.RenderTarget[0].BlendEnable = FALSE;
        bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        hr = dev->CreateBlendState(&bl, &blend_opaque_);
    }
    if (SUCCEEDED(hr)) {
        D3D11_BLEND_DESC bl = {};
        D3D11_RENDER_TARGET_BLEND_DESC& rt = bl.RenderTarget[0];
        rt.BlendEnable = TRUE;
        rt.SrcBlend = D3D11_BLEND_ONE;
        rt.DestBlend = D3D11_BLEND_INV_SRC1_ALPHA;
        rt.BlendOp = D3D11_BLEND_OP_ADD;
        rt.SrcBlendAlpha = D3D11_BLEND_ONE;
        rt.DestBlendAlpha = D3D11_BLEND_INV_SRC1_ALPHA;
        rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        hr = dev->CreateBlendState(&bl, &blend_premul_);
    }
    if (SUCCEEDED(hr)) {
        D3D11_RASTERIZER_DESC rd = {};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        rd.DepthClipEnable = TRUE;
        rd.ScissorEnable = FALSE;
        hr = dev->CreateRasterizerState(&rd, &raster_noscissor_);
        if (SUCCEEDED(hr)) {
            rd.ScissorEnable = TRUE;
            hr = dev->CreateRasterizerState(&rd, &raster_scissor_);
        }
    }
    if (FAILED(hr)) {
        shutdown();
        return false;
    }
    return true;
}

void GlassPipeline::release_pool() {
    release_com(srv_out_);
    release_com(rtv_out_);
    release_com(tex_out_);
    for (int i = 0; i < kMaxLevels; ++i) {
        release_com(srv_[i]);
        release_com(rtv_[i]);
        release_com(tex_[i]);
    }
    pool_w_ = 0;
    pool_h_ = 0;
}

void GlassPipeline::shutdown() {
    release_pool();
    release_com(raster_scissor_);
    release_com(raster_noscissor_);
    release_com(blend_premul_);
    release_com(blend_opaque_);
    release_com(sampler_);
    release_com(cb_comp_);
    release_com(cb_kawase_);
    release_com(ps_comp_);
    release_com(ps_up_);
    release_com(ps_down_);
    release_com(vs_);
    dev_ = nullptr;
}

bool GlassPipeline::ensure_pool(ID3D11DeviceContext* ctx, int w, int h, int frame_w, int frame_h) {
    if (!dev_ || w < 1 || h < 1) return false;
    const int ref_w = std::max(w, frame_w);
    const int ref_h = std::max(h, frame_h);
    if (tex_[0] && tex_out_ && pool_w_ >= w && pool_h_ >= h &&
        pool_w_ <= ref_w * 2 + 256 && pool_h_ <= ref_h * 2 + 256) {
        return true;
    }
    const int prev_w = pool_w_;
    const int prev_h = pool_h_;
    release_pool();
    // Grow monotonically up to the frame's capped extent so alternating wide (navbar) and tall (modal)
    // surfaces never ping-pong pool reallocations on every frame.
    const int want_w = std::max(w, std::min(prev_w, ref_w));
    const int want_h = std::max(h, std::min(prev_h, ref_h));
    const int pw = round_up_64(want_w);
    const int ph = round_up_64(want_h);
    auto make_rt = [&](int tw, int th, DXGI_FORMAT fmt, ID3D11Texture2D** out_t, ID3D11RenderTargetView** out_r,
                       ID3D11ShaderResourceView** out_s) -> bool {
        D3D11_TEXTURE2D_DESC td = {};
        td.Width = static_cast<UINT>(tw);
        td.Height = static_cast<UINT>(th);
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = fmt;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        if (FAILED(dev_->CreateTexture2D(&td, nullptr, out_t)) ||
            FAILED(dev_->CreateRenderTargetView(*out_t, nullptr, out_r)) ||
            FAILED(dev_->CreateShaderResourceView(*out_t, nullptr, out_s))) {
            return false;
        }
        if (ctx) {
            const float zeros[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            ctx->ClearRenderTargetView(*out_r, zeros);
        }
        return true;
    };
    if (!make_rt(pw, ph, blur_fmt_, &tex_out_, &rtv_out_, &srv_out_)) {
        release_pool();
        return false;
    }
    int lw = pw;
    int lh = ph;
    for (int i = 0; i < kMaxLevels; ++i) {
        const DXGI_FORMAT fmt = (i == 0) ? DXGI_FORMAT_B8G8R8A8_UNORM : blur_fmt_;
        if (!make_rt(lw, lh, fmt, &tex_[i], &rtv_[i], &srv_[i])) {
            release_pool();
            return false;
        }
        lw = std::max(1, lw / 2);
        lh = std::max(1, lh / 2);
    }
    pool_w_ = pw;
    pool_h_ = ph;
    return true;
}

bool GlassPipeline::blur_and_composite(ID3D11DeviceContext* ctx, ID3D11Texture2D* backbuffer,
                                         ID3D11RenderTargetView* back_rtv, int back_w, int back_h,
                                         const RECT& active_scissor, const GlassSurface& surf, float scale,
                                         bool warp) {
    if (!ctx || !backbuffer || !back_rtv || !ready() || back_w < 1 || back_h < 1) return false;
    if (!(surf.w > 0.0f && surf.h > 0.0f) || surf.opacity <= 0.001f) return true;

    const GlassConfig cfg = surf.config.clamped();
    const float rx = surf.x * scale;
    const float ry = surf.y * scale;
    const float rw = surf.w * scale;
    const float rh = surf.h * scale;
    const LONG sx0 = std::max<LONG>(active_scissor.left, static_cast<LONG>(std::floor(rx)));
    const LONG sy0 = std::max<LONG>(active_scissor.top, static_cast<LONG>(std::floor(ry)));
    const LONG sx1 = std::min<LONG>(active_scissor.right, static_cast<LONG>(std::ceil(rx + rw)));
    const LONG sy1 = std::min<LONG>(active_scissor.bottom, static_cast<LONG>(std::ceil(ry + rh)));
    if (sx1 <= sx0 || sy1 <= sy0) return true;

    if (surf.cut) {   // no picture of the window is needed
        CompCB comp = {};
        comp.rect[0] = rx;
        comp.rect[1] = ry;
        comp.rect[2] = rw;
        comp.rect[3] = rh;
        comp.params[0] = std::max(0.0f, surf.radius * scale);
        composite(ctx, back_rtv, back_w, back_h, {sx0, sy0, sx1, sy1}, surf, cfg, comp, nullptr);
        return true;
    }

    const float blur_px = cfg.blur_radius * scale;
    int max_passes = cfg.blur_quality == GLASS_HIGH ? 5 : (cfg.blur_quality == GLASS_LOW ? 3 : 4);
    if (warp) max_passes = std::min(max_passes, 3);
    max_passes = std::min(kMaxLevels - 1, std::max(1, max_passes));
    // Add mip levels instead of pushing Kawase step offset above 1.5, avoiding tap-skipping seams.
    int passes = 1;
    while (passes < max_passes && blur_px / (static_cast<float>(1 << (passes - 1)) * 2.5f) > 1.5f) {
        ++passes;
    }

    const float pad_px = std::min(96.0f, std::max(16.0f, blur_px * 1.5f));
    const int pad = static_cast<int>(std::ceil(pad_px));
    const int pad_x = surf.clip_sides ? 0 : pad;   // 0: the edge pixels repeat (clamp) instead of the neighbor
    const int cap_x0 = std::max(0, static_cast<int>(std::floor(rx)) - pad_x);
    const int cap_y0 = std::max(0, static_cast<int>(std::floor(ry)) - pad);
    const int cap_x1 = std::min(back_w, static_cast<int>(std::ceil(rx + rw)) + pad_x);
    const int cap_y1 = std::min(back_h, static_cast<int>(std::ceil(ry + rh)) + pad);
    const int cap_w = cap_x1 - cap_x0;
    const int cap_h = cap_y1 - cap_y0;
    if (cap_w < 1 || cap_h < 1) return true;

    if (!ensure_pool(ctx, cap_w, cap_h, back_w, back_h)) return false;

    int lw[kMaxLevels] = {};
    int lh[kMaxLevels] = {};
    int tw[kMaxLevels] = {};
    int th[kMaxLevels] = {};
    lw[0] = cap_w;
    lh[0] = cap_h;
    tw[0] = pool_w_;
    th[0] = pool_h_;
    for (int i = 1; i <= passes; ++i) {
        tw[i] = std::max(1, tw[i - 1] / 2);
        th[i] = std::max(1, th[i - 1] / 2);
        lw[i] = std::min(tw[i], std::max(1, (lw[i - 1] + 1) / 2));
        lh[i] = std::min(th[i], std::max(1, (lh[i - 1] + 1) / 2));
    }

    ID3D11ShaderResourceView* null_srv[4] = {nullptr, nullptr, nullptr, nullptr};
    ctx->OMSetRenderTargets(0, nullptr, nullptr);
    ctx->PSSetShaderResources(0, 4, null_srv);

    // 1. Copy only the required region (+ blur padding) from the rendered backbuffer.
    D3D11_BOX src_box = {};
    src_box.left = static_cast<UINT>(cap_x0);
    src_box.top = static_cast<UINT>(cap_y0);
    src_box.right = static_cast<UINT>(cap_x1);
    src_box.bottom = static_cast<UINT>(cap_y1);
    src_box.front = 0;
    src_box.back = 1;
    ctx->CopySubresourceRegion(tex_[0], 0, 0, 0, 0, backbuffer, 0, &src_box);

    // 2. Dual Kawase pyramid setup.
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(vs_, nullptr, 0);
    ctx->PSSetSamplers(0, 1, &sampler_);
    ctx->PSSetConstantBuffers(0, 1, &cb_kawase_);
    ctx->OMSetBlendState(blend_opaque_, nullptr, 0xFFFFFFFFu);
    ctx->RSSetState(raster_noscissor_);

    const float denom = static_cast<float>(1 << (passes - 1));
    const float k_offset = std::min(1.5f, std::max(0.45f, blur_px / (denom * 2.5f)));

    auto run_kawase = [&](ID3D11PixelShader* ps, int src_idx, ID3D11RenderTargetView* dst_rtv, int dst_idx,
                          float step_scale) {
        const float stw = static_cast<float>(tw[src_idx]);
        const float sth = static_cast<float>(th[src_idx]);
        const float slw = static_cast<float>(lw[src_idx]);
        const float slh = static_cast<float>(lh[src_idx]);
        KawaseCB cb = {};
        cb.uv_bounds[0] = 0.5f / stw;
        cb.uv_bounds[1] = 0.5f / sth;
        cb.uv_bounds[2] = std::max(cb.uv_bounds[0], (slw - 0.5f) / stw);
        cb.uv_bounds[3] = std::max(cb.uv_bounds[1], (slh - 0.5f) / sth);
        cb.step_info[0] = step_scale / stw;
        cb.step_info[1] = step_scale / sth;
        cb.step_info[2] = k_offset;
        cb.uv_scale[0] = slw / stw;
        cb.uv_scale[1] = slh / sth;
        ctx->UpdateSubresource(cb_kawase_, 0, nullptr, &cb, 0, 0);

        D3D11_VIEWPORT vp = {};
        vp.Width = static_cast<float>(lw[dst_idx]);
        vp.Height = static_cast<float>(lh[dst_idx]);
        vp.MaxDepth = 1.0f;
        ctx->RSSetViewports(1, &vp);
        ctx->OMSetRenderTargets(1, &dst_rtv, nullptr);
        ctx->PSSetShader(ps, nullptr, 0);
        ctx->PSSetShaderResources(0, 1, &srv_[src_idx]);
        ctx->Draw(3, 0);
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
        ctx->PSSetShaderResources(0, 1, null_srv);
    };

    for (int i = 0; i < passes; ++i) {
        run_kawase(ps_down_, i, rtv_[i + 1], i + 1, 1.0f);
    }
    for (int i = passes; i >= 1; --i) {
        ID3D11RenderTargetView* dst = (i == 1) ? rtv_out_ : rtv_[i - 1];
        run_kawase(ps_up_, i, dst, i - 1, 0.5f);
    }

    // 3. Composite blurred region back onto backbuffer with tint, saturation, specular highlight and border.
    CompCB comp = {};
    comp.rect[0] = rx;
    comp.rect[1] = ry;
    comp.rect[2] = rw;
    comp.rect[3] = rh;
    comp.uv_rect[0] = (rx - static_cast<float>(cap_x0)) / static_cast<float>(pool_w_);
    comp.uv_rect[1] = (ry - static_cast<float>(cap_y0)) / static_cast<float>(pool_h_);
    comp.uv_rect[2] = (rx + rw - static_cast<float>(cap_x0)) / static_cast<float>(pool_w_);
    comp.uv_rect[3] = (ry + rh - static_cast<float>(cap_y0)) / static_cast<float>(pool_h_);
    comp.uv_clamp[0] = 0.5f / static_cast<float>(pool_w_);
    comp.uv_clamp[1] = 0.5f / static_cast<float>(pool_h_);
    comp.uv_clamp[2] = std::max(comp.uv_clamp[0], (static_cast<float>(cap_w) - 0.5f) / static_cast<float>(pool_w_));
    comp.uv_clamp[3] = std::max(comp.uv_clamp[1], (static_cast<float>(cap_h) - 0.5f) / static_cast<float>(pool_h_));
    comp.params[0] = std::max(0.0f, surf.radius * scale);
    composite(ctx, back_rtv, back_w, back_h, {sx0, sy0, sx1, sy1}, surf, cfg, comp, srv_out_);
    return true;
}

// The last pass: `comp` has the place of the surface and of its blurred picture.
void GlassPipeline::composite(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* back_rtv, int back_w, int back_h, const RECT& clip,
                              const GlassSurface& surf, const GlassConfig& cfg, CompCB& comp, ID3D11ShaderResourceView* blurred) {
    comp.params[1] = cfg.background_opacity;
    comp.params[2] = cfg.saturation;
    comp.params[3] = cfg.border_opacity;
    comp.tint[0] = static_cast<float>((cfg.tint_color >> 16) & 255) / 255.0f;
    comp.tint[1] = static_cast<float>((cfg.tint_color >> 8) & 255) / 255.0f;
    comp.tint[2] = static_cast<float>(cfg.tint_color & 255) / 255.0f;
    comp.tint[3] = std::min(1.0f, std::max(0.0f, surf.opacity));
    comp.border[0] = comp.border[1] = comp.border[2] = 1.0f;   // [3] is not used
    comp.flags[0] = surf.preserve_alpha ? 1.0f : 0.0f;
    comp.flags[1] = surf.cut ? 1.0f : 0.0f;
    comp.flags[2] = surf.noise;
    ctx->UpdateSubresource(cb_comp_, 0, nullptr, &comp, 0, 0);

    D3D11_VIEWPORT vp = {};
    vp.Width = static_cast<float>(back_w);
    vp.Height = static_cast<float>(back_h);
    vp.MaxDepth = 1.0f;
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(vs_, nullptr, 0);
    ctx->PSSetSamplers(0, 1, &sampler_);
    ctx->RSSetViewports(1, &vp);
    ctx->RSSetScissorRects(1, &clip);
    ctx->RSSetState(raster_scissor_);
    ctx->OMSetRenderTargets(1, &back_rtv, nullptr);
    ctx->OMSetBlendState(blend_premul_, nullptr, 0xFFFFFFFFu);
    ctx->PSSetShader(ps_comp_, nullptr, 0);
    ctx->PSSetConstantBuffers(0, 1, &cb_comp_);
    ctx->PSSetShaderResources(0, 1, &blurred);
    ctx->Draw(3, 0);
    ID3D11ShaderResourceView* const none = nullptr;
    ctx->PSSetShaderResources(0, 1, &none);
}
