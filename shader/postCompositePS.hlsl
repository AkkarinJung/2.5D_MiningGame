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

    // Vignette: corners darker, the middle untouched (round on any window shape)
    const float d = length(fromCenter * float2(Lens.z, 1.0f)) / length(float2(Lens.z, 1.0f) * 0.5f);
    c *= 1.0f - Lens.x * smoothstep(0.45f, 1.0f, d);

    return float4(c, 1.0f);
}
