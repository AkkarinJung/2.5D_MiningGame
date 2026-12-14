// Monsters.cpp
// Monster AI (wake/sleep, distance-map steering, slime hops, bat zigzag, goblin chase,brute wind-up and charge), contact damage, melee hits from the player, spawning,
// C6: element hits (weakness x1.5 / resist x0.4), burn / chill / freeze / poison / stagger
// timers, shock chains, burn spread and frozen shatters,
// potion drops (handed to Pickups), and drawing everything as camera-facing
// pixel-art billboards (the animated Lantern Depths sheet, see kMonsterArt in MonsterData.h),
// with HP bars over hurt monsters.

#include "main.h"
#include "renderer.h"
#include "manager.h"
#include "Camera.h"
#include "Player.h"
#include "TileMap.h"
#include "Monsters.h"
#include "GameState.h"
#include "Text.h"
#include "Juice.h"
#include "DebugUI.h"
#include "Pickups.h"
#include "Elements.h"
#include "Culling.h"
#include "Projectiles.h"
#include "Lighting.h"
#include "Sfx.h"
#include "Util.h"
#include "VFX.h"
#include <cmath>
#include <cstdio>
#include <algorithm>
#include <climits>
#include <cfloat>

namespace
{
    const int kDX[4] = { 0, 1, 0, -1 };
    const int kDZ[4] = { -1, 0, 1, 0 };
    const float kPlayerRadius = 0.3f;
    // P3 fairness: monsters hurt the player only inside 70% of the player's size, so a hit
    // that looks like a near miss is a miss
    const float kPlayerHurtRadius = kPlayerRadius * 0.7f;
    // Monsters stop this far from the player's middle (plus their own radius) instead of walking
    // into the player: a little inside kPlayerHurtRadius, so lunges and the brute's charge still reach
    const float kPlayerBody = kPlayerHurtRadius - 0.02f;

    enum BruteState : uint8_t { BruteWalk, BruteWindUp, BruteCharge, BruteRest };
    const float kBruteRestTime = 0.9f;  // seconds the brute rests after a charge

    // P3 telegraphed attacks. Instead of hurting on touch, a monster close to the player stops,
    // winds up (glows red, crouches, "!" pops), then lunges along the direction it locked at
    // the start of the wind-up. Only the lunge hurts, once. Then it recovers before trying again.
    enum AtkState : uint8_t { AtkReady, AtkWindUp, AtkLunge, AtkRecover };
    struct AttackDef
    {
        float trigger;      // starts winding up within (its radius + player radius + this) tiles
        float windUp;       // seconds of warning
        float lunge;        // seconds of lunging
        float lungeSpeed;   // tiles per second
        float recover;      // seconds before it can start another
    };
    // Slime, Bat, Goblin, Brute (unused: the brute charges), Ember Slime, Frost Bat, Chomp Bomb
    // (the Chomp Bomb's wind-up is its fuse: when it runs out it explodes instead of lunging)
    const AttackDef kAttack[(int)MonsterType::Count] =
    {
        { 0.55f, 0.42f, 0.18f, 4.5f, 0.75f },
        { 0.50f, 0.30f, 0.14f, 6.5f, 0.60f },
        { 0.60f, 0.34f, 0.16f, 6.5f, 0.55f },
        { 0.00f, 0.00f, 0.00f, 0.0f, 0.00f },
        { 0.55f, 0.38f, 0.18f, 5.0f, 0.70f },
        { 0.50f, 0.28f, 0.14f, 7.0f, 0.55f },
        { 0.60f, 0.90f, 0.00f, 0.0f, 0.00f },
    };
    const float kLungeReach = 0.12f;    // a lunge hurts a little beyond touching

    // Recolour one pixel (RGBA in memory): the first band that holds its hue turns the hue and
    // scales its saturation and brightness. Dark outlines and pale highlights (low saturation or
    // brightness) keep their colour, and so do hues outside every band.
    uint32_t Recolour(uint32_t px, const HueBand* bands, int bandCount)
    {
        if ((px >> 24) == 0)
            return px;                                  // transparent
        const float r = (px & 0xFF) / 255.0f, g = ((px >> 8) & 0xFF) / 255.0f, b = ((px >> 16) & 0xFF) / 255.0f;
        const float mx = std::max(r, std::max(g, b)), mn = std::min(r, std::min(g, b));
        const float v = mx, d = mx - mn, sat = mx > 0.0f ? d / mx : 0.0f;
        if (sat < 0.25f || v < 0.2f)
            return px;
        float h;                                        // 0..6
        if (mx == r)      h = (g - b) / d;
        else if (mx == g) h = 2.0f + (b - r) / d;
        else              h = 4.0f + (r - g) / d;
        if (h < 0.0f) h += 6.0f;
        const HueBand* band = nullptr;
        for (int i = 0; i < bandCount && !band; i++)
            if (bands[i].shift != 0.0f && h * 60.0f >= bands[i].from && h * 60.0f < bands[i].to)
                band = &bands[i];
        if (!band)
            return px;
        h = fmodf(h + band->shift / 60.0f, 6.0f);
        if (h < 0.0f) h += 6.0f;
        const float s2 = std::min(1.0f, sat * band->satMul), v2 = std::min(1.0f, v * band->valMul);
        const float c = v2 * s2, x = c * (1.0f - fabsf(fmodf(h, 2.0f) - 1.0f)), m = v2 - c;
        float rr = 0, gg = 0, bb = 0;
        switch ((int)h)
        {
        case 0:  rr = c; gg = x; break;
        case 1:  rr = x; gg = c; break;
        case 2:  gg = c; bb = x; break;
        case 3:  gg = x; bb = c; break;
        case 4:  rr = x; bb = c; break;
        default: rr = c; bb = x; break;
        }
        const uint32_t R = (uint32_t)((rr + m) * 255.0f + 0.5f), G = (uint32_t)((gg + m) * 255.0f + 0.5f),
                       B = (uint32_t)((bb + m) * 255.0f + 0.5f);
        return (px & 0xFF000000u) | (B << 16) | (G << 8) | R;
    }

    // Load a PNG as RGBA8 (kept alive in the ScratchImages); nullptr if it fails
    const Image* LoadRgba(const wchar_t* path, ScratchImage& loaded, ScratchImage& converted)
    {
        TexMetadata meta;
        if (FAILED(LoadFromWICFile(path, WIC_FLAGS_IGNORE_SRGB, &meta, loaded)))
            return nullptr;
        const Image* img = loaded.GetImage(0, 0, 0);
        if (img && img->format != DXGI_FORMAT_R8G8B8A8_UNORM)
            img = SUCCEEDED(Convert(*img, DXGI_FORMAT_R8G8B8A8_UNORM, TEX_FILTER_DEFAULT, TEX_THRESHOLD_DEFAULT,
                converted)) ? converted.GetImage(0, 0, 0) : nullptr;
        return img;
    }

    const float kChompBlast = 1.6f;     // Chomp Bomb blast radius (tiles)

    // Chomp Bomb fuse face, drawn on one 32x32 cell (RGBA in memory) of the free idle art: the
    // eyes (single-pixel-wide dark lines) are painted over in the body colour and redrawn as a
    // squeezed-shut "> <" (the left eye of the pair '>', the right one '<').
    void Squint(uint32_t* c)
    {
        const uint32_t kEye = 0xFF0E2639u, kBody = 0xFFA0D8F3u;     // #39260e, #f3d8a0
        int top[32];
        int lo = 32, hi = -1;
        for (int x = 0; x < 32; x++)
        {
            top[x] = -1;
            for (int y = 0; y < 32; y++)
                if (c[y * 32 + x] == kEye)
                {
                    if (top[x] < 0)
                        top[x] = y;
                    c[y * 32 + x] = kBody;
                }
            if (top[x] >= 0)
            {
                lo = std::min(lo, x);
                hi = std::max(hi, x);
            }
        }
        if (hi < 0)
            return;                                     // no face (the back view)
        for (int x = lo; x <= hi; x++)
        {
            if (top[x] < 0)
                continue;
            const int t = top[x];
            const int s = (lo == hi || x * 2 <= lo + hi) ? 1 : -1;     // '>' or '<'
            const int px[5] = { x - s, x, x + s, x, x - s }, py[5] = { t, t + 1, t + 2, t + 3, t + 4 };
            for (int i = 0; i < 5; i++)
                if (px[i] >= 0 && px[i] < 32 && py[i] < 32 && (c[py[i] * 32 + px[i]] >> 24) == 255)
                    c[py[i] * 32 + px[i]] = kEye;
        }
    }

    float AngleDiff(float a, float b)
    {
        float d = a - b;
        while (d > XM_PI)  d -= XM_2PI;
        while (d < -XM_PI) d += XM_2PI;
        return fabsf(d);
    }

    // Line of sight sampled every half tile; walls block it, ore blocks do not.
    bool ClearLine(const TileMap& map, float ax, float az, float bx, float bz)
    {
        const float dx = bx - ax, dz = bz - az;
        const int n = (int)ceilf(std::max(fabsf(dx), fabsf(dz)) * 2.0f);
        for (int s = 1; s < n; s++)
        {
            const float t = (float)s / n;
            if (map.Get((int)floorf(ax + dx * t), (int)floorf(az + dz * t)) == Tile::Wall)
                return false;
        }
        return true;
    }

    // Bolts and arrows: monsters are flat sprites facing the camera, so a bolt hits one where it
    // crosses the sprite as it looks on screen, not only over its footprint on the floor. The
    // camera looks down about 57 degrees toward +z (Camera.cpp: (0, -10.2, 6.6)), so screen right
    // is world +x and the sprite stands along (0, 0.543, 0.84) from its feet.
    const float kBoltY = 0.42f;         // bolts and arrows fly at about this height (Projectiles.cpp)
    const float kUpY = 0.543f, kUpZ = 0.84f;

    // How far the bolt at (x, z) is from the monster, or -1 for a miss. A hit: inside the floor
    // circle (radius + extra), or over the sprite's body (its middle 80 % across, up to 85 % of its
    // height) with no wall or ore block between the bolt and the monster.
    float BoltHitDist(const Monster& m, const TileMap* map, float x, float z, float extra)
    {
        const MonsterDef& def = kMonster[(int)m.type];
        const float dx = x - m.x, dz = z - m.z;
        const float d = sqrtf(dx * dx + dz * dz);
        if (d < def.radius + extra)
            return d;
        const float h = def.height;
        if (fabsf(dx) >= h * 0.4f + extra * 0.5f)
            return -1.0f;
        const float feetY = kMonsterArt[(int)m.type].hover;
        const float up = dz * kUpZ + (kBoltY - feetY) * kUpY;    // along the sprite, from its feet
        if (up < -extra * 0.5f || up > h * 0.85f)
            return -1.0f;
        if (map)
        {
            const int n = (int)ceilf(d * 4.0f);                   // every quarter tile
            for (int s = 1; s < n; s++)
            {
                const float t = (float)s / n;
                const Tile tile = map->Get((int)floorf(x - dx * t), (int)floorf(z - dz * t));
                if (tile == Tile::Wall || tile == Tile::Block)
                    return -1.0f;
            }
        }
        return d;
    }

