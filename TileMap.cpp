// TileMap.cpp
// Floor generation (border, 14 wall pieces, seal unreachable tiles, stairs on the
// farthest tile, ore veins), mining, and drawing: the floor is one textured quad,
// all walls are baked into one mesh per floor (one draw call), ore blocks are rocks with
// nuggets or crystals of the ore in them (made in code, BuildOreMeshes), and cracks that
// spread over the rock in three stages as it takes damage (CrackWalker).
// Floor 0 (C8) is the town: an open grass field fenced by hedges, a ring of trees,
// and the dungeon gate at the far (north) end, which works like the stairs.

#include "main.h"
#include "FrameRate.h"
#include "renderer.h"
#include "manager.h"
#include "TileMap.h"
#include "OreData.h"
#include "CraftData.h"
#include "Lighting.h"
#include "Juice.h"
#include "Culling.h"
#include "Util.h"
#include "Player.h"
#include "Monsters.h"
#include <random>
#include <cmath>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <cstdlib>

namespace
{
    const int kDX[4] = { 0, 1, 0, -1 };
    const int kDZ[4] = { -1, 0, 1, 0 };

    VERTEX_3D MakeVertex(XMFLOAT3 p, XMFLOAT3 n, float shade, XMFLOAT2 uv)
    {
        VERTEX_3D v;
        v.Position = p;
        v.Normal = n;
        v.Diffuse = XMFLOAT4(shade, shade, shade, 1.0f);
        v.TexCoord = uv;
        return v;
    }

    // One face of a unit cube (-0.5..0.5). r and u are the face's right and up
    // directions as seen from outside. Triangles are clockwise = front faces.
    void AddFace(std::vector<VERTEX_3D>& out, XMFLOAT3 n, XMFLOAT3 r, XMFLOAT3 u, float shade)
    {
        auto P = [&](float sr, float su)
            {
                return XMFLOAT3(n.x * 0.5f + r.x * sr + u.x * su,
                    n.y * 0.5f + r.y * sr + u.y * su,
                    n.z * 0.5f + r.z * sr + u.z * su);
            };
        const VERTEX_3D tl = MakeVertex(P(-0.5f, 0.5f), n, shade, XMFLOAT2(0.0f, 0.0f));
        const VERTEX_3D tr = MakeVertex(P(0.5f, 0.5f), n, shade, XMFLOAT2(1.0f, 0.0f));
        const VERTEX_3D bl = MakeVertex(P(-0.5f, -0.5f), n, shade, XMFLOAT2(0.0f, 1.0f));
        const VERTEX_3D br = MakeVertex(P(0.5f, -0.5f), n, shade, XMFLOAT2(1.0f, 1.0f));
        out.push_back(tl); out.push_back(tr); out.push_back(bl);
        out.push_back(tr); out.push_back(br); out.push_back(bl);
    }

    ID3D11Buffer* CreateVB(const VERTEX_3D* vertices, UINT count)
    {
        D3D11_BUFFER_DESC bd{};
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.ByteWidth = sizeof(VERTEX_3D) * count;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;

        D3D11_SUBRESOURCE_DATA sd{};
        sd.pSysMem = vertices;

        ID3D11Buffer* buffer = nullptr;
        Renderer::GetDevice()->CreateBuffer(&bd, &sd, &buffer);
        assert(buffer);
        return buffer;
    }

    ID3D11ShaderResourceView* LoadTexture(const wchar_t* path)
    {
        TexMetadata metadata;
        ScratchImage image;
        LoadFromWICFile(path, WIC_FLAGS_NONE, &metadata, image);

        // Large textures (e.g. 1254 px) shimmer at a distance without mipmaps: build the chain
        ScratchImage mips;
        const bool hasMips = SUCCEEDED(GenerateMipMaps(image.GetImages(), image.GetImageCount(),
            image.GetMetadata(), TEX_FILTER_DEFAULT, 0, mips));
        const ScratchImage& use = hasMips ? mips : image;

        ID3D11ShaderResourceView* srv = nullptr;
        CreateShaderResourceView(Renderer::GetDevice(), use.GetImages(), use.GetImageCount(),
            use.GetMetadata(), &srv);
        assert(srv);
        return srv;
    }

    // A small RGBA texture made from pixels in memory (the town's grass and hedge).
    ID3D11ShaderResourceView* CreateTextureRGBA(int w, int h, const std::vector<uint32_t>& pixels)
    {
        D3D11_TEXTURE2D_DESC td{};
        td.Width = w;
        td.Height = h;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_IMMUTABLE;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

        D3D11_SUBRESOURCE_DATA sd{};
        sd.pSysMem = pixels.data();
        sd.SysMemPitch = w * 4;

        ID3D11Texture2D* texture = nullptr;
        Renderer::GetDevice()->CreateTexture2D(&td, &sd, &texture);
        assert(texture);
        ID3D11ShaderResourceView* srv = nullptr;
        Renderer::GetDevice()->CreateShaderResourceView(texture, nullptr, &srv);
        texture->Release();                 // the view keeps the texture alive
        assert(srv);
        return srv;
    }

    // R8G8B8A8 in memory is bytes r, g, b, a = 0xAABBGGRR as a little-endian uint32
    uint32_t Pixel(int r, int g, int b)
    {
        auto c = [](int v) { return (uint32_t)std::min(std::max(v, 0), 255); };
        return 0xFF000000u | (c(b) << 16) | (c(g) << 8) | c(r);
    }

    // 32x32 hedge: dark leafy greens
    std::vector<uint32_t> MakeHedgePixels()
    {
        const int n = 32;
        std::mt19937 rng(4321u);
        std::uniform_int_distribution<int> jitter(-12, 12);
        std::vector<uint32_t> px(n * n);
        for (int i = 0; i < n * n; i++)
        {
            const int v = jitter(rng);
            const int k = rng() % 5;
            px[i] = k == 0 ? Pixel(36 + v, 78 + v, 34 + v)          // shadowed leaves
                  : k == 1 ? Pixel(88 + v, 150 + v, 66 + v)         // lit leaves
                           : Pixel(56 + v, 112 + v, 46 + v);
        }
        return px;
    }

    // One triangle, wound so it faces along n (clockwise as seen from outside = front face).
    void AddTri(std::vector<VERTEX_3D>& out, XMFLOAT3 a, XMFLOAT3 b, XMFLOAT3 c, XMFLOAT3 n, XMFLOAT4 color)
    {
        const XMVECTOR va = XMLoadFloat3(&a), vb = XMLoadFloat3(&b), vc = XMLoadFloat3(&c);
        const float facing = XMVectorGetX(XMVector3Dot(XMVector3Cross(vb - va, vc - va), XMLoadFloat3(&n)));
        if (facing < 0.0f)
            std::swap(b, c);
        VERTEX_3D v{};
        v.Normal = n;
        v.Diffuse = color;
        v.Position = a; out.push_back(v);
        v.Position = b; out.push_back(v);
        v.Position = c; out.push_back(v);
    }

    // ---- Crack stages on the ore rocks (made in code, no texture)
    // A crack is a jagged line walked over the rock's surface: each step turns the heading a little
    // round the surface normal, moves on, and is pulled back onto the surface by a ray from the
    // rock's centre. Each segment becomes a thin dark strip lifted just off the face (no z-fighting),
    // narrowing toward its end; some steps fork a smaller branch.
    struct CrackWalker
    {
        const std::vector<XMFLOAT3>& p;
        const std::vector<std::array<int, 3>>& faces;
        std::mt19937& rng;
        std::vector<VERTEX_3D>& out;
        XMVECTOR centre;

        float Rand(float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); }

        // The ray from the centre along dir: where it leaves the rock, and that face's outward normal
        bool Surface(XMVECTOR dir, XMVECTOR& hit, XMVECTOR& normal) const
        {
            float best = 1e9f;
            for (const auto& f : faces)
            {
                const XMVECTOR a = XMLoadFloat3(&p[f[0]]), b = XMLoadFloat3(&p[f[1]]), c = XMLoadFloat3(&p[f[2]]);
                const XMVECTOR e1 = b - a, e2 = c - a, h = XMVector3Cross(dir, e2);
                const float det = XMVectorGetX(XMVector3Dot(e1, h));
                if (fabsf(det) < 1e-7f)
                    continue;
                const XMVECTOR s = centre - a;
                const float u = XMVectorGetX(XMVector3Dot(s, h)) / det;
                if (u < 0.0f || u > 1.0f)
                    continue;
                const XMVECTOR q = XMVector3Cross(s, e1);
                const float v = XMVectorGetX(XMVector3Dot(dir, q)) / det;
                if (v < 0.0f || u + v > 1.0f)
                    continue;
                const float dist = XMVectorGetX(XMVector3Dot(e2, q)) / det;
                if (dist > 0.0f && dist < best)
                {
                    best = dist;
                    normal = XMVector3Normalize(XMVector3Cross(e1, e2));
                    if (XMVectorGetX(XMVector3Dot(normal, dir)) < 0.0f)
                        normal = -normal;
                }
            }
            if (best > 1e8f)
                return false;
            hit = centre + dir * best;
            return true;
        }

        // A strip from a to b, width w, on the surface with normal n
        void Strip(XMVECTOR a, XMVECTOR b, XMVECTOR n, float wa, float wb)
        {
            const XMVECTOR side = XMVector3Normalize(XMVector3Cross(b - a, n));
            const XMVECTOR lift = n * 0.012f;
            XMFLOAT3 c[4], nf;
            XMStoreFloat3(&c[0], a - side * (wa * 0.5f) + lift);
            XMStoreFloat3(&c[1], a + side * (wa * 0.5f) + lift);
            XMStoreFloat3(&c[2], b + side * (wb * 0.5f) + lift);
            XMStoreFloat3(&c[3], b - side * (wb * 0.5f) + lift);
            XMStoreFloat3(&nf, n);
            const XMFLOAT4 white(1.0f, 1.0f, 1.0f, 1.0f);
            AddTri(out, c[0], c[1], c[2], nf, white);
            AddTri(out, c[0], c[2], c[3], nf, white);
        }

        // One crack from the surface point along dir, heading off along the tangent heading
        void Walk(XMVECTOR dir, XMVECTOR heading, int steps, float width, float branchChance, int depth)
        {
            XMVECTOR at, n;
            if (!Surface(XMVector3Normalize(dir), at, n))
                return;
            for (int k = 0; k < steps; k++)
            {
                // turn a little round the normal (a jagged line), keep the heading on the surface
                const float turn = Rand(-0.65f, 0.65f);
                heading = heading * cosf(turn) + XMVector3Cross(n, heading) * sinf(turn);
                heading = XMVector3Normalize(heading - n * XMVectorGetX(XMVector3Dot(heading, n)));
                XMVECTOR next, nn;
                if (!Surface(XMVector3Normalize(at + heading * Rand(0.055f, 0.085f) - centre), next, nn))
                    return;
                if (XMVectorGetY(next) < -0.42f)        // stop before the flat bottom
                    return;
                const float w0 = width * (1.0f - 0.65f * k / steps), w1 = width * (1.0f - 0.65f * (k + 1) / steps);
                Strip(at, next, XMVector3Normalize(n + nn), w0, w1);
                heading = XMVector3Normalize(next - at);
                if (depth < 2 && Rand(0.0f, 1.0f) < branchChance)
                {
                    const float fork = Rand(0.6f, 1.1f) * (Rand(0.0f, 1.0f) < 0.5f ? -1.0f : 1.0f);
                    const XMVECTOR b = heading * cosf(fork) + XMVector3Cross(nn, heading) * sinf(fork);
                    Walk(next - centre, b, std::max(2, (steps - k) / 2), w1 * 0.65f, branchChance * 0.5f, depth + 1);
                }
                at = next;
                n = nn;
            }
        }

        // A crack from the surface point above start, setting off at angle round the normal
        void Crack(const XMFLOAT3& start, float angle, int steps, float width, float branchChance)
        {
            const XMVECTOR dir = XMLoadFloat3(&start) - centre;
            XMVECTOR at, n;
            if (!Surface(XMVector3Normalize(dir), at, n))
                return;
            XMVECTOR t0 = XMVector3Cross(n, XMVectorSet(0.0f, 0.0f, 1.0f, 0.0f));
            if (XMVectorGetX(XMVector3LengthSq(t0)) < 1e-4f)
                t0 = XMVector3Cross(n, XMVectorSet(1.0f, 0.0f, 0.0f, 0.0f));
            t0 = XMVector3Normalize(t0);
            const XMVECTOR heading = t0 * cosf(angle) + XMVector3Cross(n, t0) * sinf(angle);
            Walk(dir, XMVector3Normalize(heading), steps, width, branchChance, 0);
        }
    };

    // The town's layout (prototype values, with the rows flipped so the gate is at the far end)
    const int kTownX0 = 5, kTownX1 = 30;    // open tiles x 5..30
    const int kTownZ0 = 5, kTownZ1 = 22;    // open tiles z 5..22 (26 x 18)
    const int kGateX = 17, kGateZ = 22;     // gate = the stairs, far (north) row
    const int kTownStartX = 17, kTownStartZ = 9;
    // Grass and forest go this far past the map edge, so the camera never shows the sky beside
    // the field (it sees about 11 tiles to each side at the top of the screen, more zoomed out).
    // A multiple of 4 keeps the grass texture lined up with the tiles.
    const int kTownMargin = 16;
}

