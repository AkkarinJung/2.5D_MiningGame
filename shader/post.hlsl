// post.hlsl: shared by the post-processing shaders (P5, PostFX.cpp).
// One full-screen triangle (postVS), then pixel shaders that read the scene / bloom textures.

struct POST_PS_IN
{
    float4 Position : SV_POSITION;
    float2 TexCoord : TEXCOORD0;
};

cbuffer PostBuffer : register(b10)
{
    float4 Texel;       // xy = 1 / source size, zw = 1 / output size
    float4 Bloom;       // x = threshold, y = soft knee, z = intensity, w = 1 on the first (prefilter) pass
    float4 Grade;       // x = exposure, y = tone map (0 off, 1 soft, 2 ACES), z = saturation, w = contrast
    float4 Lens;        // x = vignette, y = chromatic split in pixels, z = aspect (w / h), w = time
    float4 Outline;     // x = toon outline strength (0 = off), y = threshold, z = width in pixels
    float4 DepthRange;  // x = near, y = far, z = outline fade start, w = fade end (camera distance)
}

Texture2D    g_Source : register(t0);
Texture2D    g_Bloom  : register(t1);
Texture2D<float> g_Depth : register(t2);   // the scene's depth buffer (composite, outline only)
SamplerState g_Linear : register(s0);   // linear, clamp (bound by PostFX)
