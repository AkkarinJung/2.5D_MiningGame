// pointLitPS: texture x vertex colour, lit by ambient + up to 16 point lights with a
// smooth distance falloff (M7), a shadow-casting moon light with 3x3 PCF (M8),
// a shadow-casting lamp (light 0, cube map), plus emissive glow and linear distance fog.
// Material.Emission.rgb = glow added after lighting (crystals, hit flash).
// Material.Emission.w   = 1 for camera-facing sprites: they use an upward normal,
//                         so they pick up the lamp like the floor around them.
#include "common.hlsl"

#ifdef CHARACTER_SHADING
// characterPS (P5): the player model compiles this file with CHARACTER_SHADING defined and
// gets a rim light in the class colour (the model's edges glow, so it stands out against the
// dark dungeon) and a minimum light level (it never sinks into black outside the lamp).
#include "character.hlsl"
#endif

#define MAX_LIGHTS 16

cbuffer PointLightBuffer : register(b6)
{
    float4 LightPosRadius[MAX_LIGHTS]; // xyz = position, w = radius
    float4 LightColor[MAX_LIGHTS]; // rgb = colour x intensity
    float4 AmbientCount; // rgb = ambient, w = number of lights
    float4 FogColorStart; // rgb = fog colour, w = fog start distance
    float4 FogEndEnabled; // x = fog end distance, y = lighting on (1) / off (0), z = brightness (C9),
                          // w = world toon light bands (0 = smooth lighting)
    float4 FogOfWar; // x = on, y = 1 / map width, z = 1 / map height, w = world toon band edge softness
    float4 SeenTint; // rgb = tint for remembered tiles, w = strength
}

// Fog of war: one texel per tile (1 = visible now, ~0.2 = seen before, 0 = never seen),
// filtered so the edges between the zones are soft.
Texture2D<float2> g_FogOfWar : register(t3);    // r = brightness (fades over time), g = remembered amount
SamplerState g_FogOfWarSampler : register(s2);

// (Single return in these helpers: fxc's X4000 "potentially uninitialized" check rejects
// early returns once the function is inlined into a bigger shader such as characterPS.)
float2 FogOfWarSample(float3 P)
{
    float2 result = float2(1.0f, 0.0f);
    if (FogOfWar.x >= 0.5f)
        result = g_FogOfWar.SampleLevel(g_FogOfWarSampler, float2(P.x * FogOfWar.y, P.z * FogOfWar.z), 0.0f);
    return result;
}

// Remembered tiles: dimmed by r, then pulled toward a cool, desaturated tint by g
float3 ApplyFogOfWar(float3 color, float3 P)
{
    const float2 fow = FogOfWarSample(P);
    color *= fow.r;
    const float lum = dot(color, float3(0.299f, 0.587f, 0.114f));
    return lerp(color, lum * SeenTint.rgb * 1.3f, saturate(fow.g * SeenTint.w));
}

cbuffer ShadowBuffer : register(b7)
{
    matrix LightViewProj; // world -> moon clip space
    float4 MoonDirIntensity; // xyz = direction the light travels, w = intensity
    float4 MoonColorShadowAmbient; // rgb = moon colour, w = ambient kept inside shadows
    float4 ShadowParams; // x = texel size, y = bias, z = PCF on, w = shadows on
    float4 LampPosFar; // xyz = lamp position, w = far plane (lamp radius)
    float4 LampParams; // x = lamp shadows on, y = bias, z = 2 / face size, w = near plane
}

#ifdef ENV_MAP
// envMapPS (title screen): environment mapping as taught in class (WavePS / glassPS). The view
// ray is reflected off the surface and looks up a panorama (equirectangular) picture of the hall;
// the Fresnel term f = f0 + (1 - f0)(1 - d)^n mixes it in, stronger at grazing angles.
//   Material.Specular.x = f0 (reflectivity looking straight at the surface)
//   Material.Specular.y = n (the Fresnel power: higher = only at grazing angles)
//   Material.Specular.z = how much the reflection also makes the surface opaque (water: alpha = f)
//   Material.Specular.w = the panorama's mip level (0 sharp, higher blurrier)
//   Material.Shininess  = refraction ratio for refract() (0 = none): the crystal shows the hall bent through it
Texture2D g_EnvMap : register(t4);
static const float ENV_PI = 3.141592653589f;
// panorama texture coordinate for a direction (same formula as the class shaders)
float2 PanoramaTexCoord(float3 v)
{
    float2 t;
    t.x = -atan2(v.x, v.z) / (ENV_PI * 2.0f) - 0.25f;
    t.y = acos(clamp(v.y, -1.0f, 1.0f)) / ENV_PI;
    return t;
}
#endif

Texture2D g_Texture : register(t0);
SamplerState g_SamplerState : register(s0);
Texture2D<float> g_ShadowMap : register(t1);
SamplerComparisonState g_ShadowSampler : register(s1);
TextureCube<float> g_LampShadow : register(t2); // the lamp's 6-face shadow cube

