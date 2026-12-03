#pragma once
// VFX: every textured visual effect in one class, with its own F1 section ("VFX").
// Juice keeps the game feel (hit-stop, shake, numbers, debris, soft motes); VFX draws the looks.
//   VFX.cpp           textures, the quad renderer, world effects (hit impacts, explosions,
//                     mining, monster deaths, level-up, healing), the F1 page
//   VFXRibbon.cpp     ribbons: trails drawn with vfxRibbonPS in one look per element (steel,
//                     fire, frost, shock, venom, earth). The sword trail, bolt trails and Sword
//                     Wave trails all use them; anything else can start one (RibbonStart)
//   VFXParticles.cpp  the particle pool and the element hit sparks (each element its own burst,
//                     colours set in F1)
//   VFXSword.cpp      the sword: a trail that follows the real blade, an element aura on the
//                     blade, a crescent flash when a swing lands
// Textures come from asset\VFX\particle_pack (white on transparency, tinted per use). A missing
// file only turns that one effect off (Juice falls back to its built-in look where it has one).
// Everything is drawn as quads from one dynamic vertex buffer, one draw call per texture and
// blend mode (plus one per ribbon). Game code calls the static functions; one VFX object in the
// Game scene does the work.

#include "GameObject.h"
#include "renderer.h"
#include "ElementData.h"
#include <cstdint>

class VFX : public GameObject
{
public:
    enum Tex
    {
        TexStar1, TexStar2, TexStar3, TexStar4,         // impact stars
        TexFire1, TexFire2,                             // fireball
        TexFlame1, TexFlame2,                           // flame tongues (pointing +x)
        TexSmoke1, TexSmoke2, TexSmoke3, TexSmoke4,
        TexRing,                                        // shockwave on the floor
        TexLight,                                       // explosion / hit burst
        TexDirt,                                        // rock spray
        TexTrailSoft, TexTrailWisp,                     // old slash band (horizontal streaks)
        TexFlare,                                       // bright point (blade tip)
        TexGlint,                                       // small four-point twinkle
        TexScratch,                                     // three claw lines
        TexStreak,                                      // thin line (pointing +x): spark streaks
        TexGlow,                                        // soft round glow
        TexHitRing,                                     // thick ring (crits)
        TexBolt1, TexBolt2,                             // lightning
        TexDirtBurst, TexDirtSmall,                     // rock bursts
        TexTwirl,                                       // swirl (level-up, healing)
        TexCrystal,                                     // star with a halo (frost, rare ore)
        TexLick1, TexLick2,                             // flames licking upward (fire aura)
        TexDot,                                         // built-in soft dot (stands in for missing files)
        TexCount
    };
    static const int kFileTextures = TexDot;            // textures loaded from files
    static constexpr float kBoost = 2.6f;               // the pack's alpha peaks near 0.4..0.56: additive colour x this

    // One look per element (ribbons, hit sparks, sword aura). Steel = no element.
    enum Look { LookSteel, LookFire, LookFrost, LookShock, LookVenom, LookEarth, LookCount };
    static int LookFor(Elem elem);
    static int LookForColor(uint32_t rgb);      // an element colour (bolts carry one) -> its look
    static const char* LookName(int look);

    struct RibbonSettings
    {
        bool  enabled = true;
        float brightness = 1.0f;
        float scrollSpeed = 1.0f;       // how fast flames, arcs and goo move
        float color[LookCount][3] =     // each look's colour (the shader builds dark / hot from it)
        {
            { 0.35f, 0.50f, 0.90f },    // steel
            { 1.00f, 0.32f, 0.05f },    // fire
            { 0.35f, 0.80f, 1.00f },    // frost
            { 1.00f, 0.88f, 0.35f },    // shock
            { 0.45f, 1.00f, 0.20f },    // venom
            { 0.80f, 0.55f, 0.25f },    // earth
        };
        bool  bolts = true;             float boltWidth = 0.20f;    float boltLife = 0.22f;
        bool  waves = true;             float waveWidth = 0.55f;    float waveLife = 0.25f;
    };

    struct HitSettings
    {
        bool  enabled = true;
        bool  melee = true;             // sword, daggers, mattock hits
        bool  bolts = true;             // bolt, wave and blast hits
        bool  elementExtras = true;     // fire burst, frost shards, shock arcs, venom drops, earth chips
        float amount = 1.0f;            // spark count
        float glow = 2.6f;              // HDR brightness of the sparks (above 1 blooms)
        float gravity = 9.0f;           float bounce = 0.4f;
        float color[LookCount][3] =     // spark colour per element
        {
            { 0.85f, 0.92f, 1.00f },    // steel
            { 1.00f, 0.45f, 0.12f },    // fire
            { 0.60f, 0.90f, 1.00f },    // frost
            { 1.00f, 0.95f, 0.55f },    // shock
            { 0.60f, 1.00f, 0.30f },    // venom
            { 0.90f, 0.70f, 0.40f },    // earth
        };
        bool  critTint = true;          float critColor[3] = { 1.0f, 0.82f, 0.4f };
        bool  flash = true;             float flashSize = 1.0f;
        bool  light = true;
        bool  smoke = true;
        bool  replaceOld = true;        // skip Juice's star spark and the impact sprites
        bool  crowdScale = true;        // many hits in one update (area attacks): smaller bursts,
        int   crowdLights = 4;          // and only the first few get a flash and a light
    };

