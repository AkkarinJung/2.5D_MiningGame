// Pickups.cpp
// Pool update (pop-up arc with gravity 14, bounce off walls and blocks at x -0.4, stop on
// landing, magnet pull within 1.7 tiles, collect within 0.45), and drawing as lit, camera-
// facing 8x8 sprites. Grey sprites (ore chunk, gel, fang) are tinted with the material colour.

#include "main.h"
#include "renderer.h"
#include "manager.h"
#include "Camera.h"
#include "Player.h"
#include "TileMap.h"
#include "Lighting.h"
#include "Pickups.h"
#include "Culling.h"
#include "SpriteAtlas.h"
#include <algorithm>
#include <utility>
#include "GameState.h"
#include "Juice.h"
#include "DebugUI.h"
#include "Text.h"
#include "Util.h"
#include "modelRenderer.h"
#include <io.h>
#include "imgui/imgui.h"
#include "imgui/imgui_impl_dx11.h"
#include <cmath>
#include <cstdio>
#include <algorithm>

namespace
{
    Pickups::Settings g_Settings;

    // 8x8 sprites, feet on the bottom row. Grey ones (w/l/d) get the material colour as a tint.
    const SpriteDef kChunkSprite =
    {
        { "........", "........", "........", "...wl...", "..wlll..", ".wllldd.", ".lllddd.", "..dddd.." },
        { { 'w', 0xffffff }, { 'l', 0xc8c8c8 }, { 'd', 0x8c8c8c }, { 0, 0 } }
    };
    const SpriteDef kGelSprite =
    {
        { "........", "........", "........", "...ww...", "..wwlw..", ".wlllll.", ".llllll.", "..dddd.." },
        { { 'w', 0xffffff }, { 'l', 0xc8c8c8 }, { 'd', 0x8c8c8c }, { 0, 0 } }
    };
    const SpriteDef kFangSprite =
    {
        { "........", "........", "....w...", "...wl...", "...wl...", "..wll...", "..lld...", ".ddd...." },
        { { 'w', 0xffffff }, { 'l', 0xc8c8c8 }, { 'd', 0x8c8c8c }, { 0, 0 } }
    };
    const SpriteDef kBombSprite =
    {
        { "........", "......f.", ".....k..", "..kkkk..", ".kwkkkk.", ".kkkkkk.", ".kkkkkk.", "..kkkk.." },
        { { 'k', 0x3a3a44 }, { 'w', 0x8a8a9a }, { 'f', 0xffcc44 }, { 0, 0 } }
    };
    const SpriteDef kTorchSprite =
    {
        { "...f....", "..fyf...", "..fff...", "...b....", "...b....", "...b....", "...b....", "...b...." },
        { { 'f', 0xff8a30 }, { 'y', 0xffe080 }, { 'b', 0x7a5030 }, { 0, 0 } }
    };

    // Atlas order: chunk, potion, gel, fang, bomb, torch
    const SpriteDef* const kSprites[] = { &kChunkSprite, &kPotionSprite, &kGelSprite, &kFangSprite, &kBombSprite, &kTorchSprite };

    int SpriteFor(MatId id)
    {
        switch (id)
        {
        case MatId::Potion: return 1;
        case MatId::Gel:    return 2;
        case MatId::Fang:   return 3;
        case MatId::Bomb:   return 4;
        case MatId::Torch:  return 5;
        default:            return 0;       // stone, metals, crystal, core: tinted chunk
        }
    }

    bool Tinted(MatId id)
    {
        const int s = SpriteFor(id);
        return s == 0 || s == 2 || s == 3;
    }

    float SpriteHeight(MatId id)
    {
        return (id == MatId::Potion || id == MatId::Torch) ? 0.55f : 0.42f;
    }

    // The potion's 3D model: a labelled bottle from the dungeon kit (0.89 kit units tall)
    const char* kPotionModel = "asset\\model\\Dungeon\\obj\\bottle_A_labeled_brown.obj";
    const float kPotionModelHeight = 0.89f;

}

