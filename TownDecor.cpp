// TownDecor.cpp: placing and drawing the nature models on floor 0. See TownDecor.h.

#define _CRT_SECURE_NO_WARNINGS
#include "main.h"
#include "renderer.h"
#include "modelRenderer.h"
#include "TownDecor.h"
#include "Culling.h"
#include "Util.h"
#include <cstdio>
#include <cmath>
#include <random>
#include <algorithm>
#include <cstring>
#include <string>

namespace
{
    TownDecor::Settings g_Settings;
    const char* const kDungeonDir = "asset\\model\\Dungeon\\obj\\";
    const char* const kForestDir = "asset\\model\\Stylized_Nature_Pack\\OBJ\\";    // converted from the pack's FBX

    // ---- the models. width / height: the model's size at scale 1 (measured from the OBJ),
    // used for culling spheres and to scale each kind to a size that fits the 1-tile grid
    // (the player is about 1 unit tall, hedges 0.7-0.9).
    struct KindDef { const char* name; float width, height; const char* dir = nullptr; };   // dir: nullptr = kModelDir
    const KindDef kKinds[] =
    {
        { "CommonTree_1", 4.6f, 7.3f }, { "CommonTree_2", 4.5f, 7.6f }, { "CommonTree_3", 4.2f, 9.4f },
        { "CommonTree_4", 3.8f, 9.4f }, { "CommonTree_5", 4.2f, 7.0f },
        { "Pine_1", 4.9f, 7.3f }, { "Pine_2", 5.7f, 7.4f }, { "Pine_3", 4.0f, 7.4f },
        { "Pine_4", 5.8f, 10.2f }, { "Pine_5", 6.4f, 8.7f },
        { "TwistedTree_1", 13.5f, 16.7f }, { "TwistedTree_3", 11.5f, 16.1f }, { "TwistedTree_5", 9.5f, 15.7f },
        { "DeadTree_1", 6.2f, 9.5f }, { "DeadTree_2", 6.7f, 11.5f }, { "DeadTree_4", 8.0f, 12.8f },
        { "Bush_Common", 2.0f, 1.6f }, { "Bush_Leafy", 2.0f, 1.6f },     // Bush_Leafy: Bush_Common_Flowers minus its flowers
        { "Grass_Common_Short", 0.7f, 1.3f }, { "Grass_Common_Tall", 1.0f, 1.9f },
        { "Grass_Wispy_Short", 1.3f, 1.1f }, { "Grass_Wispy_Tall", 1.6f, 1.7f },
        { "Flower_3_Group", 1.6f, 2.1f }, { "Flower_3_Single", 0.9f, 2.1f },
        { "Flower_4_Group", 1.8f, 2.5f }, { "Flower_4_Single", 1.1f, 2.4f },
        { "Clover_1", 0.8f, 1.1f }, { "Clover_2", 0.9f, 1.3f },
        { "Petal_1", 0.5f, 0.2f }, { "Petal_2", 0.7f, 0.2f }, { "Petal_3", 0.6f, 0.2f }, { "Petal_5", 0.8f, 0.3f },
        { "Fern_1", 9.1f, 2.7f }, { "Plant_1", 1.4f, 1.0f }, { "Plant_7", 1.1f, 0.3f },
        { "Mushroom_Common", 0.8f, 0.5f }, { "Mushroom_Laetiporus", 1.4f, 0.8f },
        { "Pebble_Round_1", 0.5f, 0.1f }, { "Pebble_Round_3", 0.5f, 0.1f }, { "Pebble_Round_5", 0.4f, 0.1f },
        { "Pebble_Square_1", 0.4f, 0.1f }, { "Pebble_Square_3", 0.4f, 0.2f }, { "Pebble_Square_5", 0.5f, 0.2f },
        { "RockPath_Round_Wide", 2.1f, 0.1f }, { "RockPath_Round_Thin", 2.1f, 0.1f },
        { "RockPath_Round_Small_1", 1.5f, 0.1f }, { "RockPath_Round_Small_2", 1.4f, 0.1f },
        { "Rock_Medium_1", 3.2f, 2.3f }, { "Rock_Medium_2", 3.1f, 1.9f }, { "Rock_Medium_3", 3.5f, 2.3f },
        // Dungeon kit (index 50 on). Floor props stand on their base; wall pieces hang from the wall
        // face at z = 0 and stick out along +z. Sizes are in kit units (4 = one tile).
        { "barrel_large", 1.8f, 2.0f, kDungeonDir }, { "barrel_small", 1.0f, 1.0f, kDungeonDir },
        { "barrel_small_stack", 1.9f, 1.8f, kDungeonDir }, { "box_large", 1.5f, 1.5f, kDungeonDir },
        { "box_small", 1.0f, 1.0f, kDungeonDir }, { "crates_stacked", 2.2f, 2.1f, kDungeonDir },
        { "keg", 2.0f, 2.1f, kDungeonDir }, { "trunk_small_A", 0.7f, 0.5f, kDungeonDir },
        { "trunk_medium_A", 1.0f, 0.7f, kDungeonDir }, { "candle_triple", 0.5f, 0.9f, kDungeonDir },
        { "candle_melted", 0.35f, 0.7f, kDungeonDir }, { "bottle_A_brown", 0.4f, 0.9f, kDungeonDir },
        { "torch_mounted", 0.6f, 1.1f, kDungeonDir },
        { "banner_red", 1.5f, 3.7f, kDungeonDir }, { "banner_blue", 1.5f, 3.7f, kDungeonDir },
        { "banner_patternA_yellow", 1.5f, 3.7f, kDungeonDir }, { "banner_shield_red", 2.3f, 3.7f, kDungeonDir },
        { "banner_thin_green", 1.1f, 3.7f, kDungeonDir },
        { "sword_shield", 2.3f, 1.7f, kDungeonDir }, { "shelf_small_candles", 1.0f, 1.0f, kDungeonDir },
        // Dungeon tiles (index 70 on): a 4 x 4 floor tile (top at y 0.05) and a 4 wide, 4 high,
        // 1 deep wall face centred on z = 0
        { "floor_tile_large", 4.0f, 0.15f, kDungeonDir }, { "floor_tile_large_rocks", 4.0f, 0.3f, kDungeonDir },
        { "wall", 4.0f, 4.0f, kDungeonDir }, { "wall_cracked", 4.0f, 4.0f, kDungeonDir },
        // Dark forest floor (index 74 on), the Stylized Nature Pack. The plants first (fireflies
        // settle over 74-79), then the ground clutter, the wall pieces and the trees.
        { "Grass_Tuft_A", 2.9f, 1.3f, kForestDir }, { "Grass_Patch_A", 3.1f, 1.0f, kForestDir },
        { "Fern_A", 5.6f, 1.3f, kForestDir }, { "Clover_Patch_A", 1.9f, 1.2f, kForestDir },
        { "Plant_Leafy_A", 3.4f, 1.3f, kForestDir }, { "Bush_Plain_A", 11.2f, 5.0f, kForestDir },
        { "Mushroom_Red_A", 2.2f, 1.6f, kForestDir }, { "Branch_A", 7.0f, 1.2f, kForestDir },
        { "Rock_Flat_A", 4.3f, 0.6f, kForestDir }, { "Rock_Medium_A", 3.2f, 1.7f, kForestDir },
        { "Rock_Boulder_A", 6.0f, 3.9f, kForestDir }, { "Stump_A", 3.4f, 1.6f, kForestDir },
        { "Log_A", 6.3f, 2.4f, kForestDir },
        { "Sapling_A", 5.6f, 6.8f, kForestDir }, { "Tree_Pine_B", 30.1f, 45.8f, kForestDir },
        { "Tree_Medium_A", 40.2f, 43.7f, kForestDir },
        { "Flower_Daisy_A", 1.6f, 1.8f, kForestDir }, { "Flower_Tulip_Red", 1.9f, 2.4f, kForestDir },
        { "Lily_Pad_A", 2.5f, 0.1f, kForestDir },
    };
    const int kKindCount = (int)(sizeof(kKinds) / sizeof(kKinds[0]));
    static_assert(sizeof(kKinds) / sizeof(kKinds[0]) == 93, "the kind index constants below must match the table");

