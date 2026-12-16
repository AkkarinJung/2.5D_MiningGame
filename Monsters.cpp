// Monsters.cpp
// Monster AI (wake/sleep, distance-map steering, slime hops, bat zigzag, goblin chase,brute wind-up and charge), contact damage, melee hits from the player, spawning,
// C6: element hits (weakness x1.5 / resist x0.4), burn / chill / freeze / poison / stagger
// timers, shock chains, burn spread and frozen shatters,
// potion drops (handed to Pickups), and drawing everything as camera-facing
// pixel-art billboards (the animated Lantern Depths sheet, see kMonsterArt in MonsterData.h),
// with HP bars over hurt monsters.

#include "main.h"
#include "renderer.h"
#include "manager.h"
#include "Camera.h"
#include "Player.h"
#include "TileMap.h"
#include "Monsters.h"
#include "GameState.h"
#include "Text.h"
#include "Juice.h"
#include "DebugUI.h"
#include "Pickups.h"
#include "Elements.h"
#include "Culling.h"
#include "Projectiles.h"
#include "Lighting.h"
#include "Sfx.h"
#include "Util.h"
#include "VFX.h"
#include "animationModel.h"
#include "ModelCache.h"
#include "CharacterData.h"     // the player's toon settings (bands, softness), shared by the models
#include "imgui/imgui.h"
#include <cmath>
#include <fstream>
#include <iterator>
#include <string>
#include <cstdio>
#include <algorithm>
#include <climits>
#include <cfloat>

namespace
{
    const int kDX[4] = { 0, 1, 0, -1 };
    const int kDZ[4] = { -1, 0, 1, 0 };
    const float kPlayerRadius = 0.3f;
    // P3 fairness: monsters hurt the player only inside 70% of the player's size, so a hit
    // that looks like a near miss is a miss
    const float kPlayerHurtRadius = kPlayerRadius * 0.7f;
    // Monsters stop this far from the player's middle (plus their own radius) instead of walking
    // into the player: a little inside kPlayerHurtRadius, so lunges and the brute's charge still reach
    const float kPlayerBody = kPlayerHurtRadius - 0.02f;

    enum BruteState : uint8_t { BruteWalk, BruteWindUp, BruteCharge, BruteRest };
    const float kBruteRestTime = 0.9f;  // seconds the brute rests after a charge
    const float kBruteWindUp = 0.6f;    // seconds of warning before the charge
    const float kBruteChargeTime = 0.5f;
    const float kBruteChargeSpeed = 7.5f;   // tiles per second

    // P3 telegraphed attacks. Instead of hurting on touch, a monster close to the player stops,
    // winds up (glows red, crouches, "!" pops), then lunges along the direction it locked at
    // the start of the wind-up. Only the lunge hurts, once. Then it recovers before trying again.
    enum AtkState : uint8_t { AtkReady, AtkWindUp, AtkLunge, AtkRecover };
    // What a close wind-up ends in: a lunge, a burst around itself (no lunge), or nothing (a pure
    // shooter). A type with shots also fires them from shotFrom..shotTo tiles away.
    enum AtkKind : uint8_t { KindLunge, KindBurst, KindNone };
    struct AttackDef
    {
        float trigger;      // starts winding up within (its radius + player radius + this) tiles
        float windUp;       // seconds of warning
        float lunge;        // seconds of lunging
        float lungeSpeed;   // tiles per second
        float recover;      // seconds before it can start another
        AtkKind kind = KindLunge;
        float burst = 0.0f;         // KindBurst: radius (tiles) around itself
        float again = 0.0f;         // chance of lunging a second time straight after (re-aimed)
        int   shots = 0;            // orbs per shot (0: never shoots), fanned spread apart (radians)
        float spread = 0.0f;
        float shotFrom = 0.0f, shotTo = 0.0f;   // shoots from this far .. this far (tiles, centres)
        float shotSpeed = 0.0f, shotRange = 0.0f;
        float shotRecover = 0.0f;   // seconds after a shot
        uint32_t shotRgb = 0;
        float keep = 0.0f;          // > 0: stays about this far from the player (tiles)
    };
    // Slime, Bat, Goblin, Brute (unused: the brute charges), Ember Slime, Frost Bat, Chomp Bomb, Witch (unused),
    // Rust Beetle (horn rush: long, from farther), Lockjaw (leaping bite), Wick Wisp (ember shot),
    // Sporecap (spore burst), Tangle Spider (web shot, lunge up close), Ragbound (ink volley).
    // The goblin lunges again 30% of the time.
    // (the Chomp Bomb's wind-up is its fuse: when it runs out it explodes instead of lunging)
    const AttackDef kAttack[(int)MonsterType::Count] =
    {
        { 0.55f, 0.42f, 0.18f, 4.5f, 0.75f },
        { 0.50f, 0.30f, 0.14f, 6.5f, 0.60f },
        { 0.60f, 0.34f, 0.16f, 6.5f, 0.55f, KindLunge, 0.0f, 0.30f },
        { 0.00f, 0.00f, 0.00f, 0.0f, 0.00f },
        { 0.55f, 0.38f, 0.18f, 5.0f, 0.70f },
        { 0.50f, 0.28f, 0.14f, 7.0f, 0.55f },
        { 0.60f, 0.90f, 0.00f, 0.0f, 0.00f },
        { 0.00f, 0.00f, 0.00f, 0.0f, 0.00f },     // the witch has her own moves (UpdateWitch)
        { 2.60f, 0.55f, 0.38f, 8.5f, 1.00f },
        { 2.00f, 0.45f, 0.30f, 8.0f, 0.90f },
        { 0.00f, 0.50f, 0.00f, 0.0f, 0.00f, KindNone, 0.0f, 0.0f,
          1, 0.00f, 0.0f, 6.0f, 5.5f, 7.0f, 1.6f, 0xff8a30, 3.5f },
        { 0.70f, 0.70f, 0.00f, 0.0f, 0.90f, KindBurst, 1.3f },
        { 0.55f, 0.28f, 0.14f, 7.0f, 0.55f, KindLunge, 0.0f, 0.0f,
          1, 0.00f, 2.5f, 5.0f, 6.0f, 6.0f, 1.4f, 0xe8e0d0 },
        { 0.00f, 0.55f, 0.00f, 0.0f, 0.00f, KindNone, 0.0f, 0.0f,
          3, 0.28f, 0.0f, 6.0f, 5.0f, 7.0f, 2.0f, 0x9a6ad8, 4.0f },
    };
    const float kLungeReach = 0.12f;    // a lunge hurts a little beyond touching

    // Recolour one pixel (RGBA in memory): the first band that holds its hue turns the hue and
    // scales its saturation and brightness. Dark outlines and pale highlights (low saturation or
    // brightness) keep their colour, and so do hues outside every band.
    uint32_t Recolour(uint32_t px, const HueBand* bands, int bandCount)
    {
        if ((px >> 24) == 0)
            return px;                                  // transparent
        const float r = (px & 0xFF) / 255.0f, g = ((px >> 8) & 0xFF) / 255.0f, b = ((px >> 16) & 0xFF) / 255.0f;
        const float mx = std::max(r, std::max(g, b)), mn = std::min(r, std::min(g, b));
        const float v = mx, d = mx - mn, sat = mx > 0.0f ? d / mx : 0.0f;
        if (sat < 0.25f || v < 0.2f)
            return px;
        float h;                                        // 0..6
        if (mx == r)      h = (g - b) / d;
        else if (mx == g) h = 2.0f + (b - r) / d;
        else              h = 4.0f + (r - g) / d;
        if (h < 0.0f) h += 6.0f;
        const HueBand* band = nullptr;
        for (int i = 0; i < bandCount && !band; i++)
            if (bands[i].shift != 0.0f && h * 60.0f >= bands[i].from && h * 60.0f < bands[i].to)
                band = &bands[i];
        if (!band)
            return px;
        h = fmodf(h + band->shift / 60.0f, 6.0f);
        if (h < 0.0f) h += 6.0f;
        const float s2 = std::min(1.0f, sat * band->satMul), v2 = std::min(1.0f, v * band->valMul);
        const float c = v2 * s2, x = c * (1.0f - fabsf(fmodf(h, 2.0f) - 1.0f)), m = v2 - c;
        float rr = 0, gg = 0, bb = 0;
        switch ((int)h)
        {
        case 0:  rr = c; gg = x; break;
        case 1:  rr = x; gg = c; break;
        case 2:  gg = c; bb = x; break;
        case 3:  gg = x; bb = c; break;
        case 4:  rr = x; bb = c; break;
        default: rr = c; bb = x; break;
        }
        const uint32_t R = (uint32_t)((rr + m) * 255.0f + 0.5f), G = (uint32_t)((gg + m) * 255.0f + 0.5f),
                       B = (uint32_t)((bb + m) * 255.0f + 0.5f);
        return (px & 0xFF000000u) | (B << 16) | (G << 8) | R;
    }

    // Load a PNG as RGBA8 (kept alive in the ScratchImages); nullptr if it fails
    const Image* LoadRgba(const wchar_t* path, ScratchImage& loaded, ScratchImage& converted)
    {
        TexMetadata meta;
        if (FAILED(LoadFromWICFile(path, WIC_FLAGS_IGNORE_SRGB, &meta, loaded)))
            return nullptr;
        const Image* img = loaded.GetImage(0, 0, 0);
        if (img && img->format != DXGI_FORMAT_R8G8B8A8_UNORM)
            img = SUCCEEDED(Convert(*img, DXGI_FORMAT_R8G8B8A8_UNORM, TEX_FILTER_DEFAULT, TEX_THRESHOLD_DEFAULT,
                converted)) ? converted.GetImage(0, 0, 0) : nullptr;
        return img;
    }

    const float kChompBlast = 1.6f;     // Chomp Bomb blast radius (tiles)

    // ---- the Gloamleaf Witch (floor 5 boss). Her fight pattern is written up in the docs
    // (dev-guide-v2.md, "The Gloamleaf Witch"); keep the two in step when these change.
    enum WitchClip : uint8_t { WIdle, WWalk, WStrike, WHurt, WDie, WMend, WThorn, WStar, WClipCount };
    struct WitchClipDef
    {
        const wchar_t* sheet;           // asset\Monster\gloamleaf-witch-32x32\sheets\<name>.png
        int  frames;                    // per facing (rows: S, SE, E, NE, N, NW, W, SW)
        uint16_t ms[10];                // frame times from the pack's README
        bool loop;
    };
    const WitchClipDef kWitchClip[WClipCount] =
    {
        { L"idle.png",     6, { 220, 145, 160, 230,  85, 130 }, true },
        { L"walk.png",     8, {  92,  79,  82,  87,  92,  79,  82,  87 }, true },
        { L"attack.png",   8, { 105,  85,  61,  42,  58,  72,  84, 125 }, false },     // Branch strike, contact on 5
        { L"hurt.png",     5, {  46,  90,  82,  94, 125 }, false },
        { L"die.png",      9, {  85,  70,  85,  75,  60,  63,  94, 120, 300 }, false },  // holds the last pose
        { L"heal.png",     8, { 105,  95,  92, 115, 130, 122, 100, 150 }, false },     // Wildflower mend, heal on 5
        { L"thorn.png",    8, { 110,  90,  85,  65,  45,  70,  90, 140 }, false },     // Gilded orb (the pack's thorn cast), release on 5
        { L"starfall.png", 10, { 110, 105,  90, 110, 110,  65,  55,  80,  95, 145 }, false },   // Starfall, cast on 7
    };
    const int kWitchCols = 10;          // widest clip (Starfall)

    // Her moves: WitchMove = walking (keeps a middle distance); the others play one clip.
    enum WitchState : uint8_t { WitchMove, WitchStrike, WitchThorn, WitchStar, WitchMend };
    struct WitchActionDef
    {
        uint8_t clip;
        float   speed;                  // clip playback speed (below 1: a slower, readable wind-up)
        int     cueFrame;               // 0-based frame where it hits / casts
    };
    const WitchActionDef kWitchAction[5] =
    {
        { WIdle,   1.0f, 0 },
        { WStrike, 0.6f, 4 },           // ~0.49 s wind-up, then the staff connects
        { WThorn,  1.1f, 4 },           // ~0.32 s, then the orb(s) leave
        { WStar,   1.2f, 6 },           // ~0.49 s, then the marks appear under the player
        { WMend,   0.8f, 4 },           // ~0.51 s channel: a hit before then cancels the heal
    };
    const float kWitchNear = 2.6f, kWitchFar = 5.5f;    // keeps the player between these (tiles)
    const float kWitchStrikeRange = 1.8f;               // Branch strike: only this close
    const float kWitchStrikeArc = 1.0f;                 // half-angle it reaches (radians)
    const float kWitchCooldown[2][2] = { { 1.1f, 1.6f }, { 0.7f, 1.1f } };   // pause between moves (phase 1, 2)
    const float kWitchThornChance = 0.55f;              // at range: Gilded orb, else Starfall
    const float kWitchDartSpeed = 6.5f, kWitchDartRange = 11.0f;   // her orbs
    const int   kWitchDartsEnraged = 3;                 // phase 2: a fan of three orbs
    const float kWitchDartSpread = 0.3f;                // radians between them
    const float kWitchStarDelay = 1.0f, kWitchStarRadius = 1.1f;
    const float kWitchStarDamage = 1.5f;                // x her attack
    const int   kWitchStarsEnraged = 3;                 // phase 2: one on the player, two near
    const float kWitchHealBelow = 0.6f, kWitchHeal = 0.10f, kWitchHealCool = 12.0f;
    const float kWitchEnrage = 0.5f;                    // phase 2 below this much HP
    const float kWitchControl = 3.0f;                   // freeze and stun wear off this many times as fast
    const uint32_t kWitchGold = 0xffcf4a;

    // Frame of a clip after t seconds (loops, or holds the last frame)
    int WitchFrame(int clip, float t)
    {
        const WitchClipDef& c = kWitchClip[clip];
        int total = 0;
        for (int f = 0; f < c.frames; f++)
            total += c.ms[f];
        int ms = (int)(t * 1000.0f);
        if (c.loop)
            ms %= std::max(1, total);
        for (int f = 0; f < c.frames; f++)
        {
            if (ms < c.ms[f])
                return f;
            ms -= c.ms[f];
        }
        return c.frames - 1;
    }
    float WitchClipTime(int clip, int upToFrame)    // seconds before frame upToFrame starts
    {
        int ms = 0;
        for (int f = 0; f < upToFrame && f < kWitchClip[clip].frames; f++)
            ms += kWitchClip[clip].ms[f];
        return ms * 0.001f;
    }
    // Facing 0..7 (S, SE, E, NE, N, NW, W, SW) for a direction on the floor (toward the camera is -z)
    uint8_t WitchDir(float dx, float dz)
    {
        const float a = atan2f(dz, dx);                 // E 0, N +pi/2, S -pi/2
        int k = (int)floorf((a + XM_PIDIV2) / XM_PIDIV4 + 0.5f);
        return (uint8_t)(((k % 8) + 8) % 8);
    }
    void SetWitchClip(Monster& m, uint8_t clip)
    {
        if (m.clip != clip)
        {
            m.clip = clip;
            m.clipT = 0.0f;
        }
    }

    // Chomp Bomb fuse face, drawn on one 32x32 cell (RGBA in memory) of the free idle art: the
    // eyes (single-pixel-wide dark lines) are painted over in the body colour and redrawn as a
    // squeezed-shut "> <" (the left eye of the pair '>', the right one '<').
    void Squint(uint32_t* c)
    {
        const uint32_t kEye = 0xFF0E2639u, kBody = 0xFFA0D8F3u;     // #39260e, #f3d8a0
        int top[32];
        int lo = 32, hi = -1;
        for (int x = 0; x < 32; x++)
        {
            top[x] = -1;
            for (int y = 0; y < 32; y++)
                if (c[y * 32 + x] == kEye)
                {
                    if (top[x] < 0)
                        top[x] = y;
                    c[y * 32 + x] = kBody;
                }
            if (top[x] >= 0)
            {
                lo = std::min(lo, x);
                hi = std::max(hi, x);
            }
        }
        if (hi < 0)
            return;                                     // no face (the back view)
        for (int x = lo; x <= hi; x++)
        {
            if (top[x] < 0)
                continue;
            const int t = top[x];
            const int s = (lo == hi || x * 2 <= lo + hi) ? 1 : -1;     // '>' or '<'
            const int px[5] = { x - s, x, x + s, x, x - s }, py[5] = { t, t + 1, t + 2, t + 3, t + 4 };
            for (int i = 0; i < 5; i++)
                if (px[i] >= 0 && px[i] < 32 && py[i] < 32 && (c[py[i] * 32 + px[i]] >> 24) == 255)
                    c[py[i] * 32 + px[i]] = kEye;
        }
    }

    float AngleDiff(float a, float b)
    {
        float d = a - b;
        while (d > XM_PI)  d -= XM_2PI;
        while (d < -XM_PI) d += XM_2PI;
        return fabsf(d);
    }

    // Line of sight sampled every half tile; walls block it, ore blocks do not.
    bool ClearLine(const TileMap& map, float ax, float az, float bx, float bz)
    {
        const float dx = bx - ax, dz = bz - az;
        const int n = (int)ceilf(std::max(fabsf(dx), fabsf(dz)) * 2.0f);
        for (int s = 1; s < n; s++)
        {
            const float t = (float)s / n;
            if (map.Get((int)floorf(ax + dx * t), (int)floorf(az + dz * t)) == Tile::Wall)
                return false;
        }
        return true;
    }

    // A shot's line: like ClearLine, but ore blocks and the town's rocks stop it too (they stop
    // the orbs), so a shooter does not fire into one or hold still behind it
    bool ShotLine(const TileMap& map, float ax, float az, float bx, float bz)
    {
        const float dx = bx - ax, dz = bz - az;
        const int n = (int)ceilf(std::max(fabsf(dx), fabsf(dz)) * 2.0f);
        for (int s = 1; s < n; s++)
        {
            const float t = (float)s / n;
            const int tx = (int)floorf(ax + dx * t), tz = (int)floorf(az + dz * t);
            const Tile tile = map.Get(tx, tz);
            if (tile == Tile::Wall || tile == Tile::Block || map.IsTownRock(tx, tz))
                return false;
        }
        return true;
    }

    // Bolts and arrows: monsters are flat sprites facing the camera, so a bolt hits one where it
    // crosses the sprite as it looks on screen, not only over its footprint on the floor. The
    // camera looks down about 57 degrees toward +z (Camera.cpp: (0, -10.2, 6.6)), so screen right
    // is world +x and the sprite stands along (0, 0.543, 0.84) from its feet.
    const float kBoltY = 0.42f;         // bolts and arrows fly at about this height (Projectiles.cpp)
    const float kUpY = 0.543f, kUpZ = 0.84f;

