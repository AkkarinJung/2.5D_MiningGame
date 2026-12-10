// TitleStage.cpp - the title screen's 3D scene, a dungeon hall (see TitleStage.h for the timeline)
//
// Techniques, and where they are in this file:
//   Parametric curves ........ camera on a closed Catmull-Rom spline (SetCamera), the hero's walk on
//                              a cubic Bezier timed by arc length (UpdateHero), dust in the moonbeam
//                              and the crystal's wisps on Lissajous curves (DrawParticles)
//   Momentum conservation .... diamonds and rock chunks colliding (TitleSim BallWorld::Collide), UpdateBalls
//   Springs / cloth .......... two banners (Cloth), the lantern chain (ElasticBand), the spider's silk (SpringMotion), UpdateCloth;
//                              the diamond cluster springs up out of the broken ore on a damped spring (UpdateOre)
//   Water surface ............ wave-equation height field (WaterSurface), UpdateWater / UploadWater
//   Morphing ................. each cloud outside the window blends between four morph targets (UploadClouds)
//   Environment mapping ...... the hall baked into a panorama (CreateTextures), read by envMapPS
//                              (reflect + Fresnel as in class; the crystal also refracts)
//   Shadow mapping ........... moon- or sunlight through the window (the 2D shadow map) and the brazier's
//                              point light (6-face cube shadow map): DrawShadow feeds both; the parts that never move are
//                              drawn into both maps once and copied in each frame (static shadow cache)
//   Particles ................ flames, smoke, embers, sparkles, splashes, the sword trail
//   Alpha blending ........... water, smoke, drops (alpha); the moonbeam, glows, flames (additive)
//   Skinned animation ........ a random hero each loop (the four player models) crossfading between
//                              its idle, walk and attack clips
//   GPU instancing ........... every copy of a hall kit model in one draw call per material, and the
//                              flying diamonds and chunks in one per shape (instancedVS: DrawKitInstanced,
//                              DrawBallsInstanced); the clouds' fixed triangles in an index buffer

#include "main.h"
#include "renderer.h"
#include "manager.h"
#include "TitleStage.h"
#include "OptionsMenu.h"
#include "modelRenderer.h"
#include "animationModel.h"
#include "ModelCache.h"
#include "CharacterData.h"
#include "Sfx.h"
#include "input.h"
#include <cmath>
#include <cstring>
#include <cstdio>
#include <algorithm>

namespace
{
    const float kDt = 1.0f / 60.0f;

    // ---- layout (world units are the game's tiles: the hero is 1 tall; y is up, the camera
    // looks into the hall from the open front at -z)
    const float kKit = 0.5f;                            // dungeon kit: 4 kit units = 2 world units
    const float kFloorY = 0.025f;                       // top of the floor tiles
    const float kHallX = 5.0f;                          // side walls at x = -5 and 5
    const float kHallBack = 4.0f;                       // back wall at z = 4
    const float kHallFront = -4.0f;                     // the floor ends here (open to the camera)
    const float kWallHalf = 0.25f;                      // half a wall's thickness
    const int   kWallRows = 3;                          // 6 tall, under a wooden ceiling (and a lid in the shadow pass keeps the window light to the window)
    const F3    kOre(0.0f, 0.0f, 2.0f);                 // the diamond ore rock the hero breaks
    const F3    kHeroEnd(0.0f, 0.0f, 0.9f);             // where the hero stops, in front of the ore
    const F3    kPool(2.0f, 0.0f, 1.0f);                // the magic spring (sunk into one floor tile)
    const float kPoolR = 0.72f;
    const float kPoolDepth = 0.35f;
    const float kWaterY = -0.05f;
    const F3    kBrazier(-2.1f, 0.0f, 1.4f);
    const float kFlameY = 1.0f;                         // the brazier's fire (the shadow-casting lamp)
    const F3    kCrystal(2.0f, 1.35f, 1.0f);            // floats over the spring
    const F3    kAnchor(-4.2f, 2.6f, -2.4f);            // the lantern bracket's tip
    // the spider: its silk hangs from the ceiling beside the ore. It waits up high, lets out
    // silk as the hero turns to the camera, bounces on the stretchy thread, and climbs back up
    const F3    kSpiderTop(-1.0f, 6.0f, 1.5f);          // where the silk is fixed
    const float kSpiderUp = 0.35f, kSpiderDown = 4.0f;  // thread length up high / let out
    const float kSpiderDrop = 9.4f, kSpiderClimb = 16.8f;   // when it drops, when it climbs back
    const float kSpiderLetOut = 2.5f, kSpiderReelIn = 1.0f; // silk speed (m/s)
    const F3    kSunDir(0.0f, -0.95f, -1.0f);           // moon / sun: about 45 degrees down through the window, straight
                                                        // down the middle of the hall, so the hero stands in the light
    const float kWindowScaleX = 0.5f;                   // the window piece: the kit's width (2 wide) ...
    const float kWindowScaleY = 0.75f;                  // ... stretched 1.5x taller (3 tall: y 2 to 5)
    const float kWindowBase = 2.0f;                     // its bottom edge
    const float kWindowX = 0.5f, kWindowY0 = 2.7875f, kWindowY1 = 4.0625f;  // its opening (bounding box)
    const float kCeilingY = 6.0f;                       // the top of the walls
    const float kTitleSaturation = 1.38f, kTitleContrast = 1.1f; // the title's colour grade (the game uses 1.05, 1.03)
    const float kBeamFadeIn = 0.22f;                    // the light shaft is clear at the window, full this far down it
    // the sky outside: a big panel behind the back wall, only seen through the window
    const float kSkyZ = 5.5f, kSkyHalfW = 4.0f, kSkyBottom = 0.5f, kSkyTop = 8.5f;
    const float kSunU = 0.52f, kSunV = 0.52f;               // where the sun (day) and the moon (night) sit on the sky panel
    // clouds: puffy 3D clouds floating past outside the window (white by day, dark at night, in front
    // of the moon). They are lit, seen through the window, and drawn into the light's shadow map, so
    // their shadows sweep across the lit patch on the floor.
    struct CloudPath { float x0, y, z, scale, speed; };
    // (slow, so each cloud is in the window long enough to be seen changing shape a few times)
    const CloudPath kClouds[] = { { 0.6f, 4.45f, 4.95f, 0.75f, 0.2f }, { 3.6f, 4.75f, 5.15f, 0.6f, 0.2f },
                                  { 6.6f, 4.3f, 4.85f, 0.85f, 0.2f }, { 9.6f, 4.9f, 5.2f, 0.55f, 0.2f } };
    static_assert(sizeof(kClouds) / sizeof(kClouds[0]) == 4, "TitleStage::m_CloudMesh holds one shape per cloud");
    const float kCloudWrap = 12.0f;                         // a cloud leaving at x -6 comes back at x +6
    // The opening's outline (wall_archedwindow_open, kit units x, y from the piece's base): straight
    // sides, then the arch. Half of it, from the bottom corner up to the middle of the top.
    const float kArch[][2] = { { 1.0f, 1.05f }, { 1.0f, 2.09f }, { 0.95f, 2.343f }, { 0.807f, 2.557f }, { 0.593f, 2.70f }, { 0.34f, 2.75f } };
    const float kBannerX[2] = { -3.0f, 3.0f };
    const float kBannerTop = 3.72f, kBannerZ = 3.62f;

    // The hero's walk: out of the corridor, through the doorway, round to the ore
    const F3    kPath[4] = { F3(-6.4f, 0.0f, -1.0f), F3(-3.2f, 0.0f, -1.1f), F3(0.0f, 0.0f, -1.0f), kHeroEnd };

    // ---- timeline (seconds into the loop)
    const float kWalkStart = 0.3f;
    const float kWalkTime = 6.3f;
    const float kSlashStart = 7.0f;
    const float kTurnStart = 10.0f, kTurnTime = 0.9f;
    const float kFlourishStart = 12.8f;
    const float kCloudMorphPeriod = 3.0f;               // hold (1.2 s) + blend (1.8 s), per cloud shape

    // The hero's clips: from each character's clip table (CharacterData.h), so the four heroes
    // (Warrior, Miner, Mage, Rogue in PlayerClass order) all play the same beats
    enum HeroClip { kIdle, kWalk, kSlash, kFlourish, kHeroClipCount };
    const char* const kClipName[kHeroClipCount] = { "Idle", "Walk", "Slash", "Flourish" };
    const int kClipSource[kHeroClipCount] = { ClipIdle, ClipRun, ClipAttack1, ClipAttack3 };
    const WeaponMesh kHeroWeapon[4] = { WeaponMesh::Sword, WeaponMesh::Pickaxe, WeaponMesh::Staff, WeaponMesh::Dagger };
    const float kWindUp = 0.3f;                         // seconds of the clip played before its table start
    const float kFollowThrough = 0.4f;                  // and after its table end

    // What flies out of the broken ore: diamonds and chunks of the rock (mass = density x r^3)
    const int kGemKinds = 2;
    const struct GemKind { float r, g, b, density; } kGem[kGemKinds] =
    {
        { 0.86f, 0.96f, 1.00f, 0.9f },     // diamond
        { 0.36f, 0.34f, 0.35f, 2.7f },     // a chunk of the broken rock (drawn as a rough stone): heavier
    };
    const int kDiamondKind = 0;
    const int kChunkKind = 1;
    const int kChunkShapes = 3;                         // rock chunk meshes (m_Chunk)
    const F3 kCrystalColor(0.30f, 0.90f, 1.00f);       // the crystal's glow (and its light, the wisps and the water's tint)

    const int kCrystalRings = 14, kCrystalSegs = 20;    // the crystal's grid (rings x segments)
    const int kCloudRings = 18, kCloudSegs = 32;        // each cloud's grid of directions (the morph targets' shared topology)
    const int kWaterN = 36;                             // water grid points per side
    const float kSwellHeight = 0.004f;                  // the sine-wave swell on the spring (each wave)
    const float kRippleShade = 3.0f;                    // height exaggeration for the water's normals
    const int kBannerW = 12, kBannerH = 7;              // cloth nodes: 12 down the banner, 7 across
    const float kBannerSpacing = 0.16f;
    const float kWindForce = 0.07f;                     // banner: wind speed -> force on one cloth particle (N)
    const int kChainNodes = 7;                          // anchor + 5 links + lantern
    const int kMaxParticles = 900;
    const int kMaxBallInstances = 128;
    // which parts a draw call takes (the static shadow cache bakes the static ones once)
    const int kStaticParts = 1, kDynamicParts = 2, kAllParts = 3;                  // flying diamonds and chunks drawn instanced (more: one by one)
    const int kMotes = 40;                              // dust in the moonbeam
    const int kWisps = 14;                              // magic wisps round the crystal

    // ---- the dungeon kit models used (asset\model\Dungeon\obj\<name>.obj)
    enum Kit
    {
        kFloor, kFloorRocks, kWall, kWallCracked, kWallWindow, kWallDoor, kPillar, kTorch,
        kBarrel, kBarrelStack, kCrates, kKeg,
        kSwordShield, kCandles, kRubble, kTrunk, kBannerKit, kCeiling, kKitCount
    };
    const char* const kKitNames[kKitCount] =
    {
        "floor_tile_large", "floor_tile_large_rocks", "wall", "wall_cracked", "wall_archedwindow_open", "wall_doorway",
        "pillar_decorated", "torch_mounted", "barrel_large", "barrel_small_stack",
        "crates_stacked", "keg", "sword_shield_gold", "candle_triple",
        "rubble_half", "trunk_large_A", "banner_thin_red", "floor_wood_large_dark",
    };
    const char* const kKitDir = "asset\\model\\Dungeon\\obj\\";

    // ---- small helpers
    unsigned Hash(int x, int z, int seed = 0)
    {
        unsigned h = (unsigned)x * 374761393u + (unsigned)z * 668265263u + (unsigned)seed * 2246822519u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return h ^ (h >> 16);
    }
    float Hash01(int x, int z, int seed = 0) { return (Hash(x, z, seed) & 0xffff) / 65535.0f; }

    unsigned g_RandState = 2463534242u;
    float Rand(float a, float b)
    {
        g_RandState ^= g_RandState << 13;
        g_RandState ^= g_RandState >> 17;
        g_RandState ^= g_RandState << 5;
        return a + (b - a) * ((g_RandState & 0xffffff) / 16777215.0f);
    }

    XMFLOAT3 X3(const F3& v) { return XMFLOAT3(v.x, v.y, v.z); }
    F3 F(const XMVECTOR& v) { return F3(XMVectorGetX(v), XMVectorGetY(v), XMVectorGetZ(v)); }
    XMVECTOR V(const F3& v, float w = 1.0f) { return XMVectorSet(v.x, v.y, v.z, w); }

    // The floor: flat tile tops, with a round bowl sunk in for the spring. The spring's mesh and the
    // diamonds' physics both use this one function.
    float GroundHeight(float x, float z)
    {
        const float dx = x - kPool.x, dz = z - kPool.z;
        const float d = sqrtf(dx * dx + dz * dz);
        const float bowl = 1.0f - Curves::SmoothStep((d - (kPoolR - 0.35f)) / 0.35f);   // 1 inside, 0 at the rim
        return kFloorY - (kPoolDepth + kFloorY) * bowl;
    }

    bool OverPool(float x, float z)
    {
        const float dx = x - kPool.x, dz = z - kPool.z;
        return dx * dx + dz * dz < (kPoolR - 0.05f) * (kPoolR - 0.05f);
    }

    // Distance along a trapezoid speed profile: speeds up for ramp seconds, cruises, slows down for
    // ramp seconds, covering length in total seconds
    float Trapezoid(float t, float total, float ramp, float length)
    {
        const float vmax = length / (total - ramp);
        if (t <= 0.0f) return 0.0f;
        if (t >= total) return length;
        if (t < ramp) return 0.5f * vmax / ramp * t * t;
        if (t > total - ramp) return length - 0.5f * vmax / ramp * (total - t) * (total - t);
        return vmax * (t - 0.5f * ramp);
    }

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

    // ---- mesh building: triangle lists with flat normals (the low-poly, toon look)
    struct Builder
    {
        std::vector<VERTEX_3D> v;

        // One triangle. Its winding is fixed so the normal points along want (D3D's front faces
        // are clockwise; for clockwise a, b, c the outward normal is cross(b - a, c - a)).
        void Tri(F3 a, F3 b, F3 c, const XMFLOAT4& col, const F3& want, float u = 0.0f, float vv = 0.0f)
        {
            F3 n = Cross(b - a, c - a);
            if (Dot(n, want) < 0.0f)
            {
                std::swap(b, c);
                n = -n;
            }
            n = Normalize(n, want);
            const F3 p[3] = { a, b, c };
            for (int k = 0; k < 3; k++)
            {
                VERTEX_3D vert;
                vert.Position = X3(p[k]);
                vert.Normal = X3(n);
                vert.Diffuse = col;
                vert.TexCoord = XMFLOAT2(u, vv);
                v.push_back(vert);
            }
        }
        void Quad(const F3& a, const F3& b, const F3& c, const F3& d, const XMFLOAT4& col, const F3& want)
        {
            Tri(a, b, c, col, want);
            Tri(a, c, d, col, want);
        }
        // Triangle facing away from a centre point (closed shapes)
        void TriOut(const F3& a, const F3& b, const F3& c, const XMFLOAT4& col, const F3& centre)
        {
            Tri(a, b, c, col, (a + b + c) * (1.0f / 3.0f) - centre);
        }
    };

    XMFLOAT4 Col(float r, float g, float b, float a = 1.0f) { return XMFLOAT4(r, g, b, a); }
    XMFLOAT4 Vary(const XMFLOAT4& c, float amount, unsigned seed)
    {
        const float k = 1.0f + amount * (((seed & 0xff) / 255.0f) * 2.0f - 1.0f);
        return XMFLOAT4(std::min(1.0f, c.x * k), std::min(1.0f, c.y * k), std::min(1.0f, c.z * k), c.w);
    }
    F3 Xform(const XMMATRIX& m, const F3& p) { return F(XMVector3TransformCoord(V(p), m)); }

    // A box: the unit cube (-0.5..0.5) through world
    void AddBox(Builder& b, const XMMATRIX& world, const XMFLOAT4& col, float vary = 0.06f, unsigned seed = 1)
    {
        F3 c[8];
        for (int k = 0; k < 8; k++)
            c[k] = Xform(world, F3(k & 1 ? 0.5f : -0.5f, k & 2 ? 0.5f : -0.5f, k & 4 ? 0.5f : -0.5f));
        const F3 centre = Xform(world, F3());
        const int f[6][4] = { { 0, 1, 3, 2 }, { 4, 5, 7, 6 }, { 0, 1, 5, 4 }, { 2, 3, 7, 6 }, { 0, 2, 6, 4 }, { 1, 3, 7, 5 } };
        for (int i = 0; i < 6; i++)
        {
            const XMFLOAT4 fc = Vary(col, vary, Hash(i, (int)seed));
            b.TriOut(c[f[i][0]], c[f[i][1]], c[f[i][2]], fc, centre);
            b.TriOut(c[f[i][0]], c[f[i][2]], c[f[i][3]], fc, centre);
        }
    }

    // A cylinder: radius 0.5, y from 0 to 1, through world
    void AddCylinder(Builder& b, const XMMATRIX& world, const XMFLOAT4& col, int sides, float vary = 0.05f)
    {
        const F3 centre = Xform(world, F3(0.0f, 0.5f, 0.0f));
        const F3 top = Xform(world, F3(0.0f, 1.0f, 0.0f)), bottom = Xform(world, F3(0.0f, 0.0f, 0.0f));
        for (int i = 0; i < sides; i++)
        {
            const float a0 = XM_2PI * i / sides, a1 = XM_2PI * (i + 1) / sides;
            const F3 p0 = Xform(world, F3(0.5f * cosf(a0), 0.0f, 0.5f * sinf(a0)));
            const F3 p1 = Xform(world, F3(0.5f * cosf(a1), 0.0f, 0.5f * sinf(a1)));
            const F3 q0 = Xform(world, F3(0.5f * cosf(a0), 1.0f, 0.5f * sinf(a0)));
            const F3 q1 = Xform(world, F3(0.5f * cosf(a1), 1.0f, 0.5f * sinf(a1)));
            const XMFLOAT4 fc = Vary(col, vary, Hash(i, sides));
            b.TriOut(p0, p1, q1, fc, centre);
            b.TriOut(p0, q1, q0, fc, centre);
            b.TriOut(q0, q1, top, col, centre);
            b.TriOut(p0, p1, bottom, col, centre);
        }
    }

    // An icosphere (one subdivision, 80 faces). jitter > 0 pushes each corner in or out at
    // random: a rock. jitter 0: a faceted ball (gems).
    void AddBall(Builder& b, const XMMATRIX& world, const XMFLOAT4& col, float jitter, unsigned seed, float vary = 0.08f)
    {
        const float t = (1.0f + sqrtf(5.0f)) * 0.5f;
        std::vector<F3> p = { F3(-1, t, 0), F3(1, t, 0), F3(-1, -t, 0), F3(1, -t, 0), F3(0, -1, t), F3(0, 1, t),
                              F3(0, -1, -t), F3(0, 1, -t), F3(t, 0, -1), F3(t, 0, 1), F3(-t, 0, -1), F3(-t, 0, 1) };
        const int faces[20][3] = { { 0, 11, 5 }, { 0, 5, 1 }, { 0, 1, 7 }, { 0, 7, 10 }, { 0, 10, 11 }, { 1, 5, 9 }, { 5, 11, 4 },
                                   { 11, 10, 2 }, { 10, 7, 6 }, { 7, 1, 8 }, { 3, 9, 4 }, { 3, 4, 2 }, { 3, 2, 6 }, { 3, 6, 8 },
                                   { 3, 8, 9 }, { 4, 9, 5 }, { 2, 4, 11 }, { 6, 2, 10 }, { 8, 6, 7 }, { 9, 8, 1 } };
        for (F3& q : p)
            q = Normalize(q);
        // subdivide once: each face into 4, midpoints pushed out to the sphere
        std::vector<int> tris;
        auto mid = [&p](int i, int k) { p.push_back(Normalize((p[i] + p[k]) * 0.5f)); return (int)p.size() - 1; };
        for (const auto& f : faces)
        {
            const int a = mid(f[0], f[1]), bb = mid(f[1], f[2]), c = mid(f[2], f[0]);
            const int list[12] = { f[0], a, c, f[1], bb, a, f[2], c, bb, a, bb, c };
            tris.insert(tris.end(), list, list + 12);
        }
        // jitter by position (shared midpoints get the same push, so the rock has no cracks)
        std::vector<F3> q(p.size());
        for (size_t i = 0; i < p.size(); i++)
        {
            const int hx = (int)floorf(p[i].x * 1000.0f), hy = (int)floorf(p[i].y * 1000.0f) + (int)floorf(p[i].z * 1000.0f) * 7;
            const float push = 1.0f + jitter * (Hash01(hx, hy, (int)seed) * 2.0f - 1.0f);
            q[i] = Xform(world, p[i] * push);
        }
        const F3 centre = Xform(world, F3());
        for (size_t i = 0; i + 2 < tris.size(); i += 3)
            b.TriOut(q[tris[i]], q[tris[i + 1]], q[tris[i + 2]], Vary(col, vary, Hash((int)i, (int)seed)), centre);
    }

    // A crystal: a hexagonal prism with a pointed top, base at y 0, tip at y 1, radius 0.5
    void AddCrystal(Builder& b, const XMMATRIX& world, const XMFLOAT4& col)
    {
        const F3 centre = Xform(world, F3(0.0f, 0.45f, 0.0f));
        const F3 tip = Xform(world, F3(0.0f, 1.0f, 0.0f)), base = Xform(world, F3(0.0f, 0.0f, 0.0f));
        for (int i = 0; i < 6; i++)
        {
            const float a0 = XM_2PI * i / 6, a1 = XM_2PI * (i + 1) / 6;
            const F3 p0 = Xform(world, F3(0.5f * cosf(a0), 0.0f, 0.5f * sinf(a0)));
            const F3 p1 = Xform(world, F3(0.5f * cosf(a1), 0.0f, 0.5f * sinf(a1)));
            const F3 q0 = Xform(world, F3(0.5f * cosf(a0), 0.68f, 0.5f * sinf(a0)));
            const F3 q1 = Xform(world, F3(0.5f * cosf(a1), 0.68f, 0.5f * sinf(a1)));
            const XMFLOAT4 side = Vary(col, 0.12f, Hash(i, 3));
            b.TriOut(p0, p1, q1, side, centre);
            b.TriOut(p0, q1, q0, side, centre);
            b.TriOut(q0, q1, tip, Vary(col, 0.18f, Hash(i, 9)), centre);
            b.TriOut(p0, p1, base, col, centre);
        }
    }

