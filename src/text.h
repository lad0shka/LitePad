// text.h - DirectWrite glyph rasterization into the renderer's atlas.
// No shaping/kerning/fallback in this version: UTF-16 -> code points -> glyph indices of one font face.
#pragma once
#include <windows.h>
#include <dwrite.h>
#include <stdint.h>
#include <unordered_map>
#include <vector>

class Renderer;
class TextSystem;

class Font {
public:
    float size_px() const { return px_; }
    float ascent() const { return ascent_; }        // pixels, positive
    float descent() const { return descent_; }      // pixels, positive
    float line_height() const { return ascent_ + descent_ + line_gap_; }

    // Width of the string in pixels (sum of rounded? NO: float advances, unrounded). len < 0 => wcslen.
    float measure(const wchar_t* s, int len = -1);

    // Draws with the baseline at y_baseline (rounded to an integer pixel). Each glyph is placed at
    // round(pen_x) + bitmap offset. If max_width > 0 and measure(s) > max_width, draws the longest prefix
    // that fits together with U+2026 ("...") appended. Returns the drawn width.
    float draw(float x, float y_baseline, const wchar_t* s, int len, uint32_t color, float max_width = 0);
    // One glyph, centred in the box, seen in a mirror.
    void draw_mirrored(float x, float y, float w, float h, uint32_t codepoint, uint32_t color);
    // The face has a glyph for the code point (fallback fonts are picked with it).
    bool has_glyph(uint32_t codepoint) const;

private:
    friend class TextSystem;
    struct Glyph {
        float advance;          // pixels
        int bx, by, bw, bh;     // bitmap offset from (pen, baseline) and size in pixels; bw==0 => empty
        float u0, v0, u1, v1;   // atlas uv
        bool rasterized;
    };
    Glyph* get_glyph(uint32_t codepoint);   // looks up / rasterizes / caches

    TextSystem* sys_ = nullptr;
    IDWriteFontFace* face_ = nullptr;
    float px_ = 0;
    float ascent_ = 0, descent_ = 0, line_gap_ = 0;
    float design_units_per_em_ = 0;
    std::unordered_map<uint32_t, Glyph> glyphs_;   // key: code point
};

class TextSystem {
public:
    bool init(Renderer* r);                 // DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED)
    void shutdown();                        // destroys all fonts

    // family: e.g. L"Segoe UI Variable Text"; if not found in the system collection, falls back to L"Segoe UI".
    // px: em size in pixels. weight: DWRITE_FONT_WEIGHT value (400 normal, 600 semibold).
    // Returns nullptr on failure.
    Font* create_font(const wchar_t* family, float px, int weight = 400, bool italic = false);
    void destroy_all_fonts();               // deletes every font, clears renderer atlas and packer
    // Keeps fonts but forgets every rasterized glyph and empties the packer (and the renderer atlas).
    // Call after Renderer::adopt_device (atlas contents are lost there).
    void reset_atlas();

    // --- used by Font ---
    // Shelf packer over Renderer::ATLAS_SIZE. Reserve 1px padding around each glyph. If the atlas is full,
    // clears it (Renderer::clear_atlas), marks every cached glyph of every font as not rasterized, and retries.
    bool alloc(int w, int h, int* x, int* y);
    void on_atlas_reset();
    IDWriteFactory* factory() const { return factory_; }
    // A Windows font that has the character, and its glyph there; null: none has.
    IDWriteFontFace* fallback_face(uint32_t cp, UINT16* glyph);
    Renderer* renderer() const { return renderer_; }

private:
    Renderer* renderer_ = nullptr;
    IDWriteFactory* factory_ = nullptr;
    std::vector<Font*> fonts_;
    IDWriteFontFace* fallback_[2] = {};
    bool fallback_tried_[2] = {};
    int shelf_x_ = 0, shelf_y_ = 0, shelf_h_ = 0;
};
