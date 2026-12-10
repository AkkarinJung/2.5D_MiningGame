#pragma once
// TownDecor: the nature models that dress floor 0 (asset/model/Nature/OBJ).
//
// A forest fills the ground outside the hedges, bushes soften the hedge line, a stone path
// leads from the start to the dungeon gate, and the field gets grass and clover clumps, tufts,
// pebbles, corner bushes and rocks by the gate. Placement is random but seeded, so the same
// town seed gives the same town.
//
// Owned and drawn by TileMap (GenerateTown -> Build, DrawTown -> Draw, DrawShadow -> DrawShadow).
// Bushes and rocks inside the field block movement: Build marks their tiles in the solid grid
// TileMap::Blocks reads. Everything else (grass, flowers, the path) can be walked through.
// The solid rocks in the field can be broken (TileMap::MineBlock): RockAt finds one on a tile and
// HideRock takes it away (it stays gone until the next Build). They drop nothing.
//
// Drawing: leaves, grass and flowers are cards with see-through pixels, so they use cutoutPS
// (pointLitPS that throws away pixels under half alpha) with back-face culling off. Without
// cutoutPS.cso it falls back to alpha-to-coverage. Models load on the first town build; a
// missing file only drops that model.
//
// Instancing: all copies of one model are drawn with one DrawInstanced per material
// (instancedVS, the shader Juice's debris uses), so the ~650 props cost about 60 draw calls
// instead of one each. View-frustum culling stays per copy: each pass (camera, sun shadow)
// tests every copy's bounding sphere first and only the visible ones go into the instance
// buffer. Without instancedVS.cso, or with instancing off in F1, each copy is drawn on its own.
//
// Cave grass (BuildCave): on dungeon floors the same system scatters patches of grass, clover,
// ferns, mushrooms and pebbles over open floor tiles. It sways the same way. Nothing in a cave
// blocks movement, and cutoutPS applies the fog of war, so unseen grass stays dark.
//
// Dungeon tiles (also BuildCave): the dungeon kit in asset/model/Dungeon/obj (built 4 units to a
// tile, so it is drawn at 0.25). Every tile that is not wall gets a stone floor tile (now and then
// the rocky one), and every wall side that faces open ground gets a stone wall face, flush with
// the wall's side and a hair outside it. The baked wall cubes stay underneath as the wall tops and
// the shadow casters. Each wall tile's height is KitWallHeight (1.05 plus 0-4 small steps, like
// the old cubes): the faces stay 1.0 high and TileMap puts a slate band above them up to it.
//
// Dungeon props (also BuildCave, off by default for now): along the walls: barrels, crates, kegs, trunks and candles on the
// floor, and torches, banners, sword-and-shield plaques and candle shelves hung on the wall faces.
// Only real walls get them (never ore, which can be mined away). The wall torches give light
// (WallLights, added by TileMap::Update). Nothing blocks movement: they stand against the wall.

#include <vector>
#include <cstdint>

class GameObject;
class ModelRenderer;
struct ID3D11PixelShader;
struct ID3D11RasterizerState;
struct ID3D11VertexShader;
struct ID3D11InputLayout;
struct ID3D11Buffer;