    // Matrix that stretches the unit cube from a to b (thickness w x h)
    XMMATRIX Beam(const F3& a, const F3& b, float w, float h)
    {
        const F3 d = b - a;
        const float horizontal = sqrtf(d.x * d.x + d.z * d.z);
        const float yaw = atan2f(d.x, d.z), pitch = -atan2f(d.y, horizontal);
        const F3 m = (a + b) * 0.5f;
        return XMMatrixScaling(w, h, Length(d)) * XMMatrixRotationRollPitchYaw(pitch, yaw, 0.0f) * XMMatrixTranslation(m.x, m.y, m.z);
    }

    // Matrix whose local y axis runs along dir (chain links, the lantern), scaled sx, sy, sz
    XMMATRIX AlongY(const F3& origin, const F3& dir, float sx, float sy, float sz, float twist)
    {
        const F3 up = Normalize(dir);
        F3 helper = fabsf(up.z) < 0.9f ? F3(0, 0, 1) : F3(1, 0, 0);
        const F3 right0 = Normalize(Cross(up, helper));
        const F3 fwd0 = Cross(right0, up);
        // twist about the axis (alternate chain links turn 90 degrees)
        const F3 right = right0 * cosf(twist) + fwd0 * sinf(twist);
        const F3 fwd = Cross(right, up);
        return XMMatrixSet(right.x * sx, right.y * sx, right.z * sx, 0.0f,
                           up.x * sy, up.y * sy, up.z * sy, 0.0f,
                           fwd.x * sz, fwd.y * sz, fwd.z * sz, 0.0f,
                           origin.x, origin.y, origin.z, 1.0f);
    }

    ID3D11Buffer* MakeVB(const std::vector<VERTEX_3D>& verts, UINT capacity, bool dynamic)
    {
        D3D11_BUFFER_DESC bd{};
        bd.Usage = dynamic ? D3D11_USAGE_DYNAMIC : D3D11_USAGE_DEFAULT;
        bd.ByteWidth = sizeof(VERTEX_3D) * std::max<UINT>(capacity, 1);
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        bd.CPUAccessFlags = dynamic ? D3D11_CPU_ACCESS_WRITE : 0;
        D3D11_SUBRESOURCE_DATA sd{};
        sd.pSysMem = verts.empty() ? nullptr : verts.data();
        ID3D11Buffer* buffer = nullptr;
        Renderer::GetDevice()->CreateBuffer(&bd, verts.empty() ? nullptr : &sd, &buffer);
        return buffer;
    }

    ID3D11Buffer* MakeIB(const std::vector<UINT>& indices)
    {
        D3D11_BUFFER_DESC bd{};
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.ByteWidth = sizeof(UINT) * (UINT)indices.size();
        bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
        D3D11_SUBRESOURCE_DATA sd{};
        sd.pSysMem = indices.data();
        ID3D11Buffer* buffer = nullptr;
        Renderer::GetDevice()->CreateBuffer(&bd, &sd, &buffer);
        return buffer;
    }

    // F1 Profiler sub-row: times a part of TitleStage while in scope (column 1 shadow, 2 draw)
    struct ProfPart
    {
        const char* name;
        int column;
        double start;
        ProfPart(const char* n, int c) : name(n), column(c), start(Manager::ProfilerOn() ? Manager::ProfilerNow() : -1.0) {}
        ~ProfPart()
        {
            if (start >= 0.0)
                Manager::ProfilerAdd(name, column, Manager::ProfilerNow() - start);
        }
    };

    // Write vertices into a dynamic buffer (whole buffer discarded and refilled)
    void Upload(ID3D11Buffer* vb, const std::vector<VERTEX_3D>& verts)
    {
        if (!vb || verts.empty())
            return;
        D3D11_MAPPED_SUBRESOURCE ms;
        if (SUCCEEDED(Renderer::GetDeviceContext()->Map(vb, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms)))
        {
            memcpy(ms.pData, verts.data(), sizeof(VERTEX_3D) * verts.size());
            Renderer::GetDeviceContext()->Unmap(vb, 0);
        }
    }

    ID3D11ShaderResourceView* MakeTexture(int w, int h, const std::vector<unsigned>& rgba)
    {
        D3D11_TEXTURE2D_DESC td{};
        td.Width = w;
        td.Height = h;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA sd{};
        sd.pSysMem = rgba.data();
        sd.SysMemPitch = w * 4;
        ID3D11Texture2D* tex = nullptr;
        ID3D11ShaderResourceView* srv = nullptr;
        if (SUCCEEDED(Renderer::GetDevice()->CreateTexture2D(&td, &sd, &tex)))
        {
            Renderer::GetDevice()->CreateShaderResourceView(tex, nullptr, &srv);
            tex->Release();
        }
        return srv;
    }

    unsigned Pack(float r, float g, float b, float a = 1.0f)
    {
        auto c = [](float x) { return (unsigned)(std::max(0.0f, std::min(1.0f, x)) * 255.0f + 0.5f); };
        return c(r) | (c(g) << 8) | (c(b) << 16) | (c(a) << 24);     // R8G8B8A8_UNORM, little endian
    }

    MATERIAL Material(const XMFLOAT4& diffuse, const F3& emission = F3(), const XMFLOAT4& specular = XMFLOAT4(0, 0, 0, 0), bool textured = false)
    {
        MATERIAL m{};
        m.Diffuse = diffuse;
        m.Ambient = diffuse;
        m.Specular = specular;
        m.Emission = XMFLOAT4(emission.x, emission.y, emission.z, 0.0f);   // w = 0: not a sprite
        m.Shininess = 0.0f;
        m.TextureEnable = textured ? TRUE : FALSE;
        return m;
    }


    // The hall as seen from its middle along dir, for the environment panorama: stone block walls
    // all round, warm torch glows along them, the moonlit window high in the back wall, a dark
    // floor with a little gold, and darkness above
    F3 HallColor(const F3& dirIn, bool day)
    {
        const F3 d = Normalize(dirIn);
        const float az = atan2f(d.z, d.x);
        const float horizontal = sqrtf(d.x * d.x + d.z * d.z);
        const float height = d.y / std::max(horizontal, 0.05f);         // tan(elevation): flat rows on the walls
        F3 c;
        if (d.y > -0.35f)
        {
            // stone blocks: rows of height, every other row shifted half a block
            const float row = height * 5.0f;
            const int ri = (int)floorf(row);
            const float col = az / XM_2PI * 28.0f + (ri & 1) * 0.5f;
            const float fr = row - floorf(row), fc = col - floorf(col);
            const bool mortar = fr < 0.08f || fc < 0.05f;
            const float tone = 0.8f + 0.4f * Hash01(ri, (int)floorf(col), 11);
            c = mortar ? F3(0.05f, 0.045f, 0.045f) : F3(0.20f, 0.17f, 0.16f) * tone;
            c *= std::max(0.15f, 1.0f - std::max(0.0f, d.y) * 1.4f);     // darker toward the top
        }
        else
        {
            const float tile = Hash01((int)floorf(d.x / -d.y * 3.0f), (int)floorf(d.z / -d.y * 3.0f), 7);
            c = F3(0.11f, 0.095f, 0.09f) * (0.8f + 0.3f * tile);
            if (tile > 0.93f)
                c = F3(0.9f, 0.65f, 0.2f);                               // glints of gold
        }
        // torches round the walls, and the window's moonlight
        for (int k = 0; k < 6; k++)
        {
            const float a = XM_2PI * k / 6.0f + 0.3f;
            const F3 t = Normalize(F3(cosf(a), 0.1f, sinf(a)));
            const float s = std::max(0.0f, Dot(d, t));
            c += F3(1.0f, 0.55f, 0.22f) * (powf(s, 80.0f) * 2.5f + powf(s, 10.0f) * 0.25f);
        }
        const float m = std::max(0.0f, Dot(d, Normalize(-kSunDir)));
        if (day)        // sunlight: a warm, brighter window and more light bouncing round the hall
            return c * 1.6f + F3(1.0f, 0.86f, 0.6f) * (powf(m, 60.0f) * 3.0f + powf(m, 6.0f) * 0.35f);
        c += F3(0.65f, 0.78f, 1.0f) * (powf(m, 90.0f) * 2.0f + powf(m, 8.0f) * 0.2f);
        return c;
    }

    // Environment-mapped look (Specular = reflectivity facing, extra at grazing, opacity from reflection)
    const XMFLOAT4 kDiamondShine(0.38f, 2.5f, 0.0f, 0.0f);  // env map: f0, Fresnel power, opacity, mip level (diamonds: strong, sharp)
    const XMFLOAT4 kStoneShine(0.03f, 5.0f, 0.0f, 3.0f);    // rock chunks: barely any

    // Small diamond ore rocks lying round the big one (x, z, size)
    const struct { float x, z, size; } kSmallOre[3] = { { -0.95f, 2.45f, 0.2f }, { 0.95f, 2.5f, 0.24f }, { -1.15f, 1.75f, 0.16f } };
    const XMFLOAT4 kWaterShine(0.1f, 4.0f, 0.55f, 3.0f);     // the class WavePS: f0 0.1, alpha follows f

    XMMATRIX Load(const XMFLOAT4X4& m) { return XMLoadFloat4x4(&m); }
}

// ============================================================================================
// Loading, Init / Uninit
// ============================================================================================

// On the loading screen's worker thread: the slow file work, so Init only picks it up
void TitleStage::LoadAssets()
{
    for (int h = 0; h < kHeroCount; h++)       // all four heroes (each loop plays one)
    {
        const CharacterDef& ch = CharacterTable()[h];
        ModelCache::Preload(ch.model, ModelCache::kModelFlags);
        for (int k = 0; k < kHeroClipCount; k++)
            ModelCache::Preload(ch.clips[kClipSource[k]].file, ModelCache::kAnimationFlags);
        ModelCache::PreloadTextures(ch.model);
    }
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);      // the OBJ textures load through WIC
    char path[256];
    for (int k = 0; k < kKitCount; k++)
    {
        snprintf(path, sizeof(path), "%s%s.obj", kKitDir, kKitNames[k]);
        ModelRenderer::Preload(path, false);            // as LoadKit loads them
    }
    for (int h = 0; h < kHeroCount; h++)
        if (const char* file = WeaponMeshTable()[(int)kHeroWeapon[h]].file)
            ModelRenderer::Preload(file, false);
    CoUninitialize();
}

void TitleStage::Init()
{
    m_Layer = 1;
    ApplyLook();
    g_RandState = 2463534242u;
    m_Path.Build(kPath[0], kPath[1], kPath[2], kPath[3]);

    CreateShaders();
    CreateTextures();
    LoadKit();
    BuildHall();
    CreateInstancing();
    BuildMovingMeshes();
    LoadHero();
    SetupSimulations();

    // Camera keyframes, one every kLoopTime / 7 seconds; Catmull-Rom joins them into a smooth
    // closed loop, so the end of one loop flows into the start of the next.
    //   0 s the hall from the front, the doorway on the left | 3.7 s low beside the hero walking in |
    //   7.4 s from the right past the spring as the weapon strikes the ore (7.6 s) | 11 s close in
    //   front as the hero turns to the camera | 15 s front-left for the flourish (13.5 s) |
    //   18.6 s up toward the window, the banners and the moonbeam | 22 s wide again
    m_CamEye  = { F3(-1.4f, 3.3f, -9.4f), F3(-3.9f, 1.5f, -4.6f), F3(3.7f, 1.9f, -2.7f), F3(0.3f, 1.35f, -2.6f),
                  F3(-2.6f, 2.2f, -3.6f), F3(2.6f, 1.8f, -3.2f), F3(1.4f, 3.0f, -7.6f) };
    m_CamLook = { F3(-1.4f, 1.5f, 0.4f),  F3(-1.6f, 0.9f, 0.0f),  F3(0.3f, 0.8f, 1.5f),  F3(0.0f, 0.95f, 1.2f),
                  F3(0.1f, 1.1f, 1.3f),   F3(-0.3f, 3.1f, 3.0f),  F3(0.4f, 1.5f, 1.0f) };

    m_Clock = 0.0f;
    m_Shuffle = (unsigned)GetTickCount() | 1u;      // a different hero and time of day every run
    m_HeroIndex = -1;
    ResetLoop();
}

// The title's own light: a dark hall, light through the window (the shadow-mapped directional
// light: the game's town "sun", recoloured for moon or sun) and warm fire. The game's settings
// are saved here and put back in Uninit.
void TitleStage::ApplyLook()
{
    m_SavedLighting = Lighting::GetSettings();
    m_SavedShadow = ShadowMap::GetSettings();
    m_SavedPost = PostFX::GetSettings();
    Lighting::ApplyFloorPreset(0);          // the directional light casts shadows (ShadowMap), no fog of war

    Lighting::Settings& l = Lighting::GetSettings();
    l.townFogStart = 9.0f;
    l.townFogEnd = 22.0f;
    l.fog = true;
    l.enabled = true;

    // Sharp shadows: a 4096 map over just the hall (about 270 texels per tile), a small depth
    // bias so shadows stay attached to their feet, and a 1024 cube for the brazier
    ShadowMap::Settings& s = ShadowMap::GetSettings();
    for (int i = 0; i < 3; i++)
        s.sunDir[i] = i == 0 ? kSunDir.x : i == 1 ? kSunDir.y : kSunDir.z;
    s.allShadows = Options().shadows;       // Options "Shadows" (off: no shadow passes, a big saving)
    ShadowMap::SetStaticCaster(this);       // the hall and the lights never move: bake their shadows once
    s.lampShadows = true;                   // the brazier's cube shadows
    s.pcf = true;                           // 3x3 at this resolution: crisp, without jagged edges
    s.moonMapSize = 4096;
    s.boxHalfSize = 7.5f;
    s.bias = 0.0006f;
    s.lampFaceSize = 1024;
    s.lampBias = 0.015f;

    // A vivid grade for the title (the post pass's saturation and contrast round mid grey): richer
    // gold fire and sunlight, deeper blue moonlight, the crystal's colours stronger, and a little
    // more bloom on the flames, gold and window. The game's own grade comes back in Uninit.
    PostFX::Settings& post = PostFX::GetSettings();
    post.saturation = kTitleSaturation;
    post.contrast = kTitleContrast;
    post.bloomThreshold = 0.6f;
    post.bloomIntensity = 1.15f;
    post.vignette = 0.32f;
    ApplyTimeOfDay(false);
}

// Night: cold moonlight and a dark hall. Day: warm sunlight through the window, more light
// bouncing round the hall. Changed only at a loop's start (the screen is black then).
void TitleStage::ApplyTimeOfDay(bool day)
{
    Lighting::Settings& l = Lighting::GetSettings();
    const float ambientNight[3] = { 0.06f, 0.065f, 0.125f }, fogNight[3] = { 0.01f, 0.012f, 0.035f };
    const float ambientDay[3] = { 0.21f, 0.16f, 0.12f }, fogDay[3] = { 0.08f, 0.05f, 0.03f };
    const float moonColor[3] = { 0.45f, 0.62f, 1.0f }, sunColor[3] = { 1.0f, 0.8f, 0.48f };
    ShadowMap::Settings& s = ShadowMap::GetSettings();
    for (int i = 0; i < 3; i++)
    {
        l.townAmbient[i] = day ? ambientDay[i] : ambientNight[i];
        l.townFogColor[i] = day ? fogDay[i] : fogNight[i];      // also the clear colour: beyond the hall
        s.sunColor[i] = day ? sunColor[i] : moonColor[i];
    }
    s.sunIntensity = day ? 2.6f : 1.7f;
    s.sunShadowedAmbient = day ? 0.6f : 0.75f;
}

void TitleStage::ResetLoop()
{
    // this loop's hero (never the same one twice in a row) and time of day
    auto pick = [this]()
    {
        m_Shuffle ^= m_Shuffle << 13;
        m_Shuffle ^= m_Shuffle >> 17;
        m_Shuffle ^= m_Shuffle << 5;
        return m_Shuffle;
    };
    int hero = (int)(pick() % kHeroCount);
    if (hero == m_HeroIndex)
        hero = (hero + 1 + (int)(pick() % (kHeroCount - 1))) % kHeroCount;
    if (!m_Heroes[hero])                    // a model that failed to load: use any that did
        for (int k = 0; k < kHeroCount && !m_Heroes[hero]; k++)
            hero = (hero + 1) % kHeroCount;
    m_HeroIndex = hero;
    m_Hero = m_Heroes[hero];
    m_Sword = m_Weapons[hero];
    if (m_Hero)
        m_Hero->ResetHair();                // it jumps back to the corridor
    m_Day = (pick() & 0x100) != 0;
    ApplyTimeOfDay(m_Day);

    m_Time = 0.0f;
    m_Balls.balls.clear();
    m_Events.clear();
    m_Parts.clear();
    m_CoreScale = m_CoreVel = 0.0f;
    m_Broken = false;
    m_Flash = 0.0f;
    ReleaseGrab();
    m_SpiderThread.Build(kSpiderTop, kSpiderUp, 0.5f);     // back up by the ceiling

    // the hero waits in the corridor, then walks in
    m_PathS = 0.0f;
    m_HeroPos = m_Path.At(0.0f);
    const F3 t = m_Path.Tangent(0.0f);
    m_HeroYaw = atan2f(t.x, t.z);
    m_Stage = 0;
    m_ClipA = m_ClipB = kIdle;
    m_ClipTimeA = m_ClipTimeB = 0.0f;
    m_ClipRateA = m_ClipRateB = 1.0f;
    m_ClipBlend = 1.0f;
    m_ClipBlendRate = 1.0f;
    m_NextTrail = 0.0f;
}

void TitleStage::CreateShaders()
{
    ID3D11Device* device = Renderer::GetDevice();
    Renderer::CreateVertexShader(&m_LitVS, &m_LitLayout, "shader\\pointLitVS.cso");
    Renderer::CreatePixelShader(&m_LitPS, "shader\\pointLitPS.cso");
    Renderer::CreatePixelShader(&m_EnvPS, "shader\\envMapPS.cso");
    Renderer::CreateVertexShader(&m_UnlitVS, &m_UnlitLayout, "shader\\unlitTextureVS.cso");
    Renderer::CreatePixelShader(&m_UnlitPS, "shader\\unlitTexturePS.cso");

    // The player's toon shading for the hero (each part is skipped if its file is missing)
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
    rs.CullMode = D3D11_CULL_NONE;          // the moonbeam: both sides of each face add up
    device->CreateRasterizerState(&rs, &m_NoCull);
}

