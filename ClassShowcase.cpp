// ClassShowcase.cpp - the four heroes in 3D over the class cards (see ClassShowcase.h)

#include "main.h"
#include "renderer.h"
#include "manager.h"
#include "ClassShowcase.h"
#include "animationModel.h"
#include "modelRenderer.h"
#include "ModelCache.h"
#include "CharacterData.h"
#include "ClassData.h"
#include "Lighting.h"
#include "ShadowMap.h"
#include "OptionsMenu.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace
{
    // The clips each hero uses, from its own clip table (CharacterData.h)
    enum ShowClip { kIdle, kPose, kSwing, kShowClipCount };
    const char* const kClipName[kShowClipCount] = { "Idle", "Pose", "Swing" };
    const int kClipSource[kShowClipCount] = { ClipIdle, ClipAttack3, ClipAttack1 };
    // The weapon each hero holds (Warrior, Miner, Mage, Rogue), as on the title screen
    const WeaponMesh kHeroWeapon[4] = { WeaponMesh::Sword, WeaponMesh::Pickaxe, WeaponMesh::Staff, WeaponMesh::Dagger };

    const float kFovDeg = 34.0f;            // vertical field of view
    const float kDistance = 6.0f;           // camera to the row of heroes (along z)
    const float kPedestalR = 0.42f, kPedestalH = 0.22f;     // in hero heights
    const float kBlendTime = 0.2f;          // seconds of crossfade between clips

    bool ReadFile(const char* path, std::vector<char>& out)
    {
        FILE* f = nullptr;
        if (fopen_s(&f, path, "rb") != 0 || !f)
            return false;
        fseek(f, 0, SEEK_END);
        const long size = ftell(f);
        fseek(f, 0, SEEK_SET);
        out.resize(size > 0 ? (size_t)size : 0);
        const bool ok = size > 0 && fread(out.data(), 1, (size_t)size, f) == (size_t)size;
        fclose(f);
        return ok;
    }

    MATERIAL Material(float r, float g, float b, float er = 0.0f, float eg = 0.0f, float eb = 0.0f)
    {
        MATERIAL m{};
        m.Diffuse = m.Ambient = XMFLOAT4(r, g, b, 1.0f);
        m.Emission = XMFLOAT4(er, eg, eb, 0.0f);
        m.TextureEnable = FALSE;
        return m;
    }

    // A closed cylinder: radius r, from y0 to y1, as a triangle list. Each triangle's winding is
    // set from the normal it should have (D3D's front faces are clockwise: for clockwise a, b, c
    // the outward normal is cross(b - a, c - a)), so no face is drawn inside out.
    // caps = false leaves the ends open (a band). centreTone < 0: the top cap is one shade; else its
    // centre vertex has this shade, fading out to the rim (a soft contact shadow baked into the
    // vertex colours, so the heroes need no shadow pass).
    void AddCylinder(std::vector<VERTEX_3D>& out, float r, float y0, float y1, int sides, float shade,
                     bool caps = true, float centreTone = -1.0f)
    {
        auto tri = [&](XMFLOAT3 a, XMFLOAT3 b, XMFLOAT3 c, XMFLOAT3 n, float tone, float toneA)
        {
            const XMVECTOR va = XMLoadFloat3(&a), vb = XMLoadFloat3(&b), vc = XMLoadFloat3(&c);
            if (XMVectorGetX(XMVector3Dot(XMVector3Cross(vb - va, vc - va), XMLoadFloat3(&n))) < 0.0f)
                std::swap(b, c);
            const XMFLOAT3 p[3] = { a, b, c };
            for (int k = 0; k < 3; k++)
            {
                const float s = k == 0 ? toneA : tone;      // a stays first: the cap's centre
                VERTEX_3D v{};
                v.Position = p[k];
                v.Normal = n;
                v.Diffuse = XMFLOAT4(s, s, s, 1.0f);
                out.push_back(v);
            }
        };
        for (int i = 0; i < sides; i++)
        {
            const float a0 = XM_2PI * i / sides, a1 = XM_2PI * (i + 1) / sides, am = (a0 + a1) * 0.5f;
            const XMFLOAT3 b0(r * cosf(a0), y0, r * sinf(a0)), b1(r * cosf(a1), y0, r * sinf(a1));
            const XMFLOAT3 t0(r * cosf(a0), y1, r * sinf(a0)), t1(r * cosf(a1), y1, r * sinf(a1));
            const XMFLOAT3 side(cosf(am), 0.0f, sinf(am));
            const float tone = shade * (0.9f + 0.05f * (i % 3));        // a little variation per face
            tri(b0, t0, t1, side, tone, tone);
            tri(b0, t1, b1, side, tone, tone);
            if (!caps)
                continue;
            tri(XMFLOAT3(0.0f, y1, 0.0f), t0, t1, XMFLOAT3(0.0f, 1.0f, 0.0f), shade, centreTone >= 0.0f ? centreTone : shade);
            tri(XMFLOAT3(0.0f, y0, 0.0f), b0, b1, XMFLOAT3(0.0f, -1.0f, 0.0f), shade, shade);
        }
    }

    ID3D11Buffer* MakeVB(const std::vector<VERTEX_3D>& v)
    {
        if (v.empty())
            return nullptr;
        D3D11_BUFFER_DESC bd{};
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.ByteWidth = (UINT)(sizeof(VERTEX_3D) * v.size());
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA sd{};
        sd.pSysMem = v.data();
        ID3D11Buffer* vb = nullptr;
        Renderer::GetDevice()->CreateBuffer(&bd, &sd, &vb);
        return vb;
    }

    float Smooth(float t) { t = std::max(0.0f, std::min(1.0f, t)); return t * t * (3.0f - 2.0f * t); }
}

