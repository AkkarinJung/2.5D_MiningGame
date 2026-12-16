// postCompositePS: the final pass to the screen. Scene + bloom, exposure, tone mapping,
// saturation / contrast, a chromatic split pulse (hurt, explosions) and a soft vignette.
#include "post.hlsl"

// Soft: leaves everything below 0.8 exactly as it was (the game was tuned without HDR) and
// rolls brighter values smoothly toward 1 instead of clipping them to flat white.
float3 SoftClip(float3 c)
{
    const float k = 0.8f;
    const float m = max(c.r, max(c.g, c.b));
    float3 result = c;
    if (m > k)
    {
        const float mapped = k + (1.0f - k) * (1.0f - exp(-(m - k) / (1.0f - k)));
        result = c * (mapped / m);
    }
    return result;
}

// ACES filmic curve (Narkowicz fit), applied in linear space: more contrast, warmer highlights
float3 Aces(float3 x)
{
    return saturate((x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f));
}

// Toon outline from the depth buffer: a dark line on the near side of every place where the depth
// jumps (the edges of walls, ore blocks, decor, sprites and models against what is behind them).
// 1/z is linear across any flat surface on screen, and so is the stored depth, so its Laplacian
// (the four neighbours minus four times the centre) is zero on floors and walls however steep,
// and large only at a jump. Positive = this pixel is nearer than its surroundings: the line goes
// on the near object. Scaled to a relative jump (x the distance), faded out far away.
float OutlineAt(float2 uv)
{
    float result = 0.0f;
    if (Outline.x > 0.0f)
    {
        const int2 p = int2(uv / Texel.xy);
        const int w = (int)Outline.z;
        const float d0 = g_Depth.Load(int3(p, 0));
        const float sum = g_Depth.Load(int3(p + int2(w, 0), 0)) + g_Depth.Load(int3(p - int2(w, 0), 0)) +
                          g_Depth.Load(int3(p + int2(0, w), 0)) + g_Depth.Load(int3(p - int2(0, w), 0));
        const float n = DepthRange.x, f = DepthRange.y;
        const float denom = max(f - d0 * (f - n), 1e-5f);
        const float z = n * f / denom;                  // distance along the view
        const float jump = max(sum - 4.0f * d0, 0.0f) * (f - n) / denom;
        const float fade = 1.0f - smoothstep(DepthRange.z, DepthRange.w, z);
        result = smoothstep(Outline.y, Outline.y * 2.0f, jump) * fade * Outline.x;
    }
    return result;
}

float3 SceneAt(float2 uv)
{
    return g_Source.Sample(g_Linear, uv).rgb + g_Bloom.Sample(g_Linear, uv).rgb * Bloom.z;
}

float4 main(POST_PS_IN In) : SV_Target
{
    const float2 uv = In.TexCoord;
    const float2 fromCenter = uv - 0.5f;

    // Chromatic split: red and blue pulled apart toward the edges (only while pulsing)
    float3 c = SceneAt(uv);
    if (Lens.y > 0.01f)
    {
        const float2 shift = fromCenter * 2.0f * Lens.y * Texel.zw;
        c.r = SceneAt(uv + shift).r;
        c.b = SceneAt(uv - shift).b;
    }

    c = max(c, 0.0f) * Grade.x;
    if (Grade.y > 1.5f)
        c = pow(Aces(pow(c, 2.2f)), 1.0f / 2.2f);
    else if (Grade.y > 0.5f)
        c = SoftClip(c);
    else
        c = saturate(c);

    const float lum = dot(c, float3(0.299f, 0.587f, 0.114f));
    c = lerp(lum.xxx, c, Grade.z);                      // saturation
    c = saturate((c - 0.5f) * Grade.w + 0.5f);          // contrast around mid grey

    // Toon outline: dark brown ink
    c = lerp(c, float3(0.05f, 0.035f, 0.03f), OutlineAt(uv));

    // Vignette: corners darker, the middle untouched (round on any window shape)
    const float d = length(fromCenter * float2(Lens.z, 1.0f)) / length(float2(Lens.z, 1.0f) * 0.5f);
    c *= 1.0f - Lens.x * smoothstep(0.45f, 1.0f, d);

    return float4(c, 1.0f);
}
