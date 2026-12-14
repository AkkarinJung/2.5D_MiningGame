#pragma once
// VFX: every textured visual effect in one class, with its own F1 section ("VFX").
// Juice keeps the game feel (hit-stop, shake, numbers, debris, soft motes); VFX draws the looks.
//   VFX.cpp           textures, the quad renderer, world effects (hit impacts, explosions,
//                     mining, monster deaths, level-up, healing), the F1 page
//   VFXRibbon.cpp     ribbons: the sword trail, drawn with vfxRibbonPS in one look per element
//                     (steel, fire, frost, shock, venom, earth); the crescents share the shader
//   VFXParticles.cpp  the particle pool and the element hit sparks (each element its own burst,
//                     colours set in F1)
//   VFXSword.cpp      the sword: a trail that follows the real blade, an element aura on the
//                     blade, a crescent flash when a swing lands (an arrow streak for a thrust)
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
        TexReachRing,                                   // thin soft ring (the melee reach ring on the floor)
        TexDot,                                         // built-in soft dot (stands in for missing files)
        TexMagic,                                       // built-in magic circle (rings, runes, hexagram)
        TexShard,                                       // built-in spike pointing +x (ice and rock spikes)
        TexZap,                                         // built-in jagged lightning bolt pointing +x
        TexZap2,                                        // a second bolt shape (strikes flicker between them)
        TexBubble,                                      // built-in bubble: a thin rim with a shine (poison)
        TexCount
    };
    static const int kFileTextures = TexDot;            // textures loaded from files
    static constexpr float kBoost = 2.6f;               // the pack's alpha peaks near 0.4..0.56: additive colour x this

    // One look per element (ribbons, hit sparks, sword aura). Steel = no element.
    enum Look { LookSteel, LookFire, LookFrost, LookShock, LookVenom, LookEarth, LookCount };
    static int LookFor(Elem elem);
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
    };

    struct HitSettings
    {
        bool  enabled = true;
        bool  melee = true;             // sword, daggers, pickaxe hits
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
        bool  trail = false;            // off by default: no ribbon behind the swing (F1 to try it)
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
        // flair on top of the crescent: an echo crescent, speed lines flying off the arc, a sweep of
        // dust along the floor, glints where the swing ends; finishers add a burst and a third crescent
        bool  flair = true;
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
        // skill effects (VFX.cpp, "Skills"): magic circles, ice, rock, lightning, flame, venom
        bool  magicCircles = true;      // mage casts, Blink, the Meteor's mark
        bool  iceFx = true;             // Ice Nova and Blizzard Step: ice spikes, frost mist, shards
        bool  rockFx = true;            // Ground Slam, Earthsplitter, Quake: rock spikes out of the floor
        bool  stormFx = true;           // Thunderclap lightning, Flame Arc, fire bolts, falling meteor
        bool  poisonFx = true;          // Toxic Cloud, venom bolts and splashes, bubbles on poisoned monsters
        bool  bowFx = true;             // bows: release, arrow air trail, arrow hits, arrows stuck in the floor and walls
        bool  staffFx = true;           // staff bolts: arcane orb trail, sparkles on the cast
        bool  axeFx = true;             // axes: a heavy chop into the floor (crack, chips, dust, a little shake)
        bool  pickaxeFx = true;         // Miner's Pickaxe: overhead chop arc, the point bites the floor, ore sparks on blocks, a clink on monsters
        bool  hammerFx = true;          // hammers (Thunder Hammer, Rockbreaker Maul): a smash: shockwave, crater, cracks, rocks
        bool  spearFx = true;           // spears: stabs with rings of air drilling along them, a tip flash; Javelin throw
        bool  daggerFx = true;          // daggers: X cut marks, shadow wisps, Fan of Knives burst and knife glints, Shadow Dash afterimages
        float skillSize = 1.0f;         // size of the skill effects
        int   reachRing = 1;            // melee reach ring: 0 off, 1 while attacking, 2 always (Options)
        RibbonSettings ribbon;
        HitSettings hit;
        SwordSettings sword;
    };

    static Settings& GetSettings();

    // ---- the melee reach ring: a ring on the floor at the weapon's reach, the part a swing
    // covers lit in the weapon's colour. Player calls ReachRing every update while a melee
    // weapon is held (not dead, no menu) and ReachSwing when a swing starts; VFX fades it.
    static void ReachRing(float x, float z, float reach, float arc, float angle, Elem elem);
    static void ReachSwing();

    // The loading screen's worker: decode the texture files (several at once) so Init, after
    // the fade, only takes them. Any thread; Init loads whatever is missing itself.
    static void PreloadTextures();
    static void DropPreloaded();        // at exit: release any Init never took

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

    // ---- skills ("Skills" in F1)
    // A glowing rune circle turning on the floor: radius in tiles, life in seconds
    static void MagicCircle(float x, float z, float radius, uint32_t rgb, float life);
    static void CastCircle(float x, float z, float angle, uint32_t rgb);    // a bolt cast: circle standing in front, facing the shot
    static void BlinkFx(float fromX, float fromZ, float toX, float toZ);
    static void MeteorMark(float x, float z, float radius, float time);    // circle at the target, fireball falling for time
    static void IceNova(float x, float z, float radius);
    static void IceBurst(float x, float z, float size);                    // a small cluster of ice (dash start, freezes)
    // Frost: a frost bolt's trail and landing, a monster freezing solid and shattering, a chilled monster
    static void FrostTrail(float x, float z, float vx, float vz);
    static void FrostBurst(float x, float z, float size);
    static void FreezeEncase(float x, float z, float height, float radius, float seconds);
    static void IceShatter(float x, float z, float size);
    static void ChillFrost(float x, float z, float height);
    static void RockSpikes(float x, float z, float radius, int count, bool ring, float delay = 0.0f);
    // Earth: the floor splitting along a line, an earth bolt's dust trail and landing, an earth hit
    static void Fissure(float ax, float az, float bx, float bz, float delay = 0.0f);
    static void RockTrail(float x, float z, float vx, float vz);
    static void RockBurst(float x, float z, float size);
    static void EarthHit(float x, float z);
    static void ThunderStrike(float x, float z, float radius);
    static void ZapStrike(float x, float z, float size);                   // one lightning strike (Thunder Hammer hits)
    static void ChainZap(float ax, float az, float bx, float bz);           // a shock chain jumping between two monsters
    // Shock: a shock bolt's trail and landing, a shock hit, crackle on a shocked monster
    static void ShockTrail(float x, float z, float vx, float vz);
    static void ShockBurst(float x, float z, float size);
    static void ShockHit(float x, float z, float height);
    static void ShockStatic(float x, float z, float height);
    // Bows: the string snaps as an arrow leaves (volley: wider and brighter)
    static void BowRelease(float x, float z, float angle, Elem elem, bool volley = false);
    static void ArrowTrail(float x, float z, float vx, float vz);          // a thin streak of air behind it
    static void ArrowHit(float x, float z, float angle, uint32_t rgb);     // an arrow strikes a monster
    static void ArrowThud(float x, float z, float angle, bool wall);       // it sticks: dust or chips, a twang
    // Daggers: Fan of Knives thrown, a thrown knife's glint, Shadow Dash afterimages (every update of the dash)
    static void KnifeFan(float x, float z);
    // Staff: the Mage's Staff bolt in flight (an arcane orb with sparks circling it)
    static void ArcaneTrail(float x, float z, float vx, float vz, uint32_t halo = 0xb090ff, uint32_t pale = 0xe0d4ff);
    static void KnifeTrail(float x, float z, float vx, float vz);
    static void ShadowTrail(float x, float z, float angle);
    static void FlameArc(float x, float z, float facing, float reach, float arc);
    static void FireTrail(float x, float z, float vx, float vz);           // a fire bolt in flight (every update)
    static void FireBurst(float x, float z, float size);                   // flames, embers and a scorch where fire lands
    static void BurnFlames(float x, float z, float height);                // a burning monster (call every update)
    static void ToxicPuff(float x, float z, float radius);
    // Poison: a venom bolt's dripping trail, the splash where it lands, a poisoned monster's bubbles
    static void VenomTrail(float x, float z, float vx, float vz);
    static void VenomSplash(float x, float z, float size);
    static void PoisonBubbles(float x, float z, float height);
    static void Clear();                // new floor: drop every sprite, particle and ribbon

    // ---- hits (VFXParticles.cpp): a player hit on a monster. True if the hit sparks drew it and
    // replace Juice's spark.
    static bool Hit(float x, float y, float z, bool crit, Elem elem);
    static void TestHit(int look, bool crit = false);       // F1

    // ---- sword (VFXSword.cpp)
    // A melee swing landed: centred on (x, z), facing angle, out to reach, arc radians wide
    // quick: a dagger (fast, light): sharp X cut marks and a shadow wisp instead of the heavy sword flair
    // heavy: an axe or hammer: a thicker crescent and a chop into the floor in front
    // hammer (with heavy): the blow is a smash (HammerSmash) instead of an axe chop
    static void Swing(float x, float z, float angle, float reach, float arc, float dir, bool finisher, Elem elem, bool quick = false,
                      bool heavy = false, bool hammer = false);
    // Hammer: the head smashes into the floor at (x, z): shockwave ring, crater, cracks, rocks jumping (big: more)
    static void HammerSmash(float x, float z, bool big, Elem elem);
    // Pickaxe: the point bites the floor at (x, z): stone sparks, chips, a short crack (big: harder)
    static void PickStrike(float x, float z, float angle, bool big);
    // Pickaxe: its own overhead chop - an arc down onto the point at reach (replaces the sword flair)
    static void PickChop(float x, float z, float angle, float reach, bool big);
    // Pickaxe: a block was hit at (x, z): ore-coloured sparks and chips toward angle (locked: a grey clank)
    static void OreSparks(float x, float z, float angle, uint32_t rgb, bool broken, bool locked);
    // Pickaxe: a monster was hit at (x, y, z): a clink star and sharp sparks (big: a finisher)
    static void PickClink(float x, float y, float z, float angle, bool big);
    // Axe / hammer: the blow lands in the floor at (x, z): a crack, chips and dust (big: the floor splits along angle)
    static void AxeChop(float x, float z, float angle, bool big, Elem elem);
    // A stab landed: an arrow-like streak of light shoots forward along angle, out past reach
    // spear: rings of air drilling along the stab and a flash at the tip (SpearRings)
    static void Thrust(float x, float z, float angle, float reach, bool finisher, Elem elem, bool spear = false);
    static void SpearRings(float x, float z, float angle, float reach, bool big, Elem elem);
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
