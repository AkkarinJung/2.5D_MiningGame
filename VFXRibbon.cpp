// VFXRibbon.cpp: ribbons (trails) coloured by vfxRibbonPS in a look per element. Each point
// gives an inner and an outer edge (the sword trail: hilt side and tip). Points live life
// seconds, are smoothed with Catmull-Rom when drawn, and fade by age (u). A pool of 48
// ribbons with handles (index + generation), so a stale handle does nothing.
// The crescents in VFXSword.cpp use the same shader through RibbonBegin / RibbonMaterial.

#include "VFXInternal.h"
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
        XMFLOAT3 a, b;                  // inner edge (v 0), outer edge (v 1)
        float time;
        int strip;
    };

    struct Ribbon
    {
        Pt p[kPoints];
        int head = 0, count = 0, strip = 0, gen = 0;
        bool used = false, owned = false;
        int look = 0;
        float life = 0.2f, brightness = 1.0f;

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
    Sample g_In[kPoints];
    Sample g_Dense[kPoints * kSubdiv + 1];

    XMFLOAT3 CatmullRom(const XMFLOAT3& p0, const XMFLOAT3& p1, const XMFLOAT3& p2, const XMFLOAT3& p3, float t)
    {
        XMFLOAT3 out;
        XMStoreFloat3(&out, XMVectorCatmullRom(XMLoadFloat3(&p0), XMLoadFloat3(&p1), XMLoadFloat3(&p2), XMLoadFloat3(&p3), t));
        return out;
    }

    // One strip of samples (oldest first) -> quads between the two edges
    void EmitStrip(const Ribbon& r, int n, float now)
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
                o.b = CatmullRom(p0.b, p1.b, p2.b, p3.b, k);
                o.time = p1.time + (p2.time - p1.time) * k;
            }
        }
        const float life = std::max(0.02f, r.life);
        const XMFLOAT4 white(1, 1, 1, 1);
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
    }

    // A strip ends where a cut (RibbonCut) started a new one
    void BuildRibbon(const Ribbon& r, float now)
    {
        int n = 0;
        int strip = r.count > 0 ? r.At(0).strip : 0;
        for (int i = 0; i < r.count; i++)
        {
            const Pt& p = r.At(i);
            if (p.strip != strip)
            {
                EmitStrip(r, n, now);
                n = 0;
                strip = p.strip;
            }
            g_In[n++] = { p.a, p.b, p.time };
        }
        EmitStrip(r, n, now);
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
        SafeRelease(g_PS);
        RibbonClear();
    }

    void RibbonClear()
    {
        for (Ribbon& r : g_R)
        {
            r.used = r.owned = false;
            r.count = 0;
        }
    }

    int RibbonNew(int look, float life, float brightness)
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
            r.gen = g_NextGen;
            r.head = r.count = 0;
            r.strip = 1;
            r.look = std::max(0, std::min(look, (int)VFX::LookCount - 1));
            r.life = life;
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
        for (Ribbon& r : g_R)
        {
            if (!r.used)
                continue;
            r.Expire(g_Clock - r.life);
            if (!r.owned && r.count == 0)
                r.used = false;
        }
    }

    void DrawRibbons(const MATERIAL& base)
    {
        if (!g_PS || !On() || !g_Settings.ribbon.enabled)
            return;
        const float now = DrawClock();
        bool begun = false;
        for (const Ribbon& r : g_R)
        {
            if (!r.used || r.count == 0)
                continue;
            if (!begun)
            {
                RibbonBegin(base);
                begun = true;
            }
            RibbonMaterial(base, r.look, r.brightness);
            BuildRibbon(r, now);
            Flush();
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
            if (ImGui::SmallButton("Preview"))
                VFX::TestSwing(look);   // a sword swing in this look
            ImGui::PopID();
        }
    }
}