    // How far the bolt at (x, z) is from the monster, or -1 for a miss. A hit: inside the floor
    // circle (radius + extra), or over the sprite's body (its middle 80 % across, up to 85 % of its
    // height) with no wall or ore block between the bolt and the monster.
    float BoltHitDist(const Monster& m, const TileMap* map, float x, float z, float extra)
    {
        const MonsterDef& def = kMonster[(int)m.type];
        const float dx = x - m.x, dz = z - m.z;
        const float d = sqrtf(dx * dx + dz * dz);
        if (d < def.radius + extra)
            return d;
        const float h = def.height;
        if (fabsf(dx) >= h * 0.4f + extra * 0.5f)
            return -1.0f;
        const float feetY = kMonsterArt[(int)m.type].hover;
        const float up = dz * kUpZ + (kBoltY - feetY) * kUpY;    // along the sprite, from its feet
        if (up < -extra * 0.5f || up > h * 0.85f)
            return -1.0f;
        if (map)
        {
            const int n = (int)ceilf(d * 4.0f);                   // every quarter tile
            for (int s = 1; s < n; s++)
            {
                const float t = (float)s / n;
                const Tile tile = map->Get((int)floorf(x - dx * t), (int)floorf(z - dz * t));
                if (tile == Tile::Wall || tile == Tile::Block)
                    return -1.0f;
            }
        }
        return d;
    }

    // P5b: the colour a monster splats and dissolves in (0xRRGGBB): its body colour
    // (slime green, bat purple, bone dust, golem stone; the recoloured ones match their tint)
    uint32_t GooColor(MonsterType type)
    {
        return kMonsterArt[(int)type].goo;
    }

}

// ---------------------------------------------------------------- setup

// The 3D models, per monster type (asset/Monster/3D/<folder>/Separate: <name>_Idle.fbx, _Walk.fbx,
// _Attack.fbx, each with the mesh and one clip). size: tiles across the model's longest side (extent: that side in the file's units, Blender centimetres); lift:
// tiles from the monster's feet height (DrawY) to the model's origin (midY: model units, the
// point placed there). A recoloured type shares its look-alike's model with a tint.
struct MonsterModelDef
{
    const char* name;           // null: stays a sprite
    const char* folder;         // null: the same as name
    float extent;
    float midY;
    float size;
    float lift;
    XMFLOAT3 tint;
};
static const char* const kSlimeModel = "Brine-Slime";
static const char* const kBatModel = "Gutter-Bat";
static const MonsterModelDef kModelDef[kMonsterTypeCount] =
{
    { kSlimeModel, nullptr, 121.2f, 0.0f, 0.85f, 0.0f, XMFLOAT3(1.0f, 1.0f, 1.0f) },          // Cave Slime
    { kBatModel, nullptr, 153.1f, 3.96f, 0.80f, 0.34f, XMFLOAT3(1.0f, 1.0f, 1.0f) },          // Gloom Bat (centred: it flies)
    { "Bellbone", nullptr, 121.9f, 0.0f, 1.05f, 0.0f, XMFLOAT3(1.0f, 1.0f, 1.0f) },           // Goblin
    { "Grout-Golem", nullptr, 178.0f, 0.0f, 1.90f, 0.0f, XMFLOAT3(1.0f, 1.0f, 1.0f) },        // Stone Brute
    { kSlimeModel, nullptr, 121.2f, 0.0f, 0.85f, 0.0f, XMFLOAT3(3.5f, 0.6f, 0.25f) },         // Ember Slime: orange
    { kBatModel, nullptr, 153.1f, 3.96f, 0.80f, 0.34f, XMFLOAT3(0.6f, 1.05f, 1.6f) },         // Frost Bat: ice blue
    { "Chomp", "Chomp-Sprout", 119.5f, 0.0f, 0.85f, 0.0f, XMFLOAT3(1.0f, 1.0f, 1.0f) },              // Chomp Bomb
    { nullptr, nullptr, 1.0f, 0.0f, 1.0f, 0.0f, XMFLOAT3(1.0f, 1.0f, 1.0f) },                 // Witch: sprite
    // the floaters' files already float the body over their origin: it goes down to the floor
    { "Rust-Beetle", nullptr, 142.7f, 0.0f, 1.10f, 0.0f, XMFLOAT3(1.0f, 1.0f, 1.0f) },
    { "Lockjaw", nullptr, 116.9f, 0.0f, 0.85f, 0.0f, XMFLOAT3(1.0f, 1.0f, 1.0f) },
    { "Wick-Wisp", nullptr, 115.7f, 0.0f, 0.80f, -0.15f, XMFLOAT3(1.0f, 1.0f, 1.0f) },
    { "Sporecap", nullptr, 118.4f, 0.0f, 0.95f, 0.0f, XMFLOAT3(1.0f, 1.0f, 1.0f) },
    { "Tangle-Spider", nullptr, 151.5f, 0.0f, 1.10f, 0.0f, XMFLOAT3(1.0f, 1.0f, 1.0f) },
    { "Ragbound", nullptr, 133.1f, 0.0f, 0.90f, -0.15f, XMFLOAT3(1.0f, 1.0f, 1.0f) },
};

// The clips. Idle and walk loop; attack plays once (1.25 s) with its hit pose at 0.583 s, timed
// to land when the lunge (the brute's charge, the Chomp Bomb's blast) starts.
enum ModelClip : uint8_t { ClipIdleM, ClipWalkM, ClipAttackM, ModelClipCount };
static const char* const kModelClipName[ModelClipCount] = { "idle", "walk", "attack" };
static const char* const kModelClipFile[ModelClipCount] = { "Idle", "Walk", "Attack" };
static const float kAttackClipLength = 1.25f;
static const float kAttackClipContact = 0.583f;
static const float kModelBlendTime = 0.15f;

static std::string ModelClipPath(int type, int clip)
{
    const MonsterModelDef& def = kModelDef[type];
    return std::string("asset\\Monster\\3D\\") + (def.folder ? def.folder : def.name) + "\\Separate\\" + def.name +
        "_" + kModelClipFile[clip] + ".fbx";
}

void Monsters::LoadAssets()
{
    for (int t = 0; t < kMonsterTypeCount; t++)
    {
        const char* name = kModelDef[t].name;
        bool seen = false;
        for (int u = 0; u < t; u++)
            seen = seen || (kModelDef[u].name == name);
        if (!name || seen)
            continue;
        for (int c = 0; c < ModelClipCount; c++)
        {
            const std::string file = ModelClipPath(t, c);
            if (!std::ifstream(file).good())
                continue;
            if (c == ClipIdleM)
            {
                ModelCache::Preload(file.c_str(), ModelCache::kModelFlags);     // the mesh
                ModelCache::PreloadTextures(file.c_str());
            }
            ModelCache::Preload(file.c_str(), ModelCache::kAnimationFlags);
        }
    }
}

// A 3D model's clip and facing, each update (not while frozen: it holds its pose).
// Clip: attack from the start of a wind-up (the brute's too, the Chomp Bomb's fuse), timed so its
// hit pose lands as the wind-up ends, then played out at normal speed; else walk while it moves
// (faster or slower with its speed), idle while it stands. A slime's walk (a bounce) restarts at
// each hop, timed to last until the next one, and it idles only while asleep. Each change blends
// over 0.15 s.
// vx, vz: how fast it really moved this update (tiles/s; its position change, so the chase, the
// wander and sliding along walls all count).
// Facing: turns smoothly toward where it goes, at the spot it locked on to while it winds up and
// lunges (the brute: its charge angle), or at the player while it stands still.
void Monsters::UpdateModelAnim(Monster& m, float vx, float vz, float px, float pz, float dt)
{
    const float speed2 = vx * vx + vz * vz;
    const bool brute = m.type == MonsterType::Brute;
    const bool windUp = brute ? m.state == BruteWindUp : m.atk == AtkWindUp;
    const bool attacking = windUp || (brute ? m.state == BruteCharge : m.atk == AtkLunge);
    const float windUpTime = brute ? kBruteWindUp : kAttack[(int)m.type].windUp;

    // a slime moves in hops: its walk clip (a bounce) plays the whole hop, from the jump, and
    // restarts at each one; it only idles while asleep
    const bool slime = IsSlimeLike(m.type);
    uint8_t want = attacking ? ClipAttackM : (slime ? m.awake : speed2 > 0.04f) ? ClipWalkM : ClipIdleM;
    if (m.mClip == ClipAttackM && want != ClipAttackM && m.mClipT < kAttackClipLength)
        want = ClipAttackM;                     // let the strike finish
    bool restart = windUp && !m.mWind;          // a new wind-up: the attack from its start
    m.mWind = windUp;
    if (slime && m.mHop > 0.0f)
    {
        if (want == ClipWalkM)
        {
            restart = true;
            m.mRate = 1.0f / m.mHop;            // the walk clip is 1 s: one bounce in this hop's time
        }
        m.mHop = 0.0f;
    }
    if (want != m.mClip || restart)
    {
        m.mPrev = m.mClip;
        m.mPrevT = m.mClipT;
        m.mClip = want;
        // loops start at the monster's own offset (a slime's bounce from the jump)
        m.mClipT = want == ClipAttackM || (slime && want == ClipWalkM) ? 0.0f : m.phase;
        m.mBlend = 0.0f;
    }

    float rate = 1.0f;
    if (m.mClip == ClipAttackM && windUp)
        rate = kAttackClipContact / std::max(0.05f, windUpTime);
    else if (m.mClip == ClipWalkM)
        rate = slime ? m.mRate :
            std::max(0.6f, std::min(1.6f, sqrtf(speed2) / std::max(0.1f, kMonster[(int)m.type].speed)));
    m.mClipT += dt * rate;
    if (m.mClip == ClipAttackM && windUp)
        m.mClipT = std::min(m.mClipT, kAttackClipContact);  // a long wind-up holds the pose before the hit
    m.mPrevT += dt;
    m.mBlend = std::min(1.0f, m.mBlend + dt / kModelBlendTime);

    float target = m.yaw;
    if (brute && (m.state == BruteWindUp || m.state == BruteCharge))
        target = XM_PIDIV2 - m.chargeAngle;     // chargeAngle: (cos, sin) on x, z
    else if (!brute && attacking)
        target = XM_PIDIV2 - m.atkAngle;        // atkAngle: (cos, sin) on x, z
    else if (speed2 > 0.04f)
        target = atan2f(vx, vz);
    else if (m.awake)
        target = atan2f(px - m.x, pz - m.z);
    const float diff = fmodf(target - m.yaw + XM_PI * 3.0f, XM_2PI) - XM_PI;     // -pi .. pi
    m.yaw += diff * std::min(1.0f, dt * 10.0f);
    m.yaw = fmodf(m.yaw + XM_PI * 3.0f, XM_2PI) - XM_PI;                       // keep it in -pi .. pi
}

bool Monsters::UseModel(MonsterType type) const
{
    return m_Use3D && m_Model[(int)type];
}

// Feet height y (DrawY): the model's origin (midY) sits ModelLift above it. sx, sy: the hit and
// hop squash (sx also for depth); tilt: the hit lean, about the camera's view direction like the
// sprites'.
XMMATRIX Monsters::ModelWorld(MonsterType type, float x, float y, float z, float yaw, float sx, float sy,
                              float tilt, const XMMATRIX& invView) const
{
    const MonsterModelDef& def = kModelDef[(int)type];
    const float k = m_ModelSize[(int)type] / def.extent;
    XMMATRIX w = XMMatrixTranslation(0.0f, -def.midY, 0.0f) *
        XMMatrixScaling(k * sx, k * sy, k * sx) * XMMatrixRotationY(yaw);
    if (tilt != 0.0f)
        w *= XMMatrixRotationAxis(invView.r[2], tilt);
    return w * XMMatrixTranslation(x, y + m_ModelLift[(int)type], z);
}

// diffuse: the sprite's colour (fade, status tint) times the type's recolour
Monsters::ModelDraw Monsters::MakeModelDraw(MonsterType type, const XMMATRIX& world, const XMFLOAT4& diffuse,
                                            const XMFLOAT3& emission, uint8_t prev, float prevT, uint8_t clip,
                                            float clipT, float blend) const
{
    const XMFLOAT3& tint = kModelDef[(int)type].tint;
    ModelDraw d;
    d.model = m_Model[(int)type];
    XMStoreFloat4x4(&d.world, world);
    d.diffuse = XMFLOAT4(diffuse.x * tint.x, diffuse.y * tint.y, diffuse.z * tint.z, 1.0f);
    d.emission = emission;
    d.prev = prev; d.prevT = prevT;
    d.clip = clip; d.clipT = clipT;
    d.blend = blend * blend * (3.0f - 2.0f * blend);    // smoothstep: eases in and out
    return d;
}

// Pose and draw each collected model: its clip frame, colour and glow, matrix. The model sets its
// own skinning shader and layout (GPU path); the lit layout and shaders are set first for the CPU
// fallback. The caller puts its own state back afterwards.
void Monsters::DrawModels(bool shadow)
{
    if (m_ModelDraws.empty())
        return;
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    const bool toon = !shadow && m_ModelToon && m_ToonPS && m_CharBuffer;
    const bool outline = !shadow && m_ModelOutline && m_OutlineVS && m_FlatPS && m_CullFront && m_CharBuffer;
    if (toon || outline)
        UploadToonBuffer();
    ID3D11PixelShader* ps = shadow ? nullptr : (toon ? m_ToonPS : m_LitPS);
    ctx->IASetInputLayout(m_LitLayout);
    ctx->VSSetShader(m_LitVS, NULL, 0);
    ctx->PSSetShader(ps, NULL, 0);
    for (const ModelDraw& d : m_ModelDraws)
    {
        d.model->SetUntextured(shadow);     // depth only: one draw call, no textures
        d.model->SetTint(d.diffuse.x, d.diffuse.y, d.diffuse.z);
        d.model->SetEmission(d.emission.x, d.emission.y, d.emission.z);
        // AnimationModel counts time in 1/60 s frames
        d.model->Update(kModelClipName[d.prev], d.prevT * 60.0f, kModelClipName[d.clip], d.clipT * 60.0f, d.blend);
        Renderer::SetWorldMatrix(XMLoadFloat4x4(&d.world));
        d.model->Draw();
        if (outline && d.model->UsesGpu())
        {
            // the outline: the model again, pushed out along its normals, front faces culled, flat dark
            ID3D11RasterizerState* saved = nullptr;
            ctx->RSGetState(&saved);
            ctx->RSSetState(Renderer::Raster(m_CullFront));
            ctx->PSSetShader(m_FlatPS, NULL, 0);
            d.model->SetSkinShaderOverride(m_OutlineVS);
            d.model->SetUntextured(true);   // flat colour: the whole model in one draw call
            d.model->Draw();
            d.model->SetUntextured(false);
            d.model->SetSkinShaderOverride(nullptr);
            ctx->RSSetState(saved);
            if (saved)
                saved->Release();
            ctx->PSSetShader(ps, NULL, 0);
        }
    }
    for (AnimationModel* model : m_ModelOwned)
    {
        model->SetUntextured(false);
        model->SetTint(1.0f, 1.0f, 1.0f);
        model->SetEmission(0.0f, 0.0f, 0.0f);
    }
    m_ModelDraws.clear();
}

// b9 for characterPS / skinnedOutlineVS / flatColorPS, as Player::UploadCharacterBuffer: no rim,
// a low minimum light (the monsters stay in the dark, only visible), the player's toon bands, a
// dark outline.
void Monsters::UploadToonBuffer()
{
    const CharacterSettings& cs = GetCharacterSettings();
    const float minLight = 0.06f;
    const float data[20] =
    {
        0.0f, 0.0f, 0.0f, 3.0f,                                 // RimColor: none
        minLight, minLight, minLight * 1.05f, 0.0f,             // CharLight
        0.05f, 0.035f, 0.04f, 1.0f,                             // FlatColor: the outline, as the player's
        m_OutlineWidth, 0.0f, 0.0f, 0.0f,                       // OutlineParams
        cs.toonBands, cs.toonSoftness, m_ModelToon ? 1.0f : 0.0f, 0.0f,     // ToonParams
    };
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ctx->UpdateSubresource(m_CharBuffer, 0, nullptr, data, 0, 0);
    ctx->PSSetConstantBuffers(9, 1, &m_CharBuffer);
    ctx->VSSetConstantBuffers(9, 1, &m_CharBuffer);
}