    // P5b: the colour a monster splats and dissolves in (0xRRGGBB): its body colour
    // (slime green, bat purple, bone dust, golem stone; the recoloured ones match their tint)
    uint32_t GooColor(MonsterType type)
    {
        return kMonsterArt[(int)type].goo;
    }

}

// ---------------------------------------------------------------- setup

void Monsters::Init()
{
    m_Layer = 1;
    m_Rng.seed(std::random_device{}());
    m_List.reserve(64);
    m_Flow.reserve(TileMap::W * TileMap::H);

    Renderer::CreateVertexShader(&m_VertexShader, &m_VertexLayout, "shader\\unlitTextureVS.cso");
    Renderer::CreatePixelShader(&m_PixelShader, "shader\\unlitTexturePS.cso");     // HP bars
    Renderer::CreateVertexShader(&m_LitVS, &m_LitLayout, "shader\\pointLitVS.cso");  // sprites (M7)
    Renderer::CreatePixelShader(&m_LitPS, "shader\\pointLitPS.cso");
    Renderer::CreatePixelShader(&m_ShadowPS, "shader\\shadowAlphaPS.cso");          // shadow pass (M8)
    Renderer::CreatePixelShader(&m_DissolvePS, "shader\\monsterDissolvePS.cso");    // death dissolve (P5b)

    // Monster art: load the sheets, then build an atlas with one row per monster type (8 frames
    // across), copied from its sheet row and recoloured where needed. The Chomp Bomb's row holds
    // its front (0-3) and side (4-7) frames; two extra rows hold its back frames (8-11), its
    // fuse-face front (12-15) and its fuse-face side (16-19).
    const int cell = kArtCell, atlasW = cell * kArtFrames, atlasH = cell * (kMonsterTypeCount + 2);
    const int chompBackRow = kMonsterTypeCount;
    std::vector<uint32_t> pixels(atlasW * atlasH, 0);
    {
        static const wchar_t* kSheetPath[2] =
            { L"asset\\Monster\\Lantern Depths\\dungeon-atlas.png", L"asset\\Monster\\chomp_idle.png" };
        static const int kSheetW[2] = { 8, 4 }, kSheetH[2] = { kArtSheetRows, 3 };    // in cells
        ScratchImage loaded[2], converted[2];
        const Image* sheet[2];
        for (int i = 0; i < 2; i++)
        {
            sheet[i] = LoadRgba(kSheetPath[i], loaded[i], converted[i]);
            if (sheet[i] && (sheet[i]->width < (size_t)(cell * kSheetW[i]) || sheet[i]->height < (size_t)(cell * kSheetH[i])))
                sheet[i] = nullptr;
            if (!sheet[i])
                DebugUI::Log("[monsters] could not load the monster sheet %s",
                    i == 0 ? "Lantern Depths\\dungeon-atlas.png" : "chomp_idle.png");
        }
        // one cell: sheet cell (sx, sy) to atlas cell (ax, ay); squint: the Chomp Bomb's fuse face
        auto copyCell = [&](const MonsterArt& art, int sx, int sy, int ax, int ay, bool squint = false)
        {
            const Image* img = sheet[art.sheet];
            if (!img)
                return;
            uint32_t c[kArtCell * kArtCell];
            for (int y = 0; y < cell; y++)
            {
                const uint32_t* src = (const uint32_t*)(img->pixels + (size_t)(sy * cell + y) * img->rowPitch) + sx * cell;
                for (int x = 0; x < cell; x++)
                {
                    const uint32_t px = src[x];
                    c[y * cell + x] = (art.sheet == 1 && (px >> 24) < 255) ? 0 : px;   // Chom Bombs: drop the baked-in shadow
                }
            }
            if (squint)
                Squint(c);
            for (int y = 0; y < cell; y++)
            {
                uint32_t* dst = &pixels[(size_t)(ay * cell + y) * atlasW + ax * cell];
                for (int x = 0; x < cell; x++)
                    dst[x] = Recolour(c[y * cell + x], art.recolour, 2);
            }
        };
        for (int k = 0; k < kMonsterTypeCount; k++)
        {
            const MonsterArt& art = kMonsterArt[k];
            if (art.sheet == 0)
                for (int f = 0; f < kArtFrames; f++)
                    copyCell(art, f, art.srcRow, f, k);
            else
                for (int f = 0; f < 4; f++)
                {
                    copyCell(art, f, 0, f, k);              // front
                    copyCell(art, f, 1, f + 4, k);          // side
                    copyCell(art, f, 2, f, chompBackRow);   // back
                    copyCell(art, f, 0, f + 4, chompBackRow, true);     // fuse face, front
                    copyCell(art, f, 1, f, chompBackRow + 1, true);     // fuse face, side
                }
        }
    }

    D3D11_TEXTURE2D_DESC td{};
    td.Width = atlasW;
    td.Height = atlasH;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = pixels.data();
    init.SysMemPitch = atlasW * 4;

    ID3D11Texture2D* texture = nullptr;
    Renderer::GetDevice()->CreateTexture2D(&td, &init, &texture);
    assert(texture);
    Renderer::GetDevice()->CreateShaderResourceView(texture, nullptr, &m_Atlas);
    texture->Release();
    assert(m_Atlas);

    // Point sampling keeps the pixel art sharp.
    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    Renderer::GetDevice()->CreateSamplerState(&sd, &m_PointSampler);

    // One quad per type, frame and mirroring, facing -Z. The feet line of the cell (y = originY
    // of 32) sits at y = 0, so the quad runs from (originY - 32)/32 to originY/32 and is scaled
    // by the art's cell size.
    const XMFLOAT3 n(0, 0, -1);
    const XMFLOAT4 white(1, 1, 1, 1);
    auto makeQuad = [&](float x0, float x1, float y0, float y1, float u0, float u1, float v0, float v1,
                        ID3D11Buffer** vb)
    {
        VERTEX_3D v[4];
        v[0] = { XMFLOAT3(x0, y1, 0), n, white, XMFLOAT2(u0, v0) };
        v[1] = { XMFLOAT3(x1, y1, 0), n, white, XMFLOAT2(u1, v0) };
        v[2] = { XMFLOAT3(x0, y0, 0), n, white, XMFLOAT2(u0, v1) };
        v[3] = { XMFLOAT3(x1, y0, 0), n, white, XMFLOAT2(u1, v1) };
        D3D11_BUFFER_DESC bd{};
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.ByteWidth = sizeof(v);
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA vd{};
        vd.pSysMem = v;
        Renderer::GetDevice()->CreateBuffer(&bd, &vd, vb);
    };
    for (int k = 0; k < kMonsterTypeCount; k++)
    {
        const float top = (float)kMonsterArt[k].originY / cell, bottom = top - 1.0f;
        const int frames = kMonsterArt[k].sheet == 1 ? kMaxFrames : kArtFrames;
        for (int f = 0; f < frames; f++)
        {
            const int col = f % kArtFrames, row = f < 8 ? k : f < 16 ? chompBackRow : chompBackRow + 1;
            const float u0 = (col * cell + 0.01f) / atlasW, u1 = ((col + 1) * cell - 0.01f) / atlasW;
            const float v0 = (row * cell + 0.01f) / atlasH, v1 = ((row + 1) * cell - 0.01f) / atlasH;
            makeQuad(-0.5f, 0.5f, bottom, top, u0, u1, v0, v1, &m_FrameVB[k][f][0]);
            makeQuad(-0.5f, 0.5f, bottom, top, u1, u0, v0, v1, &m_FrameVB[k][f][1]);   // mirrored
        }
    }
    makeQuad(-0.5f, 0.5f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 1.0f, &m_BarVB);
}

void Monsters::Uninit()
{
    for (auto& type : m_FrameVB)
        for (auto& frame : type)
            for (ID3D11Buffer*& vb : frame)
                SafeRelease(vb);
    SafeRelease(m_BarVB);
    SafeRelease(m_VertexLayout);
    SafeRelease(m_VertexShader);
    SafeRelease(m_PixelShader);
    SafeRelease(m_LitLayout);
    SafeRelease(m_LitVS);
    SafeRelease(m_LitPS);
    SafeRelease(m_DissolvePS);
    SafeRelease(m_ShadowPS);
    SafeRelease(m_Atlas);
    SafeRelease(m_PointSampler);

    GameObject::Uninit();
}

// ---------------------------------------------------------------- spawning

MonsterType Monsters::RandomType()
{
    // Floor pool: slimes and bats; goblins, Ember Slimes and Frost Bats from floor 2 (C6),
    // brutes from floor 3, more goblins and brutes from 5; Chomp Bombs on the forest floor only.
    MonsterType pool[16];
    int n = 0;
    pool[n++] = MonsterType::Slime;
    pool[n++] = MonsterType::Bat;
    pool[n++] = MonsterType::Slime;
    pool[n++] = MonsterType::Bat;
    if (m_FloorNo >= 2) { pool[n++] = MonsterType::Goblin; pool[n++] = MonsterType::Goblin; }
    if (m_FloorNo >= 2) { pool[n++] = MonsterType::EmberSlime; pool[n++] = MonsterType::FrostBat; }
    if (m_FloorNo >= 3) { pool[n++] = MonsterType::Brute; }
    if (m_FloorNo >= 5) { pool[n++] = MonsterType::Goblin; pool[n++] = MonsterType::Brute; }
    if (TileMap::IsForestFloor(m_FloorNo)) { pool[n++] = MonsterType::ChompBomb; pool[n++] = MonsterType::ChompBomb; }
    return pool[std::uniform_int_distribution<int>(0, n - 1)(m_Rng)];
}

void Monsters::Spawn(MonsterType type, float x, float z)
{
    const MonsterDef& def = kMonster[(int)type];
    const int f = std::max(1, m_FloorNo);

    Monster m;
    m.type = type;
    m.uid = m_NextUid++;
    m.x = x;
    m.z = z;
    m.maxHp = m.hp = roundf(def.hp * (1.0f + 0.22f * (f - 1)));
    m.attack = def.attack + (f - 1) / 2;
    m.timer = std::uniform_real_distribution<float>(0.0f, 1.0f)(m_Rng);
    m.phase = std::uniform_real_distribution<float>(0.0f, 9.0f)(m_Rng);
    m_List.push_back(m);
}