    // Groups: first index and count in kKinds
    struct Group { int first, count; };
    const Group kCommonTrees{ 0, 5 }, kPines{ 5, 5 }, kTwisted{ 10, 3 }, kDead{ 13, 3 };
    const Group kBushes{ 16, 2 }, kGrass{ 18, 4 }, kGreenGrass{ 18, 2 }, kFlowers{ 22, 4 }, kClovers{ 26, 2 }, kPetals{ 28, 4 };
    const int kFern = 32, kPlant = 33, kPlantFlat = 34;
    const Group kMushrooms{ 35, 2 }, kPebbles{ 37, 6 }, kPathWide{ 43, 2 }, kPathSmall{ 45, 2 }, kRocks{ 47, 3 };
    // Dungeon kit
    const int kBarrelLarge = 50, kBarrelSmall = 51, kBarrelStack = 52, kBoxLarge = 53, kBoxSmall = 54, kCrates = 55;
    const int kKeg = 56, kTrunkSmall = 57, kTrunkMedium = 58, kCandles = 59, kCandleMelted = 60, kBottle = 61;
    const int kWallTorch = 62, kSwordShield = 68, kCandleShelf = 69;
    const Group kBanners{ 63, 5 };
    const int kFloorTile = 70, kFloorRocks = 71, kWallFace = 72, kWallCracked = 73;
    bool KitTile(int k) { return k >= kFloorTile && k <= kWallCracked; }
    // Dark forest
    const int kFGrassTuft = 74, kFGrassPatch = 75, kFFern = 76, kFClover = 77, kFPlant = 78, kFBush = 79;
    const int kFMushroom = 80, kFBranch = 81, kFRockFlat = 82, kFRockMedium = 83, kFBoulder = 84;
    const int kFStump = 85, kFLog = 86, kFSapling = 87, kFPine = 88, kFTreeMedium = 89;
    const int kFDaisy = 90, kFTulip = 91, kFLily = 92;
    const Group kForestPlants{ 74, 6 };     // grass, fern, clover, leafy plant, bush (fireflies)
    bool ForestKind(int k) { return k >= kFGrassTuft && k <= kFLily; }
    const float kKitScale = 0.25f;      // the kit is 4 units to a tile; the map is 1

    const char* kModelDir = "asset\\model\\Nature\\OBJ\\";
    const int kMaxInstances = 1024;     // instance buffer size; a bigger batch is drawn in parts
    const char* kCutoutPS = "shader\\cutoutPS.cso";

    // Not placed any more (no flowers wanted, and clover has little flowers), so not loaded either
    bool Unused(int k)
    {
        return (k >= kFlowers.first && k < kFlowers.first + kFlowers.count) ||
               (k >= kClovers.first && k < kClovers.first + kClovers.count) ||
               (k >= kPetals.first && k < kPetals.first + kPetals.count) ||
               k == kFDaisy || k == kFTulip || k == kFLily;     // too bright for the dark forest
    }

    // Kinds that bend when walked through: grass, flowers, clover, fern, plant (and the forest's)
    bool SwayKind(int k)
    {
        return (k >= kGrass.first && k < kClovers.first + kClovers.count) || k == kFern || k == kPlant ||
               (k >= kFGrassTuft && k <= kFPlant);
    }

    // Forest floor colours (instance colour, times each copy's tint): a cold blue shift (the leaf
    // textures are dark already; the darkness comes from the light), the mushrooms turned violet
    void ForestColor(int k, float out[3])
    {
        static const float plants[3] = { 0.80f, 0.92f, 1.00f };
        static const float trees[3]  = { 0.78f, 0.88f, 1.00f };
        static const float wood[3]   = { 0.72f, 0.70f, 0.85f };
        static const float stone[3]  = { 0.70f, 0.72f, 0.86f };
        static const float shroom[3] = { 0.85f, 0.50f, 1.00f };
        const float* c = plants;
        if (k == kFMushroom)                                    c = shroom;
        else if (k == kFBranch || k == kFStump || k == kFLog)   c = wood;
        else if (k >= kFRockFlat && k <= kFBoulder)            c = stone;
        else if (k == kFBush || k >= kFSapling)                c = trees;
        out[0] = c[0]; out[1] = c[1]; out[2] = c[2];
    }

    void ModelPath(int k, char* out, size_t size)
    {
        snprintf(out, size, "%s%s.obj", kKinds[k].dir ? kKinds[k].dir : kModelDir, kKinds[k].name);
    }

    bool FileExists(const char* path)
    {
        FILE* f = fopen(path, "rb");
        if (!f)
            return false;
        fclose(f);
        return true;
    }
}

TownDecor::Settings& TownDecor::GetSettings() { return g_Settings; }

void TownDecor::Init(GameObject* owner)
{
    m_Owner = owner;
    if (FileExists(kCutoutPS))          // built from cutoutPS.hlsl; without it: alpha-to-coverage
        Renderer::CreatePixelShader(&m_CutoutPS, kCutoutPS);
    Renderer::CreatePixelShader(&m_ShadowPS, "shader\\shadowAlphaPS.cso");

    CreateInstancing();

    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;      // leaf and grass cards are single planes seen from both sides
    rd.DepthClipEnable = TRUE;
    Renderer::GetDevice()->CreateRasterizerState(&rd, &m_NoCull);
}

void TownDecor::Uninit()
{
    for (ModelRenderer*& m : m_Models)
    {
        delete m;                       // the meshes stay in ModelRenderer's pool (freed by UnloadAll)
        m = nullptr;
    }
    m_Models.clear();
    m_Props.clear();
    m_Loaded = false;
    m_ForestLoaded = false;
    SafeRelease(m_CutoutPS);
    SafeRelease(m_ShadowPS);
    SafeRelease(m_NoCull);
    SafeRelease(m_InstVS);
    SafeRelease(m_InstLayout);
    SafeRelease(m_InstVB);
}

// instancedVS with the two-buffer input layout Juice uses (slot 0: the model's VERTEX_3D,
// slot 1: one Instance per copy). Optional: without the shader, props draw one by one.
void TownDecor::CreateInstancing()
{
    FILE* file = fopen("shader\\instancedVS.cso", "rb");
    if (!file)
        return;
    fseek(file, 0, SEEK_END);
    const long size = ftell(file);
    fseek(file, 0, SEEK_SET);
    std::vector<char> code(size > 0 ? (size_t)size : 0);
    const bool ok = size > 0 && fread(code.data(), 1, code.size(), file) == code.size();
    fclose(file);
    if (!ok)
        return;
    ID3D11Device* device = Renderer::GetDevice();
    device->CreateVertexShader(code.data(), code.size(), nullptr, &m_InstVS);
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

    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.ByteWidth = sizeof(Instance) * kMaxInstances;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    device->CreateBuffer(&bd, nullptr, &m_InstVB);
    m_Batch.reserve(kMaxInstances);
}

// The town and dungeon models on the first build; the forest's only when a forest floor is built
// (Tree_Medium_A alone is a 9 MB file, so the town does not wait for them)
void TownDecor::LoadModels(bool forest)
{
    if (m_Loaded && (!forest || m_ForestLoaded))
        return;
    if (!m_Loaded)
        m_Models.assign(kKindCount, nullptr);
    const bool first = !m_Loaded;
    m_Loaded = true;
    if (forest)
        m_ForestLoaded = true;
    char path[260];
    for (int k = 0; k < kKindCount; k++)
    {
        if (Unused(k) || m_Models[k] || (ForestKind(k) ? !forest : !first))
            continue;
        ModelPath(k, path, sizeof(path));
        if (!FileExists(path))
            continue;                   // the loader asserts on a missing file: skip it instead
        m_Models[k] = new ModelRenderer(m_Owner);
        m_Models[k]->Load(path, false); // Blender UVs: no U flip
    }
}

// Title screen: load every model on a background thread, so the town appears without a wait
void TownDecor::PreloadModels()
{
    std::vector<std::string> files;
    char path[260];
    for (int pass = 0; pass < 2; pass++)        // the forest's last: the town needs the others first
        for (int k = 0; k < kKindCount; k++)
        {
            if (Unused(k) || ForestKind(k) != (pass == 1))
                continue;
            ModelPath(k, path, sizeof(path));
            if (FileExists(path))
                files.push_back(path);
        }
    ModelRenderer::PreloadAsync(files, false);  // same key as Load(path, false) in LoadModels
}