void Monsters::Init()
{
    m_Layer = 1;
    m_Rng.seed(std::random_device{}());
    m_List.reserve(64);
    m_Flow.reserve(TileMap::W * TileMap::H);

    Renderer::CreateVertexShader(&m_VertexShader, &m_VertexLayout, "shader\\unlitTextureVS.cso");
    Renderer::CreatePixelShader(&m_PixelShader, "shader\\unlitTexturePS.cso");     // HP bars
    Renderer::CreateVertexShader(&m_LitVS, &m_LitLayout, "shader\\pointLitVS.cso");  // sprites (M7)
    Renderer::CreatePixelShader(&m_LitPS, "shader\\pointLitPS.cso");
    Renderer::CreatePixelShader(&m_ShadowPS, "shader\\shadowAlphaPS.cso");          // shadow pass (M8)
    Renderer::CreatePixelShader(&m_DissolvePS, "shader\\monsterDissolvePS.cso");    // death dissolve (P5b)
    {
        // the models' toon look (each part skipped if its file is missing)
        ID3D11Device* device = Renderer::GetDevice();
        auto readShader = [](const char* path, std::vector<char>& code)
        {
            std::ifstream f(path, std::ios::binary);
            if (!f)
                return false;
            code.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
            return !code.empty();
        };
        std::vector<char> code;
        if (readShader("shader\\characterPS.cso", code))
            device->CreatePixelShader(code.data(), code.size(), nullptr, &m_ToonPS);
        if (readShader("shader\\flatColorPS.cso", code))
            device->CreatePixelShader(code.data(), code.size(), nullptr, &m_FlatPS);
        if (readShader("shader\\skinnedOutlineVS.cso", code))
            device->CreateVertexShader(code.data(), code.size(), nullptr, &m_OutlineVS);
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = sizeof(float) * 20;     // CharacterBuffer: 5 float4
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        device->CreateBuffer(&bd, nullptr, &m_CharBuffer);
        D3D11_RASTERIZER_DESC rs{};
        rs.FillMode = D3D11_FILL_SOLID;
        rs.CullMode = D3D11_CULL_FRONT;
        rs.DepthClipEnable = TRUE;
        device->CreateRasterizerState(&rs, &m_CullFront);
    }

    // The 3D models: each once, the mesh from its idle file, the three clips from their files;
    // a type with any file missing stays a sprite
    for (int t = 0; t < kMonsterTypeCount; t++)
    {
        m_ModelSize[t] = kModelDef[t].size;
        m_ModelLift[t] = kModelDef[t].lift;
        const char* name = kModelDef[t].name;
        for (int u = 0; u < t && name; u++)
            if (kModelDef[u].name == name && m_Model[u])
                m_Model[t] = m_Model[u];            // the same model: share it
        if (!name || m_Model[t])
            continue;
        bool found = true;
        for (int c = 0; c < ModelClipCount; c++)
            found = found && std::ifstream(ModelClipPath(t, c)).good();
        if (!found)
            continue;
        AnimationModel* model = new AnimationModel(this);  // not a component: Draw poses and draws it
        model->Init();
        model->Load(ModelClipPath(t, ClipIdleM).c_str());
        for (int c = 0; c < ModelClipCount; c++)
            model->LoadAnimation(ModelClipPath(t, c).c_str(), kModelClipName[c]);
        model->SetLoop(kModelClipName[ClipAttackM], false);     // plays once and holds its end pose
        m_Model[t] = model;
        m_ModelOwned.push_back(model);
    }

    // Monster art: load the sheets, then build an atlas with one row per monster type (8 frames
    // across), copied from its sheet row and recoloured where needed. The Chomp Bomb's row holds
    // its front (0-3) and side (4-7) frames; two extra rows hold its back frames (8-11), its
    // fuse-face front (12-15) and its fuse-face side (16-19).
    const int cell = kArtCell, atlasW = cell * kArtFrames, atlasH = cell * (kMonsterTypeCount + 2);
    const int chompBackRow = kMonsterTypeCount;
    std::vector<uint32_t> pixels(atlasW * atlasH, 0);
    {
        static const wchar_t* kSheetPath[2] =
            { L"asset\\Monster\\Lantern Depths\\dungeon-atlas.png", L"asset\\Monster\\chomp_idle.png" };
        static const int kSheetW[2] = { 8, 4 }, kSheetH[2] = { kArtSheetRows, 3 };    // in cells
        ScratchImage loaded[2], converted[2];
        const Image* sheet[2];
        for (int i = 0; i < 2; i++)
        {
            sheet[i] = LoadRgba(kSheetPath[i], loaded[i], converted[i]);
            if (sheet[i] && (sheet[i]->width < (size_t)(cell * kSheetW[i]) || sheet[i]->height < (size_t)(cell * kSheetH[i])))
                sheet[i] = nullptr;
            if (!sheet[i])
                DebugUI::Log("[monsters] could not load the monster sheet %s",
                    i == 0 ? "Lantern Depths\\dungeon-atlas.png" : "chomp_idle.png");
        }
        // one cell: sheet cell (sx, sy) to atlas cell (ax, ay); squint: the Chomp Bomb's fuse face
        auto copyCell = [&](const MonsterArt& art, int sx, int sy, int ax, int ay, bool squint = false)
        {
            const Image* img = sheet[art.sheet];
            if (!img)
                return;
            uint32_t c[kArtCell * kArtCell];
            for (int y = 0; y < cell; y++)
            {
                const uint32_t* src = (const uint32_t*)(img->pixels + (size_t)(sy * cell + y) * img->rowPitch) + sx * cell;
                for (int x = 0; x < cell; x++)
                {
                    const uint32_t px = src[x];
                    c[y * cell + x] = (art.sheet == 1 && (px >> 24) < 255) ? 0 : px;   // Chom Bombs: drop the baked-in shadow
                }
            }
            if (squint)
                Squint(c);
            for (int y = 0; y < cell; y++)
            {
                uint32_t* dst = &pixels[(size_t)(ay * cell + y) * atlasW + ax * cell];
                for (int x = 0; x < cell; x++)
                    dst[x] = Recolour(c[y * cell + x], art.recolour, 2);
            }
        };
        for (int k = 0; k < kMonsterTypeCount; k++)
        {
            const MonsterArt& art = kMonsterArt[k];
            if (art.sheet == 0)
                for (int f = 0; f < kArtFrames; f++)
                    copyCell(art, f, art.srcRow, f, k);
            else if (art.sheet == 1)
                for (int f = 0; f < 4; f++)
                {
                    copyCell(art, f, 0, f, k);              // front
                    copyCell(art, f, 1, f + 4, k);          // side
                    copyCell(art, f, 2, f, chompBackRow);   // back
                    copyCell(art, f, 0, f + 4, chompBackRow, true);     // fuse face, front
                    copyCell(art, f, 1, f, chompBackRow + 1, true);     // fuse face, side
                }
        }
    }

    D3D11_TEXTURE2D_DESC td{};
    td.Width = atlasW;
    td.Height = atlasH;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = pixels.data();
    init.SysMemPitch = atlasW * 4;

    ID3D11Texture2D* texture = nullptr;
    Renderer::GetDevice()->CreateTexture2D(&td, &init, &texture);
    assert(texture);
    Renderer::GetDevice()->CreateShaderResourceView(texture, nullptr, &m_Atlas);
    texture->Release();
    assert(m_Atlas);

    // Point sampling keeps the pixel art sharp.
    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    Renderer::GetDevice()->CreateSamplerState(&sd, &m_PointSampler);

    // One quad per type, frame and mirroring, facing -Z. The feet line of the cell (y = originY
    // of 32) sits at y = 0, so the quad runs from (originY - 32)/32 to originY/32 and is scaled
    // by the art's cell size.
    const XMFLOAT3 n(0, 0, -1);
    const XMFLOAT4 white(1, 1, 1, 1);
    auto makeQuad = [&](float x0, float x1, float y0, float y1, float u0, float u1, float v0, float v1,
                        ID3D11Buffer** vb)
    {
        VERTEX_3D v[4];
        v[0] = { XMFLOAT3(x0, y1, 0), n, white, XMFLOAT2(u0, v0) };
        v[1] = { XMFLOAT3(x1, y1, 0), n, white, XMFLOAT2(u1, v0) };
        v[2] = { XMFLOAT3(x0, y0, 0), n, white, XMFLOAT2(u0, v1) };
        v[3] = { XMFLOAT3(x1, y0, 0), n, white, XMFLOAT2(u1, v1) };
        D3D11_BUFFER_DESC bd{};
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.ByteWidth = sizeof(v);
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA vd{};
        vd.pSysMem = v;
        Renderer::GetDevice()->CreateBuffer(&bd, &vd, vb);
    };
    for (int k = 0; k < kMonsterTypeCount; k++)
    {
        const float top = (float)kMonsterArt[k].originY / cell, bottom = top - 1.0f;
        const int frames = kMonsterArt[k].sheet == 0 ? kArtFrames : kMonsterArt[k].sheet == 1 ? kMaxFrames : 0;
        for (int f = 0; f < frames; f++)
        {
            const int col = f % kArtFrames, row = f < 8 ? k : f < 16 ? chompBackRow : chompBackRow + 1;
            const float u0 = (col * cell + 0.01f) / atlasW, u1 = ((col + 1) * cell - 0.01f) / atlasW;
            const float v0 = (row * cell + 0.01f) / atlasH, v1 = ((row + 1) * cell - 0.01f) / atlasH;
            makeQuad(-0.5f, 0.5f, bottom, top, u0, u1, v0, v1, &m_FrameVB[k][f][0]);
            makeQuad(-0.5f, 0.5f, bottom, top, u1, u0, v0, v1, &m_FrameVB[k][f][1]);   // mirrored
        }
    }
    makeQuad(-0.5f, 0.5f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 1.0f, &m_BarVB);
    {
        // the attack warnings on the floor: rewritten every frame (BuildAttackWarnings)
        D3D11_BUFFER_DESC bd{};
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.ByteWidth = sizeof(VERTEX_3D) * kWarnMaxVerts;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        Renderer::GetDevice()->CreateBuffer(&bd, nullptr, &m_WarnVB);
        m_WarnVerts.reserve(kWarnMaxVerts);
    }

    // The Gloamleaf Witch: her clips stacked into one texture, 10 frames across, one row per
    // clip and facing (clip * 8 + facing)
    {
        const int ww = cell * kWitchCols, wh = cell * WClipCount * 8;
        std::vector<uint32_t> wp((size_t)ww * wh, 0);
        for (int c = 0; c < WClipCount; c++)
        {
            wchar_t path[160];
            swprintf(path, 160, L"asset\\Monster\\gloamleaf-witch-32x32\\sheets\\%ls", kWitchClip[c].sheet);
            ScratchImage loaded, converted;
            const Image* img = LoadRgba(path, loaded, converted);
            if (!img || img->width < (size_t)(cell * kWitchClip[c].frames) || img->height < (size_t)(cell * 8))
            {
                DebugUI::Log("[monsters] could not load a Gloamleaf Witch sheet (clip %d)", c);
                continue;
            }
            for (int y = 0; y < cell * 8; y++)
            {
                const uint32_t* src = (const uint32_t*)(img->pixels + (size_t)y * img->rowPitch);
                uint32_t* dst = &wp[(size_t)(c * cell * 8 + y) * ww];
                for (int x = 0; x < cell * kWitchClip[c].frames; x++)
                    dst[x] = src[x];
            }
        }
        D3D11_TEXTURE2D_DESC wd = td;
        wd.Width = ww;
        wd.Height = wh;
        D3D11_SUBRESOURCE_DATA wi{};
        wi.pSysMem = wp.data();
        wi.SysMemPitch = ww * 4;
        ID3D11Texture2D* wt = nullptr;
        Renderer::GetDevice()->CreateTexture2D(&wd, &wi, &wt);
        if (wt)
        {
            Renderer::GetDevice()->CreateShaderResourceView(wt, nullptr, &m_WitchTex);
            wt->Release();
        }
        D3D11_BUFFER_DESC bd{};
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.ByteWidth = sizeof(VERTEX_3D) * 4;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        Renderer::GetDevice()->CreateBuffer(&bd, nullptr, &m_WitchVB);
    }
}

// Bind the texture and quad for one sprite frame. Most monsters: the shared atlas and a fixed
// quad per frame. The witch: her own texture, and her dynamic quad rewritten with the UVs of
// her clip, facing and frame.
void Monsters::BindSprite(MonsterType type, int frame, bool mirror, uint8_t witchClip, uint8_t witchDir)
{
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    UINT stride = sizeof(VERTEX_3D), offset = 0;
    if (kMonsterArt[(int)type].sheet != 2)
    {
        ctx->PSSetShaderResources(0, 1, &m_Atlas);
        ctx->IASetVertexBuffers(0, 1, &m_FrameVB[(int)type][frame][mirror ? 1 : 0], &stride, &offset);
        return;
    }
    if (!m_WitchVB || !m_WitchTex)
        return;
    const float ww = (float)(kArtCell * kWitchCols), wh = (float)(kArtCell * WClipCount * 8);
    const int row = witchClip * 8 + witchDir;
    const float u0 = (frame * kArtCell + 0.01f) / ww, u1 = ((frame + 1) * kArtCell - 0.01f) / ww;
    const float v0 = (row * kArtCell + 0.01f) / wh, v1 = ((row + 1) * kArtCell - 0.01f) / wh;
    const float top = (float)kMonsterArt[(int)type].originY / kArtCell, bottom = top - 1.0f;
    const XMFLOAT3 n(0, 0, -1);
    const XMFLOAT4 white(1, 1, 1, 1);
    D3D11_MAPPED_SUBRESOURCE ms;
    if (FAILED(ctx->Map(m_WitchVB, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms)))
        return;
    VERTEX_3D* v = (VERTEX_3D*)ms.pData;
    v[0] = { XMFLOAT3(-0.5f, top, 0), n, white, XMFLOAT2(u0, v0) };
    v[1] = { XMFLOAT3(0.5f, top, 0), n, white, XMFLOAT2(u1, v0) };
    v[2] = { XMFLOAT3(-0.5f, bottom, 0), n, white, XMFLOAT2(u0, v1) };
    v[3] = { XMFLOAT3(0.5f, bottom, 0), n, white, XMFLOAT2(u1, v1) };
    ctx->Unmap(m_WitchVB, 0);
    ctx->PSSetShaderResources(0, 1, &m_WitchTex);
    ctx->IASetVertexBuffers(0, 1, &m_WitchVB, &stride, &offset);
}

void Monsters::Uninit()
{
    for (auto& type : m_FrameVB)
        for (auto& frame : type)
            for (ID3D11Buffer*& vb : frame)
                SafeRelease(vb);
    SafeRelease(m_BarVB);
    SafeRelease(m_WarnVB);
    for (AnimationModel* model : m_ModelOwned)
    {
        model->Uninit();
        delete model;
    }
    m_ModelOwned.clear();
    for (AnimationModel*& model : m_Model)
        model = nullptr;
    SafeRelease(m_WitchVB);
    SafeRelease(m_WitchTex);
    SafeRelease(m_VertexLayout);
    SafeRelease(m_VertexShader);
    SafeRelease(m_PixelShader);
    SafeRelease(m_LitLayout);
    SafeRelease(m_LitVS);
    SafeRelease(m_LitPS);
    SafeRelease(m_DissolvePS);
    SafeRelease(m_ToonPS);
    SafeRelease(m_FlatPS);
    SafeRelease(m_OutlineVS);
    SafeRelease(m_CharBuffer);
    SafeRelease(m_CullFront);
    SafeRelease(m_ShadowPS);
    SafeRelease(m_Atlas);
    SafeRelease(m_PointSampler);

    GameObject::Uninit();
}

// ---------------------------------------------------------------- spawning

MonsterType Monsters::RandomType()
{
    // Floor pool: slimes and bats; goblins, Ember Slimes and Frost Bats from floor 2 (C6),
    // brutes from floor 3, more goblins and brutes from 5; Chomp Bombs on forest floors 3 and 4.
    // Rust Beetles and Lockjaws from floor 2, Wick Wisps from 3, Ragbounds from 4, Sporecaps and
    // Tangle Spiders on forest floors 3 and 4.
    // The witch is never random: PopulateFloor puts her in the floor 5 arena.
    MonsterType pool[32];
    int n = 0;
    pool[n++] = MonsterType::Slime;
    pool[n++] = MonsterType::Bat;
    pool[n++] = MonsterType::Slime;
    pool[n++] = MonsterType::Bat;
    if (m_FloorNo >= 2) { pool[n++] = MonsterType::Goblin; pool[n++] = MonsterType::Goblin; }
    if (m_FloorNo >= 2) { pool[n++] = MonsterType::EmberSlime; pool[n++] = MonsterType::FrostBat; }
    if (m_FloorNo >= 3) { pool[n++] = MonsterType::Brute; }
    if (m_FloorNo >= 5) { pool[n++] = MonsterType::Goblin; pool[n++] = MonsterType::Brute; }
    if (m_FloorNo >= 2) { pool[n++] = MonsterType::RustBeetle; pool[n++] = MonsterType::Lockjaw; }
    if (m_FloorNo >= 3) { pool[n++] = MonsterType::WickWisp; }
    if (m_FloorNo >= 4) { pool[n++] = MonsterType::Ragbound; }
    if (TileMap::IsForestFloor(m_FloorNo) && !TileMap::IsBossFloor(m_FloorNo))
    {
        pool[n++] = MonsterType::ChompBomb;
        pool[n++] = MonsterType::ChompBomb;
        pool[n++] = MonsterType::Sporecap;
        pool[n++] = MonsterType::TangleSpider;
    }
    return pool[std::uniform_int_distribution<int>(0, n - 1)(m_Rng)];
}

void Monsters::Spawn(MonsterType type, float x, float z)
{
    const MonsterDef& def = kMonster[(int)type];
    const int f = std::max(1, m_FloorNo);

    Monster m;
    m.type = type;
    m.uid = m_NextUid++;
    m.x = x;
    m.z = z;
    m.maxHp = m.hp = roundf(def.hp * (1.0f + 0.22f * (f - 1)));
    m.attack = def.attack + (f - 1) / 2;
    m.timer = std::uniform_real_distribution<float>(0.0f, 1.0f)(m_Rng);
    m.phase = std::uniform_real_distribution<float>(0.0f, 9.0f)(m_Rng);
    m.mClipT = m.phase;                 // 3D model: its idle starts at its own offset
    m_List.push_back(m);
}

void Monsters::PopulateFloor(const TileMap& map)
{
    m_Seed = map.GetSeed();
    m_FloorNo = map.GetFloor();
    m_List.clear();
    m_Corpses.clear();
    m_FlowTile = -1;
    Pickups* pickups = Manager::GetGameObj<Pickups>();
    if (pickups)
        pickups->Clear();           // last floor's loot stays behind (C1)
    m_SpawnTimer = (float)std::max(7, 17 - m_FloorNo);

    m_Stars.clear();
    m_BossMet = false;
    if (map.IsTown())
        return;                     // floor 0 is safe: no monsters, no potions (C8); the tutorial adds its slimes

    if (map.IsBossArena())
    {
        // Floor 5: only the Gloamleaf Witch, and two potions near the start
        const Vector3 b = map.GetBossPosition();
        Spawn(MonsterType::Witch, b.x, b.z);
        const Vector3 st = map.GetStartPosition();
        if (pickups)
        {
            pickups->Place(MatId::Potion, 1, st.x - 3.0f, st.z + 1.0f);
            pickups->Place(MatId::Potion, 1, st.x + 3.0f, st.z + 1.0f);
        }
        return;
    }

    // Free floor tiles more than 9 steps from the start
    std::vector<int> spots;
    spots.reserve(TileMap::W * TileMap::H);
    for (int z = 0; z < TileMap::H; z++)
        for (int x = 0; x < TileMap::W; x++)
            if (map.Get(x, z) == Tile::Floor && map.GetStartDistance(x, z) > 9)
                spots.push_back(z * TileMap::W + x);

    const int count = 6 + 2 * m_FloorNo;
    for (int k = 0; k < count && !spots.empty(); k++)
    {
        const int pick = std::uniform_int_distribution<int>(0, (int)spots.size() - 1)(m_Rng);
        const int i = spots[pick];
        spots[pick] = spots.back();
        spots.pop_back();
        Spawn(RandomType(), i % TileMap::W + 0.5f, i / TileMap::W + 0.5f);
    }

    // 1-2 potions lying around, also far from the start
    const int potions = 1 + std::uniform_int_distribution<int>(0, 1)(m_Rng);
    for (int k = 0; k < potions && !spots.empty(); k++)
    {
        const int pick = std::uniform_int_distribution<int>(0, (int)spots.size() - 1)(m_Rng);
        const int i = spots[pick];
        spots[pick] = spots.back();
        spots.pop_back();
        if (pickups)
            pickups->Place(MatId::Potion, 1, i % TileMap::W + 0.5f, i / TileMap::W + 0.5f);
    }
}