void Monsters::PopulateFloor(const TileMap& map)
{
    m_Seed = map.GetSeed();
    m_FloorNo = map.GetFloor();
    m_List.clear();
    m_Corpses.clear();
    m_FlowTile = -1;
    Pickups* pickups = Manager::GetGameObj<Pickups>();
    if (pickups)
        pickups->Clear();           // last floor's loot stays behind (C1)
    m_SpawnTimer = (float)std::max(7, 17 - m_FloorNo);

    if (map.IsTown())
        return;                     // floor 0 is safe: no monsters, no potions (C8); the tutorial adds its slimes

    // Free floor tiles more than 9 steps from the start
    std::vector<int> spots;
    spots.reserve(TileMap::W * TileMap::H);
    for (int z = 0; z < TileMap::H; z++)
        for (int x = 0; x < TileMap::W; x++)
            if (map.Get(x, z) == Tile::Floor && map.GetStartDistance(x, z) > 9)
                spots.push_back(z * TileMap::W + x);

    const int count = 6 + 2 * m_FloorNo;
    for (int k = 0; k < count && !spots.empty(); k++)
    {
        const int pick = std::uniform_int_distribution<int>(0, (int)spots.size() - 1)(m_Rng);
        const int i = spots[pick];
        spots[pick] = spots.back();
        spots.pop_back();
        Spawn(RandomType(), i % TileMap::W + 0.5f, i / TileMap::W + 0.5f);
    }

    // 1-2 potions lying around, also far from the start
    const int potions = 1 + std::uniform_int_distribution<int>(0, 1)(m_Rng);
    for (int k = 0; k < potions && !spots.empty(); k++)
    {
        const int pick = std::uniform_int_distribution<int>(0, (int)spots.size() - 1)(m_Rng);
        const int i = spots[pick];
        spots[pick] = spots.back();
        spots.pop_back();
        if (pickups)
            pickups->Place(MatId::Potion, 1, i % TileMap::W + 0.5f, i / TileMap::W + 0.5f);
    }
}

// The tutorial's slimes: east of the path, a few steps from the start. Spot k picks one of a
// handful of places; a blocked one moves to the next free tile.
void Monsters::SpawnTutorialSlime(const TileMap& map, int k)
{
    static const int kSpots[][2] = { { 23, 13 }, { 25, 15 }, { 22, 16 }, { 26, 12 }, { 24, 17 } };
    const int count = (int)(sizeof(kSpots) / sizeof(kSpots[0]));
    // Never right beside the player: spots within 4 tiles are skipped (if every free spot is that
    // close, the farthest free one is used)
    const Player* player = Manager::GetGameObj<Player>();
    const Vector3 p = player ? player->GetPosition() : Vector3(-100.0f, 0.0f, -100.0f);
    int fallback = -1;
    float fallbackD = -1.0f;
    for (int n = 0; n < count; n++)
    {
        const int j = (k + n) % count;
        const int* s = kSpots[j];
        if (map.Blocks(s[0], s[1]))
            continue;
        const float dx = s[0] + 0.5f - p.x, dz = s[1] + 0.5f - p.z;
        const float d = dx * dx + dz * dz;
        if (d >= 4.0f * 4.0f)
        {
            Spawn(MonsterType::Slime, s[0] + 0.5f, s[1] + 0.5f);
            return;
        }
        if (d > fallbackD)
        {
            fallbackD = d;
            fallback = j;
        }
    }
    if (fallback >= 0)
        Spawn(MonsterType::Slime, kSpots[fallback][0] + 0.5f, kSpots[fallback][1] + 0.5f);
}

void Monsters::SpawnTutorialSlimes(const TileMap& map)
{
    // The town must be set up first: populating it later (its first unpaused update) would
    // clear these slimes again
    if (map.GetSeed() != m_Seed || map.GetFloor() != m_FloorNo)
        PopulateFloor(map);
    for (int k = 0; k < 3; k++)
        SpawnTutorialSlime(map, k);
    m_TutorialRespawn = 3.0f;
}

bool Monsters::DrawPos(uint32_t uid, float& x, float& z) const
{
    if (uid == 0)
        return false;
    for (const Monster& m : m_List)
        if (m.uid == uid)
        {
            // ImGui drawing is built once per update and shown until the next, while the
            // monster is drawn moving from its last spot to this one: the middle of that step
            // is never more than half a step off (the last frame's alpha would make it wobble)
            float bx, by, bz;
            m.blend.At(m.x, 0.0f, m.z, 0.5f, bx, by, bz);
            x = bx;
            z = bz;
            return true;
        }
    return false;
}

// ---------------------------------------------------------------- distance map

int Monsters::Flow(int x, int z) const
{
    if (x < 0 || z < 0 || x >= TileMap::W || z >= TileMap::H || m_Flow.empty())
        return -1;
    return m_Flow[z * TileMap::W + x];
}

void Monsters::BuildFlow(const TileMap& map, int playerTile)
{
    static std::vector<int> queue;      // reused every rebuild: no allocation after the first
    queue.clear();
    queue.reserve(TileMap::W * TileMap::H);

    m_Flow.assign(TileMap::W * TileMap::H, -1);
    m_Flow[playerTile] = 0;
    queue.push_back(playerTile);
    for (size_t head = 0; head < queue.size(); head++)
    {
        const int c = queue[head];
        const int cx = c % TileMap::W, cz = c / TileMap::W;
        for (int d = 0; d < 4; d++)
        {
            const int nx = cx + kDX[d], nz = cz + kDZ[d];
            if (map.Blocks(nx, nz))
                continue;
            const int j = nz * TileMap::W + nx;
            if (m_Flow[j] < 0)
            {
                m_Flow[j] = m_Flow[c] + 1;
                queue.push_back(j);
            }
        }
    }
}

// Head straight at a close or visible player; otherwise follow the distance map downhill.
void Monsters::Steer(const Monster& m, const TileMap& map, float px, float pz, float& sx, float& sz) const
{
    const float dx = px - m.x, dz = pz - m.z;
    const float d = std::max(1e-6f, sqrtf(dx * dx + dz * dz));
    sx = dx / d;
    sz = dz / d;
    if (d < 1.6f || (d < 5.0f && ClearLine(map, m.x, m.z, px, pz)))
        return;

    const int tx = (int)floorf(m.x), tz = (int)floorf(m.z);
    const int cur = Flow(tx, tz);
    int best = cur < 0 ? INT_MAX : cur;
    float bx = 0.0f, bz = 0.0f;
    bool found = false;
    for (int k = 0; k < 4; k++)
    {
        const int v = Flow(tx + kDX[k], tz + kDZ[k]);
        if (v >= 0 && v < best)
        {
            best = v;
            bx = tx + kDX[k] + 0.5f;
            bz = tz + kDZ[k] + 0.5f;
            found = true;
        }
    }
    if (!found)
        return;     // unreachable tile: keep heading straight at the player

    const float ex = bx - m.x, ez = bz - m.z;
    const float el = std::max(1e-6f, sqrtf(ex * ex + ez * ez));
    sx = ex / el;
    sz = ez / el;
}

// ---------------------------------------------------------------- update

