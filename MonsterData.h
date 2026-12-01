#pragma once
// MonsterData.h: monster types as a data table (stats and 8x8 pixel-art sprites
// from the Deepvein prototype). Behaviour lives in Monsters.cpp; numbers live here.
// C6: every monster has a weak and a resisted element; Ember Slime and Frost Bat join
// from floor 2 (they reuse the slime hop and the bat zigzag).

#include <cstdint>
#include "MaterialData.h"    // DropDef, MatId (monster drop tables)
#include "ElementData.h"     // Elem (weaknesses)

enum class MonsterType : uint8_t { Slime, Bat, Goblin, Brute, EmberSlime, FrostBat, Count };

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
    float height;       // sprite height in tiles
    float knockback;    // multiplier on knockback taken (the brute shrugs off 2/3)
    int   xp;           // C4: base XP per kill, x (1 + 0.15 per floor below the first)
    int   cardTier;     // C4: rarity row for the level-up pick it causes (0 common .. 2 rare)
    Elem  weak;         // C6: takes 1.5x from this element (None = no weakness)
    Elem  resist;       // C6: takes 0.4x from this element (None = resists nothing)
    SpriteDef sprite;
};

static const int kMonsterTypeCount = (int)MonsterType::Count;

static const MonsterDef kMonster[kMonsterTypeCount] =
{
    { "Cave Slime", 8.0f, 2, 1.0f, 6.0f, 0.32f, 0.80f, 1.0f, 3, 0, Elem::Shock, Elem::Venom,
      { { "........", "........", "..pppp..", ".pwpppp.", ".peppep.", "pppppppp", "pppppppp", ".pppppp." },
        { { 'p', 0x9a6be0 },{ 'w', 0xd6c2ff },{ 'e', 0x1a1024 },{ 0, 0 } } } },

    { "Gloom Bat", 4.0f, 1, 3.3f, 8.0f, 0.25f, 0.75f, 1.0f, 2, 0, Elem::Fire, Elem::None,
      { { "........", "........", "r.r..r.r", "rrrrrrrr", "rryrryrr", ".rrrrrr.", "r..rr..r", "........" },
        { { 'r', 0xc25a5a },{ 'y', 0xffd166 },{ 0, 0 },{ 0, 0 } } } },

    { "Goblin", 12.0f, 3, 2.7f, 9.0f, 0.30f, 1.00f, 1.0f, 6, 1, Elem::Shock, Elem::None,
      { { "..g..g..", "..gggg..", ".grggrg.", "..gggg..", ".tttttt.", "g.tttt.g", "..tttt..", "..t..t.." },
        { { 'g', 0x7d8c3a },{ 'r', 0xff5a4a },{ 't', 0x6a4a2e },{ 0, 0 } } } },

    { "Stone Brute", 32.0f, 5, 1.3f, 7.0f, 0.44f, 1.50f, 1.0f / 3.0f, 15, 2, Elem::Frost, Elem::Venom,
      { { "..oooo..", ".oooooo.", ".okooko.", ".owwwwo.", "oooooooo", "otttttto", ".tt..tt.", "oo....oo" },
        { { 'o', 0x8d8f99 },{ 'k', 0x1a1414 },{ 't', 0x5b4636 },{ 'w', 0xe8e0d0 } } } },

    // C6: a recoloured slime (orange) and bat (ice blue)
    { "Ember Slime", 10.0f, 3, 1.1f, 6.0f, 0.32f, 0.80f, 1.0f, 4, 1, Elem::Frost, Elem::Fire,
      { { "........", "........", "..pppp..", ".pwpppp.", ".peppep.", "pppppppp", "pppppppp", ".pppppp." },
        { { 'p', 0xe0603a },{ 'w', 0xffd08a },{ 'e', 0x2a0e06 },{ 0, 0 } } } },

    { "Frost Bat", 6.0f, 2, 3.5f, 8.0f, 0.25f, 0.75f, 1.0f, 3, 1, Elem::Fire, Elem::Frost,
      { { "........", "........", "r.r..r.r", "rrrrrrrr", "rryrryrr", ".rrrrrr.", "r..rr..r", "........" },
        { { 'r', 0x6fc8e0 },{ 'y', 0xe8f8ff },{ 0, 0 },{ 0, 0 } } } },
};

// C6: monsters that move and draw like a slime (hop) or a bat (zigzag, flying)
inline bool IsSlimeLike(MonsterType t) { return t == MonsterType::Slime || t == MonsterType::EmberSlime; }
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
};
