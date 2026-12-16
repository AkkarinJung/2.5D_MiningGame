// Projectiles.cpp
// Bolt flight (3 substeps per tick against the grid, then monster circles), bomb arcs
// and explosions (monsters and blocks in the radius), and the effect rings.
// Mining goes through Player::MineTile so the pickaxe gate and drops work the same as swings.

#include "main.h"
#include "renderer.h"
#include "manager.h"
#include "Camera.h"
#include "Player.h"
#include "TileMap.h"
#include "Monsters.h"
#include "Projectiles.h"
#include "SpriteAtlas.h"
#include "GameState.h"
#include "VFX.h"
#include "ElementData.h"
#include "Lighting.h"
#include "Juice.h"
#include "Culling.h"
#include "Util.h"
#include <cmath>
#include <algorithm>

namespace
{
    const SpriteDef kBoltSprite =
    {
        { "........", "...ww...", "..wppw..", ".wppppw.", ".wppppw.", "..wppw..", "...ww...", "........" },
        { { 'w', 0xffffff },{ 'p', 0xb8b8b8 },{ 0, 0 },{ 0, 0 } }      // white: tinted by the bolt's colour
    };
    const SpriteDef kBombSprite =
    {
        { "......f.", ".....k..", "..rrrk..", ".rrrrr..", ".rdrrr..", ".rrrrr..", "..rrr...", "........" },
        { { 'r', 0xb8443c },{ 'd', 0x7a2a24 },{ 'f', 0xfff3b0 },{ 'k', 0x3b3337 } }
    };

    template<typename T>
    void SwapRemove(std::vector<T>& list, size_t i)
    {
        list[i] = list.back();
        list.pop_back();
    }
}

