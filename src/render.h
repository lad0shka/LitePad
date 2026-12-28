// render.h - minimal D3D11 batch renderer presenting through DirectComposition
// (premultiplied-alpha swapchain so the DWM Mica backdrop shows through transparent pixels).
//
// Fast startup: the app first initializes on a WARP device (~15 ms) and renders the first frame with it,
// while create_hw_device_async() creates the hardware device on a background thread (~150 ms on NVIDIA,
// driver load). When it arrives, adopt_device() moves every GPU resource to the hardware device.
#pragma once
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <dcomp.h>
#include "app_backdrop.h"
#include <stdint.h>
#include <vector>
#include "glass.h"

// Colors are 0xAARRGGBB with STRAIGHT alpha. The renderer converts to premultiplied when emitting vertices.

struct Vertex {
    float x, y;          // pixel position (top-left origin)
    float u, v;          // texture uv (glyph / thumbnail quads)
    float r, g, b, a;    // premultiplied color
    float lx, ly;        // position relative to rect center (pixels)  [rect quads]
    float hw, hh;        // rect half size (pixels)                    [rect quads]
    float radius;        // >= 0: SDF rounded rect with this corner radius
                         // -1   : glyph quad, pixel = color * glyph_atlas.r            (t0)
                         // -2   : thumbnail quad, pixel = thumb_atlas.bgra * color.a   (t1, premultiplied texels)
};

class Renderer {
public:
    static const int ATLAS_SIZE = 1024;   // glyph atlas: R8_UNORM, ATLAS_SIZE x ATLAS_SIZE  (t0)

    // Thumbnail atlas (t1): B8G8R8A8_UNORM, premultiplied, THUMB_GRID x THUMB_GRID slots of THUMB_SLOT px.
    // Slot s occupies pixels x = (s % THUMB_GRID) * THUMB_SLOT, y = (s / THUMB_GRID) * THUMB_SLOT.
    // Created lazily on the first upload_thumb() (keeps memory low when thumbnails are never shown).
    static const int THUMB_SLOT = 192;
    static const int THUMB_GRID = 10;
    static const int THUMB_SLOTS = THUMB_GRID * THUMB_GRID;
    // Below the slots: one big image (column view preview), up to PREVIEW_MAX x PREVIEW_MAX at (0, PREVIEW_Y).
    static const int PREVIEW_Y = THUMB_SLOT * THUMB_GRID;
    static const int PREVIEW_MAX = 1024;

    // use_warp = true  -> D3D_DRIVER_TYPE_WARP device (fast to create; used for the first frames).
    // use_warp = false -> D3D_DRIVER_TYPE_HARDWARE, falling back to WARP if that fails.
    // Both with D3D11_CREATE_DEVICE_BGRA_SUPPORT. Then: swapchain via IDXGIFactory2::CreateSwapChainForComposition
    // (B8G8R8A8_UNORM, 2 buffers, FLIP_SEQUENTIAL, ALPHA_MODE_PREMULTIPLIED, SCALING_STRETCH), DirectComposition
    // device/target(hwnd, topmost=FALSE)/visual with the swapchain as content, Commit(); shaders, input layout,
    // dynamic VB (65536 vertices), constant buffer, blend (ONE, INV_SRC_ALPHA), rasterizer (scissor on),
    // linear-clamp sampler, zero-filled glyph atlas.
    bool init(HWND hwnd, int width, int height, bool use_warp);
    void shutdown();
    void resize(int width, int height);          // ResizeBuffers; ignores sizes < 1 (keeps old buffers)
    bool is_warp() const { return warp_; }
    // Gives back the memory the video driver keeps for reuse (tens to hundreds of MB after a video or a big picture).
    // For idle moments: the next frame takes its buffers again.
    void trim();

    // Starts a background thread (CreateThread) that calls D3D11CreateDevice(HARDWARE, BGRA_SUPPORT).
    // On success it posts PostMessageW(notify, msg, (WPARAM)device, (LPARAM)context) - the receiver owns both
    // references. On failure (or PostMessageW failure) it releases what it created; on failure it posts
    // (msg, 0, 0) so the receiver knows the hardware device is not coming.
    // Starts making the WARP device on a thread; the next init(use_warp) waits for it and takes it. Lets the window be
    // created meanwhile.
    static void prepare_warp_device();
    static void create_hw_device_async(HWND notify, UINT msg);

