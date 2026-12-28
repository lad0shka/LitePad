// text.cpp - DirectWrite glyph rasterization into the renderer's R8 atlas.
#include "text.h"

#include <cmath>
#include <cwchar>
#include <vector>

#include "render.h"

namespace {

const uint32_t kEllipsis = 0x2026;
const uint32_t kReplacement = 0xFFFD;

template <typename T>
void release_com(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

// Decodes one code point starting at s[i] (advances i). Unpaired surrogates -> U+FFFD.
uint32_t next_cp(const wchar_t* s, int& i, int len) {
    uint32_t c = static_cast<uint16_t>(s[i++]);
    if (c >= 0xD800 && c <= 0xDBFF) {
        if (i < len) {
            const uint32_t lo = static_cast<uint16_t>(s[i]);
            if (lo >= 0xDC00 && lo <= 0xDFFF) {
                ++i;
                return 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
            }
        }
        return kReplacement;
    }
    if (c >= 0xDC00 && c <= 0xDFFF) return kReplacement;
    return c;
}

// ClearType 3x1 RGB triplet -> grayscale with a mild contrast boost.
uint8_t to_gray(const uint8_t* rgb) {
    const uint32_t v = (static_cast<uint32_t>(rgb[0]) + rgb[1] + rgb[2]) / 3;
    return static_cast<uint8_t>(std::pow(v / 255.0, 0.8) * 255.0 + 0.5);
}

}  // namespace

// ---------------------------------------------------------------- Font

float Font::measure(const wchar_t* s, int len) {
    if (!s || !face_) return 0.0f;
    if (len < 0) len = static_cast<int>(wcslen(s));
    float w = 0.0f;
    for (int i = 0; i < len;) w += get_glyph(next_cp(s, i, len))->advance;
    return w;
}

float Font::draw(float x, float y_baseline, const wchar_t* s, int len, uint32_t color, float max_width) {
    if (!s || !face_) return 0.0f;
    if (len < 0) len = static_cast<int>(wcslen(s));

    int end = len;
    bool truncated = false;
    if (max_width > 0.0f && measure(s, len) > max_width) {
        // Longest prefix that fits together with the ellipsis.
        const float ell = get_glyph(kEllipsis)->advance;
        float w = 0.0f;
        int cut = 0;
        for (int i = 0; i < len;) {
            const float a = get_glyph(next_cp(s, i, len))->advance;
            if (w + a + ell > max_width) break;
            w += a;
            cut = i;
        }
        end = cut;
        truncated = true;
    }

    Renderer* r = sys_->renderer();
    const float baseline = std::floor(y_baseline + 0.5f);
    float pen = x;
    for (int i = 0; i < end;) {
        Glyph* g = get_glyph(next_cp(s, i, end));
        if (r && g->bw > 0 && g->bh > 0) {
            r->draw_glyph(std::floor(pen + 0.5f) + static_cast<float>(g->bx), baseline + static_cast<float>(g->by),
                          static_cast<float>(g->bw), static_cast<float>(g->bh), g->u0, g->v0, g->u1, g->v1, color);
        }
        pen += g->advance;
    }
    if (truncated) {
        Glyph* g = get_glyph(kEllipsis);
        if (r && g->bw > 0 && g->bh > 0) {
            r->draw_glyph(std::floor(pen + 0.5f) + static_cast<float>(g->bx), baseline + static_cast<float>(g->by),
                          static_cast<float>(g->bw), static_cast<float>(g->bh), g->u0, g->v0, g->u1, g->v1, color);
        }
        pen += g->advance;
    }
    return pen - x;
}

void Font::draw_mirrored(float x, float y, float w, float h, uint32_t cp, uint32_t color) {
    Glyph* g = face_ ? get_glyph(cp) : nullptr;
    Renderer* r = sys_ ? sys_->renderer() : nullptr;
    if (!g || !r || g->bw <= 0 || g->bh <= 0) return;
    const float gw = static_cast<float>(g->bw), gh = static_cast<float>(g->bh);
    r->draw_glyph(std::floor(x + (w - gw) * 0.5f + 0.5f), std::floor(y + (h - gh) * 0.5f + 0.5f), gw, gh, g->u1, g->v0, g->u0, g->v1, color);
}

bool Font::has_glyph(uint32_t cp) const {
    UINT16 gi = 0;
    const UINT32 code = cp;
    return face_ && SUCCEEDED(face_->GetGlyphIndices(&code, 1, &gi)) && gi != 0;
}

Font::Glyph* Font::get_glyph(uint32_t cp) {
    // Value-initialized on first insert (zeroed, rasterized = false).
    Glyph& g = glyphs_[cp];
    if (g.rasterized) return &g;

    UINT16 gi = 0;
    const UINT32 code = cp;
    face_->GetGlyphIndices(&code, 1, &gi);
    IDWriteFontFace* face = face_;
    float units = design_units_per_em_;
    if (gi == 0) {   // arrows and signs that a chosen UI font may lack
        if (IDWriteFontFace* other = sys_->fallback_face(code, &gi)) {
            DWRITE_FONT_METRICS fm = {};
            other->GetMetrics(&fm);
            face = other;
            units = static_cast<float>(fm.designUnitsPerEm);
        }
    }

    DWRITE_GLYPH_METRICS gm = {};
    face->GetDesignGlyphMetrics(&gi, 1, &gm, FALSE);
    const float k = px_ / units;
    g.advance = static_cast<float>(gm.advanceWidth) * k;
    g.bx = g.by = g.bw = g.bh = 0;
    g.u0 = g.v0 = g.u1 = g.v1 = 0.0f;

    const float zero_adv = 0.0f;
    const DWRITE_GLYPH_OFFSET zero_off = {0.0f, 0.0f};
    DWRITE_GLYPH_RUN run = {};
    run.fontFace = face;
    run.fontEmSize = px_;
    run.glyphCount = 1;
    run.glyphIndices = &gi;
    run.glyphAdvances = &zero_adv;
    run.glyphOffsets = &zero_off;
    run.isSideways = FALSE;
    run.bidiLevel = 0;

    IDWriteGlyphRunAnalysis* analysis = nullptr;
    const HRESULT hr = sys_->factory()->CreateGlyphRunAnalysis(
        &run, 1.0f, nullptr, DWRITE_RENDERING_MODE_CLEARTYPE_NATURAL_SYMMETRIC, DWRITE_MEASURING_MODE_NATURAL, 0.0f,
        0.0f, &analysis);
    if (SUCCEEDED(hr) && analysis) {
        RECT rc = {};
        if (SUCCEEDED(analysis->GetAlphaTextureBounds(DWRITE_TEXTURE_CLEARTYPE_3x1, &rc))) {
            const int bw = rc.right - rc.left;
            const int bh = rc.bottom - rc.top;
            if (bw > 0 && bh > 0) {
                const size_t n = static_cast<size_t>(bw) * static_cast<size_t>(bh) * 3;
                std::vector<uint8_t> rgb(n);
                if (SUCCEEDED(analysis->CreateAlphaTexture(DWRITE_TEXTURE_CLEARTYPE_3x1, &rc, rgb.data(),
                                                            static_cast<UINT32>(n)))) {
                    const size_t pixels = static_cast<size_t>(bw) * static_cast<size_t>(bh);
                    std::vector<uint8_t> gray(pixels);
                    for (size_t p = 0; p < pixels; ++p) gray[p] = to_gray(&rgb[p * 3]);

                    int ax = 0, ay = 0;
                    if (sys_->alloc(bw, bh, &ax, &ay)) {
                        // alloc may have reset the atlas (clear_atlas already flushed); appending to a fresh
                        // disjoint region needs no batch flush.
                        sys_->renderer()->upload_atlas_append(ax, ay, bw, bh, gray.data(), bw);
                        const float inv = 1.0f / static_cast<float>(Renderer::ATLAS_SIZE);
                        g.bx = static_cast<int>(rc.left);
                        g.by = static_cast<int>(rc.top);
                        g.bw = bw;
                        g.bh = bh;
                        g.u0 = static_cast<float>(ax) * inv;
                        g.v0 = static_cast<float>(ay) * inv;
                        g.u1 = static_cast<float>(ax + bw) * inv;
                        g.v1 = static_cast<float>(ay + bh) * inv;
                    }
                }
            }
        }
        analysis->Release();
    }
    g.rasterized = true;  // set last: an atlas reset inside alloc() marks it false
    return &g;
}

// ---------------------------------------------------------------- TextSystem

bool TextSystem::init(Renderer* r) {
    renderer_ = r;
    if (factory_) return true;
    const HRESULT hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                           reinterpret_cast<IUnknown**>(&factory_));
    if (FAILED(hr)) factory_ = nullptr;
    return SUCCEEDED(hr);
}