// The tutorial's slimes: east of the path, a few steps from the start. Spot k picks one of a
// handful of places; a blocked one moves to the next free tile.
void Monsters::SpawnTutorialSlime(const TileMap& map, int k)
{
    static const int kSpots[][2] = { { 23, 13 }, { 25, 15 }, { 22, 16 }, { 26, 12 }, { 24, 17 } };
    const int count = (int)(sizeof(kSpots) / sizeof(kSpots[0]));
    // Never right beside the player: spots within 4 tiles are skipped (if every free spot is that
    // close, the farthest free one is used)
    const Player* player = Manager::GetGameObj<Player>();
    const Vector3 p = player ? player->GetPosition() : Vector3(-100.0f, 0.0f, -100.0f);
    int fallback = -1;
    float fallbackD = -1.0f;
    for (int n = 0; n < count; n++)
    {
        const int j = (k + n) % count;
        const int* s = kSpots[j];
        if (map.Blocks(s[0], s[1]))
            continue;
        const float dx = s[0] + 0.5f - p.x, dz = s[1] + 0.5f - p.z;
        const float d = dx * dx + dz * dz;
        if (d >= 4.0f * 4.0f)
        {
            Spawn(MonsterType::Slime, s[0] + 0.5f, s[1] + 0.5f);
            return;
        }
        if (d > fallbackD)
        {
            fallbackD = d;
            fallback = j;
        }
    }
    if (fallback >= 0)
        Spawn(MonsterType::Slime, kSpots[fallback][0] + 0.5f, kSpots[fallback][1] + 0.5f);
}

void Monsters::SpawnTutorialSlimes(const TileMap& map)
{
    // The town must be set up first: populating it later (its first unpaused update) would
    // clear these slimes again
    if (map.GetSeed() != m_Seed || map.GetFloor() != m_FloorNo)
        PopulateFloor(map);
    for (int k = 0; k < 3; k++)
        SpawnTutorialSlime(map, k);
    m_TutorialRespawn = 3.0f;
}

bool Monsters::DrawPos(uint32_t uid, float& x, float& z) const
{
    if (uid == 0)
        return false;
    for (const Monster& m : m_List)
        if (m.uid == uid)
        {
            // ImGui drawing is built once per update and shown until the next, while the
            // monster is drawn moving from its last spot to this one: the middle of that step
            // is never more than half a step off (the last frame's alpha would make it wobble)
            float bx, by, bz;
            m.blend.At(m.x, 0.0f, m.z, 0.5f, bx, by, bz);
            x = bx;
            z = bz;
            return true;
        }
    return false;
}

// ---------------------------------------------------------------- distance map

int Monsters::Flow(int x, int z) const
{
    if (x < 0 || z < 0 || x >= TileMap::W || z >= TileMap::H || m_Flow.empty())
        return -1;
    return m_Flow[z * TileMap::W + x];
}

void Monsters::BuildFlow(const TileMap& map, int playerTile)
{
    static std::vector<int> queue;      // reused every rebuild: no allocation after the first
    queue.clear();
    queue.reserve(TileMap::W * TileMap::H);

    m_Flow.assign(TileMap::W * TileMap::H, -1);
    m_Flow[playerTile] = 0;
    queue.push_back(playerTile);
    for (size_t head = 0; head < queue.size(); head++)
    {
        const int c = queue[head];
        const int cx = c % TileMap::W, cz = c / TileMap::W;
        for (int d = 0; d < 4; d++)
        {
            const int nx = cx + kDX[d], nz = cz + kDZ[d];
            if (map.Blocks(nx, nz))
                continue;
            const int j = nz * TileMap::W + nx;
            if (m_Flow[j] < 0)
            {
                m_Flow[j] = m_Flow[c] + 1;
                queue.push_back(j);
            }
        }
    }
}

// Head straight at a close or visible player; otherwise follow the distance map downhill.
void Monsters::Steer(const Monster& m, const TileMap& map, float px, float pz, float& sx, float& sz) const
{
    const float dx = px - m.x, dz = pz - m.z;
    const float d = std::max(1e-6f, sqrtf(dx * dx + dz * dz));
    sx = dx / d;
    sz = dz / d;
    if (d < 1.6f || (d < 5.0f && ClearLine(map, m.x, m.z, px, pz)))
        return;

    const int tx = (int)floorf(m.x), tz = (int)floorf(m.z);
    const int cur = Flow(tx, tz);
    int best = cur < 0 ? INT_MAX : cur;
    float bx = 0.0f, bz = 0.0f;
    bool found = false;
    for (int k = 0; k < 4; k++)
    {
        const int v = Flow(tx + kDX[k], tz + kDZ[k]);
        if (v >= 0 && v < best)
        {
            best = v;
            bx = tx + kDX[k] + 0.5f;
            bz = tz + kDZ[k] + 0.5f;
            found = true;
        }
    }
    if (!found)
        return;     // unreachable tile: keep heading straight at the player

    const float ex = bx - m.x, ez = bz - m.z;
    const float el = std::max(1e-6f, sqrtf(ex * ex + ez * ez));
    sx = ex / el;
    sz = ez / el;
}

// ---------------------------------------------------------------- update

void Monsters::Update()
{
    // Where everything was before this update, for smooth drawing (Blend.h). First, every update.
    for (Monster& m : m_List)
        m.blend.Save(m.x, 0.0f, m.z);

    TileMap* map = Manager::GetGameObj<TileMap>();
    Player* player = Manager::GetGameObj<Player>();
    if (!map || !player)
        return;

    const float dt = 1.0f / 60.0f;

    // Fog-of-war polish: fade in when the tile comes into sight, out when it leaves (also while paused)
    const float fadeSpeed = Lighting::GetSettings().objectFadeSpeed;
    const float fadeStep = fadeSpeed > 0.0f ? fadeSpeed * dt : 1.0f;
    for (Monster& m : m_List)
    {
        // (the boss is always shown while the intro looks at her, even out in the dark)
        const float target = map->IsVisible((int)floorf(m.x), (int)floorf(m.z)) ||
            (m.type == MonsterType::Witch && BossIntroTimer() > 0.0f) ? 1.0f : 0.0f;
        m.fade = m.fade < target ? std::min(m.fade + fadeStep, target) : std::max(m.fade - fadeStep, target);
    }
    BuildAttackWarnings(*map);      // (also while paused, so the outlines do not blink out)
    if (GamePaused())
        return;                     // card pick open
    // Boss intro: the first time the witch wakes on this floor, the camera goes to her and the
    // WARNING banner shows (Camera::FocusBoss, Hud); Player moves the lamp over to light her
    if (!m_BossMet)
        if (const Monster* boss = GetBoss())
        {
            m_BossMet = true;
            if (Camera* camera = Manager::GetGameObj<Camera>())
                camera->FocusBoss(boss->x, boss->z);
            Sfx::Play(SfxId::Cast, 0.9f, 0.0f, 0.55f);
        }
    m_Time += dt;
    UpdateStars(dt);                // the witch's Starfall: stars landing on their marks

    // P5b death dissolve: corpses burn away, shedding a few embers in their goo colour
    {
        const float step = dt / std::max(0.05f, Juice::GetSettings().dissolveTime);
        for (size_t i = 0; i < m_Corpses.size();)
        {
            MonsterCorpse& c = m_Corpses[i];
            if (c.hold > 0.0f)
            {
                c.hold -= dt;           // the witch falls (her death clip) before she burns away
                c.holdT += dt;
                i++;
                continue;
            }
            c.t += step;
            if (c.t >= 1.0f)
            {
                m_Corpses[i] = m_Corpses.back();
                m_Corpses.pop_back();
                continue;
            }
            if (std::uniform_real_distribution<float>(0.0f, 1.0f)(m_Rng) < 0.35f)
                Juice::Embers(c.x, c.y + kMonster[(int)c.type].height * (0.2f + 0.6f * c.t), c.z,
                    Lighten(GooColor(c.type)), 1, 0.4f);
            i++;
        }
    }

    // A new floor was generated (stairs, G key or debug panel): repopulate it.
    if (map->GetSeed() != m_Seed || map->GetFloor() != m_FloorNo)
        PopulateFloor(*map);

    const Vector3 p = player->GetPosition();
    const int ptx = std::min(std::max((int)floorf(p.x), 0), TileMap::W - 1);
    const int ptz = std::min(std::max((int)floorf(p.z), 0), TileMap::H - 1);
    const int playerTile = ptz * TileMap::W + ptx;

    // Rebuild the distance map only when the player changes tile or a block breaks.
    if (playerTile != m_FlowTile || map->GetBlocksLeft() != m_FlowBlocks)
    {
        BuildFlow(*map, playerTile);
        m_FlowTile = playerTile;
        m_FlowBlocks = map->GetBlocksLeft();
    }

    if (m_Frozen)
        return;

    for (Monster& m : m_List)
    {
        const float oldX = m.x, oldZ = m.z;
        UpdateOne(m, *map, p.x, p.z, dt);
        if (m_Model[(int)m.type] && m.frozen <= 0.0f && dt > 0.0f)
            UpdateModelAnim(m, (m.x - oldX) / dt, (m.z - oldZ) / dt, p.x, p.z, dt);
        // P5b: burning monsters shed embers
        if (m.burn > 0.0f && m.fade > 0.3f && std::uniform_real_distribution<float>(0.0f, 1.0f)(m_Rng) < 0.15f)
            Juice::Embers(m.x, kMonster[(int)m.type].height * 0.5f, m.z, 0xff7a2a, 1, 0.5f);
        if (m.burn > 0.0f && m.fade > 0.3f)
            VFX::BurnFlames(m.x, m.z, kMonster[(int)m.type].height);     // flames licking up its body
        if (m.poison > 0.0f && m.fade > 0.3f)
            VFX::PoisonBubbles(m.x, m.z, kMonster[(int)m.type].height);  // green bubbles rising off it
        if ((m.chill > 0 || m.slow > 0.0f) && m.frozen <= 0.0f && m.fade > 0.3f)
            VFX::ChillFrost(m.x, m.z, kMonster[(int)m.type].height);     // cold mist curling off it
        if (m.shocked > 0.0f && m.fade > 0.3f)
            VFX::ShockStatic(m.x, m.z, kMonster[(int)m.type].height);    // arcs crawling over it
    }
    RemoveDead();                   // poison can kill

    // Push overlapping monsters apart, half the overlap each (through MoveAndSlide, never into walls).
    for (size_t a = 0; a < m_List.size(); a++)
        for (size_t b = a + 1; b < m_List.size(); b++)
        {
            Monster& ma = m_List[a];
            Monster& mb = m_List[b];
            const float dx = ma.x - mb.x, dz = ma.z - mb.z;
            const float d = sqrtf(dx * dx + dz * dz);
            const float minD = kMonster[(int)ma.type].radius + kMonster[(int)mb.type].radius;
            if (d >= minD)
                continue;
            // on the very same spot (a spawn on top of another): apart in a random direction
            float nx = 0.0f, nz = 0.0f;
            if (d < 1e-4f)
            {
                const float ang = std::uniform_real_distribution<float>(0.0f, XM_2PI)(m_Rng);
                nx = cosf(ang);
                nz = sinf(ang);
            }
            else
            {
                nx = dx / d;
                nz = dz / d;
            }
            const float push = (minD - d) * 0.5f;
            Vector3 pa(ma.x, 0.0f, ma.z), va(nx * push, 0.0f, nz * push);
            Vector3 pb(mb.x, 0.0f, mb.z), vb(-nx * push, 0.0f, -nz * push);
            map->MoveAndSlide(pa, va, 1.0f, kMonster[(int)ma.type].radius);
            map->MoveAndSlide(pb, vb, 1.0f, kMonster[(int)mb.type].radius);
            ma.x = pa.x; ma.z = pa.z;
            mb.x = pb.x; mb.z = pb.z;
        }

    // Monsters stop at the player's body instead of walking into it. Only the monster moves (the
    // player is never shoved), through MoveAndSlide so never into a wall.
    for (Monster& m : m_List)
    {
        if (m.hp <= 0.0f)
            continue;
        const float r = kMonster[(int)m.type].radius;
        const float minD = r + kPlayerBody;
        const float dx = m.x - p.x, dz = m.z - p.z;
        const float d = sqrtf(dx * dx + dz * dz);
        if (d >= minD)
            continue;
        float nx = 0.0f, nz = 0.0f;
        if (d < 1e-4f)
        {
            const float ang = std::uniform_real_distribution<float>(0.0f, XM_2PI)(m_Rng);
            nx = cosf(ang);
            nz = sinf(ang);
        }
        else
        {
            nx = dx / d;
            nz = dz / d;
        }
        const float push = minD - d;
        Vector3 pos(m.x, 0.0f, m.z), vel(nx * push, 0.0f, nz * push);
        map->MoveAndSlide(pos, vel, 1.0f, r);
        m.x = pos.x;
        m.z = pos.z;
    }

    // Attack damage (the player handles armor, invincibility and knockback); Thorns hits back.
    // P3: only a lunge (after its wind-up) or a brute's charge hurts: touching is harmless,
    // so every hit the player takes was telegraphed.
    for (Monster& m : m_List)
    {
        if (m.frozen > 0.0f || m.hp <= 0.0f)
            continue;                   // C6: frozen monsters deal no damage
        const bool striking = m.type == MonsterType::Brute ? m.state == BruteCharge : m.atk == AtkLunge;
        if (!striking)
            continue;
        const float dx = p.x - m.x, dz = p.z - m.z;
        const float r = kPlayerHurtRadius + kMonster[(int)m.type].radius + (m.type == MonsterType::Brute ? 0.0f : kLungeReach);
        if (dx * dx + dz * dz >= r * r)
            continue;
        const bool hurt = player->TakeDamage(m.attack, m.x, m.z, kMonster[(int)m.type].name);
        if (m.type != MonsterType::Brute && kAttack[(int)m.type].again > 0.0f)
            m.atkTimer = 0.0f;          // one hit per lunge: it ends now (and may lunge again)
        else if (m.type != MonsterType::Brute)
        {
            m.atk = AtkRecover;         // one hit per lunge
            m.atkTimer = kAttack[(int)m.type].recover;
        }
        if (hurt && player->GetThorns() > 0)
            Damage(m, (float)player->GetThorns(), p.x, p.z, 3.0f, false);
    }
    RemoveDead();

    // The tutorial: no slimes left but the lantern still needs gel: another one hops in
    if (TutorialRun() && map->IsTown())
    {
        const bool needGel = !player->HasLantern() && player->GetBag().Count(MatId::Gel) < 2;
        if (!needGel || !m_List.empty())
            m_TutorialRespawn = 3.0f;
        else if ((m_TutorialRespawn -= dt) <= 0.0f)
        {
            SpawnTutorialSlime(*map, std::uniform_int_distribution<int>(0, 4)(m_Rng));
            m_TutorialRespawn = 3.0f;
        }
    }

    // New monsters trickle in out of sight: more than 10 steps away and not on a tile the player can see
    m_SpawnTimer -= dt;
    if (m_SpawnTimer <= 0.0f && !map->IsTown() && !map->IsBossArena())     // the arena: the witch only
    {
        m_SpawnTimer = (float)std::max(7, 17 - m_FloorNo);
        if ((int)m_List.size() < 10 + 3 * m_FloorNo)
        {
            int candidates = 0, chosen = -1;
            for (int i = 0; i < TileMap::W * TileMap::H; i++)
            {
                const int tx = i % TileMap::W, tz = i / TileMap::W;
                if (map->Get(tx, tz) != Tile::Floor || m_Flow[i] <= 10 || map->IsVisible(tx, tz))
                    continue;
                // reservoir sampling: pick uniformly without building a list
                candidates++;
                if (std::uniform_int_distribution<int>(1, candidates)(m_Rng) == 1)
                    chosen = i;
            }
            if (chosen >= 0)
                Spawn(RandomType(), chosen % TileMap::W + 0.5f, chosen / TileMap::W + 0.5f);
        }
    }
}