// A random plant within radius of (x, z) (fireflies sit over grass, ferns, low plants and bushes)
bool TownDecor::RandomGrassNear(float x, float z, float radius, float& outX, float& outZ, uint32_t roll) const
{
    if (!Ready() || m_KindStart.size() != (size_t)kKindCount + 1)
        return false;
    // each kind's copies are a contiguous run in the sorted list; try a few random ones. Bushes,
    // ferns and low plants count too, so the thinner grass still leaves fireflies plenty of spots
    const int ranges[4][2] = { { m_KindStart[kBushes.first], m_KindStart[kBushes.first + kBushes.count] },
                               { m_KindStart[kGrass.first], m_KindStart[kGrass.first + kGrass.count] },
                               { m_KindStart[kFern], m_KindStart[kPlantFlat + 1] },
                               { m_KindStart[kForestPlants.first], m_KindStart[kForestPlants.first + kForestPlants.count] } };
    int total = 0;
    for (const auto& r : ranges)
        total += r[1] - r[0];
    if (total <= 0)
        return false;
    for (int tries = 0; tries < 24; tries++)
    {
        roll = roll * 1664525u + 1013904223u;
        int n = (int)(roll % (uint32_t)total);
        int index = 0;
        for (const auto& r : ranges)
        {
            if (n < r[1] - r[0]) { index = r[0] + n; break; }
            n -= r[1] - r[0];
        }
        const Prop& p = m_Props[index];
        const float dx = p.x - x, dz = p.z - z;
        if (dx * dx + dz * dz <= radius * radius)
        {
            outX = p.x;
            outZ = p.z;
            return true;
        }
    }
    return false;
}

// ------------------------------------------------------------------------------- placement

