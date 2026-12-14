#pragma once
// TileMap: one dungeon floor as a 48x34 grid of tiles.
// Generates the layout (walls, pillars, broken wall runs, stairs) from a seed,
// draws the floor and walls, and answers "is this tile solid?" for collision.

#include "GameObject.h"
#include "renderer.h"   // VERTEX_3D
#include "TownDecor.h"
#include <vector>
#include <cstdint>

enum class Tile : uint8_t { Floor, Wall, Block, Stairs };

// What one mining hit did to a block.
struct MineResult
{
    bool hit = false;       // there was a block on that tile
    bool locked = false;    // C2: the pickaxe is below the ore's tier: no damage at all
    bool broken = false;    // the block broke this hit
    int  grade = 0;         // ore grade index into kOre
    bool townRock = false;  // a rock in the town field, not ore: breaks, drops nothing
};

class TileMap : public GameObject
{
public:
    static const int W = 48;
    static const int H = 34;

private:
    std::vector<Tile> m_Tiles;          // W * H, index = z * W + x
    std::vector<int>  m_Dist;           // steps from the start tile (-1 = unreachable)
    std::vector<int>  m_VisibleWalls;   // walls that touch open floor (the only ones drawn)
    std::vector<uint8_t> m_OreGrade;    // valid where the tile is Block
    std::vector<float>   m_BlockHp;
    std::vector<float>   m_BlockDamage;
    std::vector<float>   m_BlockShake;  // juice: seconds of wobble left after a hit
    float m_Time = 0.0f;
    int m_BlocksLeft = 0;
    bool m_Motherlode = false;          // card: more gold and crystal on later floors

    // Fog of war
    std::vector<uint8_t> m_Visible;     // 1 = in sight right now
    std::vector<uint8_t> m_Seen;        // 1 = seen at some point on this floor
    std::vector<float>   m_FogLevel;    // brightness now, fading toward 1 / seen level / 0 (polish)
    std::vector<float>   m_FogMemory;   // 0..1: how "remembered" the tile looks (tint), fades too
    int   m_ViewTile = -1;              // tile and radius the visibility was last worked out for
    float m_ViewRadius = -1.0f;
    int   m_ViewBlocks = -1;            // blocks left at that time (a broken block opens the view)
    bool  m_FogDirty = true;            // the texture needs uploading
    ID3D11Texture2D*          m_FogTexture = nullptr;   // one texel per tile, R8G8 (brightness, remembered)
    ID3D11ShaderResourceView* m_FogSRV = nullptr;
    ID3D11SamplerState*       m_FogSampler = nullptr;

    uint32_t m_Seed = 0;
    int m_FloorNo = 1;
    int m_StartX = 0, m_StartZ = 0;
    int m_StairsX = 0, m_StairsZ = 0;
    bool m_StairsHidden = false;        // the boss floor: the stairs appear when the boss dies
    int m_BossX = 0, m_BossZ = 0;       // the boss floor: where the boss waits
    int m_DrawnWalls = 0;

    ID3D11Buffer* m_CubeVB = nullptr;
    ID3D11Buffer* m_WallVB = nullptr;           // every visible wall baked into one mesh
    UINT m_WallVertexCount = 0;
    // Kit walls on (TownDecor): the cubes above are only the shadow casters; the camera sees the
    // kit's wall faces and this flat dark cap over each wall tile instead (no cube sides showing)
    ID3D11Buffer* m_WallTopVB = nullptr;
    UINT m_WallTopVertexCount = 0;
    std::vector<VERTEX_3D> m_CubeVertices;      // CPU copy of the unit cube, used for baking
    ID3D11Buffer* m_FloorVB = nullptr;
    ID3D11Buffer* m_QuadVB = nullptr;
    UINT m_CubeVertexCount = 0;