void ClassShowcase::LoadAssets()
{
    for (int h = 0; h < kHeroes; h++)
    {
        const CharacterDef& ch = CharacterTable()[h];
        ModelCache::Preload(ch.model, ModelCache::kModelFlags);
        for (int k = 0; k < kShowClipCount; k++)
            ModelCache::Preload(ch.clips[kClipSource[k]].file, ModelCache::kAnimationFlags);
        ModelCache::PreloadTextures(ch.model);
    }
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);      // the weapon OBJ textures load through WIC
    for (int h = 0; h < kHeroes; h++)
        if (const char* file = WeaponMeshTable()[(int)kHeroWeapon[h]].file)
            ModelRenderer::Preload(file, false);
    CoUninitialize();
}

void ClassShowcase::Init()
{
    m_Layer = 1;
    m_Fov = XMConvertToRadians(kFovDeg);

    // ---- the look of this screen: a dim stone room lit by a soft sun from the front-left and a
    // coloured light on each hero. Saved and put back in Uninit. No shadow passes: the four
    // skinned heroes would be drawn once more into the shadow map every frame; a soft contact
    // shadow is baked into each pedestal top instead.
    m_SavedLighting = Lighting::GetSettings();
    m_SavedShadow = ShadowMap::GetSettings();
    float* clear = Renderer::GetClearColor();
    for (int i = 0; i < 4; i++)
        m_SavedClear[i] = clear[i];
    Lighting::ApplyFloorPreset(0);          // the sun light with its shadow map, no fog of war
    Lighting::Settings& l = Lighting::GetSettings();
    const float ambient[3] = { 0.16f, 0.15f, 0.19f }, back[3] = { 0.035f, 0.03f, 0.045f };
    for (int i = 0; i < 3; i++)
    {
        l.townAmbient[i] = ambient[i];
        l.townFogColor[i] = back[i];        // also the background colour
    }
    l.fog = false;
    l.enabled = true;
    ShadowMap::Settings& s = ShadowMap::GetSettings();
    const float sunDir[3] = { 5.0f, -14.0f, 9.0f }, sunColor[3] = { 1.0f, 0.9f, 0.76f };
    for (int i = 0; i < 3; i++)
    {
        s.sunDir[i] = sunDir[i];
        s.sunColor[i] = sunColor[i];
    }
    s.sunIntensity = 1.3f;
    s.sunShadowedAmbient = 0.7f;
    s.allShadows = false;                   // no sun or lamp shadow passes on this screen
    s.boxHalfSize = 6.0f;

    // ---- shaders and states, as the player's (each extra part is skipped if its file is missing)
    ID3D11Device* device = Renderer::GetDevice();
    Renderer::CreateVertexShader(&m_LitVS, &m_LitLayout, "shader\\pointLitVS.cso");
    Renderer::CreatePixelShader(&m_LitPS, "shader\\pointLitPS.cso");
    std::vector<char> code;
    if (ReadFile("shader\\characterPS.cso", code))
        device->CreatePixelShader(code.data(), code.size(), nullptr, &m_CharacterPS);
    if (ReadFile("shader\\flatColorPS.cso", code))
        device->CreatePixelShader(code.data(), code.size(), nullptr, &m_FlatPS);
    if (ReadFile("shader\\skinnedOutlineVS.cso", code))
        device->CreateVertexShader(code.data(), code.size(), nullptr, &m_OutlineVS);
    if (ReadFile("shader\\staticOutlineVS.cso", code))
        device->CreateVertexShader(code.data(), code.size(), nullptr, &m_StaticOutlineVS);
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = sizeof(float) * 20;      // CharacterBuffer: 5 float4
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    device->CreateBuffer(&bd, nullptr, &m_CharacterBuffer);
    D3D11_RASTERIZER_DESC rs{};
    rs.FillMode = D3D11_FILL_SOLID;
    rs.CullMode = D3D11_CULL_FRONT;         // the outline: the inside of the pushed-out hull
    rs.DepthClipEnable = TRUE;
    device->CreateRasterizerState(&rs, &m_CullFront);

    // ---- the pedestal (unit hero height; scaled with the hero): a stone drum and a thin ring
    {
        std::vector<VERTEX_3D> v;
        AddCylinder(v, kPedestalR, -kPedestalH, 0.0f, 20, 1.0f, true, 0.3f);   // dark under the feet
        AddCylinder(v, kPedestalR * 1.12f, -kPedestalH - 0.06f, -kPedestalH + 0.02f, 20, 0.85f);  // a wider foot
        m_PedestalCount = (UINT)v.size();
        m_PedestalVB = MakeVB(v);
        std::vector<VERTEX_3D> r;
        AddCylinder(r, kPedestalR * 1.03f, -0.035f, 0.004f, 28, 1.0f, false);  // an open band round the rim
        m_RingCount = (UINT)r.size();
        m_RingVB = MakeVB(r);
    }

    // ---- the heroes: each class's model and clips, and its weapon
    for (int h = 0; h < kHeroes; h++)
    {
        const CharacterDef& ch = CharacterTable()[h];
        Hero& hero = m_Heroes[h];
        AnimationModel* model = new AnimationModel(this);   // not a component: drawn here
        model->Init();
        // no SetHair: the hair keeps its modelled shape here (four heroes, no hair physics)
        model->Load(ch.model);
        model->SetRootPitch(ch.rootPitch);
        model->SetTargetHeight(ch.height);
        for (int k = 0; k < kShowClipCount; k++)
        {
            model->LoadAnimation(ch.clips[kClipSource[k]].file, kClipName[k]);
            model->SetLoop(kClipName[k], k == kIdle);
        }
        hero.model = model;
        if (const char* file = WeaponMeshTable()[(int)kHeroWeapon[h]].file)
        {
            hero.weapon = new ModelRenderer(this);
            hero.weapon->Load(file, false);
        }
        hero.timeA = hero.timeB = 0.37f * h;        // not all in step
    }
    SetLayout(SCREEN_WIDTH * 0.1f, SCREEN_WIDTH * 0.8f, SCREEN_HEIGHT * 0.45f);
}