void TownDecor::Build(uint32_t seed, const Layout& L, std::vector<uint8_t>& solid)
{
    m_Props.clear();
    m_Rocks.clear();
    if (!g_Settings.enabled)
        return;
    LoadModels();

    std::mt19937 rng(seed ^ 0xDEC0u);
    auto rnd = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); };
    auto chance = [&](float p) { return rnd(0.0f, 1.0f) < p; };
    auto pick = [&](const Group& g) { return g.first + (int)(rng() % (uint32_t)g.count); };
    const float density = std::max(0.2f, std::min(2.0f, g_Settings.density));

    // kind -> scale so the model reaches this height (or width for flat things)
    auto add = [&](int kind, float x, float z, float size, bool byWidth, float yaw)
    {
        if (kind < 0 || kind >= kKindCount || !m_Models[kind])
            return false;
        const KindDef& d = kKinds[kind];
        const float scale = size / (byWidth ? d.width : d.height);
        m_Props.push_back({ (uint8_t)kind, x, z, yaw, scale });
        return true;
    };
    auto anyYaw = [&]() { return rnd(0.0f, XM_2PI); };
    // Bush_Common has red autumn leaves: an accent now and then, the green leafy bush otherwise
    auto bush = [&]() { return chance(0.2f) ? kBushes.first : kBushes.first + 1; };

    const float fx0 = (float)L.x0, fx1 = (float)L.x1 + 1.0f;     // field edges in world units
    const float fz0 = (float)L.z0, fz1 = (float)L.z1 + 1.0f;
    const float pathX = L.gateX + 0.5f;
    auto inField = [&](float x, float z) { return x >= fx0 && x < fx1 && z >= fz0 && z < fz1; };
    // How far outside the hedge ring (the tiles just around the field) a point is, in tiles
    auto outside = [&](float x, float z)
    {
        const float dx = std::max(fx0 - 1.0f - x, x - (fx1 + 1.0f));
        const float dz = std::max(fz0 - 1.0f - z, z - (fz1 + 1.0f));
        return std::max(dx, dz);
    };
    // Clear spots in the field: the path, around the start, in front of the gate
    auto keepClear = [&](float x, float z, float margin)
    {
        if (fabsf(x - pathX) < 0.9f + margin && z > L.startZ - 1.5f && z < L.gateZ + 1.0f)
            return true;
        const float sx = x - (L.startX + 0.5f), sz = z - (L.startZ + 0.5f);
        if (sx * sx + sz * sz < (1.8f + margin) * (1.8f + margin))
            return true;
        return fabsf(x - pathX) < 2.6f + margin && z > L.gateZ - 2.0f;
    };
    // Small props already placed in the field, so beds and tufts do not pile up
    std::vector<XMFLOAT3> fieldSpots;   // x, z, radius
    auto fieldFree = [&](float x, float z, float r)
    {
        for (const XMFLOAT3& s : fieldSpots)
        {
            const float dx = x - s.x, dz = z - s.y;
            if (dx * dx + dz * dz < (r + s.z) * (r + s.z))
                return false;
        }
        return true;
    };
    auto markSolid = [&](float x, float z)
    {
        const int tx = (int)floorf(x), tz = (int)floorf(z);
        if (tx >= 0 && tz >= 0 && tx < L.w && tz < L.h)
            solid[tz * L.w + tx] = 1;
    };

    // ---- 1. Forest outside the hedges: a jittered grid of trees with bushes and ferns between.
    // The camera looks north from the south, so trees south of the field are kept lower (a tall
    // one there would hide the bottom rows of the field).
    const float step = 2.1f / sqrtf(density);
    // It runs margin tiles past the map edge too, so the camera never looks past the world
    // (the floor quad is extended the same way); culling skips whatever is off screen.
    const float m = (float)L.margin;
    for (float gz = 0.6f - m; gz < L.h + m - 0.4f; gz += step)
        for (float gx = 0.6f - m; gx < L.w + m - 0.4f; gx += step)
        {
            const float x = gx + rnd(-0.5f, 0.5f) * step, z = gz + rnd(-0.5f, 0.5f) * step;
            if (x < 0.4f - m || z < 0.4f - m || x > L.w + m - 0.4f || z > L.h + m - 0.4f)
                continue;
            const float out = outside(x, z);
            if (out < 0.8f)
                continue;               // too close to the hedge: bushes go there
            const bool south = z < fz0 - 1.0f && x > fx0 - 3.0f && x < fx1 + 3.0f;
            int kind;
            float height;
            const float roll = rnd(0.0f, 1.0f);
            if (!south && out > 3.0f && roll < 0.08f)       { kind = pick(kTwisted);     height = rnd(4.4f, 5.2f); }
            else if (!south && out > 1.5f && roll < 0.13f)  { kind = pick(kDead);        height = rnd(3.2f, 3.8f); }
            else if (roll < 0.58f)                          { kind = pick(kCommonTrees); height = rnd(2.8f, 3.6f); }
            else                                            { kind = pick(kPines);       height = rnd(3.0f, 3.8f); }
            if (south)
                height = std::min(height, 2.2f + (fz0 - 1.0f - z) * 0.6f);    // lower the closer to the field
            add(kind, x, z, height, false, anyYaw());

            // Undergrowth beside it
            const float ux = x + rnd(0.7f, 1.1f) * (chance(0.5f) ? 1.0f : -1.0f);
            const float uz = z + rnd(-0.6f, 0.6f);
            if (outside(ux, uz) < 0.6f)
                continue;
            const float u = rnd(0.0f, 1.0f);
            if (u < 0.40f)      add(bush(), ux, uz, rnd(0.6f, 0.85f), false, anyYaw());
            else if (u < 0.60f) add(kFern, ux, uz, rnd(1.0f, 1.4f), true, anyYaw());
            else if (u < 0.80f) add(pick(kGrass), ux, uz, rnd(0.35f, 0.5f), false, anyYaw());
            else if (u < 0.97f) add(pick(kMushrooms), ux, uz, rnd(0.2f, 0.3f), false, anyYaw());
            else                add(pick(kRocks), ux, uz, rnd(0.7f, 1.1f), true, anyYaw());     // a rare rock
        }

    // ---- 2. Bushes hugging the outside of the hedge ring (softens the straight hedge line)
    for (float x = fx0 - 1.5f; x <= fx1 + 1.5f; x += rnd(1.1f, 1.6f))
    {
        if (chance(0.75f) && fabsf(x - pathX) > 1.5f)   // the gate stays visible from the north side
            add(bush(), x, fz1 + 1.5f + rnd(0.0f, 0.3f), rnd(0.75f, 0.95f), false, anyYaw());
        if (chance(0.6f))
            add(bush(), x, fz0 - 1.6f - rnd(0.0f, 0.2f), rnd(0.55f, 0.7f), false, anyYaw());
    }
    for (float z = fz0 - 0.5f; z <= fz1 + 0.5f; z += rnd(1.1f, 1.6f))
    {
        if (chance(0.75f))
            add(bush(), fx0 - 1.5f - rnd(0.0f, 0.3f), z, rnd(0.7f, 0.95f), false, anyYaw());
        if (chance(0.75f))
            add(bush(), fx1 + 1.5f + rnd(0.0f, 0.3f), z, rnd(0.7f, 0.95f), false, anyYaw());
    }

    // ---- 3. Two dead trees flanking the gate outside the hedge: the way down looks ominous
    add(kDead.first, pathX - 3.6f, fz1 + 2.2f, 3.6f, false, rnd(0.0f, XM_2PI));
    add(kDead.first + 2, pathX + 3.8f, fz1 + 2.4f, 3.9f, false, rnd(0.0f, XM_2PI));

    // ---- 4. Stone path from the start to the gate
    for (float z = L.startZ - 0.6f; z < L.gateZ - 0.2f; z += rnd(0.85f, 1.0f))
    {
        const float yaw = (rng() % 4) * XM_PIDIV2 + rnd(-0.2f, 0.2f);
        add(pick(kPathWide), pathX + rnd(-0.12f, 0.12f), z, rnd(1.05f, 1.2f), true, yaw);
        fieldSpots.push_back(XMFLOAT3(pathX, z, 0.6f));
    }
    // a few loose stones around the start, where the path begins
    for (int i = 0; i < 4; i++)
    {
        const float a = rnd(0.0f, XM_2PI);
        const float x = L.startX + 0.5f + cosf(a) * rnd(1.0f, 1.6f), z = L.startZ + 0.5f + sinf(a) * rnd(1.0f, 1.6f);
        add(pick(kPathSmall), x, z, rnd(0.55f, 0.75f), true, anyYaw());
    }

    // ---- 5. Rocks with mushrooms beside the gate (solid)
    const float rockSpots[][2] = { { pathX - 3.3f, (float)L.gateZ - 0.4f }, { pathX + 3.4f, (float)L.gateZ - 0.6f } };
    for (const auto& r : rockSpots)
    {
        add(pick(kRocks), r[0], r[1], rnd(0.95f, 1.1f), true, anyYaw());
        markSolid(r[0], r[1]);
        fieldSpots.push_back(XMFLOAT3(r[0], r[1], 0.9f));
        for (int m = 0; m < 3; m++)
            add(pick(kMushrooms), r[0] + rnd(-0.8f, 0.8f), r[1] - rnd(0.5f, 0.8f), rnd(0.18f, 0.28f), false, anyYaw());
    }

    // ---- 6. Bushes in the field corners (solid), a little grass in front of them
    const int corners[4][2] = { { L.x0, L.z0 }, { L.x1, L.z0 }, { L.x0, L.z1 }, { L.x1, L.z1 } };
    for (const auto& c : corners)
    {
        const int dx = c[0] == L.x0 ? 1 : -1, dz = c[1] == L.z0 ? 1 : -1;
        const int tiles[3][2] = { { c[0], c[1] }, { c[0] + dx, c[1] }, { c[0], c[1] + dz } };
        for (int t = 0; t < 3; t++)
        {
            if (t > 0 && !chance(0.7f))
                continue;
            const float x = tiles[t][0] + 0.5f, z = tiles[t][1] + 0.5f;
            if (keepClear(x, z, 0.0f))
                continue;
            add(bush(), x + rnd(-0.1f, 0.1f), z + rnd(-0.1f, 0.1f), rnd(0.8f, 0.95f), false, anyYaw());
            markSolid(x, z);
            fieldSpots.push_back(XMFLOAT3(x, z, 0.7f));
        }
        const float fx = c[0] + 0.5f + dx * 1.6f, fz = c[1] + 0.5f + dz * 1.4f;
        add(pick(kGreenGrass), fx, fz, rnd(0.4f, 0.5f), false, anyYaw());
        add(pick(kGreenGrass), fx + dx * 0.6f, fz - dz * 0.4f, rnd(0.3f, 0.4f), false, anyYaw());
        fieldSpots.push_back(XMFLOAT3(fx, fz, 0.6f));
    }

    // ---- 7. A few clumps of tall grass (no flowers or clover: clover has little flowers)
    const int beds = (int)(4 * density + 0.5f);
    for (int b = 0, tries = 0; b < beds && tries < 200; tries++)
    {
        const float cx = rnd(fx0 + 1.5f, fx1 - 1.5f), cz = rnd(fz0 + 1.5f, fz1 - 1.5f);
        if (keepClear(cx, cz, 1.0f) || !fieldFree(cx, cz, 1.6f))
            continue;
        b++;
        const int n = 2 + (int)(rng() % 3);
        for (int i = 0; i < n; i++)
        {
            const float a = rnd(0.0f, XM_2PI), r = rnd(0.0f, 0.9f);
            const float x = cx + cosf(a) * r, z = cz + sinf(a) * r;
            add(pick(kGreenGrass), x, z, rnd(0.4f, 0.55f), false, anyYaw());
        }
        fieldSpots.push_back(XMFLOAT3(cx, cz, 1.2f));
    }

    // ---- 8. Grass tufts, low plants and pebbles scattered thinly over the field
    const int tufts = (int)(35 * density);
    for (int i = 0, tries = 0; i < tufts && tries < tufts * 6; tries++)
    {
        const float x = rnd(fx0 + 0.2f, fx1 - 0.2f), z = rnd(fz0 + 0.2f, fz1 - 0.2f);
        if (keepClear(x, z, -0.4f) || !fieldFree(x, z, 0.35f))
            continue;
        i++;
        const float u = rnd(0.0f, 1.0f);
        if (u < 0.75f)      add(pick(chance(0.85f) ? kGreenGrass : kGrass), x, z, rnd(0.3f, 0.45f), false, anyYaw());   // wispy grass is golden
        else if (u < 0.92f) add(kPlantFlat, x, z, rnd(0.45f, 0.6f), true, anyYaw());
        else                add(pick(kPebbles), x, z, rnd(0.18f, 0.26f), true, anyYaw());     // a few pebbles
        fieldSpots.push_back(XMFLOAT3(x, z, 0.3f));
    }

    // ---- 9. Ferns and plants along the inside of the hedges (not in front of the gate)
    auto edgePlant = [&](float x, float z)
    {
        if (!inField(x, z) || keepClear(x, z, 0.0f) || !fieldFree(x, z, 0.4f) || !chance(0.35f * density))
            return;
        if (chance(0.5f)) add(kFern, x, z, rnd(0.8f, 1.1f), true, anyYaw());
        else              add(kPlant, x, z, rnd(0.35f, 0.5f), false, anyYaw());
        fieldSpots.push_back(XMFLOAT3(x, z, 0.4f));
    };
    for (int x = L.x0; x <= L.x1; x++)
    {
        edgePlant(x + 0.5f, fz1 - 0.35f);
        edgePlant(x + 0.5f, fz0 + 0.3f);
    }
    for (int z = L.z0 + 1; z < L.z1; z++)
    {
        edgePlant(fx0 + 0.35f, z + 0.5f);
        edgePlant(fx1 - 0.35f, z + 0.5f);
    }

    FinishBuild();

    // The solid rocks in the field can be broken: remember which tile each stands on (after the
    // sort, so the prop indices stay right)
    for (int i = 0; i < (int)m_Props.size(); i++)
    {
        const Prop& p = m_Props[i];
        if (p.kind < kRocks.first || p.kind >= kRocks.first + kRocks.count || !inField(p.x, p.z))
            continue;
        const int tile = (int)floorf(p.z) * L.w + (int)floorf(p.x);
        if (tile >= 0 && tile < (int)solid.size() && solid[tile])
            m_Rocks.push_back({ tile, i });
    }
}