    // Ore blocks (TownDecor::Settings::oreRocks): a lumpy grey rock with pieces of the ore sticking
    // out of it: metal nuggets for copper, silver and gold, pointed crystals for crystal. Made in
    // code at Init (BuildOreMeshes): a few rock shapes, one nugget and one crystal.
    static const int kOreRockShapes = 3;
    ID3D11Buffer* m_OreRockVB[kOreRockShapes] = {};
    UINT m_OreRockVertexCount = 0;
    std::vector<XMFLOAT3> m_OreRockSpots[kOreRockShapes];     // upper surface points where pieces sit
    // Crack stages (CrackWalker, built in BuildOreMeshes): per rock shape, three meshes of dark strips on
    // its surface, each stage holding the one before it plus more cracks
    static const int kCrackStages = 3;
    ID3D11Buffer* m_CrackVB[kOreRockShapes][kCrackStages] = {};
    UINT m_CrackVertexCount[kOreRockShapes][kCrackStages] = {};
    // The same crack stages on the town's breakable rocks (the three Rock_Medium models, read from
    // their OBJ files in BuildTownRockCracks). Made in a frame where the model is about 1 across;
    // m_TownRockFit (centre x, y, z, size) turns that frame back into the model's own.
    static const int kTownRockModels = 3;
    ID3D11Buffer* m_TownCrackVB[kTownRockModels][kCrackStages] = {};
    UINT m_TownCrackVertexCount[kTownRockModels][kCrackStages] = {};
    float m_TownRockFit[kTownRockModels][4] = {};
    void BuildTownRockCracks();
    void DrawTownRockCracks(MATERIAL& material);
    ID3D11Buffer* m_NuggetVB = nullptr;
    UINT m_NuggetVertexCount = 0;
    ID3D11Buffer* m_CrystalVB = nullptr;
    UINT m_CrystalVertexCount = 0;
    void BuildOreMeshes();
    XMMATRIX OreBlockWorld(int i, float size, float wobble) const;   // rock's place, size and turn
    void DrawOreBlock(int i, float size, float wobble, MATERIAL& material);

    ID3D11InputLayout* m_VertexLayout = nullptr;
    ID3D11VertexShader* m_VertexShader = nullptr;
    ID3D11PixelShader* m_PixelShader = nullptr;
    ID3D11ShaderResourceView* m_WallTexture = nullptr;
    ID3D11ShaderResourceView* m_FloorTexture = nullptr;

    // C3: torches the player placed on this floor (cleared on every new floor)
    struct TorchInstance { float x, z; float fade; };   // fade: 0..1, fades in / out of sight
    std::vector<TorchInstance> m_Torches;

    // Floor 0, the town (C8): grass and hedge textures made in code, trees, the dungeon gate
    struct TreeInstance { float x, z, scale; };
    std::vector<TreeInstance> m_Trees;
    ID3D11ShaderResourceView* m_GrassTexture = nullptr;
    ID3D11ShaderResourceView* m_HedgeTexture = nullptr;
    ID3D11Buffer* m_TownFloorVB = nullptr;      // grass repeats every 4 tiles instead of every tile
    ID3D11Buffer* m_TreeVB = nullptr;           // trunk + cone leaves, colours in the vertices
    UINT m_TreeVertexCount = 0;
    TownDecor m_Decor;                          // the nature models (forest, path, flowers, rocks)
    std::vector<uint8_t> m_PropSolid;           // 1 = a prop (bush, rock) blocks this open tile

    void Set(int x, int z, Tile t);
    int  ComputeDistances(int start);   // breadth-first steps into m_Dist; returns the farthest tile
    void FindVisibleWalls();
    void GenerateTown(uint32_t seed);
    void GenerateArena(uint32_t seed);     // the boss floor (5)
    void FinishFloor(uint32_t seed, int floorNo);   // wall mesh, ore, decor and fog for a new dungeon floor
    void BuildTreeMesh();
    void DrawTown(MATERIAL& material);  // gate and trees
    bool BoxHits(float x, float z, float half) const;
    void PlaceOre(uint32_t seed, int floorNo);
    void BuildWallMesh();
    bool CanSee(float ax, float az, int tx, int tz) const;
    void UploadFog();
    void AnimateFog(float dt);          // fade tile brightness and torches toward their targets
    void BindFog();                     // upload if needed and bind t3 / s2 for pointLitPS
    float WobbleOffset(int i) const;    // sideways shake of a block that was just hit

public:
    void Init() override;
    void Uninit() override;
    void Update() override;
    void Draw() override;
    void DrawShadow() override;     // walls and ore blocks (M8)