void ClassShowcase::Uninit()
{
    auto release = [](auto*& p) { if (p) { p->Release(); p = nullptr; } };
    for (Hero& h : m_Heroes)
    {
        delete h.weapon;            // the mesh stays in ModelRenderer's pool
        h.weapon = nullptr;
        if (h.model)
        {
            h.model->Uninit();
            delete h.model;
            h.model = nullptr;
        }
    }
    release(m_LitVS);
    release(m_LitLayout);
    release(m_LitPS);
    release(m_CharacterPS);
    release(m_FlatPS);
    release(m_OutlineVS);
    release(m_StaticOutlineVS);
    release(m_CharacterBuffer);
    release(m_CullFront);
    release(m_PedestalVB);
    release(m_RingVB);

    Lighting::GetSettings() = m_SavedLighting;
    ShadowMap::GetSettings() = m_SavedShadow;
    float* clear = Renderer::GetClearColor();
    for (int i = 0; i < 4; i++)
        clear[i] = m_SavedClear[i];
    ApplyOptions();         // keep what was changed in Options on this screen (brightness, quality, shadows)
}

// The camera and the row are fitted to the cards: the feet stand on a line just above the card
// window's top, the heads come near the top of the screen, and hero i is centred over column i.
// The camera looks straight down +z from (0, m_EyeY, -kDistance); the heroes stand at z = 0.
void ClassShowcase::SetLayout(float left, float width, float top)
{
    m_Left = left;
    m_Width = std::max(1.0f, width);
    m_Top = top;
    const float w = (float)SCREEN_WIDTH, hgt = (float)std::max(1, (int)SCREEN_HEIGHT);
    const float tanY = tanf(m_Fov * 0.5f), tanX = tanY * w / hgt;
    const float feetPx = std::max(hgt * 0.2f, top - hgt * 0.035f);      // pedestal tops
    const float headPx = hgt * 0.05f;
    const float ndcFeet = 1.0f - 2.0f * feetPx / hgt, ndcHead = 1.0f - 2.0f * headPx / hgt;
    // world height between the two lines at the heroes' distance; the hero fills 80% of it
    const float span = (ndcHead - ndcFeet) * tanY * kDistance;
    m_EyeY = -ndcFeet * tanY * kDistance;           // puts y = 0 (the feet) on the feet line
    const float colW = m_Width / kHeroes;
    m_Scale = std::max(0.2f, std::min(span * 0.8f, colW / w * 2.0f * tanX * kDistance * 1.4f));
    for (int i = 0; i < kHeroes; i++)
    {
        const float px = left + colW * (i + 0.5f);
        m_Heroes[i].x = (2.0f * px / w - 1.0f) * tanX * kDistance;
    }
}