int TownDecor::RockAt(int tileIndex) const
{
    for (int r = 0; r < (int)m_Rocks.size(); r++)
        if (m_Rocks[r].tile == tileIndex && !m_Props[m_Rocks[r].prop].hidden)
            return r;
    return -1;
}

bool TownDecor::RockInfo(int rock, int& tile, int& model, float world[16]) const
{
    if (rock < 0 || rock >= (int)m_Rocks.size())
        return false;
    const Prop& p = m_Props[m_Rocks[rock].prop];
    if (!Visible(p))
        return false;
    tile = m_Rocks[rock].tile;
    model = p.kind - kRocks.first;
    PropWorld(m_Rocks[rock].prop, world);
    return true;
}

void TownDecor::HideRock(int rock)
{
    if (rock >= 0 && rock < (int)m_Rocks.size())
        m_Props[m_Rocks[rock].prop].hidden = true;
}

// Dungeon floor: a few patches of growth around random open tiles (thick in the middle, thinning
// out at the edge), plus the odd lone tuft. Mostly green grass and clover; ferns and plants where
// the floor meets a wall, mushrooms and pebbles here and there. Nothing blocks movement.
void TownDecor::BuildCave(uint32_t seed, int floorNo, int w, int h, const std::vector<uint8_t>& open,
                          const std::vector<uint8_t>& wall, bool forest)
{
    m_Props.clear();
    m_WallLights.clear();
    m_Rocks.clear();
    if (!g_Settings.enabled || (int)open.size() != w * h)
        return;
    LoadModels(forest);
    if (forest)
    {
        if ((int)wall.size() == w * h)
            BuildForest(seed, floorNo, w, h, open, wall);
        FinishBuild();
        return;
    }
    if ((g_Settings.kitFloor || g_Settings.kitWalls) && (int)wall.size() == w * h)
        BuildDungeonTiles(seed, floorNo, w, h, wall);
    if (g_Settings.caveGrass)
        BuildCaveGrass(seed, floorNo, w, h, open);
    if (g_Settings.dungeonProps && (int)wall.size() == w * h)
        BuildDungeonProps(seed, floorNo, w, h, open, wall);
    FinishBuild();
}

void TownDecor::BuildCaveGrass(uint32_t seed, int floorNo, int w, int h, const std::vector<uint8_t>& open)
{

    std::mt19937 rng(seed ^ (uint32_t)(floorNo * 0x85EBCA6Bu) ^ 0xC4FEu);
    auto rnd = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); };
    auto chance = [&](float p) { return rnd(0.0f, 1.0f) < p; };
    auto pick = [&](const Group& g) { return g.first + (int)(rng() % (uint32_t)g.count); };
    const float density = std::max(0.0f, std::min(2.0f, g_Settings.caveDensity));
    if (density <= 0.0f)
        return;
    auto add = [&](int kind, float x, float z, float size, bool byWidth)
    {
        if (kind < 0 || kind >= kKindCount || !m_Models[kind])
            return;
        const KindDef& d = kKinds[kind];
        m_Props.push_back({ (uint8_t)kind, x, z, rnd(0.0f, XM_2PI), size / (byWidth ? d.width : d.height) });
    };

    std::vector<int> tiles;
    for (int i = 0; i < w * h; i++)
        if (open[i])
            tiles.push_back(i);
    if (tiles.empty())
        return;
    auto isOpen = [&](int x, int z) { return x >= 0 && z >= 0 && x < w && z < h && open[z * w + x]; };

    // Single plants spread evenly over the open floor (no patches): about 1 tile in 20 at cover 0.3
    const float perTile = 0.15f * density;
    for (int t : tiles)
    {
        if (!chance(perTile))
            continue;                           // bare floor
        const int tx = t % w, tz = t / w;
        const float x = tx + 0.5f + rnd(-0.42f, 0.42f), z = tz + 0.5f + rnd(-0.42f, 0.42f);
        const bool byWall = !isOpen(tx - 1, tz) || !isOpen(tx + 1, tz) || !isOpen(tx, tz - 1) || !isOpen(tx, tz + 1);
        const float u = rnd(0.0f, 1.0f);
        if (byWall && u < 0.20f)
        {
            if (chance(0.5f)) add(kFern, x, z, rnd(0.8f, 1.1f), true);
            else              add(kPlant, x, z, rnd(0.35f, 0.5f), false);
        }
        else if (u < 0.80f) add(pick(chance(0.9f) ? kGreenGrass : kGrass), x, z, rnd(0.28f, 0.42f), false);
        else if (u < 0.90f) add(pick(kMushrooms), x, z, rnd(0.18f, 0.28f), false);
        else if (u < 0.97f) add(kPlantFlat, x, z, rnd(0.4f, 0.55f), true);
        else                add(pick(kPebbles), x, z, rnd(0.18f, 0.26f), true);     // a rare pebble
    }
}