    struct SwordSettings
    {
        bool  enabled = true;
        int   mode = 0;                 // 0 = the weapon's element, 1.. = force a look (look + 1)
        // trail
        bool  trail = true;
        float trailLife = 0.20f;        // seconds a trail point lives
        float trailInner = 0.30f;       // where the ribbon starts along the weapon (0 handle .. 1 tip)
        float trailOuter = 1.08f;       // and ends (a little past the tip reads bigger)
        float trailMinSpeed = 2.5f;     // tip speed (tiles/s) before the trail starts
        bool  miningTrail = false;      // also on the overhead mining swing
        bool  replaceOldSlash = true;   // hide Juice's flat slash band (the trail does its job)
        // element aura on the blade (fire flames, frost mist, shock arcs, venom drips, earth dust)
        bool  aura = true;              float auraRate = 1.0f;
        bool  idleAura = true;          // keep it going between swings
        bool  bladeGlow = true;         // glow along the blade and a point light on it
        // swing
        bool  crescent = true;          float crescentSize = 1.0f;
    };

    struct Settings
    {
        bool  enabled = true;           // everything below
        bool  textures = true;          // world effects use the textures (off: Juice's built-in look)
        float intensity = 1.0f;         // brightness of everything additive
        bool  freezeInHitStop = true;   // ribbons and particles hold still during hit-stop
        // world effects
        bool  impacts = true;           // glow, claw scratch, streaks, crit ring (when hit sparks are off)
        bool  elementTouch = true;      // fire puff, lightning, frost crystal, venom cloud, rock burst
        bool  explosions = true;        // flash, fireball, flame tongues, shockwave, dirt, smoke
        bool  mining = true;            // grit off the rock, rock burst, rare-ore flare and twinkles
        bool  monsterDeath = true;      // glow and a puff in the monster's colour
        bool  levelUpHeal = true;       // swirls on the floor, flash, rising twinkles
        bool  swingTip = true;          // old slash band: flare on the blade tip, finisher ring
        RibbonSettings ribbon;
        HitSettings hit;
        SwordSettings sword;
    };

    static Settings& GetSettings();

    // ---- textures (Juice's star sparks and slash band use them too)
    // nullptr when the file is missing or textures are off in F1
    static ID3D11ShaderResourceView* Texture(int tex);
    static int TexturesLoaded();        // of kFileTextures

    // ---- world effects: true if VFX drew it (Juice then skips its built-in fallback)
    static bool Impact(float x, float y, float z, uint32_t rgb, bool big, Elem elem);
    static bool Explosion(float x, float z, float radius);
    static void BlockHit(float x, float z);
    static void BlockBreak(float x, float z, uint32_t oreRgb, int grade);
    static void MonsterKilled(float x, float z, uint32_t gooRgb);
    static void Heal(float x, float z);
    static void LevelUp(float x, float z);
    static void SwingTip(float x, float z, uint32_t rgb, bool big);    // old slash band's sweeping head
    static void FinisherRing(float x, float z, float reach, uint32_t rgb);
    static void Clear();                // new floor: drop every sprite, particle and ribbon

    // ---- ribbons (VFXRibbon.cpp). A handle is 0 when nothing was started (all calls accept 0).
    // A camera-facing trail width wide whose points live life seconds, in a look (Look).
    static int  RibbonStart(int look, float width, float life, float brightness = 1.0f);
    static void RibbonPoint(int ribbon, float x, float y, float z);    // once per update
    static void RibbonHead(int ribbon, float x, float y, float z);     // where it is drawn this frame
    static void RibbonStop(int ribbon);                                // fades out on its own
    static int  BoltTrail(uint32_t rgb);    // Projectiles: a ribbon for a bolt (0 if off in F1)
    static int  WaveTrail();                // ... and for a Sword Wave (the weapon's element)

    // ---- hits (VFXParticles.cpp): a player hit on a monster. True if the hit sparks drew it and
    // replace Juice's spark.
    static bool Hit(float x, float y, float z, bool crit, Elem elem);
    static void TestHit(int look, bool crit = false);       // F1

    // ---- sword (VFXSword.cpp)
    // A melee swing landed: centred on (x, z), facing angle, out to reach, arc radians wide
    static void Swing(float x, float z, float angle, float reach, float arc, float dir, bool finisher, Elem elem);
    static bool ReplacesSlash();        // Player: skip Juice::Slash
    static void TestSwing(int look);    // F1

    // ---- F1
    static void DrawDebugUI();          // the body of the F1 "VFX" section
    static int SpriteCount();
    static int ParticleCount();
    static int DrawCalls();

    void Init() override;
    void Uninit() override;
    void Update() override;
    void Draw() override;
};
