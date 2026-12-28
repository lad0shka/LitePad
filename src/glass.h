// glass.h - Reusable Frosted Glass / Backdrop Blur component (Dual Kawase GPU blur + DWM backdrop).
#pragma once
#include <windows.h>
#include <d3d11.h>
#include <stdint.h>

enum GlassQuality {
    GLASS_LOW = 0,
    GLASS_MEDIUM = 1,
    GLASS_HIGH = 2,
};

struct GlassConfig {
    float blur_radius = 18.0f;          // 0..48 DIP
    float background_opacity = 0.68f;   // 0..1 (tint overlay opacity over blurred backdrop)
    uint32_t tint_color = 0xFF1C1C20u;  // 0xAARRGGBB straight color
    float border_opacity = 0.0f;        // locked to 0 (no border around glass surfaces)
    float saturation = 1.25f;           // 0.50..2.00 backdrop vibrance/saturation boost
    int blur_quality = GLASS_MEDIUM;    // GLASS_LOW / GLASS_MEDIUM / GLASS_HIGH

    GlassConfig clamped() const;
};

struct GlassSurface {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
    float radius = 12.0f;
    float opacity = 1.0f;               // overall transition opacity (0..1)
    float min_unblurred_opacity = 0.0f; // minimum fallback opacity when blur_radius <= 0.5
    bool preserve_alpha = false;        // true: preserve translucent DWM backbuffer alpha under tint
    bool cut = false;                   // replaces what is under it: the tint over the desktop, nothing of the window shows through
    float noise = 0.0f;                 // grain added to it, 0..1 of full white
    bool clip_sides = false;            // blur only what is under it left / right (no bleed from a neighbor panel)
    GlassConfig config;

    // Part of the window or a panel over it with nothing but the desktop behind.
    static GlassSurface sheet(float x, float y, float w, float h, float radius, uint32_t tint, float tint_opacity, float noise, float opacity = 1.0f);
    static GlassSurface navbar(float x, float y, float w, float h, const GlassConfig& base, bool dark,
                               float radius = 0.0f, bool highlight = true, float opacity = 1.0f);
    static GlassSurface floating(float x, float y, float w, float h, float radius, const GlassConfig& base,
                                 bool dark, float opacity = 1.0f);
};

// Enables/disables native Windows 11 Acrylic desktop backdrop (DWMSBT_TRANSIENTWINDOW) behind transparent
// pixels of `hwnd`. Returns true if DWM accepted the backdrop; false on unsupported OS/desktop modes.
// Its blur has one strength and it adds a color: only for a Windows that refuses WindowBackdrop (app_backdrop.h).
bool glass_set_window_backdrop(HWND hwnd, bool enable);

// Reusable D3D11 Dual Kawase blur pipeline with pooled mip-pyramid textures (zero per-frame allocations).
class GlassPipeline {
public:
    static constexpr int kMaxLevels = 6;   // level 0 (captured sub-region) + up to 5 downsample levels

    bool init(ID3D11Device* dev);
    void shutdown();
    bool ready() const { return vs_ && ps_down_ && ps_up_ && ps_comp_ && sampler_; }

    // Captures only the padded region of `backbuffer` behind `surf`, blurs it on GPU via Dual Kawase,
    // and composites the tinted + saturated + bordered rounded rect onto `back_rtv`.
    bool blur_and_composite(ID3D11DeviceContext* ctx, ID3D11Texture2D* backbuffer,
                            ID3D11RenderTargetView* back_rtv, int back_w, int back_h,
                            const RECT& active_scissor, const GlassSurface& surf, float scale,
                            bool warp);

private:
    struct CompCB {   // glass.hlsl
        float rect[4];
        float uv_rect[4];
        float uv_clamp[4];
        float params[4];
        float tint[4];
        float border[4];
        float flags[4];
    };
    void composite(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* back_rtv, int back_w, int back_h, const RECT& clip,
                   const GlassSurface& surf, const GlassConfig& cfg, CompCB& comp, ID3D11ShaderResourceView* blurred);
    bool ensure_pool(ID3D11DeviceContext* ctx, int w, int h, int frame_w, int frame_h);
    void release_pool();

    ID3D11Device* dev_ = nullptr;
    ID3D11VertexShader* vs_ = nullptr;
    ID3D11PixelShader* ps_down_ = nullptr;
    ID3D11PixelShader* ps_up_ = nullptr;
    ID3D11PixelShader* ps_comp_ = nullptr;
    ID3D11Buffer* cb_kawase_ = nullptr;
    ID3D11Buffer* cb_comp_ = nullptr;
    ID3D11SamplerState* sampler_ = nullptr;
    ID3D11BlendState* blend_opaque_ = nullptr;
    ID3D11BlendState* blend_premul_ = nullptr;
    ID3D11RasterizerState* raster_noscissor_ = nullptr;
    ID3D11RasterizerState* raster_scissor_ = nullptr;

    ID3D11Texture2D* tex_[kMaxLevels] = {};
    ID3D11RenderTargetView* rtv_[kMaxLevels] = {};
    ID3D11ShaderResourceView* srv_[kMaxLevels] = {};
    ID3D11Texture2D* tex_out_ = nullptr;
    ID3D11RenderTargetView* rtv_out_ = nullptr;
    ID3D11ShaderResourceView* srv_out_ = nullptr;
    DXGI_FORMAT blur_fmt_ = DXGI_FORMAT_B8G8R8A8_UNORM;
    int pool_w_ = 0;
    int pool_h_ = 0;
};
