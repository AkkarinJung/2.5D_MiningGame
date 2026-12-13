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
#include <algorithm>

#include "imgui/imgui.h"

namespace
{
    MouseAim::Settings g_Settings;
    float g_Idle = 1000.0f;             // seconds since the mouse last moved or clicked
    bool  g_HasPoint = false;
    float g_X = 0.0f, g_Z = 0.0f;
    // Controller: right-stick aim, kept as an offset from the player
    bool  g_StickMode = false;          // the stick was used after the mouse
    float g_StickIdle = 1000.0f;        // seconds since the stick was last pushed
    float g_StickDX = 0.0f, g_StickDZ = 0.0f;
    const float kStickMin = 0.2f;       // stick push that counts as aiming
    const float kStickNear = 1.0f;      // aim distance (tiles) at a light push ...
    const float kStickFar = 6.0f;       // ... and pushed all the way
}

MouseAim::Settings& MouseAim::GetSettings() { return g_Settings; }

void MouseAim::Update(float playerX, float playerZ)
{
    const float dt = 1.0f / 60.0f;
    if (Input::MouseInside() && (Input::MouseMoved() || Input::AnyMouseButton()))
    {
        g_Idle = 0.0f;
        g_StickMode = false;            // the mouse takes over
    }
    else
        g_Idle += dt;

    g_HasPoint = false;
    Camera* camera = Manager::GetGameObj<Camera>();

    // ---- the right stick: a direction on the floor (screen up = the camera's forward)
    const float rx = Input::PadRX(), ry = Input::PadRY();
    const float push = sqrtf(rx * rx + ry * ry);
    if (camera && push > kStickMin)
    {
        Vector3 forward = camera->GetFoward(), right = camera->GetRight();
        forward.y = 0.0f;
        right.y = 0.0f;
        forward.normalize();
        right.normalize();
        float dx = right.x * rx + forward.x * ry, dz = right.z * rx + forward.z * ry;
        const float len = sqrtf(dx * dx + dz * dz);
        if (len > 1e-4f)
        {
            const float dist = kStickNear + (kStickFar - kStickNear) * std::min(1.0f, push);
            g_StickDX = dx / len * dist;
            g_StickDZ = dz / len * dist;
            g_StickMode = true;
            g_StickIdle = 0.0f;
        }
    }
    else
        g_StickIdle += dt;
    if (g_StickMode)
    {
        g_X = playerX + g_StickDX;      // follows the player while the aim is held
        g_Z = playerZ + g_StickDZ;
        g_HasPoint = g_StickIdle < g_Settings.idleSeconds;
        return;
    }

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
    if (g_StickMode)
        return g_HasPoint;              // the stick aims even with "Mouse aim" off
    return g_Settings.enabled && g_HasPoint && g_Idle < g_Settings.idleSeconds;
}

bool MouseAim::GetPoint(float& x, float& z)
{
    x = g_X;
    z = g_Z;
    return g_HasPoint;
}

namespace
{
    // A point on the floor -> screen pixels; false if it is behind the camera
    bool ToScreen(const XMMATRIX& viewProj, float x, float z, ImVec2& out)
    {
        const XMVECTOR clip = XMVector3TransformCoord(XMVectorSet(x, 0.02f, z, 1.0f), viewProj);
        const float cz = XMVectorGetZ(clip);
        if (cz < 0.0f || cz > 1.0f)
            return false;
        out.x = (XMVectorGetX(clip) + 1.0f) * 0.5f * SCREEN_WIDTH;
        out.y = (1.0f - XMVectorGetY(clip)) * 0.5f * SCREEN_HEIGHT;
        return true;
    }

    ImU32 Col(uint32_t rgb, float alpha)
    {
        const int a = (int)(std::max(0.0f, std::min(1.0f, alpha)) * 255.0f);
        return IM_COL32((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF, a);
    }
}

// A flat ring on the floor: the circle projected point by point (it shows as an ellipse,
// tilted like the floor), more points for bigger circles
bool MouseAim::DrawFloorCircle(float x, float z, float radius, uint32_t rgb, float alpha, float thickness, float fill)
{
    Camera* camera = Manager::GetGameObj<Camera>();
    if (!camera || radius <= 0.0f)
        return false;
    const XMMATRIX viewProj = camera->GetViewMatrix() * camera->GetProjectionMatrix();
    const int n = std::max(20, std::min(64, (int)(radius * 16.0f)));
    ImVec2 pts[64];
    for (int k = 0; k < n; k++)
    {
        const float a = k * XM_2PI / n;
        if (!ToScreen(viewProj, x + cosf(a) * radius, z + sinf(a) * radius, pts[k]))
            return false;
    }
    ImDrawList* draw = ImGui::GetBackgroundDrawList();
    if (fill > 0.0f)
        draw->AddConvexPolyFilled(pts, n, Col(rgb, fill));
    draw->AddPolyline(pts, n, IM_COL32(0, 0, 0, (int)(120 * alpha)), ImDrawFlags_Closed, thickness + 2.0f);
    draw->AddPolyline(pts, n, Col(rgb, alpha), ImDrawFlags_Closed, thickness);
    return true;
}

// A small ring (radius 0.28) at the aim point
void MouseAim::DrawMarker()
{
    if (!g_Settings.showMarker || !Active() || GamePaused())
        return;
    DrawFloorCircle(g_X, g_Z, 0.28f, 0xffdc96, 0.86f, 2.0f);
}

void MouseAim::DrawThrowPreview(float px, float pz, float reach, float tx, float tz, float radius, uint32_t rgb)
{
    if (!g_Settings.showRange)
        return;
    Camera* camera = Manager::GetGameObj<Camera>();
    if (!camera)
        return;
    DrawFloorCircle(px, pz, reach, 0xffffff, 0.35f, 1.5f);             // how far it can go
    // dotted line from the player to the landing spot
    const XMMATRIX viewProj = camera->GetViewMatrix() * camera->GetProjectionMatrix();
    const float dx = tx - px, dz = tz - pz;
    const float len = sqrtf(dx * dx + dz * dz);
    ImDrawList* draw = ImGui::GetBackgroundDrawList();
    for (float d = 0.35f; d + 0.15f < len - radius * 0.3f; d += 0.35f)
    {
        ImVec2 a, b;
        if (ToScreen(viewProj, px + dx / len * d, pz + dz / len * d, a) &&
            ToScreen(viewProj, px + dx / len * (d + 0.15f), pz + dz / len * (d + 0.15f), b))
            draw->AddLine(a, b, Col(rgb, 0.7f), 2.0f);
    }
    // where it lands and what it covers: a pulsing see-through disc, a solid edge, a centre dot
    const float pulse = 0.5f + 0.5f * sinf((float)ImGui::GetTime() * 6.0f);
    DrawFloorCircle(tx, tz, radius, rgb, 0.9f, 2.5f, 0.12f + 0.08f * pulse);
    DrawFloorCircle(tx, tz, 0.08f, rgb, 1.0f, 2.0f, 0.9f);
}