// The dark forest floor. Wall tiles are not drawn as walls here: what stands on them is the wall.
// The camera looks toward +z, so a tall tree hides the tile just north of it: wall tiles with open
// ground right north of them (the camera side of a clearing) get low pieces (bushes, boulders,
// stumps, logs) and the others get the trees. Wall tiles with no open neighbour stay bare (the fog
// of war never shows them). A belt of trees stands outside the map edge too. The open floor gets
// grass, ferns, clover, leafy plants, fallen branches, flat stones and red mushrooms, some glowing.
void TownDecor::BuildForest(uint32_t seed, int floorNo, int w, int h, const std::vector<uint8_t>& open,
                            const std::vector<uint8_t>& wall)
{
    std::mt19937 rng(seed ^ (uint32_t)(floorNo * 0x27D4EB2Fu) ^ 0xF0E5u);
    auto rnd = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); };
    auto chance = [&](float p) { return rnd(0.0f, 1.0f) < p; };
    auto add = [&](int kind, float x, float z, float size, bool byWidth, float yaw)
    {
        if (kind < 0 || kind >= kKindCount || !m_Models[kind])
            return false;
        const KindDef& d = kKinds[kind];
        Prop p{ (uint8_t)kind, x, z, yaw, size / (byWidth ? d.width : d.height) };
        p.tint = rnd(0.85f, 1.1f);
        m_Props.push_back(p);
        return true;
    };
    auto isWall = [&](int x, int z) { return x < 0 || z < 0 || x >= w || z >= h || wall[z * w + x]; };
    auto isOpen = [&](int x, int z) { return x >= 0 && z >= 0 && x < w && z < h && open[z * w + x]; };
    const float density = std::max(0.0f, std::min(2.0f, g_Settings.density));

    // 1. The walls: trees behind the clearings, low growth and rocks on their camera side
    int bigTrees = 0;
    const int kMaxBigTrees = 6;             // Tree_Medium_A is heavy (42k triangles): a few accents only
    for (int t = 0; t < w * h; t++)
    {
        if (!wall[t])
            continue;
        const int x = t % w, z = t / w;
        bool nearOpen = false;
        for (int dz = -1; dz <= 1; dz++)
            for (int dx = -1; dx <= 1; dx++)
                if (!isWall(x + dx, z + dz))
                    nearOpen = true;        // touches open ground (or ore, or the stairs)
        if (!nearOpen)
            continue;
        const bool front = !isWall(x, z + 1);   // open ground right north: it would hide behind a tree
        const float cx = x + 0.5f, cz = z + 0.5f;
        const float yaw = rnd(0.0f, XM_2PI);
        if (front)
        {
            // low, filling the tile: a bush most often, else a boulder, a stump or a log along the wall
            const float u = rnd(0.0f, 1.0f);
            const float jx = rnd(-0.12f, 0.12f), jz = rnd(-0.12f, 0.12f);
            if (u < 0.50f)      add(kFBush, cx + jx, cz + jz, rnd(1.15f, 1.4f), true, yaw);
            else if (u < 0.75f) add(kFBoulder, cx + jx, cz + jz, rnd(0.85f, 1.05f), true, yaw);
            else if (u < 0.87f) add(kFStump, cx + jx, cz + jz, rnd(0.6f, 0.75f), true, yaw);
            else
            {
                const bool alongX = isWall(x - 1, z) || isWall(x + 1, z);   // lie along the wall's run
                add(kFLog, cx + jx, cz + jz, rnd(1.1f, 1.3f), true, (alongX ? 0.0f : XM_PIDIV2) + rnd(-0.25f, 0.25f));
            }
            if (chance(0.25f * density))        // a fern or a rock at its foot, on the open side
                add(chance(0.6f) ? kFFern : kFRockMedium, cx + rnd(-0.3f, 0.3f), cz + 0.35f,
                    rnd(0.45f, 0.6f), true, rnd(0.0f, XM_2PI));
            continue;
        }
        // tall: mostly the dark teal pine, some bare saplings, a few big leafy trees
        const float u = rnd(0.0f, 1.0f);
        const float jx = rnd(-0.15f, 0.15f), jz = rnd(-0.15f, 0.15f);
        if (u < 0.12f && bigTrees < kMaxBigTrees && add(kFTreeMedium, cx + jx, cz + jz, rnd(2.2f, 2.7f), false, yaw))
            bigTrees++;
        else if (u < 0.40f)
            add(kFSapling, cx + jx, cz + jz, rnd(1.7f, 2.2f), false, yaw);
        else
            add(kFPine, cx + jx, cz + jz, rnd(2.0f, 2.6f), false, yaw);
        if (chance(0.45f * density))            // undergrowth at its foot
            add(kFBush, cx + rnd(-0.3f, 0.3f), cz + rnd(-0.35f, -0.1f), rnd(0.8f, 1.05f), true, rnd(0.0f, XM_2PI));
    }

    // 1b. Outside the map: three rows of forest all round, so the edge is not a drop into the dark.
    // The row just south of the map (the camera side) is bushes, so it hides nothing.
    for (int z = -3; z < h + 3; z++)
        for (int x = -3; x < w + 3; x++)
        {
            if (x >= 0 && z >= 0 && x < w && z < h)
                continue;
            if (!chance(0.7f * density))
                continue;
            const float cx = x + 0.5f + rnd(-0.25f, 0.25f), cz = z + 0.5f + rnd(-0.25f, 0.25f);
            const float yaw = rnd(0.0f, XM_2PI);
            if (z == -1 && x >= -1 && x <= w)
                add(chance(0.8f) ? kFBush : kFBoulder, cx, cz, rnd(1.1f, 1.4f), true, yaw);
            else if (chance(0.75f))
                add(kFPine, cx, cz, rnd(2.0f, 2.8f), false, yaw);
            else
                add(kFSapling, cx, cz, rnd(1.7f, 2.3f), false, yaw);
        }

    // 2. The open floor
    struct Spot { float x, z; };
    std::vector<Spot> glows;
    auto farFromGlows = [&](float x, float z)
    {
        for (const Spot& s : glows)
            if ((s.x - x) * (s.x - x) + (s.z - z) * (s.z - z) < 16.0f)
                return false;
        return true;
    };
    const int kMaxGlows = 14;
    for (int t = 0; t < w * h; t++)
    {
        if (!open[t] || !chance(0.6f * density))
            continue;
        const int tx = t % w, tz = t / w;
        const float x = tx + 0.5f + rnd(-0.4f, 0.4f), z = tz + 0.5f + rnd(-0.4f, 0.4f);
        const float yaw = rnd(0.0f, XM_2PI);
        const bool byWall = !isOpen(tx - 1, tz) || !isOpen(tx + 1, tz) || !isOpen(tx, tz - 1) || !isOpen(tx, tz + 1);
        const float u = rnd(0.0f, 1.0f);
        if (byWall && u < 0.25f)
        {
            if (chance(0.6f)) add(kFFern, x, z, rnd(0.75f, 1.0f), true, yaw);
            else              add(kFPlant, x, z, rnd(0.5f, 0.65f), true, yaw);
        }
        else if (u < 0.38f) add(kFGrassTuft, x, z, rnd(0.28f, 0.4f), false, yaw);
        else if (u < 0.55f) add(kFGrassPatch, x, z, rnd(0.2f, 0.28f), false, yaw);
        else if (u < 0.63f) add(kFClover, x, z, rnd(0.18f, 0.26f), false, yaw);
        else if (u < 0.70f) add(kFPlant, x, z, rnd(0.4f, 0.55f), true, yaw);
        else if (u < 0.76f) add(kFBranch, x, z, rnd(0.45f, 0.65f), true, yaw);
        else if (u < 0.81f) add(kFRockFlat, x, z, rnd(0.3f, 0.45f), true, yaw);
        else if (u < 0.87f && add(kFMushroom, x, z, rnd(0.2f, 0.3f), false, yaw) &&
                 (int)glows.size() < kMaxGlows && farFromGlows(x, z) && chance(0.6f))
        {
            // a glowing one: a soft magenta light just above it (TileMap::Update), steady, not a flame
            glows.push_back({ x, z });
            WallLight light{ x, 0.3f, z };
            light.rgb = 0xd060ff;
            light.radius = 1.9f;
            light.intensity = 0.7f;
            light.flicker = false;
            m_WallLights.push_back(light);
        }
    }
}

float TownDecor::KitWallHeight(int x, int z)
{
    return g_Settings.kitWallHeight + ((x * 7 + z * 13) % 5) * g_Settings.kitWallStep;
}

bool TownDecor::KitWallsLoaded() const
{
    return g_Settings.enabled && g_Settings.kitWalls && (int)m_Models.size() == kKindCount &&
           m_Models[kWallFace] != nullptr && !m_Props.empty();
}

// The kit's floor and walls. A floor tile on every tile that is not wall (open floor, ore, stairs),
// turned a random quarter so the pattern does not repeat, now and then the rocky one (kitRockyFloor). A wall face on
// every side of a wall tile that faces open ground: 0.25 deep, its outer side flush with the wall's
// side (a hair outside, so it never flickers against the baked cube), its front (+z) facing out.
void TownDecor::BuildDungeonTiles(uint32_t seed, int floorNo, int w, int h, const std::vector<uint8_t>& wall)
{
    std::mt19937 rng(seed ^ (uint32_t)(floorNo * 0x165667B1u) ^ 0x711Eu);
    auto add = [&](int kind, float x, float z, float yaw, float sy = 1.0f)
    {
        if (kind < 0 || kind >= kKindCount || !m_Models[kind])
            return;
        Prop p{ (uint8_t)kind, x, z, yaw, kKitScale };
        p.sy = sy;
        m_Props.push_back(p);
    };
    const int dx[4] = { 1, -1, 0, 0 }, dz[4] = { 0, 0, 1, -1 };
    const float depth = 0.5f * kKitScale;          // half the face's depth (1 kit unit)
    for (int t = 0; t < w * h; t++)
    {
        const int x = t % w, z = t / w;
        if (!wall[t])
        {
            if (g_Settings.kitFloor)
            {
                const bool rocky = (rng() % 1000) < (uint32_t)(g_Settings.kitRockyFloor * 1000.0f);
                add(rocky ? kFloorRocks : kFloorTile, x + 0.5f, z + 0.5f, (float)(rng() % 4) * XM_PIDIV2);
            }
            continue;
        }
        if (!g_Settings.kitWalls)
            continue;
        for (int d = 0; d < 4; d++)
        {
            const int nx = x + dx[d], nz = z + dz[d];
            if (nx < 0 || nz < 0 || nx >= w || nz >= h || wall[nz * w + nx])
                continue;                           // that side is buried in more wall
            const float out = 0.5f - depth + 0.004f;    // from the tile centre to the face's centre
            // Always as modelled (1.0 high, never stretched, so every brick row is the same size):
            // TileMap's slate band covers the wall above it, up to KitWallHeight
            add(rng() % 5 == 0 ? kWallCracked : kWallFace, x + 0.5f + dx[d] * out, z + 0.5f + dz[d] * out,
                atan2f((float)dx[d], (float)dz[d]));
        }
    }
}

