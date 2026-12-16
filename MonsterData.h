#pragma once
// MonsterData.h: monster types as a data table (stats, plus which Lantern Depths sprite each
// one is drawn with). Behaviour lives in Monsters.cpp; numbers live here.
// C6: every monster has a weak and a resisted element; Ember Slime and Frost Bat join
// from floor 2 (they reuse the slime hop and the bat zigzag).
// Six more (after the witch, so her number stays): Rust Beetle and Lockjaw from floor 2, Wick
// Wisp from 3, Ragbound from 4, Sporecap and Tangle Spider on forest floors 3 and 4. They reuse
// the walk (goblin), the hop (Lockjaw) and the zigzag float (the wisp and the book).

#include <cstdint>
#include "MaterialData.h"    // DropDef, MatId (monster drop tables)
#include "ElementData.h"     // Elem (weaknesses)

enum class MonsterType : uint8_t
{
    Slime, Bat, Goblin, Brute, EmberSlime, FrostBat, ChompBomb, Witch,
    RustBeetle, Lockjaw, WickWisp, Sporecap, TangleSpider, Ragbound,
    Count
};

struct PaletteEntry
{
    char     key;
    uint32_t rgb;       // 0xRRGGBB
};

struct SpriteDef
{
    const char* rows[8];        // '.' = transparent, other letters look up the palette
    PaletteEntry palette[4];
};

struct MonsterDef
{
    const char* name;
    float hp;           // at floor 1; x (1 + 0.22 per floor)
    int   attack;       // at floor 1; +1 every 2 floors
    float speed;        // tiles per second
    float sight;        // wakes when the player is this close and in line of sight
    float radius;       // collision half-width / circle radius
    float height;       // body height in tiles (bolt hit box, "!" and damage number height)
    float knockback;    // multiplier on knockback taken (the brute shrugs off 2/3)
    int   xp;           // C4: base XP per kill, x (1 + 0.15 per floor below the first)
    int   cardTier;     // C4: rarity row for the level-up pick it causes (0 common .. 2 rare)
    Elem  weak;         // C6: takes 1.5x from this element (None = no weakness)
    Elem  resist;       // C6: takes 0.4x from this element (None = resists nothing)
};

static const int kMonsterTypeCount = (int)MonsterType::Count;

static const MonsterDef kMonster[kMonsterTypeCount] =
{
    { "Cave Slime", 8.0f, 2, 1.0f, 6.0f, 0.32f, 0.80f, 1.0f, 3, 0, Elem::Shock, Elem::Venom },

    { "Gloom Bat", 4.0f, 1, 3.3f, 8.0f, 0.25f, 0.75f, 1.0f, 2, 0, Elem::Fire, Elem::None },

    { "Goblin", 12.0f, 3, 2.7f, 9.0f, 0.30f, 1.00f, 1.0f, 6, 1, Elem::Shock, Elem::None },

    { "Stone Brute", 32.0f, 5, 1.3f, 7.0f, 0.44f, 1.50f, 1.0f / 3.0f, 15, 2, Elem::Frost, Elem::Venom },

    // C6: a recoloured slime (orange) and bat (ice blue), see kMonsterArt
    { "Ember Slime", 10.0f, 3, 1.1f, 6.0f, 0.32f, 0.80f, 1.0f, 4, 1, Elem::Frost, Elem::Fire },

    { "Frost Bat", 6.0f, 2, 3.5f, 8.0f, 0.25f, 0.75f, 1.0f, 3, 1, Elem::Fire, Elem::Frost },

    // Forest floors 3 and 4: walks up to the player, lights its fuse (0.9 s) and explodes.
    // attack = the blast's damage to the player (other monsters in it take twice that)
    { "Chomp Bomb", 6.0f, 5, 2.4f, 7.0f, 0.28f, 0.75f, 1.0f, 4, 1, Elem::Fire, Elem::Venom },

    // The floor 5 boss (forest arena only, never in the random mix): about 410 HP and 6 damage per
    // hit there. Her moves and their numbers are in Monsters.cpp (kWitch...) and the docs.
    { "Gloamleaf Witch", 220.0f, 4, 1.6f, 12.0f, 0.40f, 1.40f, 0.15f, 60, 2, Elem::Fire, Elem::Venom },

    // Floor 2 on: a slow, heavy walker that shrugs off half the knockback
    { "Rust Beetle", 20.0f, 3, 1.6f, 7.0f, 0.36f, 0.90f, 0.5f, 9, 1, Elem::Shock, Elem::Venom },

    // Floor 2 on: a hopping chest (moves like a slime, speed unused) with a hard bite
    { "Lockjaw", 14.0f, 4, 1.0f, 6.0f, 0.32f, 0.80f, 1.0f, 7, 1, Elem::Fire, Elem::None },

    // Floor 3 on: a floating flame (the bat zigzag, slower)
    { "Wick Wisp", 7.0f, 3, 2.4f, 8.0f, 0.25f, 0.90f, 1.0f, 4, 1, Elem::Frost, Elem::Fire },

    // Forest floors 3 and 4: a slow mushroom walker
    { "Sporecap", 16.0f, 3, 1.2f, 7.0f, 0.32f, 0.90f, 1.0f, 7, 1, Elem::Fire, Elem::Venom },

    // Forest floors 3 and 4: a fast walker
    { "Tangle Spider", 9.0f, 3, 3.0f, 9.0f, 0.32f, 0.70f, 1.0f, 5, 1, Elem::Fire, Elem::Venom },

    // Floor 4 on: a floating book (the zigzag, slower still)
    { "Ragbound", 12.0f, 4, 1.8f, 9.0f, 0.28f, 0.80f, 1.0f, 7, 1, Elem::Fire, Elem::Shock },
};

