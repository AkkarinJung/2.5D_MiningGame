// VFXRibbon.cpp: ribbons (trails) for anything in VFX, coloured by vfxRibbonPS in a look per
// element. Two kinds:
//   two-edged       inner and outer edge given per point (the sword trail: hilt side and tip)
//   camera-facing   one centre line, widened toward the camera, hot core down the middle
//                   (bolts, Sword Waves, anything that calls VFX::RibbonStart)
// Points live life seconds, are smoothed with Catmull-Rom when drawn, and fade by age (u).
// A pool of 48 ribbons with handles (index + generation), so a stale handle does nothing.

#include "VFXInternal.h"
#include "manager.h"
#include "Player.h"
#include "TileMap.h"
#include <cmath>
#include <algorithm>
#include <cstdio>

#include "imgui/imgui.h"

using namespace vfx;

namespace
{
    const int kPoints = 96;             // per ribbon
    const int kMaxRibbons = 48;
    const int kSubdiv = 4;              // Catmull-Rom steps between two points

    struct Pt
    {
        XMFLOAT3 a, b;                  // facing ribbons: a = centre (b unused)
        float time;
        int strip;
    };

    struct Ribbon
    {
        Pt p[kPoints];
        int head = 0, count = 0, strip = 0, gen = 0;
        bool used = false, owned = false, facing = false, hasHead = false;
        int look = 0;
        float width = 0.2f, life = 0.2f, brightness = 1.0f;
        XMFLOAT3 headPos{};

        const Pt& At(int i) const { return p[(head - count + i + kPoints) % kPoints]; }
        Pt& Last() { return p[(head - 1 + kPoints) % kPoints]; }
        void Push(const Pt& t)
        {
            p[head] = t;
            head = (head + 1) % kPoints;
            count = std::min(count + 1, kPoints);
        }
        void Expire(float before)
        {
            while (count > 0 && At(0).time < before)
                count--;
        }
    };
    Ribbon g_R[kMaxRibbons];
    int g_NextGen = 1;

    ID3D11PixelShader* g_PS = nullptr;

    // F1 preview: a fake bolt per look, flying out from the player with a wiggle
    struct Preview
    {
        int h = 0;
        float t = 0.0f, x = 0.0f, z = 0.0f, angle = 0.0f;
    };
    Preview g_Preview[VFX::LookCount];

    Ribbon* Get(int h)
    {
        if (h <= 0)
            return nullptr;
        const int idx = h & 0xFF, gen = h >> 8;
        if (idx >= kMaxRibbons || !g_R[idx].used || g_R[idx].gen != gen)
            return nullptr;
        return &g_R[idx];
    }

    Ribbon* Owned(int h)
    {
        Ribbon* r = Get(h);
        return (r && r->owned) ? r : nullptr;
    }

    // ---- geometry
    struct Sample
    {
        XMFLOAT3 a, b;
        float time;
    };
    Sample g_In[kPoints + 2];
    Sample g_Dense[(kPoints + 2) * kSubdiv + 1];

    XMFLOAT3 CatmullRom(const XMFLOAT3& p0, const XMFLOAT3& p1, const XMFLOAT3& p2, const XMFLOAT3& p3, float t)
    {
        XMFLOAT3 out;
        XMStoreFloat3(&out, XMVectorCatmullRom(XMLoadFloat3(&p0), XMLoadFloat3(&p1), XMLoadFloat3(&p2), XMLoadFloat3(&p3), t));
        return out;
    }

