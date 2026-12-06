#pragma once
// TownDecor: the nature models that dress floor 0 (asset/model/Nature/OBJ).
//
// A forest fills the ground outside the hedges, bushes soften the hedge line, a stone path
// leads from the start to the dungeon gate, and the field gets flower beds, grass tufts,
// pebbles, corner bushes and rocks by the gate. Placement is random but seeded, so the same
// town seed gives the same town.
//
// Owned and drawn by TileMap (GenerateTown -> Build, DrawTown -> Draw, DrawShadow -> DrawShadow).
// Bushes and rocks inside the field block movement: Build marks their tiles in the solid grid
// TileMap::Blocks reads. Everything else (grass, flowers, the path) can be walked through.
//
// Drawing: leaves, grass and flowers are cards with see-through pixels, so they use cutoutPS
// (pointLitPS that throws away pixels under half alpha) with back-face culling off. Without
// cutoutPS.cso it falls back to alpha-to-coverage. Models load on the first town build; a
// missing file only drops that model.

#include <vector>
#include <cstdint>

class GameObject;
class ModelRenderer;
struct ID3D11PixelShader;
struct ID3D11RasterizerState;

class TownDecor
{
public:
    struct Settings
    {
        bool  enabled = true;           // off: the old code-made trees
        bool  shadows = true;           // props cast sun shadows
        float density = 1.0f;           // forest and field fill (applies on the next build)
    };
    static Settings& GetSettings();

    // The town's shape, from TileMap
    struct Layout
    {
        int w, h;                       // map size in tiles
        int x0, x1, z0, z1;             // the open field (inclusive)
        int startX, startZ;             // where the player appears
        int gateX, gateZ;               // the dungeon gate
    };

    void Init(GameObject* owner);       // shaders and states; models wait for the first Build
    void Uninit();

    // Place everything for this seed. solid (w * h) gets 1 on field tiles a prop now blocks.
    void Build(uint32_t seed, const Layout& layout, std::vector<uint8_t>& solid);
    void Clear() { m_Props.clear(); }
    bool Ready() const { return GetSettings().enabled && !m_Props.empty(); }

    // litPS is the caller's normal pixel shader (the fallback when cutoutPS.cso is missing).
    // The caller has set the input layout, vertex shader and per-frame constants (TileMap::Draw).
    void Draw(ID3D11PixelShader* litPS);
    void DrawShadow();                  // sun shadow pass: alpha-tested, so leaves cast leaf shadows

    int PropCount() const { return (int)m_Props.size(); }
    int DrawnLastFrame() const { return m_Drawn; }

private:
    struct Prop
    {
        uint8_t kind;
        float x, z, yaw, scale;
    };
    std::vector<Prop> m_Props;          // sorted by kind (fewer state changes)
    std::vector<ModelRenderer*> m_Models;   // one per kind, nullptr if its file is missing
    GameObject* m_Owner = nullptr;
    bool m_Loaded = false;
    int m_Drawn = 0;

    ID3D11PixelShader* m_CutoutPS = nullptr;
    ID3D11PixelShader* m_ShadowPS = nullptr;
    ID3D11RasterizerState* m_NoCull = nullptr;

    void LoadModels();
    bool Visible(const Prop& p) const;
    void DrawProps(bool shadowPass);
};