    void Generate(uint32_t seed, int floorNo);
    // The tutorial: copper ore blocks in the west of the town field (free, walkable tiles only).
    // Called when Play is chosen, and again if the ore runs out before the lantern.
    void PlaceTutorialOre();

    Tile Get(int x, int z) const;       // outside the map counts as Wall
    bool Blocks(int x, int z) const;    // Wall, Block, or a solid town prop (bush, rock)
    bool IsStairs(const Vector3& pos) const;

    // Move on the floor plane one axis at a time so bodies slide along walls.
    void MoveAndSlide(Vector3& pos, Vector3& vel, float dt, float half) const;
    // Throws: walk from (ax, az) toward (bx, bz) in small steps and pull (bx, bz) back to the last
    // open spot before the first wall or block, so nothing lands behind a wall.
    void StopAtWall(float ax, float az, float& bx, float& bz) const;

    // Tiles hit by a melee swing: rays fanned across the arc, each stopping at the
    // first wall or block. Writes up to maxOut tile indices (z * W + x), returns the count.
    int BlocksInArc(float ox, float oz, float facing, float range, float arc, int* out, int maxOut) const;  // ore and town rocks

    // Apply one mining hit to the block on tile (x, z). A pickaxe below the ore's tier does nothing.
    MineResult MineBlock(int x, int z, float power, int pickTier);
    bool IsTownRock(int x, int z) const;    // a breakable rock in the town field stands here
    static constexpr float kTownRockHp = 8.0f;  // as tough as copper ore on floor 0
    int GetOreGrade(int x, int z) const;    // ore grade of the block on (x, z), -1 if there is none

    Vector3 GetStartPosition() const { return Vector3(m_StartX + 0.5f, 0.0f, m_StartZ + 0.5f); }
    Vector3 GetStairsPosition() const { return Vector3(m_StairsX + 0.5f, 0.0f, m_StairsZ + 0.5f); }
    bool IsTown() const { return m_FloorNo == 0; }  // floor 0: the green field with the dungeon gate
    // The dark forest floors (3-5): trees and bushes are the walls, forest plants grow on the floor,
    // cold dark light (TownDecor::BuildForest, Lighting's forest preset)
    static bool IsForestFloor(int floorNo) { return floorNo >= 3 && floorNo <= 5; }
    bool IsForest() const { return IsForestFloor(m_FloorNo); }
    // The boss floor (5): an open forest clearing with the Gloamleaf Witch and no ore; its stairs
    // stay hidden until she dies (OpenStairs)
    static bool IsBossFloor(int floorNo) { return floorNo == 5; }
    bool IsBossArena() const { return IsBossFloor(m_FloorNo); }
    bool StairsOpen() const { return !m_StairsHidden; }
    void OpenStairs();                  // the boss died: the stairs appear
    Vector3 GetBossPosition() const { return Vector3(m_BossX + 0.5f, 0.0f, m_BossZ + 0.5f); }
    TownDecor& GetDecor() { return m_Decor; }
    void RebuildTownDecor();            // F1: place the nature props again (town or cave grass)

    // C3: placed torches light the floor until you leave it (max kTorchMaxPerFloor, not in the town)
    bool AddTorch(float x, float z);    // false if not allowed (town, limit, or not an open tile)
    int  TorchCount() const { return (int)m_Torches.size(); }
    uint32_t GetSeed() const { return m_Seed; }
    int GetFloor() const { return m_FloorNo; }
    int GetDrawnWalls() const { return m_DrawnWalls; }
    int GetBlocksLeft() const { return m_BlocksLeft; }
    void SetMotherlode(bool on) { m_Motherlode = on; }
    bool HasMotherlode() const { return m_Motherlode; }

    // Fog of war: the player calls this every frame; work is only redone when needed.
    void UpdateVisibility(float x, float z, float radius);
    bool IsVisible(int x, int z) const;
    bool IsSeen(int x, int z) const;        // seen at some point on this floor (the Cave Map draws these)
    void RevealAll();                   // debug panel
    int GetStartDistance(int x, int z) const     // steps from the start tile, -1 = unreachable
    {
        return (x < 0 || z < 0 || x >= W || z >= H) ? -1 : m_Dist[z * W + x];
    }
};