    // Moves the renderer onto `device`/`ctx` (takes ownership of one reference each, also on failure).
    // Rebuilds every device-dependent object (swapchain at the current size, RTV, DComp device/target/visual,
    // shaders, layout, buffers, states, glyph atlas). The DComp target is re-created for the same hwnd and
    // committed, so the window keeps showing content. Thumbnail atlas is NOT recreated (lazy again).
    // After success: is_warp() == false, glyph atlas and thumbnail atlas contents are gone - the caller must
    // reset the text atlas (TextSystem::reset_atlas) and drop its thumbnail slots, then redraw.
    // On failure: the old device keeps working, returns false.
    bool adopt_device(ID3D11Device* device, ID3D11DeviceContext* ctx);

    // begin_frame: returns false (and draws nothing) if the last resize had width or height < 1.
    // Clears the backbuffer to `clear` (premultiplied), sets the full-window scissor.
    bool begin_frame(uint32_t clear);
    // The desktop shows, blurred by `blur_px`, where the picture of the window is clear. False: Windows gives no such backdrop.
    // The first call with `on` moves the window from DirectComposition to WindowBackdrop, for good.
    bool set_backdrop(bool on, float blur_px);
    bool backdrop_shown() const;                 // the first picture is on screen; needs messages to be pumped
    void end_frame();                            // flush batch, Present(1, 0)

    void fill_rect(float x, float y, float w, float h, uint32_t color);                 // radius 0
    void fill_round_rect(float x, float y, float w, float h, float radius, uint32_t color);
    void stroke_round_rect(float x, float y, float w, float h, float radius, float thickness, uint32_t color);
    // Frosted glass: the picture under it blurred (Dual Kawase on the GPU) and tinted; or only the tint in place of
    // the picture (surf.cut). Coordinates are DIP; `scale` converts DIP -> pixels.
    bool draw_glass(const GlassSurface& surf, float scale);
    // Textured glyph quad, uv in [0,1] atlas space. Pixel color = color * atlas.r
    void draw_glyph(float x, float y, float w, float h, float u0, float v0, float u1, float v1, uint32_t color);

    // Thumbnails. upload_thumb copies a w x h (<= THUMB_SLOT each) premultiplied BGRA image (top-down rows,
    // `pitch` bytes per row) into slot `slot` (0..THUMB_SLOTS-1); flushes the batch first; creates the thumbnail
    // texture on first use. draw_thumb draws the w x h top-left region of the slot into the rect (x, y, dw, dh)
    // with the given opacity (0..1). Both are no-ops for invalid arguments.
    void upload_thumb(int slot, int w, int h, const uint8_t* bgra, int pitch);
    void draw_thumb(int slot, int w, int h, float x, float y, float dw, float dh, float opacity);
    // Same with atlas pixel coordinates (ax, ay) instead of a slot (used for sub-slot icon cells).
    void upload_thumb_rect(int ax, int ay, int w, int h, const uint8_t* bgra, int pitch);
    void draw_thumb_rect(int ax, int ay, int w, int h, float x, float y, float dw, float dh, float opacity);

    // Icon atlas (t2): B8G8R8A8 premultiplied texture. set_icon_atlas replaces it as a whole, update_icon_rect writes
    // one w x h part (bgra points at its first pixel); both outside of a frame. Lost on adopt_device: call
    // set_icon_atlas again. draw_icon_rect draws the atlas
    // pixel rect (ax, ay, w, h) into (x, y, dw, dh).
    bool set_icon_atlas(int w, int h, const uint8_t* bgra);
    void update_icon_rect(int x, int y, int w, int h, const uint8_t* bgra, int pitch);
    void draw_icon_rect(int ax, int ay, int w, int h, float x, float y, float dw, float dh, float opacity);
    // Same cell used as an alpha mask: pixel = color * atlas.a (symbolic icons in the theme's text color).
    void draw_icon_tinted(int ax, int ay, int w, int h, float x, float y, float dw, float dh, uint32_t color);
    bool has_icon_atlas() const { return icon_srv_ != nullptr; }

    // Preview image (t3): one premultiplied BGRA texture with a full mip chain (smooth when shown smaller),
    // replaced as a whole. Lost on adopt_device: set it again. draw_image draws the image pixel rect
    // (sx, sy, sw, sh) into (x, y, dw, dh).
    struct GpuTex {
        ID3D11Texture2D* tex = nullptr;
        ID3D11ShaderResourceView* srv = nullptr;
        int w = 0, h = 0;
    };
    bool create_texture(int w, int h, const uint8_t* bgra, bool mips, GpuTex& out);
    static void release_texture(GpuTex& t);
    void draw_texture(const GpuTex& t, float sx, float sy, float sw, float sh, float x, float y, float dw, float dh,
                      float opacity);
    // The whole texture with its corners (top-left, top-right, bottom-left, bottom-right) at the pixels xy: turned.
    void draw_texture_quad(const GpuTex& t, const float xy[8], float opacity);