void Monsters::Update()
{
    // Where everything was before this update, for smooth drawing (Blend.h). First, every update.
    for (Monster& m : m_List)
        m.blend.Save(m.x, 0.0f, m.z);

    TileMap* map = Manager::GetGameObj<TileMap>();
    Player* player = Manager::GetGameObj<Player>();
    if (!map || !player)
        return;

    const float dt = 1.0f / 60.0f;

    // Fog-of-war polish: fade in when the tile comes into sight, out when it leaves (also while paused)
    const float fadeSpeed = Lighting::GetSettings().objectFadeSpeed;
    const float fadeStep = fadeSpeed > 0.0f ? fadeSpeed * dt : 1.0f;
    for (Monster& m : m_List)
    {
        const float target = map->IsVisible((int)floorf(m.x), (int)floorf(m.z)) ? 1.0f : 0.0f;
        m.fade = m.fade < target ? std::min(m.fade + fadeStep, target) : std::max(m.fade - fadeStep, target);
    }
    if (GamePaused())
        return;                     // card pick open
    m_Time += dt;

    // P5b death dissolve: corpses burn away, shedding a few embers in their goo colour
    {
        const float step = dt / std::max(0.05f, Juice::GetSettings().dissolveTime);
        for (size_t i = 0; i < m_Corpses.size();)
        {
            MonsterCorpse& c = m_Corpses[i];
            c.t += step;
            if (c.t >= 1.0f)
            {
                m_Corpses[i] = m_Corpses.back();
                m_Corpses.pop_back();
                continue;
            }
            if (std::uniform_real_distribution<float>(0.0f, 1.0f)(m_Rng) < 0.35f)
                Juice::Embers(c.x, c.y + kMonster[(int)c.type].height * (0.2f + 0.6f * c.t), c.z,
                    Lighten(GooColor(c.type)), 1, 0.4f);
            i++;
        }
    }

    // A new floor was generated (stairs, G key or debug panel): repopulate it.
    if (map->GetSeed() != m_Seed || map->GetFloor() != m_FloorNo)
        PopulateFloor(*map);

    const Vector3 p = player->GetPosition();
    const int ptx = std::min(std::max((int)floorf(p.x), 0), TileMap::W - 1);
    const int ptz = std::min(std::max((int)floorf(p.z), 0), TileMap::H - 1);
    const int playerTile = ptz * TileMap::W + ptx;

    // Rebuild the distance map only when the player changes tile or a block breaks.
    if (playerTile != m_FlowTile || map->GetBlocksLeft() != m_FlowBlocks)
    {
        BuildFlow(*map, playerTile);
        m_FlowTile = playerTile;
        m_FlowBlocks = map->GetBlocksLeft();
    }

    if (m_Frozen)
        return;

    for (Monster& m : m_List)
    {
        UpdateOne(m, *map, p.x, p.z, dt);
        // P5b: burning monsters shed embers
        if (m.burn > 0.0f && m.fade > 0.3f && std::uniform_real_distribution<float>(0.0f, 1.0f)(m_Rng) < 0.15f)
            Juice::Embers(m.x, kMonster[(int)m.type].height * 0.5f, m.z, 0xff7a2a, 1, 0.5f);
        if (m.burn > 0.0f && m.fade > 0.3f)
            VFX::BurnFlames(m.x, m.z, kMonster[(int)m.type].height);     // flames licking up its body
        if (m.poison > 0.0f && m.fade > 0.3f)
            VFX::PoisonBubbles(m.x, m.z, kMonster[(int)m.type].height);  // green bubbles rising off it
        if ((m.chill > 0 || m.slow > 0.0f) && m.frozen <= 0.0f && m.fade > 0.3f)
            VFX::ChillFrost(m.x, m.z, kMonster[(int)m.type].height);     // cold mist curling off it
        if (m.shocked > 0.0f && m.fade > 0.3f)
            VFX::ShockStatic(m.x, m.z, kMonster[(int)m.type].height);    // arcs crawling over it
    }
    RemoveDead();                   // poison can kill

    // Push overlapping monsters apart, half the overlap each (through MoveAndSlide, never into walls).
    for (size_t a = 0; a < m_List.size(); a++)
        for (size_t b = a + 1; b < m_List.size(); b++)
        {
            Monster& ma = m_List[a];
            Monster& mb = m_List[b];
            const float dx = ma.x - mb.x, dz = ma.z - mb.z;
            const float d = sqrtf(dx * dx + dz * dz);
            const float minD = kMonster[(int)ma.type].radius + kMonster[(int)mb.type].radius;
            if (d >= minD)
                continue;
            // on the very same spot (a spawn on top of another): apart in a random direction
            float nx = 0.0f, nz = 0.0f;
            if (d < 1e-4f)
            {
                const float ang = std::uniform_real_distribution<float>(0.0f, XM_2PI)(m_Rng);
                nx = cosf(ang);
                nz = sinf(ang);
            }
            else
            {
                nx = dx / d;
                nz = dz / d;
            }
            const float push = (minD - d) * 0.5f;
            Vector3 pa(ma.x, 0.0f, ma.z), va(nx * push, 0.0f, nz * push);
            Vector3 pb(mb.x, 0.0f, mb.z), vb(-nx * push, 0.0f, -nz * push);
            map->MoveAndSlide(pa, va, 1.0f, kMonster[(int)ma.type].radius);
            map->MoveAndSlide(pb, vb, 1.0f, kMonster[(int)mb.type].radius);
            ma.x = pa.x; ma.z = pa.z;
            mb.x = pb.x; mb.z = pb.z;
        }

    // Monsters stop at the player's body instead of walking into it. Only the monster moves (the
    // player is never shoved), through MoveAndSlide so never into a wall.
    for (Monster& m : m_List)
    {
        if (m.hp <= 0.0f)
            continue;
        const float r = kMonster[(int)m.type].radius;
        const float minD = r + kPlayerBody;
        const float dx = m.x - p.x, dz = m.z - p.z;
        const float d = sqrtf(dx * dx + dz * dz);
        if (d >= minD)
            continue;
        float nx = 0.0f, nz = 0.0f;
        if (d < 1e-4f)
        {
            const float ang = std::uniform_real_distribution<float>(0.0f, XM_2PI)(m_Rng);
            nx = cosf(ang);
            nz = sinf(ang);
        }
        else
        {
            nx = dx / d;
            nz = dz / d;
        }
        const float push = minD - d;
        Vector3 pos(m.x, 0.0f, m.z), vel(nx * push, 0.0f, nz * push);
        map->MoveAndSlide(pos, vel, 1.0f, r);
        m.x = pos.x;
        m.z = pos.z;
    }

    // Attack damage (the player handles armor, invincibility and knockback); Thorns hits back.
    // P3: only a lunge (after its wind-up) or a brute's charge hurts: touching is harmless,
    // so every hit the player takes was telegraphed.
    for (Monster& m : m_List)
    {
        if (m.frozen > 0.0f || m.hp <= 0.0f)
            continue;                   // C6: frozen monsters deal no damage
        const bool striking = m.type == MonsterType::Brute ? m.state == BruteCharge : m.atk == AtkLunge;
        if (!striking)
            continue;
        const float dx = p.x - m.x, dz = p.z - m.z;
        const float r = kPlayerHurtRadius + kMonster[(int)m.type].radius + (m.type == MonsterType::Brute ? 0.0f : kLungeReach);
        if (dx * dx + dz * dz >= r * r)
            continue;
        const bool hurt = player->TakeDamage(m.attack, m.x, m.z, kMonster[(int)m.type].name);
        if (m.type != MonsterType::Brute)
        {
            m.atk = AtkRecover;         // one hit per lunge
            m.atkTimer = kAttack[(int)m.type].recover;
        }
        if (hurt && player->GetThorns() > 0)
            Damage(m, (float)player->GetThorns(), p.x, p.z, 3.0f, false);
    }
    RemoveDead();

    // The tutorial: no slimes left but the lantern still needs gel: another one hops in
    if (TutorialRun() && map->IsTown())
    {
        const bool needGel = !player->HasLantern() && player->GetBag().Count(MatId::Gel) < 2;
        if (!needGel || !m_List.empty())
            m_TutorialRespawn = 3.0f;
        else if ((m_TutorialRespawn -= dt) <= 0.0f)
        {
            SpawnTutorialSlime(*map, std::uniform_int_distribution<int>(0, 4)(m_Rng));
            m_TutorialRespawn = 3.0f;
        }
    }

    // New monsters trickle in out of sight: more than 10 steps away and not on a tile the player can see
    m_SpawnTimer -= dt;
    if (m_SpawnTimer <= 0.0f && !map->IsTown())
    {
        m_SpawnTimer = (float)std::max(7, 17 - m_FloorNo);
        if ((int)m_List.size() < 10 + 3 * m_FloorNo)
        {
            int candidates = 0, chosen = -1;
            for (int i = 0; i < TileMap::W * TileMap::H; i++)
            {
                const int tx = i % TileMap::W, tz = i / TileMap::W;
                if (map->Get(tx, tz) != Tile::Floor || m_Flow[i] <= 10 || map->IsVisible(tx, tz))
                    continue;
                // reservoir sampling: pick uniformly without building a list
                candidates++;
                if (std::uniform_int_distribution<int>(1, candidates)(m_Rng) == 1)
                    chosen = i;
            }
            if (chosen >= 0)
                Spawn(RandomType(), chosen % TileMap::W + 0.5f, chosen / TileMap::W + 0.5f);
        }
    }
}

void Monsters::UpdateOne(Monster& m, const TileMap& map, float px, float pz, float dt)
{
    const MonsterDef& def = kMonster[(int)m.type];
    if (m.hp <= 0.0f)
        return;
    const Elements::Settings& es = Elements::GetSettings();
    m.flash -= dt;
    m.punch = std::max(0.0f, m.punch - dt / 0.16f);    // hit squash springs back in 0.16 s
    m.slow -= dt;
    m.frozen -= dt;
    m.stun -= dt;
    m.shocked -= dt;
    if (m.chill > 0)
    {
        m.chillTimer -= dt;
        if (m.chillTimer <= 0.0f)
            m.chill = 0;                // C6: no frost hit for chillReset seconds: stacks gone
    }

    // C6: burning ticks for 1 + floor/2 + ceil(attack x 0.25), x0.4 on fire-resistant monsters
    if (m.burn > 0.0f)
    {
        m.burn -= dt;
        m.burnTick += dt;
        if (std::uniform_real_distribution<float>(0.0f, 1.0f)(m_Rng) < dt * 6.0f)
            Juice::Debris(m.x, 0.4f, m.z, Elements::Color(Elem::Fire), 1, 0.4f);
        if (m.burnTick >= es.burnTick)
        {
            m.burnTick = 0.0f;
            const float tick = std::max(1.0f, ceilf(m.burnBase * (def.resist == Elem::Fire ? es.resistMultiplier : 1.0f)));
            if (Damage(m, tick, m.x, m.z, 0.0f, false, Elem::Fire))
                return;
        }
    }
    else
        m.burnTick = 0.0f;

    // Poison (Venom Blade, Venom weapons): 1 + floor/2 (+ the weapon bonus) every 0.5 s
    if (m.poison > 0.0f)
    {
        m.poison -= dt;
        m.poisonTick += dt;
        if (m.poisonTick >= 0.5f)
        {
            m.poisonTick = 0.0f;
            if (Damage(m, (float)(1 + m_FloorNo / 2 + m.poisonBonus), m.x, m.z, 0.0f, false, Elem::Venom))
                return;
        }
        if (m.poison <= 0.0f)
        {
            m.poisonBonus = 0;          // poison over: no more weapon bonus or double drops
            m.venomMarked = false;
        }
    }

    const float dx = px - m.x, dz = pz - m.z;
    const float d = sqrtf(dx * dx + dz * dz);

    // Wake on sight, fall asleep again far away
    if (!m.awake && d < def.sight && ClearLine(map, m.x, m.z, px, pz))
        m.awake = true;
    if (m.awake && d > def.sight * 2.5f)
        m.awake = false;

    float vx = 0.0f, vz = 0.0f;
    if (m.awake)
    {
        float sx, sz;
        Steer(m, map, px, pz, sx, sz);
        switch (m.type)
        {
        case MonsterType::Slime:            // hop toward the target every 0.9-1.3 s
        case MonsterType::EmberSlime:
        {
            m.timer -= dt;
            if (m.timer <= 0.0f)
            {
                m.timer = std::uniform_real_distribution<float>(0.9f, 1.3f)(m_Rng);
                m.velX = sx * 4.6f;
                m.velZ = sz * 4.6f;
            }
            const float slow = powf(0.02f, dt);
            m.velX *= slow;
            m.velZ *= slow;
            vx = m.velX;
            vz = m.velZ;
            break;
        }
        case MonsterType::Bat:              // zigzag: sideways swing on top of the steering
        case MonsterType::FrostBat:
        {
            m.phase += dt * 7.0f;
            const float swing = sinf(m.phase) * 0.9f;
            vx = (sx - sz * swing) * def.speed;
            vz = (sz + sx * swing) * def.speed;
            break;
        }
        case MonsterType::Brute:            // walk, then wind up, charge and rest
            UpdateBrute(m, map, px, pz, sx, sz, dt, vx, vz);
            break;
        default:                            // goblin: run straight along the steering
            vx = sx * def.speed;
            vz = sz * def.speed;
            break;
        }
    }
    else
    {
        m.state = BruteWalk;
        // Asleep: wander, picking a new direction about 60% of seconds
        if (std::uniform_real_distribution<float>(0.0f, 1.0f)(m_Rng) < dt * 0.6f)
        {
            const float a = std::uniform_real_distribution<float>(0.0f, XM_2PI)(m_Rng);
            m.velX = cosf(a) * 0.7f;
            m.velZ = sinf(a) * 0.7f;
        }
        vx = m.velX;
        vz = m.velZ;
    }

    // C6 speed factor: frozen or stunned 0, Frost Nova slow 0.3, chilled 0.55, else 1
    float speed = 1.0f;
    if (m.frozen > 0.0f || m.stun > 0.0f)
        speed = 0.0f;
    else if (m.slow > 0.0f)
        speed = 0.3f;
    else if (m.chill > 0)
        speed = es.chillSpeed;

    // P3 telegraphed attack (overrides the type's movement while it runs)
    if (m.type != MonsterType::Brute)
    {
        const AttackDef& ad = kAttack[(int)m.type];
        m.atkTimer -= dt;
        if (speed == 0.0f && m.atk != AtkReady)
        {
            m.atk = AtkReady;           // frozen or stunned: the attack is lost
            m.atkTimer = 0.4f;
        }
        switch (m.atk)
        {
        case AtkReady:
            if (m.awake && speed > 0.0f && m.atkTimer <= 0.0f &&
                d < def.radius + kPlayerRadius + ad.trigger && ClearLine(map, m.x, m.z, px, pz))
            {
                m.atk = AtkWindUp;
                m.atkTimer = ad.windUp;
                m.atkAngle = atan2f(dz, dx);
                Juice::Number(m.x, def.height + 0.25f, m.z, "!", 0xff6a3a, true);
                if (m.type == MonsterType::ChompBomb)
                    Sfx::Play(SfxId::Cast, 0.4f, 0.05f, 1.6f);     // the fuse catches
            }
            break;
        case AtkWindUp:
            vx = vz = 0.0f;             // plants itself: the warning
            m.velX = m.velZ = 0.0f;
            if (m.atkTimer <= 0.0f && m.type == MonsterType::ChompBomb)
            {
                ChompExplode(m);        // the fuse burnt down
                return;
            }
            if (m.atkTimer <= 0.0f)
            {
                m.atk = AtkLunge;
                m.atkTimer = ad.lunge;
                Sfx::Play(SfxId::Swing, 0.35f, 0.1f, 0.65f);
            }
            break;
        case AtkLunge:
            vx = cosf(m.atkAngle) * ad.lungeSpeed;     // chill / slow still scale it below
            vz = sinf(m.atkAngle) * ad.lungeSpeed;
            if (m.atkTimer <= 0.0f)
            {
                m.atk = AtkRecover;
                m.atkTimer = ad.recover;
            }
            break;
        default:                        // AtkRecover: slow, open to counter-attacks
            vx *= 0.3f;
            vz *= 0.3f;
            if (m.atkTimer <= 0.0f)
            {
                m.atk = AtkReady;
                m.atkTimer = std::uniform_real_distribution<float>(0.1f, 0.4f)(m_Rng);
            }
            break;
        }
    }

    // Which way the art faces (it is drawn facing right): the locked direction while attacking,
    // toward the player when awake, else the way it wanders. The dead zone stops flip-flopping.
    {
        float look;
        if (m.type == MonsterType::Brute ? (m.state == BruteWindUp || m.state == BruteCharge)
                                         : (m.atk == AtkWindUp || m.atk == AtkLunge))
            look = cosf(m.type == MonsterType::Brute ? m.chargeAngle : m.atkAngle);
        else if (m.awake)
            look = px - m.x;
        else
            look = vx;
        if (fabsf(look) > 0.1f)
            m.faceLeft = look < 0.0f;
        // Chomp Bomb: front, side or back art by the way it walks (toward the camera is -z),
        // the way it looks at the player while standing still
        if (m.type == MonsterType::ChompBomb)
        {
            float wx = vx, wz = vz;
            if (wx * wx + wz * wz < 0.01f)
            {
                wx = m.awake ? px - m.x : 0.0f;
                wz = m.awake ? pz - m.z : -1.0f;
            }
            if (fabsf(wz) > fabsf(wx) * 1.2f)
                m.view = wz < 0.0f ? 0 : 2;
            else if (fabsf(wx) > fabsf(wz) * 0.8f)
                m.view = 1;
        }
    }

    Vector3 pos(m.x, 0.0f, m.z);
    Vector3 vel(vx * speed + m.knockX, 0.0f, vz * speed + m.knockZ);
    map.MoveAndSlide(pos, vel, dt, def.radius);
    if (vel.x == 0.0f) m.knockX = 0.0f;
    if (vel.z == 0.0f) m.knockZ = 0.0f;
    m.x = pos.x;
    m.z = pos.z;

    const float decay = powf(0.003f, dt);
    m.knockX *= decay;
    m.knockZ *= decay;
}