void TileMap::Init()
{
    m_Layer = 1;
    m_Decor.Init(this);

    Renderer::CreateVertexShader(&m_VertexShader, &m_VertexLayout, "shader\\pointLitVS.cso");   // M7: lit by point lights
    Renderer::CreatePixelShader(&m_PixelShader, "shader\\pointLitPS.cso");

    m_WallTexture = LoadTexture(L"asset\\texture\\Brick.jpg");
    m_FloorTexture = LoadTexture(L"asset\\texture\\Ground.png");

    // Cube without a bottom face; each side has its own shade so edges read clearly.
    std::vector<VERTEX_3D>& cube = m_CubeVertices;
    cube.clear();
    cube.reserve(30);
    AddFace(cube, XMFLOAT3(0, 1, 0), XMFLOAT3(1, 0, 0), XMFLOAT3(0, 0, 1), 1.00f); // top
    AddFace(cube, XMFLOAT3(0, 0, -1), XMFLOAT3(1, 0, 0), XMFLOAT3(0, 1, 0), 0.80f); // front (toward camera)
    AddFace(cube, XMFLOAT3(0, 0, 1), XMFLOAT3(-1, 0, 0), XMFLOAT3(0, 1, 0), 0.55f); // back
    AddFace(cube, XMFLOAT3(1, 0, 0), XMFLOAT3(0, 0, 1), XMFLOAT3(0, 1, 0), 0.70f); // right
    AddFace(cube, XMFLOAT3(-1, 0, 0), XMFLOAT3(0, 0, -1), XMFLOAT3(0, 1, 0), 0.70f); // left
    m_CubeVertexCount = (UINT)cube.size();
    m_CubeVB = CreateVB(cube.data(), m_CubeVertexCount);
    BuildOreMeshes();
    BuildTownRockCracks();

    // Floor: one quad over the whole map, texture repeats once per tile.
    const XMFLOAT3 up(0, 1, 0);
    const float w = (float)W, h = (float)H;
    VERTEX_3D floorV[4] =
    {
        MakeVertex(XMFLOAT3(0, 0, h), up, 1.0f, XMFLOAT2(0, 0)),
        MakeVertex(XMFLOAT3(w, 0, h), up, 1.0f, XMFLOAT2(w / 3.0f, 0)),
        MakeVertex(XMFLOAT3(0, 0, 0), up, 1.0f, XMFLOAT2(0, h / 3.0f)),
        MakeVertex(XMFLOAT3(w, 0, 0), up, 1.0f, XMFLOAT2(w / 3.0f, h / 3.0f)),
    };
    m_FloorVB = CreateVB(floorV, 4);

    // Unit quad on the floor (-0.5..0.5), used for the stairs marker.
    VERTEX_3D quadV[4] =
    {
        MakeVertex(XMFLOAT3(-0.5f, 0,  0.5f), up, 1.0f, XMFLOAT2(0, 0)),
        MakeVertex(XMFLOAT3(0.5f, 0,  0.5f), up, 1.0f, XMFLOAT2(1, 0)),
        MakeVertex(XMFLOAT3(-0.5f, 0, -0.5f), up, 1.0f, XMFLOAT2(0, 1)),
        MakeVertex(XMFLOAT3(0.5f, 0, -0.5f), up, 1.0f, XMFLOAT2(1, 1)),
    };
    m_QuadVB = CreateVB(quadV, 4);

    // Town (C8): grass floor repeating every 4 tiles, hedge walls, tree mesh
    const float tm = (float)kTownMargin;      // the town's grass runs past the map edge
    const float tw = w + 2.0f * tm, th = h + 2.0f * tm;
    VERTEX_3D townV[4] =
    {
        MakeVertex(XMFLOAT3(-tm, 0, h + tm), up, 1.0f, XMFLOAT2(0, 0)),
        MakeVertex(XMFLOAT3(w + tm, 0, h + tm), up, 1.0f, XMFLOAT2(tw / 4.0f, 0)),
        MakeVertex(XMFLOAT3(-tm, 0, -tm), up, 1.0f, XMFLOAT2(0, th / 4.0f)),
        MakeVertex(XMFLOAT3(w + tm, 0, -tm), up, 1.0f, XMFLOAT2(tw / 4.0f, th / 4.0f)),
    };
    m_TownFloorVB = CreateVB(townV, 4);
    m_GrassTexture = LoadTexture(L"asset\\texture\\Grass.png");
    m_HedgeTexture = CreateTextureRGBA(32, 32, MakeHedgePixels());
    BuildTreeMesh();

    m_Tiles.reserve(W * H);
    m_Dist.reserve(W * H);
    m_VisibleWalls.reserve(W * H);
    m_OreGrade.reserve(W * H);
    m_BlockHp.reserve(W * H);
    m_BlockDamage.reserve(W * H);

    Generate(std::random_device{}(), 0);    // every run starts in the town (C8)
    BindFog();      // a new scene draws once before its first Update: have t3 / s2 bound already
}

void TileMap::BindFog()
{
    UploadFog();
    if (!m_FogSRV)
        return;
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ctx->PSSetShaderResources(3, 1, &m_FogSRV);
    ctx->PSSetSamplers(2, 1, &m_FogSampler);
    Lighting::SetFogMap(W, H);
}

void TileMap::Uninit()
{
    m_Decor.Uninit();
    SafeRelease(m_CubeVB);
    for (ID3D11Buffer*& vb : m_OreRockVB)
        SafeRelease(vb);
    for (auto& shape : m_CrackVB)
        for (ID3D11Buffer*& vb : shape)
            SafeRelease(vb);
    for (auto& model : m_TownCrackVB)
        for (ID3D11Buffer*& vb : model)
            SafeRelease(vb);
    SafeRelease(m_NuggetVB);
    SafeRelease(m_CrystalVB);
    SafeRelease(m_WallVB);
    SafeRelease(m_WallTopVB);
    SafeRelease(m_FloorVB);
    SafeRelease(m_QuadVB);
    SafeRelease(m_VertexLayout);
    SafeRelease(m_VertexShader);
    SafeRelease(m_PixelShader);
    SafeRelease(m_WallTexture);
    SafeRelease(m_FloorTexture);
    SafeRelease(m_FogTexture);
    SafeRelease(m_FogSRV);
    SafeRelease(m_FogSampler);
    SafeRelease(m_TownFloorVB);
    SafeRelease(m_TreeVB);
    SafeRelease(m_GrassTexture);
    SafeRelease(m_HedgeTexture);

    GameObject::Uninit();
}

void TileMap::Update()
{
    // Juice: hit blocks wobble for a moment
    const float dt = 1.0f / 60.0f;
    m_Time += dt;

    // Grass and flowers (town and cave) bend away from the player and spring back
    if (m_Decor.Ready())
        if (Player* player = Manager::GetGameObj<Player>())
            m_Decor.Update(player->GetPosition().x, player->GetPosition().z, dt);
    for (float& s : m_BlockShake)
        if (s > 0.0f)
            s -= dt;

    // Fog of war: fade toward the visibility worked out last frame, upload it and bind it (t3, s2)
    AnimateFog(dt);
    BindFog();

    if (IsTown())
    {
        // Town: the two torches beside the gate
        for (int side = -1; side <= 1; side += 2)
            Lighting::AddLight(m_StairsX + 0.5f + side * 0.85f, 1.4f, m_StairsZ + 0.3f, 4.0f, 0xff9a40,
                               1.3f * Lighting::Flicker(side * 3.0f));
    }
    else
    {
        // M7: every crystal glows and lights the floor around it; the stairs give a gold glow
        for (int i = 0; i < W * H; i++)
            if (m_Tiles[i] == Tile::Block && m_OreGrade[i] == 3)
                Lighting::AddLight(i % W + 0.5f, 0.8f, i / W + 0.5f, 4.5f, 0x6fdcea,
                                   1.1f * Lighting::Flicker((float)i));
        if (!m_StairsHidden)
            Lighting::AddLight(m_StairsX + 0.5f, 0.6f, m_StairsZ + 0.5f, 3.0f, 0xe0a83a, 0.8f);

        // C3: placed torches
        for (size_t t = 0; t < m_Torches.size(); t++)
            Lighting::AddLight(m_Torches[t].x, 1.1f, m_Torches[t].z, kTorchRadius, kTorchColor,
                               1.4f * Lighting::Flicker(10.0f + t * 2.3f));

        // The dungeon kit's wall torches (TownDecor); the lighting keeps the nearest ones
        if (m_Decor.Ready() && TownDecor::GetSettings().wallTorches)
        {
            // (and the forest floor's glowing mushrooms: their own colour, a slow steady pulse)
            const std::vector<TownDecor::WallLight>& lights = m_Decor.WallLights();
            for (size_t t = 0; t < lights.size(); t++)
            {
                const TownDecor::WallLight& l = lights[t];
                const float pulse = l.flicker ? Lighting::Flicker(40.0f + t * 1.7f)
                                              : 0.8f + 0.2f * sinf(m_Time * 1.3f + t * 2.1f);
                Lighting::AddLight(l.x, l.y, l.z, l.radius, l.rgb, l.intensity * pulse);
            }
        }
    }

    GameObject::Update();
}

// ---------------------------------------------------------------- generation

void TileMap::Set(int x, int z, Tile t)
{
    if (x >= 0 && z >= 0 && x < W && z < H)
        m_Tiles[z * W + x] = t;
}

Tile TileMap::Get(int x, int z) const
{
    if (x < 0 || z < 0 || x >= W || z >= H)
        return Tile::Wall;
    return m_Tiles[z * W + x];
}

bool TileMap::Blocks(int x, int z) const
{
    const Tile t = Get(x, z);
    if (t == Tile::Wall || t == Tile::Block)
        return true;
    return x >= 0 && z >= 0 && x < W && z < H && !m_PropSolid.empty() && m_PropSolid[z * W + x];
}

bool TileMap::IsStairs(const Vector3& pos) const
{
    return Get((int)floorf(pos.x), (int)floorf(pos.z)) == Tile::Stairs;
}

void TileMap::Generate(uint32_t seed, int floorNo)
{
    m_Seed = seed;
    m_FloorNo = floorNo;
    Lighting::ApplyFloorPreset(floorNo, IsForestFloor(floorNo));   // town daylight, dungeon dark or the dark forest (C8)
    FrameRate::SetSceneCap(floorNo == 0 ? 60 : 0);  // the town is capped at 60; dungeon floors follow the FPS limit
    Juice::ClearAmbient();                  // P5b: last floor's embers and dust specks

    m_Torches.clear();                      // torches stay behind on the old floor (C3)
    m_PropSolid.assign(W * H, 0);           // only the town has solid props
    m_Decor.Clear();
    if (floorNo <= 0)
    {
        m_FloorNo = 0;
        GenerateTown(seed);
        return;
    }
    m_Trees.clear();

    // Own generator per floor: the same seed + floor always gives the same layout.
    std::mt19937 rng(seed ^ (uint32_t)(floorNo * 0x9E3779B9u));
    auto randInt = [&](int n) { return std::uniform_int_distribution<int>(0, n - 1)(rng); };
    auto chance = [&](float p) { return std::uniform_real_distribution<float>(0.0f, 1.0f)(rng) < p; };

    m_StairsHidden = false;
    if (IsBossFloor(floorNo))
    {
        GenerateArena(seed);
        return;
    }

    // 1. Border is wall, inside is floor.
    m_Tiles.assign(W * H, Tile::Floor);
    for (int z = 0; z < H; z++)
        for (int x = 0; x < W; x++)
            if (x == 0 || z == 0 || x == W - 1 || z == H - 1)
                Set(x, z, Tile::Wall);

    // 2. 14 wall pieces: half pillars (1x1 or 2x2), half broken runs (4-10 long, 85% per tile).
    for (int k = 0; k < 14; k++)
    {
        const int x = 2 + randInt(W - 6);
        const int z = 2 + randInt(H - 6);
        if (chance(0.5f))
        {
            const int size = 1 + randInt(2);
            for (int j = 0; j < size; j++)
                for (int i = 0; i < size; i++)
                    Set(x + i, z + j, Tile::Wall);
        }
        else
        {
            const bool horizontal = chance(0.5f);
            const int length = 4 + randInt(7);
            for (int s = 0; s < length; s++)
            {
                const int xx = horizontal ? x + s : x;
                const int zz = horizontal ? z : z + s;
                if (xx < W - 1 && zz < H - 1 && chance(0.85f))
                    Set(xx, zz, Tile::Wall);
            }
        }
    }

    // 3. Start on a random floor tile.
    std::vector<int> floors;
    floors.reserve(W * H);
    for (int i = 0; i < W * H; i++)
        if (m_Tiles[i] == Tile::Floor)
            floors.push_back(i);
    const int start = floors[randInt((int)floors.size())];
    m_StartX = start % W;
    m_StartZ = start / W;

    // 4. Breadth-first search (4 directions) from the start.
    const int farthest = ComputeDistances(start);

    // 5. Seal floor the search never reached, so every floor tile is reachable.
    for (int i = 0; i < W * H; i++)
        if (m_Tiles[i] == Tile::Floor && m_Dist[i] < 0)
            m_Tiles[i] = Tile::Wall;

    // 6. Stairs on the last tile reached = the farthest walk from the start.
    const int stairs = farthest;
    m_Tiles[stairs] = Tile::Stairs;
    m_StairsX = stairs % W;
    m_StairsZ = stairs / W;
    assert(m_Dist[stairs] >= 0);

    FinishFloor(seed, floorNo);
}