void Projectiles::Init()
{
    m_Layer = 1;
    m_Bolts.reserve(32);
    m_Waves.reserve(16);
    m_Bombs.reserve(8);
    m_Rings.reserve(16);

    Renderer::CreateVertexShader(&m_VertexShader, &m_VertexLayout, "shader\\unlitTextureVS.cso");
    Renderer::CreatePixelShader(&m_PixelShader, "shader\\unlitTexturePS.cso");

    const SpriteDef* sprites[2] = { &kBoltSprite, &kBombSprite };
    m_Atlas = SpriteAtlas::Build(sprites, 2);
    m_BoltVB = SpriteAtlas::CreateQuad(0, 2);
    m_BombVB = SpriteAtlas::CreateQuad(1, 2);
    m_PointSampler = SpriteAtlas::CreatePointSampler();

    // Ring texture: a soft white circle outline; the material colour tints it.
    const int size = 64;
    std::vector<uint32_t> pixels(size * size);
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++)
        {
            const float dx = (x + 0.5f) / (size * 0.5f) - 1.0f, dy = (y + 0.5f) / (size * 0.5f) - 1.0f;
            const float d = sqrtf(dx * dx + dy * dy);
            const float a = std::max(0.0f, 1.0f - fabsf(d - 0.88f) / 0.1f);
            pixels[y * size + x] = ((uint32_t)(a * 255.0f) << 24) | 0x00FFFFFFu;
        }
    D3D11_TEXTURE2D_DESC td{};
    td.Width = td.Height = size;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = pixels.data();
    init.SysMemPitch = size * 4;
    ID3D11Texture2D* texture = nullptr;
    Renderer::GetDevice()->CreateTexture2D(&td, &init, &texture);
    assert(texture);
    Renderer::GetDevice()->CreateShaderResourceView(texture, nullptr, &m_RingTexture);
    texture->Release();

    // Arrow texture (toon): pointing +x, a steel head on the right, a wooden shaft, white
    // fletching on the left, all with a dark outline. Drawn untinted; the element shows in its VFX trail.
    {
        const int aw = 128, ah = 32;
        std::vector<uint32_t> px(aw * ah, 0u);
        auto put = [&](int x, int y, uint32_t abgr) { if (x >= 0 && x < aw && y >= 0 && y < ah) px[y * aw + x] = abgr; };
        auto inside = [&](float u, float v, int& part)      // u 0..1 along, v -1..1 across
            {
                const float av = fabsf(v);
                if (u > 0.78f && av < (1.0f - u) / 0.22f * 0.85f) { part = 0; return true; }            // head
                if (u > 0.06f && u <= 0.8f && av < 0.12f) { part = 1; return true; }                    // shaft
                if (u <= 0.3f && u > 0.02f)                                                              // fletching
                {
                    const float k = (u - 0.02f) / 0.28f;
                    if (av >= 0.12f && av < 0.12f + 0.75f * (1.0f - k)) { part = 2; return true; }   // vanes: widest at the tail
                }
                return false;
            };
        const uint32_t kCol[3] = { 0xffd8d0c8u, 0xff2a5a8cu, 0xfff4f4f4u };     // ABGR: steel, wood, feather
        for (int y = 0; y < ah; y++)
            for (int x = 0; x < aw; x++)
            {
                const float u = (x + 0.5f) / aw, v = ((y + 0.5f) / ah) * 2.0f - 1.0f;
                int part = 0;
                if (inside(u, v, part))
                {
                    // dark outline: any neighbour outside the shape
                    bool edge = false;
                    for (int dy = -1; dy <= 1 && !edge; dy++)
                        for (int dx = -1; dx <= 1 && !edge; dx++)
                        {
                            int p2 = 0;
                            edge = !inside((x + dx + 0.5f) / aw, ((y + dy + 0.5f) / ah) * 2.0f - 1.0f, p2);
                        }
                    put(x, y, edge ? 0xff1a1410u : kCol[part]);
                }
            }
        D3D11_TEXTURE2D_DESC ad = td;
        ad.Width = aw;
        ad.Height = ah;
        D3D11_SUBRESOURCE_DATA ai{};
        ai.pSysMem = px.data();
        ai.SysMemPitch = aw * 4;
        ID3D11Texture2D* at = nullptr;
        if (SUCCEEDED(Renderer::GetDevice()->CreateTexture2D(&ad, &ai, &at)) && at)
        {
            Renderer::GetDevice()->CreateShaderResourceView(at, nullptr, &m_ArrowTexture);
            at->Release();
        }
    }

    // Knife texture (toon), pointing +x: a bright steel blade with a darker edge line, a small
    // guard and a dark leather handle, outlined like the arrow
    {
        const int kw = 64, kh = 32;
        std::vector<uint32_t> px(kw * kh, 0u);
        auto part = [](float u, float v) -> int     // u 0..1 along, v -1..1 across; -1 = outside
            {
                const float av = fabsf(v);
                if (u > 0.42f && av < 0.34f * std::min(1.0f, (1.0f - u) / 0.25f) + 0.02f)
                    return v < -0.08f ? 1 : 0;                              // blade (lower half the darker edge)
                if (u > 0.36f && u <= 0.44f && av < 0.5f) return 2;          // guard
                if (u > 0.06f && u <= 0.38f && av < 0.17f) return 3;         // handle
                if (u > 0.02f && u <= 0.08f && av < 0.24f) return 2;         // pommel
                return -1;
            };
        const uint32_t kCol[4] = { 0xfff4eee8u, 0xffc8bcb0u, 0xff48a8d8u, 0xff22324au };    // ABGR: blade, edge, brass, leather
        for (int y = 0; y < kh; y++)
            for (int x = 0; x < kw; x++)
            {
                const float u = (x + 0.5f) / kw, v = ((y + 0.5f) / kh) * 2.0f - 1.0f;
                const int p = part(u, v);
                if (p < 0)
                    continue;
                bool edge = false;
                for (int dy = -1; dy <= 1 && !edge; dy++)
                    for (int dx = -1; dx <= 1 && !edge; dx++)
                        edge = part((x + dx + 0.5f) / kw, ((y + dy + 0.5f) / kh) * 2.0f - 1.0f) < 0;
                px[y * kw + x] = edge ? 0xff1a1410u : kCol[p];
            }
        D3D11_TEXTURE2D_DESC kd = td;
        kd.Width = kw;
        kd.Height = kh;
        D3D11_SUBRESOURCE_DATA ki{};
        ki.pSysMem = px.data();
        ki.SysMemPitch = kw * 4;
        ID3D11Texture2D* kt = nullptr;
        if (SUCCEEDED(Renderer::GetDevice()->CreateTexture2D(&kd, &ki, &kt)) && kt)
        {
            Renderer::GetDevice()->CreateShaderResourceView(kt, nullptr, &m_KnifeTexture);
            kt->Release();
        }
    }

    // Flat unit quad on the floor, centred on the origin, facing up
    const XMFLOAT3 up(0, 1, 0);
    const XMFLOAT4 white(1, 1, 1, 1);
    VERTEX_3D v[4];
    v[0] = { XMFLOAT3(-0.5f, 0,  0.5f), up, white, XMFLOAT2(0, 0) };
    v[1] = { XMFLOAT3(0.5f, 0,  0.5f), up, white, XMFLOAT2(1, 0) };
    v[2] = { XMFLOAT3(-0.5f, 0, -0.5f), up, white, XMFLOAT2(0, 1) };
    v[3] = { XMFLOAT3(0.5f, 0, -0.5f), up, white, XMFLOAT2(1, 1) };
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.ByteWidth = sizeof(v);
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA vd{};
    vd.pSysMem = v;
    Renderer::GetDevice()->CreateBuffer(&bd, &vd, &m_RingVB);
}