// Textures drawn in code: the hall panoramas, the two banners and the particle dot
void TitleStage::CreateTextures()
{
    ID3D11Device* device = Renderer::GetDevice();

    // ---- environment panoramas (night, day), as in the class: one equirectangular picture of the
    // hall. Pixel (u, v) holds the hall in the direction the shader's formula maps there:
    //   u = -atan2(x, z) / 2pi - 0.25,  v = acos(y) / pi
    // so v is the angle down from straight up and u goes round. Mip levels (each half the size,
    // averaged) let the shader blur it with SampleLevel.
    for (int day = 0; day < 2; day++)
    {
        const int width = 512, height = 256;
        std::vector<std::vector<F3>> levels(1, std::vector<F3>(width * height));
        for (int y = 0; y < height; y++)
            for (int x = 0; x < width; x++)
            {
                const float u = (x + 0.5f) / width, v = (y + 0.5f) / height;
                const float theta = v * XM_PI;                          // from straight up
                const float phi = -(u + 0.25f) * XM_2PI;                // = atan2(x, z)
                const F3 d(sinf(theta) * sinf(phi), cosf(theta), sinf(theta) * cosf(phi));
                levels[0][y * width + x] = HallColor(d, day != 0);
            }
        std::vector<int> w(1, width), h(1, height);
        while (w.back() > 1 || h.back() > 1)
        {
            const int pw = w.back(), ph = h.back();
            const int nw = std::max(1, pw / 2), nh = std::max(1, ph / 2);
            const std::vector<F3>& src = levels.back();
            std::vector<F3> dst(nw * nh);
            for (int y = 0; y < nh; y++)
                for (int x = 0; x < nw; x++)
                {
                    const int x0 = std::min(x * 2, pw - 1), x1 = std::min(x * 2 + 1, pw - 1);
                    const int y0 = std::min(y * 2, ph - 1), y1 = std::min(y * 2 + 1, ph - 1);
                    dst[y * nw + x] = (src[y0 * pw + x0] + src[y0 * pw + x1] + src[y1 * pw + x0] + src[y1 * pw + x1]) * 0.25f;
                }
            levels.push_back(dst);
            w.push_back(nw);
            h.push_back(nh);
        }
        const UINT mips = (UINT)levels.size();
        std::vector<std::vector<unsigned>> packed(mips);
        std::vector<D3D11_SUBRESOURCE_DATA> sd(mips);
        for (UINT m = 0; m < mips; m++)
        {
            packed[m].resize(levels[m].size());
            for (size_t i = 0; i < levels[m].size(); i++)
                packed[m][i] = Pack(levels[m][i].x, levels[m][i].y, levels[m][i].z);
            sd[m].pSysMem = packed[m].data();
            sd[m].SysMemPitch = w[m] * 4;
            sd[m].SysMemSlicePitch = 0;
        }
        D3D11_TEXTURE2D_DESC td{};
        td.Width = width;
        td.Height = height;
        td.MipLevels = mips;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        ID3D11Texture2D* tex = nullptr;
        if (SUCCEEDED(device->CreateTexture2D(&td, sd.data(), &tex)))
        {
            D3D11_SHADER_RESOURCE_VIEW_DESC vd{};
            vd.Format = td.Format;
            vd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
            vd.Texture2D.MipLevels = mips;
            device->CreateShaderResourceView(tex, &vd, &m_EnvPanorama[day]);
            tex->Release();
        }
    }

    // ---- the banners (portrait: x across, y down): cloth in the banner's colour, a gold border,
    // and a sword pointing down through a gold ring
    for (int b = 0; b < 2; b++)
    {
        const int w = 64, h = 112;
        const F3 cloth = b == 0 ? F3(0.58f, 0.09f, 0.11f) : F3(0.12f, 0.18f, 0.50f);
        const F3 gold(0.98f, 0.76f, 0.30f);
        std::vector<unsigned> px(w * h);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
            {
                const float weave = 0.92f + 0.08f * Hash01(x, y, 5 + b) + 0.04f * ((x + y) & 1);
                F3 c = cloth * weave;
                const int edge = std::min(std::min(x, w - 1 - x), std::min(y, h - 1 - y));
                if (edge >= 3 && edge < 6)
                    c = gold * weave;                                   // border
                const float fx = x - w * 0.5f + 0.5f, fy = y - h * 0.45f;
                const float ring = sqrtf(fx * fx + fy * fy);
                if (ring > 17.0f && ring < 20.5f)
                    c = gold * weave;                                   // the ring
                if (fabsf(fx) < 2.6f && fy > -14.0f && fy < 34.0f)
                    c = F3(0.82f, 0.84f, 0.88f) * (fx < 0.0f ? 1.0f : 0.8f);    // blade (point down)
                if (fabsf(fx) < 1.0f && fy > -14.0f && fy < 26.0f)
                    c = F3(0.55f, 0.57f, 0.62f);                        // fuller
                if (fabsf(fy + 15.0f) < 2.2f && fabsf(fx) < 12.0f)
                    c = gold;                                           // crossguard
                if (fabsf(fx) < 1.8f && fy > -25.0f && fy <= -17.0f)
                    c = F3(0.35f, 0.2f, 0.12f);                         // grip
                if ((fx * fx + (fy + 27.0f) * (fy + 27.0f)) < 9.0f)
                    c = gold;                                           // pommel
                // the bottom is cut into a swallowtail: the notch is shaded as the cloth's back
                if (y > h - 14 && fabsf(fx) < (y - (h - 14)) * 1.2f)
                    c = cloth * 0.35f;
                px[y * w + x] = Pack(c.x, c.y, c.z);
            }
        m_BannerTex[b] = MakeTexture(w, h, px);
    }

    // ---- particle dot: white, alpha falls off like a gaussian
    {
        const int s = 64;
        std::vector<unsigned> px(s * s);
        for (int y = 0; y < s; y++)
            for (int x = 0; x < s; x++)
            {
                const float dx = (x + 0.5f) / s * 2.0f - 1.0f, dy = (y + 0.5f) / s * 2.0f - 1.0f;
                const float a = expf(-(dx * dx + dy * dy) * 4.0f) * std::max(0.0f, 1.0f - (dx * dx + dy * dy));
                px[y * s + x] = Pack(1.0f, 1.0f, 1.0f, a);
            }
        m_DotTex = MakeTexture(s, s, px);
    }

    // ---- the sky outside the window: two 1024 x 1024 images (u across, v down), loaded from file
    //   day:   deep blue overhead fading to a pale haze at the horizon, thin high streaks of cirrus,
    //          and the sun with a warm glow (it does not move, like the moon)
    //   night: dark blue to a faint glow at the horizon, the Milky Way across it, thousands of
    //          stars of different brightness and colour, and the moon (its seas, a halo)
    // The big puffy clouds are 3D objects outside the window (kClouds), not part of this picture.
    {
        // asset/texture/title/sky_night.png (m_SkyTex[0]) and sky_day.png (m_SkyTex[1]) were made
        // by our own generator (reference/tools/skygen.cpp: value noise, fbm, star splats, the moon).
        // WIC reads the PNG and GenerateMipMaps builds the smaller levels so it does not shimmer.
        const wchar_t* files[2] = { L"asset\\texture\\title\\sky_night.png", L"asset\\texture\\title\\sky_day.png" };
        for (int day = 0; day < 2; day++)
        {
            TexMetadata meta;
            ScratchImage image, mips;
            if (SUCCEEDED(LoadFromWICFile(files[day], WIC_FLAGS_IGNORE_SRGB, &meta, image)))
            {
                const bool hasMips = SUCCEEDED(GenerateMipMaps(image.GetImages(), image.GetImageCount(),
                    image.GetMetadata(), TEX_FILTER_DEFAULT, 0, mips));
                const ScratchImage& use = hasMips ? mips : image;
                CreateShaderResourceView(device, use.GetImages(), use.GetImageCount(), use.GetMetadata(), &m_SkyTex[day]);
            }
            if (!m_SkyTex[day])     // file missing: a plain sky colour so the title still works
                m_SkyTex[day] = MakeTexture(1, 1, std::vector<unsigned>(1, day ? Pack(0.32f, 0.57f, 0.92f) : Pack(0.02f, 0.03f, 0.09f)));
        }
        // The brightest stars twinkle as sprites on top of the picture. Their positions come from the
        // same hash the generator used, so the sprites sit exactly on the stars in sky_night.png.
        m_BrightStars.clear();
        for (int k = 0; k < 3200 && m_BrightStars.size() < 40; k++)
        {
            const float mag = powf(Hash01(k, 3, 91), 7.0f);
            if (mag > 0.45f)
                m_BrightStars.push_back(XMFLOAT2(Hash01(k, 1, 91), Hash01(k, 2, 91) * 0.92f));
        }
        m_Sky.capacity = 6;
        m_Sky.vb = MakeVB(std::vector<VERTEX_3D>(), m_Sky.capacity, true);
    }
}

void TitleStage::LoadKit()
{
    char path[256];
    m_Kit.assign(kKitCount, nullptr);
    for (int k = 0; k < kKitCount; k++)
    {
        snprintf(path, sizeof(path), "%s%s.obj", kKitDir, kKitNames[k]);
        m_Kit[k] = new ModelRenderer(this);     // not a component: drawn by DrawKit
        m_Kit[k]->Load(path, false);            // Blender UVs: no U flip (as TownDecor)
    }
}

// Where the kit pieces go. Wall pieces are 2 wide and 2 tall here (kit scale 0.5); a piece's
// decorated side faces its local +z, so each wall turns that side into the hall.
void TitleStage::BuildHall()
{
    m_Pieces.clear();
    m_Torches.clear();
    auto place = [this](std::vector<KitPiece>& list, int kind, float x, float y, float z, float yaw, float scale,
                        float scaleX = 0.0f, float scaleY = 0.0f)      // 0: the same as scale
    {
        KitPiece p;
        p.model = kind;
        const float sx = scaleX > 0.0f ? scaleX : scale, sy = scaleY > 0.0f ? scaleY : scale;
        const XMMATRIX world = XMMatrixScaling(sx, sy, scale) * XMMatrixRotationY(yaw) * XMMatrixTranslation(x, y, z);
        XMStoreFloat4x4(&p.world, world);
        // bounding sphere: kit pieces fit within 3.5 kit units of a point 1.5 up from their base
        // (the long rubble piece within 5)
        XMStoreFloat3(&p.centre, XMVector3TransformCoord(XMVectorSet(0.0f, 1.5f, 0.0f, 1.0f), world));
        p.radius = (kind == kRubble ? 5.0f : 3.5f) * std::max(scale, std::max(sx, sy));
        list.push_back(p);
    };
    auto piece = [&](int kind, float x, float y, float z, float yaw, float scale = kKit) { place(m_Pieces, kind, x, y, z, yaw, scale); };
    // a piece stretched to sx wide and sy tall (the window and the wall pieces fitted round it)
    auto stretched = [&](int kind, float x, float y, float z, float yaw, float sx, float sy) { place(m_Pieces, kind, x, y, z, yaw, kKit, sx, sy); };

    // floor: 5 x 4 large tiles (2 x 2 each); the spring's tile is left out (its own mesh)
    for (int ix = 0; ix < 5; ix++)
        for (int iz = 0; iz < 4; iz++)
        {
            const float x = -4.0f + 2.0f * ix, z = -3.0f + 2.0f * iz;
            if (fabsf(x - kPool.x) < 0.1f && fabsf(z - kPool.z) < 0.1f)
                continue;
            piece(Hash(ix, iz, 3) % 4 == 0 ? kFloorRocks : kFloor, x, 0.0f, z, XM_PIDIV2 * (Hash(ix, iz, 4) % 4));
        }
    // ceiling: the kit's dark wooden floor turned face down on top of the walls (its planks face the
    // hall), closing the hall above. They also stand in for the shadow pass's lid over the window light.
    for (int ix = 0; ix < 5; ix++)
        for (int iz = 0; iz < 4; iz++)
        {
            KitPiece p;
            p.model = kCeiling;
            const float x = -4.0f + 2.0f * ix, z = -3.0f + 2.0f * iz;
            const XMMATRIX world = XMMatrixScaling(kKit, kKit, kKit) * XMMatrixRotationY(XM_PIDIV2 * (Hash(ix, iz, 6) % 4)) *
                                   XMMatrixRotationX(XM_PI) * XMMatrixTranslation(x, kCeilingY + kFloorY, z);
            XMStoreFloat4x4(&p.world, world);
            p.centre = XMFLOAT3(x, kCeilingY, z);
            p.radius = 1.6f;
            m_Pieces.push_back(p);
        }
    // the corridor behind the doorway: floor, two side walls and an end wall
    piece(kFloor, -6.0f, 0.0f, -1.0f, 0.0f);
    for (int row = 0; row < 2; row++)
    {
        piece(kWall, -6.0f, 2.0f * row, -2.0f - kWallHalf, 0.0f);
        piece(kWall, -6.0f, 2.0f * row, 0.0f + kWallHalf, XM_PI);
        piece(kWall, -7.0f - kWallHalf, 2.0f * row, -1.0f, XM_PIDIV2);
    }

    // walls: the back (a tall arched window over the ore in rows 1-2), left (doorway) and right.
    // The window is 2 wide (x -1 to 1) and 3 tall (y 2 to 5); the gap from it to the pieces at
    // x +-3 is filled with half-width wall pieces, and a half-height piece sits above it.
    stretched(kWallWindow, 0.0f, kWindowBase, kHallBack, XM_PI, kWindowScaleX, kWindowScaleY);
    for (int side = -1; side <= 1; side += 2)
        for (int row = 1; row < kWallRows; row++)
            stretched(kWall, side * 1.5f, 2.0f * row, kHallBack, XM_PI, kKit * 0.5f, kKit);
    stretched(kWall, 0.0f, kWindowBase + 4.0f * kWindowScaleY, kHallBack, XM_PI, kKit, kKit * 0.5f);
    for (int row = 0; row < kWallRows; row++)
    {
        const float y = 2.0f * row;
        // row 0: five pieces; above it the window and its fillers take the middle 4, with pieces at 3 and 5 either
        // side (the outer ones run on behind the side walls)
        const float rowX[2][5] = { { -4.0f, -2.0f, 0.0f, 2.0f, 4.0f }, { -5.0f, -3.0f, 3.0f, 5.0f, 99.0f } };
        for (int i = 0; i < 5; i++)
        {
            const float x = rowX[row == 0 ? 0 : 1][i];
            if (x > 90.0f)
                continue;
            piece(Hash(i, row, 21) % 4 == 0 ? kWallCracked : kWall, x, y, kHallBack, XM_PI);
        }
        for (int i = 0; i < 4; i++)
        {
            const float z = -3.0f + 2.0f * i;
            int left = Hash(i, row, 22) % 4 == 0 ? kWallCracked : kWall;
            if (row == 0 && i == 1)
                left = kWallDoor;                               // the doorway at z = -1
            piece(left, -kHallX, y, z, XM_PIDIV2);
            piece(Hash(i, row, 23) % 4 == 0 ? kWallCracked : kWall, kHallX, y, z, -XM_PIDIV2);
        }
    }

    // pillars, two high: framing the front, and either side of the ore
    const struct { float x, z, yaw; } pillars[] = { { -4.35f, -3.4f, 0.0f }, { 4.35f, -3.4f, 0.0f }, { -1.7f, 3.35f, XM_PI }, { 1.7f, 3.35f, XM_PI } };
    for (const auto& p : pillars)
        for (int row = 0; row < 2; row++)
            piece(kPillar, p.x, 2.0f * row, p.z, p.yaw);

    // torches on the walls (drawn with the pieces, left out of the brazier's shadow pass)
    const struct { float x, z, yaw; } torches[] = { { -4.3f, kHallBack - kWallHalf, XM_PI }, { 4.3f, kHallBack - kWallHalf, XM_PI },
                                                    { -kHallX + kWallHalf, 2.0f, XM_PIDIV2 }, { kHallX - kWallHalf, 2.0f, -XM_PIDIV2 },
                                                    { kHallX - kWallHalf, -2.0f, -XM_PIDIV2 } };
    for (const auto& t : torches)
        place(m_Torches, kTorch, t.x, 1.3f, t.z, t.yaw, kKit);

    // treasure and clutter
    piece(kSwordShield, 0.0f, 1.55f, kHallBack - kWallHalf, XM_PI);
    piece(kBannerKit, -kHallX + kWallHalf, 2.2f, -3.0f, XM_PIDIV2);
    piece(kBannerKit, kHallX - kWallHalf, 2.2f, 0.0f, -XM_PIDIV2);
    piece(kCandles, 0.8f, 0.0f, 1.65f, 0.5f);
    piece(kCandles, -3.2f, 0.0f, -2.9f, 2.0f);
    piece(kBarrel, -4.15f, 0.0f, 2.7f, 0.3f);
    piece(kBarrelStack, -3.2f, 0.0f, 3.35f, 1.2f);
    piece(kCrates, 4.0f, 0.0f, 3.1f, 0.25f);
    piece(kKeg, 4.25f, 0.0f, -0.6f, -XM_PIDIV2);
    piece(kTrunk, 3.95f, 0.0f, 1.5f, -XM_PIDIV2);
    piece(kRubble, -4.6f, 0.0f, 1.0f, XM_PIDIV2, 0.25f);
    piece(kRubble, 3.6f, 0.0f, -3.7f, 0.2f, 0.22f);
}