// The rest of a dungeon floor once its tiles are laid: wall mesh, ore, decor, fresh fog
void TileMap::FinishFloor(uint32_t seed, int floorNo)
{
    FindVisibleWalls();
    BuildWallMesh();
    PlaceOre(seed, IsBossFloor(floorNo) ? 0 : floorNo);    // the boss arena has no ore
    RebuildTownDecor();                     // cave grass on the open floor

    // New floor: nothing seen yet (and every tile starts black, then fades in)
    m_Visible.assign(W * H, 0);
    m_Seen.assign(W * H, 0);
    m_FogLevel.assign(W * H, 0.0f);
    m_FogMemory.assign(W * H, 0.0f);
    m_ViewTile = -1;
    m_FogDirty = true;
}

// The boss floor (5): an oval forest clearing with six clumps of trees for cover. You start at
// the near (low z, bottom of the screen) end, the witch waits at the far end, and the stairs
// behind her stay a plain floor tile until she dies (OpenStairs).
void TileMap::GenerateArena(uint32_t seed)
{
    const float cx = W * 0.5f, cz = H * 0.5f, rx = 20.0f, rz = 13.5f;
    m_Tiles.assign(W * H, Tile::Wall);
    for (int z = 1; z < H - 1; z++)
        for (int x = 1; x < W - 1; x++)
        {
            const float dx = (x + 0.5f - cx) / rx, dz = (z + 0.5f - cz) / rz;
            if (dx * dx + dz * dz <= 1.0f)
                Set(x, z, Tile::Floor);
        }
    static const int kClumps[6][2] = { { 15, 10 }, { 31, 10 }, { 11, 17 }, { 35, 17 }, { 16, 23 }, { 30, 23 } };
    for (const auto& c : kClumps)
        for (int j = 0; j < 2; j++)
            for (int i = 0; i < 2; i++)
                Set(c[0] + i, c[1] + j, Tile::Wall);

    m_StartX = W / 2;
    m_StartZ = 6;
    m_BossX = W / 2;
    m_BossZ = 25;
    ComputeDistances(m_StartZ * W + m_StartX);
    for (int i = 0; i < W * H; i++)
        if (m_Tiles[i] == Tile::Floor && m_Dist[i] < 0)
            m_Tiles[i] = Tile::Wall;            // (nothing is cut off, but stay safe)
    m_StairsX = W / 2;
    m_StairsZ = 28;
    m_StairsHidden = true;                      // a floor tile until the boss dies
    assert(Get(m_StairsX, m_StairsZ) == Tile::Floor && Get(m_BossX, m_BossZ) == Tile::Floor);

    FinishFloor(seed, m_FloorNo);
}

void TileMap::OpenStairs()
{
    if (!m_StairsHidden)
        return;
    m_StairsHidden = false;
    Set(m_StairsX, m_StairsZ, Tile::Stairs);
}

// Breadth-first search (4 directions) from the start tile: m_Dist = steps, -1 = unreachable.
// Returns the last tile reached (the farthest walk from the start).
int TileMap::ComputeDistances(int start)
{
    m_Dist.assign(W * H, -1);
    std::vector<int> queue;
    queue.reserve(W * H);
    queue.push_back(start);
    m_Dist[start] = 0;
    for (size_t head = 0; head < queue.size(); head++)
    {
        const int c = queue[head];
        const int cx = c % W, cz = c / W;
        for (int d = 0; d < 4; d++)
        {
            const int nx = cx + kDX[d], nz = cz + kDZ[d];
            if (Get(nx, nz) == Tile::Wall)
                continue;
            const int j = nz * W + nx;
            if (m_Dist[j] < 0)
            {
                m_Dist[j] = m_Dist[c] + 1;
                queue.push_back(j);
            }
        }
    }
    return queue.back();
}

// Only walls next to open space can ever be seen.
void TileMap::FindVisibleWalls()
{
    m_VisibleWalls.clear();
    for (int z = 0; z < H; z++)
        for (int x = 0; x < W; x++)
        {
            if (Get(x, z) != Tile::Wall)
                continue;
            bool nearOpen = false;
            for (int j = -1; j <= 1 && !nearOpen; j++)
                for (int i = -1; i <= 1; i++)
                    if (Get(x + i, z + j) != Tile::Wall) { nearOpen = true; break; }
            if (nearOpen)
                m_VisibleWalls.push_back(z * W + x);
        }
}

// Floor 0 (C8): a safe 26x18 grass field fenced by hedges, trees around it, the dungeon
// gate in the far row. No ore, no monsters; fully revealed (no fog of war).
void TileMap::GenerateTown(uint32_t seed)
{
    m_Tiles.assign(W * H, Tile::Wall);
    for (int z = kTownZ0; z <= kTownZ1; z++)
        for (int x = kTownX0; x <= kTownX1; x++)
            Set(x, z, Tile::Floor);

    m_StartX = kTownStartX;
    m_StartZ = kTownStartZ;
    m_StairsX = kGateX;
    m_StairsZ = kGateZ;
    Set(kGateX, kGateZ, Tile::Stairs);
    ComputeDistances(m_StartZ * W + m_StartX);

    FindVisibleWalls();
    BuildWallMesh();                        // hedges (lower than cave walls)
    PlaceOre(seed, 0);                      // clears the block arrays; places nothing on floor 0

    // A ring of trees 2 tiles outside the field, every 3rd tile, slightly jittered
    std::mt19937 rng(seed ^ 0x7EE5u);
    std::uniform_real_distribution<float> scale(0.9f, 1.4f), jitter(-0.25f, 0.25f);
    m_Trees.clear();
    auto addTree = [&](int x, int z) { m_Trees.push_back({ x + 0.5f + jitter(rng), z + 0.5f + jitter(rng), scale(rng) }); };
    for (int x = kTownX0 - 2; x <= kTownX1 + 2; x += 3)
    {
        addTree(x, kTownZ0 - 2);
        addTree(x, kTownZ1 + 2);
    }
    for (int z = kTownZ0 + 1; z <= kTownZ1 - 1; z += 3)
    {
        addTree(kTownX0 - 2, z);
        addTree(kTownX1 + 2, z);
    }
    RebuildTownDecor();                     // the nature models; the trees above are the fallback

    // Fully revealed: everything counts as seen and visible
    m_Visible.assign(W * H, 1);
    m_Seen.assign(W * H, 1);
    m_FogLevel.assign(W * H, 1.0f);
    m_FogMemory.assign(W * H, 0.0f);
    m_ViewTile = -1;
    m_FogDirty = true;
}

void TileMap::PlaceTutorialOre()
{
    if (!IsTown())
        return;
    // West of the path, a few steps from the start: the nearest free tiles first
    const int wantBlocks = 4;
    const int cx = kTownStartX - 6, cz = kTownStartZ + 4;
    int placed = 0;
    // Never on (or right beside) the player or a monster: they would be stuck inside the block
    std::vector<Vector3> avoid;
    if (const Player* player = Manager::GetGameObj<Player>())
        avoid.push_back(player->GetPosition());
    if (const Monsters* monsters = Manager::GetGameObj<Monsters>())
        for (const Monster& m : monsters->GetList())
            avoid.push_back(Vector3(m.x, 0.0f, m.z));
    auto crowded = [&](int x, int z)
    {
        for (const Vector3& a : avoid)
        {
            const float dx = x + 0.5f - a.x, dz = z + 0.5f - a.z;
            if (dx * dx + dz * dz < 1.5f * 1.5f)
                return true;
        }
        return false;
    };
    for (int ring = 0; ring <= 4 && placed < wantBlocks; ring++)
        for (int dz = -ring; dz <= ring && placed < wantBlocks; dz++)
            for (int dx = -ring; dx <= ring && placed < wantBlocks; dx++)
            {
                if (std::max(abs(dx), abs(dz)) != ring || ((dx + dz) & 1))
                    continue;               // one ring at a time, every other tile (a loose cluster)
                const int x = cx + dx, z = cz + dz;
                if (x < kTownX0 + 1 || x > kTownX1 - 1 || z < kTownZ0 + 1 || z > kTownZ1 - 1)
                    continue;
                const int i = z * W + x;
                if (m_Tiles[i] != Tile::Floor || (!m_PropSolid.empty() && m_PropSolid[i]) || crowded(x, z))
                    continue;
                m_Tiles[i] = Tile::Block;
                m_OreGrade[i] = 0;          // copper
                m_BlockHp[i] = kOre[0].baseHp;
                m_BlockDamage[i] = 0.0f;
                m_BlocksLeft++;
                placed++;
            }
}

void TileMap::RebuildTownDecor()
{
    m_PropSolid.assign(W * H, 0);
    if (!IsTown())
    {
        // Cave grass grows on open floor only (not the stairs; ore blocks are not Floor)
        std::vector<uint8_t> open(W * H, 0), wall(W * H, 0);
        for (int i = 0; i < W * H; i++)
        {
            open[i] = m_Tiles[i] == Tile::Floor ? 1 : 0;
            wall[i] = m_Tiles[i] == Tile::Wall ? 1 : 0;     // dungeon props hang only on walls, never on ore
        }
        m_Decor.BuildCave(m_Seed, m_FloorNo, W, H, open, wall, IsForest());
        BuildWallMesh();                    // after the decor loaded its models: caps only if the kit faces exist
        return;
    }
    TownDecor::Layout layout{ W, H, kTownX0, kTownX1, kTownZ0, kTownZ1, kTownStartX, kTownStartZ, kGateX, kGateZ, kTownMargin };
    m_Decor.Build(m_Seed, layout, m_PropSolid);
}

// A low-poly tree: 8-sided trunk (0.8 high) and a 7-sided cone of leaves (1.5 high).
void TileMap::BuildTreeMesh()
{
    std::vector<VERTEX_3D> v;
    const XMFLOAT4 bark(0.45f, 0.30f, 0.18f, 1.0f);
    const float pi2 = XM_2PI;

    const int trunkSides = 8;
    const float trunkR = 0.11f, trunkH = 0.8f;
    for (int s = 0; s < trunkSides; s++)
    {
        const float a0 = pi2 * s / trunkSides, a1 = pi2 * (s + 1) / trunkSides, am = (a0 + a1) * 0.5f;
        const XMFLOAT3 n(cosf(am), 0.0f, sinf(am));
        const XMFLOAT3 b0(cosf(a0) * trunkR, 0.0f, sinf(a0) * trunkR), b1(cosf(a1) * trunkR, 0.0f, sinf(a1) * trunkR);
        const XMFLOAT3 t0(b0.x, trunkH, b0.z), t1(b1.x, trunkH, b1.z);
        AddTri(v, b0, t0, t1, n, bark);
        AddTri(v, b0, t1, b1, n, bark);
    }

    const int leafSides = 7;
    const float leafR = 0.62f, leafBase = 0.55f, leafTop = leafBase + 1.5f;
    const float slope = leafR / (leafTop - leafBase);          // tilts the side normals upward
    for (int s = 0; s < leafSides; s++)
    {
        const float a0 = pi2 * s / leafSides, a1 = pi2 * (s + 1) / leafSides, am = (a0 + a1) * 0.5f;
        XMFLOAT3 n(cosf(am), slope, sinf(am));
        XMStoreFloat3(&n, XMVector3Normalize(XMLoadFloat3(&n)));
        const float shade = (s % 2) ? 0.9f : 1.0f;            // alternate faces read as facets
        const XMFLOAT4 leaf(0.22f * shade, 0.52f * shade, 0.24f * shade, 1.0f);
        const XMFLOAT3 b0(cosf(a0) * leafR, leafBase, sinf(a0) * leafR), b1(cosf(a1) * leafR, leafBase, sinf(a1) * leafR);
        AddTri(v, b0, XMFLOAT3(0.0f, leafTop, 0.0f), b1, n, leaf);
        AddTri(v, b0, b1, XMFLOAT3(0.0f, leafBase, 0.0f), XMFLOAT3(0.0f, -1.0f, 0.0f), XMFLOAT4(0.16f, 0.36f, 0.17f, 1.0f));
    }

    m_TreeVertexCount = (UINT)v.size();
    m_TreeVB = CreateVB(v.data(), m_TreeVertexCount);
}

