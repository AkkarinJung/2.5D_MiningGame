#pragma once
// TitleStage: the title screen's 3D scene - a torch-lit dungeon hall. The hero (one of the four
// player characters, animated) walks in through a doorway, breaks open a diamond ore rock and
// raises its weapon, while light falls through a high window. Each loop picks a hero at random
// (never the same twice in a row) and day or night: moonlight or sunlight through the window.
// It plays a TitleStage::kLoopTime second scene and then starts again from the top:
//
//   0 s     fade in; the camera starts its loop along a Catmull-Rom spline (parametric curve)
//   0.4 s   the hero walks in from the doorway along a Bezier path (arc-length timed)
//   7.6 s   the weapon strikes the ore: the rock shatters into chunks, the diamond cluster inside
//           springs up (damped spring) and rock chunks and diamonds burst out, bounce and collide
//           (momentum conservation) and splash into the magic
//           spring (water surface: 2D wave equation)
//   10 s    the hero turns to the camera; 13 s swings the weapon in a flourish (sparkle trail)
//   always  two banners billow in the draft from the window (cloth springs), a lantern swings on
//           its chain (rope springs), by day the clouds outside the window morph between four
//           shapes (morph targets), diamonds, crystal and water reflect the hall (environment
//           mapping), the moon casts shadows through the window (shadow mapping) and the brazier
//           casts moving point-light shadows (cube shadow map), torch flames, embers, dust in the
//           moonbeam and magic wisps are particles, the beam and the glows are alpha / additive
//   end     fade to black, reset, loop
//
// The hall is built from the free dungeon kit in asset/model/Dungeon (OBJ), the heroes are the
// game's own characters (asset/model/Warrior, Miner, Mage, Rogue) with their held weapons. Everything else (the diamond ore, diamonds, spring, crystal, banners, sky
// and environment cube map, textures) is generated in code. Needs main.h included first.

#include "GameObject.h"
#include "TitleSim.h"
#include "Lighting.h"
#include "ShadowMap.h"
#include "PostFX.h"
#include <vector>

class ModelRenderer;
class AnimationModel;

class TitleStage : public GameObject
{
public:
    static constexpr float kLoopTime = 26.0f;       // seconds before the scene starts again

    // The FBX imports and kit models, on the loading screen's worker thread (Title::LoadAssets)
    static void LoadAssets();

    void Init() override;
    void Uninit() override;
    void Update() override;
    void Draw() override;
    void DrawShadow() override;

    float LoopTime() const { return m_Time; }       // 0 .. kLoopTime (Title draws the logo and fades from it)
    float Clock() const { return m_Clock; }         // seconds since the title opened

    // The mouse (Title says when it belongs to the menu): drag a banner, the lantern's chain or
    // the spider with the left button; click the spring's water for ripples.
    //   noNewGrab: the cursor is over the menu (a drag already going on carries on)
    //   off:       Options is open or the title is leaving (any drag is let go)
    void SetMouseBlocked(bool noNewGrab, bool off) { m_MouseNoGrab = noNewGrab; m_MouseOff = off; }
    // The point under the cursor that a click would grab (or the one being dragged), on screen
    bool GrabHint(float& x, float& y, bool& dragging) const;

private:
    struct Mesh
    {
        ID3D11Buffer* vb = nullptr;
        ID3D11Buffer* ib = nullptr;     // only the grids (water, cloth) are indexed
        UINT count = 0;                 // vertices (or indices)
        UINT capacity = 0;              // dynamic buffers: vertices they hold
        bool strip = false;             // a triangle strip (the water, as in the class Wave sample)
    };

    struct Particle
    {
        F3 pos, vel;
        float life = 0.0f, maxLife = 1.0f;
        float size0 = 0.1f, size1 = 0.1f;
        float gravity = 0.0f, drag = 0.0f;
        float r = 1, g = 1, b = 1, a = 1;
        bool additive = true;
    };

    struct KitPiece
    {
        int model;
        XMFLOAT4X4 world;
        XMFLOAT3 centre;            // bounding sphere (world), for culling
        float radius;
    };