    bool set_image(int w, int h, const uint8_t* bgra);
    void clear_image();
    bool has_image() const { return image_srv_ != nullptr; }
    // Video frame target in the same slot (t3): a w x h BGRA render-target texture without mips (recreated when
    // the size changes, replaces the image). *fresh = true when it was (re)created (contents undefined).
    ID3D11Texture2D* video_target(int w, int h, bool* fresh);
    ID3D11Device* device() const { return device_; }
    // Re-applies the whole pipeline state of begin_frame (after something else used the context, e.g. a video
    // frame transfer that unbinds t3). Flushes the batch first; the scissor becomes the full window.
    void restore_state();
    void draw_image(float sx, float sy, float sw, float sh, float x, float y, float dw, float dh, float opacity);

    // Scissor clipping. set_clip flushes the batch then sets the scissor rect (rounded to ints).
    void set_clip(float x, float y, float w, float h);
    void clear_clip();                           // flush + full-window scissor

    // Glyph atlas upload into a region the pending batch does not use.
    void upload_atlas_append(int x, int y, int w, int h, const uint8_t* pixels, int pitch);   // no flush (disjoint region)
    void clear_atlas();                                                                  // zero whole texture

    int width() const { return width_; }
    int height() const { return height_; }
    void set_capture_next(int* out_w, int* out_h, std::vector<uint8_t>* out_bgra) {
        cap_w_ = out_w;
        cap_h_ = out_h;
        cap_bgra_ = out_bgra;
    }
    bool cap_alpha_ = false;               // the picture keeps what is see-through

private:
    void flush();
    void push_quad(const Vertex& tl, const Vertex& br);
    void push_picture(int tex_w, int tex_h, float sx, float sy, float sw, float sh, float x, float y, float dw, float dh, float opacity);
    void release_device_objects();
    // Implementation is free to add private helpers (e.g. create_device_objects / release_device_objects).

    HWND hwnd_ = nullptr;
    int width_ = 0, height_ = 0;
    bool warp_ = false;
    ID3D11Device* device_ = nullptr;
    ID3D11DeviceContext* ctx_ = nullptr;
    IDXGISwapChain1* swap_ = nullptr;
    IDXGISwapChain1* old_swap_ = nullptr;
    ID3D11Texture2D* backbuffer_ = nullptr;
    ID3D11RenderTargetView* rtv_ = nullptr;
    int* cap_w_ = nullptr;
    int* cap_h_ = nullptr;
    std::vector<uint8_t>* cap_bgra_ = nullptr;
    RECT clip_rect_ = {};
    bool has_clip_ = false;
    GlassPipeline glass_;
    IDCompositionDevice* dcomp_ = nullptr;
    IDCompositionTarget* dtarget_ = nullptr;
    IDCompositionVisual* dvisual_ = nullptr;
    bool dcomp_bind_pending_ = false;
    WindowBackdrop* back_ = nullptr;     // in place of the three above
    bool back_refused_ = false;
    ID3D11VertexShader* vs_ = nullptr;
    ID3D11PixelShader* ps_ = nullptr;
    ID3D11InputLayout* layout_ = nullptr;
    ID3D11Buffer* vb_ = nullptr;
    ID3D11Buffer* cb_ = nullptr;
    ID3D11BlendState* blend_ = nullptr;
    ID3D11RasterizerState* raster_ = nullptr;
    ID3D11SamplerState* sampler_ = nullptr;
    ID3D11Texture2D* atlas_ = nullptr;
    ID3D11ShaderResourceView* atlas_srv_ = nullptr;
    ID3D11Texture2D* thumb_tex_ = nullptr;
    ID3D11ShaderResourceView* thumb_srv_ = nullptr;
    ID3D11Texture2D* icon_tex_ = nullptr;
    ID3D11ShaderResourceView* icon_srv_ = nullptr;
    int icon_w_ = 1, icon_h_ = 1;
    ID3D11Texture2D* image_tex_ = nullptr;
    ID3D11ShaderResourceView* image_srv_ = nullptr;
    int image_w_ = 1, image_h_ = 1;
    bool image_video_ = false;     // image_tex_ is a video_target (no mips)
    std::vector<Vertex> verts_;
};