// Meshes made in code: the spring's stonework, the brazier, the flying diamonds, the diamond ore, the lantern, the
// moonbeam, and the dynamic buffers
void TitleStage::BuildMovingMeshes()
{
    const XMFLOAT4 stone = Col(0.34f, 0.31f, 0.31f), iron = Col(0.16f, 0.15f, 0.15f);
    {
        // ---- static: the spring's surround (its floor tile with a round hole), the bowl, rim
        // stones, and the lantern's wall bracket
        Builder b;
        const int segs = 32;
        auto squareEdge = [](float a)
        {
            const float c = cosf(a), s = sinf(a);
            return 1.0f / std::max(fabsf(c), fabsf(s));         // distance to the tile's edge (half size 1)
        };
        for (int i = 0; i < segs; i++)
        {
            const float a0 = XM_2PI * i / segs, a1 = XM_2PI * (i + 1) / segs;
            const F3 in0(kPool.x + cosf(a0) * kPoolR, kFloorY, kPool.z + sinf(a0) * kPoolR);
            const F3 in1(kPool.x + cosf(a1) * kPoolR, kFloorY, kPool.z + sinf(a1) * kPoolR);
            const F3 out0(kPool.x + cosf(a0) * squareEdge(a0), kFloorY, kPool.z + sinf(a0) * squareEdge(a0));
            const F3 out1(kPool.x + cosf(a1) * squareEdge(a1), kFloorY, kPool.z + sinf(a1) * squareEdge(a1));
            const XMFLOAT4 c = Vary(stone, 0.08f, Hash(i, 1, 5));
            b.Quad(in0, out0, out1, in1, c, F3(0, 1, 0));
            // the bowl: rings down to the bottom, following GroundHeight
            const int rings = 6;
            for (int r = 0; r < rings; r++)
            {
                const float ra = kPoolR * (1.0f - (float)r / rings), rb = kPoolR * (1.0f - (float)(r + 1) / rings);
                auto at = [&](float rad, float ang)
                {
                    const float x = kPool.x + cosf(ang) * rad, z = kPool.z + sinf(ang) * rad;
                    return F3(x, GroundHeight(x, z), z);
                };
                const XMFLOAT4 bc = Vary(Col(0.16f, 0.2f, 0.22f), 0.1f, Hash(i, r, 6));
                b.Quad(at(ra, a0), at(ra, a1), at(rb, a1), at(rb, a0), bc, F3(0, 1, 0));
            }
        }
        for (int k = 0; k < 14; k++)
        {
            const float a = XM_2PI * k / 14.0f + 0.2f * Hash01(k, 2, 8);
            const float size = 0.09f + 0.05f * Hash01(k, 3, 8);
            const F3 c(kPool.x + cosf(a) * (kPoolR + 0.04f), kFloorY + size * 0.3f, kPool.z + sinf(a) * (kPoolR + 0.04f));
            AddBall(b, XMMatrixScaling(size * 1.3f, size, size * 1.3f) * XMMatrixRotationY(a) * XMMatrixTranslation(c.x, c.y, c.z),
                    Col(0.38f, 0.37f, 0.4f), 0.25f, 30 + k);
        }
        // the bracket: an arm out of the left wall with a brace under it
        const F3 wall(-kHallX + kWallHalf, kAnchor.y, kAnchor.z);
        AddBox(b, Beam(wall, kAnchor + F3(0.04f, 0.0f, 0.0f), 0.06f, 0.06f), iron, 0.0f, 1);
        AddBox(b, Beam(wall + F3(0.0f, -0.45f, 0.0f), kAnchor + F3(-0.2f, 0.0f, 0.0f), 0.04f, 0.04f), iron, 0.0f, 2);
        AddBox(b, XMMatrixScaling(0.12f, 0.18f, 0.18f) * XMMatrixTranslation(wall.x + 0.03f, wall.y - 0.22f, wall.z), iron, 0.0f, 3);
        m_Static.count = (UINT)b.v.size();
        m_Static.vb = MakeVB(b.v, m_Static.count, false);
    }
    {
        // ---- the brazier: three legs, a bowl, a rim (the coals are a glowing box drawn on top)
        Builder b;
        for (int k = 0; k < 3; k++)
        {
            const float a = XM_2PI * k / 3.0f;
            const F3 foot(kBrazier.x + cosf(a) * 0.32f, 0.0f, kBrazier.z + sinf(a) * 0.32f);
            AddBox(b, Beam(foot, F3(kBrazier.x + cosf(a) * 0.16f, 0.62f, kBrazier.z + sinf(a) * 0.16f), 0.05f, 0.05f), iron, 0.0f, 10 + k);
        }
        AddCylinder(b, XMMatrixScaling(0.5f, 0.2f, 0.5f) * XMMatrixTranslation(kBrazier.x, 0.6f, kBrazier.z), iron, 10, 0.12f);
        AddCylinder(b, XMMatrixScaling(0.62f, 0.06f, 0.62f) * XMMatrixTranslation(kBrazier.x, 0.79f, kBrazier.z), Col(0.24f, 0.2f, 0.18f), 10, 0.1f);
        AddCylinder(b, XMMatrixScaling(0.2f, 0.02f, 0.2f) * XMMatrixTranslation(kBrazier.x, 0.0f, kBrazier.z), iron, 8, 0.1f);
        m_Brazier.count = (UINT)b.v.size();
        m_Brazier.vb = MakeVB(b.v, m_Brazier.count, false);
    }
    {
        Builder b;
        AddBox(b, XMMatrixIdentity(), Col(1, 1, 1), 0.0f);
        m_Box.count = (UINT)b.v.size();
        m_Box.vb = MakeVB(b.v, m_Box.count, false);
    }
    {
        Builder b;
        AddBall(b, XMMatrixIdentity(), Col(1, 1, 1), 0.0f, 1, 0.12f);
        m_Gem.count = (UINT)b.v.size();
        m_Gem.vb = MakeVB(b.v, m_Gem.count, false);
    }
    {
        // ---- the diamond ore (world space at kOre). Rock is drawn lit, the diamonds env-mapped.
        //   m_OreRocks:     the stump the ore sits on (stays after the break) and the small ore rocks
        //   m_OreShell:     the big lumpy rock over the stump (gone once broken)
        //   m_OreShellGems: diamond points sticking out of the shell
        //   m_OreSmallGems: the small rocks' diamonds
        //   m_OreCore:      the diamond cluster inside (local: base at the origin; it springs up)
        const XMFLOAT4 rock = Col(0.36f, 0.34f, 0.35f), white = Col(1, 1, 1);
        Builder rocks, shell, shellGems, smallGems, core;
        AddBall(rocks, XMMatrixScaling(0.62f, 0.2f, 0.56f) * XMMatrixTranslation(kOre.x, 0.06f, kOre.z), rock, 0.22f, 71, 0.12f);
        const F3 shellC(kOre.x, 0.42f, kOre.z);
        const F3 shellR(0.56f, 0.46f, 0.5f);
        AddBall(shell, XMMatrixScaling(shellR.x, shellR.y, shellR.z) * XMMatrixTranslation(shellC.x, shellC.y, shellC.z), rock, 0.2f, 72, 0.14f);
        // diamond points: out of the shell's surface, mostly on the top and the front (-z, the camera side)
        for (int k = 0; k < 9; k++)
        {
            const float yaw = XM_PI + (Hash01(k, 1, 73) - 0.5f) * 4.4f;     // round the front
            const float tilt = 0.35f + 0.85f * Hash01(k, 2, 73);            // from straight up
            const F3 d(sinf(tilt) * sinf(yaw), cosf(tilt), sinf(tilt) * cosf(yaw));
            const F3 base = shellC + F3(d.x * shellR.x, d.y * shellR.y, d.z * shellR.z) * 0.88f;
            const float len = 0.16f + 0.14f * Hash01(k, 3, 73), w = len * 0.42f;
            AddCrystal(shellGems, AlongY(base, d, w, len, w, Hash01(k, 4, 73) * XM_PI), white);
        }
        // the small rocks round it, each with two or three diamonds
        for (int s = 0; s < 3; s++)
        {
            const F3 c(kSmallOre[s].x, 0.0f, kSmallOre[s].z);
            const float r = kSmallOre[s].size;
            AddBall(rocks, XMMatrixScaling(r * 1.2f, r * 0.75f, r) * XMMatrixRotationY(s * 1.7f) * XMMatrixTranslation(c.x, r * 0.35f, c.z),
                    rock, 0.25f, 80 + s, 0.14f);
            for (int k = 0; k < 2 + s % 2; k++)
            {
                const float yaw = Hash01(s, k, 74) * XM_2PI, tilt = 0.2f + 0.7f * Hash01(k, s, 75);
                const F3 d(sinf(tilt) * sinf(yaw), cosf(tilt), sinf(tilt) * cosf(yaw));
                const float len = r * (0.7f + 0.5f * Hash01(s, k, 76)), w = len * 0.42f;
                AddCrystal(smallGems, AlongY(c + F3(d.x * r * 0.5f, r * 0.55f, d.z * r * 0.5f), d, w, len, w, 0.0f), white);
            }
        }
        // the cluster: a tall centre diamond and five leaning out round it
        AddCrystal(core, XMMatrixScaling(0.24f, 0.74f, 0.24f), white);
        for (int k = 0; k < 5; k++)
        {
            const float yaw = XM_2PI * k / 5.0f + 0.4f, tilt = 0.45f + 0.15f * Hash01(k, 1, 77);
            const F3 d(sinf(tilt) * sinf(yaw), cosf(tilt), sinf(tilt) * cosf(yaw));
            const float len = 0.34f + 0.16f * Hash01(k, 2, 77), w = len * 0.4f;
            AddCrystal(core, AlongY(F3(d.x * 0.06f, 0.0f, d.z * 0.06f), d, w, len, w, 0.0f), white);
        }
        Mesh* out[5] = { &m_OreRocks, &m_OreShell, &m_OreShellGems, &m_OreSmallGems, &m_OreCore };
        Builder* in[5] = { &rocks, &shell, &shellGems, &smallGems, &core };
        for (int k = 0; k < 5; k++)
        {
            out[k]->count = (UINT)in[k]->v.size();
            out[k]->vb = MakeVB(in[k]->v, out[k]->count, false);
        }
        // the chunks the shell breaks into: rough unit stones of a few shapes
        for (int k = 0; k < kChunkShapes; k++)
        {
            Builder chunk;
            AddBall(chunk, XMMatrixScaling(1.0f, 0.72f + 0.12f * k, 0.88f), white, 0.32f, 90 + k, 0.12f);
            m_Chunk[k].count = (UINT)chunk.v.size();
            m_Chunk[k].vb = MakeVB(chunk.v, m_Chunk[k].count, false);
        }
    }
    {
        // the lantern (local: the hook at the origin, hanging down -y)
        Builder frame, glass;
        AddBox(frame, XMMatrixScaling(0.05f, 0.07f, 0.05f) * XMMatrixTranslation(0.0f, -0.035f, 0.0f), iron, 0.0f, 1);
        AddBox(frame, XMMatrixScaling(0.17f, 0.04f, 0.17f) * XMMatrixTranslation(0.0f, -0.08f, 0.0f), iron, 0.0f, 2);
        AddBox(frame, XMMatrixScaling(0.27f, 0.05f, 0.27f) * XMMatrixTranslation(0.0f, -0.12f, 0.0f), iron, 0.0f, 3);
        AddBox(frame, XMMatrixScaling(0.25f, 0.05f, 0.25f) * XMMatrixTranslation(0.0f, -0.42f, 0.0f), iron, 0.0f, 4);
        for (int k = 0; k < 4; k++)
            AddBox(frame, XMMatrixScaling(0.035f, 0.28f, 0.035f) * XMMatrixTranslation(k & 1 ? 0.1f : -0.1f, -0.27f, k & 2 ? 0.1f : -0.1f), iron, 0.0f, 5 + k);
        AddBox(glass, XMMatrixScaling(0.19f, 0.26f, 0.19f) * XMMatrixTranslation(0.0f, -0.27f, 0.0f), Col(1.0f, 0.9f, 0.6f), 0.0f, 9);
        m_Lantern.count = (UINT)frame.v.size();
        m_Lantern.vb = MakeVB(frame.v, m_Lantern.count, false);
        m_LanternGlass.count = (UINT)glass.v.size();
        m_LanternGlass.vb = MakeVB(glass.v, m_LanternGlass.count, false);
    }
    {
        // the spider, hanging head-down from its silk (local: the silk's end at the origin, -z is
        // its face): a round abdomen, a smaller head and eight jointed legs
        Builder body, eyes;
        const XMFLOAT4 shell = Col(0.15f, 0.1f, 0.18f), mark = Col(0.55f, 0.12f, 0.1f);
        AddBall(body, XMMatrixScaling(0.1f, 0.13f, 0.1f) * XMMatrixTranslation(0.0f, -0.12f, 0.0f), shell, 0.0f, 3, 0.1f);
        AddBall(body, XMMatrixScaling(0.035f, 0.06f, 0.02f) * XMMatrixTranslation(0.0f, -0.11f, 0.088f), mark, 0.0f, 4, 0.0f);
        AddBall(body, XMMatrixScaling(0.07f, 0.065f, 0.07f) * XMMatrixTranslation(0.0f, -0.29f, 0.0f), shell, 0.0f, 5, 0.1f);
        for (int side = -1; side <= 1; side += 2)
            for (int k = 0; k < 4; k++)
            {
                const float spread = k - 1.5f;
                const F3 hip(side * 0.045f, -0.29f + spread * 0.012f, spread * 0.03f);
                const F3 knee(side * 0.2f, -0.2f + spread * 0.04f, spread * 0.09f);
                const F3 foot(side * 0.27f, -0.42f + spread * 0.05f, spread * 0.15f);
                AddBox(body, Beam(hip, knee, 0.022f, 0.022f), shell, 0.0f, 6 + k);
                AddBox(body, Beam(knee, foot, 0.016f, 0.016f), shell, 0.0f, 10 + k);
            }
        for (int side = -1; side <= 1; side += 2)
            AddBall(eyes, XMMatrixScaling(0.016f, 0.016f, 0.016f) * XMMatrixTranslation(side * 0.025f, -0.33f, -0.055f), Col(1, 1, 1), 0.0f, 7, 0.0f);
        m_Spider.count = (UINT)body.v.size();
        m_Spider.vb = MakeVB(body.v, m_Spider.count, false);
        m_SpiderEyes.count = (UINT)eyes.v.size();
        m_SpiderEyes.vb = MakeVB(eyes.v, m_SpiderEyes.count, false);
    }
    for (int day = 0; day < 2; day++)
    {
        // ---- the light shaft (moon, sun): a shaft from the window's opening along the light to the floor. Each
        // side is a quad, brighter at the window and fading toward the floor; drawn additive with
        // no culling, so where the shaft is seen through two sides it looks thicker.
        // the outline: the arch's half, mirrored, round the opening (kit units -> the hall)
        const F3 dir = Normalize(kSunDir);
        const float wz = kHallBack - kWallHalf - 0.02f;
        std::vector<F3> win;
        const int half = (int)(sizeof(kArch) / sizeof(kArch[0]));
        for (int k = 0; k < half; k++)
            win.push_back(F3(kArch[k][0] * kWindowScaleX, kWindowBase + kArch[k][1] * kWindowScaleY, wz));
        for (int k = half - 1; k >= 0; k--)
            win.push_back(F3(-kArch[k][0] * kWindowScaleX, kWindowBase + kArch[k][1] * kWindowScaleY, wz));
        // each outline point carried along the light down to the floor
        std::vector<F3> floorPt;
        for (const F3& w : win)
            floorPt.push_back(w + dir * ((w.y - kFloorY - 0.01f) / -dir.y));
        std::vector<VERTEX_3D> v;
        const F3 tint = day ? F3(1.0f, 0.85f, 0.55f) : F3(0.55f, 0.68f, 1.0f);
        auto vert = [&v, &tint](const F3& p, float a)
        {
            VERTEX_3D q;
            q.Position = X3(p);
            q.Normal = XMFLOAT3(0, 1, 0);
            q.Diffuse = XMFLOAT4(tint.x, tint.y, tint.z, a);
            q.TexCoord = XMFLOAT2(0.5f, 0.5f);          // the dot texture's centre: alpha 1
            v.push_back(q);
        };
        const float top = day ? 0.2f : 0.16f, bottom = day ? 0.04f : 0.03f;
        const int count = (int)win.size();
        for (int k = 0; k < count; k++)
        {
            const int n = (k + 1) % count;
            // the shaft fades in over its first part: at the window itself it is clear, so its
            // sides seen edge-on do not lay a pale band over the sky along the opening's edge
            const F3 midK = win[k] + (floorPt[k] - win[k]) * kBeamFadeIn, midN = win[n] + (floorPt[n] - win[n]) * kBeamFadeIn;
            const float midA = top + (bottom - top) * kBeamFadeIn;
            vert(win[k], 0.0f); vert(win[n], 0.0f); vert(midN, midA);
            vert(win[k], 0.0f); vert(midN, midA); vert(midK, midA);
            vert(midK, midA); vert(midN, midA); vert(floorPt[n], bottom);
            vert(midK, midA); vert(floorPt[n], bottom); vert(floorPt[k], bottom);
        }
        m_Beam[day].count = (UINT)v.size();
        m_Beam[day].vb = MakeVB(v, m_Beam[day].count, false);
    }

    // ---- the crystal: a tall hexagonal bipyramid, |y| / H + hexagon distance / R = 1, pushed out
    // along a grid of directions; flat faces (one normal each)
    {
        const float apothem = cosf(XM_PI / 6.0f);
        std::vector<F3> p;
        for (int i = 0; i <= kCrystalRings; i++)
            for (int j = 0; j <= kCrystalSegs; j++)
            {
                const float theta = XM_PI * i / kCrystalRings, phi = XM_2PI * j / kCrystalSegs;
                const F3 d(sinf(theta) * cosf(phi), cosf(theta), sinf(theta) * sinf(phi));
                float hex = 0.0f;
                for (int k = 0; k < 6; k++)
                {
                    const float a = XM_PI / 6.0f + XM_PI / 3.0f * k;
                    hex = std::max(hex, (d.x * cosf(a) + d.z * sinf(a)) / apothem);
                }
                p.push_back(d * (1.0f / (fabsf(d.y) / 1.55f + hex / 0.7f)));
            }
        Builder b;
        const int row = kCrystalSegs + 1;
        for (int i = 0; i < kCrystalRings; i++)
            for (int j = 0; j < kCrystalSegs; j++)
            {
                const F3& p00 = p[i * row + j];
                const F3& p01 = p[i * row + j + 1];
                const F3& p10 = p[(i + 1) * row + j];
                const F3& p11 = p[(i + 1) * row + j + 1];
                b.TriOut(p00, p10, p11, Col(1, 1, 1), F3());
                b.TriOut(p00, p11, p01, Col(1, 1, 1), F3());
            }
        m_Crystal.count = (UINT)b.v.size();
        m_Crystal.vb = MakeVB(b.v, m_Crystal.count, false);
    }

    // ---- the clouds' morph targets: one grid of directions from the cloud's centre, pushed out to
    // four different puffy shapes. Vertex k of every target lies along the same direction, so
    // blending two targets vertex by vertex (UploadClouds) morphs one shape smoothly into the next.
    // Each shape is a bunch of balls (centre, radius, local: about 2 wide); along a direction d the
    // surface is where the ray from the centre leaves the balls: for each ball it hits,
    // t = d.c + sqrt((d.c)^2 - |c|^2 + r^2), and the hits are blended with a soft maximum so the
    // puffs join smoothly. The big middle ball (at the centre) is in every shape, so every ray hits.
    {
        struct Puff { float x, y, z, r; };
        const std::vector<Puff> shapes[4] = {
            // 0: a round heap
            { { 0.0f, 0.1f, 0.0f, 0.55f }, { -0.55f, -0.02f, 0.05f, 0.42f }, { 0.6f, 0.0f, -0.05f, 0.45f }, { -0.25f, 0.32f, -0.1f, 0.4f },
              { 0.3f, 0.3f, 0.1f, 0.38f }, { -0.95f, -0.12f, 0.0f, 0.3f }, { 1.0f, -0.1f, 0.05f, 0.3f }, { 0.05f, -0.12f, 0.25f, 0.4f },
              { 0.0f, -0.08f, -0.28f, 0.4f } },
            // 1: a long thin streak (3.4 wide)
            { { 0.0f, 0.0f, 0.0f, 0.42f }, { -0.6f, 0.0f, 0.0f, 0.36f }, { 0.6f, 0.0f, 0.02f, 0.36f }, { -1.15f, -0.06f, 0.0f, 0.3f },
              { 1.15f, -0.05f, 0.04f, 0.3f }, { -1.6f, -0.1f, 0.0f, 0.22f }, { 1.62f, -0.1f, 0.0f, 0.22f }, { -0.3f, 0.16f, 0.0f, 0.3f },
              { 0.35f, 0.15f, -0.03f, 0.28f } },
            // 2: a tall tower (1.5 high, 1.1 wide)
            { { 0.0f, 0.05f, 0.0f, 0.5f }, { 0.0f, 0.5f, 0.0f, 0.45f }, { 0.08f, 0.92f, 0.0f, 0.38f }, { -0.05f, 1.25f, 0.03f, 0.28f },
              { -0.42f, -0.02f, 0.05f, 0.34f }, { 0.45f, 0.0f, 0.0f, 0.32f }, { 0.28f, 0.7f, 0.08f, 0.26f } },
            // 3: two big humps with a deep dip between
            { { 0.0f, -0.05f, 0.0f, 0.34f }, { -0.62f, 0.18f, 0.0f, 0.5f }, { 0.64f, 0.12f, 0.0f, 0.48f }, { -1.05f, -0.05f, 0.0f, 0.28f },
              { 1.08f, -0.06f, 0.0f, 0.26f }, { 0.7f, 0.55f, 0.0f, 0.3f }, { -0.62f, 0.62f, 0.05f, 0.32f } },
        };
        for (int t = 0; t < 4; t++)
        {
            m_MorphTargets[t].clear();
            for (int i = 0; i <= kCloudRings; i++)
                for (int j = 0; j <= kCloudSegs; j++)
                {
                    const float theta = XM_PI * i / kCloudRings, phi = XM_2PI * j / kCloudSegs;
                    const F3 d(sinf(theta) * cosf(phi), cosf(theta), sinf(theta) * sinf(phi));
                    float sum = 0.0f;
                    for (const Puff& b : shapes[t])
                    {
                        const F3 c(b.x, b.y, b.z);
                        const float dc = Dot(d, c), disc = dc * dc - Dot(c, c) + b.r * b.r;
                        if (disc <= 0.0f)
                            continue;
                        const float hit = dc + sqrtf(disc);
                        if (hit > 0.0f)
                            sum += powf(hit, 16.0f);
                    }
                    F3 q = d * powf(std::max(sum, 1e-12f), 1.0f / 16.0f);        // soft maximum of the hits
                    q.y = std::max(q.y * 0.85f, -0.22f);                       // a little squashed, flat underneath
                    m_MorphTargets[t].push_back(q);
                }
        }
        // The grid's triangles never change, only its points move: one index buffer, made once, and
        // each frame just the (kCloudRings + 1) x (kCloudSegs + 1) points are uploaded (not 6 per
        // square). Each triangle is wound to face out from the cloud's centre (D3D's front faces are
        // clockwise); the winding is the same for every target and every blend of two (checked for
        // all four shapes), so it is worked out once here from the first.
        const int row = kCloudSegs + 1;
        const std::vector<F3>& p = m_MorphTargets[0];
        std::vector<UINT> idx;
        idx.reserve(kCloudRings * kCloudSegs * 6);
        auto tri = [&](int a, int b, int c)
        {
            if (Dot(Cross(p[b] - p[a], p[c] - p[a]), p[a] + p[b] + p[c]) < 0.0f)
                std::swap(b, c);
            idx.push_back(a); idx.push_back(b); idx.push_back(c);
        };
        for (int i = 0; i < kCloudRings; i++)
            for (int j = 0; j < kCloudSegs; j++)
            {
                const int a = i * row + j, b = (i + 1) * row + j, c = (i + 1) * row + j + 1, d = i * row + j + 1;
                tri(a, b, c);
                tri(a, c, d);
            }
        for (Mesh& m : m_CloudMesh)
        {
            m.capacity = (kCloudRings + 1) * row;
            m.vb = MakeVB(std::vector<VERTEX_3D>(), m.capacity, true);
            m.ib = MakeIB(idx);
            m.count = (UINT)idx.size();
        }
    }

    // ---- water grid: indices fixed, heights and normals uploaded every frame. One triangle strip
    // as in the class Wave sample: each row of squares is a zig-zag between row j and row j + 1,
    // and two repeated indices at the end of a row make degenerate (zero-area) triangles that
    // join it to the next row without drawing anything.
    {
        std::vector<UINT> idx;
        for (int j = 0; j + 1 < kWaterN; j++)
        {
            for (int i = 0; i < kWaterN; i++)
            {
                idx.push_back(j * kWaterN + i);
                idx.push_back((j + 1) * kWaterN + i);
            }
            if (j + 2 == kWaterN)
                break;
            // degenerate polygons
            idx.push_back((j + 1) * kWaterN + kWaterN - 1);
            idx.push_back((j + 1) * kWaterN);
        }
        m_WaterMesh.strip = true;
        m_WaterMesh.ib = MakeIB(idx);
        m_WaterMesh.count = (UINT)idx.size();
        m_WaterMesh.capacity = kWaterN * kWaterN;
        m_WaterMesh.vb = MakeVB(std::vector<VERTEX_3D>(), m_WaterMesh.capacity, true);
    }

    // ---- cloth: every node twice (front, back) so both sides are lit correctly
    for (int k = 0; k < 2; k++)
    {
        std::vector<UINT> idx;
        const UINT back = kBannerW * kBannerH;
        for (int j = 0; j + 1 < kBannerH; j++)
            for (int i = 0; i + 1 < kBannerW; i++)
            {
                const UINT a = j * kBannerW + i, b = a + 1, c = a + kBannerW, d = c + 1;
                const UINT front[6] = { a, b, c, b, d, c };
                const UINT rear[6] = { back + a, back + c, back + b, back + b, back + c, back + d };
                idx.insert(idx.end(), front, front + 6);
                idx.insert(idx.end(), rear, rear + 6);
            }
        m_ClothMesh[k].ib = MakeIB(idx);
        m_ClothMesh[k].count = (UINT)idx.size();
        m_ClothMesh[k].capacity = back * 2;
        m_ClothMesh[k].vb = MakeVB(std::vector<VERTEX_3D>(), m_ClothMesh[k].capacity, true);
    }

    m_Particles.capacity = (kMaxParticles + kMotes + kWisps + 16) * 6;
    m_Particles.vb = MakeVB(std::vector<VERTEX_3D>(), m_Particles.capacity, true);
}

// The four heroes: the game's own models and clips (preloaded by LoadAssets) and their held
// weapons, set up as Player::Init does. Each one's clip timing comes from its clip table: the
// attacks play from a little before the table's start to a little after its end.
void TitleStage::LoadHero()
{
    for (int h = 0; h < kHeroCount; h++)
    {
        const CharacterDef& ch = CharacterTable()[h];
        AnimationModel* model = new AnimationModel(this);   // not a component: TitleStage draws it itself
        model->Init();
        if (ch.hair)
            model->SetHair(HairSetup());        // long hair swings
        model->Load(ch.model);
        model->SetRootPitch(ch.rootPitch);      // the Mage's rig lies down: stand it up
        model->SetHairSwing(ch.hairSwing);
        model->SetTargetHeight(ch.height);
        for (int k = 0; k < kHeroClipCount; k++)
        {
            model->LoadAnimation(ch.clips[kClipSource[k]].file, kClipName[k]);
            model->SetLoop(kClipName[k], k == kIdle || k == kWalk);
        }
        m_Heroes[h] = model;
        if (const char* file = WeaponMeshTable()[(int)kHeroWeapon[h]].file)
        {
            m_Weapons[h] = new ModelRenderer(this);
            m_Weapons[h]->Load(file, false);
        }
        const ClipFile& slash = ch.clips[ClipAttack1];
        const ClipFile& flourish = ch.clips[ClipAttack3];
        HeroTiming& t = m_Timing[h];
        t.slashFrom = std::max(0.0f, slash.start - kWindUp);
        t.slashHit = slash.hit;
        t.slashEnd = slash.end + kFollowThrough;
        t.flourishFrom = std::max(0.0f, flourish.start - kWindUp);
        t.flourishHit = flourish.hit;
        t.flourishEnd = flourish.end + kFollowThrough;
        t.walkSpeed = std::max(0.1f, ch.runClipSpeed);
    }
}

void TitleStage::SetupSimulations()
{
    // the banners: pinned along the top, hanging down the wall. Cloth pins its first column, so
    // "right" points down the banner and "down" across it.
    for (int k = 0; k < 2; k++)
        m_Banner[k].Build(F3(kBannerX[k] - kBannerSpacing * (kBannerH - 1) * 0.5f, kBannerTop, kBannerZ),
                          F3(0.0f, -1.0f, 0.0f), F3(1.0f, 0.0f, 0.0f), kBannerW, kBannerH, kBannerSpacing, 0.015f);     // heavy cloth

    // the chain: a pinned top, five light links and the heavy lantern at the end
    // the spider's silk: light and stretchy, so it bounces (period about 0.8 s)
    m_SpiderThread.springCoefficient = 30.0f;
    m_SpiderThread.attCoefficient = 0.4f;
    m_SpiderThread.Build(kSpiderTop, kSpiderUp, 0.5f);

    m_Chain.Build(kAnchor, kChainNodes, 0.12f, 0.05f, 0.6f);

    // the diamonds' and chunks' world: the hall's floor and walls, the spring's bowl, and what stands in the way
    m_Balls.groundHeight = GroundHeight;
    m_Balls.inWater = OverPool;
    m_Balls.waterLevel = kWaterY;
    m_Balls.boxBounds = true;
    m_Balls.boxMinX = -kHallX + kWallHalf;
    m_Balls.boxMaxX = kHallX - kWallHalf;
    m_Balls.boxMinZ = kHallFront + 0.1f;
    m_Balls.boxMaxZ = kHallBack - kWallHalf;
    m_Balls.rocks.clear();
    for (int k = 0; k < 14; k++)                // the rim stones (as built in BuildMovingMeshes)
    {
        const float a = XM_2PI * k / 14.0f + 0.2f * Hash01(k, 2, 8);
        const float size = 0.09f + 0.05f * Hash01(k, 3, 8);
        m_Balls.rocks.push_back({ F3(kPool.x + cosf(a) * (kPoolR + 0.04f), kFloorY, kPool.z + sinf(a) * (kPoolR + 0.04f)), size });
    }
    for (const auto& s : kSmallOre)         // the small diamond ore rocks round the big one
        m_Balls.rocks.push_back({ F3(s.x, s.size * 0.35f, s.z), s.size * 0.9f });
    m_Balls.pillars =
    {
        { kOre.x, kOre.z, 0.45f, 0.62f },               // the ore (its stump and the diamond cluster)
        { kBrazier.x, kBrazier.z, 0.32f, 0.85f },
        { kHeroEnd.x, kHeroEnd.z, 0.2f, 1.0f },         // the hero (standing there once the diamonds fly)
        { -1.7f, 3.35f, 0.5f, 4.0f }, { 1.7f, 3.35f, 0.5f, 4.0f }, { -4.35f, -3.4f, 0.5f, 4.0f }, { 4.35f, -3.4f, 0.5f, 4.0f },
        { -4.15f, 2.7f, 0.45f, 1.0f }, { -3.2f, 3.35f, 0.5f, 0.9f }, { 4.0f, 3.1f, 0.55f, 1.07f },
        { 4.25f, -0.6f, 0.5f, 1.0f }, { 3.95f, 1.5f, 0.4f, 0.5f },
        { -0.95f, 2.45f, 0.3f, 0.45f }, { 0.95f, 2.5f, 0.25f, 0.3f },
    };

    // the spring's surface
    m_Pool.Init(kWaterN, (kPoolR + 0.1f) * 2.0f, kPool.x, kPool.z, kPoolR - 0.06f);
}