    // One hero's clip timing (seconds into the clip files, from the character's clip table)
    struct HeroTiming
    {
        float slashFrom, slashHit, slashEnd;
        float flourishFrom, flourishHit, flourishEnd;
        float walkSpeed;            // tiles per second the walk clip's feet move at 1x
    };

    // ---- building (Init)
    void ApplyLook();
    void ApplyTimeOfDay(bool day);
    void CreateShaders();
    void CreateTextures();
    void LoadKit();
    void BuildHall();
    void BuildMovingMeshes();
    void LoadHero();
    void SetupSimulations();
    void ResetLoop();

    // ---- update
    void UpdateHero(float dt);
    void UpdateOre(float dt);
    void UpdateBalls(float dt);
    void UpdateCloth(float dt);
    void UpdateMouse();
    void ReleaseGrab();
    F3*  GrabPoint(int kind, int a, int b);   // the simulation point a grab refers to (nullptr: none)
    bool* GrabFlag(int kind, int a, int b);   // its onDrag
    void UpdateWater(float dt);
    void UpdateParticles(float dt);
    void AddLights();
    void Burst(const F3& pos, int count, float speedMin, float speedMax, float up, float r, float g, float b, float a,
               float size0, float size1, float life, float gravity, bool additive);
    void PlayClip(int clip, float from, float blendTime);

    // ---- drawing
    void SetCamera();
    void DrawMesh(const Mesh& mesh, const XMMATRIX& world);
    void DrawKit(bool shadowPass, bool lampPass);
    bool InView(const XMFLOAT3& centre, float radius) const;   // in the camera's view, or in this lamp face's
    void DrawOccluders(int parts);          // the hall's unseen ceiling (window light's pass only) and the clouds
    void DrawOpaque(bool shadowPass, bool lampPass, int parts = 3);     // parts: 1 static, 2 moving, 3 both
    void DrawHero(bool shadowPass);
    void DrawEnvMapped(bool shadowPass, int parts = 3);
    void DrawWater();
    void DrawParticles();
    void DrawSky();                     // seen only through the window (unlit, never in a shadow pass)
    XMMATRIX CloudMatrix(int k) const;  // cloud k, drifting past outside the window
    void DrawClouds(bool shadowPass);   // by day: seen through the window, and in the sun's shadow map
    void UploadClouds();
    void UploadCloth(int banner);
    void UploadWater();
    void UploadCharacterBuffer(const float flat[4]);
    XMMATRIX HeroMatrix() const;
    bool SwordMatrix(XMMATRIX& out) const;  // the held sword, mesh -> world (as Player::WeaponMatrix)
    XMMATRIX OreCoreMatrix() const;         // the diamond cluster: its spring's scale and a slow turn

    // ---- Direct3D
    ID3D11VertexShader* m_LitVS = nullptr;
    ID3D11InputLayout* m_LitLayout = nullptr;
    ID3D11PixelShader* m_LitPS = nullptr;
    ID3D11PixelShader* m_EnvPS = nullptr;           // shader\envMapPS.cso (pointLitPS + ENV_MAP)
    ID3D11PixelShader* m_CharacterPS = nullptr;     // toon bands (the player's shader)
    ID3D11PixelShader* m_FlatPS = nullptr;          // outline colour
    ID3D11VertexShader* m_OutlineVS = nullptr;      // skinned inverted hull
    ID3D11VertexShader* m_StaticOutlineVS = nullptr;// the sword's inverted hull
    ID3D11Buffer* m_CharacterBuffer = nullptr;      // b9
    ID3D11RasterizerState* m_CullFront = nullptr;
    ID3D11RasterizerState* m_NoCull = nullptr;
    ID3D11VertexShader* m_UnlitVS = nullptr;
    ID3D11InputLayout* m_UnlitLayout = nullptr;
    ID3D11PixelShader* m_UnlitPS = nullptr;