Pickups::Settings& Pickups::GetSettings() { return g_Settings; }

// ---------------------------------------------------------------- UI icons

namespace
{
    ID3D11ShaderResourceView* s_IconAtlas = nullptr;   // the live Pickups' atlas (set in Init)

    // ImGui draw callback: sample the next images with the nearest-pixel filter (pixel art stays sharp)
    void UseNearestSampler(const ImDrawList*, const ImDrawCmd*)
    {
        ImGui_ImplDX11_RenderState* rs = (ImGui_ImplDX11_RenderState*)ImGui::GetPlatformIO().Renderer_RenderState;
        if (rs && rs->SamplerNearest)
            rs->DeviceContext->PSSetSamplers(0, 1, &rs->SamplerNearest);
    }
}

bool Pickups::DrawIcon(ImDrawList* draw, MatId id, float x0, float y0, float x1, float y1)
{
    if (!draw || !s_IconAtlas)
        return false;

    // A square, centred in the box
    const float side = std::min(x1 - x0, y1 - y0);
    if (side <= 0.0f)
        return false;
    const float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f;
    const ImVec2 p0(cx - side * 0.5f, cy - side * 0.5f), p1(cx + side * 0.5f, cy + side * 0.5f);

    // Sprite k of the atlas (same small inset as SpriteAtlas::CreateQuad)
    const int k = SpriteFor(id);
    const float atlasW = 8.0f * kSpriteCount;
    const ImVec2 uv0((k * 8 + 0.01f) / atlasW, 0.0f), uv1(((k + 1) * 8 - 0.01f) / atlasW, 1.0f);

    ImU32 tint = IM_COL32(255, 255, 255, 255);
    if (Tinted(id))
    {
        const uint32_t c = kMat[(int)id].color;
        tint = IM_COL32((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF, 255);
    }

    draw->AddCallback(UseNearestSampler, nullptr);
    draw->AddImage((ImTextureID)(intptr_t)s_IconAtlas, p0, p1, uv0, uv1, tint);
    draw->AddCallback(ImDrawCallback_ResetRenderState, nullptr);   // back to ImGui's own sampler
    return true;
}

void Pickups::Init()
{
    m_Layer = 1;
    m_Rng.seed(std::random_device{}());

    Renderer::CreateVertexShader(&m_VS, &m_Layout, "shader\\pointLitVS.cso");
    Renderer::CreatePixelShader(&m_PS, "shader\\pointLitPS.cso");
    Renderer::CreatePixelShader(&m_ShadowPS, "shader\\shadowAlphaPS.cso");

    m_Atlas = SpriteAtlas::Build(kSprites, kSpriteCount);
    for (int k = 0; k < kSpriteCount; k++)
        m_QuadVB[k] = SpriteAtlas::CreateQuad(k, kSpriteCount);
    m_PointSampler = SpriteAtlas::CreatePointSampler();
    s_IconAtlas = m_Atlas;                  // UI icons (DrawIcon)

    if (_access(kPotionModel, 0) == 0)      // the loader asserts on a missing file: check first
    {
        m_PotionModel = new ModelRenderer(this);    // not a component: drawn by DrawPotions
        m_PotionModel->Load(kPotionModel, false);   // Blender UVs: no U flip
    }
}

bool Pickups::UsePotionModel(MatId id) const
{
    return id == MatId::Potion && m_PotionModel && g_Settings.potion3D;
}

// Lying on the floor, the bottle floats above it and bobs up and down (in the air it just flies)
float Pickups::PotionHover(const Item& item) const
{
    if (!item.onGround)
        return 0.0f;
    return g_Settings.potionHover + sinf(m_Time * 3.0f + item.x * 3.0f) * g_Settings.potionBob;
}

// Shine (every update, after the fog fade): a small warm light on the bottles nearest the player,
// pulsing, and now and then a star glint at each bottle's shoulder. Only kMaxPotionLights bottles
// get a light: the renderer uses the 16 nearest lights, and a pile of potions must not push the
// torches and lamps out.
void Pickups::ShinePotions()
{
    if (!g_Settings.potionShine)
        return;
    const int kMaxPotionLights = 3;
    float px = 0.0f, pz = 0.0f;
    if (Player* player = Manager::GetGameObj<Player>())
    {
        const Vector3 p = player->GetPosition();
        px = p.x;
        pz = p.z;
    }
    // the nearest few bottles in sight (index, distance squared), kept sorted
    std::pair<int, float> lit[kMaxPotionLights];
    int litCount = 0;
    for (int i = 0; i < (int)m_Items.size(); i++)
    {
        const Item& item = m_Items[i];
        if (!item.active || !UsePotionModel(item.id) || item.fade < 0.5f)
            continue;
        const float d2 = (item.x - px) * (item.x - px) + (item.z - pz) * (item.z - pz);
        int at = litCount;
        while (at > 0 && lit[at - 1].second > d2)
            at--;
        if (at >= kMaxPotionLights)
            continue;
        for (int k = std::min(litCount, kMaxPotionLights - 1); k > at; k--)
            lit[k] = lit[k - 1];
        lit[at] = { i, d2 };
        litCount = std::min(litCount + 1, kMaxPotionLights);
    }
    for (int k = 0; k < litCount; k++)
    {
        const Item& item = m_Items[lit[k].first];
        const float pulse = 0.75f + 0.25f * sinf(m_Time * 4.0f + item.x * 5.0f);
        const float y = item.y + PotionHover(item) + g_Settings.potionSize * 0.6f;
        Lighting::AddLight(item.x, y + 0.15f, item.z, 1.6f, 0xffd890, 0.9f * pulse * item.fade);
    }
    for (const Item& item : m_Items)
    {
        if (!item.active || !UsePotionModel(item.id) || item.fade < 0.5f)
            continue;
        const float y = item.y + PotionHover(item) + g_Settings.potionSize * 0.6f;
        // a glint about every 1.6 s per bottle, each bottle at its own moment
        const float phase = fmodf(m_Time + item.x * 0.37f + item.z * 0.61f, 1.6f);
        if (phase < 1.0f / 60.0f && !GamePaused())    // paused, m_Time stands still: no glint every frame
            Juice::Spark(item.x + 0.05f, y + g_Settings.potionSize * 0.25f, item.z, 0xfff2c0, 0.45f);
    }
}

// Potions as the 3D bottle: standing on the floor (bobbing like the sprites) and turning slowly.
// The model sets its own material and texture; fog of war hides it once it fades out of sight.
void Pickups::DrawPotions(bool shadowPass)
{
    for (const Item& item : m_Items)
    {
        if (!item.active || !UsePotionModel(item.id) || item.fade < 0.5f)
            continue;
        const float bob = PotionHover(item);
        const float h = g_Settings.potionSize;
        float bx, by, bz;
        item.blend.At(item.x, item.y, item.z, Manager::GetRenderAlpha(), bx, by, bz);
        if (!Culling::SphereVisible(bx, by + bob + h * 0.5f, bz, h * 0.75f))
            continue;
        const float s = h / kPotionModelHeight;
        // Spins on its own like a dropped item in an action game, with a slight tilt so the light
        // runs over the glass as it turns
        Renderer::SetWorldMatrix(XMMatrixScaling(s, s, s) * XMMatrixRotationZ(0.18f) *
            XMMatrixRotationY(m_Time * g_Settings.potionSpin + item.x * 2.0f) *
            XMMatrixTranslation(bx, by + bob, bz));
        m_PotionModel->Draw();
    }
}

void Pickups::Uninit()
{
    for (ID3D11Buffer*& vb : m_QuadVB)
        SafeRelease(vb);
    SafeRelease(m_Layout);
    SafeRelease(m_VS);
    SafeRelease(m_PS);
    SafeRelease(m_ShadowPS);
    if (s_IconAtlas == m_Atlas)
        s_IconAtlas = nullptr;
    SafeRelease(m_Atlas);
    SafeRelease(m_PointSampler);
    delete m_PotionModel;                   // the mesh stays in ModelRenderer's pool (freed by UnloadAll)
    m_PotionModel = nullptr;
    GameObject::Uninit();
}

// ---------------------------------------------------------------- spawning

Pickups::Item* Pickups::NewItem()
{
    for (Item& item : m_Items)
        if (!item.active)
        {
            item = Item();
            item.active = true;
            return &item;
        }
    return nullptr;                         // pool full: the drop is lost (128 is plenty)
}

void Pickups::Spawn(MatId id, int count, float x, float z)
{
    if (count <= 0)
        return;
    Item* item = NewItem();
    if (!item)
        return;
    const float angle = std::uniform_real_distribution<float>(0.0f, XM_2PI)(m_Rng);
    const float speed = std::uniform_real_distribution<float>(1.0f, 2.2f)(m_Rng);
    item->id = id;
    item->count = count;
    item->x = x;
    item->z = z;
    item->y = 0.3f;
    item->vx = cosf(angle) * speed;
    item->vz = sinf(angle) * speed;
    item->vy = std::uniform_real_distribution<float>(2.6f, 4.0f)(m_Rng);
}

void Pickups::Place(MatId id, int count, float x, float z)
{
    if (count <= 0)
        return;
    Item* item = NewItem();
    if (!item)
        return;
    item->id = id;
    item->count = count;
    item->x = x;
    item->z = z;
    item->onGround = true;
}

void Pickups::DropFromPlayer(MatId id, int count, float x, float z)
{
    if (count <= 0)
        return;
    Item* item = NewItem();
    if (!item)
        return;
    item->id = id;
    item->count = count;
    item->x = x;
    item->z = z;
    item->y = 0.3f;
    item->vy = 2.6f;
    item->waitAway = true;
    item->dropX = x;
    item->dropZ = z;
}

void Pickups::Clear()
{
    for (Item& item : m_Items)
        item.active = false;
}

int Pickups::Count() const
{
    int n = 0;
    for (const Item& item : m_Items)
        if (item.active)
            n++;
    return n;
}

int Pickups::CountOf(MatId id) const
{
    int n = 0;
    for (const Item& item : m_Items)
        if (item.active && item.id == id)
            n += item.count;
    return n;
}

// ---------------------------------------------------------------- update

void Pickups::Collect(Item& item)
{
    Player* player = Manager::GetGameObj<Player>();
    if (!player)
        return;
    const int taken = player->GetBag().Add(item.id, item.count);
    const Vector3 p = player->GetPosition();
    if (taken > 0)
    {
        item.count -= taken;
        if (item.id == MatId::Potion)
            DebugUI::Log("Picked up a red potion. (%d)", player->GetPotions());
        char text[48];
        snprintf(text, sizeof(text), "+%d %s", taken, Tr(kMat[(int)item.id].name));
        Juice::Number(p.x, 1.5f, p.z, text, kMat[(int)item.id].color);
    }
    if (item.count <= 0)
    {
        item.active = false;
        return;
    }
    // Some or all did not fit: leave the rest and try again a little later
    item.retry = g_Settings.retryDelay;
    if (m_BagFullTimer <= 0.0f)
    {
        Juice::Number(p.x, 1.8f, p.z, Tr("Bag full"), 0xe05a4a);
        m_BagFullTimer = g_Settings.bagFullMessageGap;
    }
}

void Pickups::Update()
{
    // Where everything was before this update, for smooth drawing (Blend.h). First, every update.
    for (Item& item : m_Items)
        if (item.active)
            item.blend.Save(item.x, item.y, item.z);

    // Fog-of-war polish: fade in / out of sight (also while paused)
    if (const TileMap* fogMap = Manager::GetGameObj<TileMap>())
    {
        const float speed = Lighting::GetSettings().objectFadeSpeed;
        const float step = speed > 0.0f ? speed / 60.0f : 1.0f;
        for (Item& item : m_Items)
        {
            if (!item.active)
                continue;
            const float target = fogMap->IsVisible((int)floorf(item.x), (int)floorf(item.z)) ? 1.0f : 0.0f;
            item.fade = item.fade < target ? std::min(item.fade + step, target) : std::max(item.fade - step, target);
        }
    }

    ShinePotions();                         // lights are asked for every update, paused or not

    if (GamePaused())
        return;
    const float dt = 1.0f / 60.0f;
    m_Time += dt;
    if (m_BagFullTimer > 0.0f)
        m_BagFullTimer -= dt;

    Player* player = Manager::GetGameObj<Player>();
    TileMap* map = Manager::GetGameObj<TileMap>();
    if (!player || !map)
        return;
    const Vector3 p = player->GetPosition();
    const bool canCollect = !player->IsDead();

    for (Item& item : m_Items)
    {
        if (!item.active)
            continue;

        if (!item.onGround)
        {
            // Flying: gravity 14, bounce off walls and blocks (velocity x -0.4), stop on landing
            item.vy -= 14.0f * dt;
            const float nx = item.x + item.vx * dt;
            if (map->Blocks((int)floorf(nx), (int)floorf(item.z)))
                item.vx *= -0.4f;
            else
                item.x = nx;
            const float nz = item.z + item.vz * dt;
            if (map->Blocks((int)floorf(item.x), (int)floorf(nz)))
                item.vz *= -0.4f;
            else
                item.z = nz;
            item.y += item.vy * dt;
            if (item.y <= 0.0f)
            {
                item.y = 0.0f;
                item.onGround = true;
                item.vx = item.vy = item.vz = 0.0f;
            }
            continue;
        }

        if (item.retry > 0.0f)
        {
            item.retry -= dt;
            continue;
        }
        if (item.waitAway)
        {
            // Released only once the player is clearly outside the magnet: released any closer,
            // the magnet would pull it straight back into the bag as they walk away
            const float away = g_Settings.magnetRadius + g_Settings.dropAwayMargin;
            const float ax = p.x - item.dropX, az = p.z - item.dropZ;
            if (ax * ax + az * az < away * away)
                continue;
            item.waitAway = false;
        }
        if (!canCollect)
            continue;

        // On the ground: pulled toward the player when close, collected on touch
        const float dx = p.x - item.x, dz = p.z - item.z;
        const float d = sqrtf(dx * dx + dz * dz);
        if (d < g_Settings.collectRadius)
        {
            Collect(item);
            continue;
        }
        const float magnet = g_Settings.magnetRadius;
        if (d < magnet && d > 0.0f)
        {
            const float speed = 2.5f + 6.0f * (1.0f - d / magnet);
            const float step = std::min(d, speed * dt);
            item.x += dx / d * step;
            item.z += dz / d * step;
        }
    }
}

// ---------------------------------------------------------------- drawing

void Pickups::Draw()
{
    Camera* camera = Manager::GetGameObj<Camera>();
    if (!camera || Count() == 0)
        return;

    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ctx->IASetInputLayout(m_Layout);
    ctx->VSSetShader(m_VS, NULL, 0);
    ctx->PSSetShader(m_PS, NULL, 0);
    ctx->PSSetShaderResources(0, 1, &m_Atlas);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);

    ID3D11SamplerState* oldSampler = nullptr;
    ctx->PSGetSamplers(0, 1, &oldSampler);
    ctx->PSSetSamplers(0, 1, &m_PointSampler);
    Renderer::SetATCEnable(true);

    XMMATRIX invView = XMMatrixInverse(nullptr, camera->GetViewMatrix());
    invView.r[3] = XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f);
    UINT stride = sizeof(VERTEX_3D);
    UINT offset = 0;

    MATERIAL material{};
    material.Ambient = XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f);
    material.TextureEnable = TRUE;

    for (const Item& item : m_Items)
    {
        if (!item.active)
            continue;
        if (item.fade <= 0.01f)
            continue;                       // fog of war: out of sight (faded out)
        if (UsePotionModel(item.id))
            continue;                       // drawn as the 3D bottle below

        float r = 1.0f, g = 1.0f, b = 1.0f;
        if (Tinted(item.id))
            Rgb(kMat[(int)item.id].color, r, g, b);
        const float f = item.fade;          // fades toward black in / out of sight
        material.Diffuse = XMFLOAT4(r * f, g * f, b * f, 1.0f);
        // A faint glow so loot can be found in the dark; w = 1: camera-facing sprite
        material.Emission = XMFLOAT4(r * 0.12f * f, g * 0.12f * f, b * 0.12f * f, 1.0f);
        Renderer::SetMaterial(material);

        const float bob = item.onGround ? 0.04f + sinf(m_Time * 4.5f + item.x * 3.0f) * 0.04f : 0.0f;
        const float h = SpriteHeight(item.id);
        float bx, by, bz;                   // where to draw it this frame (Blend.h)
        item.blend.At(item.x, item.y, item.z, Manager::GetRenderAlpha(), bx, by, bz);
        if (!Culling::SphereVisible(bx, by + bob + h * 0.5f, bz, h * 0.75f))
            continue;                       // frustum culling
        Renderer::SetWorldMatrix(XMMatrixScaling(h, h, 1.0f) * invView *
            XMMatrixTranslation(bx, by + bob, bz));
        ctx->IASetVertexBuffers(0, 1, &m_QuadVB[SpriteFor(item.id)], &stride, &offset);
        ctx->Draw(4, 0);
    }

    Renderer::SetATCEnable(false);
    ctx->PSSetSamplers(0, 1, &oldSampler);
    if (oldSampler)
        oldSampler->Release();              // PSGetSamplers added a reference

    DrawPotions(false);                     // the 3D bottles, with the normal (smooth) sampler
}

