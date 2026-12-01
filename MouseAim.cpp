// MouseAim.cpp
// Cursor -> world: unproject the cursor at the near and far planes with the camera's last
// matrices and intersect that ray with the floor plane y = 0.

#include "main.h"
#include "renderer.h"
#include "manager.h"
#include "input.h"
#include "Camera.h"
#include "GameState.h"
#include "MouseAim.h"
#include <cmath>

#include "imgui/imgui.h"

namespace
{
    MouseAim::Settings g_Settings;
    float g_Idle = 1000.0f;             // seconds since the mouse last moved or clicked
    bool  g_HasPoint = false;
    float g_X = 0.0f, g_Z = 0.0f;
}

MouseAim::Settings& MouseAim::GetSettings() { return g_Settings; }

void MouseAim::Update()
{
    const float dt = 1.0f / 60.0f;
    if (Input::MouseInside() && (Input::MouseMoved() || Input::AnyMouseButton()))
        g_Idle = 0.0f;
    else
        g_Idle += dt;

    g_HasPoint = false;
    Camera* camera = Manager::GetGameObj<Camera>();
    if (!camera || !Input::MouseInside())
        return;

    const XMMATRIX view = camera->GetViewMatrix();
    const XMMATRIX proj = camera->GetProjectionMatrix();
    const float mx = (float)Input::GetMouseX(), my = (float)Input::GetMouseY();
    const float w = (float)SCREEN_WIDTH, h = (float)SCREEN_HEIGHT;
    const XMVECTOR nearP = XMVector3Unproject(XMVectorSet(mx, my, 0.0f, 1.0f), 0.0f, 0.0f, w, h, 0.0f, 1.0f,
        proj, view, XMMatrixIdentity());
    const XMVECTOR farP = XMVector3Unproject(XMVectorSet(mx, my, 1.0f, 1.0f), 0.0f, 0.0f, w, h, 0.0f, 1.0f,
        proj, view, XMMatrixIdentity());
    const float ny = XMVectorGetY(nearP), fy = XMVectorGetY(farP);
    if (fabsf(fy - ny) < 1e-5f || (ny > 0.0f) == (fy > 0.0f))
        return;                         // the ray never crosses the floor
    const float t = ny / (ny - fy);
    g_X = XMVectorGetX(nearP) + (XMVectorGetX(farP) - XMVectorGetX(nearP)) * t;
    g_Z = XMVectorGetZ(nearP) + (XMVectorGetZ(farP) - XMVectorGetZ(nearP)) * t;
    g_HasPoint = true;
}

bool MouseAim::Active()
{
    return g_Settings.enabled && g_HasPoint && g_Idle < g_Settings.idleSeconds;
}

bool MouseAim::GetPoint(float& x, float& z)
{
    x = g_X;
    z = g_Z;
    return g_HasPoint;
}

// A flat ring (radius 0.28) on the floor at the aim point, drawn as a projected polygon
void MouseAim::DrawMarker()
{
    if (!g_Settings.showMarker || !Active() || GamePaused())
        return;
    Camera* camera = Manager::GetGameObj<Camera>();
    if (!camera)
        return;
    const XMMATRIX viewProj = camera->GetViewMatrix() * camera->GetProjectionMatrix();
    ImVec2 pts[20];
    for (int k = 0; k < 20; k++)
    {
        const float a = k * XM_2PI / 20.0f;
        const XMVECTOR clip = XMVector3TransformCoord(
            XMVectorSet(g_X + cosf(a) * 0.28f, 0.02f, g_Z + sinf(a) * 0.28f, 1.0f), viewProj);
        const float cz = XMVectorGetZ(clip);
        if (cz < 0.0f || cz > 1.0f)
            return;
        pts[k].x = (XMVectorGetX(clip) + 1.0f) * 0.5f * SCREEN_WIDTH;
        pts[k].y = (1.0f - XMVectorGetY(clip)) * 0.5f * SCREEN_HEIGHT;
    }
    ImDrawList* draw = ImGui::GetBackgroundDrawList();
    draw->AddPolyline(pts, 20, IM_COL32(0, 0, 0, 120), ImDrawFlags_Closed, 4.0f);
    draw->AddPolyline(pts, 20, IM_COL32(255, 220, 150, 220), ImDrawFlags_Closed, 2.0f);
}