int ClassShowcase::HeroAt(float x, float y) const
{
    if (y > m_Top || y < 0.0f)
        return -1;
    const int i = (int)floorf((x - m_Left) / (m_Width / kHeroes));
    return (i >= 0 && i < kHeroes) ? i : -1;
}

void ClassShowcase::Play(int i, int clip)
{
    Hero& h = m_Heroes[i];
    if (h.clipB == clip && clip == kIdle)
        return;
    const ClipFile& c = CharacterTable()[i].clips[kClipSource[clip]];
    h.clipA = h.clipB;
    h.timeA = h.timeB;
    h.clipB = clip;
    h.timeB = c.loop ? 0.0f : c.start;      // one-shot clips start where the move starts (seconds)
    h.blend = 0.0f;
}

void ClassShowcase::Update()
{
    const float dt = 1.0f / 60.0f;
    m_Clock += dt;
    for (int i = 0; i < kHeroes; i++)
    {
        Hero& h = m_Heroes[i];
        const ClipFile* clips = CharacterTable()[i].clips;
        const bool hover = i == m_Hover, chosen = i == m_Chosen;
        // the hero you point at plays its flourish (once each time you point at it); the chosen one swings
        if (chosen && h.clipB != kSwing)
            Play(i, kSwing);
        else if (!chosen && hover && m_LastHover != i)
            Play(i, kPose);
        // back to idle once a one-shot clip has played out
        if (h.clipB != kIdle && !chosen)
        {
            const float end = clips[kClipSource[h.clipB]].end + 0.4f;
            if (h.timeB > end)
                Play(i, kIdle);
        }
        h.timeA += dt;
        h.timeB += dt;
        h.blend = std::min(1.0f, h.blend + dt / kBlendTime);
        h.glow += ((hover || chosen ? 1.0f : 0.0f) - h.glow) * std::min(1.0f, dt * 8.0f);
        // facing: the one you point at looks straight at you; the others turn a little toward the
        // middle, with a slow sway so they never stand perfectly still
        const float inward = h.x > 0.05f ? 0.38f : h.x < -0.05f ? -0.38f : 0.0f;
        const float want = XM_PI + (hover || chosen ? 0.0f : inward + 0.08f * sinf(m_Clock * 0.6f + i * 1.7f));
        h.yaw += (want - h.yaw) * std::min(1.0f, dt * 5.0f);

        // a light in front of each hero in its class colour, brighter on the one you point at
        const uint32_t rgb = CharacterTable()[i].color;
        Lighting::AddLight(h.x, 1.4f * m_Scale, -0.9f * m_Scale, 2.6f * m_Scale, rgb, 0.45f + 1.1f * h.glow);
    }
    m_LastHover = m_Hover;
    // a warm key light from the front-left over the whole row
    Lighting::AddLight(-2.0f, 3.0f, -3.0f, 9.0f, 1.0f, 0.85f, 0.65f, 0.9f);
    Lighting::SetFocus(0.0f, 0.0f);         // the lights are picked around the row's centre
}

