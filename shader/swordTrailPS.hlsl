// Sword VFX: the swing trail ribbon (fire or steel), drawn additive over the scene.
//   TexCoord.x = u: age along the trail, 0 = newest (at the blade) .. 1 = about to vanish
//   TexCoord.y = v: across the ribbon, 0 = inner edge (near the hilt) .. 1 = blade tip
//   Material.Specular: x = time in seconds (scrolls the flames), y = 1 fire / 0 steel,
//                      z = brightness, w = flame scroll speed
//   Material.Emission: rgb = steel tint (element colour), a = how much of it is used
// Values above 1 are on purpose: the HDR target lets them bloom.

#include "common.hlsl"

float Hash(float2 p)
{
    p = frac(p * float2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return frac(p.x * p.y);
}

float Noise(float2 p)
{
    float2 i = floor(p);
    float2 f = frac(p);
    float a = Hash(i);
    float b = Hash(i + float2(1.0, 0.0));
    float c = Hash(i + float2(0.0, 1.0));
    float d = Hash(i + float2(1.0, 1.0));
    float2 s = f * f * (3.0 - 2.0 * f);
    return lerp(lerp(a, b, s.x), lerp(c, d, s.x), s.y);
}

float Fbm(float2 p)
{
    float v = 0.0;
    float a = 0.5;
    [unroll]
    for (int i = 0; i < 5; i++)
    {
        v += a * Noise(p);
        p = p * 2.03 + float2(1.7, 9.2);
        a *= 0.5;
    }
    return v;
}

// Licking flames: noise scrolls back along the trail, the ribbon burns away from its old end
float3 FireTrail(float u, float v, float t)
{
    float n = Fbm(float2(u * 5.0 - t * 5.0, v * 3.5 + t * 1.3));
    float f = n * 1.25 + v * 0.45 - u * 1.05;
    float flame = smoothstep(0.25, 0.85, f);
    float3 ramp = lerp(float3(0.6, 0.05, 0.01), float3(2.4, 0.7, 0.1), smoothstep(0.0, 0.5, flame));
    ramp = lerp(ramp, float3(3.2, 2.4, 1.2), smoothstep(0.6, 1.0, flame));
    float3 col = ramp * flame * smoothstep(0.0, 0.25, v) * (1.0 - u * 0.5) * 0.75;
    col += float3(3.0, 1.8, 0.7) * smoothstep(0.9, 1.0, v) * pow(1.0 - u, 3.0);     // hot tip line
    return col;
}

// Clean steel: a cool blue sheet, white along the edge the tip cut
float3 SteelTrail(float u, float v, float3 tint, float tintAmount)
{
    float fade = pow(1.0 - u, 1.8);
    float edge = smoothstep(0.0, 0.6, v);
    float3 body = lerp(float3(0.35, 0.5, 0.9), tint * 1.2, tintAmount);
    float3 rim = lerp(float3(1.4, 1.6, 2.0), tint * 2.0 + 0.6, tintAmount * 0.6);
    float3 col = lerp(body, rim, smoothstep(0.75, 1.0, v)) * edge * fade * 1.3;
    col += float3(2.5, 2.7, 3.0) * smoothstep(0.93, 1.0, v) * fade * (1.0 - u);
    return col;
}

void main(in PS_IN In, out float4 outDiffuse : SV_Target)
{
    float u = saturate(In.TexCoord.x);
    float v = saturate(In.TexCoord.y);
    float3 col;
    if (Material.Specular.y > 0.5)
        col = FireTrail(u, v, Material.Specular.x * Material.Specular.w);
    else
        col = SteelTrail(u, v, Material.Emission.rgb, Material.Emission.a);
    col *= Material.Specular.z * In.Diffuse.rgb * In.Diffuse.a;
    outDiffuse = float4(max(col, 0.0), 1.0);
}
