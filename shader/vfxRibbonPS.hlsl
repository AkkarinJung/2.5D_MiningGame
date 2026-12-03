// VFX ribbons: sword trails, bolt and wave trails, sword crescents. Drawn additive.
//   TexCoord.x = u: age along the ribbon, 0 = newest .. 1 = about to vanish
//   TexCoord.y = v: across it, 0 = inner / outer edge .. 1 = the hot line (blade tip, or the
//                centre line of a camera-facing bolt trail)
//   Material.Specular: x = time in seconds, y = look (0 steel, 1 fire, 2 frost, 3 shock,
//                      4 venom, 5 earth), z = brightness, w = scroll speed
//   Material.Emission: rgb = the look's colour (F1 > VFX > Trails)
// Every look builds its colours from that one colour: dark = c*c, body = c, hot = white-ish.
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

// dark -> body -> white-hot, k = 0..1
float3 Ramp(float3 c, float k)
{
    float3 r = lerp(c * c * 0.6, c * 2.3, smoothstep(0.0, 0.5, k));
    r = lerp(r, 1.2 + c * 2.0, smoothstep(0.6, 1.0, k));
    return r;
}

// The hot line along v = 1 (blade tip / bolt core)
float3 HotLine(float3 c, float u, float v, float power)
{
    return (0.9 + c * 2.1) * smoothstep(0.9, 1.0, v) * pow(1.0 - u, power);
}

// Fire: licking flames scroll back along the trail and burn it away from its old end
float3 Fire(float3 c, float u, float v, float t)
{
    float n = Fbm(float2(u * 5.0 - t * 5.0, v * 3.5 + t * 1.3));
    float flame = smoothstep(0.25, 0.85, n * 1.25 + v * 0.45 - u * 1.05);
    float3 col = Ramp(c, flame) * flame * smoothstep(0.0, 0.25, v) * (1.0 - u * 0.5) * 0.75;
    return col + HotLine(c, u, v, 3.0);
}

// Steel: a clean sheet, brighter toward the edge the tip cut
float3 Steel(float3 c, float u, float v)
{
    float fade = pow(1.0 - u, 1.8);
    float edge = smoothstep(0.0, 0.6, v);
    float3 rim = c * 1.2 + 0.9;
    float3 col = lerp(c, rim, smoothstep(0.75, 1.0, v)) * edge * fade * 1.3;
    return col + (c * 0.6 + 2.3) * smoothstep(0.93, 1.0, v) * fade * (1.0 - u);
}

// Frost: crisp ice facets and twinkling glitter, fading slowly
float3 Frost(float3 c, float u, float v, float t)
{
    float fade = pow(1.0 - u, 1.3);
    float edge = smoothstep(0.0, 0.5, v);
    float cell = Noise(float2(u * 9.0 - t * 0.5, v * 5.0));
    float facet = smoothstep(0.55, 0.6, cell) + 0.5 * smoothstep(0.3, 0.33, cell);
    float3 col = c * 1.2 * edge * fade * (0.35 + 0.7 * facet);
    float glitter = step(0.93, Hash(floor(float2(u * 40.0, v * 12.0)) + floor(t * 8.0)));
    col += (c * 0.5 + 1.5) * glitter * fade * edge;
    return col + HotLine(c, u, v, 2.0) * 0.8;
}

// Shock: thin crackling arcs that jump every frame or two
float3 Shock(float3 c, float u, float v, float t)
{
    float fade = pow(1.0 - u, 2.2);
    float flick = 0.6 + 0.4 * Hash(float2(floor(t * 30.0), 1.7));
    float n1 = Fbm(float2(u * 6.0 - t * 14.0, v * 2.0 + floor(t * 20.0) * 0.37));
    float n2 = Fbm(float2(u * 9.0 + t * 11.0, v * 3.0 + 4.1));
    float arc1 = 1.0 - saturate(abs(n1 - 0.5 + (v - 0.6) * 0.35) * 22.0);
    float arc2 = 1.0 - saturate(abs(n2 - 0.5 + (v - 0.4) * 0.35) * 30.0);
    float3 col = (c * 1.5 + 1.4) * (arc1 + arc2 * 0.6) * fade * flick;
    col += c * 0.3 * smoothstep(0.0, 0.8, v) * fade;           // a faint sheet behind the arcs
    return col + HotLine(c, u, v, 3.0) * flick;
}

// Venom: slow toxic goo with bubbles popping on it
float3 Venom(float3 c, float u, float v, float t)
{
    float n = Fbm(float2(u * 4.0 - t * 1.2, v * 3.0 - t * 0.6));
    float goo = smoothstep(0.35, 0.75, n + v * 0.3 - u * 0.8);
    float b = Noise(float2(u * 14.0, v * 8.0 - t * 2.0));
    float ring = smoothstep(0.7, 0.75, b) - smoothstep(0.78, 0.83, b);
    float3 col = lerp(c * c * 0.5, c * 1.8, goo) * goo * smoothstep(0.0, 0.4, v) * (1.0 - u * 0.6);
    col += c * 1.5 * ring * goo;
    return col + HotLine(c, u, v, 2.5) * 0.7;
}

// Earth: gritty sand and specks of rock, less glow than the others
float3 Earth(float3 c, float u, float v, float t)
{
    float fade = pow(1.0 - u, 1.5);
    float n = Fbm(float2(u * 7.0 - t * 0.3, v * 4.0));
    float sand = smoothstep(0.3, 0.8, n + v * 0.4 - u * 0.6);
    float grit = step(0.85, Hash(floor(float2(u * 50.0, v * 20.0))));
    float3 col = c * 1.1 * sand * smoothstep(0.0, 0.5, v) * fade;
    col += c * 1.6 * grit * fade * sand;
    return col + HotLine(c, u, v, 2.0) * 0.5;
}

float3 Look(int look, float3 c, float u, float v, float t)
{
    float3 col = Steel(c, u, v);
    if (look == 1)
        col = Fire(c, u, v, t);
    else if (look == 2)
        col = Frost(c, u, v, t);
    else if (look == 3)
        col = Shock(c, u, v, t);
    else if (look == 4)
        col = Venom(c, u, v, t);
    else if (look == 5)
        col = Earth(c, u, v, t);
    return col;
}

void main(in PS_IN In, out float4 outDiffuse : SV_Target)
{
    float u = saturate(In.TexCoord.x);
    float v = saturate(In.TexCoord.y);
    float t = Material.Specular.x * Material.Specular.w;
    float3 col = Look((int)(Material.Specular.y + 0.5), Material.Emission.rgb, u, v, t);
    col *= Material.Specular.z * In.Diffuse.rgb * In.Diffuse.a;
    outDiffuse = float4(max(col, 0.0), 1.0);
}