// Brute cycle: walk toward the player; when close (4.5) and in sight, wind up for 0.6 s
// (flashing), charge in a straight line at 7.5 tiles/s for 0.5 s, rest 0.9 s, walk again.
void Monsters::UpdateBrute(Monster& m, const TileMap& map, float px, float pz, float sx, float sz,
    float dt, float& vx, float& vz)
{
    const MonsterDef& def = kMonster[(int)m.type];
    const float dx = px - m.x, dz = pz - m.z;
    const float d = sqrtf(dx * dx + dz * dz);
    m.stateTimer -= dt;

    switch (m.state)
    {
    case BruteWalk:
        vx = sx * def.speed;
        vz = sz * def.speed;
        if (d < 4.5f && m.stateTimer <= 0.0f && ClearLine(map, m.x, m.z, px, pz))
        {
            m.state = BruteWindUp;
            m.stateTimer = 0.6f;
            m.chargeAngle = atan2f(dz, dx);     // locked in: sidestep to dodge
        }
        break;
    case BruteWindUp:
        if (m.stateTimer <= 0.0f) { m.state = BruteCharge; m.stateTimer = 0.5f; }
        break;
    case BruteCharge:
        vx = cosf(m.chargeAngle) * 7.5f;
        vz = sinf(m.chargeAngle) * 7.5f;
        if (m.stateTimer <= 0.0f) { m.state = BruteRest; m.stateTimer = kBruteRestTime; }
        break;
    default:    // BruteRest
        if (m.stateTimer <= 0.0f) { m.state = BruteWalk; m.stateTimer = 1.0f; }
        break;
    }
}

// ---------------------------------------------------------------- combat

// Chomp Bomb: blows up where it stands (the dynamite bomb's fire, flash, ring, shake and boom).
// The player takes its attack inside the blast (step out during the fuse to dodge), other
// monsters in it take twice that; blocks are not touched. It is gone afterwards: blowing itself
// up gives no XP or drops (Damage still rewards a kill that set it off mid-fuse).
void Monsters::ChompExplode(Monster& m)
{
    const float x = m.x, z = m.z, r = kChompBlast;
    const int damage = m.attack;
    m.hp = 0.0f;                        // first, so the blast and chain blasts skip it
    m.atk = AtkReady;
    Juice::Explosion(x, z, r);
    Lighting::Flash(x, 1.2f, z, r * 4.0f, 0xffa050, 5.0f);
    if (Projectiles* projectiles = Manager::GetGameObj<Projectiles>())
        projectiles->AddRing(x, z, r, 0xffb35a);
    // its own loop, not HitInRadius: that removes the dead, and this can run inside a loop over
    // m_List (UpdateOne, a chain of blasts); the dead are removed after those loops as usual
    for (Monster& o : m_List)
    {
        if (&o == &m || o.hp <= 0.0f)
            continue;
        const float dx = o.x - x, dz = o.z - z, reach = r + kMonster[(int)o.type].radius;
        if (dx * dx + dz * dz <= reach * reach)
            Damage(o, (float)damage * 2.0f, x, z, 6.0f, false, Elem::None);
    }
    if (Player* player = Manager::GetGameObj<Player>())
    {
        const Vector3 p = player->GetPosition();
        const float dx = p.x - x, dz = p.z - z;
        if (dx * dx + dz * dz < (r + kPlayerHurtRadius) * (r + kPlayerHurtRadius))
            player->TakeDamage(damage, x, z, kMonster[(int)m.type].name);
    }
}

// Apply one hit: damage, white flash, wake up, knockback away from (fromX, fromZ).
// C6: the player's hits use the held weapon's element (weakness / resistance, then its status
// effect); chain hits use their target's weakness. Dead monsters stay in the list until
// RemoveDead, so callers can keep iterating (effects here never add or remove monsters).
bool Monsters::Damage(Monster& m, float damage, float fromX, float fromZ, float knock, bool attack,
                      Elem elem, bool chained)
{
    if (m.hp <= 0.0f)
        return false;
    const MonsterDef& def = kMonster[(int)m.type];
    Player* player = Manager::GetGameObj<Player>();
    if (elem == Elem::Count)
        elem = (attack && player) ? player->GetWeaponDef().elem : Elem::None;

    const float mult = (attack || chained) ? Elements::Multiplier(m.type, elem) : 1.0f;
    float dealt = (float)std::max(1, (int)roundf(damage * mult));
    bool executed = false;
    if (attack && player)
    {
        // Executioner: a hit that would leave it under 25% HP kills it instead
        if (player->IsExecutioner() && m.hp - dealt > 0.0f && (m.hp - dealt) / m.maxHp < 0.25f)
        {
            dealt = m.hp;
            executed = true;
            DebugUI::Log("Executed!");
        }
        if (player->HasVenom())
        {
            m.poison = std::max(m.poison, 3.0f);
            m.poisonTick = 0.0f;
        }
    }
    m.hp -= dealt;
    Juice::MonsterHit(m.x, def.height, m.z, (int)roundf(dealt),
                      attack && player && player->LastAttackWasCrit(), executed, !attack && !chained,
                      elem != Elem::None ? Elements::Color(elem) : 0u,
                      mult > 1.0f ? 1 : (mult < 1.0f ? -1 : 0));
    m.flash = 0.1f;
    m.awake = true;

    if (attack)
        ApplyElement(m, elem, damage, knock);      // may hit other monsters (shock chains)

    const float dx = m.x - fromX, dz = m.z - fromZ;
    const float dist = sqrtf(dx * dx + dz * dz);
    if (dist > 0.0f)
    {
        m.knockX += dx / dist * knock * def.knockback;
        m.knockZ += dz / dist * knock * def.knockback;
    }
    // P2 hit reaction: weapon hits squash it hard, burn / poison ticks only a little
    m.punch = std::max(m.punch, (attack || chained) ? 1.0f : 0.45f);
    m.punchX = dist > 0.0f ? dx / dist : 0.0f;
    m.punchZ = dist > 0.0f ? dz / dist : 0.0f;

    if (m.hp > 0.0f)
        return false;
    DebugUI::Log("You defeated the %s.", Tr(def.name));
    // a Chomp Bomb killed while its fuse burns goes off at once (no body left to dissolve)
    const bool blew = m.type == MonsterType::ChompBomb && m.atk == AtkWindUp;
    if (blew)
        ChompExplode(m);
    Juice::MonsterKilled(m.x, m.z, GooColor(m.type));
    if (!blew && Juice::GetSettings().deathDissolve && m_DissolvePS && m.fade > 0.05f)
    {
        // P5b: keep the sprite for a moment and burn it away (drawn in Draw, see m_Corpses)
        MonsterCorpse c;
        c.type = m.type;
        c.x = m.x; c.z = m.z;
        c.y = DrawY(m);
        c.fade = m.fade;
        c.frame = FrameFor(m);
        c.mirror = Mirror(m);
        c.t = 0.0f;
        if (m_Corpses.size() < 32)
            m_Corpses.push_back(c);
    }
    OnDeathEffects(m);                  // C6: burning spreads, frozen shatters
    if (player)
    {
        player->OnKill();               // Leech, kill count
        // C4: combat XP, more on deeper floors
        const int xp = KillXp(def.xp, m_FloorNo);
        char text[16];
        snprintf(text, sizeof(text), "+%d XP", xp);
        Juice::Number(m.x, def.height + 0.3f, m.z, text, 0xbbe07a);
        player->GainXp(xp, m.type);
    }
    // Drops: the monster's material table (each line rolled on its own, capped at 70%)
    // plus the 6% potion every monster has. They pop out and bounce like ore drops.
    // C6: poisoned by a Venom weapon = the whole table is rolled twice.
    Pickups* pickups = Manager::GetGameObj<Pickups>();
    if (pickups)
    {
        std::uniform_real_distribution<float> roll(0.0f, 1.0f);
        const MonsterDrops& table = kMonsterDrops[(int)m.type];
        const int rolls = (m.venomMarked && m.poison > 0.0f) ? 2 : 1;
        for (int r = 0; r < rolls; r++)
            for (int k = 0; k < table.count; k++)
            {
                const DropDef& d = table.drop[k];
                const bool sure = TutorialRun() && d.id == MatId::Gel;  // the tutorial: slimes always drop gel
                if (!sure && roll(m_Rng) >= std::min(d.chance, kMaxDropChance))
                    continue;
                const int n = std::uniform_int_distribution<int>(d.min, d.max)(m_Rng);
                pickups->Spawn(d.id, n, m.x, m.z);
            }
        if (roll(m_Rng) < kPotionDropChance)
            pickups->Spawn(MatId::Potion, 1, m.x, m.z);
    }
    return true;
}