XMMATRIX ClassShowcase::HeroMatrix(int i) const
{
    const Hero& h = m_Heroes[i];
    return XMMatrixScaling(m_Scale, m_Scale, m_Scale) * XMMatrixRotationY(h.yaw) * XMMatrixTranslation(h.x, 0.0f, 0.0f);
}

// The weapon in the right hand, as Player::WeaponMatrix / TitleStage::SwordMatrix
bool ClassShowcase::WeaponMatrix(int i, XMMATRIX& out) const
{
    const Hero& h = m_Heroes[i];
    if (!h.model || !h.weapon)
        return false;
    const WeaponMeshDef& wm = WeaponMeshTable()[(int)kHeroWeapon[i]];
    const CharacterDef& ch = CharacterTable()[i];
    XMMATRIX socket;
    if (!h.model->GetBoneMatrix(ch.rightHand, socket))
        return false;
    const XMMATRIX flip = ch.reverseGrip ? XMMatrixRotationX(XM_PI) : XMMatrixIdentity();
    out = XMMatrixTranslation(-wm.grip[0], -wm.grip[1], -wm.grip[2]) * flip *
          XMMatrixScaling(wm.length, wm.length, wm.length) *
          XMMatrixRotationRollPitchYaw(XMConvertToRadians(wm.right[0]), XMConvertToRadians(wm.right[1]), XMConvertToRadians(wm.right[2])) *
          IdleWeaponTurn(ch, h.idlePose) *       // standing still: the idle clip's hold
          XMMatrixTranslation(ch.rightGrip[0], ch.rightGrip[1], ch.rightGrip[2]) * socket * HeroMatrix(i);
    return true;
}

void ClassShowcase::SetCamera() const
{
    const float aspect = (float)SCREEN_WIDTH / std::max(1, (int)SCREEN_HEIGHT);
    Renderer::SetProjectionMatrix(XMMatrixPerspectiveFovLH(m_Fov, aspect, 0.1f, 50.0f));
    Renderer::SetViewMatrix(XMMatrixLookToLH(XMVectorSet(0.0f, m_EyeY, -kDistance, 1.0f),
        XMVectorSet(0.0f, 0.0f, 1.0f, 0.0f), XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f)));
    Renderer::SetCameraPosition(Vector3(0.0f, m_EyeY, -kDistance));
}