void Projectiles::Uninit()
{
    SafeRelease(m_BoltVB);
    SafeRelease(m_ArrowTexture);
    SafeRelease(m_KnifeTexture);
    SafeRelease(m_BombVB);
    SafeRelease(m_RingVB);
    SafeRelease(m_Atlas);
    SafeRelease(m_RingTexture);
    SafeRelease(m_PointSampler);
    SafeRelease(m_VertexLayout);
    SafeRelease(m_VertexShader);
    SafeRelease(m_PixelShader);

    GameObject::Uninit();
}

void Projectiles::Clear()
{
    m_Bolts.clear();
    m_Waves.clear();
    m_Bombs.clear();
    m_Rings.clear();
    m_Stuck.clear();
}

void Projectiles::FireBolt(float x, float z, float angle, float damage, float mine,
                           float speed, int pierce, float burst, uint32_t rgb, float life, bool arrow, bool knife, bool javelin)
{
    Monsters* monsters = Manager::GetGameObj<Monsters>();
    speed = std::max(speed, 1.0f);
    Bolt b;
    b.x = x + cosf(angle) * 0.3f;
    b.z = z + sinf(angle) * 0.3f;
    b.vx = cosf(angle) * speed;
    b.vz = sinf(angle) * speed;
    b.life = life > 0.0f ? life : 12.0f / speed;   // about 12 tiles whatever the speed
    b.damage = damage;
    b.mine = mine;
    b.hitsLeft = pierce < 0 ? 100000 : 1 + pierce;     // pierce < 0: through everything
    b.hitId = (pierce != 0 && monsters) ? monsters->NewHitId() : -1;
    b.burst = burst;
    b.r = ((rgb >> 16) & 0xFF) / 255.0f;
    b.g = ((rgb >> 8) & 0xFF) / 255.0f;
    b.b = (rgb & 0xFF) / 255.0f;
    b.fire = rgb == kElem[(int)Elem::Fire].color;
    b.venom = rgb == kElem[(int)Elem::Venom].color;
    b.earth = rgb == kElem[(int)Elem::Earth].color;
    b.frost = rgb == kElem[(int)Elem::Frost].color;
    b.shock = rgb == kElem[(int)Elem::Shock].color;
    b.arrow = arrow || javelin;     // a javelin flies, hits and sticks like an arrow, only bigger
    b.knife = knife;
    b.javelin = javelin;
    b.arcane = rgb == 0xb090ff && !arrow && !knife;    // Player::DoAttack's colour for a bolt with no element
    b.hostile = false;
    b.source = nullptr;
    m_Bolts.push_back(b);
}

void Projectiles::FireHostileOrb(float x, float z, float angle, int damage, float speed, float range, uint32_t rgb,
                                 const char* source)
{
    FireBolt(x, z, angle, (float)damage, 0.0f, speed, 0, 0.0f, rgb, range / std::max(speed, 1.0f));
    Bolt& b = m_Bolts.back();
    b.hitId = -1;
    b.hostile = true;
    b.source = source ? source : kMonster[(int)MonsterType::Witch].name;
}