// Monster art, 32x32 cells.
// Sheet 0: asset\Monster\Lantern Depths\dungeon-atlas.png (Lantern Depths by derozedev), one
// row per creature: columns 0-3 idle (looping), 4-7 attack (once; column 5 is the strike),
// standing on the point (16, 28).
// Sheet 2: the Gloamleaf Witch (by watsubara) has her own texture, built in Monsters::Init from
// asset\Monster\gloamleaf-witch-32x32\sheets\*.png (8 facings, standing on (16, 29)).
// Sheet 1: asset\Monster\chomp_idle.png (Chom Bombs by chiecola): 4 idle frames each looking
// front, side (facing left) and back, one row each, standing on (16, 30); its baked-in shadow
// (half-transparent pixels) is dropped, the game draws real shadows.
// When they load, Monsters builds its own atlas with one row per monster type, copied from
// srcRow (recoloured where recolour says so); the Chomp Bomb's back view goes in one extra row.
static const int kArtCell = 32;             // pixels per cell
static const int kArtSheetRows = 10;        // rows in the PNG
static const int kArtFrames = 8;            // 4 idle + 4 attack

// Recolour: pixels whose hue lies in from..to (degrees) turn by shift and get their saturation
// and brightness scaled. Dark outlines and pale highlights keep their colour. shift 0 = unused.
struct HueBand
{
    float from, to;
    float shift, satMul, valMul;
};

struct MonsterArt
{
    int      sheet;         // 0 Lantern Depths, 1 Chom Bombs, 2 the witch's own texture
    int      originY;       // feet line inside a cell (x is centred: 16)
    int      srcRow;        // row in the PNG: 0 Brine Slime, 1 Gutter Bat, 2 Wick Wisp, 3 Sporecap,
                            // 4 Lockjaw, 5 Bellbone, 6 Grout Golem, 7 Tangle Spider, 8 Ragbound, 9 Rust Beetle
    HueBand  recolour[2];   // at load; the first band that holds a pixel's hue applies
    float    cell;          // size of one 32x32 cell in tiles
    float    hover;         // feet height above the floor (flyers)
    uint32_t goo;           // splat / dissolve colour 0xRRGGBB
    uint16_t idleMs[4];     // frame times from dungeon-atlas.json
    uint16_t attackMs[4];
};

static const MonsterArt kMonsterArt[kMonsterTypeCount] =
{
    { 0, 28, 0, {}, 1.00f, 0.00f, 0x4bb69b, { 170, 130, 130, 160 }, { 160, 65, 100, 160 } },     // Cave Slime: Brine Slime
    { 0, 28, 1, {}, 0.85f, 0.38f, 0xa66892, { 100,  85,  80,  95 }, { 125, 80, 105, 115 } },     // Gloom Bat: Gutter Bat
    { 0, 28, 5, {}, 1.20f, 0.00f, 0xcfba9c, { 180, 145, 120, 145 }, { 160, 65, 110, 175 } },     // Goblin: Bellbone
    { 0, 28, 6, {}, 1.80f, 0.00f, 0x829a8a, { 210, 140, 150, 200 }, { 220, 65, 145, 180 } },     // Stone Brute: Grout Golem
    { 0, 28, 0, { { 0.0f, 360.0f, -148.0f, 1.30f, 1.35f } },                                     // Ember Slime: Brine Slime, orange
      1.00f, 0.00f, 0xf0703a, { 170, 130, 130, 160 }, { 160, 65, 100, 160 } },
    { 0, 28, 1, { { 0.0f, 360.0f, -110.0f, 0.85f, 1.45f } },                                     // Frost Bat: Gutter Bat, ice blue
      0.85f, 0.38f, 0x8cc8e8, { 100,  85,  80,  95 }, { 125, 80, 105, 115 } },
    { 1, 30, 0, { { 20.0f, 65.0f, 48.0f, 0.75f, 0.97f }, { 65.0f, 160.0f, 100.0f, 1.0f, 0.95f } }, // Chomp Bomb: mint body,
      1.00f, 0.00f, 0xb8e0a0, { 150, 150, 150, 150 }, { 150, 150, 150, 150 } },                  // teal-blue leaves
    { 2, 29, 0, {}, 1.70f, 0.00f, 0xe0c060, {}, {} },                                            // Gloamleaf Witch (own clips)
    { 0, 28, 9, {}, 1.10f, 0.00f, 0xb0603a, { 130, 100, 120, 140 }, { 165, 65, 110, 155 } },     // Rust Beetle
    { 0, 28, 4, {}, 1.00f, 0.00f, 0xc89850, { 210, 140, 120, 145 }, { 175, 65,  95, 150 } },     // Lockjaw
    { 0, 28, 2, {}, 1.00f, 0.15f, 0xffa040, { 165, 115, 150, 135 }, { 175, 70, 110, 150 } },     // Wick Wisp (floats)
    { 0, 28, 3, {}, 1.00f, 0.00f, 0xd06a5a, { 180, 120, 145, 140 }, { 185, 75, 145, 145 } },     // Sporecap
    { 0, 28, 7, {}, 1.10f, 0.00f, 0x8a7ab0, { 125, 100, 100, 120 }, { 130, 65, 100, 145 } },     // Tangle Spider
    { 0, 28, 8, {}, 1.00f, 0.15f, 0x6a5a8a, { 155, 125, 135, 145 }, { 170, 75, 105, 145 } },     // Ragbound (floats)
};

