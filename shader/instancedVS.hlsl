// instancedVS (P6): pointLitVS for many copies of one small mesh in a single draw call.
// Each copy (instance) brings its own world matrix and colour in a second vertex buffer
// (slot 1, one entry per instance), so Juice draws all its debris cubes, or all its soft
// motes, with one DrawInstanced instead of one Draw each. The output is the same PS_IN as
// pointLitVS, so it works with pointLitPS (lit debris), unlitTexturePS (motes) and with no
// pixel shader at all (shadow passes). The World constant buffer is not used.
#include "common.hlsl"

struct VS_INSTANCED_IN
{
    float4 Position : POSITION0;
    float4 Normal   : NORMAL0;
    float4 Diffuse  : COLOR0;
    float2 TexCoord : TEXCOORD0;
    float4 World0   : INSTWORLD0;   // the instance's world matrix, row by row (not transposed)
    float4 World1   : INSTWORLD1;
    float4 World2   : INSTWORLD2;
    float4 World3   : INSTWORLD3;
    float4 Color    : INSTCOLOR0;   // multiplies the vertex colour and Material.Diffuse
};

void main(in VS_INSTANCED_IN In, out PS_IN Out)
{
    const float4x4 world = float4x4(In.World0, In.World1, In.World2, In.World3);
    const float4 worldPosition = mul(float4(In.Position.xyz, 1.0f), world);

    Out.WorldPosition = worldPosition;
    Out.Position = mul(mul(worldPosition, View), Projection);
    Out.Normal = normalize(mul(float4(In.Normal.xyz, 0.0f), world));
    Out.TexCoord = In.TexCoord;
    Out.Diffuse = In.Diffuse * In.Color * Material.Diffuse;
}