void Monsters::UpdateOne(Monster& m, const TileMap& map, float px, float pz, float dt)
{
    const MonsterDef& def = kMonster[(int)m.type];
    if (m.hp <= 0.0f)
        return;
    const Elements::Settings& es = Elements::GetSettings();
    m.flash -= dt;
    m.punch = std::max(0.0f, m.punch - dt / 0.16f);    // hit squash springs back in 0.16 s
    m.slow -= dt;
    m.frozen -= dt;
    m.stun -= dt;
    if (m.type == MonsterType::Witch)
    {
        m.frozen -= dt * (kWitchControl - 1.0f);    // the boss shakes off freeze and stun 3x as fast
        m.stun -= dt * (kWitchControl - 1.0f);
    }
    m.shocked -= dt;
    if (m.chill > 0)
    {
        m.chillTimer -= dt;
        if (m.chillTimer <= 0.0f)
            m.chill = 0;                // C6: no frost hit for chillReset seconds: stacks gone
    }

    // C6: burning ticks for 1 + floor/2 + ceil(attack x 0.25), x0.4 on fire-resistant monsters
    if (m.burn > 0.0f)
    {
        m.burn -= dt;
        m.burnTick += dt;
        if (std::uniform_real_distribution<float>(0.0f, 1.0f)(m_Rng) < dt * 6.0f)
            Juice::Debris(m.x, 0.4f, m.z, Elements::Color(Elem::Fire), 1, 0.4f);
        if (m.burnTick >= es.burnTick)
        {
            m.burnTick = 0.0f;
            const float tick = std::max(1.0f, ceilf(m.burnBase * (def.resist == Elem::Fire ? es.resistMultiplier : 1.0f)));
            if (Damage(m, tick, m.x, m.z, 0.0f, false, Elem::Fire))
                return;
        }
    }
    else
        m.burnTick = 0.0f;

    // Poison (Venom Blade, Venom weapons): 1 + floor/2 (+ the weapon bonus) every 0.5 s
    if (m.poison > 0.0f)
    {
        m.poison -= dt;
        m.poisonTick += dt;
        if (m.poisonTick >= 0.5f)
        {
            m.poisonTick = 0.0f;
            if (Damage(m, (float)(1 + m_FloorNo / 2 + m.poisonBonus), m.x, m.z, 0.0f, false, Elem::Venom))
                return;
        }
        if (m.poison <= 0.0f)
        {
            m.poisonBonus = 0;          // poison over: no more weapon bonus or double drops
            m.venomMarked = false;
        }
    }

    const float dx = px - m.x, dz = pz - m.z;
    const float d = sqrtf(dx * dx + dz * dz);

    // Wake on sight, fall asleep again far away
    if (!m.awake && d < def.sight && ClearLine(map, m.x, m.z, px, pz))
        m.awake = true;
    if (m.awake && d > def.sight * 2.5f)
        m.awake = false;

    float vx = 0.0f, vz = 0.0f;
    if (m.awake)
    {
        float sx, sz;
        Steer(m, map, px, pz, sx, sz);
        switch (m.type)
        {
        case MonsterType::Slime:            // hop toward the target every 0.9-1.3 s
        case MonsterType::EmberSlime:
        case MonsterType::Lockjaw:
        {
            m.timer -= dt;
            if (m.timer <= 0.0f)
            {
                m.timer = std::uniform_real_distribution<float>(0.9f, 1.3f)(m_Rng);
                m.velX = sx * 4.6f;
                m.velZ = sz * 4.6f;
                m.mHop = m.timer;               // the 3D slime: one bounce of its walk clip per hop
            }
            const float slow = powf(0.02f, dt);
            m.velX *= slow;
            m.velZ *= slow;
            vx = m.velX;
            vz = m.velZ;
            break;
        }
        case MonsterType::Bat:              // zigzag: sideways swing on top of the steering
        case MonsterType::FrostBat:
        case MonsterType::WickWisp:         // (the floaters: the same, at their own speed)
        case MonsterType::Ragbound:
        {
            m.phase += dt * 7.0f;
            const float swing = sinf(m.phase) * 0.9f;
            vx = (sx - sz * swing) * def.speed;
            vz = (sz + sx * swing) * def.speed;
            break;
        }
        case MonsterType::Brute:            // walk, then wind up, charge and rest
            UpdateBrute(m, map, px, pz, sx, sz, dt, vx, vz);
            break;
        case MonsterType::Witch:            // the boss: keeps her distance and picks a move
            UpdateWitch(m, map, px, pz, sx, sz, dt, vx, vz);
            if (m.hp <= 0.0f)
                return;
            break;
        default:                            // goblin: run straight along the steering
            vx = sx * def.speed;
            vz = sz * def.speed;
            break;
        }
        // shooters keep their distance while they can see the player: back off when too close,
        // hold still inside the band, close in from farther (or without a clear line)
        const float keep = kAttack[(int)m.type].keep;
        if (keep > 0.0f && d > 0.01f && ShotLine(map, m.x, m.z, px, pz))
        {
            if (d < keep - 0.5f)
            {
                vx = -dx / d * def.speed * 0.7f;
                vz = -dz / d * def.speed * 0.7f;
            }
            else if (d < keep + 0.5f)
                vx = vz = 0.0f;
        }
    }
    else
    {
        if (m.type == MonsterType::Witch)
        {
            m.state = WitchMove;            // asleep: the boss waits where she stands
            SetWitchClip(m, WIdle);
            m.clipT += dt;
            m.dir = 0;
            m.velX = m.velZ = 0.0f;
        }
        else
            m.state = BruteWalk;
        // Asleep: wander, picking a new direction about 60% of seconds
        if (std::uniform_real_distribution<float>(0.0f, 1.0f)(m_Rng) < dt * 0.6f)
        {
            const float a = std::uniform_real_distribution<float>(0.0f, XM_2PI)(m_Rng);
            m.velX = cosf(a) * 0.7f;
            m.velZ = sinf(a) * 0.7f;
        }
        vx = m.velX;
        vz = m.velZ;
        if (m.type == MonsterType::Witch)
            vx = vz = 0.0f;
    }

    // C6 speed factor: frozen or stunned 0, Frost Nova slow 0.3, chilled 0.55, else 1
    float speed = 1.0f;
    if (m.frozen > 0.0f || m.stun > 0.0f)
        speed = 0.0f;
    else if (m.slow > 0.0f)
        speed = 0.3f;
    else if (m.chill > 0)
        speed = es.chillSpeed;

    // P3 telegraphed attack (overrides the type's movement while it runs)
    if (m.type != MonsterType::Brute && m.type != MonsterType::Witch)
    {
        const AttackDef& ad = kAttack[(int)m.type];
        m.atkTimer -= dt;
        if (speed == 0.0f && m.atk != AtkReady)
        {
            m.atk = AtkReady;           // frozen or stunned: the attack is lost
            m.atkTimer = 0.4f;
        }
        switch (m.atk)
        {
        case AtkReady:
        {
            // up close: its lunge or burst; in its shot band: a shot
            const bool close = ad.kind != KindNone && d < def.radius + kPlayerRadius + ad.trigger;
            const bool shot = !close && ad.shots > 0 && d >= ad.shotFrom && d <= ad.shotTo;
            if (m.awake && speed > 0.0f && m.atkTimer <= 0.0f && (close || shot) &&
                (close ? ClearLine(map, m.x, m.z, px, pz) : ShotLine(map, m.x, m.z, px, pz)))
            {
                m.atk = AtkWindUp;
                m.atkMove = shot ? 1 : 0;
                m.atkAgain = 0;
                m.atkTimer = ad.windUp;
                m.atkAngle = atan2f(dz, dx);
                Juice::Number(m.x, def.height + 0.25f, m.z, "!", 0xff6a3a, true);
                if (m.type == MonsterType::ChompBomb)
                    Sfx::Play(SfxId::Cast, 0.4f, 0.05f, 1.6f);     // the fuse catches
            }
            break;
        }
        case AtkWindUp:
            vx = vz = 0.0f;             // plants itself: the warning
            m.velX = m.velZ = 0.0f;
            if (m.atkTimer <= 0.0f && m.type == MonsterType::ChompBomb)
            {
                ChompExplode(m);        // the fuse burnt down
                return;
            }
            if (m.atkTimer <= 0.0f && m.atkMove == 1)
            {
                MonsterShot(m);         // its orbs along the locked angle
                m.atk = AtkRecover;
                m.atkTimer = ad.shotRecover;
            }
            else if (m.atkTimer <= 0.0f && ad.kind == KindBurst)
            {
                MonsterBurst(m);
                m.atk = AtkRecover;
                m.atkTimer = ad.recover;
            }
            else if (m.atkTimer <= 0.0f)
            {
                m.atk = AtkLunge;
                m.atkTimer = ad.lunge;
                Sfx::Play(SfxId::Swing, 0.35f, 0.1f, 0.65f);
            }
            break;
        case AtkLunge:
            vx = cosf(m.atkAngle) * ad.lungeSpeed;     // chill / slow still scale it below
            vz = sinf(m.atkAngle) * ad.lungeSpeed;
            if (m.atkTimer <= 0.0f && m.atkAgain == 0 && ad.again > 0.0f &&
                d < def.radius + kPlayerRadius + 2.0f && ClearLine(map, m.x, m.z, px, pz) &&
                std::uniform_real_distribution<float>(0.0f, 1.0f)(m_Rng) < ad.again)
            {
                // the goblin's second lunge: a short wind-up, aimed at the player again
                m.atk = AtkWindUp;
                m.atkAgain = 1;
                m.atkTimer = std::min(ad.windUp, 0.2f);
                m.atkAngle = atan2f(dz, dx);
                Juice::Number(m.x, def.height + 0.25f, m.z, "!", 0xff6a3a, true);
            }
            else if (m.atkTimer <= 0.0f)
            {
                m.atk = AtkRecover;
                m.atkTimer = ad.recover;
            }
            break;
        default:                        // AtkRecover: slow, open to counter-attacks
            vx *= 0.3f;
            vz *= 0.3f;
            if (m.atkTimer <= 0.0f)
            {
                m.atk = AtkReady;
                m.atkTimer = std::uniform_real_distribution<float>(0.1f, 0.4f)(m_Rng);
            }
            break;
        }
    }

    // Which way the art faces (it is drawn facing right): the locked direction while attacking,
    // toward the player when awake, else the way it wanders. The dead zone stops flip-flopping.
    {
        float look;
        if (m.type == MonsterType::Brute ? (m.state == BruteWindUp || m.state == BruteCharge)
                                         : (m.atk == AtkWindUp || m.atk == AtkLunge))
            look = cosf(m.type == MonsterType::Brute ? m.chargeAngle : m.atkAngle);
        else if (m.awake)
            look = px - m.x;
        else
            look = vx;
        if (fabsf(look) > 0.1f)
            m.faceLeft = look < 0.0f;
        // Chomp Bomb: front, side or back art by the way it walks (toward the camera is -z),
        // the way it looks at the player while standing still
        if (m.type == MonsterType::ChompBomb)
        {
            float wx = vx, wz = vz;
            if (wx * wx + wz * wz < 0.01f)
            {
                wx = m.awake ? px - m.x : 0.0f;
                wz = m.awake ? pz - m.z : -1.0f;
            }
            if (fabsf(wz) > fabsf(wx) * 1.2f)
                m.view = wz < 0.0f ? 0 : 2;
            else if (fabsf(wx) > fabsf(wz) * 0.8f)
                m.view = 1;
        }
    }

    Vector3 pos(m.x, 0.0f, m.z);
    Vector3 vel(vx * speed + m.knockX, 0.0f, vz * speed + m.knockZ);
    map.MoveAndSlide(pos, vel, dt, def.radius);
    if (vel.x == 0.0f) m.knockX = 0.0f;
    if (vel.z == 0.0f) m.knockZ = 0.0f;
    m.x = pos.x;
    m.z = pos.z;

    const float decay = powf(0.003f, dt);
    m.knockX *= decay;
    m.knockZ *= decay;
}

// Brute cycle: walk toward the player; when close (4.5) and in sight, wind up for 0.6 s
// (flashing), charge in a straight line at 7.5 tiles/s for 0.5 s, rest 0.9 s, walk again.
void Monsters::UpdateBrute(Monster& m, const TileMap& map, float px, float pz, float sx, float sz,
    float dt, float& vx, float& vz)
{
    const MonsterDef& def = kMonster[(int)m.type];
    const float dx = px - m.x, dz = pz - m.z;
    const float d = sqrtf(dx * dx + dz * dz);
    m.stateTimer -= dt;

    switch (m.state)
    {
    case BruteWalk:
        vx = sx * def.speed;
        vz = sz * def.speed;
        if (d < 4.5f && m.stateTimer <= 0.0f && ClearLine(map, m.x, m.z, px, pz))
        {
            m.state = BruteWindUp;
            m.stateTimer = kBruteWindUp;
            m.chargeAngle = atan2f(dz, dx);     // locked in: sidestep to dodge
        }
        break;
    case BruteWindUp:
        if (m.stateTimer <= 0.0f) { m.state = BruteCharge; m.stateTimer = kBruteChargeTime; }
        break;
    case BruteCharge:
        vx = cosf(m.chargeAngle) * kBruteChargeSpeed;
        vz = sinf(m.chargeAngle) * kBruteChargeSpeed;
        if (m.stateTimer <= 0.0f) { m.state = BruteRest; m.stateTimer = kBruteRestTime; }
        break;
    default:    // BruteRest
        if (m.stateTimer <= 0.0f) { m.state = BruteWalk; m.stateTimer = 1.0f; }
        break;
    }
}

// ---------------------------------------------------------------- the Gloamleaf Witch (boss)
// Her fight pattern (keep the docs in step: dev-guide-v2.md, "The Gloamleaf Witch"):
// - Walks to keep the player kNear..kFar tiles away (backs off when closer, closes in when
//   farther, drifts sideways in between), facing the player.
// - Every kWitchCooldown seconds, when she can see the player, she picks a move:
//   Wildflower mend (below kWitchHealBelow HP, off cooldown) > Branch strike (player within
//   kWitchStrikeRange) > Gilded orb (kWitchThornChance) or Starfall.
// - She plants herself for the whole move; it aims where the player stood when it started
//   (Starfall: where the player stands at the cast). Freeze or stun cancels the move.
// - Phase 2 below kWitchEnrage HP: 3 orbs, 3 stars, shorter pauses.
void Monsters::UpdateWitch(Monster& m, const TileMap& map, float px, float pz, float sx, float sz,
    float dt, float& vx, float& vz)
{
    const MonsterDef& def = kMonster[(int)m.type];
    const float dx = px - m.x, dz = pz - m.z;
    const float d = sqrtf(dx * dx + dz * dz);
    if (!m.enraged && m.hp < m.maxHp * kWitchEnrage)
    {
        m.enraged = true;                   // phase 2
        m.timer = std::min(m.timer, 0.5f);
        Juice::Number(m.x, def.height + 0.5f, m.z, "!!", 0xff6a3a, true);
        Lighting::Flash(m.x, 1.0f, m.z, 5.0f, kWitchGold, 3.0f);
        DebugUI::Log("%s", Tr("The Gloamleaf Witch is furious!"));
    }
    m.timer -= dt;
    m.healCool -= dt;
    m.hurtT -= dt;

    if (m.frozen > 0.0f || m.stun > 0.0f)
    {
        m.state = WitchMove;                // frozen or stunned: the move is lost
        vx = vz = 0.0f;
        return;                             // (her clip holds still)
    }

    if (m.state != WitchMove)
    {
        vx = vz = 0.0f;                     // plants herself for the move
        m.velX = m.velZ = 0.0f;
        const WitchActionDef& a = kWitchAction[m.state];
        m.clipT += dt * a.speed;
        if (!m.cueDone && m.clipT >= WitchClipTime(a.clip, a.cueFrame))
        {
            m.cueDone = true;
            WitchCue(m, px, pz);
        }
        if (m.clipT >= WitchClipTime(a.clip, kWitchClip[a.clip].frames))
        {
            m.state = WitchMove;
            const float* c = kWitchCooldown[m.enraged ? 1 : 0];
            m.timer = std::uniform_real_distribution<float>(c[0], c[1])(m_Rng);
            SetWitchClip(m, WIdle);
        }
        return;
    }

    // Walking: keep a middle distance
    float mx = 0.0f, mz = 0.0f;
    if (d > kWitchFar)
    {
        mx = sx;
        mz = sz;
    }
    else if (d < kWitchNear && d > 0.01f)
    {
        mx = -dx / d;
        mz = -dz / d;
    }
    else if (d > 0.01f)
    {
        m.phase += dt * 0.6f;               // drift sideways, changing side now and then
        const float side = sinf(m.phase) >= 0.0f ? 0.5f : -0.5f;
        mx = -dz / d * side;
        mz = dx / d * side;
    }
    vx = mx * def.speed;
    vz = mz * def.speed;
    const bool moving = mx * mx + mz * mz > 0.01f;
    SetWitchClip(m, m.hurtT > 0.0f ? WHurt : moving ? WWalk : WIdle);
    m.clipT += dt;
    if (d > kWitchFar && moving)
        m.dir = WitchDir(mx, mz);           // closing in: faces the way she walks
    else if (d > 0.01f)
        m.dir = WitchDir(dx, dz);           // otherwise she watches the player

    if (m.timer <= 0.0f && d < def.sight && ClearLine(map, m.x, m.z, px, pz))
    {
        if (m.hp < m.maxHp * kWitchHealBelow && m.healCool <= 0.0f)
            WitchAction(m, WitchMend, px, pz);
        else if (d < kWitchStrikeRange)
            WitchAction(m, WitchStrike, px, pz);
        else if (std::uniform_real_distribution<float>(0.0f, 1.0f)(m_Rng) < kWitchThornChance)
            WitchAction(m, WitchThorn, px, pz);
        else
            WitchAction(m, WitchStar, px, pz);
    }
}

void Monsters::WitchAction(Monster& m, uint8_t action, float px, float pz)
{
    const float dx = px - m.x, dz = pz - m.z;
    m.state = action;
    m.cueDone = false;
    m.chargeAngle = atan2f(dz, dx);         // locked: step aside to dodge
    m.dir = WitchDir(dx, dz);
    m.clip = 0xFF;                          // force a restart even if the same clip is playing
    SetWitchClip(m, kWitchAction[action].clip);
    if (action == WitchStrike)
        Juice::Number(m.x, kMonster[(int)m.type].height + 0.25f, m.z, "!", 0xff6a3a, true);
    if (action == WitchMend)
    {
        m.healCool = kWitchHealCool;        // also when it gets interrupted
        Juice::Embers(m.x, 0.6f, m.z, 0x9be37a, 8, 0.6f);
    }
}

// The hit / cast moment of her move
void Monsters::WitchCue(Monster& m, float px, float pz)
{
    const MonsterDef& def = kMonster[(int)m.type];
    Player* player = Manager::GetGameObj<Player>();
    switch (m.state)
    {
    case WitchStrike:                       // Branch strike: the staff in front of her
    {
        Sfx::Play(SfxId::SwingHeavy, 0.7f);
        const float dx = px - m.x, dz = pz - m.z;
        const float d = sqrtf(dx * dx + dz * dz);
        if (player && d < kWitchStrikeRange + kPlayerHurtRadius && AngleDiff(atan2f(dz, dx), m.chargeAngle) < kWitchStrikeArc)
            player->TakeDamage(m.attack, m.x, m.z, def.name);
        break;
    }
    case WitchThorn:                        // Gilded orb: gold magic ball(s) where the player stood
    {
        Sfx::Play(SfxId::Cast, 0.6f, 0.05f, 1.3f);
        if (Projectiles* projectiles = Manager::GetGameObj<Projectiles>())
        {
            const int n = m.enraged ? kWitchDartsEnraged : 1;
            for (int k = 0; k < n; k++)
                projectiles->FireHostileOrb(m.x, m.z, m.chargeAngle + (k - (n - 1) * 0.5f) * kWitchDartSpread,
                    m.attack, kWitchDartSpeed, kWitchDartRange, kWitchGold);
        }
        break;
    }
    case WitchStar:                         // Starfall: marks under the player, the stars land later
    {
        Sfx::Play(SfxId::Cast, 0.5f, 0.05f, 0.8f);
        const int n = m.enraged ? kWitchStarsEnraged : 1;
        const int damage = (int)roundf(m.attack * kWitchStarDamage);
        for (int k = 0; k < n; k++)
        {
            float x = px, z = pz;
            if (k > 0)
            {
                const float a = std::uniform_real_distribution<float>(0.0f, XM_2PI)(m_Rng);
                const float r = std::uniform_real_distribution<float>(1.5f, 2.5f)(m_Rng);
                x += cosf(a) * r;
                z += sinf(a) * r;
            }
            VFX::MeteorMark(x, z, kWitchStarRadius, kWitchStarDelay);
            m_Stars.push_back({ x, z, kWitchStarDelay, damage });
        }
        break;
    }
    case WitchMend:                         // Wildflower mend: heals herself
    {
        const float heal = roundf(m.maxHp * kWitchHeal);
        m.hp = std::min(m.maxHp, m.hp + heal);
        char text[16];
        snprintf(text, sizeof(text), "+%d", (int)heal);
        Juice::Number(m.x, def.height + 0.3f, m.z, text, 0x9be37a, true);
        Juice::Embers(m.x, 0.8f, m.z, 0x9be37a, 14, 0.9f);
        Lighting::Flash(m.x, 1.0f, m.z, 3.0f, 0x9be37a, 2.0f);
        break;
    }
    default:
        break;
    }
}