// C6: monsters that move and draw like a slime (hop) or a bat (zigzag, flying)
inline bool IsSlimeLike(MonsterType t)
{
    return t == MonsterType::Slime || t == MonsterType::EmberSlime || t == MonsterType::Lockjaw;
}
inline bool IsBatLike(MonsterType t)   { return t == MonsterType::Bat || t == MonsterType::FrostBat; }

// Red potion lying on the floor: heals 40% of max HP.
static const SpriteDef kPotionSprite =
{
    { "........", "...kk...", "...gg...", "..rrrr..", ".rrwrrr.", ".rrrrrr.", ".rrrrrr.", "..rrrr.." },
    { { 'g', 0xcfd8dc },{ 'r', 0xd0554f },{ 'w', 0xffb3a8 },{ 'k', 0x6a4a2e } }
};

// C4: combat XP needed to go from this level to the next (the old mining curve)
inline int XpToNextLevel(int level) { return 8 + 7 * (level - 1); }

// C4: XP a kill gives on this floor: round(base x (1 + 0.15 x (floor - 1)))
inline int KillXp(int baseXp, int floor)
{
    const float scale = 1.0f + 0.15f * (float)((floor > 1 ? floor : 1) - 1);
    return (int)(baseXp * scale + 0.5f);
}

// Monster drops: materials for crafting, rolled separately on every kill and spawned as
// pickups. No chance is higher than 70% (design rule), so even common drops can miss.
static const float kMaxDropChance = 0.70f;
static const float kPotionDropChance = 0.06f;      // every monster, on top of its own table

struct MonsterDrops
{
    DropDef drop[3];
    int     count;
};

static const MonsterDrops kMonsterDrops[kMonsterTypeCount] =
{
    { { { MatId::Gel,  1, 2, 0.70f } }, 1 },                                // Cave Slime
    { { { MatId::Fang, 1, 1, 0.70f } }, 1 },                                // Gloom Bat
    { { { MatId::Fang, 1, 2, 0.70f }, { MatId::Gel,   1, 1, 0.30f } }, 2 }, // Goblin
    { { { MatId::Core, 1, 1, 0.70f }, { MatId::Stone, 2, 3, 0.70f } }, 2 }, // Stone Brute
    { { { MatId::Gel,  1, 2, 0.70f }, { MatId::Core,  1, 1, 0.15f } }, 2 }, // Ember Slime
    { { { MatId::Fang, 1, 1, 0.70f }, { MatId::Crystal, 1, 1, 0.15f } }, 2 }, // Frost Bat
    { { { MatId::Gel,  1, 1, 0.70f } }, 1 },                                // Chomp Bomb (killed before it blows)
    { { { MatId::Core, 2, 3, 0.70f }, { MatId::Crystal, 1, 2, 0.70f } }, 2 }, // Gloamleaf Witch
    { { { MatId::Stone, 1, 2, 0.70f }, { MatId::Core, 1, 1, 0.15f } }, 2 },  // Rust Beetle
    { { { MatId::Fang, 1, 1, 0.70f }, { MatId::Gold, 1, 1, 0.40f } }, 2 },   // Lockjaw
    { { { MatId::Crystal, 1, 1, 0.30f } }, 1 },                             // Wick Wisp
    { { { MatId::Gel,  1, 2, 0.70f } }, 1 },                                // Sporecap
    { { { MatId::Fang, 1, 2, 0.70f } }, 1 },                                // Tangle Spider
    { { { MatId::Crystal, 1, 1, 0.70f }, { MatId::Core, 1, 1, 0.15f } }, 2 }, // Ragbound
};
