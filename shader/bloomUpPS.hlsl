// bloomUpPS: double-size step back up the bloom chain (dual Kawase: 8 bilinear taps in a
// tent). Drawn with additive blending, so each level adds its wider glow to the one above.
#include "post.hlsl"

float4 main(POST_PS_IN In) : SV_Target
{
    const float2 t = Texel.xy;
    const float2 uv = In.TexCoord;
    float3 sum = g_Source.Sample(g_Linear, uv + float2(-2.0f * t.x, 0.0f)).rgb;
    sum += g_Source.Sample(g_Linear, uv + float2(-t.x,  t.y)).rgb * 2.0f;
    sum += g_Source.Sample(g_Linear, uv + float2(0.0f,  2.0f * t.y)).rgb;
    sum += g_Source.Sample(g_Linear, uv + float2( t.x,  t.y)).rgb * 2.0f;
    sum += g_Source.Sample(g_Linear, uv + float2( 2.0f * t.x, 0.0f)).rgb;
    sum += g_Source.Sample(g_Linear, uv + float2( t.x, -t.y)).rgb * 2.0f;
    sum += g_Source.Sample(g_Linear, uv + float2(0.0f, -2.0f * t.y)).rgb;
    sum += g_Source.Sample(g_Linear, uv + float2(-t.x, -t.y)).rgb * 2.0f;
    return float4(sum / 12.0f, 1.0f);
}