// The dungeon kit along the walls. Every open tile beside a real wall may get a floor cluster
// pushed against that wall, and the wall face may get one hung piece. Torches keep 4 tiles apart,
// banners 3, so they read as placed, not sprinkled.
void TownDecor::BuildDungeonProps(uint32_t seed, int floorNo, int w, int h, const std::vector<uint8_t>& open,
                                  const std::vector<uint8_t>& wall)
{
    std::mt19937 rng(seed ^ (uint32_t)(floorNo * 0x27D4EB2Du) ^ 0xD06Eu);
    auto rnd = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); };
    auto chance = [&](float p) { return rnd(0.0f, 1.0f) < p; };
    const float density = std::max(0.0f, std::min(3.0f, g_Settings.dungeonDensity));
    auto isWall = [&](int x, int z) { return x < 0 || z < 0 || x >= w || z >= h || wall[z * w + x]; };
    auto add = [&](int kind, float x, float y, float z, float yaw, float scale)
    {
        if (kind < 0 || kind >= kKindCount || !m_Models[kind])
            return false;
        Prop p{ (uint8_t)kind, x, z, yaw, scale };
        p.y = y;
        m_Props.push_back(p);
        return true;
    };
    const int dx[4] = { 1, -1, 0, 0 }, dz[4] = { 0, 0, 1, -1 };
    struct Spot { float x, z; };
    std::vector<Spot> torches, banners;
    auto farFrom = [](const std::vector<Spot>& list, float x, float z, float d)
    {
        for (const Spot& s : list)
            if ((s.x - x) * (s.x - x) + (s.z - z) * (s.z - z) < d * d)
                return false;
        return true;
    };

    for (int t = 0; t < w * h; t++)
    {
        if (!open[t])
            continue;
        const int tx = t % w, tz = t / w;
        int sides[4], n = 0;
        for (int d = 0; d < 4; d++)
            if (isWall(tx + dx[d], tz + dz[d]))
                sides[n++] = d;
        if (n == 0)
            continue;
        const int d = sides[rng() % (uint32_t)n];      // the wall this tile's props lean on
        const float cx = tx + 0.5f, cz = tz + 0.5f;
        const float wx = (float)dx[d], wz = (float)dz[d];   // toward the wall
        const float px = -wz, pz = wx;                      // along the wall
        const float faceYaw = atan2f(-wx, -wz);             // +z of a hung piece points away from the wall

        // ---- a cluster on the floor, against the wall
        if (chance(0.11f * density))
        {
            const float u = rnd(0.0f, 1.0f);
            auto at = [&](float along, float in) { return Spot{ cx + wx * in + px * along, cz + wz * in + pz * along }; };
            auto put = [&](int kind, Spot s, float size)
            {
                add(kind, s.x, 0.0f, s.z, rnd(0.0f, XM_2PI), kKitScale * size);
            };
            if (u < 0.30f)
            {   // barrels: a big one with a small one or two beside it
                put(kBarrelLarge, at(rnd(-0.1f, 0.1f), 0.22f), rnd(0.9f, 1.05f));
                if (chance(0.7f)) put(kBarrelSmall, at(0.32f, 0.3f), rnd(0.9f, 1.1f));
                if (chance(0.4f)) put(kBarrelSmall, at(-0.3f, 0.32f), rnd(0.9f, 1.1f));
            }
            else if (u < 0.55f)
            {   // crates
                if (chance(0.4f)) put(kCrates, at(0.0f, 0.2f), rnd(0.85f, 1.0f));
                else
                {
                    put(kBoxLarge, at(-0.12f, 0.24f), rnd(0.9f, 1.05f));
                    if (chance(0.7f)) put(kBoxSmall, at(0.28f, 0.3f), rnd(0.85f, 1.05f));
                }
            }
            else if (u < 0.68f) put(chance(0.5f) ? kKeg : kBarrelStack, at(0.0f, 0.24f), rnd(0.85f, 1.0f));
            else if (u < 0.82f)
            {   // a trunk set square to the wall
                add(chance(0.5f) ? kTrunkMedium : kTrunkSmall, cx + wx * 0.3f, 0.0f, cz + wz * 0.3f,
                    faceYaw + rnd(-0.15f, 0.15f), kKitScale * rnd(0.95f, 1.1f));
            }
            else
            {   // candles and a bottle
                put(chance(0.6f) ? kCandles : kCandleMelted, at(rnd(-0.2f, 0.2f), 0.36f), rnd(0.9f, 1.1f));
                if (chance(0.6f)) put(kBottle, at(0.25f, 0.34f), rnd(0.8f, 1.0f));
                if (chance(0.4f)) put(kCandleMelted, at(-0.25f, 0.38f), rnd(0.8f, 1.0f));
            }
        }

        // ---- one piece hung on that wall face (a hair off the face, so it never sinks into it)
        const float fx = cx + wx * 0.49f, fz = cz + wz * 0.49f;
        const float u = rnd(0.0f, 1.0f);
        if (u < 0.07f * density && farFrom(torches, fx, fz, 4.0f))
        {
            if (add(kWallTorch, fx, 0.62f, fz, faceYaw, kKitScale))
            {
                torches.push_back({ fx, fz });
                m_WallLights.push_back({ fx - wx * 0.14f, 0.78f, fz - wz * 0.14f });   // the flame
            }
        }
        else if (u < 0.12f * density && farFrom(banners, fx, fz, 3.0f) && farFrom(torches, fx, fz, 1.0f))
        {
            const int kind = kBanners.first + (int)(rng() % (uint32_t)kBanners.count);
            if (add(kind, fx, 0.0f, fz, faceYaw, kKitScale))
                banners.push_back({ fx, fz });
        }
        else if (u < 0.135f * density && farFrom(torches, fx, fz, 1.0f))
            add(kSwordShield, fx, 0.55f, fz, faceYaw, kKitScale);
        else if (u < 0.15f * density && farFrom(torches, fx, fz, 1.0f))
            add(kCandleShelf, fx, 0.5f, fz, faceYaw, kKitScale);
    }
}

void TownDecor::FinishBuild()
{
    // Same models together: each model's buffers are bound once per run
    std::stable_sort(m_Props.begin(), m_Props.end(), [](const Prop& a, const Prop& b) { return a.kind < b.kind; });
    // where each kind starts, so instancing can walk one model's copies at a time
    m_Sway.assign(m_Props.size(), Sway{ 0.0f, 0.0f, 0.0f, 0.0f });
    m_KindStart.assign(kKindCount + 1, (int)m_Props.size());
    for (int i = (int)m_Props.size() - 1; i >= 0; i--)
        m_KindStart[m_Props[i].kind] = i;
    for (int k = kKindCount - 1; k >= 0; k--)
        m_KindStart[k] = std::min(m_KindStart[k], m_KindStart[k + 1]);
}

// ------------------------------------------------------------------------------- sway

// Each swaying prop has a spring: the player inside swayRadius pushes its top away (harder the
// closer), the spring pulls it back upright, and the damping is low enough to wobble once or
// twice after the player has passed. Props at rest with no push are skipped.
void TownDecor::Update(float playerX, float playerZ, float dt)
{
    m_Time += dt;
    if (!Ready() || !g_Settings.sway || m_Sway.size() != m_Props.size())
        return;
    const float stiffness = 70.0f, damping = 7.0f;
    const float r = std::max(0.1f, g_Settings.swayRadius);
    const float push = 0.65f * g_Settings.swayStrength;
    for (size_t i = 0; i < m_Props.size(); i++)
    {
        const Prop& p = m_Props[i];
        if (!SwayKind(p.kind))
            continue;
        Sway& s = m_Sway[i];
        float tx = 0.0f, tz = 0.0f;
        const float dx = p.x - playerX, dz = p.z - playerZ;
        const float d2 = dx * dx + dz * dz;
        if (d2 < r * r)
        {
            const float d = sqrtf(d2);
            const float f = 1.0f - d / r;               // 1 at the centre, 0 at the edge
            if (d > 0.01f)
            {
                tx = dx / d * f * push;
                tz = dz / d * f * push;
            }
        }
        else if (fabsf(s.bx) + fabsf(s.bz) + fabsf(s.vx) + fabsf(s.vz) < 1e-4f)
            continue;                                   // upright and still
        s.vx += (stiffness * (tx - s.bx) - damping * s.vx) * dt;
        s.vz += (stiffness * (tz - s.bz) - damping * s.vz) * dt;
        s.bx += s.vx * dt;
        s.bz += s.vz * dt;
    }
}