// C6: the status part of an element hit. Statuses only land on a monster that survived the
// hit; a shock chain jumps even from a killing blow.
void Monsters::ApplyElement(Monster& m, Elem elem, float damage, float& knock)
{
    const Elements::Settings& es = Elements::GetSettings();
    const Player* player = Manager::GetGameObj<Player>();
    const float attack = player ? player->GetAttack() : 0.0f;
    const bool alive = m.hp > 0.0f;

    switch (elem)
    {
    case Elem::Fire:
        if (alive)
        {
            m.burn = es.burnTime;
            m.burnBase = 1 + m_FloorNo / 2 + (int)ceilf(attack * es.burnAttackScale);
        }
        break;

    case Elem::Frost:
        if (alive && m.frozen <= 0.0f)
        {
            m.chill++;
            m.chillTimer = es.chillReset;
            if (m.chill >= es.freezeStacks)
            {
                m.chill = 0;
                m.frozen = es.freezeTime;
                Juice::Number(m.x, kMonster[(int)m.type].height + 0.4f, m.z, Tr("Frozen!"), Elements::Color(Elem::Frost));
                VFX::FreezeEncase(m.x, m.z, kMonster[(int)m.type].height, kMonster[(int)m.type].radius, es.freezeTime);
            }
        }
        break;

    case Elem::Shock:
    {
        m.shocked = 1.0f;
        VFX::ShockHit(m.x, m.z, kMonster[(int)m.type].height);
        // Jump to the nearest monsters within chainRadius (each at most once)
        Monster* targets[8] = {};
        const int count = std::min(std::max(es.chainCount, 0), 8);
        int found = 0;
        for (int k = 0; k < count; k++)
        {
            Monster* best = nullptr;
            float bestD = es.chainRadius * es.chainRadius;
            for (Monster& o : m_List)
            {
                if (&o == &m || o.hp <= 0.0f)
                    continue;
                bool taken = false;
                for (int t = 0; t < found; t++)
                    taken = taken || targets[t] == &o;
                const float dx = o.x - m.x, dz = o.z - m.z;
                const float d = dx * dx + dz * dz;
                if (!taken && d < bestD)
                {
                    bestD = d;
                    best = &o;
                }
            }
            if (!best)
                break;
            targets[found++] = best;
        }
        for (int t = 0; t < found; t++)
        {
            Monster& o = *targets[t];
            Elements::AddLightning(m.uid, m.x, m.z, o.uid, o.x, o.z);
            VFX::ChainZap(m.x, m.z, o.x, o.z);      // a flickering bolt jumps between them
            Lighting::Flash(o.x, 0.8f, o.z, 2.5f, Elements::Color(Elem::Shock), 1.5f);
            Damage(o, damage * es.chainFraction, m.x, m.z, 1.0f, false, Elem::Shock, true);
        }
        break;
    }

    case Elem::Venom:
        if (alive)
        {
            m.poison = std::max(m.poison, es.poisonTime);
            m.poisonBonus = (int)ceilf(attack * es.poisonAttackScale);
            m.venomMarked = true;
        }
        break;

    case Elem::Earth:
        knock *= es.knockbackMultiplier;
        if (alive)
            m.stun = std::max(m.stun, es.staggerTime);
        VFX::EarthHit(m.x, m.z);        // dust and chips knocked off
        break;

    default:
        break;
    }
}

// C6: a burning monster that dies sets everything within burnSpreadRadius burning; a frozen
// one shatters for shatterFraction of its max HP to monsters within shatterRadius.
void Monsters::OnDeathEffects(const Monster& m)
{
    const Elements::Settings& es = Elements::GetSettings();
    const float mx = m.x, mz = m.z;         // copies: shatter hits below may change the list's monsters

    if (m.burn > 0.0f)
    {
        const int base = m.burnBase;
        Juice::Debris(mx, 0.4f, mz, Elements::Color(Elem::Fire), 10, 1.0f);
        for (Monster& o : m_List)
        {
            if (&o == &m || o.hp <= 0.0f)
                continue;
            const float dx = o.x - mx, dz = o.z - mz;
            if (dx * dx + dz * dz > es.burnSpreadRadius * es.burnSpreadRadius)
                continue;
            o.burn = es.burnTime;
            o.burnBase = std::max(o.burnBase, base);
            o.awake = true;
        }
    }

    if (m.frozen > 0.0f)
    {
        const float shatter = std::max(1.0f, roundf(m.maxHp * es.shatterFraction));
        const uint32_t ice = Elements::Color(Elem::Frost);
        Juice::Number(mx, kMonster[(int)m.type].height + 0.4f, mz, Tr("Shatter!"), ice, true);
        Juice::Debris(mx, 0.5f, mz, ice, 16, 1.2f);
        Lighting::Flash(mx, 0.8f, mz, 4.0f, ice, 2.0f);
        VFX::IceShatter(mx, mz, 1.0f);
        Projectiles* projectiles = Manager::GetGameObj<Projectiles>();
        if (projectiles)
            projectiles->AddRing(mx, mz, es.shatterRadius, ice, 0.35f);
        for (Monster& o : m_List)
        {
            if (&o == &m || o.hp <= 0.0f)
                continue;
            const float r = es.shatterRadius + kMonster[(int)o.type].radius;
            const float dx = o.x - mx, dz = o.z - mz;
            if (dx * dx + dz * dz <= r * r)
                Damage(o, shatter, mx, mz, 4.0f, false, Elem::Frost);
        }
    }
}

// Returns how many monsters the swing hit (killed or not): the player's swing uses it for its
// hit-stop, camera kick and shake, which every hit should get, not only kills.
int Monsters::HitInArc(float ox, float oz, float facing, float range, float arc, float damage)
{
    int hits = 0;
    for (Monster& m : m_List)
    {
        const MonsterDef& def = kMonster[(int)m.type];
        const float dx = m.x - ox, dz = m.z - oz;
        const float dist = sqrtf(dx * dx + dz * dz);
        if (dist >= range + def.radius)
            continue;
        if (dist >= 0.45f && AngleDiff(atan2f(dz, dx), facing) > arc * 0.5f + 0.25f)
            continue;   // outside the swing (anything closer than 0.45 always gets hit)
        if (m.hp <= 0.0f)
            continue;   // already dead this update (still in the list until RemoveDead)
        Damage(m, damage, ox, oz, 3.0f);
        hits++;
    }
    RemoveDead();
    return hits;
}

int Monsters::HitInRadius(float x, float z, float radius, float damage, float knock, float slow, bool attack,
                          Elem elem)
{
    int kills = 0;
    for (Monster& m : m_List)
    {
        const float dx = m.x - x, dz = m.z - z;
        const float r = radius + kMonster[(int)m.type].radius;
        if (dx * dx + dz * dz > r * r)
            continue;
        if (slow > 0.0f)
            m.slow = slow;
        if (Damage(m, damage, x, z, knock, attack, elem))
            kills++;
    }
    RemoveDead();
    return kills;
}

void Monsters::StunInRadius(float x, float z, float radius, float seconds, bool shock)
{
    for (Monster& m : m_List)
    {
        const float dx = m.x - x, dz = m.z - z;
        const float r = radius + kMonster[(int)m.type].radius;
        if (m.hp > 0.0f && dx * dx + dz * dz <= r * r)
        {
            m.stun = std::max(m.stun, seconds);
            if (shock)
                m.shocked = std::max(m.shocked, seconds);
            m.awake = true;
        }
    }
}

void Monsters::FreezeInRadius(float x, float z, float radius, float seconds)
{
    for (Monster& m : m_List)
    {
        const float dx = m.x - x, dz = m.z - z;
        const float r = radius + kMonster[(int)m.type].radius;
        if (m.hp > 0.0f && dx * dx + dz * dz <= r * r)
        {
            if (m.frozen <= 0.0f)
                VFX::FreezeEncase(m.x, m.z, kMonster[(int)m.type].height, kMonster[(int)m.type].radius, seconds);
            m.frozen = std::max(m.frozen, seconds);
            m.chill = 0;
            m.awake = true;
        }
    }
}

void Monsters::FreezeOnce(float x, float z, float extra, int hitId, float seconds)
{
    for (Monster& m : m_List)
    {
        if (m.lastHitId == hitId || m.hp <= 0.0f)
            continue;
        const float dx = m.x - x, dz = m.z - z;
        const float r = extra + kMonster[(int)m.type].radius;
        if (dx * dx + dz * dz < r * r)
        {
            m.lastHitId = hitId;
            if (m.frozen <= 0.0f)
                VFX::FreezeEncase(m.x, m.z, kMonster[(int)m.type].height, kMonster[(int)m.type].radius, seconds);
            m.frozen = std::max(m.frozen, seconds);
            m.chill = 0;
            m.awake = true;
            Juice::Number(m.x, kMonster[(int)m.type].height + 0.4f, m.z, Tr("Frozen!"), Elements::Color(Elem::Frost));
        }
    }
}