// Bake every visible wall into one vertex buffer. Walls never change during a floor,
// so this runs once per Generate and the whole dungeon's walls cost one draw call.
void TileMap::BuildWallMesh()
{
    std::vector<VERTEX_3D> vertices;
    vertices.reserve(m_VisibleWalls.size() * m_CubeVertices.size());

    // Dungeon walls are TownDecor::KitWallHeight tall (the F1 wall height sliders), kit or not. With the
    // kit faces on, the cubes are shadow casters only and stay just under the caps
    const TownDecor::Settings& kit = TownDecor::GetSettings();
    const bool kitWalls = !IsTown() && kit.enabled && kit.kitWalls && m_Decor.KitWallsLoaded();
    for (int index : m_VisibleWalls)
    {
        const int x = index % W, z = index / W;
        const float height = IsTown()
            ? 0.70f + ((x * 7 + z * 13) % 5) * 0.05f                    // hedges 0.7-0.9
            : kitWalls ? TownDecor::KitWallHeight(x, z) - 0.01f        // just under the caps
            : TownDecor::KitWallHeight(x, z);                           // 1.05-1.21: slight height variation

        // Kit walls: on each side with a kit face, the shadow cube stops behind the face instead of at
        // the tile edge. The face's recessed middle lies inside the tile (only its trims and some
        // bricks reach the edge), so a full cube stood in front of it and the lamp's shadow map saw
        // the middle as shadowed: black, with only the sticking-out bricks lit.
        float inset[4] = { 0.0f, 0.0f, 0.0f, 0.0f };        // -x, +x, -z, +z
        if (kitWalls)
        {
            const float kBehindFace = 0.26f;                // the face is 0.25 deep, from the tile edge in
            auto openAt = [&](int nx, int nz) { return nx >= 0 && nz >= 0 && nx < W && nz < H && Get(nx, nz) != Tile::Wall; };
            if (openAt(x - 1, z)) inset[0] = kBehindFace;
            if (openAt(x + 1, z)) inset[1] = kBehindFace;
            if (openAt(x, z - 1)) inset[2] = kBehindFace;
            if (openAt(x, z + 1)) inset[3] = kBehindFace;
        }
        for (VERTEX_3D v : m_CubeVertices)
        {
            v.Position.x = v.Position.x < 0.0f ? x + inset[0] : x + 1.0f - inset[1];
            v.Position.y = (v.Position.y + 0.5f) * height;              // cube sits on the floor
            v.Position.z = v.Position.z < 0.0f ? z + inset[2] : z + 1.0f - inset[3];
            vertices.push_back(v);
        }
    }

    SafeRelease(m_WallVB);
    m_WallVertexCount = (UINT)vertices.size();
    if (m_WallVertexCount > 0)
        m_WallVB = CreateVB(vertices.data(), m_WallVertexCount);

    // Kit walls: each wall tile becomes a block with no sides toward open ground (the kit's wall faces
    // stand there, 1.0 high, never stretched): a flat cap at the tile's wall height, a slate band
    // above each kit face up to the cap, flush with the face's front, and a side toward every next
    // tile that is wall or the map's edge, so there is never a gap under the cap or a hole in a
    // room's corner.
    SafeRelease(m_WallTopVB);
    m_WallTopVertexCount = 0;
    if (kitWalls)
    {
        std::vector<VERTEX_3D> top;
        top.reserve(m_VisibleWalls.size() * 30);
        float y = 1.0f;
        const float kBandBottom = 0.985f;  // the kit face's top is 1.0: the band starts just inside its trim
        // One quad, a b c d around its edge, turned to face n (the winding test AddTri uses)
        auto quad = [&](XMFLOAT3 a, XMFLOAT3 b, XMFLOAT3 c, XMFLOAT3 d, XMFLOAT3 n)
        {
            const XMVECTOR va = XMLoadFloat3(&a), vb = XMLoadFloat3(&b), vc = XMLoadFloat3(&c);
            if (XMVectorGetX(XMVector3Dot(XMVector3Cross(vb - va, vc - va), XMLoadFloat3(&n))) < 0.0f)
                std::swap(b, d);
            const XMFLOAT3 p[6] = { a, b, c, a, c, d };
            const XMFLOAT2 uv[6] = { { 0, 1 }, { 0, 0 }, { 1, 0 }, { 0, 1 }, { 1, 0 }, { 1, 1 } };
            for (int i = 0; i < 6; i++)
            {
                VERTEX_3D vtx{};
                vtx.Position = p[i];
                vtx.Normal = n;
                vtx.Diffuse = XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f);
                vtx.TexCoord = uv[i];
                top.push_back(vtx);
            }
        };
        for (int index : m_VisibleWalls)
        {
            const int tx = index % W, tz = index / W;
            const float x0 = (float)tx, z0 = (float)tz, x1 = x0 + 1.0f, z1 = z0 + 1.0f;
            // Each wall as tall as before (1.05 up, varying tile to tile): the steps between
            // neighbours show their sides, and the light and shadow break up along the wall tops
            y = TownDecor::KitWallHeight(tx, tz) - 0.005f;
            quad({ x0, y, z0 }, { x0, y, z1 }, { x1, y, z1 }, { x1, y, z0 }, { 0.0f, 1.0f, 0.0f });
            for (int d = 0; d < 4; d++)
            {
                const int nx = tx + kDX[d], nz = tz + kDZ[d];
                const bool inside = nx >= 0 && nz >= 0 && nx < W && nz < H;
                if (inside && Get(nx, nz) != Tile::Wall)
                {
                    // open ground: a kit face is there, 1.0 high; the band covers the wall above it
                    // (from a hair inside the face's top trim, so no seam shows between them)
                    const float out = 0.004f;       // the face's front sits this far past the tile edge
                    const float bx = kDX[d] > 0 ? x1 + out : kDX[d] < 0 ? x0 - out : 0.0f;
                    const float bz = kDZ[d] > 0 ? z1 + out : kDZ[d] < 0 ? z0 - out : 0.0f;
                    const float b0 = kBandBottom;
                    if (y > b0)
                    {
                        const XMFLOAT3 n((float)kDX[d], 0.0f, (float)kDZ[d]);
                        if (kDX[d] != 0)
                            quad({ bx, b0, z0 }, { bx, y, z0 }, { bx, y, z1 }, { bx, b0, z1 }, n);
                        else
                            quad({ x0, b0, bz }, { x0, y, bz }, { x1, y, bz }, { x1, b0, bz }, n);
                    }
                    continue;
                }
                // Sides toward other walls stay too: the kit face is recessed in its middle (only
                // the base and the top trim are full depth), so at an inside corner of a room the
                // two faces leave a notch into the corner tile, and this side fills it
                const float fx = kDX[d] > 0 ? x1 : x0, fz = kDZ[d] > 0 ? z1 : z0;
                const XMFLOAT3 n((float)kDX[d], 0.0f, (float)kDZ[d]);
                if (kDX[d] != 0)
                    quad({ fx, 0.0f, z0 }, { fx, y, z0 }, { fx, y, z1 }, { fx, 0.0f, z1 }, n);
                else
                    quad({ x0, 0.0f, fz }, { x0, y, fz }, { x1, y, fz }, { x1, 0.0f, fz }, n);
            }
        }
        m_WallTopVertexCount = (UINT)top.size();
        if (m_WallTopVertexCount > 0)
            m_WallTopVB = CreateVB(top.data(), m_WallTopVertexCount);
    }
}

// 7. Ore veins on tiles more than 2 steps from the start; rarer grades deeper.
void TileMap::PlaceOre(uint32_t seed, int floorNo)
{
    std::mt19937 rng(seed ^ (uint32_t)(floorNo * 0x85EBCA6Bu) ^ 0x0BE5u);
    auto randInt = [&](int n) { return std::uniform_int_distribution<int>(0, n - 1)(rng); };
    auto chance = [&](float p) { return std::uniform_real_distribution<float>(0.0f, 1.0f)(rng) < p; };

    m_OreGrade.assign(W * H, 0);
    m_BlockHp.assign(W * H, 0.0f);
    m_BlockDamage.assign(W * H, 0.0f);
    m_BlockShake.assign(W * H, 0.0f);
    m_BlocksLeft = 0;
    if (floorNo <= 0)
        return;                             // the town has no ore

    std::vector<int> open;
    open.reserve(W * H);
    for (int i = 0; i < W * H; i++)
        if (m_Tiles[i] == Tile::Floor && m_Dist[i] > 2)
            open.push_back(i);

    auto takeAt = [&](size_t k) { const int i = open[k]; open[k] = open.back(); open.pop_back(); return i; };

    const float f = (float)floorNo;
    float weights[kOreCount] =
    {
        std::max(14.0f, 62.0f - 6.0f * f),   // copper
        22.0f + 2.0f * f,                    // silver
        8.0f + 2.5f * f,                     // gold
        3.0f + 1.6f * f,                     // crystal
    };
    if (m_Motherlode)
    {
        weights[2] += 18.0f;                 // Motherlode card
        weights[3] += 14.0f;
    }
    const float total = weights[0] + weights[1] + weights[2] + weights[3];

    const int veins = 12 + std::min(6, floorNo);
    for (int v = 0; v < veins && !open.empty(); v++)
    {
        // Pick a grade by weight; the first 3 veins are always copper, so the first
        // pickaxe craft is reachable on every floor (C2)
        float roll = std::uniform_real_distribution<float>(0.0f, total)(rng);
        int grade = 0;
        for (int g = 0; g < kOreCount; g++)
        {
            if (roll < weights[g]) { grade = g; break; }
            roll -= weights[g];
        }
        if (v < 3)
            grade = 0;

        // 65% single block, 35% grows to 2-3 blocks into free neighbours
        const int size = chance(0.35f) ? 2 + randInt(2) : 1;
        int i = takeAt(randInt((int)open.size()));
        for (int c = 0; c < size; c++)
        {
            m_Tiles[i] = Tile::Block;
            m_OreGrade[i] = (uint8_t)grade;
            m_BlockHp[i] = kOre[grade].baseHp + f * (2.0f + grade);
            m_BlocksLeft++;

            if (c == size - 1)
                break;
            const int d = randInt(4);
            const int nx = i % W + kDX[d], nz = i / W + kDZ[d];
            if (Get(nx, nz) != Tile::Floor)
                break;
            auto it = std::find(open.begin(), open.end(), nz * W + nx);
            if (it == open.end())
                break;
            i = takeAt((size_t)(it - open.begin()));
        }
    }
}

// ---------------------------------------------------------------- mining

int TileMap::BlocksInArc(float ox, float oz, float facing, float range, float arc, int* out, int maxOut) const
{
    int count = 0;
    const int rays = std::max(3, (int)lroundf(arc * 4.0f));
    for (int k = 0; k <= rays; k++)
    {
        const float a = facing - arc * 0.5f + arc * k / rays;
        const float ca = cosf(a), sa = sinf(a);
        for (float r = 0.4f; r <= range + 0.05f; r += 0.25f)
        {
            const int tx = (int)floorf(ox + ca * r);
            const int tz = (int)floorf(oz + sa * r);
            const Tile t = Get(tx, tz);
            if (t == Tile::Wall)
                break;
            if (t == Tile::Block || IsTownRock(tx, tz))
            {
                const int index = tz * W + tx;
                bool already = false;
                for (int n = 0; n < count; n++)
                    if (out[n] == index) { already = true; break; }
                if (!already && count < maxOut)
                    out[count++] = index;
                break;
            }
        }
    }
    return count;
}

// A breakable rock in the town field stands on this tile
bool TileMap::IsTownRock(int x, int z) const
{
    if (!IsTown() || x < 0 || z < 0 || x >= W || z >= H || m_PropSolid.empty() || !m_PropSolid[z * W + x])
        return false;
    return m_Decor.RockAt(z * W + x) >= 0;
}