    ID3D11ShaderResourceView* m_EnvPanorama[2] = {};    // the hall as a panorama picture, night and day (environment mapping)
    ID3D11ShaderResourceView* m_BannerTex[2] = {}; // the banners (crimson, blue)
    ID3D11ShaderResourceView* m_DotTex = nullptr;   // soft round particle
    ID3D11ShaderResourceView* m_SkyTex[2] = {};     // the sky outside the window: night (stars, moon), day (clouds)

    // ---- the hall (dungeon kit models, one ModelRenderer per kind, placed many times)
    std::vector<ModelRenderer*> m_Kit;
    std::vector<KitPiece> m_Pieces;
    std::vector<KitPiece> m_Torches;                // drawn like the pieces, but not in the lamp's pass

    // Instancing (instancedVS, as the town's props): every copy of a kit model in one draw call per
    // material, and the flying diamonds and rock chunks in one call per shape. Each pass writes the
    // visible copies' world matrices into a dynamic instance buffer. Without the shader: one by one.
    struct Instance { float world[16]; float color[4]; };
    ID3D11VertexShader* m_InstVS = nullptr;
    ID3D11InputLayout* m_InstLayout = nullptr;
    ID3D11Buffer* m_KitInstVB = nullptr;            // room for every kit piece
    ID3D11Buffer* m_BallInstVB = nullptr;           // room for kMaxBallInstances
    std::vector<int> m_KitOrder;                    // m_Pieces indices sorted by model (not the window)
    std::vector<Instance> m_InstBatch;
    void CreateInstancing();                        // after BuildHall
    bool DrawKitInstanced(bool cull);               // false: not available, draw one by one
    bool DrawBallsInstanced(bool shadowPass);
    void DrawMeshInstanced(const Mesh& mesh, ID3D11Buffer* instances, UINT first, UINT count);

    // ---- the heroes: all four loaded, one plays each loop
    static constexpr int kHeroCount = 4;
    AnimationModel* m_Heroes[kHeroCount] = {};
    ModelRenderer* m_Weapons[kHeroCount] = {};
    HeroTiming m_Timing[kHeroCount] = {};
    int m_HeroIndex = 0;
    AnimationModel* m_Hero = nullptr;               // this loop's hero (one of m_Heroes)
    ModelRenderer* m_Sword = nullptr;               // and its weapon

    // ---- code-made meshes
    Mesh m_Static;          // the spring's stone surround and bowl, the lantern bracket (pre-transformed)
    Mesh m_Brazier;         // iron brazier and its coals (pre-transformed, not in the lamp pass)
    Mesh m_Box;             // unit cube: chain links, bracket
    Mesh m_Gem;             // unit faceted ball
    Mesh m_OreRocks;        // the diamond ore's stump and the small ore rocks (pre-transformed)
    Mesh m_OreShell;        // the big ore rock over the stump, until it breaks (pre-transformed)
    Mesh m_OreShellGems;    // diamond points on it (pre-transformed, env-mapped)
    Mesh m_OreSmallGems;    // the small rocks' diamonds (pre-transformed, env-mapped)
    Mesh m_OreCore;         // the diamond cluster inside (local: base at the origin)
    Mesh m_Chunk[3];        // unit rough stones: the pieces the rock breaks into
    Mesh m_Lantern;         // lantern frame (dark iron)
    Mesh m_LanternGlass;    // lantern glass (glowing)
    Mesh m_Spider;          // the spider (local: the thread's end at the origin, hanging down -y)
    Mesh m_SpiderEyes;      // its eyes (glowing)
    Mesh m_Beam[2];         // the light shaft from the window, night and day (additive)
    Mesh m_Crystal;         // the glass crystal over the spring
    Mesh m_WaterMesh;       // dynamic + index buffer
    Mesh m_ClothMesh[2];    // dynamic + index buffer (front and back faces)
    Mesh m_Particles;       // dynamic quads
    Mesh m_Sky;             // dynamic: the sky panel behind the back wall (its clouds drift)
    Mesh m_CloudMesh[4];    // dynamic: each cloud's current shape, blended from the morph targets (indexed: the grid's
                            // triangles never change, only its points)
    std::vector<XMFLOAT2> m_BrightStars;    // the night sky's brightest stars (u, v): they twinkle