void Projectiles::SoftBlast(float x, float z, float radius, float damage, uint32_t rgb, float mine)
{
    AddRing(x, z, radius, rgb, 0.3f);
    Lighting::Flash(x, 1.0f, z, radius * 3.0f, rgb, 2.0f);
    Juice::Debris(x, 0.3f, z, rgb, 8, 1.0f);
    Juice::Shake(0.1f);

    Monsters* monsters = Manager::GetGameObj<Monsters>();
    if (monsters)
        monsters->HitInRadius(x, z, radius, damage, 3.0f);

    Player* player = Manager::GetGameObj<Player>();
    if (mine <= 0.0f || !player)
        return;
    for (int tz = (int)floorf(z - radius); tz <= (int)floorf(z + radius); tz++)
        for (int tx = (int)floorf(x - radius); tx <= (int)floorf(x + radius); tx++)
        {
            if (tx < 1 || tz < 1 || tx >= TileMap::W - 1 || tz >= TileMap::H - 1)
                continue;
            const float dx = tx + 0.5f - x, dz = tz + 0.5f - z;
            if (sqrtf(dx * dx + dz * dz) <= radius + 0.3f)
                player->MineTile(tx, tz, mine);
        }
}

void Projectiles::EndBolt(const Bolt& b)
{
    if (b.burst > 0.0f)
    {
        const uint32_t rgb = ((uint32_t)(b.r * 255.0f) << 16) | ((uint32_t)(b.g * 255.0f) << 8) | (uint32_t)(b.b * 255.0f);
        SoftBlast(b.x, b.z, b.burst, ceilf(b.damage * 0.7f), rgb);
    }
}

void Projectiles::ThrowBomb(float x, float z, float targetX, float targetZ, float radius, float damage, float mine)
{
    Bomb b;
    b.startX = b.x = x;
    b.startZ = b.z = z;
    b.targetX = targetX;
    b.targetZ = targetZ;
    b.y = 0.0f;
    b.t = 0.0f;
    b.duration = 0.65f;
    b.radius = radius;
    b.damage = damage;
    b.mine = mine;
    b.visible = true;
    m_Bombs.push_back(b);
}

void Projectiles::QueueExplosion(float x, float z, float delay, float radius, float damage, float mine)
{
    ThrowBomb(x, z, x, z, radius, damage, mine);
    m_Bombs.back().duration = delay;
    m_Bombs.back().visible = false;
}

void Projectiles::FireWave(float x, float z, float angle, float damage, float mine)
{
    Monsters* monsters = Manager::GetGameObj<Monsters>();
    Wave w;
    w.x = x;
    w.z = z;
    w.vx = cosf(angle) * 9.0f;
    w.vz = sinf(angle) * 9.0f;
    w.life = 0.5f;
    w.damage = damage;
    w.mine = mine;
    w.hitId = monsters ? monsters->NewHitId() : 0;
    m_Waves.push_back(w);
}

void Projectiles::AddRing(float x, float z, float radius, uint32_t rgb, float life)
{
    Ring r;
    r.x = x;
    r.z = z;
    r.radius = radius;
    r.t = 0.0f;
    r.life = life;
    r.r = ((rgb >> 16) & 0xFF) / 255.0f;
    r.g = ((rgb >> 8) & 0xFF) / 255.0f;
    r.b = (rgb & 0xFF) / 255.0f;
    m_Rings.push_back(r);
}

void Projectiles::Explode(float x, float z, float radius, float damage, float mine)
{
    AddRing(x, z, radius, 0xffb35a);
    Lighting::Flash(x, 1.2f, z, radius * 4.0f, 0xffa050, 5.0f);     // M7: explosion flash

    Juice::Explosion(x, z, radius);                 // flash, fire, smoke, debris, shake, hit-stop

    Monsters* monsters = Manager::GetGameObj<Monsters>();
    if (monsters)
        monsters->HitInRadius(x, z, radius, damage, 6.0f);

    Player* player = Manager::GetGameObj<Player>();
    if (!player)
        return;
    for (int tz = (int)floorf(z - radius); tz <= (int)floorf(z + radius); tz++)
        for (int tx = (int)floorf(x - radius); tx <= (int)floorf(x + radius); tx++)
        {
            if (tx < 1 || tz < 1 || tx >= TileMap::W - 1 || tz >= TileMap::H - 1)
                continue;
            const float dx = tx + 0.5f - x, dz = tz + 0.5f - z;
            if (sqrtf(dx * dx + dz * dz) <= radius + 0.3f)
                player->MineTile(tx, tz, mine);
        }
}