MineResult TileMap::MineBlock(int x, int z, float power, int pickTier)
{
    MineResult result;
    if (IsTownRock(x, z))
    {
        // a town rock: any tool breaks it after a few hits (copper ore's toughness); no drops
        const int i = z * W + x;
        result.hit = true;
        result.townRock = true;
        m_BlockDamage[i] += power;
        if (m_BlockDamage[i] >= kTownRockHp)
        {
            m_BlockDamage[i] = 0.0f;
            m_PropSolid[i] = 0;             // the tile can be walked on now
            m_Decor.HideRock(m_Decor.RockAt(i));
            result.broken = true;
        }
        return result;
    }
    if (Get(x, z) != Tile::Block)
        return result;

    const int i = z * W + x;
    result.hit = true;
    result.grade = m_OreGrade[i];

    // C2: the pickaxe gate. Too weak a pick does no damage; the block only shudders a little.
    if (!PickCanMine(pickTier, result.grade))
    {
        result.locked = true;
        m_BlockShake[i] = 0.08f;
        return result;
    }

    m_BlockDamage[i] += power;
    m_BlockShake[i] = 0.15f;            // juice: wobble
    if (m_BlockDamage[i] >= m_BlockHp[i])
    {
        m_Tiles[i] = Tile::Floor;
        m_BlockDamage[i] = 0.0f;
        m_BlocksLeft--;
        result.broken = true;

        // M7: a short flash in the ore's colour, stronger for gold and crystal
        const OreDef& ore = kOre[result.grade];
        const uint32_t rgb = ((uint32_t)(ore.r * 255.0f) << 16) | ((uint32_t)(ore.g * 255.0f) << 8) | (uint32_t)(ore.b * 255.0f);
        Lighting::Flash(x + 0.5f, 1.0f, z + 0.5f, 5.0f, rgb, 1.0f + result.grade * 0.6f);
    }
    return result;
}

bool TileMap::AddTorch(float x, float z)
{
    if (IsTown() || (int)m_Torches.size() >= kTorchMaxPerFloor)
        return false;
    const Tile t = Get((int)floorf(x), (int)floorf(z));
    if (t == Tile::Wall || t == Tile::Block)
        return false;
    m_Torches.push_back({ x, z, 0.0f });
    return true;
}

int TileMap::GetOreGrade(int x, int z) const
{
    if (Get(x, z) != Tile::Block)
        return -1;
    return m_OreGrade[z * W + x];
}

// ---------------------------------------------------------------- collision

bool TileMap::BoxHits(float x, float z, float half) const
{
    const float eps = 0.001f;   // touching a tile edge is not overlapping it
    const int x0 = (int)floorf(x - half), x1 = (int)floorf(x + half - eps);
    const int z0 = (int)floorf(z - half), z1 = (int)floorf(z + half - eps);
    for (int tz = z0; tz <= z1; tz++)
        for (int tx = x0; tx <= x1; tx++)
            if (Blocks(tx, tz))
                return true;
    return false;
}

void TileMap::StopAtWall(float ax, float az, float& bx, float& bz) const
{
    const float dx = bx - ax, dz = bz - az;
    const float len = sqrtf(dx * dx + dz * dz);
    if (len < 1e-4f)
        return;
    float lastX = ax, lastZ = az;
    const int steps = (int)ceilf(len / 0.1f);
    for (int s = 1; s <= steps; s++)
    {
        const float t = (float)s / steps;
        const float x = ax + dx * t, z = az + dz * t;
        if (Blocks((int)floorf(x), (int)floorf(z)))
            break;
        lastX = x;
        lastZ = z;
    }
    bx = lastX;
    bz = lastZ;
}

void TileMap::MoveAndSlide(Vector3& pos, Vector3& vel, float dt, float half) const
{
    const float dx = vel.x * dt;
    const float dz = vel.z * dt;

    if (!BoxHits(pos.x + dx, pos.z, half)) pos.x += dx; else vel.x = 0.0f;
    if (!BoxHits(pos.x, pos.z + dz, half)) pos.z += dz; else vel.z = 0.0f;

    pos.y += vel.y * dt;
}

// ---------------------------------------------------------------- drawing

void TileMap::Draw()
{
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ctx->IASetInputLayout(m_VertexLayout);
    ctx->VSSetShader(m_VertexShader, NULL, 0);
    ctx->PSSetShader(m_PixelShader, NULL, 0);

    UINT stride = sizeof(VERTEX_3D);
    UINT offset = 0;

    MATERIAL material{};
    material.Diffuse = XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f);
    material.Ambient = XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f);
    material.TextureEnable = TRUE;
    Renderer::SetMaterial(material);

    const bool town = IsTown();
    // The dark forest: the trees and bushes on the wall tiles are the walls, so no wall cubes (only
    // while the forest props are there: without them the floor falls back to the plain dungeon walls)
    const bool forest = IsForest() && m_Decor.Ready();

    // Floor (grass in the town; in the forest the same grass, dark and cold, running past the map
    // edge under the outer trees)
    Renderer::SetWorldMatrix(XMMatrixIdentity());
    if (forest)
    {
        material.Diffuse = XMFLOAT4(0.60f, 0.45f, 1.00f, 1.0f);    // dark moss, about half the stone floor's brightness
        Renderer::SetMaterial(material);
    }
    ctx->PSSetShaderResources(0, 1, (town || forest) ? &m_GrassTexture : &m_FloorTexture);
    ctx->IASetVertexBuffers(0, 1, (town || forest) ? &m_TownFloorVB : &m_FloorVB, &stride, &offset);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ctx->Draw(4, 0);
    if (forest)
    {
        material.Diffuse = XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f);
        Renderer::SetMaterial(material);
    }

    // Walls: one draw call for the whole floor (hedges in the town)
    ctx->PSSetShaderResources(0, 1, town ? &m_HedgeTexture : &m_WallTexture);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    if (forest)
    {
        // nothing: the forest props stand on the wall tiles (drawn with the decor below)
    }
    else if (m_WallTopVB && !town)
    {
        // Kit walls: only the dark caps here; the kit's wall faces are drawn with the decor and the
        // cubes only cast the shadows (DrawShadow), so no cube side sits on top of a kit face
        // plain dark slate (no brick texture), close to the kit's blue-grey stone
        material.TextureEnable = FALSE;
        material.Diffuse = XMFLOAT4(0.22f, 0.24f, 0.28f, 1.0f);
        Renderer::SetMaterial(material);
        ctx->IASetVertexBuffers(0, 1, &m_WallTopVB, &stride, &offset);
        ctx->Draw(m_WallTopVertexCount, 0);
        material.TextureEnable = TRUE;
        material.Diffuse = XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f);
        Renderer::SetMaterial(material);
    }
    else if (m_WallVB)
    {
        ctx->IASetVertexBuffers(0, 1, &m_WallVB, &stride, &offset);
        ctx->Draw(m_WallVertexCount, 0);
    }
    m_DrawnWalls = (int)m_VisibleWalls.size();

    // Ore blocks: rocks with ore pieces (or the old tinted cubes), shrinking a little as they take damage
    const bool oreRocks = TownDecor::GetSettings().oreRocks && m_OreRockVB[0] && m_NuggetVB && m_CrystalVB;
    ctx->IASetVertexBuffers(0, 1, &m_CubeVB, &stride, &offset);
    for (int i = 0; i < W * H; i++)
    {
        if (m_Tiles[i] != Tile::Block)
            continue;
        const int x = i % W, z = i / W;
        const float damage = std::min(1.0f, m_BlockDamage[i] / m_BlockHp[i]);
        const float size = 0.8f * (1.0f - damage * 0.18f);
        const float wobble = WobbleOffset(i);
        const Vector3 center(x + 0.5f + wobble, size * 0.5f, z + 0.5f - wobble * 0.6f);
        if (!Culling::SphereVisible(center.x, center.y, center.z, size * 0.87f))
            continue;                       // frustum culling: off screen
        if (oreRocks)
        {
            DrawOreBlock(i, size, wobble, material);
            continue;
        }

        const OreDef& ore = kOre[m_OreGrade[i]];
        material.Diffuse = XMFLOAT4(ore.r, ore.g, ore.b, 1.0f);
        // Glow (M7): crystal shines on its own, gold a little
        if (m_OreGrade[i] == 3)
            material.Emission = XMFLOAT4(0.12f, 0.35f, 0.40f, 0.0f);
        else if (m_OreGrade[i] == 2)
            material.Emission = XMFLOAT4(0.12f, 0.08f, 0.0f, 0.0f);
        else
            material.Emission = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);
        Renderer::SetMaterial(material);
        Renderer::SetWorldMatrix(XMMatrixScaling(size, size, size) *
            XMMatrixTranslation(center.x, center.y, center.z));
        ctx->Draw(m_CubeVertexCount, 0);
    }
    material.Emission = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);
    material.Diffuse = XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f);
    material.TextureEnable = TRUE;
    Renderer::SetMaterial(material);
    ctx->PSSetShaderResources(0, 1, &m_WallTexture);

    if (town)
    {
        DrawTown(material);                 // the gate replaces the stairs marker
        return;
    }

    // Cave grass (TownDecor): cut-out cards, lit by the lamp, dark under the fog of war
    if (m_Decor.Ready())
        m_Decor.Draw(m_PixelShader);

    // C3: placed torches, a thin stick and a small glowing flame (hidden out of sight like monsters)
    material.TextureEnable = FALSE;
    ctx->IASetVertexBuffers(0, 1, &m_CubeVB, &stride, &offset);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    for (size_t t = 0; t < m_Torches.size(); t++)
    {
        const TorchInstance& torch = m_Torches[t];
        if (torch.fade <= 0.01f || !Culling::SphereVisible(torch.x, 0.5f, torch.z, 0.5f))
            continue;                       // out of sight (fades out) or off screen
        const float f = torch.fade;
        material.Diffuse = XMFLOAT4(0.40f * f, 0.26f * f, 0.14f * f, 1.0f);
        material.Emission = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);
        Renderer::SetMaterial(material);
        Renderer::SetWorldMatrix(XMMatrixScaling(0.06f, 0.8f, 0.06f) * XMMatrixTranslation(torch.x, 0.4f, torch.z));
        ctx->Draw(m_CubeVertexCount, 0);
        const float flicker = Lighting::Flicker(10.0f + t * 2.3f);
        material.Diffuse = XMFLOAT4(1.0f * f, 0.6f * f, 0.25f * f, 1.0f);
        material.Emission = XMFLOAT4(0.9f * flicker * f, 0.5f * flicker * f, 0.15f * f, 0.0f);
        Renderer::SetMaterial(material);
        Renderer::SetWorldMatrix(XMMatrixScaling(0.12f, 0.16f, 0.12f) * XMMatrixTranslation(torch.x, 0.88f, torch.z));
        ctx->Draw(m_CubeVertexCount, 0);
    }

    // Stairs marker: a flat gold square (not while the boss floor hides it)
    if (m_StairsHidden)
        return;
    material.TextureEnable = FALSE;
    material.Diffuse = XMFLOAT4(0.88f, 0.66f, 0.23f, 1.0f);
    material.Emission = XMFLOAT4(0.35f, 0.25f, 0.08f, 0.0f);    // visible even in the dark
    Renderer::SetMaterial(material);
    Renderer::SetWorldMatrix(XMMatrixScaling(0.8f, 1.0f, 0.8f) *
        XMMatrixTranslation(m_StairsX + 0.5f, 0.02f, m_StairsZ + 0.5f));
    ctx->IASetVertexBuffers(0, 1, &m_QuadVB, &stride, &offset);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ctx->Draw(4, 0);
}

