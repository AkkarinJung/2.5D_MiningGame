#pragma once
// Juice: game-feel effects (the guide's sub-objectives). Every effect has an on/off toggle
// and a strength slider in the F1 panel.
//   hit-stop        a 40-60 ms freeze on big hits (kills, crits, explosions)
//   screen shake    scaled by ore grade, explosions and getting hurt
//   damage numbers  pop up and float away, black-outlined; crits big and red, heals pink, XP green
//   debris          chunks in the ore's colour that burst out, bounce and fade (they cast shadows)
//   dust ring       spreads where a block broke
//   level-up burst  a ring of light and particles around the player
//   P2 impact       tiered hit-stop, trauma shake + camera kick, impact sparks, a slash arc
//                   that sweeps through the swing, hit lights, popping numbers, sounds (Sfx)
// (Block wobble lives in TileMap, which owns the blocks; its setting is here too.)
// The textured looks (impact sprites, explosions, mining bursts, sword trail...) belong to the
// VFX class (VFX.h); Juice calls it from the events below.
// Game code calls the static functions; one Juice object in the Game scene does the work.

#include "GameObject.h"
#include "renderer.h"
#include <cstdint>

class Juice : public GameObject
{
public:
    struct Settings
    {
        bool  hitStop = true;        float hitStopStrength = 1.0f;
        bool  shake = true;          float shakeStrength = 1.0f;
        bool  numbers = true;        float numberSize = 1.0f;
        bool  debris = true;         float debrisAmount = 1.0f;
        float debrisSize = 0.06f;    // edge length of a chunk in tiles
        bool  wobble = true;         float wobbleStrength = 1.0f;
        bool  cracks = true;         // ore blocks crack in three stages as they take damage (TileMap)
        bool  dustRing = true;
        bool  levelUpBurst = true;
        // P2 impact
        bool  kick = true;           float kickStrength = 1.0f;
        bool  sparks = true;         float sparkSize = 1.0f;
        bool  slash = false;         float slashAlpha = 0.8f;    // the flat slash band (off: no swing ribbon)
        bool  hitLight = true;
        bool  numberPop = true;
        // P3 getting hit
        bool  hurtVignette = true;   float hurtVignetteStrength = 1.0f;   // red screen-edge flash
        bool  lowHpPulse = true;     // the edges pulse red below 30% HP
        bool  hurtArrow = false;     // a red arc pointing at whatever hit you (off: removed from play, F1 can show it)
        bool  hurtBlink = false;     // old style: the model blinks during i-frames (else it glows)
        // P5b ambient effects
        bool  motes = true;          float moteAmount = 1.0f;    // soft embers, glow puffs and dust clouds
        bool  lampDust = true;       float lampDustAmount = 1.0f;    // specks floating in the lamp light
        // Fireflies: glowing bugs that wander around the player, blinking on and off (town and caves)
        bool  fireflies = true;      float fireflyAmount = 1.0f;
        bool  fireflyLight = true;   // the brightest few light the floor around them
        bool  lampSway = true;       float lampSwayStrength = 1.0f;  // the lamp lags behind and swings
        bool  deathDissolve = true;  float dissolveTime = 0.55f; // monsters burn away in pixel noise
        // P6: debris and motes in one draw call per batch (same look, faster in big fights)
        bool  instancing = true;
        // C9 Options (separate from the F1 tuning above, so neither overwrites the other)
        float optionShake = 1.0f;           // 0..1, multiplies shake
        bool  optionMonsterNumbers = true;  // monster damage numbers on / off
    };

    // ---- called from game code (safe to call when there is no Juice object)
    static void HitStop(float seconds);                         // clamped to 120 ms x strength
    static void Shake(float amount);                            // peak offset in tiles (trauma shake)
    static void Kick(float dirX, float dirZ, float amount);     // camera push along the hit
    // Additive star flash at an impact (element / crit colour)
    static void Spark(float x, float y, float z, uint32_t rgb, float size = 1.0f);
    // A crescent that sweeps through the swing at about hand height: centred on (x, z), facing
    // angle, out to reach, arc radians wide. dir = +1 / -1 sweeps one way or the other.
    static void Slash(float x, float z, float angle, float reach, float arc, uint32_t rgb, float dir, bool big = false);
    // big: larger (weak hits, executions, heals...); crit: largest, a thicker outline and a bigger pop
    static void Number(float x, float y, float z, const char* text, uint32_t rgb, bool big = false, bool crit = false);
    static void Debris(float x, float y, float z, uint32_t rgb, int count, float speed = 1.0f);

    // P5b soft round particles (camera-facing). Embers and glow add light (bloom picks them
    // up); dust is a normal see-through puff that grows and fades.
    static void Embers(float x, float y, float z, uint32_t rgb, int count, float speed = 1.0f);
    static void Dust(float x, float y, float z, uint32_t rgb, int count, float speed = 1.0f);
    static void Glow(float x, float y, float z, uint32_t rgb, float size = 1.0f);
    static void ClearAmbient();         // P5b: new floor (TileMap::Generate) drops motes and specks

    static void BlockHit(int tileX, int tileZ, uint32_t oreRgb);           // chips
    static void NeedPick(int tileX, int tileZ, const char* pickName);      // C2: locked ore: grey chips, "Need a X" at most every 0.9 s
    static void BlockBreak(int tileX, int tileZ, uint32_t oreRgb, int grade);
    // C6: elemRgb != 0 colours the number by element; weakness 1 adds "!" (weak hit), -1 adds
    // "..." (resisted). Crit gold and executed purple still win over the element colour.
    static void MonsterHit(float x, float height, float z, int damage, bool crit, bool executed, bool direct,
                           uint32_t elemRgb = 0, int weakness = 0);
    static void MonsterKilled(float x, float z, uint32_t gooRgb = 0xd0554f);   // P5b: splat colour
    static void PlayerHurt(float x, float z, int damage);
    // P3: where the hit came from (player at px, pz; attacker at fromX, fromZ): edge flash + arc
    static void HurtFrom(float px, float pz, float fromX, float fromZ);
    static void Heal(float x, float z, int amount);
    static void Explosion(float x, float z, float radius = 1.6f);     // radius: shockwave size
    static void LevelUp(float x, float z, int level, bool mining = true);  // C4: false = combat level

    static Settings& GetSettings();
    static int ParticleCount();
    static int MoteCount();             // P5b soft motes + lamp specks + fireflies
    static int DrawCalls();             // P6: Juice's debris + mote draw calls last frame
    static bool InstancingReady();      // P6: instancedVS.cso loaded

    void Init() override;
    void Uninit() override;
    void Update() override;
    void Draw() override;
    void DrawShadow() override;
};