// ---------------------------------------------------------------- update
void Projectiles::Update()
{
    // Where everything was before this update, for smooth drawing (Blend.h). First, every update.
    for (Bolt& b : m_Bolts)
        b.blend.Save(b.x, 0.0f, b.z);
    for (Wave& w : m_Waves)
        w.blend.Save(w.x, 0.0f, w.z);
    for (Bomb& b : m_Bombs)
        b.blend.Save(b.x, b.y, b.z);

    TileMap* map = Manager::GetGameObj<TileMap>();
    Monsters* monsters = Manager::GetGameObj<Monsters>();
    Player* player = Manager::GetGameObj<Player>();
    if (!map)
        return;

    const float dt = 1.0f / 60.0f;
    if (GamePaused())
        return;                     // card pick open
    m_Time += dt;

    // Stuck arrows: fade and go
    for (size_t i = 0; i < m_Stuck.size();)
    {
        m_Stuck[i].t += dt;
        if (m_Stuck[i].t >= m_Stuck[i].life)
            m_Stuck.erase(m_Stuck.begin() + i);
        else
            i++;
    }

    // Bolts: 3 substeps per tick so they never skip through a one-tile wall
    for (size_t i = 0; i < m_Bolts.size();)
    {
        Bolt& b = m_Bolts[i];
        b.life -= dt;
        bool dead = b.life <= 0.0f;
        bool hit = false;               // stopped by a wall, block or monster (not by running out)
        bool wallHit = false;           // stopped by a wall or block (an arrow sticks in it)
        for (int s = 0; s < 3 && !dead; s++)
        {
            const float nx = b.x + b.vx * dt / 3.0f, nz = b.z + b.vz * dt / 3.0f;
            const int tx = (int)floorf(nx), tz = (int)floorf(nz);
            const Tile t = map->Get(tx, tz);
            if (t == Tile::Wall)
            {
                dead = hit = wallHit = true; break;
            }
            if (t == Tile::Block || map->IsTownRock(tx, tz))     // ore blocks and the town's rocks
            {
                if (player && !b.hostile)
                    player->MineTile(tx, tz, b.mine);
                dead = hit = wallHit = true;
                break;
            }
            b.x = nx;
            b.z = nz;
            if (b.hostile)
            {
                // a monster's orb: the player only (inside the same 70% body as monster hits)
                if (player)
                {
                    const Vector3 p = player->GetPosition();
                    const float dx = p.x - b.x, dz = p.z - b.z;
                    if (dx * dx + dz * dz < 0.36f * 0.36f)
                    {
                        player->TakeDamage((int)b.damage, b.x - b.vx * 0.05f, b.z - b.vz * 0.05f,
                                           b.source);
                        dead = hit = true;
                    }
                }
                continue;
            }
            if (!monsters)
                continue;
            const float fromX = b.x - b.vx * 0.05f, fromZ = b.z - b.vz * 0.05f;
            int struck = 0;
            if (b.hitId < 0)
            {
                if (monsters->HitAtPoint(b.x, b.z, 0.2f, b.damage, fromX, fromZ))
                {
                    dead = hit = true;
                    struck = 1;
                }
            }
            else
            {
                // Piercing: each monster once, until the bolt has no hits left
                struck = monsters->HitPierce(b.x, b.z, 0.2f, b.damage, b.hitId, fromX, fromZ, b.hitsLeft);
                b.hitsLeft -= struck;
                if (b.hitsLeft <= 0)
                    dead = hit = true;
            }
            if (struck > 0 && b.arrow)
                VFX::ArrowHit(b.x, b.z, atan2f(b.vz, b.vx),
                    ((uint32_t)(b.r * 255.0f) << 16) | ((uint32_t)(b.g * 255.0f) << 8) | (uint32_t)(b.b * 255.0f));
        }
        if (dead)
        {
            const Bolt ended = b;           // copy: EndBolt may add rings, and we remove b
            SwapRemove(m_Bolts, i);
            if (hit)
                EndBolt(ended);
            if (ended.fire)
                VFX::FireBurst(ended.x, ended.z, hit ? 0.8f : 0.4f);
            if (ended.venom)
                VFX::VenomSplash(ended.x, ended.z, hit ? 0.8f : 0.4f);
            if (ended.earth)
                VFX::RockBurst(ended.x, ended.z, hit ? 0.8f : 0.5f);
            if (ended.frost)
                VFX::FrostBurst(ended.x, ended.z, hit ? 0.8f : 0.5f);
            if (ended.shock)
                VFX::ShockBurst(ended.x, ended.z, hit ? 0.8f : 0.5f);
            // an arrow that hit a wall or ran out stays stuck there a moment (one that hit a monster is gone)
            if (ended.arrow && (wallHit || !hit) && VFX::GetSettings().bowFx)
            {
                StuckArrow sa{};
                sa.x = ended.x;
                sa.z = ended.z;
                sa.angle = atan2f(ended.vz, ended.vx);
                sa.life = 1.6f;
                sa.wall = wallHit;
                sa.len = ended.javelin ? 1.4f : 0.75f;
                sa.wid = ended.javelin ? 0.26f : 0.19f;
                if (m_Stuck.size() >= 24)
                    m_Stuck.erase(m_Stuck.begin());
                m_Stuck.push_back(sa);
                VFX::ArrowThud(sa.x, sa.z, sa.angle, sa.wall);
            }
        }
        else
        {
            if (b.fire)
                VFX::FireTrail(b.x, b.z, b.vx, b.vz);
            if (b.venom)
                VFX::VenomTrail(b.x, b.z, b.vx, b.vz);
            if (b.earth)
                VFX::RockTrail(b.x, b.z, b.vx, b.vz);
            if (b.frost)
                VFX::FrostTrail(b.x, b.z, b.vx, b.vz);
            if (b.shock)
                VFX::ShockTrail(b.x, b.z, b.vx, b.vz);
            if (b.arrow)
                VFX::ArrowTrail(b.x, b.z, b.vx, b.vz);
            if (b.knife)
                VFX::KnifeTrail(b.x, b.z, b.vx, b.vz);
            if (b.arcane)
                VFX::ArcaneTrail(b.x, b.z, b.vx, b.vz);
            if (b.hostile)                  // the witch's orb: the staff bolt's trail in its own colour
                VFX::ArcaneTrail(b.x, b.z, b.vx, b.vz,
                    ((uint32_t)(b.r * 255.0f) << 16) | ((uint32_t)(b.g * 255.0f) << 8) | (uint32_t)(b.b * 255.0f), 0xfff2c0);
            i++;
        }
    }

    // Sword waves: like bolts, but they pierce monsters (each hit once)
    for (size_t i = 0; i < m_Waves.size();)
    {
        Wave& w = m_Waves[i];
        w.life -= dt;
        bool dead = w.life <= 0.0f;
        for (int s = 0; s < 3 && !dead; s++)
        {
            const float nx = w.x + w.vx * dt / 3.0f, nz = w.z + w.vz * dt / 3.0f;
            const int tx = (int)floorf(nx), tz = (int)floorf(nz);
            const Tile t = map->Get(tx, tz);
            const bool rock = map->IsTownRock(tx, tz);          // the town's rocks break like ore blocks
            if (t == Tile::Wall || t == Tile::Block || rock)
            {
                if ((t == Tile::Block || rock) && player)
                    player->MineTile(tx, tz, w.mine);
                dead = true;
                break;
            }
            w.x = nx;
            w.z = nz;
            if (monsters)
                monsters->HitOnce(w.x, w.z, 0.2f, w.damage, w.hitId, 3.0f);
        }
        if (dead)
            SwapRemove(m_Waves, i);
        else
            i++;
    }


    // Bombs: fly along an arc, stop short of walls, explode on landing
    for (size_t i = 0; i < m_Bombs.size();)
    {
        Bomb& b = m_Bombs[i];
        b.t += dt;
        const float k = std::min(1.0f, b.t / b.duration);
        const float nx = b.startX + (b.targetX - b.startX) * k;
        const float nz = b.startZ + (b.targetZ - b.startZ) * k;
        if (!map->Blocks((int)floorf(nx), (int)floorf(nz)))
        {
            b.x = nx;
            b.z = nz;
        }
        b.y = sinf(k * XM_PI) * 1.3f;
        if (k >= 1.0f)
        {
            const Bomb landed = b;          // copy: Explode may add rings, and we remove b
            SwapRemove(m_Bombs, i);
            Explode(landed.x, landed.z, landed.radius, landed.damage, landed.mine);
        }
        else
            i++;
    }

    // Rings
    for (size_t i = 0; i < m_Rings.size();)
    {
        m_Rings[i].t += dt;
        if (m_Rings[i].t >= m_Rings[i].life)
            SwapRemove(m_Rings, i);
        else
            i++;
    }
}