// Town (C8): the dungeon gate (two stone pillars, a lintel, a dark doorway, two torches)
// and the ring of trees.
void TileMap::DrawTown(MATERIAL& material)
{
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    UINT stride = sizeof(VERTEX_3D);
    UINT offset = 0;
    const float gx = m_StairsX + 0.5f, gz = m_StairsZ + 0.5f;

    // Stone pillars and lintel: brick-textured cubes
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->IASetVertexBuffers(0, 1, &m_CubeVB, &stride, &offset);
    ctx->PSSetShaderResources(0, 1, &m_WallTexture);
    material.TextureEnable = TRUE;
    material.Diffuse = XMFLOAT4(0.70f, 0.68f, 0.66f, 1.0f);
    material.Emission = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);
    Renderer::SetMaterial(material);
    for (int side = -1; side <= 1; side += 2)
    {
        Renderer::SetWorldMatrix(XMMatrixScaling(0.32f, 1.7f, 0.32f) *
            XMMatrixTranslation(gx + side * 0.55f, 0.85f, gz));
        ctx->Draw(m_CubeVertexCount, 0);
    }
    Renderer::SetWorldMatrix(XMMatrixScaling(1.46f, 0.24f, 0.38f) * XMMatrixTranslation(gx, 1.82f, gz));
    ctx->Draw(m_CubeVertexCount, 0);

    // Torches: a thin stick and a small glowing flame beside each pillar
    material.TextureEnable = FALSE;
    for (int side = -1; side <= 1; side += 2)
    {
        const float tx = gx + side * 0.85f, tz = gz - 0.2f;
        material.Diffuse = XMFLOAT4(0.40f, 0.26f, 0.14f, 1.0f);
        material.Emission = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);
        Renderer::SetMaterial(material);
        Renderer::SetWorldMatrix(XMMatrixScaling(0.06f, 1.1f, 0.06f) * XMMatrixTranslation(tx, 0.55f, tz));
        ctx->Draw(m_CubeVertexCount, 0);
        const float flicker = Lighting::Flicker(side * 3.0f);
        material.Diffuse = XMFLOAT4(1.0f, 0.6f, 0.25f, 1.0f);
        material.Emission = XMFLOAT4(0.9f * flicker, 0.5f * flicker, 0.15f, 0.0f);
        Renderer::SetMaterial(material);
        Renderer::SetWorldMatrix(XMMatrixScaling(0.13f, 0.18f, 0.13f) * XMMatrixTranslation(tx, 1.18f, tz));
        ctx->Draw(m_CubeVertexCount, 0);
    }

    // Doorway: a dark upright quad between the pillars, facing the camera
    material.Diffuse = XMFLOAT4(0.03f, 0.02f, 0.02f, 1.0f);
    material.Emission = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);
    Renderer::SetMaterial(material);
    Renderer::SetWorldMatrix(XMMatrixScaling(0.78f, 1.0f, 1.7f) * XMMatrixRotationX(-XM_PIDIV2) *
        XMMatrixTranslation(gx, 0.85f, gz + 0.1f));
    ctx->IASetVertexBuffers(0, 1, &m_QuadVB, &stride, &offset);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ctx->Draw(4, 0);

    // The nature models (TownDecor); without them, the code-made trees: colours in the vertices
    if (m_Decor.Ready())
    {
        DrawTownRockCracks(material);       // on the rocks being broken (the depth test sorts the order)
        m_Decor.Draw(m_PixelShader);
        return;
    }
    material.Diffuse = XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f);
    Renderer::SetMaterial(material);
    ctx->IASetVertexBuffers(0, 1, &m_TreeVB, &stride, &offset);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    for (const TreeInstance& t : m_Trees)
    {
        if (!Culling::SphereVisible(t.x, 1.1f * t.scale, t.z, 1.3f * t.scale))
            continue;                       // frustum culling
        Renderer::SetWorldMatrix(XMMatrixScaling(t.scale, t.scale, t.scale) * XMMatrixTranslation(t.x, 0.0f, t.z));
        ctx->Draw(m_TreeVertexCount, 0);
    }
}

// Shadow pass (M8): walls and ore blocks, depth only (no pixel shader).
void TileMap::DrawShadow()
{
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ctx->IASetInputLayout(m_VertexLayout);
    ctx->VSSetShader(m_VertexShader, NULL, 0);
    ctx->PSSetShader(nullptr, NULL, 0);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    UINT stride = sizeof(VERTEX_3D);
    UINT offset = 0;
    const bool forest = IsForest() && m_Decor.Ready();    // the trees cast instead of wall cubes

    if (m_WallVB && !forest)
    {
        Renderer::SetWorldMatrix(XMMatrixIdentity());
        ctx->IASetVertexBuffers(0, 1, &m_WallVB, &stride, &offset);
        ctx->Draw(m_WallVertexCount, 0);
    }

    // Ore blocks: the rock shape casts the shadow when ore is drawn as rocks (the pieces are too small to matter)
    const bool oreRocks = TownDecor::GetSettings().oreRocks && m_OreRockVB[0];
    ctx->IASetVertexBuffers(0, 1, &m_CubeVB, &stride, &offset);
    for (int i = 0; i < W * H; i++)
    {
        if (m_Tiles[i] != Tile::Block)
            continue;
        const float damage = std::min(1.0f, m_BlockDamage[i] / m_BlockHp[i]);
        const float size = 0.8f * (1.0f - damage * 0.18f);
        if (!Culling::SphereVisible(i % W + 0.5f, size * 0.5f, i / W + 0.5f, size * 0.87f + 0.05f))
            continue;                       // outside this shadow camera (moon box or lamp cube face)
        if (oreRocks)
        {
            Renderer::SetWorldMatrix(OreBlockWorld(i, size, WobbleOffset(i)));
            ctx->IASetVertexBuffers(0, 1, &m_OreRockVB[i % kOreRockShapes], &stride, &offset);
            ctx->Draw(m_OreRockVertexCount, 0);
            continue;
        }
        ctx->IASetVertexBuffers(0, 1, &m_CubeVB, &stride, &offset);
        Renderer::SetWorldMatrix(XMMatrixScaling(size, size, size) *
            XMMatrixTranslation(i % W + 0.5f + WobbleOffset(i), size * 0.5f, i / W + 0.5f));
        ctx->Draw(m_CubeVertexCount, 0);
    }
    ctx->IASetVertexBuffers(0, 1, &m_CubeVB, &stride, &offset);

    if (IsTown())
    {
        // The gate and the trees cast sun shadows too
        const float gx = m_StairsX + 0.5f, gz = m_StairsZ + 0.5f;
        for (int side = -1; side <= 1; side += 2)
        {
            Renderer::SetWorldMatrix(XMMatrixScaling(0.32f, 1.7f, 0.32f) * XMMatrixTranslation(gx + side * 0.55f, 0.85f, gz));
            ctx->Draw(m_CubeVertexCount, 0);
        }
        Renderer::SetWorldMatrix(XMMatrixScaling(1.46f, 0.24f, 0.38f) * XMMatrixTranslation(gx, 1.82f, gz));
        ctx->Draw(m_CubeVertexCount, 0);

        if (m_Decor.Ready())
            m_Decor.DrawShadow();           // trees, bushes and rocks (leaves alpha-tested)
        else
        {
            ctx->IASetVertexBuffers(0, 1, &m_TreeVB, &stride, &offset);
            for (const TreeInstance& t : m_Trees)
            {
                if (!Culling::SphereVisible(t.x, 1.1f * t.scale, t.z, 1.3f * t.scale))
                    continue;
                Renderer::SetWorldMatrix(XMMatrixScaling(t.scale, t.scale, t.scale) * XMMatrixTranslation(t.x, 0.0f, t.z));
                ctx->Draw(m_TreeVertexCount, 0);
            }
        }
    }
    else if (forest)
        m_Decor.DrawShadow();               // trees, bushes and rocks (leaves alpha-tested; last: own shaders)
    else if (m_WallTopVB)
    {
        // Kit walls: the caps, the slate bands above the faces and the sides cast too (the cubes
        // stop behind the faces), then the faces themselves (last: TownDecor sets its own shaders)
        Renderer::SetWorldMatrix(XMMatrixIdentity());
        ctx->IASetVertexBuffers(0, 1, &m_WallTopVB, &stride, &offset);
        ctx->Draw(m_WallTopVertexCount, 0);
        m_Decor.DrawWallShadows();
    }
}

// ---------------------------------------------------------------- fog of war

// Line of sight from a point to the centre of tile (tx, tz), sampled every half tile.
// Walls block it (ore blocks do not); the target tile itself never blocks, so walls are seen.
bool TileMap::CanSee(float ax, float az, int tx, int tz) const
{
    const float bx = tx + 0.5f, bz = tz + 0.5f;
    const float dx = bx - ax, dz = bz - az;
    const int n = (int)ceilf(std::max(fabsf(dx), fabsf(dz)) * 2.0f);
    for (int s = 1; s < n; s++)
    {
        const float t = (float)s / n;
        const int sx = (int)floorf(ax + dx * t), sz = (int)floorf(az + dz * t);
        if (sx == tx && sz == tz)
            break;                          // reached the target tile
        if (Get(sx, sz) == Tile::Wall)
            return false;
    }
    return true;
}

void TileMap::UpdateVisibility(float x, float z, float radius)
{
    const int px = std::min(std::max((int)floorf(x), 0), W - 1);
    const int pz = std::min(std::max((int)floorf(z), 0), H - 1);
    const int tile = pz * W + px;
    if (tile == m_ViewTile && radius == m_ViewRadius && m_BlocksLeft == m_ViewBlocks)
        return;                             // nothing changed since last time
    m_ViewTile = tile;
    m_ViewRadius = radius;
    m_ViewBlocks = m_BlocksLeft;

    std::fill(m_Visible.begin(), m_Visible.end(), (uint8_t)0);
    const int r = (int)ceilf(radius);
    const float cx = px + 0.5f, cz = pz + 0.5f;
    for (int tz = pz - r; tz <= pz + r; tz++)
        for (int tx = px - r; tx <= px + r; tx++)
        {
            if (tx < 0 || tz < 0 || tx >= W || tz >= H)
                continue;
            const float dx = tx + 0.5f - cx, dz = tz + 0.5f - cz;
            if (dx * dx + dz * dz > radius * radius)
                continue;
            if (!CanSee(cx, cz, tx, tz))
                continue;
            m_Visible[tz * W + tx] = 1;
            m_Seen[tz * W + tx] = 1;
        }

    // Clean wall edges: a wall or ore block touching visible open floor counts as visible, so the
    // outline of the room is lit evenly instead of half fading into the dark
    if (Lighting::GetSettings().fogWallEdges)
        for (int tz = pz - r - 1; tz <= pz + r + 1; tz++)
            for (int tx = px - r - 1; tx <= px + r + 1; tx++)
            {
                if (tx < 0 || tz < 0 || tx >= W || tz >= H || m_Visible[tz * W + tx] || !Blocks(tx, tz))
                    continue;
                bool touches = false;
                for (int dz = -1; dz <= 1 && !touches; dz++)
                    for (int dx = -1; dx <= 1 && !touches; dx++)
                    {
                        const int nx = tx + dx, nz = tz + dz;
                        touches = nx >= 0 && nz >= 0 && nx < W && nz < H &&
                                  m_Visible[nz * W + nx] && !Blocks(nx, nz);
                    }
                if (touches)
                {
                    m_Visible[tz * W + tx] = 1;
                    m_Seen[tz * W + tx] = 1;
                }
            }

    // The dark forest: the trees and bushes on the wall tiles hang over the wall tiles behind them,
    // and each pixel takes the fog of the tile it is over, so those halves stayed black however close
    // the player came. One more ring: a wall next to a revealed wall counts as revealed too (only more
    // forest behind it, nothing to discover). Marked first, then applied, so the ring does not spread.
    if (IsForest())
    {
        std::vector<int> ring;
        for (int tz = pz - r - 2; tz <= pz + r + 2; tz++)
            for (int tx = px - r - 2; tx <= px + r + 2; tx++)
            {
                if (tx < 0 || tz < 0 || tx >= W || tz >= H || m_Visible[tz * W + tx] || Get(tx, tz) != Tile::Wall)
                    continue;
                bool touches = false;
                for (int dz = -1; dz <= 1 && !touches; dz++)
                    for (int dx = -1; dx <= 1 && !touches; dx++)
                    {
                        const int nx = tx + dx, nz = tz + dz;
                        touches = nx >= 0 && nz >= 0 && nx < W && nz < H &&
                                  m_Visible[nz * W + nx] && Get(nx, nz) == Tile::Wall;
                    }
                if (touches)
                    ring.push_back(tz * W + tx);
            }
        for (int i : ring)
        {
            m_Visible[i] = 1;
            m_Seen[i] = 1;
        }
    }
    m_FogDirty = true;
}

// Fog-of-war polish: every tile's brightness moves toward its target (visible 1, remembered =
// seen brightness, never seen 0) at fogFadeSpeed per second instead of snapping, and so does
// its "remembered" tint. Torches fade with their tile. Marks the texture dirty while moving.
void TileMap::AnimateFog(float dt)
{
    if (m_FogLevel.size() != m_Visible.size())
    {
        m_FogLevel.assign(m_Visible.size(), 0.0f);
        m_FogMemory.assign(m_Visible.size(), 0.0f);
    }
    const Lighting::Settings& ls = Lighting::GetSettings();
    const float seen = std::min(std::max(ls.seenBrightness, 0.0f), 1.0f);
    const float step = ls.fogFadeSpeed > 0.0f ? ls.fogFadeSpeed * dt : 1.0f;
    auto approach = [step](float& value, float target) -> bool
        {
            if (value == target)
                return false;
            value = value < target ? std::min(value + step, target) : std::max(value - step, target);
            return true;
        };
    bool changed = false;
    for (size_t i = 0; i < m_Visible.size(); i++)
    {
        const float target = m_Visible[i] ? 1.0f : (m_Seen[i] ? seen : 0.0f);
        const float memory = (m_Seen[i] && !m_Visible[i]) ? 1.0f : 0.0f;
        changed |= approach(m_FogLevel[i], target);
        changed |= approach(m_FogMemory[i], memory);
    }
    if (changed)
        m_FogDirty = true;

    const float torchStep = ls.objectFadeSpeed > 0.0f ? ls.objectFadeSpeed * dt : 1.0f;
    for (TorchInstance& t : m_Torches)
    {
        const float target = IsVisible((int)floorf(t.x), (int)floorf(t.z)) ? 1.0f : 0.0f;
        t.fade = t.fade < target ? std::min(t.fade + torchStep, target) : std::max(t.fade - torchStep, target);
    }
}