// A bolt or arrow (one hit): the closest monster it touches, on the floor or over its sprite
bool Monsters::HitAtPoint(float x, float z, float extra, float damage, float fromX, float fromZ)
{
    const TileMap* map = Manager::GetGameObj<TileMap>();
    Monster* best = nullptr;
    float bestD = FLT_MAX;
    for (Monster& m : m_List)
    {
        if (m.hp <= 0.0f)
            continue;
        const float d = BoltHitDist(m, map, x, z, extra);
        if (d >= 0.0f && d < bestD)
        {
            bestD = d;
            best = &m;
        }
    }
    if (!best)
        return false;
    Damage(*best, damage, fromX, fromZ, 3.0f);
    RemoveDead();
    return true;
}

int Monsters::HitPierce(float x, float z, float extra, float damage, int hitId, float fromX, float fromZ, int maxHits)
{
    const TileMap* map = Manager::GetGameObj<TileMap>();
    int hits = 0;
    for (Monster& m : m_List)
    {
        if (hits >= maxHits)
            break;
        if (m.lastHitId == hitId || m.hp <= 0.0f)
            continue;                   // already pierced by this bolt
        if (BoltHitDist(m, map, x, z, extra) >= 0.0f)
        {
            m.lastHitId = hitId;
            Damage(m, damage, fromX, fromZ, 3.0f);
            hits++;
        }
    }
    RemoveDead();
    return hits;
}

int Monsters::HitOnce(float x, float z, float extra, float damage, int hitId, float knock)
{
    int kills = 0;
    for (Monster& m : m_List)
    {
        if (m.lastHitId == hitId)
            continue;                   // already hit by this dash / wave
        const float dx = m.x - x, dz = m.z - z;
        const float r = extra + kMonster[(int)m.type].radius;
        if (dx * dx + dz * dz < r * r)
        {
            m.lastHitId = hitId;
            if (Damage(m, damage, x, z, knock))
                kills++;
        }
    }
    RemoveDead();
    return kills;
}

// Nearest monster within reach that the player can see (for keyboard auto-aim).
bool Monsters::FindTarget(float x, float z, float reach, float& angle) const
{
    const TileMap* map = Manager::GetGameObj<TileMap>();
    float best = reach;
    bool found = false;
    for (const Monster& m : m_List)
    {
        const float dx = m.x - x, dz = m.z - z;
        const float d = sqrtf(dx * dx + dz * dz);
        if (d < best && (!map || ClearLine(*map, x, z, m.x, m.z)))
        {
            best = d;
            angle = atan2f(dz, dx);
            found = true;
        }
    }
    return found;
}

void Monsters::RemoveDead()
{
    for (size_t i = 0; i < m_List.size();)
    {
        if (m_List[i].hp <= 0.0f)
        {
            m_List[i] = m_List.back();      // swap-and-pop
            m_List.pop_back();
        }
        else
            i++;
    }
}

void Monsters::KillAll()
{
    m_List.clear();
    m_Corpses.clear();
}

void Monsters::ApplyStatusAll(Elem elem)
{
    const Elements::Settings& es = Elements::GetSettings();
    for (Monster& m : m_List)
    {
        m.awake = true;
        if (elem == Elem::Fire)  { m.burn = es.burnTime; m.burnBase = std::max(m.burnBase, 1 + m_FloorNo / 2); }
        if (elem == Elem::Frost) { m.frozen = es.freezeTime; m.chill = 0; }
        if (elem == Elem::Venom) { m.poison = es.poisonTime; m.venomMarked = true; }
    }
}

int Monsters::AwakeCount() const
{
    int n = 0;
    for (const Monster& m : m_List)
        if (m.awake)
            n++;
    return n;
}

// ---------------------------------------------------------------- drawing

// Animation frame (column of the monster's atlas row): the idle loop with the sheet's frame
// times, each monster out of step with the others (m.phase), or an attack pose that follows
// the telegraph: 4 wind-up, 5 strike (lunge / charge), 6 and 7 as it recovers, then idle again.
int Monsters::FrameFor(const Monster& m) const
{
    const MonsterArt& art = kMonsterArt[(int)m.type];
    if (m.type == MonsterType::ChompBomb)
    {
        // idle art only: front 0-3, side 4-7, back 8-11; while the fuse burns the loop runs 3x as
        // fast with the squeezed-shut "> <" face (Squint): front 12-15, side 16-19 (back: no face)
        const bool fuse = m.atk == AtkWindUp;
        const float speed = fuse ? 3.0f : 1.0f;
        const int loop = art.idleMs[0] + art.idleMs[1] + art.idleMs[2] + art.idleMs[3];
        int t = (int)((m_Time * speed + m.phase) * 1000.0f) % std::max(1, loop);
        int f = 0;
        while (f < 3 && t >= art.idleMs[f])
            t -= art.idleMs[f++];
        static const int kBase[2][3] = { { 0, 4, 8 }, { 12, 16, 8 } };
        return (m.frozen > 0.0f ? 0 : f) + kBase[fuse ? 1 : 0][std::min<int>(m.view, 2)];
    }
    float since = -1.0f;                // seconds since the strike ended (recovering)
    if (m.type == MonsterType::Brute)
    {
        if (m.state == BruteWindUp) return 4;
        if (m.state == BruteCharge) return 5;
        if (m.state == BruteRest)   since = kBruteRestTime - m.stateTimer;
    }
    else
    {
        if (m.atk == AtkWindUp) return 4;
        if (m.atk == AtkLunge)  return 5;
        if (m.atk == AtkRecover) since = kAttack[(int)m.type].recover - m.atkTimer;
    }
    if (since >= 0.0f)
    {
        const float a = art.attackMs[2] * 0.001f, b = a + art.attackMs[3] * 0.001f;
        if (since < a) return 6;
        if (since < b) return 7;
    }
    if (m.frozen > 0.0f)
        return 0;                       // frozen solid: holds still
    const int loop = art.idleMs[0] + art.idleMs[1] + art.idleMs[2] + art.idleMs[3];
    int t = (int)((m_Time + m.phase) * 1000.0f) % std::max(1, loop);
    for (int f = 0; f < 4; f++)
    {
        if (t < art.idleMs[f])
            return f;
        t -= art.idleMs[f];
    }
    return 0;
}

// Mirror the art so it faces the way the monster goes: the Lantern Depths art faces right; the
// Chomp Bomb's side view faces left, and its front and back views are never mirrored
bool Monsters::Mirror(const Monster& m)
{
    if (m.type == MonsterType::ChompBomb)
        return m.view == 1 && !m.faceLeft;
    return m.faceLeft;
}

// Feet height: flyers hover (and bob a little), slimes hop
float Monsters::DrawY(const Monster& m) const
{
    const float hover = kMonsterArt[(int)m.type].hover;
    if (hover > 0.0f)
        return hover + sinf(m_Time * 11.0f + m.phase) * 0.06f;
    if (IsSlimeLike(m.type))
    {
        const float hop = std::min(1.0f, sqrtf(m.velX * m.velX + m.velZ * m.velZ) / 4.6f);
        return sinf(hop * XM_PI) * 0.18f;
    }
    return 0.0f;
}