class TownDecor
{
public:
    struct Settings
    {
        bool  enabled = true;           // off: the old code-made trees
        bool  shadows = true;           // props cast sun shadows
        float density = 1.0f;           // forest and field fill (applies on the next build)
        bool  instancing = true;        // one draw call per model instead of one per copy
        // Grass, flowers, clover, ferns and plants bend away when the player walks through them and
        // spring back with a little wobble; a light wind keeps them moving
        bool  sway = true;
        float swayStrength = 1.0f;      // how far they lean (1 = the top moves about 0.6 of the height)
        float swayRadius = 0.75f;       // tiles from the player's centre
        float wind = 0.05f;             // idle wind lean (0 = still)
        // Dungeon floors: patches of grass on the open floor (applies on the next floor or re-place)
        bool  caveGrass = true;
        float caveDensity = 0.3f;       // how much of the floor the patches cover (0.3: about 1 tile in 20 gets a plant, spread out; 0 = none)
        // Dungeon floors: the kit's stone floor tiles and wall faces (applies on the next floor or re-place)
        bool  kitFloor = true;          // a stone floor tile on every tile that is not wall
        bool  kitWalls = true;          // a stone wall face on every wall side that faces open ground
        float kitRockyFloor = 0.01f;    // share of floor tiles that are the rocky one (0 = none)
        float kitWallHeight = 1.05f;    // dungeon wall height (the old cubes: 1.05 to 1.21)...
        float kitWallStep = 0.04f;      // ...plus 0-4 steps of this from tile to tile, so the tops and shadows vary
        // Dungeon floors: the small kit props along the walls (off for now: not wanted yet)
        bool  dungeonProps = false;
        float dungeonDensity = 1.0f;    // how many clusters and wall pieces (1: about 25 clusters a floor)
        bool  wallTorches = true;       // wall torches give light
        // Ore blocks (drawn by TileMap): a lumpy grey rock with nuggets or crystals of the ore sticking
        // out, instead of a tinted cube. The pieces come off as the block is hit.
        bool  oreRocks = true;
        float oreAmount = 1.0f;         // how many pieces (1: 7 nuggets, or 5 crystals)
        float orePieceSize = 1.0f;      // how big the pieces are
    };
    static Settings& GetSettings();

    // The town's shape, from TileMap
    struct Layout
    {
        int w, h;                       // map size in tiles
        int x0, x1, z0, z1;             // the open field (inclusive)
        int startX, startZ;             // where the player appears
        int gateX, gateZ;               // the dungeon gate
        int margin;                     // the forest goes this many tiles past the map edge
    };

    static void PreloadModels();        // title screen: load the models on a background thread
    // A random grass tuft, fern, low plant or bush within radius (false if none was found in a few tries)
    bool RandomGrassNear(float x, float z, float radius, float& outX, float& outZ, uint32_t roll) const;

    void Init(GameObject* owner);       // shaders and states; models wait for the first Build
    void Uninit();

    // Place everything for this seed. solid (w * h) gets 1 on field tiles a prop now blocks.
    void Build(uint32_t seed, const Layout& layout, std::vector<uint8_t>& solid);
    // Breakable field rocks: the rock standing on tile index (z * w + x), or -1; HideRock(rock)
    // stops drawing it (its tile is cleared in the solid grid by the caller)
    int  RockAt(int tileIndex) const;
    void HideRock(int rock);
    int  RockCount() const { return (int)m_Rocks.size(); }
    // Rock r: its tile, which Rock_Medium model it is (0..2), and the world matrix it is drawn
    // with. False if it is broken (hidden) or off screen.
    bool RockInfo(int rock, int& tile, int& model, float world[16]) const;
    // Dungeon floor: grass patches on tiles where open[z * w + x] is 1 (floor, not stairs), and the
    // dungeon props against tiles where wall[z * w + x] is 1 (Tile::Wall: never mined away).
    // forest: the dark forest floor instead (BuildForest): trees and bushes stand on the walls
    // and forest plants grow on the open floor; no kit tiles, cave grass or dungeon props.
    void BuildCave(uint32_t seed, int floorNo, int w, int h, const std::vector<uint8_t>& open,
                   const std::vector<uint8_t>& wall, bool forest = false);
    // The lights of this floor's props (TileMap::Update turns them into lights): the lit wall torches,
    // and on the forest floor the glowing mushrooms (their own colour, steady instead of flickering)
    struct WallLight
    {
        float x, y, z;
        uint32_t rgb = 0xff9a40;
        float radius = 3.4f, intensity = 1.1f;
        bool flicker = true;
    };
    const std::vector<WallLight>& WallLights() const { return m_WallLights; }
    // The kit's wall faces are on and loaded, so TileMap may hide its cube sides behind them
    bool KitWallsLoaded() const;
    // Height of the dungeon wall on tile (x, z), kit or not: TileMap's cubes, caps and the band above
    // the kit faces all use it, so they always line up
    static float KitWallHeight(int x, int z);
    // Once per update in the town (TileMap::Update): grass sway springs and the wind clock
    void Update(float playerX, float playerZ, float dt);
    void Clear() { m_Props.clear(); m_WallLights.clear(); m_Rocks.clear(); }
    bool Ready() const { return GetSettings().enabled && !m_Props.empty(); }