// b9 for characterPS / the outline shaders, as Player::UploadCharacterBuffer: a rim light in the
// class colour that brightens on the hero you point at
void ClassShowcase::UploadCharacterBuffer(int i, const float flat[4])
{
    if (!m_CharacterBuffer)
        return;
    const CharacterSettings& cs = GetCharacterSettings();
    const uint32_t rgb = CharacterTable()[i].color;
    const float r = ((rgb >> 16) & 0xff) / 255.0f, g = ((rgb >> 8) & 0xff) / 255.0f, b = (rgb & 0xff) / 255.0f;
    const float rim = (cs.rim ? cs.rimStrength : 0.4f) * (0.35f + 0.9f * m_Heroes[i].glow);
    const float data[20] =
    {
        r * rim, g * rim, b * rim, cs.rimPower,                 // RimColor
        cs.minLight, cs.minLight, cs.minLight * 1.05f, 0.0f,    // CharLight
        flat[0], flat[1], flat[2], flat[3],                     // FlatColor
        cs.outlineWidth, 0.0f, 0.0f, 0.0f,                      // OutlineParams
        cs.toonBands, cs.toonSoftness, cs.toon ? 1.0f : 0.0f, 0.0f,     // ToonParams
    };
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ctx->UpdateSubresource(m_CharacterBuffer, 0, nullptr, data, 0, 0);
    ctx->PSSetConstantBuffers(9, 1, &m_CharacterBuffer);
    ctx->VSSetConstantBuffers(9, 1, &m_CharacterBuffer);
}

// One hero, as TitleStage::DrawHero: the skinned model with toon shading and an inverted-hull
// outline, then its weapon. Shadow pass: depth only.
void ClassShowcase::DrawHero(int i, bool shadowPass)
{
    Hero& h = m_Heroes[i];
    if (!h.model)
        return;
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ctx->IASetInputLayout(m_LitLayout);
    ctx->VSSetShader(m_LitVS, nullptr, 0);
    Renderer::SetWorldMatrix(HeroMatrix(i));
    XMMATRIX weapon;
    const bool hasWeapon = WeaponMatrix(i, weapon);

    if (shadowPass)
    {
        ctx->PSSetShader(nullptr, nullptr, 0);
        h.model->SetUntextured(true);
        h.model->Draw();
        h.model->SetUntextured(false);
        if (hasWeapon)
        {
            ctx->IASetInputLayout(m_LitLayout);         // the skinned model switched these
            ctx->VSSetShader(m_LitVS, nullptr, 0);
            Renderer::SetWorldMatrix(weapon);
            h.weapon->Draw();
        }
        return;
    }

    const float outline[4] = { 0.05f, 0.035f, 0.04f, 1.0f };
    UploadCharacterBuffer(i, outline);
    ID3D11PixelShader* ps = m_CharacterPS ? m_CharacterPS : m_LitPS;
    ctx->PSSetShader(ps, nullptr, 0);
    h.model->SetEmission(0.0f, 0.0f, 0.0f);
    h.model->Draw();
    const bool outlines = GetCharacterSettings().outline && m_FlatPS && m_CullFront;
    if (outlines && m_OutlineVS && h.model->UsesGpu())
    {
        ID3D11RasterizerState* saved = nullptr;
        ctx->RSGetState(&saved);
        ctx->RSSetState(Renderer::Raster(m_CullFront));
        ctx->PSSetShader(m_FlatPS, nullptr, 0);
        h.model->SetSkinShaderOverride(m_OutlineVS);
        h.model->SetUntextured(true);
        h.model->Draw();
        h.model->SetUntextured(false);
        h.model->SetSkinShaderOverride(nullptr);
        ctx->RSSetState(saved);
        if (saved)
            saved->Release();
    }
    if (hasWeapon)
    {
        ctx->IASetInputLayout(m_LitLayout);
        ctx->VSSetShader(m_LitVS, nullptr, 0);
        ctx->PSSetShader(ps, nullptr, 0);
        Renderer::SetWorldMatrix(weapon);
        h.weapon->Draw();
        if (outlines && m_StaticOutlineVS)
        {
            ID3D11RasterizerState* saved = nullptr;
            ctx->RSGetState(&saved);
            ctx->RSSetState(Renderer::Raster(m_CullFront));
            ctx->VSSetShader(m_StaticOutlineVS, nullptr, 0);
            ctx->PSSetShader(m_FlatPS, nullptr, 0);
            h.weapon->Draw();
            ctx->RSSetState(saved);
            if (saved)
                saved->Release();
        }
    }
}