void TextSystem::shutdown() {
    destroy_all_fonts();
    for (int i = 0; i < 2; ++i) {
        release_com(fallback_[i]);
        fallback_tried_[i] = false;
    }
    release_com(factory_);
}

Font* TextSystem::create_font(const wchar_t* family, float px, int weight, bool italic) {
    if (!factory_ || !(px > 0.0f)) return nullptr;

    IDWriteFontCollection* coll = nullptr;
    if (FAILED(factory_->GetSystemFontCollection(&coll, FALSE)) || !coll) return nullptr;

    UINT32 idx = 0;
    BOOL exists = FALSE;
    coll->FindFamilyName(family, &idx, &exists);
    if (!exists) coll->FindFamilyName(L"Segoe UI", &idx, &exists);

    Font* result = nullptr;
    IDWriteFontFamily* fam = nullptr;
    IDWriteFont* dfont = nullptr;
    IDWriteFontFace* face = nullptr;
    if (exists && SUCCEEDED(coll->GetFontFamily(idx, &fam)) && fam &&
        SUCCEEDED(fam->GetFirstMatchingFont(static_cast<DWRITE_FONT_WEIGHT>(weight), DWRITE_FONT_STRETCH_NORMAL,
                                            italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL, &dfont)) &&
        dfont && SUCCEEDED(dfont->CreateFontFace(&face)) && face) {
        DWRITE_FONT_METRICS m = {};
        face->GetMetrics(&m);

        Font* f = new Font();
        f->sys_ = this;
        f->face_ = face;  // owned by the font now
        face = nullptr;
        f->px_ = px;
        f->design_units_per_em_ = static_cast<float>(m.designUnitsPerEm);
        const float k = px / f->design_units_per_em_;
        f->ascent_ = static_cast<float>(m.ascent) * k;
        f->descent_ = static_cast<float>(m.descent) * k;
        f->line_gap_ = static_cast<float>(m.lineGap) * k;
        fonts_.push_back(f);
        result = f;
    }

    release_com(face);
    release_com(dfont);
    release_com(fam);
    release_com(coll);
    return result;
}