void TitleStage::Uninit()
{
    auto release = [](auto*& p) { if (p) { p->Release(); p = nullptr; } };
    Mesh* meshes[] = { &m_Static, &m_Brazier, &m_Box, &m_Gem, &m_OreRocks, &m_OreShell, &m_OreShellGems, &m_OreSmallGems, &m_OreCore, &m_Chunk[0], &m_Chunk[1], &m_Chunk[2], &m_Lantern, &m_LanternGlass, &m_Spider, &m_SpiderEyes, &m_Beam[0], &m_Beam[1],
                       &m_Crystal, &m_WaterMesh, &m_ClothMesh[0], &m_ClothMesh[1], &m_Particles, &m_Sky,
                       &m_CloudMesh[0], &m_CloudMesh[1], &m_CloudMesh[2], &m_CloudMesh[3] };
    for (Mesh* m : meshes)
    {
        release(m->vb);
        release(m->ib);
    }
    release(m_EnvPanorama[0]);
    release(m_EnvPanorama[1]);
    release(m_BannerTex[0]);
    release(m_BannerTex[1]);
    release(m_DotTex);
    release(m_SkyTex[0]);
    release(m_SkyTex[1]);
    release(m_LitVS);
    release(m_LitLayout);
    release(m_LitPS);
    release(m_EnvPS);
    release(m_CharacterPS);
    release(m_FlatPS);
    release(m_OutlineVS);
    release(m_StaticOutlineVS);
    release(m_CharacterBuffer);
    release(m_CullFront);
    release(m_NoCull);
    release(m_UnlitVS);
    release(m_UnlitLayout);
    release(m_UnlitPS);
    release(m_InstVS);
    release(m_InstLayout);
    release(m_KitInstVB);
    release(m_BallInstVB);

    for (ModelRenderer*& m : m_Kit)
    {
        delete m;                   // the meshes stay in ModelRenderer's pool
        m = nullptr;
    }
    m_Kit.clear();
    for (int h = 0; h < kHeroCount; h++)
    {
        delete m_Weapons[h];
        m_Weapons[h] = nullptr;
        if (m_Heroes[h])
        {
            m_Heroes[h]->Uninit();
            delete m_Heroes[h];
            m_Heroes[h] = nullptr;
        }
    }
    m_Hero = nullptr;
    m_Sword = nullptr;

    ShadowMap::SetStaticCaster(nullptr);    // before this object goes (frees the saved copies)
    Lighting::GetSettings() = m_SavedLighting;
    ShadowMap::GetSettings() = m_SavedShadow;
    PostFX::GetSettings() = m_SavedPost;
    ApplyOptions();         // keep what was changed in Options on the title (brightness, quality, shadows)
}

// ============================================================================================
// Update
// ============================================================================================

void TitleStage::Update()
{
    m_Clock += kDt;
    m_Time += kDt;
    if (m_Time >= kLoopTime)
        ResetLoop();            // the screen is black at this moment (Title fades out and in)

    // the draft from the window: a slow swell with quicker flurries, blowing into the hall (-z)
    const float gust = 1.3f + 0.6f * sinf(m_Clock * 0.6f) + 0.35f * sinf(m_Clock * 1.9f + 1.0f) + 0.2f * sinf(m_Clock * 4.3f);
    m_Wind = F3(0.35f * sinf(m_Clock * 0.45f), 0.0f, -gust);

    UpdateMouse();              // a dragged point is placed before the physics step
    UpdateHero(kDt);
    UpdateOre(kDt);
    UpdateBalls(kDt);
    UpdateCloth(kDt);
    UpdateWater(kDt);
    UpdateParticles(kDt);

    m_Flash *= expf(-6.0f * kDt);
    AddLights();
}

// Crossfade from what is playing to clip, starting from seconds into its file, over blendTime
void TitleStage::PlayClip(int clip, float from, float blendTime)
{
    m_ClipA = m_ClipB;
    m_ClipTimeA = m_ClipTimeB;
    m_ClipRateA = m_ClipRateB;
    m_ClipB = clip;
    m_ClipTimeB = from;
    m_ClipRateB = 1.0f;
    m_ClipBlend = blendTime > 0.0f ? 0.0f : 1.0f;
    m_ClipBlendRate = blendTime > 0.0f ? 1.0f / blendTime : 1.0f;
}

// The hero's timeline: wait in the corridor, walk in along the Bezier path (the walk clip
// plays at the speed the feet move), strike the ore, turn to the camera, raise the sword
void TitleStage::UpdateHero(float dt)
{
    const float walkEnd = kWalkStart + kWalkTime;
    const HeroTiming& tm = m_Timing[std::max(0, m_HeroIndex)];
    const float slashEnd = kSlashStart + (tm.slashEnd - tm.slashFrom);
    const float flourishEnd = kFlourishStart + (tm.flourishEnd - tm.flourishFrom);
    auto beat = [this](int stage, float at) { if (m_Stage < stage && m_Time >= at) { m_Stage = stage; return true; } return false; };

    if (beat(1, kWalkStart))
        PlayClip(kWalk, 0.0f, 0.25f);
    if (beat(2, walkEnd - 0.15f))
        PlayClip(kIdle, 0.0f, 0.35f);
    if (beat(3, kSlashStart))
    {
        PlayClip(kSlash, tm.slashFrom, 0.15f);
        Sfx::Play(SfxId::SwingHeavy, 0.5f);
    }
    if (beat(4, slashEnd))
        PlayClip(kIdle, 0.0f, 0.4f);
    if (beat(5, kTurnStart))
    {
        PlayClip(kWalk, 0.0f, 0.2f);            // stepping round on the spot
        m_ClipRateB = 0.7f;
    }
    if (beat(6, kTurnStart + kTurnTime))
        PlayClip(kIdle, 0.0f, 0.3f);
    if (beat(7, kFlourishStart))
    {
        PlayClip(kFlourish, tm.flourishFrom, 0.15f);
        Sfx::Play(SfxId::Swing, 0.45f);
    }
    if (beat(8, flourishEnd))
        PlayClip(kIdle, 0.0f, 0.45f);

    // walking: distance along the path from a trapezoid speed profile; the arc-length table turns
    // distance into a point, so the hero moves at exactly the speed chosen
    if (m_Time >= kWalkStart && m_Time <= walkEnd + dt)
    {
        const float prev = m_PathS;
        m_PathS = Trapezoid(m_Time - kWalkStart, kWalkTime, 0.6f, m_Path.Length());
        m_HeroPos = m_Path.At(m_PathS);
        const F3 t = m_Path.Tangent(m_PathS);
        m_HeroYaw = atan2f(t.x, t.z);
        if (m_ClipB == kWalk)
            m_ClipRateB = std::max(0.35f, (m_PathS - prev) / dt / tm.walkSpeed);   // no foot sliding
    }
    // turning round to face the camera (yaw 0 = facing the ore, +z; pi = facing -z)
    if (m_Time >= kTurnStart)
        m_HeroYaw = XM_PI * Curves::SmoothStep((m_Time - kTurnStart) / kTurnTime);

    // the strike lands: the ore shatters. The shell breaks into chunks that fly and tumble, diamonds
    // burst out, and the diamond cluster inside springs up out of the stump.
    if (!m_Broken && m_ClipB == kSlash && m_ClipTimeB >= tm.slashHit)
    {
        m_Broken = true;
        m_CoreScale = 0.25f;
        m_CoreVel = 7.0f;                       // knocked up; its spring overshoots and settles
        m_Flash = 1.0f;
        Sfx::Play(SfxId::HitCrit, 0.55f);
        Sfx::Play(SfxId::Mine, 0.6f, 0.05f, 0.8f);
        Sfx::Play(SfxId::Break, 0.45f, 0.1f, 0.9f);
        const F3 centre = kOre + F3(0.0f, 0.45f, 0.0f), top = kOre + F3(0.0f, 0.95f, 0.0f);
        Burst(centre, 36, 0.6f, 2.4f, 1.4f, 0.8f, 0.92f, 1.0f, 1.0f, 0.08f, 0.0f, 0.9f, 2.0f, true);    // diamond glints
        Burst(centre, 26, 0.3f, 1.2f, 0.5f, 0.5f, 0.47f, 0.45f, 0.6f, 0.22f, 0.6f, 1.4f, -0.2f, false);  // rock dust
        auto spin = [](Ball& b)
        {
            b.q[0] = Rand(-1.0f, 1.0f); b.q[1] = Rand(-1.0f, 1.0f); b.q[2] = Rand(-1.0f, 1.0f); b.q[3] = 1.0f;
            const float n = sqrtf(b.q[0] * b.q[0] + b.q[1] * b.q[1] + b.q[2] * b.q[2] + 1.0f);
            for (float& q : b.q)
                q /= n;
        };
        // the shell's chunks: they start just outside the ore's collision cylinder and fly outward
        const int chunks = 12;
        for (int k = 0; k < chunks; k++)
        {
            const float a = -2.5f + 5.0f * (k + Rand(0.1f, 0.9f)) / chunks;  // spread round the front
            const F3 dir(sinf(a), 0.0f, -cosf(a));
            Ball b;
            b.radius = Rand(0.09f, 0.15f);
            b.pos = kOre + dir * 0.52f + F3(0.0f, Rand(0.3f, 0.8f), 0.0f);
            b.vel = dir * Rand(1.4f, 2.8f) + F3(0.0f, Rand(2.0f, 3.4f), 0.0f);
            b.kind = kChunkKind;
            b.mass = kGem[kChunkKind].density * b.radius * b.radius * b.radius * 1000.0f;
            spin(b);
            m_Balls.balls.push_back(b);
        }
        // diamonds leap out of the top: mostly toward the hero's side, a few at the spring
        for (int k = 0; k < 20; k++)
        {
            const int kind = kDiamondKind;
            Ball b;
            b.radius = Rand(0.06f, 0.1f);
            b.pos = top + F3(Rand(-0.25f, 0.25f), b.radius + Rand(0.0f, 0.2f), Rand(-0.12f, 0.12f));
            F3 dir;
            float speed;
            if (k % 6 == 5)
            {
                dir = Normalize(F3(kPool.x - top.x, 0.0f, kPool.z - top.z));
                speed = Rand(1.9f, 2.4f);
            }
            else
            {
                const float a = Rand(-2.4f, 2.4f);                  // round from -z
                dir = F3(sinf(a), 0.0f, -cosf(a));
                speed = Rand(0.5f, 2.3f);
            }
            b.vel = dir * speed + F3(0.0f, Rand(3.2f, 4.6f), 0.0f);
            b.mass = kGem[kind].density * b.radius * b.radius * b.radius * 1000.0f;   // m = density x r^3
            b.kind = kind;
            spin(b);
            m_Balls.balls.push_back(b);
        }
    }

    // the flourish: a trail of sparkles off the blade, a burst at its peak
    if (m_ClipB == kFlourish && m_ClipTimeB > tm.flourishHit - 0.35f && m_ClipTimeB < tm.flourishHit + 0.3f)
    {
        XMMATRIX sword;
        if (SwordMatrix(sword))
        {
            m_NextTrail -= dt;
            const F3 tip = F(XMVector3TransformCoord(XMVectorSet(0.0f, 0.95f, 0.0f, 1.0f), sword));
            const F3 mid = F(XMVector3TransformCoord(XMVectorSet(0.0f, 0.55f, 0.0f, 1.0f), sword));
            for (int k = 0; k < 4 && (int)m_Parts.size() < kMaxParticles; k++)
            {
                Particle p;
                p.pos = Lerp(mid, tip, Rand(0.0f, 1.0f));
                p.vel = F3(Rand(-0.2f, 0.2f), Rand(-0.1f, 0.3f), Rand(-0.2f, 0.2f));
                p.maxLife = p.life = Rand(0.35f, 0.6f);
                p.size0 = 0.07f;
                p.size1 = 0.0f;
                p.drag = 2.0f;
                p.r = 0.75f; p.g = 0.9f; p.b = 1.0f; p.a = 1.0f;
                p.additive = true;
                m_Parts.push_back(p);
            }
            if (m_ClipTimeB >= tm.flourishHit && m_ClipTimeB - dt < tm.flourishHit)
            {
                Burst(tip, 30, 0.5f, 2.0f, 0.5f, 0.8f, 0.92f, 1.0f, 1.0f, 0.1f, 0.0f, 0.8f, 0.5f, true);
                m_Flash = 0.7f;
            }
        }
    }

    // advance the clips and the crossfade
    m_ClipTimeA += dt * m_ClipRateA;
    m_ClipTimeB += dt * m_ClipRateB;
    m_ClipBlend = std::min(1.0f, m_ClipBlend + dt * m_ClipBlendRate);
    if (m_Hero)
    {
        const float blend = m_ClipBlend * m_ClipBlend * (3.0f - 2.0f * m_ClipBlend);     // eased
        m_Hero->SetHairWorld(HeroMatrix());     // so the hair feels the hero walk and turn
        m_Hero->Update(kClipName[m_ClipA], m_ClipTimeA * 60.0f, kClipName[m_ClipB], m_ClipTimeB * 60.0f, blend);
        m_IdlePose = (m_ClipA == kIdle ? 1.0f - blend : 0.0f) + (m_ClipB == kIdle ? blend : 0.0f);
    }
    m_Balls.pillars[2].x = m_HeroPos.x;         // the diamonds bounce off the hero where it stands
    m_Balls.pillars[2].z = m_HeroPos.z;
}

// The diamond cluster: once the ore breaks it springs up out of the stump on a damped spring
// (scale toward 1: overshoots, wobbles and settles), then glitters. Before the break the diamond
// points on the rock catch the light now and then.
void TitleStage::UpdateOre(float dt)
{
    if (!m_Broken)
    {
        if (Rand(0.0f, 1.0f) < 0.06f && (int)m_Parts.size() < kMaxParticles)
        {
            Particle p;
            const float a = XM_PI + Rand(-1.8f, 1.8f);
            p.pos = kOre + F3(sinf(a) * 0.45f, Rand(0.45f, 0.85f), cosf(a) * 0.4f);
            p.vel = F3();
            p.maxLife = p.life = Rand(0.25f, 0.45f);
            p.size0 = 0.09f;
            p.size1 = 0.0f;
            p.r = 0.85f; p.g = 0.95f; p.b = 1.0f; p.a = 1.0f;
            p.additive = true;
            m_Parts.push_back(p);
        }
        return;
    }
    const float k = 90.0f, c = 7.0f;
    const int sub = 4;
    for (int s = 0; s < sub; s++)
    {
        const float h = dt / sub;
        m_CoreVel += (k * (1.0f - m_CoreScale) - c * m_CoreVel) * h;
        m_CoreScale += m_CoreVel * h;
    }
    // white-blue glitter rising off the diamonds
    if (Rand(0.0f, 1.0f) < 0.35f && (int)m_Parts.size() < kMaxParticles)
    {
        Particle p;
        p.pos = kOre + F3(Rand(-0.25f, 0.25f), Rand(0.3f, 0.9f), Rand(-0.2f, 0.2f));
        p.vel = F3(Rand(-0.05f, 0.05f), Rand(0.2f, 0.45f), Rand(-0.05f, 0.05f));
        p.maxLife = p.life = Rand(0.8f, 1.4f);
        p.size0 = 0.05f;
        p.size1 = 0.0f;
        p.r = 0.8f; p.g = 0.93f; p.b = 1.0f; p.a = 1.0f;
        p.additive = true;
        m_Parts.push_back(p);
    }
}

XMMATRIX TitleStage::OreCoreMatrix() const
{
    // a slow turn, and the spring's scale (it never goes below 0: the overshoot is upward)
    const float s = std::max(0.0f, m_CoreScale);
    return XMMatrixScaling(s, s, s) * XMMatrixRotationY(0.3f + 0.25f * m_Clock) * XMMatrixTranslation(kOre.x, 0.2f, kOre.z);
}

void TitleStage::UpdateBalls(float dt)
{
    m_Events.clear();
    m_Balls.Step(dt, m_Events);
    for (const BallEvent& e : m_Events)
    {
        if (e.type == BallEvent::Impact)
        {
            // diamonds and stones knocking together: a little starburst of sparkles and a clink
            const int count = std::min(12, 3 + (int)(e.strength * 3.0f));
            Burst(e.pos, count, 0.4f, 0.6f + e.strength * 0.5f, 0.6f, 0.82f, 0.94f, 1.0f, 1.0f, 0.06f, 0.0f, 0.45f, 2.0f, true);
            Sfx::Play(SfxId::Mine, std::min(0.3f, 0.06f * e.strength), 0.25f, 1.9f);
        }
        else
        {
            // a splash: drops thrown up, ripples spreading from the point
            const float s = std::min(e.strength, 4.0f);
            Burst(e.pos, 10 + (int)(s * 6.0f), 0.4f, 1.0f + s * 0.25f, 1.6f + s * 0.4f, 0.6f, 0.95f, 1.0f, 0.85f, 0.06f, 0.035f,
                  0.9f, 9.8f, false);
            Burst(e.pos + F3(0.0f, 0.03f, 0.0f), 6, 0.1f, 0.4f, 0.1f, 0.5f, 1.0f, 1.0f, 0.5f, 0.2f, 0.6f, 0.5f, 0.0f, true);
            m_Pool.Disturb(e.pos.x, e.pos.z, 0.2f, 0.035f * s);
        }
    }
}

// ---- Mouse: grab and drag the springs and the cloth
// The cursor makes a ray from the eye (the inverse of view x projection). Every point that can be
// held (the banners' free particles, the chain's points with the lantern, the spider) is
// projected to the screen; the nearest one within kGrabPixels of the cursor is the one a click
// grabs. While the button is held the point follows the ray at the depth it was grabbed at, with
// onDrag set, as in the class samples: the physics leaves it alone and its springs pull the rest.
// Let go, and the springs swing it back. A click on the spring's water makes ripples.
namespace
{
    const float kGrabPixels = 34.0f;
    const float kGrabSpeed = 0.15f;                 // how far a dragged point may move in one frame (m)
    const F3    kLanternLook(0.0f, -0.27f, 0.0f);   // the lantern's body below its chain point
    const F3    kSpiderLook(0.0f, -0.2f, 0.0f);     // the spider's body below its thread
}

F3* TitleStage::GrabPoint(int kind, int a, int b)
{
    switch (kind)
    {
    case kGrabCloth: return &m_Banner[a].particle[b].position;
    case kGrabChain: return &m_Chain.spring[a].position;
    case kGrabSpider: return &m_SpiderThread.ball.position;
    default: return nullptr;
    }
}

bool* TitleStage::GrabFlag(int kind, int a, int b)
{
    switch (kind)
    {
    case kGrabCloth: return &m_Banner[a].particle[b].onDrag;
    case kGrabChain: return &m_Chain.spring[a].onDrag;
    case kGrabSpider: return &m_SpiderThread.ball.onDrag;
    default: return nullptr;
    }
}

void TitleStage::ReleaseGrab()
{
    if (bool* flag = GrabFlag(m_GrabKind, m_GrabA, m_GrabB))
        *flag = false;
    m_GrabKind = kGrabNone;
}

bool TitleStage::GrabHint(float& x, float& y, bool& dragging) const
{
    dragging = m_GrabKind != kGrabNone;
    if (!dragging && m_HoverKind == kGrabNone)
        return false;
    x = m_HoverScreen.x;
    y = m_HoverScreen.y;
    return true;
}

