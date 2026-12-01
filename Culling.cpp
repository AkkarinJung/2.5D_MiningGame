// Culling.cpp
// Frustum planes from view x projection and the sphere test.
// DirectX uses row vectors (clip = v x M) and a 0..1 depth range, so with M = view x proj:
//   left = c4 + c1, right = c4 - c1, bottom = c4 + c2, top = c4 - c2, near = c3, far = c4 - c3
// where cN is column N of M. A point is inside a plane when a*x + b*y + c*z + d >= 0.

#include "Culling.h"
#include <cmath>

namespace
{
    Culling::Settings g_Settings;
    XMFLOAT4X4 g_View, g_Proj;
    XMFLOAT4 g_Planes[6];
    Culling::Stats g_Counting, g_Last;

    void Rebuild()
    {
        XMFLOAT4X4 m;
        XMStoreFloat4x4(&m, XMLoadFloat4x4(&g_View) * XMLoadFloat4x4(&g_Proj));
        const float c1[4] = { m._11, m._21, m._31, m._41 };
        const float c2[4] = { m._12, m._22, m._32, m._42 };
        const float c3[4] = { m._13, m._23, m._33, m._43 };
        const float c4[4] = { m._14, m._24, m._34, m._44 };
        float p[6][4];
        for (int k = 0; k < 4; k++)
        {
            p[0][k] = c4[k] + c1[k];    // left
            p[1][k] = c4[k] - c1[k];    // right
            p[2][k] = c4[k] + c2[k];    // bottom
            p[3][k] = c4[k] - c2[k];    // top
            p[4][k] = c3[k];            // near (depth 0)
            p[5][k] = c4[k] - c3[k];    // far (depth 1)
        }
        for (int i = 0; i < 6; i++)
        {
            const float len = sqrtf(p[i][0] * p[i][0] + p[i][1] * p[i][1] + p[i][2] * p[i][2]);
            const float s = len > 1e-6f ? 1.0f / len : 0.0f;
            g_Planes[i] = XMFLOAT4(p[i][0] * s, p[i][1] * s, p[i][2] * s, p[i][3] * s);
        }
    }

    struct Init
    {
        Init()
        {
            XMStoreFloat4x4(&g_View, XMMatrixIdentity());
            XMStoreFloat4x4(&g_Proj, XMMatrixIdentity());
            Rebuild();
        }
    } g_Init;
}

Culling::Settings& Culling::GetSettings() { return g_Settings; }

void Culling::SetView(const XMMATRIX& view)
{
    XMStoreFloat4x4(&g_View, view);
    Rebuild();
}

void Culling::SetProjection(const XMMATRIX& projection)
{
    XMStoreFloat4x4(&g_Proj, projection);
    Rebuild();
}

bool Culling::SphereVisible(float x, float y, float z, float radius)
{
    if (!g_Settings.enabled)
        return true;
    g_Counting.tested++;
    const float r = radius + g_Settings.margin;
    for (const XMFLOAT4& p : g_Planes)
    {
        if (p.x * x + p.y * y + p.z * z + p.w < -r)
        {
            g_Counting.culled++;
            return false;           // completely behind one plane: outside
        }
    }
    return true;
}

void Culling::BeginFrame()
{
    g_Last = g_Counting;
    g_Counting = Stats();
}

const Culling::Stats& Culling::LastFrame() { return g_Last; }