// Red outlines on the ground where an attack will hit, from the moment it starts until it lands.
// Normal monsters: the lunge's path (wind-up and lunge), the brute's charge path (wind-up and
// charge), the Chomp Bomb's blast circle (the fuse). The witch: the Branch strike's fan, each
// Gilded orb's path (to the first tree or ore), each Starfall circle. Worked out from the same
// numbers as the hits, so they match them. Built once per update as flat triangles just above
// the floor (m_WarnVerts); Draw puts them on the ground before the sprites, depth-tested, so
// monsters, the player and walls cover them. Brightening and pulsing faster as the hit comes.
void Monsters::BuildAttackWarnings(const TileMap& map)
{
    m_WarnVerts.clear();
    const XMFLOAT3 up(0.0f, 1.0f, 0.0f);
    auto vert = [&](float x, float y, float z, const XMFLOAT4& c)
    {
        if (m_WarnVerts.size() < (size_t)kWarnMaxVerts)
            m_WarnVerts.push_back({ XMFLOAT3(x, y, z), up, c, XMFLOAT2(0.0f, 0.0f) });
    };
    // one band along each edge, `half` to each side, a little past both ends so corners close
    auto band = [&](const float* xs, const float* zs, int n, float half, float y, const XMFLOAT4& c)
    {
        for (int i = 0; i < n; i++)
        {
            const int j = (i + 1) % n;
            float dx = xs[j] - xs[i], dz = zs[j] - zs[i];
            const float len = sqrtf(dx * dx + dz * dz);
            if (len < 1e-4f)
                continue;
            dx /= len; dz /= len;
            const float ax = xs[i] - dx * half, az = zs[i] - dz * half;
            const float bx = xs[j] + dx * half, bz = zs[j] + dz * half;
            const float nx = -dz * half, nz = dx * half;
            vert(ax - nx, y, az - nz, c); vert(ax + nx, y, az + nz, c); vert(bx + nx, y, bz + nz, c);
            vert(ax - nx, y, az - nz, c); vert(bx + nx, y, bz + nz, c); vert(bx - nx, y, bz - nz, c);
        }
    };
    // k: 0 when the warning starts .. 1 when it hits
    auto outline = [&](const float* xs, const float* zs, int n, float k, bool convex)
    {
        k = std::max(0.0f, std::min(1.0f, k));
        const float pulse = 0.5f + 0.5f * sinf(m_Time * (8.0f + 22.0f * k));
        const float a = (0.45f + 0.55f * k) * (0.75f + 0.25f * pulse);
        if (convex)                     // the area: a pale red fan
        {
            const XMFLOAT4 fill(1.0f, 0.16f, 0.16f, a * 0.18f);
            for (int i = 1; i + 1 < n; i++)
            {
                vert(xs[0], 0.02f, zs[0], fill);
                vert(xs[i], 0.02f, zs[i], fill);
                vert(xs[i + 1], 0.02f, zs[i + 1], fill);
            }
        }
        band(xs, zs, n, 0.045f, 0.025f, XMFLOAT4(0.0f, 0.0f, 0.0f, a * 0.6f));   // dark under the line
        band(xs, zs, n, 0.022f, 0.03f, XMFLOAT4(1.0f, 0.18f, 0.18f, a));         // the red line
    };
    // how far a straight move from (x0, z0) along (cx, cz) gets before the first wall or ore block
    auto pathLength = [&](float x0, float z0, float cx, float cz, float maxLen)
    {
        float len = 0.0f;
        while (len < maxLen)
        {
            const Tile t = map.Get((int)floorf(x0 + cx * (len + 0.1f)), (int)floorf(z0 + cz * (len + 0.1f)));
            if (t == Tile::Wall || t == Tile::Block)
                break;
            len += 0.1f;
        }
        return std::min(len, maxLen);
    };
    // a rectangle with square ends: from `half` behind (x, z) to `half` past the end of the
    // move, `len` along angle a, `half` to each side (the body's reach at both ends)
    auto strip = [&](float x, float z, float a, float len, float half, float k)
    {
        const float cx = cosf(a), cz = sinf(a);
        const float bx = x - cx * half, bz = z - cz * half;             // back edge
        const float fx = x + cx * (len + half), fz = z + cz * (len + half);   // front edge
        const float xs[4] = { bx - cz * half, fx - cz * half, fx + cz * half, bx + cz * half };
        const float zs[4] = { bz + cx * half, fz + cx * half, fz - cx * half, bz - cx * half };
        outline(xs, zs, 4, k, true);
    };

    // Normal monsters (hidden in the dark, frozen or dying: none)
    for (const Monster& m : m_List)
    {
        if (m.type == MonsterType::Witch || m.hp <= 0.0f || m.fade < 0.3f || m.frozen > 0.0f)
            continue;
        const MonsterDef& def = kMonster[(int)m.type];
        if (m.type == MonsterType::Brute)
        {
            // the charge: kBruteChargeSpeed x kBruteChargeTime along the locked angle, as wide as it hits
            float k;
            if (m.state == BruteWindUp)
                k = 1.0f - std::max(0.0f, m.stateTimer) / kBruteWindUp;
            else if (m.state == BruteCharge)
                k = 1.0f;
            else
                continue;
            const float cx = cosf(m.chargeAngle), cz = sinf(m.chargeAngle);
            const float left = m.state == BruteCharge ? std::max(0.0f, m.stateTimer) : kBruteChargeTime;
            strip(m.x, m.z, m.chargeAngle, pathLength(m.x, m.z, cx, cz, kBruteChargeSpeed * left), def.radius, k);
            continue;
        }
        const AttackDef& ad = kAttack[(int)m.type];
        if (m.atk != AtkWindUp && m.atk != AtkLunge)
            continue;
        const float k = m.atk == AtkWindUp ? 1.0f - std::max(0.0f, m.atkTimer) / std::max(0.01f, ad.windUp) : 1.0f;
        if (m.type == MonsterType::ChompBomb)
        {
            // the fuse: the blast circle around it
            float xs[32], zs[32];
            for (int i = 0; i < 32; i++)
            {
                const float a = XM_2PI * i / 32.0f;
                xs[i] = m.x + cosf(a) * kChompBlast;
                zs[i] = m.z + sinf(a) * kChompBlast;
            }
            outline(xs, zs, 32, k, true);
            continue;
        }
        if (m.atk == AtkWindUp && m.atkMove == 1)
        {
            // a shot: a thin lane along each orb's path, to its range or the first wall
            for (int s = 0; s < ad.shots; s++)
            {
                const float a = m.atkAngle + (s - (ad.shots - 1) * 0.5f) * ad.spread;
                strip(m.x, m.z, a, pathLength(m.x, m.z, cosf(a), sinf(a), ad.shotRange), 0.14f, k);
            }
            continue;
        }
        if (ad.kind == KindBurst)
        {
            // the burst: the circle around it
            float xs[32], zs[32];
            for (int i = 0; i < 32; i++)
            {
                const float a = XM_2PI * i / 32.0f;
                xs[i] = m.x + cosf(a) * ad.burst;
                zs[i] = m.z + sinf(a) * ad.burst;
            }
            outline(xs, zs, 32, k, true);
            continue;
        }
        // the lunge: lungeSpeed x lunge time along the locked angle, as wide as its body and reach
        const float cx = cosf(m.atkAngle), cz = sinf(m.atkAngle);
        const float left = m.atk == AtkLunge ? std::max(0.0f, m.atkTimer) : ad.lunge;
        strip(m.x, m.z, m.atkAngle, pathLength(m.x, m.z, cx, cz, ad.lungeSpeed * left), def.radius + kLungeReach, k);
    }

    for (const Monster& m : m_List)
    {
        if (m.type != MonsterType::Witch || m.hp <= 0.0f || m.fade < 0.3f || m.cueDone)
            continue;
        const WitchActionDef& act = kWitchAction[m.state];
        const float k = m.clipT / std::max(0.01f, WitchClipTime(act.clip, act.cueFrame));
        if (m.state == WitchStrike)
        {
            // the fan the staff reaches: kWitchStrikeRange, kWitchStrikeArc each side
            float xs[18], zs[18];
            xs[0] = m.x;
            zs[0] = m.z;
            for (int i = 0; i <= 16; i++)
            {
                const float a = m.chargeAngle - kWitchStrikeArc + 2.0f * kWitchStrikeArc * i / 16.0f;
                xs[i + 1] = m.x + cosf(a) * kWitchStrikeRange;
                zs[i + 1] = m.z + sinf(a) * kWitchStrikeRange;
            }
            outline(xs, zs, 18, k, true);
        }
        else if (m.state == WitchThorn)
        {
            // each orb's path, as wide as it hits, to the first wall or ore block
            const int n = m.enraged ? kWitchDartsEnraged : 1;
            const float half = 0.18f;
            for (int d = 0; d < n; d++)
            {
                const float a = m.chargeAngle + (d - (n - 1) * 0.5f) * kWitchDartSpread;
                const float cx = cosf(a), cz = sinf(a);
                const float x0 = m.x + cx * 0.3f, z0 = m.z + cz * 0.3f;
                const float len = pathLength(x0, z0, cx, cz, kWitchDartRange);
                const float xs[4] = { x0 - cz * half, x0 + cx * len - cz * half, x0 + cx * len + cz * half, x0 + cz * half };
                const float zs[4] = { z0 + cx * half, z0 + cz * len + cx * half, z0 + cz * len - cx * half, z0 - cx * half };
                outline(xs, zs, 4, k, true);
            }
        }
    }
    // Starfall: the circle each star lands in
    for (const Star& st : m_Stars)
    {
        float xs[32], zs[32];
        for (int i = 0; i < 32; i++)
        {
            const float a = XM_2PI * i / 32.0f;
            xs[i] = st.x + cosf(a) * kWitchStarRadius;
            zs[i] = st.z + sinf(a) * kWitchStarRadius;
        }
        outline(xs, zs, 32, 1.0f - st.t / kWitchStarDelay, true);
    }
}

// Starfall: each star lands kWitchStarDelay after its mark, hurting the player inside the mark
void Monsters::UpdateStars(float dt)
{
    Player* player = Manager::GetGameObj<Player>();
    for (size_t i = 0; i < m_Stars.size();)
    {
        Star& st = m_Stars[i];
        st.t -= dt;
        if (st.t > 0.0f)
        {
            i++;
            continue;
        }
        Lighting::Flash(st.x, 1.0f, st.z, 4.0f, kWitchGold, 3.0f);
        Juice::Debris(st.x, 0.3f, st.z, kWitchGold, 12, 1.0f);
        Juice::Embers(st.x, 0.3f, st.z, 0xfff0b0, 10, 1.0f);
        Juice::Shake(0.12f);
        Sfx::Play(SfxId::Explosion, 0.5f, 0.06f, 1.4f);
        if (Projectiles* projectiles = Manager::GetGameObj<Projectiles>())
            projectiles->AddRing(st.x, st.z, kWitchStarRadius, kWitchGold, 0.3f);
        if (player)
        {
            const Vector3 p = player->GetPosition();
            const float dx = p.x - st.x, dz = p.z - st.z, r = kWitchStarRadius + kPlayerHurtRadius;
            if (dx * dx + dz * dz < r * r)
                player->TakeDamage(st.damage, st.x, st.z, kMonster[(int)MonsterType::Witch].name);
        }
        m_Stars[i] = m_Stars.back();
        m_Stars.pop_back();
    }
}

// ---------------------------------------------------------------- combat

// Chomp Bomb: blows up where it stands (the dynamite bomb's fire, flash, ring, shake and boom).
// The player takes its attack inside the blast (step out during the fuse to dodge), other
// monsters in it take twice that; blocks are not touched. It is gone afterwards: blowing itself
// up gives no XP or drops (Damage still rewards a kill that set it off mid-fuse).
void Monsters::ChompExplode(Monster& m)
{
    const float x = m.x, z = m.z, r = kChompBlast;
    const int damage = m.attack;
    m.hp = 0.0f;                        // first, so the blast and chain blasts skip it
    m.atk = AtkReady;
    Juice::Explosion(x, z, r);
    Lighting::Flash(x, 1.2f, z, r * 4.0f, 0xffa050, 5.0f);
    if (Projectiles* projectiles = Manager::GetGameObj<Projectiles>())
        projectiles->AddRing(x, z, r, 0xffb35a);
    // its own loop, not HitInRadius: that removes the dead, and this can run inside a loop over
    // m_List (UpdateOne, a chain of blasts); the dead are removed after those loops as usual
    for (Monster& o : m_List)
    {
        if (&o == &m || o.hp <= 0.0f)
            continue;
        const float dx = o.x - x, dz = o.z - z, reach = r + kMonster[(int)o.type].radius;
        if (dx * dx + dz * dz <= reach * reach)
            Damage(o, (float)damage * 2.0f, x, z, 6.0f, false, Elem::None);
    }
    if (Player* player = Manager::GetGameObj<Player>())
    {
        const Vector3 p = player->GetPosition();
        const float dx = p.x - x, dz = p.z - z;
        if (dx * dx + dz * dz < (r + kPlayerHurtRadius) * (r + kPlayerHurtRadius))
            player->TakeDamage(damage, x, z, kMonster[(int)m.type].name);
    }
}

// A shooter's wind-up is over: its orbs leave along the angle it locked (fanned out), as hostile
// bolts that hurt the player only. Damage: its attack.
void Monsters::MonsterShot(const Monster& m)
{
    const AttackDef& ad = kAttack[(int)m.type];
    Sfx::Play(SfxId::Cast, 0.4f, 0.05f, 1.15f);
    Projectiles* projectiles = Manager::GetGameObj<Projectiles>();
    if (!projectiles)
        return;
    for (int s = 0; s < ad.shots; s++)
        projectiles->FireHostileOrb(m.x, m.z, m.atkAngle + (s - (ad.shots - 1) * 0.5f) * ad.spread, m.attack,
            ad.shotSpeed, ad.shotRange, ad.shotRgb, kMonster[(int)m.type].name);
}

// The Sporecap's burst: everything within kAttack's burst radius of it, the player only (its
// attack); a puff of spores shows the circle.
void Monsters::MonsterBurst(const Monster& m)
{
    const float r = kAttack[(int)m.type].burst;
    const uint32_t spores = 0xb8d070;
    Sfx::Play(SfxId::Explosion, 0.3f, 0.06f, 1.7f);
    Juice::Debris(m.x, 0.4f, m.z, spores, 14, 1.2f);
    Lighting::Flash(m.x, 0.8f, m.z, r * 3.0f, spores, 2.0f);
    if (Projectiles* projectiles = Manager::GetGameObj<Projectiles>())
        projectiles->AddRing(m.x, m.z, r, spores, 0.3f);
    if (Player* player = Manager::GetGameObj<Player>())
    {
        const Vector3 p = player->GetPosition();
        const float dx = p.x - m.x, dz = p.z - m.z, reach = r + kPlayerHurtRadius;
        if (dx * dx + dz * dz < reach * reach)
            player->TakeDamage(m.attack, m.x, m.z, kMonster[(int)m.type].name);
    }
}

// Apply one hit: damage, white flash, wake up, knockback away from (fromX, fromZ).
// C6: the player's hits use the held weapon's element (weakness / resistance, then its status
// effect); chain hits use their target's weakness. Dead monsters stay in the list until
// RemoveDead, so callers can keep iterating (effects here never add or remove monsters).
bool Monsters::Damage(Monster& m, float damage, float fromX, float fromZ, float knock, bool attack,
                      Elem elem, bool chained)
{
    if (m.hp <= 0.0f)
        return false;
    const MonsterDef& def = kMonster[(int)m.type];
    Player* player = Manager::GetGameObj<Player>();
    if (elem == Elem::Count)
        elem = (attack && player) ? player->GetWeaponDef().elem : Elem::None;

    const float mult = (attack || chained) ? Elements::Multiplier(m.type, elem) : 1.0f;
    float dealt = (float)std::max(1, (int)roundf(damage * mult));
    bool executed = false;
    if (attack && player)
    {
        // Executioner: a hit that would leave it under 25% HP kills it instead
        if (player->IsExecutioner() && m.type != MonsterType::Witch &&     // not the boss
            m.hp - dealt > 0.0f && (m.hp - dealt) / m.maxHp < 0.25f)
        {
            dealt = m.hp;
            executed = true;
            DebugUI::Log("Executed!");
        }
        if (player->HasVenom())
        {
            m.poison = std::max(m.poison, 3.0f);
            m.poisonTick = 0.0f;
        }
    }
    m.hp -= dealt;
    Juice::MonsterHit(m.x, def.height, m.z, (int)roundf(dealt),
                      attack && player && player->LastAttackWasCrit(), executed, !attack && !chained,
                      elem != Elem::None ? Elements::Color(elem) : 0u,
                      mult > 1.0f ? 1 : (mult < 1.0f ? -1 : 0));
    m.flash = 0.1f;
    m.awake = true;
    if (m.type == MonsterType::Witch && m.hp > 0.0f)
    {
        if (m.state == WitchMend && !m.cueDone)
        {
            m.state = WitchMove;            // a hit before the blossoms bloom cancels the heal
            m.timer = 0.8f;
            m.hurtT = 0.35f;
            Juice::Number(m.x, def.height + 0.45f, m.z, Tr("Interrupted!"), 0xffe08a, true);
        }
        else if (m.state == WitchMove)
            m.hurtT = 0.3f;                 // a short flinch while walking (moves are not broken)
    }

    if (attack)
        ApplyElement(m, elem, damage, knock);      // may hit other monsters (shock chains)

    const float dx = m.x - fromX, dz = m.z - fromZ;
    const float dist = sqrtf(dx * dx + dz * dz);
    if (dist > 0.0f)
    {
        m.knockX += dx / dist * knock * def.knockback;
        m.knockZ += dz / dist * knock * def.knockback;
    }
    // P2 hit reaction: weapon hits squash it hard, burn / poison ticks only a little
    m.punch = std::max(m.punch, (attack || chained) ? 1.0f : 0.45f);
    m.punchX = dist > 0.0f ? dx / dist : 0.0f;
    m.punchZ = dist > 0.0f ? dz / dist : 0.0f;

    if (m.hp > 0.0f)
        return false;
    DebugUI::Log("You defeated the %s.", Tr(def.name));
    // a Chomp Bomb killed while its fuse burns goes off at once (no body left to dissolve)
    const bool blew = m.type == MonsterType::ChompBomb && m.atk == AtkWindUp;
    if (blew)
        ChompExplode(m);
    if (m.type == MonsterType::Witch)
    {
        // the boss is down: the stairs of the arena appear
        TileMap* map = Manager::GetGameObj<TileMap>();
        if (map && !map->StairsOpen())
        {
            map->OpenStairs();
            const Vector3 st = map->GetStairsPosition();
            Lighting::Flash(st.x, 1.0f, st.z, 6.0f, 0xe0a83a, 4.0f);
            Juice::Embers(st.x, 0.3f, st.z, 0xffd27a, 24, 1.2f);
            if (Projectiles* projectiles = Manager::GetGameObj<Projectiles>())
                projectiles->AddRing(st.x, st.z, 1.5f, 0xffd27a, 0.6f);
            DebugUI::Log("%s", Tr("The way down opens."));
            Juice::Number(m.x, def.height + 0.8f, m.z, Tr("The way down opens."), 0xffd27a, true);
        }
    }
    Juice::MonsterKilled(m.x, m.z, GooColor(m.type));
    if (!blew && Juice::GetSettings().deathDissolve && m_DissolvePS && m.fade > 0.05f)
    {
        // P5b: keep the sprite for a moment and burn it away (drawn in Draw, see m_Corpses)
        MonsterCorpse c;
        c.type = m.type;
        c.x = m.x; c.z = m.z;
        c.y = DrawY(m);
        c.fade = m.fade;
        c.frame = FrameFor(m);
        c.mirror = Mirror(m);
        c.dir = m.dir;
        c.holdT = 0.0f;
        c.hold = m.type == MonsterType::Witch ? WitchClipTime(WDie, kWitchClip[WDie].frames) + 0.6f : 0.0f;
        c.t = 0.0f;
        c.yaw = m.yaw;
        c.mClip = m.mClip;
        c.mClipT = m.mClipT;
        if (m_Corpses.size() < 32)
            m_Corpses.push_back(c);
    }
    OnDeathEffects(m);                  // C6: burning spreads, frozen shatters
    if (player)
    {
        player->OnKill();               // Leech, kill count
        // C4: combat XP, more on deeper floors
        const int xp = KillXp(def.xp, m_FloorNo);
        char text[16];
        snprintf(text, sizeof(text), "+%d XP", xp);
        Juice::Number(m.x, def.height + 0.3f, m.z, text, 0xbbe07a);
        player->GainXp(xp, m.type);
    }
    // Drops: the monster's material table (each line rolled on its own, capped at 70%)
    // plus the 6% potion every monster has. They pop out and bounce like ore drops.
    // C6: poisoned by a Venom weapon = the whole table is rolled twice.
    Pickups* pickups = Manager::GetGameObj<Pickups>();
    if (pickups)
    {
        std::uniform_real_distribution<float> roll(0.0f, 1.0f);
        const MonsterDrops& table = kMonsterDrops[(int)m.type];
        const int rolls = (m.venomMarked && m.poison > 0.0f) ? 2 : 1;
        for (int r = 0; r < rolls; r++)
            for (int k = 0; k < table.count; k++)
            {
                const DropDef& d = table.drop[k];
                const bool sure = TutorialRun() && d.id == MatId::Gel;  // the tutorial: slimes always drop gel
                if (!sure && roll(m_Rng) >= std::min(d.chance, kMaxDropChance))
                    continue;
                const int n = std::uniform_int_distribution<int>(d.min, d.max)(m_Rng);
                pickups->Spawn(d.id, n, m.x, m.z);
            }
        if (roll(m_Rng) < kPotionDropChance)
            pickups->Spawn(MatId::Potion, 1, m.x, m.z);
    }
    return true;
}