void TitleStage::UpdateMouse()
{
    m_HoverKind = kGrabNone;
    if (m_MouseOff || !m_HaveCamera || !Input::MouseInside())
    {
        ReleaseGrab();
        return;
    }
    const float W = (float)SCREEN_WIDTH, H = (float)SCREEN_HEIGHT;
    const float mx = (float)Input::GetMouseX(), my = (float)Input::GetMouseY();

    // the ray under the cursor: the near and far points of that pixel, back through view x projection
    const XMMATRIX vp = XMLoadFloat4x4(&m_ViewProj);
    const XMMATRIX inv = XMMatrixInverse(nullptr, vp);
    const float nx = mx / W * 2.0f - 1.0f, ny = 1.0f - my / H * 2.0f;
    const F3 rayFrom = F(XMVector3TransformCoord(XMVectorSet(nx, ny, 0.0f, 1.0f), inv));
    const F3 rayTo = F(XMVector3TransformCoord(XMVectorSet(nx, ny, 1.0f, 1.0f), inv));
    const F3 ray = Normalize(rayTo - rayFrom);

    auto toScreen = [&](const F3& p, XMFLOAT2& out)
    {
        const XMVECTOR c = XMVector4Transform(XMVectorSet(p.x, p.y, p.z, 1.0f), vp);
        const float w = XMVectorGetW(c);
        if (w <= 0.1f)
            return false;
        out.x = (XMVectorGetX(c) / w * 0.5f + 0.5f) * W;
        out.y = (0.5f - XMVectorGetY(c) / w * 0.5f) * H;
        return true;
    };

    // ---- holding something: it follows the cursor
    if (m_GrabKind != kGrabNone)
    {
        if (!Input::GetKeyPress(VK_LBUTTON))
        {
            ReleaseGrab();          // let go: the springs take over
            return;
        }
        F3 target = rayFrom + ray * m_GrabDepth - m_GrabOffset;
        // keep it within reach of what holds it up, out of the wall and above the floor
        F3 holder, limitFrom;
        float reach = 0.0f;
        if (m_GrabKind == kGrabCloth)
        {
            const int i = m_GrabB % kBannerW, j = m_GrabB / kBannerW;
            holder = m_Banner[m_GrabA].P(0, j);
            reach = kBannerSpacing * i * 1.15f + 0.05f;
            target.z = std::min(target.z, kBannerZ + 0.06f);
        }
        else if (m_GrabKind == kGrabChain)
        {
            holder = m_Chain.spring[0].position;
            reach = m_Chain.springLength * m_GrabA * 1.05f;
        }
        else
        {
            holder = m_SpiderThread.spring.position;
            reach = m_SpiderThread.springLength + 1.2f;
        }
        const F3 d = target - holder;
        const float len = Length(d);
        if (len > reach && len > 1e-4f)
            target = holder + d * (reach / len);
        target.y = std::max(target.y, 0.08f);
        // follow the cursor at up to kGrabSpeed per frame: a sudden jump of the mouse would
        // otherwise stretch the springs in one step and fling the cloth
        F3& point = *GrabPoint(m_GrabKind, m_GrabA, m_GrabB);
        F3 move = target - point;
        const float step = Length(move);
        if (step > kGrabSpeed)
            move *= kGrabSpeed / step;
        point += move;
        toScreen(point + m_GrabOffset, m_HoverScreen);
        return;
    }
    if (m_MouseNoGrab)
        return;

    // ---- the nearest thing to grab under the cursor
    float best = kGrabPixels;
    auto consider = [&](int kind, int a, int b, const F3& look)
    {
        XMFLOAT2 s;
        if (!toScreen(look, s))
            return;
        const float dist = sqrtf((s.x - mx) * (s.x - mx) + (s.y - my) * (s.y - my));
        if (dist < best)
        {
            best = dist;
            m_HoverKind = kind;
            m_HoverA = a;
            m_HoverB = b;
            m_HoverScreen = s;
        }
    };
    for (int k = 0; k < 2; k++)
        for (int p = 0; p < (int)m_Banner[k].particle.size(); p++)
            if (!m_Banner[k].particle[p].onLock)
                consider(kGrabCloth, k, p, m_Banner[k].particle[p].position);
    const int last = (int)m_Chain.spring.size() - 1;
    for (int i = 1; i <= last; i++)
        consider(kGrabChain, i, 0, m_Chain.spring[i].position + (i == last ? kLanternLook : F3()));
    consider(kGrabSpider, 0, 0, m_SpiderThread.ball.position + kSpiderLook);

    if (!Input::GetKeyTrigger(VK_LBUTTON))
        return;
    if (m_HoverKind != kGrabNone)
    {
        // grab it: remember how deep along the ray it is and where on it the cursor took hold
        m_GrabKind = m_HoverKind;
        m_GrabA = m_HoverA;
        m_GrabB = m_HoverB;
        const F3 p = *GrabPoint(m_GrabKind, m_GrabA, m_GrabB);
        const F3 look = p + (m_GrabKind == kGrabSpider ? kSpiderLook : (m_GrabKind == kGrabChain && m_GrabA == last) ? kLanternLook : F3());
        m_GrabDepth = Dot(look - rayFrom, ray);
        m_GrabOffset = rayFrom + ray * m_GrabDepth - p;
        *GrabFlag(m_GrabKind, m_GrabA, m_GrabB) = true;
        Sfx::Play(SfxId::Swing, 0.15f, 0.1f, 1.4f);
        return;
    }

    // no grab: did the click land on the spring's water? (the ray meets the water's plane)
    if (ray.y < -1e-3f)
    {
        const float t = (kWaterY - rayFrom.y) / ray.y;
        const F3 hit = rayFrom + ray * t;
        if (OverPool(hit.x, hit.z))
        {
            m_Pool.Disturb(hit.x, hit.z, 0.15f, 0.03f);
            Burst(hit + F3(0.0f, 0.02f, 0.0f), 10, 0.3f, 1.0f, 1.4f, 0.6f, 0.95f, 1.0f, 0.85f, 0.05f, 0.03f, 0.8f, 9.8f, false);
        }
    }
}

void TitleStage::UpdateCloth(float dt)
{
    for (int k = 0; k < 2; k++)
    {
        // each banner feels the draft a little differently
        const F3 wind = (m_Wind * (k == 0 ? 1.0f : 0.85f) + F3(0.0f, 0.0f, -0.25f * sinf(m_Clock * 1.3f + k * 2.0f))) * 0.3f;
        m_Banner[k].Step(dt, wind * kWindForce);
        // the wall behind: the cloth cannot pass through it
        for (Cloth::Particle& p : m_Banner[k].particle)
            if (!p.onLock && p.position.z > kBannerZ + 0.06f)
            {
                p.position.z = kBannerZ + 0.06f;
                p.velocity.z = std::min(p.velocity.z, 0.0f);
            }
    }

    // the lantern catches a little of the draft too: a sideways push that swells and fades
    const F3 push(0.08f * sinf(m_Clock * 0.8f), 0.0f, m_Wind.z * 0.05f);
    m_Chain.Step(dt, push);

    // the spider lets out silk (the spring's natural length grows), stops and bounces; later it
    // reels the silk back in. The draft sways it a little.
    const bool down = m_Time >= kSpiderDrop && m_Time < kSpiderClimb;
    float& silk = m_SpiderThread.springLength;
    silk = down ? std::min(kSpiderDown, silk + kSpiderLetOut * dt) : std::max(kSpiderUp, silk - kSpiderReelIn * dt);
    m_SpiderThread.Step(dt, F3(m_Wind.x * 0.03f, 0.0f, m_Wind.z * 0.02f));
}

void TitleStage::UpdateWater(float dt)
{
    // the spring wells up: now and then the surface bulges from below, so it is never still
    m_NextDrip -= dt;
    if (m_NextDrip <= 0.0f)
    {
        m_NextDrip = Rand(0.5f, 1.3f);
        const float a = Rand(0.0f, XM_2PI), r = Rand(0.0f, kPoolR - 0.3f);
        m_Pool.Disturb(kPool.x + cosf(a) * r, kPool.z + sinf(a) * r, 0.12f, Rand(-0.02f, 0.015f));
    }
    // two half steps per update keep the waves smooth
    m_Pool.Step(dt * 0.5f);
    m_Pool.Step(dt * 0.5f);
}

void TitleStage::Burst(const F3& pos, int count, float speedMin, float speedMax, float up, float r, float g, float b, float a,
                       float size0, float size1, float life, float gravity, bool additive)
{
    for (int k = 0; k < count && (int)m_Parts.size() < kMaxParticles; k++)
    {
        const float yaw = Rand(0.0f, XM_2PI), pitch = Rand(-0.3f, 1.2f), speed = Rand(speedMin, speedMax);
        Particle p;
        p.pos = pos;
        p.vel = F3(cosf(yaw) * cosf(pitch), sinf(pitch), sinf(yaw) * cosf(pitch)) * speed + F3(0.0f, up * Rand(0.5f, 1.0f), 0.0f);
        p.maxLife = p.life = life * Rand(0.7f, 1.2f);
        p.size0 = size0;
        p.size1 = size1;
        p.gravity = gravity;
        p.drag = additive ? 1.5f : 0.6f;
        p.r = r; p.g = g; p.b = b; p.a = a;
        p.additive = additive;
        m_Parts.push_back(p);
    }
}

namespace
{
    // A torch's flame in the world: the kit torch's head (kit units), through its placement
    F3 TorchFlame(const XMFLOAT4X4& world)
    {
        return F(XMVector3TransformCoord(XMVectorSet(0.0f, 0.72f, 0.4f, 1.0f), XMLoadFloat4x4(&world)));
    }
}

void TitleStage::UpdateParticles(float dt)
{
    auto spawn = [this](const F3& pos, const F3& vel, float life, float s0, float s1, float r, float g, float b, float a,
                        float gravity, float drag, bool additive)
    {
        if ((int)m_Parts.size() >= kMaxParticles)
            return;
        Particle p;
        p.pos = pos;
        p.vel = vel;
        p.maxLife = p.life = life;
        p.size0 = s0;
        p.size1 = s1;
        p.r = r; p.g = g; p.b = b; p.a = a;
        p.gravity = gravity;
        p.drag = drag;
        p.additive = additive;
        m_Parts.push_back(p);
    };

    // flames: every torch and the brazier, licking upward (additive); smoke above them (alpha)
    for (const KitPiece& t : m_Torches)
    {
        const F3 f = TorchFlame(t.world);
        spawn(f + F3(Rand(-0.03f, 0.03f), 0.0f, Rand(-0.03f, 0.03f)), F3(Rand(-0.05f, 0.05f), Rand(0.35f, 0.6f), Rand(-0.05f, 0.05f)),
              Rand(0.25f, 0.4f), 0.075f, 0.01f, 1.0f, Rand(0.45f, 0.65f), 0.18f, 1.0f, -0.5f, 1.0f, true);
        if (Rand(0.0f, 1.0f) < 0.12f)
            spawn(f + F3(0.0f, 0.12f, 0.0f), F3(Rand(-0.04f, 0.04f), Rand(0.2f, 0.35f), Rand(-0.04f, 0.04f)),
                  Rand(1.2f, 1.8f), 0.05f, 0.22f, 0.12f, 0.11f, 0.11f, 0.28f, -0.05f, 0.4f, false);
    }
    const F3 fire(kBrazier.x, 0.84f, kBrazier.z);
    for (int k = 0; k < 3; k++)
        spawn(fire + F3(Rand(-0.16f, 0.16f), 0.0f, Rand(-0.16f, 0.16f)), F3(Rand(-0.08f, 0.08f), Rand(0.55f, 0.9f), Rand(-0.08f, 0.08f)),
              Rand(0.3f, 0.5f), 0.13f, 0.02f, 1.0f, Rand(0.4f, 0.6f), 0.15f, 1.0f, -0.6f, 1.0f, true);
    if (Rand(0.0f, 1.0f) < 0.25f)
        spawn(fire + F3(0.0f, 0.35f, 0.0f), F3(Rand(-0.06f, 0.06f), Rand(0.3f, 0.45f), Rand(-0.06f, 0.06f)),
              Rand(1.6f, 2.4f), 0.1f, 0.4f, 0.1f, 0.09f, 0.09f, 0.3f, -0.05f, 0.3f, false);
    // embers: sparks that float up high and wander
    m_EmberTimer -= dt;
    if (m_EmberTimer <= 0.0f)
    {
        m_EmberTimer = Rand(0.04f, 0.12f);
        spawn(fire + F3(Rand(-0.12f, 0.12f), 0.1f, Rand(-0.12f, 0.12f)), F3(Rand(-0.25f, 0.25f), Rand(0.8f, 1.5f), Rand(-0.25f, 0.25f)),
              Rand(1.5f, 2.6f), 0.025f, 0.012f, 1.0f, 0.6f, 0.25f, 1.0f, -0.15f, 0.3f, true);
    }

    // sparkles drifting up off the crystal, in its current colour
    m_SparkleTimer -= dt;
    if (m_SparkleTimer <= 0.0f)
    {
        m_SparkleTimer = 0.06f;
        const F3 c = kCrystalColor;
        const float yaw = Rand(0.0f, XM_2PI), y = Rand(-0.5f, 0.5f);
        spawn(F3(kCrystal.x + cosf(yaw) * 0.45f, kCrystal.y + y, kCrystal.z + sinf(yaw) * 0.45f),
              F3(cosf(yaw) * 0.12f, Rand(0.2f, 0.4f), sinf(yaw) * 0.12f), Rand(0.9f, 1.5f), 0.07f, 0.0f, c.x, c.y, c.z, 1.0f, 0.0f, 0.0f, true);
    }

    for (Particle& p : m_Parts)
    {
        p.life -= dt;
        p.vel.y -= p.gravity * dt;
        p.vel *= expf(-p.drag * dt);
        p.pos += p.vel * dt;
        if (!p.additive && p.gravity > 1.0f && p.pos.y < kWaterY && OverPool(p.pos.x, p.pos.z))
            p.life = 0.0f;                  // drops fall back into the spring
    }
    m_Parts.erase(std::remove_if(m_Parts.begin(), m_Parts.end(), [](const Particle& p) { return p.life <= 0.0f; }), m_Parts.end());
}

void TitleStage::AddLights()
{
    Lighting::SetFocus(0.0f, 0.5f);         // the moon's shadow box is centred on the hall

    // the brazier: the shadow-casting lamp (light 0, cube shadow map)
    const float flicker = 0.9f + 0.06f * sinf(m_Clock * 11.0f) + 0.04f * sinf(m_Clock * 23.0f + 1.0f);
    Lighting::SetLamp(kBrazier.x, kFlameY + 0.1f, kBrazier.z, 5.5f, 0xff8a30, 2.2f * flicker);

    // wall torches, each flickering on its own
    for (size_t k = 0; k < m_Torches.size(); k++)
    {
        const F3 f = TorchFlame(m_Torches[k].world);
        const float fl = 0.88f + 0.08f * sinf(m_Clock * (9.0f + k) + k * 1.7f) + 0.04f * sinf(m_Clock * 21.0f + k);
        Lighting::AddLight(f.x, f.y, f.z, 3.4f, 1.0f, 0.58f, 0.28f, (m_Day ? 1.0f : 1.35f) * fl);   // by day the sun outshines them a little
    }
    // the corridor's glow behind the doorway
    Lighting::AddLight(-6.3f, 1.0f, -1.0f, 3.0f, 1.0f, 0.55f, 0.25f, 1.4f * flicker);
    // the crystal, in its current colour, and the spring lit from below by it
    const F3 c = kCrystalColor;
    Lighting::AddLight(kCrystal.x, kCrystal.y, kCrystal.z, 3.2f, c.x, c.y, c.z, 1.4f);
    Lighting::AddLight(kPool.x, 0.2f, kPool.z, 1.8f, 0.4f, 0.95f, 1.0f, 0.8f);
    // the diamonds' cold glow once the ore is broken, and the strike's flash
    if (m_Broken)
        Lighting::AddLight(kOre.x, 0.8f, kOre.z - 0.3f, 2.4f, 0.72f, 0.9f, 1.0f, 1.3f * std::min(1.0f, std::max(0.0f, m_CoreScale)));
    if (m_Flash > 0.02f)
        Lighting::AddLight(kOre.x, 1.0f, kOre.z - 0.6f, 4.0f, 0.9f, 0.95f, 1.0f, 3.0f * m_Flash);
    // the lantern
    const F3 lantern = m_Chain.spring.back().position + F3(0.0f, -0.27f, 0.0f);
    Lighting::AddLight(lantern.x, lantern.y, lantern.z, 3.0f, 1.0f, 0.7f, 0.38f, 1.3f * flicker);
}

// ============================================================================================
// Drawing
// ============================================================================================

XMMATRIX TitleStage::HeroMatrix() const
{
    return XMMatrixRotationY(m_HeroYaw) * XMMatrixTranslation(m_HeroPos.x, m_HeroPos.y + kFloorY, m_HeroPos.z);
}

// The sword in the right hand, as Player::WeaponMatrix: the grip point to the origin, scaled to
// the table length, turned to sit in the fist, moved into the hand bone's grip spot, the bone's
// animated pose, then the hero's world matrix
bool TitleStage::SwordMatrix(XMMATRIX& out) const
{
    if (!m_Hero || !m_Sword)
        return false;
    const int h = std::max(0, m_HeroIndex);
    const WeaponMeshDef& wm = WeaponMeshTable()[(int)kHeroWeapon[h]];
    const CharacterDef& ch = CharacterTable()[h];
    XMMATRIX socket;
    if (!m_Hero->GetBoneMatrix(ch.rightHand, socket))
        return false;
    // reverse grip (the Rogue's dagger): half a turn at the grip, the blade out of the bottom of the fist
    const XMMATRIX flip = ch.reverseGrip ? XMMatrixRotationX(XM_PI) : XMMatrixIdentity();
    out = XMMatrixTranslation(-wm.grip[0], -wm.grip[1], -wm.grip[2]) * flip *
          XMMatrixScaling(wm.length, wm.length, wm.length) *
          XMMatrixRotationRollPitchYaw(XMConvertToRadians(wm.right[0]), XMConvertToRadians(wm.right[1]), XMConvertToRadians(wm.right[2])) *
          IdleWeaponTurn(ch, m_IdlePose) *       // standing still: the idle clip's hold
          XMMatrixTranslation(ch.rightGrip[0], ch.rightGrip[1], ch.rightGrip[2]) * socket * HeroMatrix();
    return true;
}

// The camera rides a closed Catmull-Rom spline through seven keyframes (and looks at points on a
// second spline). Between updates it is placed by the exact time, so it glides at any frame rate.
void TitleStage::SetCamera()
{
    const float alpha = Manager::GetRenderAlpha();
    const float time = std::max(0.0f, m_Time - kDt * (1.0f - alpha));
    const float u = time / kLoopTime;
    m_Eye = Curves::CatmullRomLoop(m_CamEye, u);
    m_Look = Curves::CatmullRomLoop(m_CamLook, u);
    // a slow breathing sway on top, so the frame is never perfectly still
    m_Eye += F3(0.12f * sinf(m_Clock * 0.5f), 0.06f * sinf(m_Clock * 0.8f), 0.0f);

    const XMMATRIX proj = XMMatrixPerspectiveFovLH(XMConvertToRadians(45.0f), (float)SCREEN_WIDTH / std::max(1, (int)SCREEN_HEIGHT), 0.1f, 100.0f);
    const XMMATRIX view = XMMatrixLookAtLH(V(m_Eye), V(m_Look), XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f));
    Renderer::SetProjectionMatrix(proj);
    Renderer::SetViewMatrix(view);
    Renderer::SetCameraPosition(Vector3(m_Eye.x, m_Eye.y, m_Eye.z));
    XMStoreFloat4x4(&m_ViewProj, view * proj);
    m_HaveCamera = true;

    // billboards face the camera: the view matrix's first two columns are its right and up in the world
    XMFLOAT4X4 v;
    XMStoreFloat4x4(&v, view);
    m_CamRight = XMFLOAT3(v._11, v._21, v._31);
    m_CamUp = XMFLOAT3(v._12, v._22, v._32);
}

