// glass.hlsl - Dual Kawase backdrop blur + frosted glass composite shaders (SM 4.0).
// Compiled by build.bat into build/glass_*.h.

Texture2D tex_src : register(t0);
SamplerState samp_linear : register(s0);

struct VSOut {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

VSOut vs_glass(uint vid : SV_VertexID) {
    VSOut o;
    float2 uv = float2((vid << 1) & 2, vid & 2);
    o.uv = uv;
    o.pos = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
    return o;
}

cbuffer KawaseCB : register(b0) {
    float4 uv_bounds;   // min_u, min_v, max_u, max_v
    float4 step_info;   // halfpixel.x, halfpixel.y, offset, unused
    float4 uv_scale;    // scale.x, scale.y, unused, unused
};

float2 clamp_uv(float2 u) {
    return clamp(u, uv_bounds.xy, uv_bounds.zw);
}

float4 ps_kawase_down(VSOut i) : SV_TARGET {
    float2 u = i.uv * uv_scale.xy;
    float2 hp = step_info.xy * step_info.z;
    float4 sum = tex_src.Sample(samp_linear, clamp_uv(u)) * 4.0;
    sum += tex_src.Sample(samp_linear, clamp_uv(u - hp));
    sum += tex_src.Sample(samp_linear, clamp_uv(u + hp));
    sum += tex_src.Sample(samp_linear, clamp_uv(u + float2(hp.x, -hp.y)));
    sum += tex_src.Sample(samp_linear, clamp_uv(u - float2(hp.x, -hp.y)));
    return sum * 0.125;
}

float4 ps_kawase_up(VSOut i) : SV_TARGET {
    float2 u = i.uv * uv_scale.xy;
    float2 hp = step_info.xy * step_info.z;
    float4 sum = tex_src.Sample(samp_linear, clamp_uv(u + float2(-hp.x * 2.0, 0.0)));
    sum += tex_src.Sample(samp_linear, clamp_uv(u + float2(-hp.x, hp.y))) * 2.0;
    sum += tex_src.Sample(samp_linear, clamp_uv(u + float2(0.0, hp.y * 2.0)));
    sum += tex_src.Sample(samp_linear, clamp_uv(u + float2(hp.x, hp.y))) * 2.0;
    sum += tex_src.Sample(samp_linear, clamp_uv(u + float2(hp.x * 2.0, 0.0)));
    sum += tex_src.Sample(samp_linear, clamp_uv(u + float2(hp.x, -hp.y))) * 2.0;
    sum += tex_src.Sample(samp_linear, clamp_uv(u + float2(0.0, -hp.y * 2.0)));
    sum += tex_src.Sample(samp_linear, clamp_uv(u + float2(-hp.x, -hp.y))) * 2.0;
    return sum / 12.0;
}

cbuffer CompCB : register(b0) {
    float4 glass_rect;     // x, y, w, h in backbuffer pixels
    float4 glass_uv;       // u0, v0, u1, v1 in blurred subrect texture
    float4 glass_uv_clamp; // min_u, min_v, max_u, max_v inside active captured region
    float4 glass_params;   // corner_radius_px, background_opacity, saturation, border_opacity
    float4 glass_tint;     // tint_r, tint_g, tint_b, effect_opacity
    float4 glass_border;   // border_r, border_g, border_b, not used
    float4 glass_flags;    // preserve_alpha, cut (nothing of the window shows through), grain, 0
};

struct CompOut {
    float4 color : SV_Target0;
    float4 blend : SV_Target1;
};

// Grain: gray, one value for each pixel of the screen, always the same.
float grain(float2 p) {
    float3 q = frac(p.xyx * 0.1031);
    q += dot(q, q.yzx + 33.33);
    return frac((q.x + q.y) * q.z);
}

CompOut ps_glass_comp(VSOut i) {
    float2 hs = glass_rect.zw * 0.5;
    float2 center = glass_rect.xy + hs;
    float2 local = i.pos.xy - center;
    float rad = min(glass_params.x, min(hs.x, hs.y));
    float2 q = abs(local) - (hs - rad);
    float d = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - rad;
    float mask;
    if (rad <= 0.001) {
        if (i.pos.x < glass_rect.x || i.pos.x >= glass_rect.x + glass_rect.z ||
            i.pos.y < glass_rect.y || i.pos.y >= glass_rect.y + glass_rect.w) {
            discard;
        }
        mask = 1.0;
    } else {
        mask = saturate(0.5 - d);
        if (mask <= 0.001) discard;
    }

    float2 t = saturate((i.pos.xy - glass_rect.xy) / max(glass_rect.zw, float2(1.0, 1.0)));
    float2 buv = clamp(lerp(glass_uv.xy, glass_uv.zw, t), glass_uv_clamp.xy, glass_uv_clamp.zw);
    float4 bg = tex_src.Sample(samp_linear, buv);
    if (glass_flags.y > 0.5) bg = 0.0;
    float bg_a = saturate(bg.a);
    float3 bg_p = clamp(bg.rgb, 0.0, bg_a);

    float lum = dot(bg_p, float3(0.2126, 0.7152, 0.0722));
    bg_p = clamp(lerp(lum.xxx, bg_p, glass_params.z), 0.0, bg_a);

    float tint_a = glass_params.y;
    float preserve = glass_flags.x;
    float comp_a = preserve > 0.5 ? saturate(tint_a + (1.0 - tint_a) * bg_a) : 1.0;
    float3 col;
    if (preserve > 0.5) {
        float3 premul = glass_tint.rgb * tint_a + bg_p * (1.0 - tint_a);
        col = comp_a > 0.001 ? saturate(premul / comp_a) : glass_tint.rgb;
    } else {
        float3 bg_straight = bg_a > 0.001 ? saturate(bg_p / bg_a) : glass_tint.rgb;
        col = lerp(bg_straight, glass_tint.rgb, tint_a);
    }

    float ny = t.y;

    float edge = saturate(1.0 - abs(d + 0.5));
    float edge_mix = edge * glass_params.w;
    col = lerp(col, glass_border.rgb, edge_mix);
    comp_a = max(comp_a, edge_mix);

    float ign = frac(52.9829189 * frac(dot(i.pos.xy, float2(0.06711056, 0.00583715))));
    float dither = (ign - 0.5) / 255.0;
    col = saturate(col + dither);

    float cov = mask * glass_tint.w;
    // Added to the picture, whatever is under it. What is blurred has lost its grain but kept the light of it.
    float add = glass_flags.z * (grain(floor(i.pos.xy)) - (glass_flags.y > 0.5 ? 0.0 : 0.5));
    CompOut o;
    o.color = float4(saturate(col * comp_a + add) * cov, comp_a * cov);
    o.blend = float4(0.0, 0.0, 0.0, cov);
    return o;
}