bool TileMap::IsSeen(int x, int z) const
{
    if (!Lighting::GetSettings().fogOfWar || IsTown())
        return true;
    if (x < 0 || z < 0 || x >= W || z >= H || m_Seen.empty())
        return false;
    return m_Seen[z * W + x] != 0;
}

bool TileMap::IsVisible(int x, int z) const
{
    if (!Lighting::GetSettings().fogOfWar || IsTown())
        return true;                        // the town is always fully visible
    if (x < 0 || z < 0 || x >= W || z >= H || m_Visible.empty())
        return false;
    return m_Visible[z * W + x] != 0;
}

void TileMap::RevealAll()
{
    std::fill(m_Seen.begin(), m_Seen.end(), (uint8_t)1);
    m_FogDirty = true;
}

// Build the 48x34 brightness texture (created on first use) and upload it when it changed.
void TileMap::UploadFog()
{
    if (m_Visible.empty())
        return;
    ID3D11Device* device = Renderer::GetDevice();
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();

    if (!m_FogTexture)
    {
        D3D11_TEXTURE2D_DESC td{};
        td.Width = W;
        td.Height = H;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8_UNORM;    // r = brightness, g = remembered amount
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DYNAMIC;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        td.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        device->CreateTexture2D(&td, nullptr, &m_FogTexture);
        assert(m_FogTexture);
        device->CreateShaderResourceView(m_FogTexture, nullptr, &m_FogSRV);

        D3D11_SAMPLER_DESC sd{};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;   // soft edges between visible / seen / unseen
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        device->CreateSamplerState(&sd, &m_FogSampler);
        m_FogDirty = true;
    }

    if (!m_FogDirty || m_FogLevel.size() != m_Visible.size())
        return;                             // AnimateFog marks it dirty while anything is fading
    m_FogDirty = false;

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (SUCCEEDED(ctx->Map(m_FogTexture, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
    {
        for (int z = 0; z < H; z++)
        {
            uint8_t* row = (uint8_t*)mapped.pData + z * mapped.RowPitch;     // rows may be padded
            for (int x = 0; x < W; x++)
            {
                const int i = z * W + x;
                row[x * 2 + 0] = (uint8_t)(m_FogLevel[i] * 255.0f + 0.5f);
                row[x * 2 + 1] = (uint8_t)(m_FogMemory[i] * 255.0f + 0.5f);
            }
        }
        ctx->Unmap(m_FogTexture, 0);
    }
}

// Juice: a block that was just hit shakes sideways for 0.15 s (strength from the F1 panel).
float TileMap::WobbleOffset(int i) const
{
    const Juice::Settings& js = Juice::GetSettings();
    if (!js.wobble || m_BlockShake.empty() || m_BlockShake[i] <= 0.0f)
        return 0.0f;
    return sinf(m_Time * 90.0f + i) * 0.05f * js.wobbleStrength * (m_BlockShake[i] / 0.15f);
}

// ------------------------------------------------------------------------------- ore blocks

namespace
{
    // Flat-shaded triangle list from points and faces (each face's normal points away from centre)
    void AddFlatFaces(std::vector<VERTEX_3D>& out, const std::vector<XMFLOAT3>& p,
                      const std::vector<std::array<int, 3>>& faces, XMFLOAT3 centre)
    {
        const XMVECTOR c = XMLoadFloat3(&centre);
        for (const auto& f : faces)
        {
            const XMVECTOR a = XMLoadFloat3(&p[f[0]]), b = XMLoadFloat3(&p[f[1]]), d = XMLoadFloat3(&p[f[2]]);
            XMVECTOR n = XMVector3Normalize(XMVector3Cross(b - a, d - a));
            if (XMVectorGetX(XMVector3Dot(n, (a + b + d) / 3.0f - c)) < 0.0f)
                n = -n;
            XMFLOAT3 nf;
            XMStoreFloat3(&nf, n);
            AddTri(out, p[f[0]], p[f[1]], p[f[2]], nf, XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f));
        }
    }

    // Unit icosahedron, optionally split once (12 points / 20 faces, or 42 / 80)
    void Icosphere(bool split, std::vector<XMFLOAT3>& p, std::vector<std::array<int, 3>>& faces)
    {
        const float t = (1.0f + sqrtf(5.0f)) * 0.5f;
        p = { { -1, t, 0 }, { 1, t, 0 }, { -1, -t, 0 }, { 1, -t, 0 }, { 0, -1, t }, { 0, 1, t },
              { 0, -1, -t }, { 0, 1, -t }, { t, 0, -1 }, { t, 0, 1 }, { -t, 0, -1 }, { -t, 0, 1 } };
        faces = { { 0, 11, 5 }, { 0, 5, 1 }, { 0, 1, 7 }, { 0, 7, 10 }, { 0, 10, 11 }, { 1, 5, 9 }, { 5, 11, 4 },
                  { 11, 10, 2 }, { 10, 7, 6 }, { 7, 1, 8 }, { 3, 9, 4 }, { 3, 4, 2 }, { 3, 2, 6 }, { 3, 6, 8 },
                  { 3, 8, 9 }, { 4, 9, 5 }, { 2, 4, 11 }, { 6, 2, 10 }, { 8, 6, 7 }, { 9, 8, 1 } };
        if (split)
        {
            std::vector<std::array<int, 3>> next;
            std::vector<std::pair<long long, int>> cache;
            auto mid = [&](int a, int b)
            {
                const long long key = (long long)std::min(a, b) * 1000 + std::max(a, b);
                for (const auto& e : cache)
                    if (e.first == key)
                        return e.second;
                p.push_back(XMFLOAT3((p[a].x + p[b].x) * 0.5f, (p[a].y + p[b].y) * 0.5f, (p[a].z + p[b].z) * 0.5f));
                cache.push_back({ key, (int)p.size() - 1 });
                return (int)p.size() - 1;
            };
            for (const auto& f : faces)
            {
                const int ab = mid(f[0], f[1]), bc = mid(f[1], f[2]), ca = mid(f[2], f[0]);
                next.push_back({ f[0], ab, ca });
                next.push_back({ f[1], bc, ab });
                next.push_back({ f[2], ca, bc });
                next.push_back({ ab, bc, ca });
            }
            faces = next;
        }
        for (XMFLOAT3& v : p)
        {
            const float len = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
            v = XMFLOAT3(v.x / len, v.y / len, v.z / len);
        }
    }

    float Hash01(uint32_t n)
    {
        n = (n ^ 61u) ^ (n >> 16);
        n *= 9u;
        n ^= n >> 4;
        n *= 0x27d4eb2du;
        n ^= n >> 15;
        return (n & 0xFFFFFF) / 16777216.0f;
    }
}

// The rock shapes, the nugget and the crystal, all in the ore block's unit space: x and z about
// -0.5..0.5, sitting on y = -0.5 and reaching about y = 0.5 (the old cube's box)
void TileMap::BuildOreMeshes()
{
    std::vector<XMFLOAT3> p;
    std::vector<std::array<int, 3>> faces;
    for (int s = 0; s < kOreRockShapes; s++)
    {
        Icosphere(true, p, faces);
        std::mt19937 rng(0x0BE5u + s * 7919u);
        std::uniform_real_distribution<float> bump(0.82f, 1.12f);
        for (XMFLOAT3& v : p)
        {
            const float r = 0.5f * bump(rng);
            v = XMFLOAT3(v.x * r * 1.08f, v.y * r, v.z * r * 1.08f);
            v.y = std::max(v.y, -0.30f);           // a flat bottom, so it sits on the floor
        }
        float lo = 1e9f, hi = -1e9f;
        for (const XMFLOAT3& v : p) { lo = std::min(lo, v.y); hi = std::max(hi, v.y); }
        for (XMFLOAT3& v : p)
            v.y = -0.5f + (v.y - lo) / (hi - lo);  // fill y -0.5..0.5 exactly
        std::vector<VERTEX_3D> out;
        AddFlatFaces(out, p, faces, XMFLOAT3(0.0f, -0.1f, 0.0f));
        m_OreRockVertexCount = (UINT)out.size();
        m_OreRockVB[s] = CreateVB(out.data(), m_OreRockVertexCount);
        m_OreRockSpots[s].clear();
        for (const XMFLOAT3& v : p)
            if (v.y > -0.25f)                       // on the sides and top, not by the floor
                m_OreRockSpots[s].push_back(v);

        // Crack stages for this shape. Each stage keeps the last one's cracks and adds more, so the
        // cracks only ever grow: 1 a few short ones, 2 longer with forks, 3 the rock split all over.
        // They start on the top (seen from any side, whatever way the rock is turned): stage 1 is
        // a star of cracks out of one impact point, stage 2 more and longer ones out of it with
        // forks, stage 3 adds cracks from other points so the whole rock is split.
        std::mt19937 crackRng(0xC4ACu + s * 104729u);
        std::vector<VERTEX_3D> cracks;
        CrackWalker walker{ p, faces, crackRng, cracks, XMVectorSet(0.0f, -0.05f, 0.0f, 0.0f) };
        std::vector<XMFLOAT3> top;
        for (const XMFLOAT3& v : p)
            if (v.y > 0.15f)
                top.push_back(v);
        if (top.empty())
            top = m_OreRockSpots[s];
        auto pick = [&]() { return top[std::uniform_int_distribution<size_t>(0, top.size() - 1)(crackRng)]; };
        const XMFLOAT3 impact = pick();
        const float spin = walker.Rand(0.0f, XM_2PI);
        for (int stage = 0; stage < kCrackStages; stage++)
        {
            if (!top.empty())
            {
                if (stage == 0)
                    for (int c = 0; c < 3; c++)         // the first hit: a three-way star
                        walker.Crack(impact, spin + XM_2PI * c / 3.0f + walker.Rand(-0.3f, 0.3f), 5, 0.045f, 0.0f);
                else if (stage == 1)
                    for (int c = 0; c < 3; c++)         // longer, forking, between the first ones
                        walker.Crack(impact, spin + XM_2PI * (c + 0.5f) / 3.0f + walker.Rand(-0.3f, 0.3f), 8, 0.05f, 0.35f);
                else
                    for (int c = 0; c < 4; c++)         // split all over, from new points
                        walker.Crack(pick(), walker.Rand(0.0f, XM_2PI), 9, 0.05f, 0.5f);
            }
            m_CrackVertexCount[s][stage] = (UINT)cracks.size();
            m_CrackVB[s][stage] = cracks.empty() ? nullptr : CreateVB(cracks.data(), m_CrackVertexCount[s][stage]);
        }
    }

    // Nugget: a lumpy little ball of radius about 1
    {
        Icosphere(false, p, faces);
        std::mt19937 rng(0x60D1u);
        std::uniform_real_distribution<float> bump(0.75f, 1.15f);
        for (XMFLOAT3& v : p)
        {
            const float r = bump(rng);
            v = XMFLOAT3(v.x * r, v.y * r * 0.8f, v.z * r);
        }
        std::vector<VERTEX_3D> out;
        AddFlatFaces(out, p, faces, XMFLOAT3(0.0f, 0.0f, 0.0f));
        m_NuggetVertexCount = (UINT)out.size();
        m_NuggetVB = CreateVB(out.data(), m_NuggetVertexCount);
    }

    // Crystal: a six-sided prism with a pointed tip, radius 1, base at y = 0 and tip at y = 1
    {
        p.clear();
        faces.clear();
        const int n = 6;
        for (int k = 0; k < n; k++)
        {
            const float a = k * XM_2PI / n;
            p.push_back(XMFLOAT3(cosf(a), 0.0f, sinf(a)));
            p.push_back(XMFLOAT3(cosf(a), 0.7f, sinf(a)));
        }
        p.push_back(XMFLOAT3(0.0f, 1.0f, 0.0f));   // tip
        const int tip = n * 2;
        for (int k = 0; k < n; k++)
        {
            const int b0 = k * 2, t0 = k * 2 + 1, b1 = ((k + 1) % n) * 2, t1 = b1 + 1;
            faces.push_back({ b0, t0, t1 });
            faces.push_back({ b0, t1, b1 });
            faces.push_back({ t0, tip, t1 });
        }
        std::vector<VERTEX_3D> out;
        AddFlatFaces(out, p, faces, XMFLOAT3(0.0f, 0.4f, 0.0f));
        m_CrystalVertexCount = (UINT)out.size();
        m_CrystalVB = CreateVB(out.data(), m_CrystalVertexCount);
    }
}

// The rock's world matrix: the tile's own turn, the block's size (it shrinks as it is hit) and the hit wobble
XMMATRIX TileMap::OreBlockWorld(int i, float size, float wobble) const
{
    const float x = i % W + 0.5f + wobble, z = i / W + 0.5f - wobble * 0.6f;
    return XMMatrixRotationY(Hash01((uint32_t)i * 31u + 7u) * XM_2PI) *
           XMMatrixScaling(size * 1.1f, size, size * 1.1f) * XMMatrixTranslation(x, size * 0.5f, z);
}

// One ore block: the grey rock (a little of the ore's colour in it), then its ore pieces. The
// pieces come off one by one as the block takes damage, so you can see it is nearly broken.
// Crack stages for the town's breakable rocks. The rock's shape comes from its OBJ file (the
// model loader keeps no copy): positions and faces, fanned into triangles. It is moved and scaled
// so it is about 1 across with its bottom at y = -0.5, the size the crack walker is made for.
void TileMap::BuildTownRockCracks()
{
    for (int m = 0; m < kTownRockModels; m++)
    {
        char path[96];
        snprintf(path, sizeof(path), "asset\\model\\Nature\\OBJ\\Rock_Medium_%d.obj", m + 1);
        FILE* file = fopen(path, "r");
        if (!file)
            continue;                           // no model: no cracks (the rock still breaks)
        std::vector<XMFLOAT3> p;
        std::vector<std::array<int, 3>> faces;
        char line[512];
        while (fgets(line, sizeof(line), file))
        {
            if (line[0] == 'v' && line[1] == ' ')
            {
                XMFLOAT3 v(0.0f, 0.0f, 0.0f);
                if (sscanf(line + 2, "%f %f %f", &v.x, &v.y, &v.z) == 3)
                    p.push_back(v);
            }
            else if (line[0] == 'f' && line[1] == ' ')
            {
                int ids[32], n = 0;
                for (char* tok = strtok(line + 2, " \t\r\n"); tok && n < 32; tok = strtok(nullptr, " \t\r\n"))
                    ids[n++] = atoi(tok) - 1;   // "12/5/7": the position index comes first
                for (int k = 1; k + 1 < n; k++)
                    faces.push_back({ ids[0], ids[k], ids[k + 1] });
            }
        }
        fclose(file);
        faces.erase(std::remove_if(faces.begin(), faces.end(), [&](const std::array<int, 3>& f)
            { return f[0] < 0 || f[1] < 0 || f[2] < 0 || f[0] >= (int)p.size() || f[1] >= (int)p.size() || f[2] >= (int)p.size(); }),
            faces.end());
        if (p.empty() || faces.empty())
            continue;

        XMFLOAT3 lo(1e9f, 1e9f, 1e9f), hi(-1e9f, -1e9f, -1e9f);
        for (const XMFLOAT3& v : p)
        {
            lo = XMFLOAT3(std::min(lo.x, v.x), std::min(lo.y, v.y), std::min(lo.z, v.z));
            hi = XMFLOAT3(std::max(hi.x, v.x), std::max(hi.y, v.y), std::max(hi.z, v.z));
        }
        const float size = std::max(hi.x - lo.x, std::max(hi.y - lo.y, hi.z - lo.z));
        const float cx = (lo.x + hi.x) * 0.5f, cy = lo.y + size * 0.5f, cz = (lo.z + hi.z) * 0.5f;
        float* fit = m_TownRockFit[m];
        fit[0] = cx; fit[1] = cy; fit[2] = cz; fit[3] = size;
        for (XMFLOAT3& v : p)
            v = XMFLOAT3((v.x - cx) / size, (v.y - cy) / size, (v.z - cz) / size);
        const float top = (hi.y - cy) / size;   // the rock's top in this frame (its bottom is -0.5)

        // as on the ore rocks: a star out of one point on top, then longer forks, then all over.
        // The rays that find the surface start from the average of the rock's points: inside it
        // (the middle of its box is not, for Rock_Medium_2, so its rays missed the surface).
        XMFLOAT3 mid(0.0f, 0.0f, 0.0f);
        for (const XMFLOAT3& v : p)
            mid = XMFLOAT3(mid.x + v.x / p.size(), mid.y + v.y / p.size(), mid.z + v.z / p.size());
        std::mt19937 crackRng(0x70C4u + m * 104729u);
        std::vector<VERTEX_3D> cracks;
        CrackWalker walker{ p, faces, crackRng, cracks, XMVectorSet(mid.x, mid.y, mid.z, 0.0f) };
        std::vector<XMFLOAT3> upper;
        for (const XMFLOAT3& v : p)
            if (v.y > -0.5f + (top + 0.5f) * 0.6f)
                upper.push_back(v);
        if (upper.empty())
            continue;
        auto pick = [&]() { return upper[std::uniform_int_distribution<size_t>(0, upper.size() - 1)(crackRng)]; };
        const XMFLOAT3 impact = pick();
        const float spin = walker.Rand(0.0f, XM_2PI);
        for (int stage = 0; stage < kCrackStages; stage++)
        {
            if (stage == 0)
                for (int c = 0; c < 3; c++)
                    walker.Crack(impact, spin + XM_2PI * c / 3.0f + walker.Rand(-0.3f, 0.3f), 5, 0.04f, 0.0f);
            else if (stage == 1)
                for (int c = 0; c < 3; c++)
                    walker.Crack(impact, spin + XM_2PI * (c + 0.5f) / 3.0f + walker.Rand(-0.3f, 0.3f), 8, 0.045f, 0.35f);
            else
                for (int c = 0; c < 4; c++)
                    walker.Crack(pick(), walker.Rand(0.0f, XM_2PI), 9, 0.045f, 0.5f);
            m_TownCrackVertexCount[m][stage] = (UINT)cracks.size();
            m_TownCrackVB[m][stage] = cracks.empty() ? nullptr : CreateVB(cracks.data(), m_TownCrackVertexCount[m][stage]);
        }
    }
}

// Cracks on the town rocks being broken: from the first hit, more at 40% and 70% of their HP,
// like the ore blocks (and off with the same F1 switch)
void TileMap::DrawTownRockCracks(MATERIAL& material)
{
    if (!Juice::GetSettings().cracks || m_BlockDamage.empty())
        return;
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    UINT stride = sizeof(VERTEX_3D);
    UINT offset = 0;
    bool set = false;
    for (int r = 0; r < m_Decor.RockCount(); r++)
    {
        int tile = 0, model = 0;
        XMFLOAT4X4 world;
        if (!m_Decor.RockInfo(r, tile, model, &world._11) || model < 0 || model >= kTownRockModels)
            continue;
        const float hurt = std::min(1.0f, m_BlockDamage[tile] / kTownRockHp);
        if (hurt <= 0.0f)
            continue;
        const int stage = (hurt >= 0.7f) ? 2 : (hurt >= 0.4f) ? 1 : 0;
        if (!m_TownCrackVB[model][stage])
            continue;
        if (!set)
        {
            material.TextureEnable = FALSE;
            material.Diffuse = XMFLOAT4(0.05f, 0.045f, 0.045f, 1.0f);
            material.Emission = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);
            Renderer::SetMaterial(material);
            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            set = true;
        }
        const float* fit = m_TownRockFit[model];
        Renderer::SetWorldMatrix(XMMatrixScaling(fit[3], fit[3], fit[3]) *
            XMMatrixTranslation(fit[0], fit[1], fit[2]) * XMLoadFloat4x4(&world));
        ctx->IASetVertexBuffers(0, 1, &m_TownCrackVB[model][stage], &stride, &offset);
        ctx->Draw(m_TownCrackVertexCount[model][stage], 0);
    }
}

void TileMap::DrawOreBlock(int i, float size, float wobble, MATERIAL& material)
{
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    UINT stride = sizeof(VERTEX_3D);
    UINT offset = 0;
    const int grade = m_OreGrade[i];
    const OreDef& ore = kOre[grade];
    const TownDecor::Settings& ds = TownDecor::GetSettings();
    const int shape = i % kOreRockShapes;
    const XMMATRIX rock = OreBlockWorld(i, size, wobble);

    // the rock
    material.TextureEnable = FALSE;
    const float mix = 0.14f;                    // how much of the ore's colour shows in the stone
    material.Diffuse = XMFLOAT4(0.42f + (ore.r - 0.42f) * mix, 0.40f + (ore.g - 0.40f) * mix,
                                0.39f + (ore.b - 0.39f) * mix, 1.0f);
    material.Emission = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);
    Renderer::SetMaterial(material);
    Renderer::SetWorldMatrix(rock);
    ctx->IASetVertexBuffers(0, 1, &m_OreRockVB[shape], &stride, &offset);
    ctx->Draw(m_OreRockVertexCount, 0);

    // the cracks: from the first hit, then two more stages as the damage passes 40% and 70%. A
    // locked block (pickaxe too weak) takes no damage, so it never cracks: you can see it will not
    // break. Dark, with a faint glow of the ore's colour from inside.
    const float hurt = std::min(1.0f, m_BlockDamage[i] / m_BlockHp[i]);
    if (hurt > 0.0f && Juice::GetSettings().cracks)
    {
        const int stage = (hurt >= 0.7f) ? 2 : (hurt >= 0.4f) ? 1 : 0;
        if (m_CrackVB[shape][stage])
        {
            material.Diffuse = XMFLOAT4(0.05f, 0.045f, 0.045f, 1.0f);
            material.Emission = XMFLOAT4(ore.r * 0.12f, ore.g * 0.12f, ore.b * 0.12f, 0.0f);
            Renderer::SetMaterial(material);
            ctx->IASetVertexBuffers(0, 1, &m_CrackVB[shape][stage], &stride, &offset);
            ctx->Draw(m_CrackVertexCount[shape][stage], 0);
        }
    }

    // the ore pieces: bright, a little glow so they read in the dark (gold and crystal more)
    const bool crystal = grade == 3;
    const float glow[kOreCount] = { 0.10f, 0.12f, 0.22f, 0.45f };
    material.Diffuse = XMFLOAT4(ore.r, ore.g, ore.b, 1.0f);
    material.Emission = XMFLOAT4(ore.r * glow[grade], ore.g * glow[grade], ore.b * glow[grade], 0.0f);
    Renderer::SetMaterial(material);
    ctx->IASetVertexBuffers(0, 1, crystal ? &m_CrystalVB : &m_NuggetVB, &stride, &offset);
    const UINT count = crystal ? m_CrystalVertexCount : m_NuggetVertexCount;

    const std::vector<XMFLOAT3>& spots = m_OreRockSpots[shape];
    if (spots.empty())
        return;
    const float damage = std::min(1.0f, m_BlockDamage[i] / m_BlockHp[i]);
    const int pieces = std::max(1, (int)((crystal ? 5 : 7) * ds.oreAmount + 0.5f));
    const int shown = std::max(1, (int)ceilf(pieces * (1.0f - damage * 0.7f)));
    const float k = ds.orePieceSize;
    for (int n = 0; n < shown; n++)
    {
        const uint32_t h = (uint32_t)i * 977u + (uint32_t)n * 131u;
        const XMFLOAT3 at = spots[(size_t)(Hash01(h) * spots.size()) % spots.size()];
        const XMVECTOR pos = XMLoadFloat3(&at);
        XMMATRIX local;
        if (crystal)
        {
            // pointing outward and up from the rock, a little sunk into it
            XMVECTOR dir = XMVector3Normalize(pos + XMVectorSet(0.0f, 0.45f, 0.0f, 0.0f));
            const XMVECTOR up = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
            const XMVECTOR axis = XMVector3Cross(up, dir);
            const float angle = acosf(std::min(1.0f, std::max(-1.0f, XMVectorGetX(XMVector3Dot(up, dir)))));
            const XMMATRIX turn = XMVectorGetX(XMVector3LengthSq(axis)) > 1e-6f
                ? XMMatrixRotationAxis(axis, angle) : XMMatrixIdentity();
            const float len = (0.28f + Hash01(h + 1u) * 0.30f) * k, r = (0.06f + Hash01(h + 2u) * 0.04f) * k;
            local = XMMatrixScaling(r, len, r) * XMMatrixRotationY(Hash01(h + 3u) * XM_2PI) * turn *
                    XMMatrixTranslation(at.x * 0.88f, at.y * 0.88f, at.z * 0.88f);
        }
        else
        {
            // a nugget half sunk into the stone
            const float r = (0.07f + Hash01(h + 1u) * 0.06f) * k;
            local = XMMatrixScaling(r, r, r) * XMMatrixRotationY(Hash01(h + 3u) * XM_2PI) *
                    XMMatrixTranslation(at.x * 0.96f, at.y * 0.96f, at.z * 0.96f);
        }
        Renderer::SetWorldMatrix(local * rock);
        ctx->Draw(count, 0);
    }
}