void TitleStage::DrawMesh(const Mesh& mesh, const XMMATRIX& world)
{
    if (!mesh.vb || mesh.count == 0)
        return;
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    UINT stride = sizeof(VERTEX_3D), offset = 0;
    ctx->IASetVertexBuffers(0, 1, &mesh.vb, &stride, &offset);
    ctx->IASetPrimitiveTopology(mesh.strip ? D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP : D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    Renderer::SetWorldMatrix(world);
    if (mesh.ib)
    {
        ctx->IASetIndexBuffer(mesh.ib, DXGI_FORMAT_R32_UINT, 0);
        ctx->DrawIndexed(mesh.count, 0, 0);
    }
    else
        ctx->Draw(mesh.count, 0);
}

// The morphing clouds: each cloud holds one target, then blends to the next (smoothstep), round
// and round, on its own timing. The two targets are blended vertex by vertex,
// p = A + (B - A) * weight, then the normals are worked out again from the blended grid (each
// vertex: the sum of its faces' normals) so the shading follows the new shape. The same mesh
// goes into the sun's shadow map, so each cloud's shadow changes shape with it.
// The clouds and the banners for this frame, once: the first shadow pass builds them (they cast
// shadows), Draw only if the shadow passes are off
void TitleStage::UploadShapes()
{
    UploadClouds();
    UploadCloth(0);
    UploadCloth(1);
    m_ShapesUploaded = true;
}

void TitleStage::UploadClouds()
{
    const int row = kCloudSegs + 1;
    const size_t count = m_MorphTargets[0].size();
    std::vector<F3>& p = m_ScratchP;
    std::vector<F3>& n = m_ScratchN;
    p.resize(count);
    n.resize(count);
    for (int k = 0; k < 4; k++)
    {
        Mesh& mesh = m_CloudMesh[k];
        const float phase = m_Clock / kCloudMorphPeriod + k * 1.37f;
        const int index = (int)floorf(phase);
        const std::vector<F3>& A = m_MorphTargets[(index + k) % 4];
        const std::vector<F3>& B = m_MorphTargets[(index + k + 1) % 4];
        const float weight = Curves::SmoothStep(((phase - index) - 0.4f) / 0.6f);
        for (size_t v = 0; v < count; v++)
        {
            p[v] = Lerp(A[v], B[v], weight);
            n[v] = F3();
        }
        // the quads' corners, each triangle wound to face out from the cloud's centre
        auto corner = [row](int i, int j) { return i * row + j; };
        auto faceNormal = [&p](int a, int b, int c)
        {
            F3 f = Cross(p[b] - p[a], p[c] - p[a]);
            return Dot(f, p[a] + p[b] + p[c]) < 0.0f ? -f : f;
        };
        for (int i = 0; i < kCloudRings; i++)
            for (int j = 0; j < kCloudSegs; j++)
            {
                const int a = corner(i, j), b = corner(i + 1, j), c = corner(i + 1, j + 1), d = corner(i, j + 1);
                const F3 f1 = faceNormal(a, b, c), f2 = faceNormal(a, c, d);
                n[a] = n[a] + f1 + f2; n[b] = n[b] + f1; n[c] = n[c] + f1 + f2; n[d] = n[d] + f2;
            }
        // the seam (first and last column are the same directions) and the two poles share normals
        for (int i = 0; i <= kCloudRings; i++)
        {
            const F3 both = n[corner(i, 0)] + n[corner(i, kCloudSegs)];
            n[corner(i, 0)] = n[corner(i, kCloudSegs)] = both;
        }
        for (int i = 0; i <= kCloudRings; i += kCloudRings)
        {
            F3 pole;
            for (int j = 0; j <= kCloudSegs; j++)
                pole = pole + n[corner(i, j)];
            for (int j = 0; j <= kCloudSegs; j++)
                n[corner(i, j)] = pole;
        }

        // one vertex per grid point (the index buffer made in Init joins them into triangles)
        std::vector<VERTEX_3D>& verts = m_ScratchVerts;
        verts.resize(std::min<size_t>(count, mesh.capacity));
        for (size_t v = 0; v < verts.size(); v++)
        {
            VERTEX_3D& q = verts[v];
            q.Position = X3(p[v]);
            q.Normal = X3(Normalize(n[v], p[v]));
            const float grey = 0.86f + 0.14f * Curves::SmoothStep((p[v].y + 0.2f) / 0.35f);      // greyer underneath
            q.Diffuse = Col(grey, grey, grey * 1.03f);
            q.TexCoord = XMFLOAT2(0.5f, 0.5f);
        }
        Upload(mesh.vb, verts);
    }
}

// A banner: positions from the cloth simulation, smooth normals averaged from the faces. The
// texture runs across the banner (u) and down it (v).
void TitleStage::UploadCloth(int banner)
{
    const Cloth& cloth = m_Banner[banner];
    const int count = kBannerW * kBannerH;
    std::vector<F3>& normal = m_ScratchN;
    normal.assign(count, F3());
    for (int j = 0; j + 1 < kBannerH; j++)
        for (int i = 0; i + 1 < kBannerW; i++)
        {
            const int a = j * kBannerW + i, b = a + 1, c = a + kBannerW, d = c + 1;
            const F3& pa = cloth.particle[a].position;
            const F3& pb = cloth.particle[b].position;
            const F3& pc = cloth.particle[c].position;
            const F3& pd = cloth.particle[d].position;
            const F3 n1 = Cross(pb - pa, pc - pa), n2 = Cross(pd - pb, pc - pb);    // same winding as the index buffer
            normal[a] += n1; normal[b] += n1 + n2; normal[c] += n1 + n2; normal[d] += n2;
        }
    std::vector<VERTEX_3D>& v = m_ScratchVerts;
    v.resize(count * 2);
    for (int j = 0; j < kBannerH; j++)
        for (int i = 0; i < kBannerW; i++)
        {
            const int k = j * kBannerW + i;
            const F3 n = Normalize(normal[k], F3(0, 0, 1));
            VERTEX_3D front;
            front.Position = X3(cloth.particle[k].position);
            front.Normal = X3(n);
            front.Diffuse = Col(1, 1, 1);
            front.TexCoord = XMFLOAT2((float)j / (kBannerH - 1), (float)i / (kBannerW - 1));
            VERTEX_3D rear = front;
            rear.Normal = X3(-n);
            v[k] = front;
            v[count + k] = rear;
        }
    Upload(m_ClothMesh[banner].vb, v);
}

// The spring: heights from the wave simulation; normals from the height differences, with a
// gentle shimmer added so the reflections are never still
void TitleStage::UploadWater()
{
    // Heights: the class Wave sample's sine waves (y = sin(x k + t speed), one along x and one
    // along z) as a gentle swell, plus the ripples from the wave-equation simulation (splashes).
    const int n = kWaterN;
    std::vector<VERTEX_3D>& v = m_ScratchVerts;
    v.resize(n * n);
    for (int j = 0; j < n; j++)
        for (int i = 0; i < n; i++)
        {
            const float x = m_Pool.X(i), z = m_Pool.Z(j);
            const bool inside = m_Pool.Inside(i, j);
            const float swell = kSwellHeight * (sinf(x * 14.0f + m_Clock * 1.8f) + sinf(z * 11.0f + m_Clock * 1.4f));
            const float y = kWaterY + m_Pool.Height(i, j) + swell;
            VERTEX_3D vert;
            // outside the spring's circle the sheet tucks under the floor, out of sight
            vert.Position = XMFLOAT3(x, inside ? y : kWaterY - 0.3f, z);
            vert.Normal = XMFLOAT3(0.0f, 1.0f, 0.0f);
            vert.Diffuse = Col(0.10f, 0.42f, 0.50f, 0.6f);
            vert.TexCoord = XMFLOAT2(0.0f, 0.0f);
            v[j * n + i] = vert;
        }

    // Normals as in the class: vx = right neighbour - left neighbour, vz = the neighbours along
    // z, normal = cross(vz, vx), normalised. The heights are exaggerated (x kRippleShade) for
    // this only, so the small ripples still catch the light.
    auto at = [&](int i, int j)
    {
        const XMFLOAT3& p = v[std::min(std::max(j, 0), n - 1) * n + std::min(std::max(i, 0), n - 1)].Position;
        return F3(p.x, p.y * kRippleShade, p.z);
    };
    for (int j = 0; j < n; j++)
        for (int i = 0; i < n; i++)
        {
            if (!m_Pool.Inside(i, j))
                continue;
            const F3 vx = at(i + 1, j) - at(i - 1, j);
            const F3 vz = at(i, j + 1) - at(i, j - 1);      // this grid's z grows with j
            const F3 vn = Normalize(Cross(vz, vx));         // cross product, then length 1
            v[j * n + i].Normal = X3(vn);
        }
    Upload(m_WaterMesh.vb, v);
}

// Is a bounding sphere worth drawing? In a lamp pass: within the lamp's reach and inside the
// current cube face's 90-degree view (faces +X, -X, +Y, -Y, +Z, -Z). Otherwise: inside the
// camera's view cone (the frustum's corner angle, a little generous).
bool TitleStage::InView(const XMFLOAT3& centre, float radius) const
{
    if (m_LampFace >= 0)
    {
        const F3 d(centre.x - kBrazier.x, centre.y - (kFlameY + 0.1f), centre.z - kBrazier.z);
        if (Length(d) - radius > 5.5f)
            return false;
        const float a[3] = { d.x, d.y, d.z };
        const int axis = m_LampFace / 2;
        const float along = (m_LampFace & 1) ? -a[axis] : a[axis];
        const float side = std::max(fabsf(a[(axis + 1) % 3]), fabsf(a[(axis + 2) % 3]));
        return along > -radius && along > side - radius * 1.415f;
    }
    const F3 d(centre.x - m_Eye.x, centre.y - m_Eye.y, centre.z - m_Eye.z);
    const float dist = Length(d);
    if (dist <= radius)
        return true;
    const F3 fwd = Normalize(m_Look - m_Eye);
    const float angle = acosf(std::max(-1.0f, std::min(1.0f, Dot(d, fwd) / dist)));
    return angle - asinf(radius / dist) < XMConvertToRadians(44.0f);
}

// A lid over the hall, drawn only into the window light's shadow map: the camera never sees it,
// but it stops the light coming in over the walls, so it reaches the floor only through the window
void TitleStage::DrawOccluders(int parts)
{
    // x from the corridor's end (-7.5) to past the right wall (5.5), z from the front to the back wall
    if (parts & kStaticParts)
        DrawMesh(m_Box, XMMatrixScaling(13.0f, 0.3f, kHallBack - kHallFront + 0.5f) *
                 XMMatrixTranslation(-1.0f, kCeilingY + 0.15f, (kHallBack + kHallFront) * 0.5f - 0.25f));
    if (parts & kDynamicParts)
        DrawClouds(true);       // the clouds outside cast their shadows through the window
}

// ---- Instancing ----
// instancedVS with the town's two-buffer layout (slot 0: the mesh's VERTEX_3D, slot 1: one Instance
// per copy: its world matrix row by row, and a colour, white here). Same output as pointLitVS, so
// pointLitPS, envMapPS and the shadow passes (no pixel shader) all work with it unchanged.
void TitleStage::CreateInstancing()
{
    std::vector<char> code;
    if (!ReadFile("shader\\instancedVS.cso", code))
        return;
    ID3D11Device* device = Renderer::GetDevice();
    if (FAILED(device->CreateVertexShader(code.data(), code.size(), nullptr, &m_InstVS)))
        return;
    const D3D11_INPUT_ELEMENT_DESC layout[] =
    {
        { "POSITION",  0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 0,      D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "NORMAL",    0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 4 * 3,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "COLOR",     0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 4 * 6,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD",  0, DXGI_FORMAT_R32G32_FLOAT,       0, 4 * 10, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "INSTWORLD", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0,      D3D11_INPUT_PER_INSTANCE_DATA, 1 },
        { "INSTWORLD", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16,     D3D11_INPUT_PER_INSTANCE_DATA, 1 },
        { "INSTWORLD", 2, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 32,     D3D11_INPUT_PER_INSTANCE_DATA, 1 },
        { "INSTWORLD", 3, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 48,     D3D11_INPUT_PER_INSTANCE_DATA, 1 },
        { "INSTCOLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 64,     D3D11_INPUT_PER_INSTANCE_DATA, 1 },
    };
    device->CreateInputLayout(layout, ARRAYSIZE(layout), code.data(), code.size(), &m_InstLayout);

    auto makeBuffer = [device](UINT count)
    {
        D3D11_BUFFER_DESC bd{};
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.ByteWidth = sizeof(Instance) * std::max<UINT>(count, 1);
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        ID3D11Buffer* buffer = nullptr;
        device->CreateBuffer(&bd, nullptr, &buffer);
        return buffer;
    };
    m_KitInstVB = makeBuffer((UINT)m_Pieces.size());
    m_BallInstVB = makeBuffer(kMaxBallInstances);
    m_InstBatch.reserve(std::max<size_t>(m_Pieces.size(), kMaxBallInstances));

    // the pieces sorted by model, so each model's copies sit together in the instance buffer
    m_KitOrder.clear();
    for (int i = 0; i < (int)m_Pieces.size(); i++)
        if (m_Pieces[i].model != kWallWindow)
            m_KitOrder.push_back(i);
    std::stable_sort(m_KitOrder.begin(), m_KitOrder.end(),
                     [this](int a, int b) { return m_Pieces[a].model < m_Pieces[b].model; });
}

// Copies [first, first + count) of the instance buffer, drawn with one mesh
void TitleStage::DrawMeshInstanced(const Mesh& mesh, ID3D11Buffer* instances, UINT first, UINT count)
{
    if (!mesh.vb || mesh.count == 0 || count == 0)
        return;
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ID3D11Buffer* buffers[2] = { mesh.vb, instances };
    UINT strides[2] = { sizeof(VERTEX_3D), sizeof(Instance) };
    UINT offsets[2] = { 0, first * (UINT)sizeof(Instance) };
    ctx->IASetVertexBuffers(0, 2, buffers, strides, offsets);
    ctx->IASetPrimitiveTopology(mesh.strip ? D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP : D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    if (mesh.ib)
    {
        ctx->IASetIndexBuffer(mesh.ib, DXGI_FORMAT_R32_UINT, 0);
        ctx->DrawIndexedInstanced(mesh.count, count, 0, 0, 0);
    }
    else
        ctx->DrawInstanced(mesh.count, count, 0, 0);
}

namespace
{
    // Write a batch into a dynamic instance buffer (whole buffer discarded and refilled)
    bool UploadInstances(ID3D11Buffer* vb, const void* data, size_t bytes)
    {
        D3D11_MAPPED_SUBRESOURCE ms;
        if (!vb || bytes == 0 || FAILED(Renderer::GetDeviceContext()->Map(vb, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms)))
            return false;
        memcpy(ms.pData, data, bytes);
        Renderer::GetDeviceContext()->Unmap(vb, 0);
        return true;
    }
}

// All kit pieces but the window: the visible ones (culled as DrawKit culls), one instanced draw per
// model and material. The pixel shader stays as the caller set it.
bool TitleStage::DrawKitInstanced(bool cull)
{
    if (!m_InstVS || !m_InstLayout || !m_KitInstVB)
        return false;
    UINT first[kKitCount] = {}, count[kKitCount] = {};
    m_InstBatch.clear();
    for (int index : m_KitOrder)
    {
        const KitPiece& p = m_Pieces[index];
        if (!m_Kit[p.model] || (cull && !InView(p.centre, p.radius)))
            continue;
        if (count[p.model] == 0)
            first[p.model] = (UINT)m_InstBatch.size();
        count[p.model]++;
        Instance inst;
        memcpy(inst.world, &p.world, sizeof(inst.world));
        inst.color[0] = inst.color[1] = inst.color[2] = inst.color[3] = 1.0f;
        m_InstBatch.push_back(inst);
    }
    if (m_InstBatch.empty())
        return true;                // nothing in view this pass
    if (!UploadInstances(m_KitInstVB, m_InstBatch.data(), sizeof(Instance) * m_InstBatch.size()))
        return false;
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ctx->IASetInputLayout(m_InstLayout);
    ctx->VSSetShader(m_InstVS, nullptr, 0);
    for (int k = 0; k < kKitCount; k++)
        if (count[k] > 0)
            m_Kit[k]->DrawInstanced(m_KitInstVB, sizeof(Instance), count[k], first[k]);
    ctx->IASetInputLayout(m_LitLayout);
    ctx->VSSetShader(m_LitVS, nullptr, 0);
    return true;
}

// The flying diamonds and rock chunks: one instanced draw per shape (the diamond, the three chunks),
// each with its kind's material
bool TitleStage::DrawBallsInstanced(bool shadowPass)
{
    const std::vector<Ball>& balls = m_Balls.balls;
    if (!m_InstVS || !m_InstLayout || !m_BallInstVB || balls.size() > (size_t)kMaxBallInstances)
        return false;
    if (balls.empty())
        return true;
    // shape 0: diamonds; 1 + s: chunk shape s (as the one-by-one path picks it: ball index % shapes)
    const int kShapes = 1 + kChunkShapes;
    UINT first[kShapes] = {}, count[kShapes] = {};
    m_InstBatch.clear();
    for (int shape = 0; shape < kShapes; shape++)
    {
        first[shape] = (UINT)m_InstBatch.size();
        for (size_t i = 0; i < balls.size(); i++)
        {
            const Ball& b = balls[i];
            const bool chunk = b.kind == kChunkKind;
            if ((chunk ? 1 + (int)(i % kChunkShapes) : 0) != shape)
                continue;
            const XMVECTOR q = XMVectorSet(b.q[0], b.q[1], b.q[2], b.q[3]);
            const XMMATRIX world = XMMatrixScaling(b.radius, b.radius, b.radius) * XMMatrixRotationQuaternion(q) *
                                   XMMatrixTranslation(b.pos.x, b.pos.y, b.pos.z);
            Instance inst;
            XMStoreFloat4x4((XMFLOAT4X4*)inst.world, world);
            inst.color[0] = inst.color[1] = inst.color[2] = inst.color[3] = 1.0f;
            m_InstBatch.push_back(inst);
            count[shape]++;
        }
    }
    if (!UploadInstances(m_BallInstVB, m_InstBatch.data(), sizeof(Instance) * m_InstBatch.size()))
        return false;
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ctx->IASetInputLayout(m_InstLayout);
    ctx->VSSetShader(m_InstVS, nullptr, 0);
    for (int shape = 0; shape < kShapes; shape++)
    {
        if (count[shape] == 0)
            continue;
        const bool chunk = shape > 0;
        if (!shadowPass)
        {
            const GemKind& g = kGem[chunk ? kChunkKind : kDiamondKind];
            Renderer::SetMaterial(Material(Col(g.r, g.g, g.b), chunk ? F3() : F3(g.r, g.g, g.b) * 0.15f,
                                           chunk ? kStoneShine : kDiamondShine));
        }
        DrawMeshInstanced(chunk ? m_Chunk[shape - 1] : m_Gem, m_BallInstVB, first[shape], count[shape]);
    }
    return true;
}

// The kit pieces (walls, floor, pillars, props) and the torches
void TitleStage::DrawKit(bool shadowPass, bool lampPass)
{
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ctx->IASetInputLayout(m_LitLayout);
    ctx->VSSetShader(m_LitVS, nullptr, 0);
    ctx->PSSetShader(shadowPass ? nullptr : m_LitPS, nullptr, 0);
    // culled: pieces outside the camera's view (main pass) or outside this cube face of the brazier
    // (each lamp face sees a quarter of the hall at most). The window light's pass draws them all.
    const bool cull = !shadowPass || lampPass;
    // every piece but the window in a few instanced draws (one per model and material); the
    // window below on its own (both sides of its faces)
    const bool instanced = DrawKitInstanced(cull);
    for (const KitPiece& p : m_Pieces)
        if (ModelRenderer* m = m_Kit[p.model])
        {
            if (instanced && p.model != kWallWindow)
                continue;
            if (cull && !InView(p.centre, p.radius))
                continue;
            Renderer::SetWorldMatrix(Load(p.world));
            if (p.model == kWallWindow)
            {
                // both sides of every face: the stretched window's inner faces never drop out
                // and let the sky show through a gap at the edge of the opening
                ID3D11RasterizerState* saved = nullptr;
                ctx->RSGetState(&saved);
                ctx->RSSetState(Renderer::Raster(m_NoCull));
                m->Draw();
                ctx->RSSetState(saved);
                if (saved)
                    saved->Release();
                continue;
            }
            m->Draw();
        }
    if (!lampPass)
        for (const KitPiece& p : m_Torches)
            if (ModelRenderer* m = m_Kit[p.model])
            {
                Renderer::SetWorldMatrix(Load(p.world));
                m->Draw();
            }
}

// Code-made opaque things: the spring's stonework, the brazier, the chain and lantern, the banners
void TitleStage::DrawOpaque(bool shadowPass, bool lampPass, int parts)
{
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ctx->IASetInputLayout(m_LitLayout);
    ctx->VSSetShader(m_LitVS, nullptr, 0);
    ctx->PSSetShader(shadowPass ? nullptr : m_LitPS, nullptr, 0);
    if (!shadowPass)
        Renderer::SetMaterial(Material(Col(1, 1, 1)));
    if (parts & kStaticParts)
    {
        DrawMesh(m_Static, XMMatrixIdentity());
        // the diamond ore's rock: the stump and small rocks always, the big shell until it breaks
        DrawMesh(m_OreRocks, XMMatrixIdentity());
    }
    if ((parts & kDynamicParts) && !m_Broken)
        DrawMesh(m_OreShell, XMMatrixIdentity());
    if (parts & kStaticParts)
    {
        // the ceiling's beams: dark timbers from wall to wall under the planks
        if (!shadowPass)
            Renderer::SetMaterial(Material(Col(0.32f, 0.2f, 0.12f)));
        for (int k = 0; k < 3; k++)
            DrawMesh(m_Box, XMMatrixScaling(2.0f * (kHallX - kWallHalf), 0.24f, 0.26f) *
                            XMMatrixTranslation(0.0f, kCeilingY - 0.12f, -2.0f + 2.0f * k));
        if (!shadowPass)
            Renderer::SetMaterial(Material(Col(1, 1, 1)));

        // the brazier is where the lamp is: it would shadow its own light, so not in the lamp's pass
        if (!lampPass)
        {
            DrawMesh(m_Brazier, XMMatrixIdentity());
            if (!shadowPass)
            {
                const float flicker = 0.85f + 0.15f * sinf(m_Clock * 13.0f);
                Renderer::SetMaterial(Material(Col(0.3f, 0.1f, 0.05f), F3(2.2f, 0.8f, 0.25f) * flicker));
            }
            DrawMesh(m_Box, XMMatrixScaling(0.4f, 0.06f, 0.4f) * XMMatrixRotationY(0.6f) * XMMatrixTranslation(kBrazier.x, 0.8f, kBrazier.z));
        }
    }   // static parts
    if (!(parts & kDynamicParts))
        return;

    // the chain: alternate links turn 90 degrees about the chain
    if (!shadowPass)
        Renderer::SetMaterial(Material(Col(0.3f, 0.3f, 0.32f)));
    for (int k = 0; k + 1 < (int)m_Chain.spring.size(); k++)
    {
        const F3 a = m_Chain.spring[k].position, b = m_Chain.spring[k + 1].position;
        DrawMesh(m_Box, AlongY((a + b) * 0.5f, b - a, 0.05f, Length(b - a) + 0.03f, 0.014f, (k & 1) ? XM_PIDIV2 : 0.0f));
    }
    // the lantern hangs along the last link
    const int last = (int)m_Chain.spring.size() - 1;
    const XMMATRIX lantern = AlongY(m_Chain.spring[last].position, m_Chain.spring[last - 1].position - m_Chain.spring[last].position,
                                    1.0f, 1.0f, 1.0f, 0.3f);
    if (!shadowPass)
        Renderer::SetMaterial(Material(Col(1, 1, 1)));
    DrawMesh(m_Lantern, lantern);
    if (!shadowPass)
    {
        const float flicker = 0.9f + 0.1f * sinf(m_Clock * 17.0f);
        Renderer::SetMaterial(Material(Col(1, 1, 1), F3(1.6f, 1.05f, 0.45f) * flicker));
        DrawMesh(m_LanternGlass, lantern);
    }

    // the spider on its silk: the thread from the ceiling, the spider hanging along it
    {
        const F3 top = m_SpiderThread.spring.position, spider = m_SpiderThread.ball.position;
        if (!shadowPass)
            Renderer::SetMaterial(Material(Col(0.75f, 0.75f, 0.8f)));
        DrawMesh(m_Box, AlongY((top + spider) * 0.5f, top - spider, 0.006f, Length(top - spider), 0.006f, 0.0f));
        const XMMATRIX world = AlongY(spider, top - spider, 1.0f, 1.0f, 1.0f, 0.0f);
        if (!shadowPass)
            Renderer::SetMaterial(Material(Col(1, 1, 1)));
        DrawMesh(m_Spider, world);
        if (!shadowPass)
        {
            Renderer::SetMaterial(Material(Col(1, 0.2f, 0.1f), F3(1.6f, 0.15f, 0.05f)));
            DrawMesh(m_SpiderEyes, world);
        }
    }

    // the banners (textured cloth)
    for (int k = 0; k < 2; k++)
    {
        if (!shadowPass)
        {
            Renderer::SetMaterial(Material(Col(1, 1, 1), F3(), XMFLOAT4(0, 0, 0, 0), true));
            ctx->PSSetShaderResources(0, 1, &m_BannerTex[k]);
        }
        DrawMesh(m_ClothMesh[k], XMMatrixIdentity());
    }
}

// P5 character constants (b9) for characterPS / the outline shaders, as Player::UploadCharacterBuffer
void TitleStage::UploadCharacterBuffer(const float flat[4])
{
    if (!m_CharacterBuffer)
        return;
    const CharacterSettings& cs = GetCharacterSettings();
    // The hall is dark, so the hero gets a higher floor of light than in the game and a soft
    // warm rim (the brazier and torches catching the edges), so it stands out from the hall.
    const float kMinLight = 0.30f;                              // the game's is cs.minLight (0.16)
    const float kRim = 0.30f;                                   // always on here (the game's is cs.rimStrength 0.55, when on)
    const float data[20] =
    {
        1.0f * kRim, 0.75f * kRim, 0.5f * kRim, cs.rimPower,    // RimColor (warm, soft)
        kMinLight, kMinLight, kMinLight * 1.05f, 0.0f,          // CharLight
        flat[0], flat[1], flat[2], flat[3],                     // FlatColor
        cs.outlineWidth, 0.0f, 0.0f, 0.0f,                      // OutlineParams
        cs.toonBands, cs.toonSoftness, cs.toon ? 1.0f : 0.0f, 0.0f,     // ToonParams
    };
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ctx->UpdateSubresource(m_CharacterBuffer, 0, nullptr, data, 0, 0);
    ctx->PSSetConstantBuffers(9, 1, &m_CharacterBuffer);
    ctx->VSSetConstantBuffers(9, 1, &m_CharacterBuffer);
}

// The hero: the skinned model (toon shading and an inverted-hull outline, like the player in the
// game) and the sword in its hand. In the shadow passes: depth only.
void TitleStage::DrawHero(bool shadowPass)
{
    if (!m_Hero)
        return;
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ctx->IASetInputLayout(m_LitLayout);
    ctx->VSSetShader(m_LitVS, nullptr, 0);
    Renderer::SetWorldMatrix(HeroMatrix());
    XMMATRIX sword;
    const bool hasSword = SwordMatrix(sword);

    if (shadowPass)
    {
        ctx->PSSetShader(nullptr, nullptr, 0);
        m_Hero->SetUntextured(true);
        m_Hero->Draw();
        m_Hero->SetUntextured(false);
        if (hasSword)
        {
            ctx->IASetInputLayout(m_LitLayout);         // the skinned model switched these
            ctx->VSSetShader(m_LitVS, nullptr, 0);
            Renderer::SetWorldMatrix(sword);
            m_Sword->Draw();
        }
        return;
    }

    const float outline[4] = { 0.05f, 0.035f, 0.04f, 1.0f };
    UploadCharacterBuffer(outline);
    ID3D11PixelShader* ps = m_CharacterPS ? m_CharacterPS : m_LitPS;
    ctx->PSSetShader(ps, nullptr, 0);
    m_Hero->SetEmission(0.0f, 0.0f, 0.0f);
    m_Hero->Draw();
    const bool outlines = GetCharacterSettings().outline && m_FlatPS && m_CullFront;
    if (outlines && m_OutlineVS && m_Hero->UsesGpu())
    {
        ID3D11RasterizerState* saved = nullptr;
        ctx->RSGetState(&saved);
        ctx->RSSetState(Renderer::Raster(m_CullFront));
        ctx->PSSetShader(m_FlatPS, nullptr, 0);
        m_Hero->SetSkinShaderOverride(m_OutlineVS);
        m_Hero->SetUntextured(true);
        m_Hero->Draw();
        m_Hero->SetUntextured(false);
        m_Hero->SetSkinShaderOverride(nullptr);
        ctx->RSSetState(saved);
        if (saved)
            saved->Release();
    }
    if (hasSword)
    {
        ctx->IASetInputLayout(m_LitLayout);
        ctx->VSSetShader(m_LitVS, nullptr, 0);
        ctx->PSSetShader(ps, nullptr, 0);
        Renderer::SetWorldMatrix(sword);
        m_Sword->Draw();
        if (outlines && m_StaticOutlineVS)
        {
            ID3D11RasterizerState* saved = nullptr;
            ctx->RSGetState(&saved);
            ctx->RSSetState(Renderer::Raster(m_CullFront));
            ctx->VSSetShader(m_StaticOutlineVS, nullptr, 0);
            ctx->PSSetShader(m_FlatPS, nullptr, 0);
            m_Sword->Draw();
            ctx->RSSetState(saved);
            if (saved)
                saved->Release();
        }
    }
    ctx->IASetInputLayout(m_LitLayout);
    ctx->VSSetShader(m_LitVS, nullptr, 0);
}

// Shiny things that mirror the hall: the diamonds (flying and on the ore), the glass crystal (rock chunks too, barely)
void TitleStage::DrawEnvMapped(bool shadowPass, int parts)
{
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ctx->IASetInputLayout(m_LitLayout);
    ctx->VSSetShader(m_LitVS, nullptr, 0);
    if (shadowPass)
        ctx->PSSetShader(nullptr, nullptr, 0);
    else
    {
        ctx->PSSetShader(m_EnvPS, nullptr, 0);
        ctx->PSSetShaderResources(4, 1, &m_EnvPanorama[m_Day ? 1 : 0]);
    }

    const bool dynamics = (parts & kDynamicParts) != 0;
    const bool ballsInstanced = !dynamics || DrawBallsInstanced(shadowPass);    // else one by one:
    for (const Ball& b : m_Balls.balls)
    {
        if (ballsInstanced)
            break;
        const GemKind& g = kGem[b.kind];
        const bool chunk = b.kind == kChunkKind;
        if (!shadowPass)
            Renderer::SetMaterial(Material(Col(g.r, g.g, g.b), chunk ? F3() : F3(g.r, g.g, g.b) * 0.15f,
                                           chunk ? kStoneShine : kDiamondShine));
        const XMVECTOR q = XMVectorSet(b.q[0], b.q[1], b.q[2], b.q[3]);
        const XMMATRIX world = XMMatrixScaling(b.radius, b.radius, b.radius) * XMMatrixRotationQuaternion(q) *
                               XMMatrixTranslation(b.pos.x, b.pos.y, b.pos.z);
        DrawMesh(chunk ? m_Chunk[(&b - m_Balls.balls.data()) % kChunkShapes] : m_Gem, world);
    }
    ctx->IASetInputLayout(m_LitLayout);        // the instanced draws switched these
    ctx->VSSetShader(m_LitVS, nullptr, 0);

    // the ore's diamonds: the points on the rock (until it breaks), the small rocks', the cluster
    if (!shadowPass)
    {
        const GemKind& d = kGem[kDiamondKind];
        Renderer::SetMaterial(Material(Col(d.r, d.g, d.b), F3(d.r, d.g, d.b) * 0.22f, kDiamondShine));
    }
    if (dynamics && !m_Broken)
        DrawMesh(m_OreShellGems, XMMatrixIdentity());
    if (parts & kStaticParts)
        DrawMesh(m_OreSmallGems, XMMatrixIdentity());
    if (dynamics && m_Broken && m_CoreScale > 0.0f)
        DrawMesh(m_OreCore, OreCoreMatrix());
    if (!dynamics)
        return;

    // the crystal floats, bobs and turns over the spring
    if (!shadowPass)
    {
        const F3 c = kCrystalColor;
        MATERIAL m = Material(Col(c.x, c.y, c.z), c * 0.5f, XMFLOAT4(0.15f, 3.0f, 0.0f, 0.0f));
        m.Shininess = 0.67f;        // glass: the hall seen through it, bent by refract() (1 / 1.5)
        Renderer::SetMaterial(m);
    }
    const float bob = 0.1f * sinf(m_Clock * 1.6f);
    DrawMesh(m_Crystal, XMMatrixScaling(0.32f, 0.32f, 0.32f) * XMMatrixRotationRollPitchYaw(0.15f * sinf(m_Clock * 0.9f), m_Clock * 0.8f, 0.0f) *
             XMMatrixTranslation(kCrystal.x, kCrystal.y + bob, kCrystal.z));
}

// The spring: alpha blended over its bowl (the diamonds on the bottom show through), reflecting the
// hall more at grazing angles; no depth writes, so what is behind it still draws
void TitleStage::DrawWater()
{
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ctx->IASetInputLayout(m_LitLayout);
    ctx->VSSetShader(m_LitVS, nullptr, 0);
    ctx->PSSetShader(m_EnvPS, nullptr, 0);
    ctx->PSSetShaderResources(4, 1, &m_EnvPanorama[m_Day ? 1 : 0]);
    const F3 c = kCrystalColor;
    Renderer::SetMaterial(Material(Col(1, 1, 1), c * 0.12f, kWaterShine));     // a faint magic glow
    Renderer::SetDepthEnable(false);        // test depth, do not write it
    DrawMesh(m_WaterMesh, XMMatrixIdentity());
    Renderer::SetDepthEnable(true);
}

// Where cloud k is now: it drifts toward -x and comes back round after kCloudWrap
XMMATRIX TitleStage::CloudMatrix(int k) const
{
    const CloudPath& c = kClouds[k];
    float x = c.x0 - c.speed * m_Clock;
    x = x - kCloudWrap * floorf((x + kCloudWrap * 0.5f) / kCloudWrap);       // into -6 .. +6
    const float bob = 0.04f * sinf(m_Clock * 0.5f + k * 1.9f);
    return XMMatrixScaling(c.scale, c.scale, c.scale) * XMMatrixTranslation(x, c.y + bob, c.z);
}

// The clouds outside the window (day and night). Main pass: lit, with a soft glow of their own
// (lit from above and behind, seen from below). Shadow pass: just their shape, so the sun's or
// moon's shadow map gets them and their shadows slide across the lit patch on the floor.
void TitleStage::DrawClouds(bool shadowPass)
{
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ctx->IASetInputLayout(m_LitLayout);
    ctx->VSSetShader(m_LitVS, nullptr, 0);
    ctx->PSSetShader(shadowPass ? nullptr : m_LitPS, nullptr, 0);
    // by day white with a soft glow of their own; at night dark blue-grey storm clouds, faintly
    // moonlit, that pass in front of the moon
    if (!shadowPass)
        Renderer::SetMaterial(m_Day ? Material(Col(1, 1, 1), F3(0.62f, 0.64f, 0.68f))
                                    : Material(Col(0.3f, 0.34f, 0.46f), F3(0.1f, 0.12f, 0.2f)));
    for (int k = 0; k < (int)(sizeof(kClouds) / sizeof(kClouds[0])); k++)
        DrawMesh(m_CloudMesh[k], CloudMatrix(k));
}

// The sky through the window: a big unlit panel behind the back wall, the walls hide all of it
// but what the window shows. It never moves (the sun and the moon stay put); by day the 3D clouds
// float past in front of it. It is never drawn into a shadow map, so it does not block the light.
void TitleStage::DrawSky()
{
    if (m_Sky.count == 0)
    {
        const F3 tl(-kSkyHalfW, kSkyTop, kSkyZ), tr(kSkyHalfW, kSkyTop, kSkyZ), br(kSkyHalfW, kSkyBottom, kSkyZ), bl(-kSkyHalfW, kSkyBottom, kSkyZ);
        const F3 p[6] = { tl, tr, br, tl, br, bl };                     // clockwise seen from the hall
        const XMFLOAT2 uv[6] = { XMFLOAT2(0, 0), XMFLOAT2(1, 0), XMFLOAT2(1, 1), XMFLOAT2(0, 0), XMFLOAT2(1, 1), XMFLOAT2(0, 1) };
        std::vector<VERTEX_3D> v(6);
        for (int k = 0; k < 6; k++)
        {
            v[k].Position = X3(p[k]);
            v[k].Normal = XMFLOAT3(0, 0, -1);
            v[k].Diffuse = Col(1, 1, 1);
            v[k].TexCoord = uv[k];
        }
        Upload(m_Sky.vb, v);
        m_Sky.count = 6;
    }

    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ctx->IASetInputLayout(m_UnlitLayout);
    ctx->VSSetShader(m_UnlitVS, nullptr, 0);
    ctx->PSSetShader(m_UnlitPS, nullptr, 0);
    ctx->PSSetShaderResources(0, 1, &m_SkyTex[m_Day ? 1 : 0]);
    Renderer::SetMaterial(Material(Col(1, 1, 1), F3(), XMFLOAT4(0, 0, 0, 0), true));
    DrawMesh(m_Sky, XMMatrixIdentity());
    DrawClouds(false);
    ctx->IASetInputLayout(m_LitLayout);
    ctx->VSSetShader(m_LitVS, nullptr, 0);
}

// Particles: camera-facing quads built on the CPU into one dynamic buffer. Alpha-blended ones
// (smoke, drops, dust) draw first, then additive ones (flames, sparkles, glows, motes, wisps),
// all with depth testing but no depth writes. The moonbeam is drawn before them, additive.
void TitleStage::DrawParticles()
{
    const F3 right(m_CamRight.x, m_CamRight.y, m_CamRight.z), up(m_CamUp.x, m_CamUp.y, m_CamUp.z);
    std::vector<VERTEX_3D>& verts = m_ScratchVerts;      // kept between frames: no allocation
    verts.clear();
    verts.reserve(m_Particles.capacity);
    auto quad = [&](const F3& p, float size, float r, float g, float b, float a)
    {
        if ((UINT)verts.size() + 6 > m_Particles.capacity || size <= 0.0f || a <= 0.0f)
            return;
        const F3 R = right * size, U = up * size;
        const F3 c[4] = { p - R - U, p - R + U, p + R - U, p + R + U };     // BL, TL, BR, TR
        const XMFLOAT2 uv[4] = { XMFLOAT2(0, 1), XMFLOAT2(0, 0), XMFLOAT2(1, 1), XMFLOAT2(1, 0) };
        const int order[6] = { 0, 1, 2, 1, 3, 2 };                           // clockwise facing the camera
        for (int k : order)
        {
            VERTEX_3D v;
            v.Position = X3(c[k]);
            v.Normal = XMFLOAT3(0, 1, 0);
            v.Diffuse = XMFLOAT4(r, g, b, a);
            v.TexCoord = uv[k];
            verts.push_back(v);
        }
    };
    auto particle = [&](const Particle& p)
    {
        const float t = 1.0f - p.life / p.maxLife;          // 0 at birth .. 1 at death
        const float size = p.size0 + (p.size1 - p.size0) * t;
        const float fade = p.additive ? (1.0f - t) : std::min(1.0f, (1.0f - t) * 2.0f) * std::min(1.0f, t * 6.0f + 0.3f);
        quad(p.pos, size, p.r, p.g, p.b, p.a * fade);
    };

    for (const Particle& p : m_Parts)
        if (!p.additive)
            particle(p);
    const UINT alphaCount = (UINT)verts.size();

    for (const Particle& p : m_Parts)
        if (p.additive)
            particle(p);

    // at night the bright stars twinkle: a soft glow over each, just in front of the sky panel,
    // each pulsing at its own rate
    if (!m_Day)
        for (int k = 0; k < (int)m_BrightStars.size(); k++)
        {
            const XMFLOAT2& st = m_BrightStars[k];
            const F3 p(-kSkyHalfW + st.x * kSkyHalfW * 2.0f, kSkyTop - st.y * (kSkyTop - kSkyBottom), kSkyZ - 0.05f);
            if (fabsf(p.x) > 2.0f || p.y < 2.0f || p.y > 6.5f)
                continue;                               // nowhere near the window
            const float tw = 0.5f + 0.5f * sinf(m_Clock * (2.0f + Hash01(k, 3, 78) * 3.0f) + k * 1.7f);
            quad(p, 0.035f + 0.04f * tw, 0.8f, 0.85f, 1.0f, 0.2f + 0.5f * tw * tw);
        }

    // dust in the moonbeam: each mote drifts down the shaft on its own Lissajous wobble (sines
    // at different frequencies on each axis) and glints as it turns
    const F3 dir = Normalize(kSunDir);
    const float wz = kHallBack - kWallHalf;
    for (int k = 0; k < kMotes; k++)
    {
        const float s0 = Hash01(k, 1, 40), s1 = Hash01(k, 2, 40), s2 = Hash01(k, 3, 40), s3 = Hash01(k, 4, 40);
        const float along = fmodf(s0 + m_Clock * (0.015f + 0.01f * s3), 1.0f);         // 0 at the window .. 1 at the floor
        const F3 start((-kWindowX + 2.0f * kWindowX * s1) * 0.8f, kWindowY0 + (kWindowY1 - kWindowY0) * s2 * 0.8f, wz);   // inside the arch
        const float length = (start.y - kFloorY) / -dir.y;
        const float t = m_Clock * (0.3f + 0.2f * s3);
        const F3 p = start + dir * (length * along) + F3(0.12f * sinf(t * 1.0f + k), 0.06f * sinf(t * 2.3f + k * 0.7f), 0.1f * sinf(t * 1.7f + k * 1.3f));
        const float glint = powf(0.5f + 0.5f * sinf(m_Clock * (1.1f + s1) + k * 2.1f), 4.0f);
        const float edge = std::min(1.0f, std::min(along, 1.0f - along) * 6.0f);
        if (m_Day)
            quad(p, 0.018f + 0.02f * glint, 1.0f, 0.9f, 0.65f, (0.3f + 0.6f * glint) * edge);
        else
            quad(p, 0.018f + 0.02f * glint, 0.75f, 0.85f, 1.0f, (0.25f + 0.6f * glint) * edge);
    }
    // magic wisps circling the crystal, each on its own tilted Lissajous orbit
    const F3 mc = kCrystalColor;
    for (int k = 0; k < kWisps; k++)
    {
        const float s0 = Hash01(k, 5, 41), s1 = Hash01(k, 6, 41);
        const float t = m_Clock * (0.7f + 0.5f * s0) + k * 1.9f;
        const F3 p = kCrystal + F3(0.55f * sinf(t), 0.3f * sinf(t * 1.6f + s1 * 6.0f), 0.55f * cosf(t * 1.1f));
        quad(p, 0.035f, mc.x, mc.y, mc.z, 0.8f);
        quad(p - F3(0.55f * cosf(t), 0.0f, -0.6f * sinf(t * 1.1f)) * 0.06f, 0.025f, mc.x, mc.y, mc.z, 0.4f);   // a short tail
    }

    // soft halos: the brazier, the torches, the lantern, the crystal, the broken ore's diamonds
    const float flicker = 0.9f + 0.1f * sinf(m_Clock * 17.0f);
    quad(F3(kBrazier.x, 1.0f, kBrazier.z), 0.9f, 1.0f, 0.55f, 0.25f, 0.32f * flicker);
    for (const KitPiece& t : m_Torches)
        quad(TorchFlame(t.world), 0.45f, 1.0f, 0.55f, 0.25f, 0.3f * flicker);
    const F3 lantern = m_Chain.spring.back().position + F3(0.0f, -0.27f, 0.0f);
    quad(lantern, 0.5f, 1.0f, 0.7f, 0.35f, 0.32f * flicker);
    quad(F3(kCrystal.x, kCrystal.y + 0.1f * sinf(m_Clock * 1.6f), kCrystal.z), 0.8f, mc.x, mc.y, mc.z, 0.3f);
    if (m_Broken)
        quad(kOre + F3(0.0f, 0.6f, -0.1f), 0.8f, 0.75f, 0.9f, 1.0f, 0.3f * std::min(1.0f, std::max(0.0f, m_CoreScale)));

    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ctx->IASetInputLayout(m_UnlitLayout);
    ctx->VSSetShader(m_UnlitVS, nullptr, 0);
    ctx->PSSetShader(m_UnlitPS, nullptr, 0);
    ctx->PSSetShaderResources(0, 1, &m_DotTex);
    Renderer::SetMaterial(Material(Col(1, 1, 1), F3(), XMFLOAT4(0, 0, 0, 0), true));
    Renderer::SetDepthEnable(false);

    // the moonbeam: additive, both sides of every face
    {
        ID3D11RasterizerState* saved = nullptr;
        ctx->RSGetState(&saved);
        ctx->RSSetState(Renderer::Raster(m_NoCull));
        Renderer::SetAddBlendEnable(true);
        DrawMesh(m_Beam[m_Day ? 1 : 0], XMMatrixIdentity());
        Renderer::SetAddBlendEnable(false);
        ctx->RSSetState(saved);
        if (saved)
            saved->Release();
    }

    if (!verts.empty())
    {
        Upload(m_Particles.vb, verts);
        Renderer::SetWorldMatrix(XMMatrixIdentity());
        UINT stride = sizeof(VERTEX_3D), offset = 0;
        ctx->IASetVertexBuffers(0, 1, &m_Particles.vb, &stride, &offset);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        if (alphaCount > 0)
            ctx->Draw(alphaCount, 0);                               // normal alpha blending
        if ((UINT)verts.size() > alphaCount)
        {
            Renderer::SetAddBlendEnable(true);                      // additive: light adds up
            ctx->Draw((UINT)verts.size() - alphaCount, alphaCount);
            Renderer::SetAddBlendEnable(false);
        }
    }
    Renderer::SetDepthEnable(true);
}

// Shadow passes: the moon's 2D map, then (ShadowMap::IsLampPass) each face of the brazier's cube
// map. The light's camera is already set; draw depth only.
// Static shadow cache (ApplyLook makes this the static caster): the hall never moves and nor do
// the lights, so each map's static parts (the kit, the stonework, beams, brazier, the ore's
// stump and small rocks and their diamonds, the lid) are drawn once (ShadowMap::kStaticOnly) and
// copied in every later frame; each frame only the moving things are drawn (kDynamicOnly):
// the hero, the flying diamonds and chunks, the ore's shell, cluster and crystal, the chain and
// lantern, the spider, the banners and the clouds.
void TitleStage::DrawShadow()
{
    const bool lampPass = ShadowMap::IsLampPass();
    const ShadowMap::CachePhase phase = ShadowMap::Phase();
    const int parts = phase == ShadowMap::kStaticOnly ? kStaticParts
                    : phase == ShadowMap::kDynamicOnly ? kDynamicParts : kAllParts;
    if (!lampPass && (parts & kDynamicParts))   // the moon's pass comes first: the shapes for this frame
    {
        ProfPart part("TitleStage / clouds+banners build", 1);
        UploadShapes();
    }
    m_LampFace = lampPass ? ShadowMap::LampFace() : -1;     // for InView's culling
    if (parts & kStaticParts)
    {
        ProfPart part("TitleStage / hall kit", 1);
        DrawKit(true, lampPass);
    }
    { ProfPart part("TitleStage / code meshes", 1); DrawOpaque(true, lampPass, parts); }
    if (!lampPass)
    {
        ProfPart part("TitleStage / sky+clouds", 1);
        DrawOccluders(parts);
    }
    if ((parts & kDynamicParts) && (!lampPass || InView(XMFLOAT3(m_HeroPos.x, 0.5f, m_HeroPos.z), 0.9f)))
    {
        ProfPart part("TitleStage / hero", 1);
        DrawHero(true);
    }
    { ProfPart part("TitleStage / gems+crystal", 1); DrawEnvMapped(true, parts); }
    m_LampFace = -1;            // the main pass culls by the camera
}

void TitleStage::Draw()
{
    SetCamera();
    {
        ProfPart part("TitleStage / clouds+banners build", 2);
        if (!m_ShapesUploaded)
            UploadShapes();     // the shadow pass is off (Options): not built yet this frame
        m_ShapesUploaded = false;   // next frame builds them again
    }
    { ProfPart part("TitleStage / water", 2); UploadWater(); }
    { ProfPart part("TitleStage / hall kit", 2); DrawKit(false, false); }
    { ProfPart part("TitleStage / sky+clouds", 2); DrawSky(); }
    { ProfPart part("TitleStage / code meshes", 2); DrawOpaque(false, false); }
    { ProfPart part("TitleStage / hero", 2); DrawHero(false); }
    { ProfPart part("TitleStage / gems+crystal", 2); DrawEnvMapped(false); }
    { ProfPart part("TitleStage / water", 2); DrawWater(); }      // see-through: after the solid things
    { ProfPart part("TitleStage / particles", 2); DrawParticles(); }

    // leave the pipeline as the rest of the game expects it
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ID3D11ShaderResourceView* none = nullptr;
    ctx->PSSetShaderResources(4, 1, &none);
    ctx->IASetInputLayout(m_LitLayout);
    ctx->VSSetShader(m_LitVS, nullptr, 0);
}