    // One strip of samples (oldest first) -> quads
    void EmitStrip(const Ribbon& r, int n, float now, const View& view)
    {
        if (n < 2)
            return;
        // smooth: kSubdiv steps between every two samples
        int d = 0;
        g_Dense[d++] = g_In[0];
        for (int i = 0; i + 1 < n; i++)
        {
            const Sample& p0 = g_In[i > 0 ? i - 1 : i];
            const Sample& p1 = g_In[i];
            const Sample& p2 = g_In[i + 1];
            const Sample& p3 = g_In[i + 2 < n ? i + 2 : i + 1];
            for (int s = 1; s <= kSubdiv; s++)
            {
                const float k = (float)s / kSubdiv;
                Sample& o = g_Dense[d++];
                o.a = CatmullRom(p0.a, p1.a, p2.a, p3.a, k);
                o.b = r.facing ? o.a : CatmullRom(p0.b, p1.b, p2.b, p3.b, k);
                o.time = p1.time + (p2.time - p1.time) * k;
            }
        }
        const float life = std::max(0.02f, r.life);
        const XMFLOAT4 white(1, 1, 1, 1);
        if (!r.facing)
        {
            for (int i = 0; i + 1 < d; i++)
            {
                const Sample& s0 = g_Dense[i];
                const Sample& s1 = g_Dense[i + 1];
                const float u0 = (now - s0.time) / life, u1 = (now - s1.time) / life;
                if (u0 >= 1.0f && u1 >= 1.0f)
                    continue;
                Quad(s1.b, s0.b, s1.a, s0.a,
                     XMFLOAT2(u1, 1.0f), XMFLOAT2(u0, 1.0f), XMFLOAT2(u1, 0.0f), XMFLOAT2(u0, 0.0f),
                     white, white, white, white);
            }
            return;
        }
        // camera-facing: widen each sample sideways (across its direction and the view), the
        // trail thinning as it ages; v = 0 at both edges, 1 on the centre line
        const XMVECTOR fwd = XMLoadFloat3(&view.fwd);
        XMFLOAT3 l0{}, c0{}, r0{};
        float u0 = 0.0f;
        for (int i = 0; i < d; i++)
        {
            const Sample& s = g_Dense[i];
            const XMVECTOR prev = XMLoadFloat3(&g_Dense[i > 0 ? i - 1 : i].a);
            const XMVECTOR next = XMLoadFloat3(&g_Dense[i + 1 < d ? i + 1 : i].a);
            XMVECTOR side = XMVector3Cross(next - prev, fwd);
            const float len = XMVectorGetX(XMVector3Length(side));
            const float u = (now - s.time) / life;
            const float half = r.width * 0.5f * std::max(0.0f, 1.0f - 0.65f * std::min(1.0f, u));
            side = len > 1e-5f ? side * (half / len) : XMVectorZero();
            const XMVECTOR c = XMLoadFloat3(&s.a);
            XMFLOAT3 l1, c1, r1;
            XMStoreFloat3(&l1, c + side);
            XMStoreFloat3(&c1, c);
            XMStoreFloat3(&r1, c - side);
            if (i > 0 && (u0 < 1.0f || u < 1.0f))
            {
                Quad(c1, c0, l1, l0, XMFLOAT2(u, 1.0f), XMFLOAT2(u0, 1.0f), XMFLOAT2(u, 0.0f), XMFLOAT2(u0, 0.0f),
                     white, white, white, white);
                Quad(c1, c0, r1, r0, XMFLOAT2(u, 1.0f), XMFLOAT2(u0, 1.0f), XMFLOAT2(u, 0.0f), XMFLOAT2(u0, 0.0f),
                     white, white, white, white);
            }
            l0 = l1; c0 = c1; r0 = r1; u0 = u;
        }
    }

    void BuildRibbon(const Ribbon& r, float now, const View& view)
    {
        // Fog of war: facing ribbons (bolt and wave trails) are unlit like their projectiles,
        // so the parts over unseen tiles are left out, the same way Projectiles hides the bolt.
        const TileMap* map = r.facing ? Manager::GetGameObj<TileMap>() : nullptr;
        auto hidden = [map](const XMFLOAT3& q)
            {
                return map && !map->IsVisible((int)floorf(q.x), (int)floorf(q.z));
            };

        int n = 0;
        int strip = r.count > 0 ? r.At(0).strip : 0;
        for (int i = 0; i < r.count; i++)
        {
            const Pt& p = r.At(i);
            if (hidden(p.a))
            {
                EmitStrip(r, n, now, view);
                n = 0;
                strip = -1;             // the next seen point starts a new strip
                continue;
            }
            if (p.strip != strip)
            {
                EmitStrip(r, n, now, view);
                n = 0;
                strip = p.strip;
            }
            g_In[n++] = { p.a, p.b, p.time };
        }
        // a facing ribbon reaches up to where its owner is drawn this frame
        if (r.facing && r.hasHead && r.owned && r.count > 0 && strip == r.strip && n < kPoints + 2 &&
            !hidden(r.headPos))
            g_In[n++] = { r.headPos, r.headPos, now };
        EmitStrip(r, n, now, view);
    }
}

// ---- shared (VFXInternal.h) -------------------------------------------------------------------

namespace vfx
{
    void RibbonInit()
    {
        FILE* f = nullptr;              // optional: without the shader there are no ribbons
        if (fopen_s(&f, "shader\\vfxRibbonPS.cso", "rb") == 0 && f)
        {
            fclose(f);
            Renderer::CreatePixelShader(&g_PS, "shader\\vfxRibbonPS.cso");
        }
        RibbonClear();
    }