IDWriteFontFace* TextSystem::fallback_face(uint32_t cp, UINT16* glyph) {
    static const wchar_t* const kFamilies[2] = {L"Segoe UI", L"Segoe UI Symbol"};
    if (cp < 0x80 || !factory_) return nullptr;
    for (int i = 0; i < 2; ++i) {
        if (!fallback_tried_[i]) {
            fallback_tried_[i] = true;
            IDWriteFontCollection* coll = nullptr;
            IDWriteFontFamily* fam = nullptr;
            IDWriteFont* font = nullptr;
            UINT32 idx = 0;
            BOOL exists = FALSE;
            if (SUCCEEDED(factory_->GetSystemFontCollection(&coll, FALSE)) &&
                SUCCEEDED(coll->FindFamilyName(kFamilies[i], &idx, &exists)) && exists &&
                SUCCEEDED(coll->GetFontFamily(idx, &fam)) &&
                SUCCEEDED(fam->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                                    DWRITE_FONT_STYLE_NORMAL, &font))) {
                font->CreateFontFace(&fallback_[i]);
            }
            release_com(font);
            release_com(fam);
            release_com(coll);
        }
        const UINT32 code = cp;
        if (fallback_[i] && SUCCEEDED(fallback_[i]->GetGlyphIndices(&code, 1, glyph)) && *glyph != 0) return fallback_[i];
    }
    *glyph = 0;
    return nullptr;
}

void TextSystem::destroy_all_fonts() {
    for (Font* f : fonts_) {
        release_com(f->face_);
        delete f;
    }
    fonts_.clear();
    if (renderer_) renderer_->clear_atlas();
    shelf_x_ = 1;
    shelf_y_ = 1;
    shelf_h_ = 0;
}

void TextSystem::reset_atlas() {
    if (renderer_) renderer_->clear_atlas();
    on_atlas_reset();
    shelf_x_ = 1;
    shelf_y_ = 1;
    shelf_h_ = 0;
}

bool TextSystem::alloc(int w, int h, int* x, int* y) {
    const int atlas = Renderer::ATLAS_SIZE;
    if (w <= 0 || h <= 0 || w > atlas - 2 || h > atlas - 2) return false;

    for (int attempt = 0; attempt < 2; ++attempt) {
        if (shelf_x_ + w > atlas) {  // start a new shelf below the current one (1px gap)
            shelf_y_ += shelf_h_ + 1;
            shelf_x_ = 1;
            shelf_h_ = 0;
        }
        if (shelf_y_ + h <= atlas) {
            *x = shelf_x_;
            *y = shelf_y_;
            shelf_x_ += w + 1;  // 1px padding to the right
            if (h > shelf_h_) shelf_h_ = h;
            return true;
        }
        // Atlas full: clear it, invalidate every cached glyph, and retry from the top-left.
        if (renderer_) renderer_->clear_atlas();
        on_atlas_reset();
        shelf_x_ = 1;
        shelf_y_ = 1;
        shelf_h_ = 0;
    }
    return false;
}

void TextSystem::on_atlas_reset() {
    for (Font* f : fonts_) {
        for (auto& kv : f->glyphs_) kv.second.rasterized = false;
    }
}