// Scale, turn, then lean (a shear that moves the top and keeps the base on the ground, with the
// height shortened so the blades keep their length), then the position
void TownDecor::PropWorld(int index, float out[16]) const
{
    const Prop& p = m_Props[index];
    XMMATRIX world = XMMatrixScaling(p.scale, p.scale * p.sy, p.scale) * XMMatrixRotationY(p.yaw);
    if (g_Settings.sway && SwayKind(p.kind))
    {
        float kx = 0.0f, kz = 0.0f;
        if (index < (int)m_Sway.size())
        {
            kx = m_Sway[index].bx;
            kz = m_Sway[index].bz;
        }
        const float w = g_Settings.wind;                // each tuft a little out of step with the next
        kx += w * sinf(m_Time * 1.6f + p.x * 0.6f + p.z * 0.35f);
        kz += w * 0.5f * sinf(m_Time * 1.1f + p.x * 0.3f - p.z * 0.5f);
        const float k = sqrtf(kx * kx + kz * kz);
        if (k > 1e-4f)
        {
            const float sy = 1.0f / sqrtf(1.0f + k * k);
            const XMMATRIX lean(1.0f, 0.0f, 0.0f, 0.0f,
                                kx * sy, sy, kz * sy, 0.0f,
                                0.0f, 0.0f, 1.0f, 0.0f,
                                0.0f, 0.0f, 0.0f, 1.0f);
            world = world * lean;
        }
    }
    world = world * XMMatrixTranslation(p.x, p.y, p.z);
    XMFLOAT4X4 m;
    XMStoreFloat4x4(&m, world);
    memcpy(out, &m, sizeof(m));
}

// ------------------------------------------------------------------------------- drawing

bool TownDecor::Visible(const Prop& p) const
{
    if (p.hidden)
        return false;                   // a broken field rock
    const KindDef& d = kKinds[p.kind];
    const float r = 0.5f * sqrtf(d.width * d.width + d.height * d.height) * p.scale;
    return Culling::SphereVisible(p.x, p.y + d.height * 0.5f * p.scale * p.sy, p.z, r * std::max(1.0f, p.sy));
}

// The small field props are too low to matter in the shadow map
bool TownDecor::CastsShadow(const Prop& p) const
{
    if (m_WallShadowsOnly)
        return p.kind == kWallFace || p.kind == kWallCracked;
    // Kit floor tiles are flat, and the wall faces cast in DrawWallShadows
    return !KitTile(p.kind) && kKinds[p.kind].height * p.scale >= 0.45f;
}

// Dungeon shadow pass: only the kit wall faces. TileMap's shadow cubes stop behind the faces (a full
// cube stood in front of a face's recessed middle and shadowed it), so the faces themselves cast
// the front part of each wall's shadow, out to the tile edge as before.
void TownDecor::DrawWallShadows()
{
    if (!KitWallsLoaded() || m_Props.empty())
        return;
    m_WallShadowsOnly = true;
    if (m_ShadowPS)                     // walls always cast (the "props cast shadows" switch is for the nature props)
    {
        Renderer::GetDeviceContext()->PSSetShader(m_ShadowPS, NULL, 0);
        DrawProps(true);
        Renderer::GetDeviceContext()->PSSetShader(nullptr, NULL, 0);
    }
    m_WallShadowsOnly = false;
}

// All copies of one model: cull each one, put the visible ones in the instance buffer, and draw
// them together (one DrawIndexedInstanced per material of the model)
void TownDecor::DrawKindInstanced(int kind, bool shadowPass)
{
    ModelRenderer* model = m_Models[kind];
    if (!model)
        return;
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    auto flush = [&]()
    {
        if (m_Batch.empty())
            return;
        D3D11_MAPPED_SUBRESOURCE mapped;
        if (SUCCEEDED(ctx->Map(m_InstVB, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
        {
            memcpy(mapped.pData, m_Batch.data(), sizeof(Instance) * m_Batch.size());
            ctx->Unmap(m_InstVB, 0);
            model->DrawInstanced(m_InstVB, sizeof(Instance), (UINT)m_Batch.size());
            if (!shadowPass)
                m_DrawCalls++;
        }
        m_Batch.clear();
    };
    m_Batch.clear();
    for (int i = m_KindStart[kind]; i < m_KindStart[kind + 1]; i++)
    {
        const Prop& p = m_Props[i];
        if (!Visible(p) || (shadowPass && !CastsShadow(p)))
            continue;                   // view-frustum culling, per copy, before the upload
        if ((int)m_Batch.size() >= kMaxInstances)
            flush();
        Instance inst;
        PropWorld(i, inst.world);
        inst.color[0] = inst.color[1] = inst.color[2] = inst.color[3] = 1.0f;
        if (ForestKind(kind))
        {
            ForestColor(kind, inst.color);
            for (int c = 0; c < 3; c++)
                inst.color[c] *= p.tint;
        }
        m_Batch.push_back(inst);
        if (!shadowPass)
            m_Drawn++;
    }
    flush();
}

void TownDecor::DrawProps(bool shadowPass)
{
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    const bool instanced = g_Settings.instancing && InstancingReady() &&
        (int)m_KindStart.size() == kKindCount + 1;
    if (instanced)
    {
        // swap in the instanced vertex shader, and put the caller's back afterwards
        ID3D11VertexShader* savedVS = nullptr;
        ID3D11InputLayout* savedLayout = nullptr;
        ctx->VSGetShader(&savedVS, nullptr, nullptr);
        ctx->IAGetInputLayout(&savedLayout);
        ctx->IASetInputLayout(m_InstLayout);
        ctx->VSSetShader(m_InstVS, NULL, 0);
        for (int k = 0; k < kKindCount; k++)
            DrawKindInstanced(k, shadowPass);
        ctx->IASetInputLayout(savedLayout);
        ctx->VSSetShader(savedVS, NULL, 0);
        if (savedVS) savedVS->Release();
        if (savedLayout) savedLayout->Release();
        return;
    }

    // One by one (no instancedVS.cso, or instancing off in F1)
    for (int i = 0; i < (int)m_Props.size(); i++)
    {
        const Prop& p = m_Props[i];
        ModelRenderer* model = m_Models[p.kind];
        if (!model || !Visible(p) || (shadowPass && !CastsShadow(p)))
            continue;
        XMFLOAT4X4 world;
        PropWorld(i, &world._11);
        Renderer::SetWorldMatrix(XMLoadFloat4x4(&world));
        model->Draw();
        if (!shadowPass)
        {
            m_Drawn++;
            m_DrawCalls++;
        }
    }
}

void TownDecor::Draw(ID3D11PixelShader* litPS)
{
    m_Drawn = 0;
    m_DrawCalls = 0;
    if (!Ready())
        return;
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ID3D11RasterizerState* saved = nullptr;
    ctx->RSGetState(&saved);
    if (m_NoCull)
        ctx->RSSetState(Renderer::Raster(m_NoCull));
    const bool atc = m_CutoutPS == nullptr;     // no cutout shader yet: let coverage cut the leaves
    ctx->PSSetShader(atc ? litPS : m_CutoutPS, NULL, 0);
    if (atc)
        Renderer::SetATCEnable(true);

    DrawProps(false);

    if (atc)
        Renderer::SetATCEnable(false);
    ctx->PSSetShader(litPS, NULL, 0);
    ctx->RSSetState(saved);
    if (saved)
        saved->Release();
}

void TownDecor::DrawShadow()
{
    if (!Ready() || !g_Settings.shadows || !m_ShadowPS)
        return;
    Renderer::GetDeviceContext()->PSSetShader(m_ShadowPS, NULL, 0);    // alpha test only
    DrawProps(true);
    Renderer::GetDeviceContext()->PSSetShader(nullptr, NULL, 0);       // back to depth only
}
