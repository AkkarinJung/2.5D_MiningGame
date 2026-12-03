// fxaaPS (P5b): fast approximate anti-aliasing, the last post pass (PostFX.cpp). Reads the
// finished, tone-mapped picture and softens jagged edges: it finds where the brightness jumps,
// works out which way the edge runs, walks along it to see how long it is, then blends the
// pixel across the edge by how close it is to the end. Based on FXAA 3.11 by Timothy Lottes.
#include "post.hlsl"

float Luma(float3 c)
{
    return dot(c, float3(0.299f, 0.587f, 0.114f));
}

float LumaAt(float2 uv)
{
    return Luma(g_Source.SampleLevel(g_Linear, uv, 0.0f).rgb);
}

float4 main(POST_PS_IN In) : SV_Target
{
    const float2 uv = In.TexCoord;
    const float2 t = Texel.xy;
    const float3 rgbM = g_Source.SampleLevel(g_Linear, uv, 0.0f).rgb;
    const float lumaM = Luma(rgbM);
    const float lumaN = LumaAt(uv + float2(0.0f, -t.y));
    const float lumaS = LumaAt(uv + float2(0.0f, t.y));
    const float lumaW = LumaAt(uv + float2(-t.x, 0.0f));
    const float lumaE = LumaAt(uv + float2(t.x, 0.0f));
    const float rangeMax = max(lumaM, max(max(lumaN, lumaS), max(lumaW, lumaE)));
    const float rangeMin = min(lumaM, min(min(lumaN, lumaS), min(lumaW, lumaE)));
    const float range = rangeMax - rangeMin;

    float3 result = rgbM;
    if (range >= max(0.0312f, rangeMax * 0.125f))      // flat areas are left alone
    {
        const float lumaNW = LumaAt(uv + float2(-t.x, -t.y));
        const float lumaNE = LumaAt(uv + float2(t.x, -t.y));
        const float lumaSW = LumaAt(uv + float2(-t.x, t.y));
        const float lumaSE = LumaAt(uv + float2(t.x, t.y));

        // Which way does the edge run?
        const float lumaNS = lumaN + lumaS, lumaWE = lumaW + lumaE;
        const float lumaNESE = lumaNE + lumaSE, lumaNWNE = lumaNW + lumaNE;
        const float lumaNWSW = lumaNW + lumaSW, lumaSWSE = lumaSW + lumaSE;
        const float edgeHorz = abs(-2.0f * lumaW + lumaNWSW) + abs(-2.0f * lumaM + lumaNS) * 2.0f + abs(-2.0f * lumaE + lumaNESE);
        const float edgeVert = abs(-2.0f * lumaS + lumaSWSE) + abs(-2.0f * lumaM + lumaWE) * 2.0f + abs(-2.0f * lumaN + lumaNWNE);
        const bool horz = edgeHorz >= edgeVert;

        // Sub-pixel blend: how much this pixel stands out from its neighbours
        const float subpixA = (2.0f * (lumaNS + lumaWE) + lumaNWSW + lumaNESE) / 12.0f;
        const float subpixB = saturate(abs(subpixA - lumaM) / range);
        const float subpixC = (-2.0f * subpixB + 3.0f) * subpixB * subpixB;
        const float subpixH = subpixC * subpixC * 0.75f;

        // Which side of the pixel is the edge on?
        const float luma1 = horz ? lumaN : lumaW;
        const float luma2 = horz ? lumaS : lumaE;
        const float gradient1 = luma1 - lumaM, gradient2 = luma2 - lumaM;
        const bool side1 = abs(gradient1) >= abs(gradient2);
        const float gradientScaled = 0.25f * max(abs(gradient1), abs(gradient2));
        float lengthSign = horz ? t.y : t.x;
        if (side1)
            lengthSign = -lengthSign;
        const float lumaLocal = 0.5f * (side1 ? luma1 + lumaM : luma2 + lumaM);

        // Walk both ways along the edge until the brightness pair changes
        float2 posB = uv;
        if (horz)
            posB.y += lengthSign * 0.5f;
        else
            posB.x += lengthSign * 0.5f;
        const float2 step = horz ? float2(t.x, 0.0f) : float2(0.0f, t.y);
        float2 posN = posB - step, posP = posB + step;
        float endN = LumaAt(posN) - lumaLocal, endP = LumaAt(posP) - lumaLocal;
        bool doneN = abs(endN) >= gradientScaled, doneP = abs(endP) >= gradientScaled;
        const float stepSize[9] = { 1.5f, 2.0f, 2.0f, 2.0f, 2.0f, 4.0f, 4.0f, 8.0f, 8.0f };
        [unroll]
        for (int i = 0; i < 9; i++)
        {
            if (!doneN)
            {
                posN -= step * stepSize[i];
                endN = LumaAt(posN) - lumaLocal;
                doneN = abs(endN) >= gradientScaled;
            }
            if (!doneP)
            {
                posP += step * stepSize[i];
                endP = LumaAt(posP) - lumaLocal;
                doneP = abs(endP) >= gradientScaled;
            }
        }

        // Blend across the edge by how near the closer end is
        const float dstN = horz ? uv.x - posN.x : uv.y - posN.y;
        const float dstP = horz ? posP.x - uv.x : posP.y - uv.y;
        const bool nearN = dstN < dstP;
        const float dst = min(dstN, dstP);
        const bool centreBelow = (lumaM - lumaLocal) < 0.0f;
        const bool goodSpan = ((nearN ? endN : endP) < 0.0f) != centreBelow;
        const float pixelOffset = goodSpan ? 0.5f - dst / max(dstN + dstP, 1e-6f) : 0.0f;
        const float offset = max(pixelOffset, subpixH);
        float2 finalUV = uv;
        if (horz)
            finalUV.y += offset * lengthSign;
        else
            finalUV.x += offset * lengthSign;
        result = g_Source.SampleLevel(g_Linear, finalUV, 0.0f).rgb;
    }
    return float4(result, 1.0f);
}