void Monsters::Draw()
{
    Camera* camera = Manager::GetGameObj<Camera>();
    if (!camera || (m_List.empty() && m_Corpses.empty()))
        return;

    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ctx->IASetInputLayout(m_LitLayout);         // sprites are lit (M7)
    ctx->VSSetShader(m_LitVS, NULL, 0);
    ctx->PSSetShader(m_LitPS, NULL, 0);
    ctx->PSSetShaderResources(0, 1, &m_Atlas);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);

    // Swap in the point sampler, remember the renderer's one to put back afterwards.
    ID3D11SamplerState* oldSampler = nullptr;
    ctx->PSGetSamplers(0, 1, &oldSampler);
    ctx->PSSetSamplers(0, 1, &m_PointSampler);
    Renderer::SetATCEnable(true);       // transparent pixels are cut out, so depth sorting just works

    // Billboard: copy the camera's rotation so sprites always face it.
    XMMATRIX invView = XMMatrixInverse(nullptr, camera->GetViewMatrix());
    invView.r[3] = XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f);
    // Camera right on the floor: which way a hit tilts a sprite on screen
    const float rightX = XMVectorGetX(invView.r[0]), rightZ = XMVectorGetZ(invView.r[0]);
    static unsigned int s_DrawFrame = 0;
    s_DrawFrame++;
    const bool frozenFrame = HitStopTimer() > 0.0f;

    UINT stride = sizeof(VERTEX_3D);
    UINT offset = 0;
    MATERIAL material{};
    material.Ambient = XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f);
    material.TextureEnable = TRUE;
    material.Emission = XMFLOAT4(0.0f, 0.0f, 0.0f, 1.0f);      // w = 1: camera-facing sprite (upward normal)

    const float alpha = Manager::GetRenderAlpha();
    for (const Monster& m : m_List)
    {
        if (m.fade <= 0.01f)
            continue;                   // fog of war: out of sight (faded out)
        float bx, by, bz;               // where to draw it this frame (Blend.h)
        m.blend.At(m.x, 0.0f, m.z, alpha, bx, by, bz);
        const MonsterArt& art = kMonsterArt[(int)m.type];
        const float y = DrawY(m);
        float squash = 1.0f;
        if (IsSlimeLike(m.type))
            squash = 1.0f - std::min(1.0f, sqrtf(m.velX * m.velX + m.velZ * m.velZ) / 4.6f) * 0.15f;

        // Brute wind-up: shakes and flickers white as a warning
        const bool windUp = m.type == MonsterType::Brute && m.state == BruteWindUp;
        float shakeX = windUp ? sinf(m_Time * 90.0f) * 0.04f : 0.0f;
        // P2: during hit-stop a monster that was just hit vibrates (the world is frozen, it is not)
        if (frozenFrame && m.flash > 0.0f)
            shakeX += (s_DrawFrame & 1) ? 0.035f : -0.035f;
        // P2 hit squash: wide and short, tilted away from the hit, springing back with a little
        // overshoot (p * cos(...) dips below 0 near the end: a small stretch)
        const float p = m.punch;
        const float punch = p > 0.0f ? p * cosf((1.0f - p) * 2.5f) : 0.0f;
        const float side = m.punchX * rightX + m.punchZ * rightZ;
        float squashX = 1.0f + 0.25f * punch, squashY = 1.0f - 0.2f * punch;
        const float tilt = -side * 0.3f * punch;
        // P3 attack telegraph: crouch and glow red more and more through the wind-up (shivering
        // near the end), then stretch during the lunge
        float warn = 0.0f;
        if (m.type != MonsterType::Brute)
        {
            if (m.atk == AtkWindUp)
                warn = 1.0f - std::max(0.0f, m.atkTimer) / std::max(0.01f, kAttack[(int)m.type].windUp);
            else if (m.atk == AtkLunge)
            {
                squashX *= 0.9f;
                squashY *= 1.12f;
            }
        }
        const bool fuse = m.type == MonsterType::ChompBomb && warn > 0.0f;
        if (fuse)
        {
            squashX *= 1.0f + 0.3f * warn;              // Chomp Bomb: swells up as the fuse burns
            squashY *= 1.0f + 0.15f * warn;
        }
        else
        {
            squashX *= 1.0f + 0.12f * warn;
            squashY *= 1.0f - 0.18f * warn;
        }
        if (warn > 0.6f)
            shakeX += sinf(m_Time * 80.0f) * 0.02f * warn;
        // brute wind-up: white flicker; Chomp Bomb fuse: white and red, faster and faster
        const bool flicker = (windUp && ((int)(m_Time / 0.07f) % 2) == 0) ||
                             (fuse && ((int)(m_Time / (0.2f - 0.15f * warn)) % 2) == 0);

        const float bright = (m.flash > 0.0f || flicker) ? 4.0f : 1.0f;     // hit flash
        material.Diffuse = XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f);
        // Hit flash / brute warning: glow white whatever the lighting (M7: emission, not brightness)
        const float glow = bright > 1.0f ? 1.0f : 0.0f;
        material.Emission = XMFLOAT4(glow, glow, glow, 1.0f);
        // C6 status tints (emission adds the colour; w stays 1 for camera-facing sprites)
        if (bright == 1.0f)
        {
            if (m.frozen > 0.0f)
            {
                material.Diffuse = XMFLOAT4(0.6f, 1.1f, 1.4f, 1.0f);           // frozen #4ab8e0
                material.Emission = XMFLOAT4(0.29f, 0.72f, 0.88f, 1.0f);
            }
            else if (m.burn > 0.0f)
            {
                const bool hot = ((int)(m_Time / 0.08f + m.phase * 3.0f) % 2) == 0;
                material.Emission = hot ? XMFLOAT4(0.60f, 0.23f, 0.0f, 1.0f)  // burning #9a3a00 / #5a1a00
                                        : XMFLOAT4(0.35f, 0.10f, 0.0f, 1.0f);
            }
            else if (m.slow > 0.0f)
                material.Diffuse = XMFLOAT4(0.55f, 1.3f, 1.6f, 1.0f);          // Frost Nova slow: icy tint
            else if (m.chill > 0)
                material.Emission = XMFLOAT4(0.12f, 0.42f, 0.48f, 1.0f);       // chilled #1f6a7a
            else if (m.poison > 0.0f)
                material.Emission = XMFLOAT4(0.16f, 0.29f, 0.06f, 1.0f);       // poisoned #2a4a10
        }
        if (warn > 0.0f && bright == 1.0f)
        {
            // flickers in the last third so the moment to dodge is readable
            const float pulse = (warn > 0.66f && ((int)(m_Time / 0.05f) % 2) == 0) ? 0.6f : 1.0f;
            const float g = warn * pulse;
            material.Emission = XMFLOAT4(std::max(material.Emission.x, 0.95f * g),
                std::max(material.Emission.y, 0.25f * g), std::max(material.Emission.z, 0.12f * g), 1.0f);
        }
        // Fade in / out of sight toward black, like the fog of war around it (w stays 1)
        material.Diffuse.x *= m.fade; material.Diffuse.y *= m.fade; material.Diffuse.z *= m.fade;
        material.Emission.x *= m.fade; material.Emission.y *= m.fade; material.Emission.z *= m.fade;
        Renderer::SetMaterial(material);
        if (!Culling::SphereVisible(bx, y + art.cell * 0.4f, bz, art.cell * 0.75f))
            continue;                   // frustum culling: off screen
        Renderer::SetWorldMatrix(XMMatrixScaling(art.cell * squashX, art.cell * squash * squashY, 1.0f) *
            XMMatrixRotationZ(tilt) * invView * XMMatrixTranslation(bx + shakeX, y, bz));
        ctx->IASetVertexBuffers(0, 1, &m_FrameVB[(int)m.type][FrameFor(m)][Mirror(m) ? 1 : 0], &stride, &offset);
        ctx->Draw(4, 0);
    }
    // P5b death dissolve: the sprite loses its pixels in random order, each one glowing in the
    // monster's goo colour just before it goes. Rises a little and leans back as it burns.
    if (!m_Corpses.empty() && m_DissolvePS)
    {
        ctx->PSSetShader(m_DissolvePS, NULL, 0);
        for (const MonsterCorpse& c : m_Corpses)
        {
            const MonsterArt& art = kMonsterArt[(int)c.type];
            if (!Culling::SphereVisible(c.x, c.y + art.cell * 0.4f, c.z, art.cell * 0.75f))
                continue;
            float r, g, b;
            const uint32_t goo = Lighten(GooColor(c.type));
            r = ((goo >> 16) & 0xFF) / 255.0f; g = ((goo >> 8) & 0xFF) / 255.0f; b = (goo & 0xFF) / 255.0f;
            const float e = 2.5f * c.fade;          // edge glow, bright enough to bloom
            material.Diffuse = XMFLOAT4(c.fade, c.fade, c.fade, 1.0f);
            material.Emission = XMFLOAT4(0.25f * c.fade * (1.0f - c.t), 0.25f * c.fade * (1.0f - c.t),
                0.25f * c.fade * (1.0f - c.t), 1.0f);   // starts with the white kill flash
            material.Specular = XMFLOAT4(r * e, g * e, b * e, c.t);   // rgb = edge glow, w = how much is gone
            Renderer::SetMaterial(material);
            const float sx = 1.0f + 0.15f * c.t, sy = 1.0f - 0.1f * c.t;
            Renderer::SetWorldMatrix(XMMatrixScaling(art.cell * sx, art.cell * sy, 1.0f) *
                invView * XMMatrixTranslation(c.x, c.y + 0.12f * c.t, c.z));
            ctx->IASetVertexBuffers(0, 1, &m_FrameVB[(int)c.type][c.frame][c.mirror ? 1 : 0], &stride, &offset);
            ctx->Draw(4, 0);
        }
        material.Specular = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);
    }
    // HP bars over hurt monsters (Comic Noir): a white outline behind, a dark background, a
    // bright red fill nudged toward the camera. Unlit, so they stay readable in the dark.
    ctx->IASetInputLayout(m_VertexLayout);
    ctx->VSSetShader(m_VertexShader, NULL, 0);
    ctx->PSSetShader(m_PixelShader, NULL, 0);
    material.TextureEnable = FALSE;
    material.Emission = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);
    for (const Monster& m : m_List)
    {
        if (m.hp >= m.maxHp)
            continue;
        if (m.fade < 0.3f)
            continue;                   // no HP bars for monsters out of sight
        float bx, by, bz;
        m.blend.At(m.x, 0.0f, m.z, alpha, bx, by, bz);
        const MonsterArt& art = kMonsterArt[(int)m.type];
        const float barY = art.hover + art.cell * art.originY / kArtCell + 0.05f;   // just over the top of the cell
        if (!Culling::SphereVisible(bx, barY, bz, 0.4f))
            continue;                   // frustum culling
        const float w = 0.6f, h = 0.09f, border = 0.02f;
        const float f = std::max(0.0f, m.hp / m.maxHp);
        ctx->IASetVertexBuffers(0, 1, &m_BarVB, &stride, &offset);

        // the outline: a slightly bigger white quad pushed a little away from the camera
        material.Diffuse = XMFLOAT4(0.95f * m.fade, 0.95f * m.fade, 0.95f * m.fade, 1.0f);
        Renderer::SetMaterial(material);
        Renderer::SetWorldMatrix(XMMatrixScaling(w + border * 2.0f, h + border * 2.0f, 1.0f) *
            XMMatrixTranslation(0.0f, -border, 0.01f) * invView * XMMatrixTranslation(bx, barY, bz));
        ctx->Draw(4, 0);

        material.Diffuse = XMFLOAT4(0.05f, 0.03f, 0.03f, 1.0f);
        Renderer::SetMaterial(material);        // already dark: no fade needed
        Renderer::SetWorldMatrix(XMMatrixScaling(w, h, 1.0f) *
            invView * XMMatrixTranslation(bx, barY, bz));
        ctx->Draw(4, 0);

        material.Diffuse = XMFLOAT4(1.0f * m.fade, 0.23f * m.fade, 0.23f * m.fade, 1.0f);   // the HUD's HP red
        Renderer::SetMaterial(material);
        Renderer::SetWorldMatrix(XMMatrixScaling(w * f, h, 1.0f) *
            XMMatrixTranslation(-(1.0f - f) * w * 0.5f, 0.0f, -0.01f) *
            invView * XMMatrixTranslation(bx, barY, bz));
        ctx->Draw(4, 0);
    }

    Renderer::SetATCEnable(false);
    ctx->PSSetSamplers(0, 1, &oldSampler);
    if (oldSampler)
        oldSampler->Release();          // PSGetSamplers added a reference
}

// Shadow pass (M8): monsters as alpha-tested quads, so their silhouettes
// cast shadows. They face the camera (last frame's view), exactly as they are drawn.
void Monsters::DrawShadow()
{
    Camera* camera = Manager::GetGameObj<Camera>();
    if (!camera || m_List.empty())
        return;

    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ctx->IASetInputLayout(m_LitLayout);
    ctx->VSSetShader(m_LitVS, NULL, 0);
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

    for (const Monster& m : m_List)
    {
        if (m.fade < 0.5f)
            continue;                   // hidden monsters must not give themselves away by their shadow
        float bx, by, bz;
        m.blend.At(m.x, 0.0f, m.z, Manager::GetRenderAlpha(), bx, by, bz);
        const MonsterArt& art = kMonsterArt[(int)m.type];
        const float y = DrawY(m);
        if (!Culling::SphereVisible(bx, y + art.cell * 0.4f, bz, art.cell * 0.75f))
            continue;                   // outside this shadow camera (moon box or lamp cube face)
        Renderer::SetWorldMatrix(XMMatrixScaling(art.cell, art.cell, 1.0f) *
            invView * XMMatrixTranslation(bx, y, bz));
        ctx->IASetVertexBuffers(0, 1, &m_FrameVB[(int)m.type][FrameFor(m)][Mirror(m) ? 1 : 0], &stride, &offset);
        ctx->Draw(4, 0);
    }

    ctx->PSSetSamplers(0, 1, &oldSampler);
    if (oldSampler)
        oldSampler->Release();
}