// Shadow pass: alpha-tested silhouettes, like the monsters
void Pickups::DrawShadow()
{
    Camera* camera = Manager::GetGameObj<Camera>();
    if (!camera || Count() == 0)
        return;

    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ctx->IASetInputLayout(m_Layout);
    ctx->VSSetShader(m_VS, NULL, 0);
    ctx->PSSetShader(m_ShadowPS, NULL, 0);
    ctx->PSSetShaderResources(0, 1, &m_Atlas);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);

    ID3D11SamplerState* oldSampler = nullptr;
    ctx->PSGetSamplers(0, 1, &oldSampler);
    ctx->PSSetSamplers(0, 1, &m_PointSampler);

    XMMATRIX invView = XMMatrixInverse(nullptr, camera->GetViewMatrix());
    invView.r[3] = XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f);
    UINT stride = sizeof(VERTEX_3D);
    UINT offset = 0;

    for (const Item& item : m_Items)
    {
        if (!item.active)
            continue;
        if (item.fade < 0.5f)
            continue;                       // no shadow while out of sight
        if (UsePotionModel(item.id))
            continue;                       // the 3D bottle casts its own below
        const float h = SpriteHeight(item.id);
        float bx, by, bz;
        item.blend.At(item.x, item.y, item.z, Manager::GetRenderAlpha(), bx, by, bz);
        if (!Culling::SphereVisible(bx, by + h * 0.5f, bz, h * 0.75f))
            continue;                       // outside this shadow camera
        Renderer::SetWorldMatrix(XMMatrixScaling(h, h, 1.0f) * invView *
            XMMatrixTranslation(bx, by, bz));
        ctx->IASetVertexBuffers(0, 1, &m_QuadVB[SpriteFor(item.id)], &stride, &offset);
        ctx->Draw(4, 0);
    }

    ctx->PSSetSamplers(0, 1, &oldSampler);
    if (oldSampler)
        oldSampler->Release();

    DrawPotions(true);
}