    void RibbonUninit()
    {
        if (g_PS)
        {
            g_PS->Release();
            g_PS = nullptr;
        }
        RibbonClear();
    }

    void RibbonClear()
    {
        for (Ribbon& r : g_R)
        {
            r.used = r.owned = r.hasHead = false;
            r.count = 0;
        }
        for (Preview& p : g_Preview)
            p.h = 0;
    }

    int RibbonNew(int look, float life, bool facing, float width, float brightness)
    {
        if (!g_PS || !On())
            return 0;
        for (int i = 0; i < kMaxRibbons; i++)
        {
            Ribbon& r = g_R[i];
            if (r.used)
                continue;
            g_NextGen = (g_NextGen % 0x3FFFFF) + 1;
            r.used = r.owned = true;
            r.hasHead = false;
            r.gen = g_NextGen;
            r.head = r.count = 0;
            r.strip = 1;
            r.look = std::max(0, std::min(look, (int)VFX::LookCount - 1));
            r.life = life;
            r.facing = facing;
            r.width = width;
            r.brightness = brightness;
            return i | (r.gen << 8);
        }
        return 0;                       // all busy: this one goes without
    }

    void RibbonEdge(int h, const XMFLOAT3& a, const XMFLOAT3& b, float now)
    {
        Ribbon* r = Owned(h);
        if (!r)
            return;
        if (r->count > 0 && r->Last().strip == r->strip && r->Last().time >= now - 1e-5f)
            r->Last() = { a, b, now, r->strip };
        else
            r->Push({ a, b, now, r->strip });
    }

    void RibbonCut(int h)
    {
        if (Ribbon* r = Owned(h))
            r->strip++;
    }

    void RibbonRelease(int h)
    {
        if (Ribbon* r = Owned(h))
            r->owned = false;
    }

    void RibbonSetLook(int h, int look)
    {
        if (Ribbon* r = Owned(h))
            r->look = std::max(0, std::min(look, (int)VFX::LookCount - 1));
    }

    void RibbonSetLife(int h, float life)
    {
        if (Ribbon* r = Owned(h))
            r->life = life;
    }

    bool RibbonAlive(int h)
    {
        return Owned(h) != nullptr;
    }

    bool RibbonShaderReady() { return g_PS != nullptr; }

    void RibbonBegin(const MATERIAL& base)
    {
        Renderer::GetDeviceContext()->PSSetShader(g_PS, NULL, 0);
        Renderer::SetMaterial(base);
    }

    void RibbonMaterial(const MATERIAL& base, int look, float brightness)
    {
        const VFX::RibbonSettings& rs = g_Settings.ribbon;
        MATERIAL m = base;
        m.TextureEnable = FALSE;
        m.Specular = XMFLOAT4(DrawClock(), (float)look, brightness * rs.brightness * g_Settings.intensity, rs.scrollSpeed);
        const XMFLOAT3 c = RibbonColor(look);
        m.Emission = XMFLOAT4(c.x, c.y, c.z, 0.0f);
        Renderer::SetMaterial(m);
    }

    XMFLOAT3 RibbonColor(int look)
    {
        const float* c = g_Settings.ribbon.color[std::max(0, std::min(look, (int)VFX::LookCount - 1))];
        return XMFLOAT3(c[0], c[1], c[2]);
    }

    void RibbonUpdate()
    {
        const float dt = 1.0f / 60.0f;
        // F1 previews fly first, so their newest point is in before expiry
        for (int look = 0; look < VFX::LookCount; look++)
        {
            Preview& p = g_Preview[look];
            if (!p.h)
                continue;
            p.t += dt;
            const float d = p.t * 9.0f, w = sinf(p.t * 18.0f) * 0.3f;
            const float ca = cosf(p.angle), sa = sinf(p.angle);
            VFX::RibbonPoint(p.h, p.x + ca * d - sa * w, 0.35f, p.z + sa * d + ca * w);
            if (p.t > 0.45f)
            {
                VFX::RibbonStop(p.h);
                p.h = 0;
            }
        }
        for (Ribbon& r : g_R)
        {
            if (!r.used)
                continue;
            r.Expire(g_Clock - r.life);
            if (!r.owned && r.count == 0)
                r.used = false;
        }
    }

