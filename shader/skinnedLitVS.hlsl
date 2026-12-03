// skinnedLitVS: GPU skinning (M9/M10). Like pointLitVS, but each vertex is first moved by up
// to 4 bones: the CPU uploads one matrix per bone (pose x bind offset x auto-scale) to b8,
// and every vertex blends the matrices of its bones by their weights. Used for the main pass
// (with pointLitPS) and the shadow passes (no pixel shader).
#include "common.hlsl"
#ifdef SKINNED_OUTLINE
#include "character.hlsl"
#endif

#define MAX_BONES 128

cbuffer BoneBuffer : register(b8)
{
    float4x4 Bones[MAX_BONES];      // uploaded as Assimp matrices: mul(v, Bones[i]) applies them
}

struct VS_SKIN_IN
{
    float4 Position   : POSITION0;
    float4 Normal     : NORMAL0;
    float4 Diffuse    : COLOR0;
    float2 TexCoord   : TEXCOORD0;
    uint4  BoneIndex  : BLENDINDICES0;
    float4 BoneWeight : BLENDWEIGHT0;
};

void main(in VS_SKIN_IN In, out PS_IN Out)
{
    // Blend the bone matrices (linear blend skinning)
    float4x4 skin = Bones[In.BoneIndex.x] * In.BoneWeight.x
                  + Bones[In.BoneIndex.y] * In.BoneWeight.y
                  + Bones[In.BoneIndex.z] * In.BoneWeight.z
                  + Bones[In.BoneIndex.w] * In.BoneWeight.w;

    const float4 position = mul(float4(In.Position.xyz, 1.0f), skin);
    const float3 normal = mul(float4(In.Normal.xyz, 0.0f), skin).xyz;

    // From here on the same as pointLitVS
    matrix wvp = mul(World, View);
    wvp = mul(wvp, Projection);

    Out.Position = mul(position, wvp);
    Out.WorldPosition = mul(position, World);
    Out.Normal = normalize(mul(float4(normal, 0.0f), World));
#ifdef SKINNED_OUTLINE
    // P5 outline: push out along the normal in world space (same width whatever the model's scale)
    Out.WorldPosition.xyz += Out.Normal.xyz * OutlineParams.x;
    Out.Position = mul(mul(Out.WorldPosition, View), Projection);
#endif
    Out.TexCoord = In.TexCoord;
    Out.Diffuse = In.Diffuse * Material.Diffuse;
}