// 1 = lit by the lamp, 0 = a wall or block is between this pixel and the lamp.
// Each cube face stored normal depth from a 90-degree camera at the lamp. The face this
// pixel falls on is the largest axis of (pixel - lamp), and that axis is its distance along
// that face's view, so it converts to the same depth value the face's projection wrote.
float LampShadow(float3 P)
{
    float result = 1.0f;
    const float3 d = P - LampPosFar.xyz;
    const float3 a = abs(d);
    const float z = max(a.x, max(a.y, a.z));
    const float n = LampParams.w, f = LampPosFar.w;
    if (LampParams.x >= 0.5f && z < f && z > n)
    {
        const float zb = z * (1.0f - LampParams.y); // bias: pull slightly toward the lamp
        const float depth = f / (f - n) - (f * n / (f - n)) / zb;

        // 8 taps around the direction (about one texel apart at this distance) for soft edges
        const float o = LampParams.z * z;
        float sum = 0.0f;
        [unroll]
        for (int i = 0; i < 8; i++)
        {
            const float3 offset = float3((i & 1) ? o : -o, (i & 2) ? o : -o, (i & 4) ? o : -o);
            sum += g_LampShadow.SampleCmpLevelZero(g_ShadowSampler, d + offset, depth);
        }
        result = sum / 8.0f;
    }
    return result;
}

// 1 = fully lit by the moon, 0 = fully in shadow
float ShadowFactor(float3 P)
{
    float result = 1.0f;
    const float4 lp = mul(float4(P, 1.0f), LightViewProj);
    const float3 ndc = lp.xyz / lp.w;
    const float2 uv = float2(ndc.x * 0.5f + 0.5f, -ndc.y * 0.5f + 0.5f);
    const bool inside = uv.x >= 0.0f && uv.x <= 1.0f && uv.y >= 0.0f && uv.y <= 1.0f && ndc.z <= 1.0f;
    if (ShadowParams.w >= 0.5f && inside)     // outside the light's box: lit
    {
        const float depth = ndc.z - ShadowParams.y;
        if (ShadowParams.z < 0.5f)
            result = g_ShadowMap.SampleCmpLevelZero(g_ShadowSampler, uv, depth);
        else
        {
            float sum = 0.0f; // 3x3 PCF: soft edges
            [unroll]
            for (int y = -1; y <= 1; y++)
                [unroll]
                for (int x = -1; x <= 1; x++)
                    sum += g_ShadowMap.SampleCmpLevelZero(g_ShadowSampler, uv + float2(x, y) * ShadowParams.x, depth);
            result = sum / 9.0f;
        }
    }
    return result;
}

