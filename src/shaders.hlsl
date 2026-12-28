// shaders.hlsl - batch shaders for render.cpp. Compiled by build.bat into build/shader_vs.h (g_vs) and build/shader_ps.h (g_ps).
// Input layout matches struct Vertex (stride 52 bytes).

cbuffer Globals : register(b0) { float2 viewport; float2 pad; };
Texture2D atlas : register(t0);
Texture2D thumbs : register(t1);
Texture2D icons : register(t2);
Texture2D image : register(t3);
SamplerState samp : register(s0);

struct VSIn {
    float2 pos    : POSITION;
    float2 uv     : TEXCOORD0;
    float4 color  : COLOR;
    float2 local  : TEXCOORD1;
    float2 hsize  : TEXCOORD2;
    float  radius : TEXCOORD3;
};

struct PSIn {
    float4 pos    : SV_POSITION;
    float2 uv     : TEXCOORD0;
    float4 color  : COLOR;
    float2 local  : TEXCOORD1;
    float2 hsize  : TEXCOORD2;
    float  radius : TEXCOORD3;
};

PSIn vs_main(VSIn i)
{
    PSIn o;
    o.pos = float4(i.pos.x / viewport.x * 2.0 - 1.0, 1.0 - i.pos.y / viewport.y * 2.0, 0.0, 1.0);
    o.uv = i.uv;
    o.color = i.color;
    o.local = i.local;
    o.hsize = i.hsize;
    o.radius = i.radius;
    return o;
}

float4 ps_main(PSIn i) : SV_TARGET
{
    if (i.radius < -4.5) return image.Sample(samp, i.uv) * i.color.a;    // preview image (premultiplied)
    if (i.radius < -3.5) return i.color * icons.Sample(samp, i.uv).a;   // tinted alpha mask (symbolic icon)
    if (i.radius < -2.5) return icons.Sample(samp, i.uv) * i.color.a;
    if (i.radius < -1.5) return thumbs.Sample(samp, i.uv) * i.color.a;
    if (i.radius < 0.0)
        return i.color * atlas.Sample(samp, i.uv).r;

    if (i.radius <= 0.0 && i.uv.x <= 0.0) return i.color;

    float2 q = abs(i.local) - (i.hsize - i.radius);
    float d = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - i.radius;
    if (i.uv.x > 0.0) {
        float outer = saturate(0.5 - d);
        float inner = saturate(0.5 - (d + i.uv.x));
        return i.color * max(0.0, outer - inner);
    }
    return i.color * saturate(0.5 - d);
}