// The pedestals: stone drums under the heroes, with a ring round the top that glows in the class
// colour (faint, bright on the hero you point at)
void ClassShowcase::DrawPedestals(bool shadowPass)
{
    if (!m_PedestalVB)
        return;
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    UINT stride = sizeof(VERTEX_3D), offset = 0;
    ctx->IASetInputLayout(m_LitLayout);
    ctx->VSSetShader(m_LitVS, nullptr, 0);
    ctx->PSSetShader(shadowPass ? nullptr : m_LitPS, nullptr, 0);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    for (int i = 0; i < kHeroes; i++)
    {
        const XMMATRIX world = XMMatrixScaling(m_Scale, m_Scale, m_Scale) * XMMatrixTranslation(m_Heroes[i].x, 0.0f, 0.0f);
        Renderer::SetWorldMatrix(world);
        if (!shadowPass)
            Renderer::SetMaterial(Material(0.36f, 0.34f, 0.35f));
        ctx->IASetVertexBuffers(0, 1, &m_PedestalVB, &stride, &offset);
        ctx->Draw(m_PedestalCount, 0);
        if (shadowPass || !m_RingVB)
            continue;
        const uint32_t rgb = CharacterTable()[i].color;
        const float r = ((rgb >> 16) & 0xff) / 255.0f, g = ((rgb >> 8) & 0xff) / 255.0f, b = (rgb & 0xff) / 255.0f;
        const float e = 0.25f + 1.6f * m_Heroes[i].glow;
        Renderer::SetMaterial(Material(r * 0.3f, g * 0.3f, b * 0.3f, r * e, g * e, b * e));
        ctx->IASetVertexBuffers(0, 1, &m_RingVB, &stride, &offset);
        ctx->Draw(m_RingCount, 0);
    }
}

// Pose the heroes for this frame. The clips are moved on by the part of an update that has passed,
// so they play smoothly at any frame rate. The hero you point at (or chose) is posed every frame;
// the others, only idling, take turns: half of them each frame (bones on the CPU halved; the
// skinning itself runs on the GPU).
void ClassShowcase::Pose()
{
    m_PoseFrame++;
    const float between = Manager::GetRenderAlpha() / 60.0f;
    for (int i = 0; i < kHeroes; i++)
    {
        Hero& h = m_Heroes[i];
        if (!h.model)
            continue;
        const bool active = i == m_Hover || i == m_Chosen || h.clipB != kIdle || h.blend < 1.0f;
        if (!active && h.posed && ((m_PoseFrame + i) & 1))
            continue;                       // keeps last frame's pose
        h.posed = true;
        const float blend = Smooth(h.blend + between / kBlendTime);
        h.model->Update(kClipName[h.clipA], (h.timeA + between) * 60.0f, kClipName[h.clipB], (h.timeB + between) * 60.0f, blend);
        h.idlePose = (h.clipA == kIdle ? 1.0f - blend : 0.0f) + (h.clipB == kIdle ? blend : 0.0f);
    }
}

void ClassShowcase::Draw()
{
    Pose();
    SetCamera();
    DrawPedestals(false);
    for (int i = 0; i < kHeroes; i++)
        DrawHero(i, false);
    Renderer::SetMaterial(Material(1.0f, 1.0f, 1.0f));
}

// No shadow passes on this screen (Init turns them off); kept for the Options "Shadows" case
// where something turns them back on: the pedestals only, never the skinned heroes.
void ClassShowcase::DrawShadow()
{
    DrawPedestals(true);
}
