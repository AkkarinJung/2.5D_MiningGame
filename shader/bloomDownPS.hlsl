// bloomDownPS: half-size blur step of the bloom chain (dual Kawase: 5 bilinear taps). The first
// pass also keeps only the bright parts (soft threshold), so only the lamp, glowing ore,
// sparks and bolts bloom.
#include "post.hlsl"

float3 Prefilter(float3 c)
{
    c = min(c, 16.0f);                          // a single very hot pixel must not flash
    const float bright = max(c.r, max(c.g, c.b));
    const float knee = max(Bloom.y, 1e-4f);
    float soft = clamp(bright - Bloom.x + knee, 0.0f, 2.0f * knee);
    soft = soft * soft / (4.0f * knee);
    const float contribution = max(soft, bright - Bloom.x) / max(bright, 1e-4f);
    return c * contribution;
}

float4 main(POST_PS_IN In) : SV_Target
{
    const float2 t = Texel.xy;
    float3 sum = g_Source.Sample(g_Linear, In.TexCoord).rgb * 4.0f;
    sum += g_Source.Sample(g_Linear, In.TexCoord + float2(-t.x, -t.y)).rgb;
    sum += g_Source.Sample(g_Linear, In.TexCoord + float2( t.x, -t.y)).rgb;
    sum += g_Source.Sample(g_Linear, In.TexCoord + float2(-t.x,  t.y)).rgb;
    sum += g_Source.Sample(g_Linear, In.TexCoord + float2( t.x,  t.y)).rgb;
    float3 c = sum / 8.0f;
    if (Bloom.w > 0.5f)
        c = Prefilter(c);
    return float4(c, 1.0f);
}
