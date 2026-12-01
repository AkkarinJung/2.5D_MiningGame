// Elements.cpp
// Settings, the weakness multiplier, chain-lightning lines (a fixed pool, 7 jagged points
// each) and the weakness diamonds. Both are drawn on ImGui's background list after
// projecting world points to the screen, and both follow fog of war.

#include "main.h"
#include "renderer.h"
#include "manager.h"
#include "Camera.h"
#include "Player.h"
#include "TileMap.h"
#include "Monsters.h"
#include "GameState.h"
#include "Elements.h"
#include <cmath>
#include <random>
#include <algorithm>

#include "imgui/imgui.h"

namespace
{
    Elements::Settings g_Settings;

    // Chain-lightning lines: a fixed pool, no allocation
    const int kMaxLines = 24;
    struct LinePool
    {
        bool  active[kMaxLines] = {};
        float x0[kMaxLines], z0[kMaxLines], x1[kMaxLines], z1[kMaxLines];
        float t[kMaxLines];                 // seconds shown so far
        float jag[kMaxLines][5];            // sideways offsets of the 5 inner points
    } g_Lines;

    std::mt19937 g_Rng(1234u);

    ImU32 ToImCol(uint32_t rgb, float alpha)
    {
        return IM_COL32((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF, (int)(alpha * 255.0f));
    }

    // World point to screen pixels; false when it is behind the camera
    bool ToScreen(const XMMATRIX& viewProj, float x, float y, float z, ImVec2& out)
    {
        const XMVECTOR clip = XMVector3TransformCoord(XMVectorSet(x, y, z, 1.0f), viewProj);
        const float cz = XMVectorGetZ(clip);
        if (cz < 0.0f || cz > 1.0f)
            return false;
        out.x = (XMVectorGetX(clip) + 1.0f) * 0.5f * SCREEN_WIDTH;
        out.y = (1.0f - XMVectorGetY(clip)) * 0.5f * SCREEN_HEIGHT;
        return true;
    }
}

Elements::Settings& Elements::GetSettings() { return g_Settings; }

float Elements::Multiplier(MonsterType type, Elem elem)
{
    if (elem == Elem::None || elem == Elem::Count)
        return 1.0f;
    const MonsterDef& def = kMonster[(int)type];
    if (def.weak == elem)
        return g_Settings.weakMultiplier;
    if (def.resist == elem)
        return g_Settings.resistMultiplier;
    return 1.0f;
}

void Elements::AddLightning(float x0, float z0, float x1, float z1)
{
    for (int i = 0; i < kMaxLines; i++)
    {
        if (g_Lines.active[i])
            continue;
        g_Lines.active[i] = true;
        g_Lines.x0[i] = x0; g_Lines.z0[i] = z0;
        g_Lines.x1[i] = x1; g_Lines.z1[i] = z1;
        g_Lines.t[i] = 0.0f;
        std::uniform_real_distribution<float> jag(-0.22f, 0.22f);
        for (float& j : g_Lines.jag[i])
            j = jag(g_Rng);
        return;
    }
}

void Elements::Init()
{
    m_Layer = 4;
    for (bool& a : g_Lines.active)
        a = false;
}

void Elements::Uninit()
{
    for (bool& a : g_Lines.active)
        a = false;
    GameObject::Uninit();
}

void Elements::Update()
{
    const float dt = GamePaused() ? 0.0f : 1.0f / 60.0f;      // lines hold still while paused
    DrawLines(dt);
    DrawMarkers();
}

// Chain lightning: 7 points from the hit monster to the next, the 5 inner ones pushed
// sideways, drawn as a glow line plus a bright core, fading over chainDrawTime.
void Elements::DrawLines(float dt)
{
    Camera* camera = Manager::GetGameObj<Camera>();
    const TileMap* map = Manager::GetGameObj<TileMap>();
    if (!camera)
        return;
    const XMMATRIX viewProj = camera->GetViewMatrix() * camera->GetProjectionMatrix();
    ImDrawList* draw = ImGui::GetBackgroundDrawList();
    const uint32_t rgb = Color(Elem::Shock);

    for (int i = 0; i < kMaxLines; i++)
    {
        if (!g_Lines.active[i])
            continue;
        g_Lines.t[i] += dt;
        const float life = std::max(0.02f, g_Settings.chainDrawTime);
        if (g_Lines.t[i] >= life)
        {
            g_Lines.active[i] = false;
            continue;
        }
        if (map && !map->IsVisible((int)floorf(g_Lines.x0[i]), (int)floorf(g_Lines.z0[i])) &&
            !map->IsVisible((int)floorf(g_Lines.x1[i]), (int)floorf(g_Lines.z1[i])))
            continue;

        const float dx = g_Lines.x1[i] - g_Lines.x0[i], dz = g_Lines.z1[i] - g_Lines.z0[i];
        const float len = std::max(0.001f, sqrtf(dx * dx + dz * dz));
        const float sx = -dz / len, sz = dx / len;          // sideways
        ImVec2 pts[7];
        bool ok = true;
        for (int k = 0; k < 7 && ok; k++)
        {
            const float f = k / 6.0f;
            const float side = (k == 0 || k == 6) ? 0.0f : g_Lines.jag[i][k - 1];
            ok = ToScreen(viewProj, g_Lines.x0[i] + dx * f + sx * side, 0.55f,
                          g_Lines.z0[i] + dz * f + sz * side, pts[k]);
        }
        if (!ok)
            continue;
        const float alpha = 1.0f - g_Lines.t[i] / life;
        draw->AddPolyline(pts, 7, ToImCol(rgb, alpha * 0.45f), ImDrawFlags_None, 6.0f);
        draw->AddPolyline(pts, 7, ToImCol(0xffffff, alpha), ImDrawFlags_None, 2.0f);
    }
}

// A small diamond above each visible monster within markerRange, in its weak element's
// colour; bigger (with a white rim) when the held weapon has that element.
void Elements::DrawMarkers()
{
    if (!g_Settings.showMarkers)
        return;
    Camera* camera = Manager::GetGameObj<Camera>();
    const TileMap* map = Manager::GetGameObj<TileMap>();
    const Monsters* monsters = Manager::GetGameObj<Monsters>();
    const Player* player = Manager::GetGameObj<Player>();
    if (!camera || !monsters || !player)
        return;
    const XMMATRIX viewProj = camera->GetViewMatrix() * camera->GetProjectionMatrix();
    ImDrawList* draw = ImGui::GetBackgroundDrawList();
    const Vector3 p = player->GetPosition();
    const Elem held = player->GetWeaponDef().elem;
    const float range2 = g_Settings.markerRange * g_Settings.markerRange;

    for (const Monster& m : monsters->GetList())
    {
        const MonsterDef& def = kMonster[(int)m.type];
        if (def.weak == Elem::None || m.hp <= 0.0f)
            continue;
        const float dx = m.x - p.x, dz = m.z - p.z;
        if (dx * dx + dz * dz > range2)
            continue;
        if (map && !map->IsVisible((int)floorf(m.x), (int)floorf(m.z)))
            continue;
        const float top = def.height + (IsBatLike(m.type) ? 0.45f : 0.0f) + 0.32f;
        ImVec2 c;
        if (!ToScreen(viewProj, m.x, top, m.z, c))
            continue;
        const bool match = held == def.weak;
        const float r = match ? 7.0f : 4.5f;
        const ImVec2 a(c.x, c.y - r), b(c.x + r * 0.75f, c.y), d(c.x, c.y + r), e(c.x - r * 0.75f, c.y);
        draw->AddQuadFilled(a, b, d, e, ToImCol(Color(def.weak), 1.0f));
        draw->AddQuad(a, b, d, e, match ? IM_COL32(255, 255, 255, 230) : IM_COL32(0, 0, 0, 160), match ? 2.0f : 1.0f);
    }
}