    void DrawRibbons(const MATERIAL& base, const View& view)
    {
        if (!g_PS || !On() || !g_Settings.ribbon.enabled)
        {
            for (Ribbon& r : g_R)
                r.hasHead = false;
            return;
        }
        const float now = DrawClock();
        bool begun = false;
        for (Ribbon& r : g_R)
        {
            if (r.used && r.count > 0)
            {
                if (!begun)
                {
                    RibbonBegin(base);
                    begun = true;
                }
                RibbonMaterial(base, r.look, r.brightness);
                BuildRibbon(r, now, view);
                Flush();
            }
            r.hasHead = false;          // set again by the owner next frame
        }
    }

    int RibbonsLive()
    {
        int n = 0;
        for (const Ribbon& r : g_R)
            n += r.used ? 1 : 0;
        return n;
    }

    int RibbonPoints()
    {
        int n = 0;
        for (const Ribbon& r : g_R)
            n += r.used ? r.count : 0;
        return n;
    }

    void RibbonDebugUI()
    {
        VFX::RibbonSettings& rs = g_Settings.ribbon;
        ImGui::Checkbox("Ribbons on", &rs.enabled);
        if (!g_PS)
        {
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.4f, 1.0f), "vfxRibbonPS.cso missing: rebuild");
        }
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderFloat("##ribbonBright", &rs.brightness, 0.0f, 3.0f, "Brightness %.2f");
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderFloat("##ribbonScroll", &rs.scrollSpeed, 0.0f, 3.0f, "Flames / arcs speed %.2f");
        ImGui::TextDisabled("Colour per element (dark and white-hot are made from it):");
        for (int look = 0; look < VFX::LookCount; look++)
        {
            ImGui::PushID(look);
            ImGui::SetNextItemWidth(170.0f);
            ImGui::ColorEdit3(VFX::LookName(look), rs.color[look], ImGuiColorEditFlags_NoInputs);
            ImGui::SameLine(110.0f);
            char label[32];
            snprintf(label, sizeof(label), "Preview##%d", look);
            if (ImGui::SmallButton(label))
            {
                Player* player = Manager::GetGameObj<Player>();
                Preview& p = g_Preview[look];
                if (player && !p.h)
                {
                    const Vector3& pos = player->GetPosition();
                    p.h = VFX::RibbonStart(look, rs.boltWidth * 1.3f, rs.boltLife * 1.5f);
                    p.t = 0.0f;
                    p.x = pos.x;
                    p.z = pos.z;
                    p.angle = player->GetAttackAngle() + (look - 2.5f) * 0.18f;
                }
            }
            ImGui::PopID();
        }
        ImGui::Checkbox("Bolt trails", &rs.bolts);
        ImGui::SameLine(170.0f);
        ImGui::SetNextItemWidth(90.0f);
        ImGui::SliderFloat("##boltW", &rs.boltWidth, 0.05f, 0.6f, "w %.2f");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderFloat("##boltL", &rs.boltLife, 0.05f, 0.8f, "life %.2f");
        ImGui::Checkbox("Sword Wave trails", &rs.waves);
        ImGui::SameLine(170.0f);
        ImGui::SetNextItemWidth(90.0f);
        ImGui::SliderFloat("##waveW", &rs.waveWidth, 0.1f, 1.2f, "w %.2f");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderFloat("##waveL", &rs.waveLife, 0.05f, 0.8f, "life %.2f");
    }
}

// ---- static API (VFX.h) ---------------------------------------------------------------------

int VFX::RibbonStart(int look, float width, float life, float brightness)
{
    if (!g_Settings.ribbon.enabled)
        return 0;
    return RibbonNew(look, life, true, width, brightness);
}

void VFX::RibbonPoint(int ribbon, float x, float y, float z)
{
    const XMFLOAT3 p(x, y, z);
    RibbonEdge(ribbon, p, p, g_Clock);
}

void VFX::RibbonHead(int ribbon, float x, float y, float z)
{
    if (Ribbon* r = Owned(ribbon))
    {
        r->hasHead = true;
        r->headPos = XMFLOAT3(x, y, z);
    }
}

void VFX::RibbonStop(int ribbon)
{
    RibbonRelease(ribbon);
}

int VFX::BoltTrail(uint32_t rgb)
{
    const RibbonSettings& rs = g_Settings.ribbon;
    if (!rs.bolts)
        return 0;
    return RibbonStart(LookForColor(rgb), rs.boltWidth, rs.boltLife, 1.0f);
}

int VFX::WaveTrail()
{
    const RibbonSettings& rs = g_Settings.ribbon;
    if (!rs.waves)
        return 0;
    Player* player = Manager::GetGameObj<Player>();
    const int look = player ? LookFor(player->GetWeaponDef().elem) : LookSteel;
    return RibbonStart(look, rs.waveWidth, rs.waveLife, 1.2f);
}