// C6: the status part of an element hit. Statuses only land on a monster that survived the
// hit; a shock chain jumps even from a killing blow.
void Monsters::ApplyElement(Monster& m, Elem elem, float damage, float& knock)
{
    const Elements::Settings& es = Elements::GetSettings();
    const Player* player = Manager::GetGameObj<Player>();
    const float attack = player ? player->GetAttack() : 0.0f;
    const bool alive = m.hp > 0.0f;

    switch (elem)
    {
    case Elem::Fire:
        if (alive)
        {
            m.burn = es.burnTime;
            m.burnBase = 1 + m_FloorNo / 2 + (int)ceilf(attack * es.burnAttackScale);
        }
        break;

    case Elem::Frost:
        if (alive && m.frozen <= 0.0f)
        {
            m.chill++;
            m.chillTimer = es.chillReset;
            if (m.chill >= es.freezeStacks)
            {
                m.chill = 0;
                m.frozen = es.freezeTime;
                Juice::Number(m.x, kMonster[(int)m.type].height + 0.4f, m.z, Tr("Frozen!"), Elements::Color(Elem::Frost));
                VFX::FreezeEncase(m.x, m.z, kMonster[(int)m.type].height, kMonster[(int)m.type].radius, es.freezeTime);
            }
        }
        break;

    case Elem::Shock:
    {
        m.shocked = 1.0f;
        VFX::ShockHit(m.x, m.z, kMonster[(int)m.type].height);
        // Jump to the nearest monsters within chainRadius (each at most once)
        Monster* targets[8] = {};
        const int count = std::min(std::max(es.chainCount, 0), 8);
        int found = 0;
        for (int k = 0; k < count; k++)
        {
            Monster* best = nullptr;
            float bestD = es.chainRadius * es.chainRadius;
            for (Monster& o : m_List)
            {
                if (&o == &m || o.hp <= 0.0f)
                    continue;
                bool taken = false;
                for (int t = 0; t < found; t++)
                    taken = taken || targets[t] == &o;
                const float dx = o.x - m.x, dz = o.z - m.z;
                const float d = dx * dx + dz * dz;
                if (!taken && d < bestD)
                {
                    bestD = d;
                    best = &o;
                }
            }
            if (!best)
                break;
            targets[found++] = best;
        }
        for (int t = 0; t < found; t++)
        {
            Monster& o = *targets[t];
            Elements::AddLightning(m.uid, m.x, m.z, o.uid, o.x, o.z);
            VFX::ChainZap(m.x, m.z, o.x, o.z);      // a flickering bolt jumps between them
            Lighting::Flash(o.x, 0.8f, o.z, 2.5f, Elements::Color(Elem::Shock), 1.5f);
            Damage(o, damage * es.chainFraction, m.x, m.z, 1.0f, false, Elem::Shock, true);
        }
        break;
    }

    case Elem::Venom:
        if (alive)
        {
            m.poison = std::max(m.poison, es.poisonTime);
            m.poisonBonus = (int)ceilf(attack * es.poisonAttackScale);
            m.venomMarked = true;
        }
        break;

    case Elem::Earth:
        knock *= es.knockbackMultiplier;
        if (alive)
            m.stun = std::max(m.stun, es.staggerTime);
        VFX::EarthHit(m.x, m.z);        // dust and chips knocked off
        break;

    default:
        break;
    }
}

// C6: a burning monster that dies sets everything within burnSpreadRadius burning; a frozen
// one shatters for shatterFraction of its max HP to monsters within shatterRadius.
void Monsters::OnDeathEffects(const Monster& m)
{
    const Elements::Settings& es = Elements::GetSettings();
    const float mx = m.x, mz = m.z;         // copies: shatter hits below may change the list's monsters

    if (m.burn > 0.0f)
    {
        const int base = m.burnBase;
        Juice::Debris(mx, 0.4f, mz, Elements::Color(Elem::Fire), 10, 1.0f);
        for (Monster& o : m_List)
        {
            if (&o == &m || o.hp <= 0.0f)
                continue;
            const float dx = o.x - mx, dz = o.z - mz;
            if (dx * dx + dz * dz > es.burnSpreadRadius * es.burnSpreadRadius)
                continue;
            o.burn = es.burnTime;
            o.burnBase = std::max(o.burnBase, base);
            o.awake = true;
        }
    }

    if (m.frozen > 0.0f)
    {
        const float shatter = std::max(1.0f, roundf(m.maxHp * es.shatterFraction));
        const uint32_t ice = Elements::Color(Elem::Frost);
        Juice::Number(mx, kMonster[(int)m.type].height + 0.4f, mz, Tr("Shatter!"), ice, true);
        Juice::Debris(mx, 0.5f, mz, ice, 16, 1.2f);
        Lighting::Flash(mx, 0.8f, mz, 4.0f, ice, 2.0f);
        VFX::IceShatter(mx, mz, 1.0f);
        Projectiles* projectiles = Manager::GetGameObj<Projectiles>();
        if (projectiles)
            projectiles->AddRing(mx, mz, es.shatterRadius, ice, 0.35f);
        for (Monster& o : m_List)
        {
            if (&o == &m || o.hp <= 0.0f)
                continue;
            const float r = es.shatterRadius + kMonster[(int)o.type].radius;
            const float dx = o.x - mx, dz = o.z - mz;
            if (dx * dx + dz * dz <= r * r)
                Damage(o, shatter, mx, mz, 4.0f, false, Elem::Frost);
        }
    }
}

// Returns how many monsters the swing hit (killed or not): the player's swing uses it for its
// hit-stop, camera kick and shake, which every hit should get, not only kills.
int Monsters::HitInArc(float ox, float oz, float facing, float range, float arc, float damage)
{
    int hits = 0;
    for (Monster& m : m_List)
    {
        const MonsterDef& def = kMonster[(int)m.type];
        const float dx = m.x - ox, dz = m.z - oz;
        const float dist = sqrtf(dx * dx + dz * dz);
        if (dist >= range + def.radius)
            continue;
        if (dist >= 0.45f && AngleDiff(atan2f(dz, dx), facing) > arc * 0.5f + 0.25f)
            continue;   // outside the swing (anything closer than 0.45 always gets hit)
        if (m.hp <= 0.0f)
            continue;   // already dead this update (still in the list until RemoveDead)
        Damage(m, damage, ox, oz, 3.0f);
        hits++;
    }
    RemoveDead();
    return hits;
}

int Monsters::HitInRadius(float x, float z, float radius, float damage, float knock, float slow, bool attack,
                          Elem elem)
{
    int kills = 0;
    for (Monster& m : m_List)
    {
        const float dx = m.x - x, dz = m.z - z;
        const float r = radius + kMonster[(int)m.type].radius;
        if (dx * dx + dz * dz > r * r)
            continue;
        if (slow > 0.0f)
            m.slow = slow;
        if (Damage(m, damage, x, z, knock, attack, elem))
            kills++;
    }
    RemoveDead();
    return kills;
}

void Monsters::StunInRadius(float x, float z, float radius, float seconds, bool shock)
{
    for (Monster& m : m_List)
    {
        const float dx = m.x - x, dz = m.z - z;
        const float r = radius + kMonster[(int)m.type].radius;
        if (m.hp > 0.0f && dx * dx + dz * dz <= r * r)
        {
            m.stun = std::max(m.stun, seconds);
            if (shock)
                m.shocked = std::max(m.shocked, seconds);
            m.awake = true;
        }
    }
}

void Monsters::FreezeInRadius(float x, float z, float radius, float seconds)
{
    for (Monster& m : m_List)
    {
        const float dx = m.x - x, dz = m.z - z;
        const float r = radius + kMonster[(int)m.type].radius;
        if (m.hp > 0.0f && dx * dx + dz * dz <= r * r)
        {
            if (m.frozen <= 0.0f)
                VFX::FreezeEncase(m.x, m.z, kMonster[(int)m.type].height, kMonster[(int)m.type].radius, seconds);
            m.frozen = std::max(m.frozen, seconds);
            m.chill = 0;
            m.awake = true;
        }
    }
}

void Monsters::FreezeOnce(float x, float z, float extra, int hitId, float seconds)
{
    for (Monster& m : m_List)
    {
        if (m.lastHitId == hitId || m.hp <= 0.0f)
            continue;
        const float dx = m.x - x, dz = m.z - z;
        const float r = extra + kMonster[(int)m.type].radius;
        if (dx * dx + dz * dz < r * r)
        {
            m.lastHitId = hitId;
            if (m.frozen <= 0.0f)
                VFX::FreezeEncase(m.x, m.z, kMonster[(int)m.type].height, kMonster[(int)m.type].radius, seconds);
            m.frozen = std::max(m.frozen, seconds);
            m.chill = 0;
            m.awake = true;
            Juice::Number(m.x, kMonster[(int)m.type].height + 0.4f, m.z, Tr("Frozen!"), Elements::Color(Elem::Frost));
        }
    }
}

// A bolt or arrow (one hit): the closest monster it touches, on the floor or over its sprite
bool Monsters::HitAtPoint(float x, float z, float extra, float damage, float fromX, float fromZ)
{
    const TileMap* map = Manager::GetGameObj<TileMap>();
    Monster* best = nullptr;
    float bestD = FLT_MAX;
    for (Monster& m : m_List)
    {
        if (m.hp <= 0.0f)
            continue;
        const float d = BoltHitDist(m, map, x, z, extra);
        if (d >= 0.0f && d < bestD)
        {
            bestD = d;
            best = &m;
        }
    }
    if (!best)
        return false;
    Damage(*best, damage, fromX, fromZ, 3.0f);
    RemoveDead();
    return true;
}

int Monsters::HitPierce(float x, float z, float extra, float damage, int hitId, float fromX, float fromZ, int maxHits)
{
    const TileMap* map = Manager::GetGameObj<TileMap>();
    int hits = 0;
    for (Monster& m : m_List)
    {
        if (hits >= maxHits)
            break;
        if (m.lastHitId == hitId || m.hp <= 0.0f)
            continue;                   // already pierced by this bolt
        if (BoltHitDist(m, map, x, z, extra) >= 0.0f)
        {
            m.lastHitId = hitId;
            Damage(m, damage, fromX, fromZ, 3.0f);
            hits++;
        }
    }
    RemoveDead();
    return hits;
}

int Monsters::HitOnce(float x, float z, float extra, float damage, int hitId, float knock)
{
    int kills = 0;
    for (Monster& m : m_List)
    {
        if (m.lastHitId == hitId)
            continue;                   // already hit by this dash / wave
        const float dx = m.x - x, dz = m.z - z;
        const float r = extra + kMonster[(int)m.type].radius;
        if (dx * dx + dz * dz < r * r)
        {
            m.lastHitId = hitId;
            if (Damage(m, damage, x, z, knock))
                kills++;
        }
    }
    RemoveDead();
    return kills;
}

// Nearest monster within reach that the player can see (for keyboard auto-aim).
bool Monsters::FindTarget(float x, float z, float reach, float& angle) const
{
    const TileMap* map = Manager::GetGameObj<TileMap>();
    float best = reach;
    bool found = false;
    for (const Monster& m : m_List)
    {
        const float dx = m.x - x, dz = m.z - z;
        const float d = sqrtf(dx * dx + dz * dz);
        if (d < best && (!map || ClearLine(*map, x, z, m.x, m.z)))
        {
            best = d;
            angle = atan2f(dz, dx);
            found = true;
        }
    }
    return found;
}

void Monsters::RemoveDead()
{
    for (size_t i = 0; i < m_List.size();)
    {
        if (m_List[i].hp <= 0.0f)
        {
            m_List[i] = m_List.back();      // swap-and-pop
            m_List.pop_back();
        }
        else
            i++;
    }
}

void Monsters::KillAll()
{
    m_List.clear();
    m_Corpses.clear();
    m_Stars.clear();
}

const Monster* Monsters::GetBoss() const
{
    for (const Monster& m : m_List)
        if (m.type == MonsterType::Witch && m.hp > 0.0f && m.awake)
            return &m;
    return nullptr;
}

void Monsters::ApplyStatusAll(Elem elem)
{
    const Elements::Settings& es = Elements::GetSettings();
    for (Monster& m : m_List)
    {
        m.awake = true;
        if (elem == Elem::Fire)  { m.burn = es.burnTime; m.burnBase = std::max(m.burnBase, 1 + m_FloorNo / 2); }
        if (elem == Elem::Frost) { m.frozen = es.freezeTime; m.chill = 0; }
        if (elem == Elem::Venom) { m.poison = es.poisonTime; m.venomMarked = true; }
    }
}

int Monsters::AwakeCount() const
{
    int n = 0;
    for (const Monster& m : m_List)
        if (m.awake)
            n++;
    return n;
}

// ---------------------------------------------------------------- drawing

// Animation frame (column of the monster's atlas row): the idle loop with the sheet's frame
// times, each monster out of step with the others (m.phase), or an attack pose that follows
// the telegraph: 4 wind-up, 5 strike (lunge / charge), 6 and 7 as it recovers, then idle again.
int Monsters::FrameFor(const Monster& m) const
{
    const MonsterArt& art = kMonsterArt[(int)m.type];
    if (m.type == MonsterType::Witch)
        return WitchFrame(m.clip, m.clipT);     // her clip and facing are in m.clip, m.dir
    if (m.type == MonsterType::ChompBomb)
    {
        // idle art only: front 0-3, side 4-7, back 8-11; while the fuse burns the loop runs 3x as
        // fast with the squeezed-shut "> <" face (Squint): front 12-15, side 16-19 (back: no face)
        const bool fuse = m.atk == AtkWindUp;
        const float speed = fuse ? 3.0f : 1.0f;
        const int loop = art.idleMs[0] + art.idleMs[1] + art.idleMs[2] + art.idleMs[3];
        int t = (int)((m_Time * speed + m.phase) * 1000.0f) % std::max(1, loop);
        int f = 0;
        while (f < 3 && t >= art.idleMs[f])
            t -= art.idleMs[f++];
        static const int kBase[2][3] = { { 0, 4, 8 }, { 12, 16, 8 } };
        return (m.frozen > 0.0f ? 0 : f) + kBase[fuse ? 1 : 0][std::min<int>(m.view, 2)];
    }
    float since = -1.0f;                // seconds since the strike ended (recovering)
    if (m.type == MonsterType::Brute)
    {
        if (m.state == BruteWindUp) return 4;
        if (m.state == BruteCharge) return 5;
        if (m.state == BruteRest)   since = kBruteRestTime - m.stateTimer;
    }
    else
    {
        const AttackDef& ad = kAttack[(int)m.type];
        if (m.atk == AtkWindUp) return 4;
        if (m.atk == AtkLunge)  return 5;
        if (m.atk == AtkRecover)
        {
            since = (m.atkMove == 1 ? ad.shotRecover : ad.recover) - m.atkTimer;
            if (m.atkMove == 1 || ad.kind == KindBurst)
            {
                // a shot or burst has no lunge: its strike frame shows for a moment first
                const float strike = art.attackMs[1] * 0.001f;
                if (since < strike) return 5;
                since -= strike;
            }
        }
    }
    if (since >= 0.0f)
    {
        const float a = art.attackMs[2] * 0.001f, b = a + art.attackMs[3] * 0.001f;
        if (since < a) return 6;
        if (since < b) return 7;
    }
    if (m.frozen > 0.0f)
        return 0;                       // frozen solid: holds still
    const int loop = art.idleMs[0] + art.idleMs[1] + art.idleMs[2] + art.idleMs[3];
    int t = (int)((m_Time + m.phase) * 1000.0f) % std::max(1, loop);
    for (int f = 0; f < 4; f++)
    {
        if (t < art.idleMs[f])
            return f;
        t -= art.idleMs[f];
    }
    return 0;
}

// Mirror the art so it faces the way the monster goes: the Lantern Depths art faces right; the
// Chomp Bomb's side view faces left, and its front and back views are never mirrored
bool Monsters::Mirror(const Monster& m)
{
    if (m.type == MonsterType::Witch)
        return false;                   // she has all 8 facings
    if (m.type == MonsterType::ChompBomb)
        return m.view == 1 && !m.faceLeft;
    return m.faceLeft;
}

// Feet height: flyers hover (and bob a little), slimes hop
float Monsters::DrawY(const Monster& m) const
{
    const float hover = kMonsterArt[(int)m.type].hover;
    if (hover > 0.0f)
        return hover + sinf(m_Time * 11.0f + m.phase) * 0.06f;
    if (IsSlimeLike(m.type) && !UseModel(m.type))     // (the 3D slime's walk clip does its own bounce)
    {
        const float hop = std::min(1.0f, sqrtf(m.velX * m.velX + m.velZ * m.velZ) / 4.6f);
        return sinf(hop * XM_PI) * 0.18f;
    }
    return 0.0f;
}