void main(in PS_IN In, out float4 outDiffuse : SV_Target)
{
#ifdef DITHER_SILHOUETTE
    // characterDitherPS: the player behind a wall shows through every other pixel (checker)
    if ((((uint)In.Position.x + (uint)In.Position.y) & 1u) != 0u)
        discard;
#endif
    float4 base = In.Diffuse;
    if (Material.TextureEnable)
        base *= g_Texture.Sample(g_SamplerState, In.TexCoord);
#ifdef ALPHA_CUTOUT
    // cutoutPS: leaves, grass and flowers (TownDecor). Pixels under half alpha are thrown away
    // and the rest are solid, so cards need no blending or sorting and write correct depth.
    clip(base.a - 0.5f);
    base.a = 1.0f;
#endif
#ifdef MONSTER_DISSOLVE
    // monsterDissolvePS (P5b): every texel of the sprite gets a random number; the ones below
    // Material.Specular.w (0 -> 1 over the dissolve) are gone, the ones just above it glow in
    // Material.Specular.rgb, so the sprite crumbles away pixel by pixel with a burning edge.
    float dissolveEdge = 0.0f;
    {
        float texW, texH;
        g_Texture.GetDimensions(texW, texH);
        const float2 cell = floor(In.TexCoord * float2(texW, texH));
        const float n = frac(sin(dot(cell, float2(12.9898f, 78.233f))) * 43758.5453f);
        const float cut = Material.Specular.w;
        clip(n - cut);
        dissolveEdge = (1.0f - saturate((n - cut) / 0.18f)) * saturate(cut * 8.0f);
    }
#endif

    if (FogEndEnabled.y < 0.5f)
    {
        outDiffuse = base; // lighting switched off in the debug panel
        return;
    }

    const bool sprite = Material.Emission.w > 0.5f;
    const float3 N = sprite ? float3(0.0f, 1.0f, 0.0f) : normalize(In.Normal.xyz);
    const float3 P = In.WorldPosition.xyz;

    const float shadow = ShadowFactor(P);
    const float lampShadow = LampShadow(P); // only light 0 (the lamp) uses it
    const float3 ambientLight = AmbientCount.rgb * lerp(MoonColorShadowAmbient.w, 1.0f, shadow);
    float3 light = ambientLight;

    // Moon (M8): directional light, blocked by the shadow map
    float moonNdl = saturate(dot(N, -MoonDirIntensity.xyz));
    if (sprite)
        moonNdl = 0.6f;
    light += MoonColorShadowAmbient.rgb * MoonDirIntensity.w * moonNdl * shadow;
    const int count = (int) AmbientCount.w;
    [loop]
    for (int i = 0; i < count; i++)
    {
        const float3 toLight = LightPosRadius[i].xyz - P;
        const float dist = length(toLight);
        float falloff = saturate(1.0f - dist / LightPosRadius[i].w);
        falloff *= falloff; // smooth edge
        float ndl = saturate(dot(N, toLight / max(dist, 0.001f)));
        if (sprite)
            ndl = 0.5f + 0.5f * ndl; // flat sprites: softer
        const float blocked = (i == 0) ? lampShadow : 1.0f; // light 0 is the lamp when lamp shadows are on
        light += LightColor[i].rgb * falloff * ndl * blocked;
    }

#ifndef CHARACTER_SHADING
    // World toon (everything but the player's own shader): the light from the lamp, torches and
    // moon falls into FogEndEnabled.w hard bands (soft edges FogOfWar.w wide), like the player's
    // toon shading. The ambient stays smooth, so dark corners and remembered tiles keep their dim
    // light instead of dropping to black.
    if (FogEndEnabled.w >= 1.0f)
    {
        const float3 direct = light - ambientLight;
        const float lum = max(dot(direct, float3(0.299f, 0.587f, 0.114f)), 1e-4f);
        const float bands = FogEndEnabled.w;
        const float t = lum * bands;
        const float w = clamp(FogOfWar.w, 0.001f, 0.5f);
        const float banded = (floor(t) + smoothstep(0.5f - w, 0.5f + w, frac(t))) / bands;
        light = ambientLight + direct * (banded / lum);
    }
#endif

    float3 glow = Material.Emission.rgb;
#ifdef MONSTER_DISSOLVE
    glow += Material.Specular.rgb * dissolveEdge;
#endif
#ifdef CHARACTER_SHADING
    // Toon: the light falls into ToonParams.x hard bands (soft edges ToonParams.y wide), the
    // anime look that suits the chibi models. Same average brightness as smooth lighting.
    {
        const float lum = max(dot(light, float3(0.299f, 0.587f, 0.114f)), 1e-4f);
        const float bands = max(ToonParams.x, 1.0f);
        const float t = lum * bands;
        const float w = clamp(ToonParams.y, 0.001f, 0.5f);
        const float banded = (floor(t) + smoothstep(0.5f - w, 0.5f + w, frac(t))) / bands;
        light *= lerp(1.0f, banded / lum, saturate(ToonParams.z));
    }
    light = max(light, CharLight.rgb);
    const float3 V = normalize(CameraPosition.xyz - P);
    glow += RimColor.rgb * pow(1.0f - saturate(dot(N, V)), max(RimColor.w, 0.5f));
#endif
    float3 color = ApplyFogOfWar(base.rgb * light + glow, P); // unseen: black, glow too
    float alpha = base.a;
#ifdef ENV_MAP
    {
        // eye vector (camera -> pixel), reflection vector and refraction vector
        const float3 eyev = normalize(P - CameraPosition.xyz);
        const float3 refv = reflect(eyev, N);

        // environment mapping texture coordinate (panorama)
        const float2 envTexCoord = PanoramaTexCoord(refv);

        // Fresnel reflectance
        const float d = saturate(dot(N, refv));
        const float f0 = Material.Specular.x;
        const float f = saturate(f0 + (1.0f - f0) * pow(1.0f - d, max(Material.Specular.y, 1.0f)));

        const float level = Material.Specular.w;
        const float3 envColor = g_EnvMap.SampleLevel(g_SamplerState, envTexCoord, level).rgb * lerp(0.55f, 1.0f, shadow);

        // refraction mapping: what is behind, seen bent through the surface, tinted by its colour
        if (Material.Shininess > 0.0f)
        {
            const float3 refracv = refract(eyev, N, Material.Shininess);
            const float3 refColor = g_EnvMap.SampleLevel(g_SamplerState, PanoramaTexCoord(refracv), level + 1.0f).rgb;
            color = lerp(color, refColor * base.rgb * 2.0f + glow, 0.55f);
        }

        color = lerp(color, envColor, f) + glow * f;    // the glow still shows through the mirror
        alpha = saturate(alpha + f * Material.Specular.z);
    }
#endif

    const float d = length(P - CameraPosition.xyz);
    const float fog = saturate((d - FogColorStart.w) / max(FogEndEnabled.x - FogColorStart.w, 0.001f));
    const float brightness = FogEndEnabled.z > 0.0f ? FogEndEnabled.z : 1.0f; // Options brightness
    outDiffuse = float4(lerp(color, FogColorStart.rgb, fog) * brightness, alpha);
}
