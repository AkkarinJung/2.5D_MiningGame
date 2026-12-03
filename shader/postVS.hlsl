// postVS: a triangle that covers the whole screen, made from the vertex index alone (no vertex
// buffer). Vertex 0 is the top-left corner, 1 and 2 lie far off the right and bottom edges.
#include "post.hlsl"

POST_PS_IN main(uint id : SV_VertexID)
{
    POST_PS_IN Out;
    const float2 uv = float2((id << 1) & 2, id & 2);
    Out.Position = float4(uv * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f), 0.0f, 1.0f);
    Out.TexCoord = uv;
    return Out;
}