    // litPS is the caller's normal pixel shader (the fallback when cutoutPS.cso is missing).
    // The caller has set the input layout, vertex shader and per-frame constants (TileMap::Draw).
    void Draw(ID3D11PixelShader* litPS);
    void DrawShadow();                  // sun shadow pass: alpha-tested, so leaves cast leaf shadows
    void DrawWallShadows();             // dungeon shadow passes: only the kit wall faces

    int PropCount() const { return (int)m_Props.size(); }
    int DrawnLastFrame() const { return m_Drawn; }          // copies that passed culling (camera pass)
    int DrawCallsLastFrame() const { return m_DrawCalls; }  // draw calls they took (camera pass)
    bool InstancingReady() const { return m_InstVS && m_InstLayout && m_InstVB; }

private:
    struct Prop
    {
        uint8_t kind;
        float x, z, yaw, scale;
        float y = 0.0f;                 // height of the model's origin (wall-hung dungeon pieces)
        float sy = 1.0f;                // extra stretch upward (none use it now; kept for pieces that need it)
        bool hidden = false;            // a broken field rock: not drawn
        float tint = 1.0f;              // forest floor: brightness of this copy (0.8-1.1, so the trees differ)
    };
    struct Rock { int tile; int prop; };
    std::vector<Rock> m_Rocks;          // breakable field rocks (prop = index in m_Props after the sort)
    std::vector<WallLight> m_WallLights;
    std::vector<Prop> m_Props;          // sorted by kind (fewer state changes)
    std::vector<int> m_KindStart;       // first prop of each kind in m_Props (kind count + 1 entries)
    // Sway: per prop, the lean of its top (x, z per unit of height) and how fast it changes
    struct Sway { float bx, bz, vx, vz; };
    std::vector<Sway> m_Sway;           // same order as m_Props
    float m_Time = 0.0f;                // wind clock
    void PropWorld(int index, float out[16]) const;    // scale, turn, sway lean, position
    std::vector<ModelRenderer*> m_Models;   // one per kind, nullptr if its file is missing
    GameObject* m_Owner = nullptr;
    bool m_Loaded = false;
    bool m_WallShadowsOnly = false;     // DrawWallShadows is running: CastsShadow takes only wall faces
    int m_Drawn = 0;
    int m_DrawCalls = 0;

    // Instancing: one copy = its world matrix (rows, not transposed) and a colour
    struct Instance { float world[16]; float color[4]; };
    std::vector<Instance> m_Batch;      // the visible copies of the model being drawn
    ID3D11VertexShader* m_InstVS = nullptr;
    ID3D11InputLayout* m_InstLayout = nullptr;
    ID3D11Buffer* m_InstVB = nullptr;
    void CreateInstancing();
    void DrawKindInstanced(int kind, bool shadowPass);

    ID3D11PixelShader* m_CutoutPS = nullptr;
    ID3D11PixelShader* m_ShadowPS = nullptr;
    ID3D11RasterizerState* m_NoCull = nullptr;

    void LoadModels(bool forest = false);
    bool m_ForestLoaded = false;        // the forest floor's models (loaded on the first forest build)
    void BuildCaveGrass(uint32_t seed, int floorNo, int w, int h, const std::vector<uint8_t>& open);
    void BuildDungeonTiles(uint32_t seed, int floorNo, int w, int h, const std::vector<uint8_t>& wall);
    void BuildDungeonProps(uint32_t seed, int floorNo, int w, int h, const std::vector<uint8_t>& open,
                           const std::vector<uint8_t>& wall);
    void BuildForest(uint32_t seed, int floorNo, int w, int h, const std::vector<uint8_t>& open,
                     const std::vector<uint8_t>& wall);
    bool Visible(const Prop& p) const;
    bool CastsShadow(const Prop& p) const;
    void DrawProps(bool shadowPass);
    void FinishBuild();                 // sort by kind, kind ranges, reset sway
};
