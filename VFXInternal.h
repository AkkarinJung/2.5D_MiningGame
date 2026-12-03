#pragma once
// Shared by the VFX*.cpp files only: textures, the clock, the quad builder, ribbons and the
// particle pool. Not for other files: game code talks to the static functions in VFX.h.

#include "main.h"
#include "renderer.h"
#include "VFX.h"
#include "Util.h"            // SafeRelease, Rgb, PackRgb, Lighten

namespace vfx
{
    extern VFX::Settings g_Settings;
    extern VFX* g_Instance;
    extern ID3D11ShaderResourceView* g_Tex[VFX::TexCount];     // missing files: the soft dot
    extern bool g_TexLoaded[VFX::TexCount];                     // the real file is in g_Tex

    // ---- clock: game seconds for ribbons and particles. It holds still while the game is
    // frozen (menus; hit-stop too unless F1 says otherwise). World sprites keep their own time.
    extern float g_Clock;
    extern bool  g_Frozen;
    float DrawClock();                  // g_Clock plus the part of an update drawn ahead

    float Rand(float a, float b);
    float Boost(int tex);               // kBoost for file textures, 1 for the soft dot
    bool On();                          // object alive and F1 master switch on

    // Camera axes in world space (from the inverse view matrix)
    struct View
    {
        XMFLOAT3 right, up, fwd;
    };

    // Quad builder. Quads go into one dynamic vertex buffer and are drawn by Flush with whatever
    // shader, material, texture and blend state are bound; a full buffer flushes on its own.
    // Both windings, so nothing is culled.
    void Quad(const XMFLOAT3& tl, const XMFLOAT3& tr, const XMFLOAT3& bl, const XMFLOAT3& br,
              const XMFLOAT2& uvTl, const XMFLOAT2& uvTr, const XMFLOAT2& uvBl, const XMFLOAT2& uvBr,
              const XMFLOAT4& cTl, const XMFLOAT4& cTr, const XMFLOAT4& cBl, const XMFLOAT4& cBr);
    void Flush();
    // Camera-facing square of size, turned rot radians in the screen
    void Billboard(const XMFLOAT3& c, float size, float rot, const View& view, const XMFLOAT4& col);

    XMFLOAT3 Lerp3(const XMFLOAT3& a, const XMFLOAT3& b, float t);

    // ---- ribbons (VFXRibbon.cpp)
    void RibbonInit();
    void RibbonUninit();
    void RibbonClear();
    void RibbonUpdate();                // expire old points, free released ribbons, F1 previews
    // Two-edged ribbon (sword trail): a = inner edge (v 0), b = outer edge / tip (v 1). Facing
    // ribbons (bolts) are camera-facing around one centre line instead.
    int  RibbonNew(int look, float life, bool facing, float width, float brightness);
    void RibbonEdge(int h, const XMFLOAT3& a, const XMFLOAT3& b, float now);  // same time: replaces the last point
    void RibbonCut(int h);              // the next point starts a new strip (no line to the old one)
    void RibbonRelease(int h);          // no more points: it fades out and frees itself
    void RibbonSetLook(int h, int look);
    void RibbonSetLife(int h, float life);
    bool RibbonAlive(int h);            // still owned by its starter
    bool RibbonShaderReady();
    // Binds the ribbon shader and its material for a look (crescents use it too)
    void RibbonBegin(const MATERIAL& base);
    void RibbonMaterial(const MATERIAL& base, int look, float brightness);
    void DrawRibbons(const MATERIAL& base, const View& view);
    int  RibbonsLive();
    int  RibbonPoints();
    void RibbonDebugUI();

    // ---- particles (VFXParticles.cpp)
    enum Kind
    {
        KFlame,         // licking flame: flame ramp, rises, swells and shrinks
        KEmber,         // tiny hot dot drifting up, flickering
        KSpark,         // velocity-aligned streak: hot core + coloured glow, gravity, floor bounce
        KFlash,         // a quick flash that opens and fades (star, burst, glow, ring)
        KSmoke,         // see-through puff (colour in r g b)
        KMist,          // additive soft puff (frost breath, venom vapour)
        KShard,         // spinning twinkle / crystal, light gravity
        KArc,           // lightning sprite that flickers for a moment
        KDrop,          // heavy droplet (venom): falls, stops on the floor and fades
        KChip,          // see-through rock chip (earth): falls, bounces, tumbles
        KCount
    };
    struct Part
    {
        XMFLOAT3 p, v;
        float life, maxLife, size0, size1, rot, spin, seed, len;
        float r, g, b;                  // colour (HDR for additive kinds)
        float gravity;                  // x the F1 gravity
        bool  jitter;                   // shock sparks change direction every update
        int   tex, kind;
    };
    Part& NewPart(int kind, int tex, const XMFLOAT3& p, float life, float size0, float size1);
    void PartsClear();
    void PartsUpdate(float dt);
    void PartsBuild(int tex, bool additive, const View& view);
    int  PartsCount();
    XMFLOAT3 SparkColor(int look);      // F1 spark colour x glow
    XMFLOAT3 RibbonColor(int look);     // F1 ribbon colour (0..1)
    // The element hit burst at (x, y, z); out = from the player to the hit, slashDir = swing way,
    // scale = spark count, flash = draw the flash sprites and the light
    void HitBurst(float x, float y, float z, bool crit, int look, float outX, float outZ, float slashDir,
                  float scale, bool flash);
    void HitDebugUI();

    // ---- sword (VFXSword.cpp)
    void SwordInit();
    void SwordClear();
    void SwordUpdate();                 // once per fixed update (after Player and Juice)
    void SwordSample();                 // in Draw, after Player::Draw posed the model
    void SwordDrawCrescents(const MATERIAL& base);
    void SwordBuild(int tex, bool additive, const View& view);    // the blade glow
    void SwordDebugUI();
}