void Monsters::Draw()
{
    Camera* camera = Manager::GetGameObj<Camera>();
    if (!camera || (m_List.empty() && m_Corpses.empty() && m_WarnVerts.empty()))
        return;

    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();

    // The attack warnings first, flat on the floor: unlit, blended, depth-tested but not
    // written, so the sprites drawn next (and walls, the player) cover them
    if (!m_WarnVerts.empty() && m_WarnVB)
    {
        D3D11_MAPPED_SUBRESOURCE mapped;
        if (SUCCEEDED(ctx->Map(m_WarnVB, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
        {
            memcpy(mapped.pData, m_WarnVerts.data(), sizeof(VERTEX_3D) * m_WarnVerts.size());
            ctx->Unmap(m_WarnVB, 0);
            ctx->IASetInputLayout(m_VertexLayout);
            ctx->VSSetShader(m_VertexShader, NULL, 0);
            ctx->PSSetShader(m_PixelShader, NULL, 0);
            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            UINT warnStride = sizeof(VERTEX_3D), warnOffset = 0;
            ctx->IASetVertexBuffers(0, 1, &m_WarnVB, &warnStride, &warnOffset);
            MATERIAL wm{};
            wm.Diffuse = XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f);
            wm.Ambient = XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f);
            wm.TextureEnable = FALSE;
            Renderer::SetMaterial(wm);
            Renderer::SetWorldMatrix(XMMatrixIdentity());
            Renderer::SetATCEnable(false);  // plain alpha blending (the faint fill would be cut out)
            Renderer::SetDepthEnable(false);
            ctx->Draw((UINT)m_WarnVerts.size(), 0);
            Renderer::SetDepthEnable(true);
        }
    }

    ctx->IASetInputLayout(m_LitLayout);         // sprites are lit (M7)
    ctx->VSSetShader(m_LitVS, NULL, 0);
    ctx->PSSetShader(m_LitPS, NULL, 0);
    ctx->PSSetShaderResources(0, 1, &m_Atlas);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);

    // Swap in the point sampler, remember the renderer's one to put back afterwards.
    ID3D11SamplerState* oldSampler = nullptr;
    ctx->PSGetSamplers(0, 1, &oldSampler);
    ctx->PSSetSamplers(0, 1, &m_PointSampler);
    Renderer::SetATCEnable(true);       // transparent pixels are cut out, so depth sorting just works

    // Billboard: copy the camera's rotation so sprites always face it.
    XMMATRIX invView = XMMatrixInverse(nullptr, camera->GetViewMatrix());
    invView.r[3] = XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f);
    // Camera right on the floor: which way a hit tilts a sprite on screen
    const float rightX = XMVectorGetX(invView.r[0]), rightZ = XMVectorGetZ(invView.r[0]);
    static unsigned int s_DrawFrame = 0;
    s_DrawFrame++;
    const bool frozenFrame = HitStopTimer() > 0.0f;

    UINT stride = sizeof(VERTEX_3D);
    UINT offset = 0;
    MATERIAL material{};
    material.Ambient = XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f);
    material.TextureEnable = TRUE;
    material.Emission = XMFLOAT4(0.0f, 0.0f, 0.0f, 1.0f);      // w = 1: camera-facing sprite (upward normal)

    const float alpha = Manager::GetRenderAlpha();
    for (const Monster& m : m_List)
    {
        if (m.fade <= 0.01f)
            continue;                   // fog of war: out of sight (faded out)
        float bx, by, bz;               // where to draw it this frame (Blend.h)
        m.blend.At(m.x, 0.0f, m.z, alpha, bx, by, bz);
        const MonsterArt& art = kMonsterArt[(int)m.type];
        const float y = DrawY(m);
        float squash = 1.0f;
        if (IsSlimeLike(m.type) && !UseModel(m.type))     // the sprite's hop squash (the model bounces itself)
            squash = 1.0f - std::min(1.0f, sqrtf(m.velX * m.velX + m.velZ * m.velZ) / 4.6f) * 0.15f;

        // Brute wind-up: shakes and flickers white as a warning
        const bool windUp = m.type == MonsterType::Brute && m.state == BruteWindUp;
        float shakeX = windUp ? sinf(m_Time * 90.0f) * 0.04f : 0.0f;
        // P2: during hit-stop a monster that was just hit vibrates (the world is frozen, it is not)
        if (frozenFrame && m.flash > 0.0f)
            shakeX += (s_DrawFrame & 1) ? 0.035f : -0.035f;
        // P2 hit squash: wide and short, tilted away from the hit, springing back with a little
        // overshoot (p * cos(...) dips below 0 near the end: a small stretch)
        const float p = m.punch;
        const float punch = p > 0.0f ? p * cosf((1.0f - p) * 2.5f) : 0.0f;
        const float side = m.punchX * rightX + m.punchZ * rightZ;
        float squashX = 1.0f + 0.25f * punch, squashY = 1.0f - 0.2f * punch;
        const float tilt = -side * 0.3f * punch;
        // P3 attack telegraph: crouch and glow red more and more through the wind-up (shivering
        // near the end), then stretch during the lunge
        float warn = 0.0f;
        if (m.type == MonsterType::Witch)
        {
            // the witch: glows red through her Branch strike wind-up (no crouch)
            if (m.state == WitchStrike && !m.cueDone)
                warn = std::min(1.0f, m.clipT / std::max(0.01f, WitchClipTime(WStrike, kWitchAction[WitchStrike].cueFrame)));
        }
        else if (m.type != MonsterType::Brute)
        {
            if (m.atk == AtkWindUp)
                warn = 1.0f - std::max(0.0f, m.atkTimer) / std::max(0.01f, kAttack[(int)m.type].windUp);
            else if (m.atk == AtkLunge)
            {
                squashX *= 0.9f;
                squashY *= 1.12f;
            }
        }
        const bool fuse = m.type == MonsterType::ChompBomb && warn > 0.0f;
        if (m.type == MonsterType::Witch)
            ;                                           // the witch keeps her shape
        else if (fuse)
        {
            squashX *= 1.0f + 0.3f * warn;              // Chomp Bomb: swells up as the fuse burns
            squashY *= 1.0f + 0.15f * warn;
        }
        else
        {
            squashX *= 1.0f + 0.12f * warn;
            squashY *= 1.0f - 0.18f * warn;
        }
        if (warn > 0.6f)
            shakeX += sinf(m_Time * 80.0f) * 0.02f * warn;
        // brute wind-up: white flicker; Chomp Bomb fuse: white and red, faster and faster
        const bool flicker = (windUp && ((int)(m_Time / 0.07f) % 2) == 0) ||
                             (fuse && ((int)(m_Time / (0.2f - 0.15f * warn)) % 2) == 0);

        const float bright = (m.flash > 0.0f || flicker) ? 4.0f : 1.0f;     // hit flash
        material.Diffuse = XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f);
        // Hit flash / brute warning: glow white whatever the lighting (M7: emission, not brightness)
        const float glow = bright > 1.0f ? 1.0f : 0.0f;
        material.Emission = XMFLOAT4(glow, glow, glow, 1.0f);
        // C6 status tints (emission adds the colour; w stays 1 for camera-facing sprites)
        if (bright == 1.0f)
        {
            if (m.frozen > 0.0f)
            {
                material.Diffuse = XMFLOAT4(0.6f, 1.1f, 1.4f, 1.0f);           // frozen #4ab8e0
                material.Emission = XMFLOAT4(0.29f, 0.72f, 0.88f, 1.0f);
            }
            else if (m.burn > 0.0f)
            {
                const bool hot = ((int)(m_Time / 0.08f + m.phase * 3.0f) % 2) == 0;
                material.Emission = hot ? XMFLOAT4(0.60f, 0.23f, 0.0f, 1.0f)  // burning #9a3a00 / #5a1a00
                                        : XMFLOAT4(0.35f, 0.10f, 0.0f, 1.0f);
            }
            else if (m.slow > 0.0f)
                material.Diffuse = XMFLOAT4(0.55f, 1.3f, 1.6f, 1.0f);          // Frost Nova slow: icy tint
            else if (m.chill > 0)
                material.Emission = XMFLOAT4(0.12f, 0.42f, 0.48f, 1.0f);       // chilled #1f6a7a
            else if (m.poison > 0.0f)
                material.Emission = XMFLOAT4(0.16f, 0.29f, 0.06f, 1.0f);       // poisoned #2a4a10
        }
        if (warn > 0.0f && bright == 1.0f)
        {
            // flickers in the last third so the moment to dodge is readable
            const float pulse = (warn > 0.66f && ((int)(m_Time / 0.05f) % 2) == 0) ? 0.6f : 1.0f;
            const float g = warn * pulse;
            material.Emission = XMFLOAT4(std::max(material.Emission.x, 0.95f * g),
                std::max(material.Emission.y, 0.25f * g), std::max(material.Emission.z, 0.12f * g), 1.0f);
        }
        // Fade in / out of sight toward black, like the fog of war around it (w stays 1)
        material.Diffuse.x *= m.fade; material.Diffuse.y *= m.fade; material.Diffuse.z *= m.fade;
        material.Emission.x *= m.fade; material.Emission.y *= m.fade; material.Emission.z *= m.fade;
        Renderer::SetMaterial(material);
        if (!Culling::SphereVisible(bx, y + art.cell * 0.4f, bz, art.cell * 0.75f))
            continue;                   // frustum culling: off screen
        if (UseModel(m.type))
        {
            // a 3D model: drawn after the sprites with the same colour, glow, squash and lean
            m_ModelDraws.push_back(MakeModelDraw(m.type,
                ModelWorld(m.type, bx + shakeX, y, bz, m.yaw, squashX, squash * squashY, tilt, invView),
                material.Diffuse, XMFLOAT3(material.Emission.x, material.Emission.y, material.Emission.z),
                m.mPrev, m.mPrevT, m.mClip, m.mClipT, m.mBlend));
            continue;
        }
        Renderer::SetWorldMatrix(XMMatrixScaling(art.cell * squashX, art.cell * squash * squashY, 1.0f) *
            XMMatrixRotationZ(tilt) * invView * XMMatrixTranslation(bx + shakeX, y, bz));
        BindSprite(m.type, FrameFor(m), Mirror(m), m.clip, m.dir);
        ctx->Draw(4, 0);
    }
    // P5b death dissolve: the sprite loses its pixels in random order, each one glowing in the
    // monster's goo colour just before it goes. Rises a little and leans back as it burns.
    if (!m_Corpses.empty() && m_DissolvePS)
    {
        ctx->PSSetShader(m_DissolvePS, NULL, 0);
        for (const MonsterCorpse& c : m_Corpses)
        {
            const MonsterArt& art = kMonsterArt[(int)c.type];
            if (!Culling::SphereVisible(c.x, c.y + art.cell * 0.4f, c.z, art.cell * 0.75f))
                continue;
            float r, g, b;
            const uint32_t goo = Lighten(GooColor(c.type));
            r = ((goo >> 16) & 0xFF) / 255.0f; g = ((goo >> 8) & 0xFF) / 255.0f; b = (goo & 0xFF) / 255.0f;
            if (UseModel(c.type))
            {
                // a 3D model dies by shrinking away in a spin, white at first, then glowing in
                // its goo colour, its clip running fast
                const float t = c.t, grow = 1.0f - t;
                const float dim = c.fade * (1.0f - 0.5f * t);
                const float flash = 0.8f * c.fade * std::max(0.0f, 1.0f - t * 4.0f);   // the kill flash
                const float e = 1.6f * c.fade * t;                                     // goo glow
                m_ModelDraws.push_back(MakeModelDraw(c.type,
                    ModelWorld(c.type, c.x, c.y + 0.12f * t, c.z, c.yaw + t * t * 9.0f, grow, grow, 0.0f, invView),
                    XMFLOAT4(dim, dim, dim, 1.0f), XMFLOAT3(flash + r * e, flash + g * e, flash + b * e),
                    c.mClip, c.mClipT + t * 1.5f, c.mClip, c.mClipT + t * 1.5f, 1.0f));
                continue;
            }
            const float e = 2.5f * c.fade;          // edge glow, bright enough to bloom
            material.Diffuse = XMFLOAT4(c.fade, c.fade, c.fade, 1.0f);
            material.Emission = XMFLOAT4(0.25f * c.fade * (1.0f - c.t), 0.25f * c.fade * (1.0f - c.t),
                0.25f * c.fade * (1.0f - c.t), 1.0f);   // starts with the white kill flash
            material.Specular = XMFLOAT4(r * e, g * e, b * e, c.t);   // rgb = edge glow, w = how much is gone
            Renderer::SetMaterial(material);
            const float sx = 1.0f + 0.15f * c.t, sy = 1.0f - 0.1f * c.t;
            Renderer::SetWorldMatrix(XMMatrixScaling(art.cell * sx, art.cell * sy, 1.0f) *
                invView * XMMatrixTranslation(c.x, c.y + 0.12f * c.t, c.z));
            const bool witch = c.type == MonsterType::Witch;
            BindSprite(c.type, witch ? WitchFrame(WDie, c.holdT) : c.frame, c.mirror, WDie, c.dir);
            ctx->Draw(4, 0);
        }
        material.Specular = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);
    }
    // the 3D models (and dying ones), then the sprite state back for the HP bars
    if (!m_ModelDraws.empty())
    {
        Renderer::SetATCEnable(false);
        DrawModels(false);
        Renderer::SetATCEnable(true);
        ctx->PSSetShaderResources(0, 1, &m_Atlas);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    }
    // HP bars over hurt monsters (Treasure Map): a brown outline behind, a tan background, a
    // red fill nudged toward the camera. Unlit, so they stay readable in the dark.
    ctx->IASetInputLayout(m_VertexLayout);
    ctx->VSSetShader(m_VertexShader, NULL, 0);
    ctx->PSSetShader(m_PixelShader, NULL, 0);
    material.TextureEnable = FALSE;
    material.Emission = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);
    for (const Monster& m : m_List)
    {
        if (m.hp >= m.maxHp || m.type == MonsterType::Witch)
            continue;                   // (the witch has the boss bar at the top of the screen)
        if (m.fade < 0.3f)
            continue;                   // no HP bars for monsters out of sight
        float bx, by, bz;
        m.blend.At(m.x, 0.0f, m.z, alpha, bx, by, bz);
        const MonsterArt& art = kMonsterArt[(int)m.type];
        const float barY = art.hover + art.cell * art.originY / kArtCell + 0.05f;   // just over the top of the cell
        if (!Culling::SphereVisible(bx, barY, bz, 0.4f))
            continue;                   // frustum culling
        const float w = 0.6f, h = 0.09f, border = 0.02f;
        const float f = std::max(0.0f, m.hp / m.maxHp);
        ctx->IASetVertexBuffers(0, 1, &m_BarVB, &stride, &offset);

        // the outline: a slightly bigger brown quad pushed a little away from the camera
        material.Diffuse = XMFLOAT4(0.42f * m.fade, 0.24f * m.fade, 0.09f * m.fade, 1.0f);
        Renderer::SetMaterial(material);
        Renderer::SetWorldMatrix(XMMatrixScaling(w + border * 2.0f, h + border * 2.0f, 1.0f) *
            XMMatrixTranslation(0.0f, -border, 0.01f) * invView * XMMatrixTranslation(bx, barY, bz));
        ctx->Draw(4, 0);

        material.Diffuse = XMFLOAT4(0.85f * m.fade, 0.75f * m.fade, 0.53f * m.fade, 1.0f);    // tan
        Renderer::SetMaterial(material);
        Renderer::SetWorldMatrix(XMMatrixScaling(w, h, 1.0f) *
            invView * XMMatrixTranslation(bx, barY, bz));
        ctx->Draw(4, 0);

        material.Diffuse = XMFLOAT4(0.69f * m.fade, 0.165f * m.fade, 0.10f * m.fade, 1.0f);  // the HUD's HP red
        Renderer::SetMaterial(material);
        Renderer::SetWorldMatrix(XMMatrixScaling(w * f, h, 1.0f) *
            XMMatrixTranslation(-(1.0f - f) * w * 0.5f, 0.0f, -0.01f) *
            invView * XMMatrixTranslation(bx, barY, bz));
        ctx->Draw(4, 0);
    }

    Renderer::SetATCEnable(false);
    ctx->PSSetSamplers(0, 1, &oldSampler);
    if (oldSampler)
        oldSampler->Release();          // PSGetSamplers added a reference
}

// Shadow pass (M8): monsters as alpha-tested quads, so their silhouettes
// cast shadows. They face the camera (last frame's view), exactly as they are drawn.
void Monsters::DrawShadow()
{
    Camera* camera = Manager::GetGameObj<Camera>();
    if (!camera || m_List.empty())
        return;

    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ctx->IASetInputLayout(m_LitLayout);
    ctx->VSSetShader(m_LitVS, NULL, 0);
    ctx->PSSetShader(m_ShadowPS, NULL, 0);
    ctx->PSSetShaderResources(0, 1, &m_Atlas);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);

    ID3D11SamplerState* oldSampler = nullptr;
    ctx->PSGetSamplers(0, 1, &oldSampler);
    ctx->PSSetSamplers(0, 1, &m_PointSampler);

    XMMATRIX invView = XMMatrixInverse(nullptr, camera->GetViewMatrix());
    invView.r[3] = XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f);

    for (const Monster& m : m_List)
    {
        if (m.fade < 0.5f)
            continue;                   // hidden monsters must not give themselves away by their shadow
        float bx, by, bz;
        m.blend.At(m.x, 0.0f, m.z, Manager::GetRenderAlpha(), bx, by, bz);
        const MonsterArt& art = kMonsterArt[(int)m.type];
        const float y = DrawY(m);
        if (!Culling::SphereVisible(bx, y + art.cell * 0.4f, bz, art.cell * 0.75f))
            continue;                   // outside this shadow camera (moon box or lamp cube face)
        if (UseModel(m.type))
        {
            // a 3D model casts its own shadow (drawn below)
            m_ModelDraws.push_back(MakeModelDraw(m.type, ModelWorld(m.type, bx, y, bz, m.yaw, 1.0f, 1.0f, 0.0f, invView),
                XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f), XMFLOAT3(0.0f, 0.0f, 0.0f), m.mPrev, m.mPrevT, m.mClip, m.mClipT,
                m.mBlend));
            continue;
        }
        Renderer::SetWorldMatrix(XMMatrixScaling(art.cell, art.cell, 1.0f) *
            invView * XMMatrixTranslation(bx, y, bz));
        BindSprite(m.type, FrameFor(m), Mirror(m), m.clip, m.dir);
        ctx->Draw(4, 0);
    }
    DrawModels(true);                   // depth only

    ctx->PSSetSamplers(0, 1, &oldSampler);
    if (oldSampler)
        oldSampler->Release();
}