    // ---- simulations
    Cloth m_Banner[2];
    ElasticBand m_Chain;    // point 0 locked to the bracket, last node is the lantern
    SpringMotion m_SpiderThread;    // the spider on its silk: a ball on one spring from the ceiling
    BallWorld m_Balls;
    WaterSurface m_Pool;
    Curves::ArcBezier m_Path;                       // the hero's walk
    std::vector<F3> m_CamEye, m_CamLook;            // camera keyframes (closed Catmull-Rom loops)
    std::vector<F3> m_MorphTargets[4];              // the clouds' four shapes, same topology (one grid of directions)
    std::vector<Particle> m_Parts;
    std::vector<BallEvent> m_Events;

    // the game's light settings, put back when the title closes
    Lighting::Settings m_SavedLighting;
    ShadowMap::Settings m_SavedShadow;
    PostFX::Settings m_SavedPost;           // the title's own colour grade (more vivid), put back in Uninit

    // ---- state
    float m_Time = 0.0f;            // within the loop
    float m_Clock = 0.0f;           // since Init
    // hero
    F3    m_HeroPos;
    float m_HeroYaw = 0.0f;
    float m_PathS = 0.0f;
    int   m_ClipA = 0, m_ClipB = 0; // crossfade from A to B
    float m_ClipTimeA = 0.0f, m_ClipTimeB = 0.0f;   // seconds into each clip
    float m_ClipRateA = 1.0f, m_ClipRateB = 1.0f;
    float m_ClipBlend = 1.0f, m_ClipBlendRate = 1.0f;
    float m_IdlePose = 1.0f;        // how much the hero's pose is the idle clip (idleWeaponRot)
    int   m_Stage = 0;              // which beat of the hero's timeline has started
    int   m_LampFace = -1;          // the brazier cube face being drawn (-1: not in a lamp pass)
    bool  m_ShapesUploaded = false; // the clouds and banners are in their buffers for this frame (once
                                    // per frame: by the first shadow pass, or by Draw)
    // Per-frame work arrays, kept between frames so they are not allocated again every frame
    std::vector<F3> m_ScratchP, m_ScratchN;
    std::vector<VERTEX_3D> m_ScratchVerts;
    void UploadShapes();            // clouds and both banners, once per frame
    float m_NextTrail = 0.0f;
    // the diamond ore
    float m_CoreScale = 0.0f, m_CoreVel = 0.0f;     // the cluster's scale: a damped spring once broken
    bool  m_Broken = false;
    // world
    float m_NextDrip = 1.0f;        // ambient drops into the spring
    float m_SparkleTimer = 0.0f;
    float m_EmberTimer = 0.0f;
    F3    m_Wind;
    F3    m_Eye, m_Look;            // camera this frame
    XMFLOAT3 m_CamRight{ 1, 0, 0 }, m_CamUp{ 0, 1, 0 };   // for billboards
    XMFLOAT4X4 m_ViewProj{};                // the last camera (mouse picking)
    bool m_HaveCamera = false;

    // ---- mouse dragging
    enum GrabKind { kGrabNone, kGrabCloth, kGrabChain, kGrabSpider };
    int   m_GrabKind = kGrabNone;           // what is held
    int   m_GrabA = 0, m_GrabB = 0;         // which banner / particle, which chain point
    float m_GrabDepth = 0.0f;               // distance from the eye along the mouse ray
    F3    m_GrabOffset;                     // what the cursor holds - the simulation point
    int   m_HoverKind = kGrabNone;          // what a click would grab now
    int   m_HoverA = 0, m_HoverB = 0;
    XMFLOAT2 m_HoverScreen{};               // that point on screen
    bool  m_MouseNoGrab = false, m_MouseOff = false;
    float m_Flash = 0.0f;           // the strike's flash of light, fading
    bool  m_Day = false;            // this loop: sunlight (true) or moonlight through the window
    unsigned m_Shuffle = 1u;        // random picks per loop (seeded from the clock: differs every run)
};