// ---------------------------------------------------------------- drawing

void Projectiles::Draw()
{
    Camera* camera = Manager::GetGameObj<Camera>();
    if (!camera || (m_Bolts.empty() && m_Waves.empty() && m_Bombs.empty() && m_Rings.empty() && m_Stuck.empty()))
        return;

    // Fog of war: these are drawn unlit, so the shader cannot hide them; skip the ones out of
    // sight. Frustum culling skips the ones off screen (r = bounding radius).
    const TileMap* map = Manager::GetGameObj<TileMap>();
    auto hidden = [map](float x, float z, float r)
        {
            return (map && !map->IsVisible((int)floorf(x), (int)floorf(z))) ||
                   !Culling::SphereVisible(x, 0.4f, z, r);
        };

    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ctx->IASetInputLayout(m_VertexLayout);
    ctx->VSSetShader(m_VertexShader, NULL, 0);
    ctx->PSSetShader(m_PixelShader, NULL, 0);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    UINT stride = sizeof(VERTEX_3D);
    UINT offset = 0;

    MATERIAL material{};
    material.Ambient = XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f);
    material.Diffuse = XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f);
    material.TextureEnable = TRUE;
    Renderer::SetMaterial(material);

    XMMATRIX invView = XMMatrixInverse(nullptr, camera->GetViewMatrix());
    invView.r[3] = XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f);

    // Sprites (bolts, bombs): point-sampled, cut-out billboards
    ID3D11SamplerState* oldSampler = nullptr;
    ctx->PSGetSamplers(0, 1, &oldSampler);
    ctx->PSSetSamplers(0, 1, &m_PointSampler);
    ctx->PSSetShaderResources(0, 1, &m_Atlas);
    Renderer::SetATCEnable(true);

    const float alpha = Manager::GetRenderAlpha();      // smooth drawing between updates (Blend.h)
    float bx, by, bz;
    ctx->IASetVertexBuffers(0, 1, &m_BoltVB, &stride, &offset);
    for (const Bolt& b : m_Bolts)
    {
        if (hidden(b.x, b.z, 0.5f) || (b.arrow && m_ArrowTexture) || (b.knife && m_KnifeTexture))
            continue;
        material.Diffuse = XMFLOAT4(b.r, b.g, b.b, 1.0f);     // C5: the weapon's element colour
        Renderer::SetMaterial(material);
        b.blend.At(b.x, 0.0f, b.z, alpha, bx, by, bz);
        const float size = b.hostile ? 0.55f : 0.4f;      // the witch's orb is bigger than a player bolt
        Renderer::SetWorldMatrix(XMMatrixScaling(size, size, 1.0f) * invView *
            XMMatrixTranslation(bx, 0.35f, bz));
        ctx->Draw(4, 0);
    }

    // Sword waves: the bolt sprite, stretched and tinted pale gold
    material.Diffuse = XMFLOAT4(1.0f, 0.95f, 0.6f, 1.0f);
    Renderer::SetMaterial(material);
    for (const Wave& w : m_Waves)
    {
        if (hidden(w.x, w.z, 0.6f))
            continue;
        w.blend.At(w.x, 0.0f, w.z, alpha, bx, by, bz);
        Renderer::SetWorldMatrix(XMMatrixScaling(0.9f, 0.35f, 1.0f) * invView *
            XMMatrixTranslation(bx, 0.25f, bz));
        ctx->Draw(4, 0);
    }
    material.Diffuse = XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f);
    Renderer::SetMaterial(material);

    ctx->IASetVertexBuffers(0, 1, &m_BombVB, &stride, &offset);
    for (const Bomb& b : m_Bombs)
    {
        if (!b.visible || hidden(b.x, b.z, 1.2f))
            continue;
        b.blend.At(b.x, b.y, b.z, alpha, bx, by, bz);
        Renderer::SetWorldMatrix(XMMatrixScaling(0.5f, 0.5f, 1.0f) * XMMatrixRotationZ(m_Time * 12.0f) *
            invView * XMMatrixTranslation(bx, by, bz));
        ctx->Draw(4, 0);
    }

    // Arrows: the arrow texture on a flat quad at chest height, turned along the flight
    if (m_ArrowTexture)
    {
        ctx->PSSetShaderResources(0, 1, &m_ArrowTexture);
        ctx->IASetVertexBuffers(0, 1, &m_RingVB, &stride, &offset);
        for (const Bolt& b : m_Bolts)
        {
            if (!b.arrow || hidden(b.x, b.z, 0.5f))
                continue;
            b.blend.At(b.x, 0.0f, b.z, alpha, bx, by, bz);
            // RotationY(t) takes +x to (cos t, 0, -sin t): t = atan2(-vz, vx) points it along the flight
            const float len = b.javelin ? 1.4f : 0.75f, wid = b.javelin ? 0.26f : 0.19f;
            Renderer::SetWorldMatrix(XMMatrixScaling(len, 1.0f, wid) * XMMatrixRotationY(atan2f(-b.vz, b.vx)) *
                XMMatrixTranslation(bx, 0.45f, bz));
            ctx->Draw(4, 0);
        }
        // stuck arrows: in a wall level, pulled back a little; in the floor head down at a slant.
        // A small quiver for the first moment, then they fade out (cut-out, so the fade dithers)
        for (const StuckArrow& sa : m_Stuck)
        {
            if (hidden(sa.x, sa.z, 0.5f))
                continue;
            const float fade = std::min(1.0f, (sa.life - sa.t) / 0.4f);
            material.Diffuse = XMFLOAT4(1.0f, 1.0f, 1.0f, fade);
            Renderer::SetMaterial(material);
            const float quiver = sa.t < 0.3f ? sinf(sa.t * 70.0f) * 0.12f * (1.0f - sa.t / 0.3f) : 0.0f;
            const float dx = cosf(sa.angle), dz = sinf(sa.angle);
            XMMATRIX w;
            if (sa.wall)
                w = XMMatrixScaling(sa.len, 1.0f, sa.wid) * XMMatrixRotationZ(-0.1f + quiver) * XMMatrixRotationY(atan2f(-dz, dx)) *
                    XMMatrixTranslation(sa.x - dx * sa.len * 0.16f, 0.45f, sa.z - dz * sa.len * 0.16f);
            else
                w = XMMatrixScaling(sa.len, 1.0f, sa.wid) * XMMatrixRotationZ(-0.65f + quiver) * XMMatrixRotationY(atan2f(-dz, dx)) *
                    XMMatrixTranslation(sa.x, sa.len * 0.27f, sa.z);
            Renderer::SetWorldMatrix(w);
            ctx->Draw(4, 0);
        }
        material.Diffuse = XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f);
        Renderer::SetMaterial(material);
        ctx->PSSetShaderResources(0, 1, &m_Atlas);
    }

    // Thrown knives: the knife texture flat at chest height, spinning end over end in the floor's plane
    if (m_KnifeTexture)
    {
        ctx->PSSetShaderResources(0, 1, &m_KnifeTexture);
        ctx->IASetVertexBuffers(0, 1, &m_RingVB, &stride, &offset);
        for (const Bolt& b : m_Bolts)
        {
            if (!b.knife || hidden(b.x, b.z, 0.5f))
                continue;
            b.blend.At(b.x, 0.0f, b.z, alpha, bx, by, bz);
            Renderer::SetWorldMatrix(XMMatrixScaling(0.42f, 1.0f, 0.21f) * XMMatrixRotationY(m_Time * 28.0f + b.life * 7.0f) *
                XMMatrixTranslation(bx, 0.45f, bz));
            ctx->Draw(4, 0);
        }
        ctx->PSSetShaderResources(0, 1, &m_Atlas);
    }

    Renderer::SetATCEnable(false);
    ctx->PSSetSamplers(0, 1, &oldSampler);
    if (oldSampler)
        oldSampler->Release();

    // Rings: flat on the floor, grow from 30% to full radius while fading out
    ctx->PSSetShaderResources(0, 1, &m_RingTexture);
    ctx->IASetVertexBuffers(0, 1, &m_RingVB, &stride, &offset);
    for (const Ring& r : m_Rings)
    {
        if (hidden(r.x, r.z, r.radius + 0.2f))
            continue;
        const float k = r.t / r.life;
        const float d = r.radius * 2.0f * (0.3f + 0.7f * k);
        material.Diffuse = XMFLOAT4(r.r, r.g, r.b, 1.0f - k);
        Renderer::SetMaterial(material);
        Renderer::SetWorldMatrix(XMMatrixScaling(d, 1.0f, d) * XMMatrixTranslation(r.x, 0.04f, r.z));
        ctx->Draw(4, 0);
    }
}