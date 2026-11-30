#pragma once
// Gameplay code reads these rows; adding or tuning an ore never means touching if-statements.
// C2: ore no longer gives mining XP. Breaking it drops its metal (and stone) as pickups, and
// only a pickaxe of the ore's tier or better can damage it (CraftData.h: PickCanMine).

struct OreDef
{
    const char* name;
    float r, g, b;          // block tint
    float baseHp;           // block HP = baseHp + floor * (2 + grade)
    int   cardWeights[3];   // common / rare / epic odds rows for level-up picks (monster card tiers use rows 0-2)
    int   dropMin, dropMax; // C2: pieces of its metal dropped when broken (MaterialData.h: kOreMaterial)
};

static const int kOreCount = 4;

static const OreDef kOre[kOreCount] =
{
    { "Copper Ore",  0.91f, 0.57f, 0.35f,  8.0f, { 72, 25,  3 }, 2, 3 },
    { "Silver Ore",  0.81f, 0.84f, 0.88f, 12.0f, { 42, 46, 12 }, 2, 3 },
    { "Gold Ore",    1.00f, 0.79f, 0.29f, 17.0f, { 16, 52, 32 }, 2, 2 },
    { "Crystal",     0.44f, 0.86f, 0.92f, 22.0f, {  3, 40, 57 }, 1, 2 },
};

// Every broken ore block also drops 1-2 stone
static const int kStoneDropMin = 1, kStoneDropMax = 2;

// Ore colour as 0xRRGGBB (debris, pickaxe labels)
inline unsigned int OreRgb(int grade)
{
    const OreDef& o = kOre[grade];
    return ((unsigned int)(o.r * 255.0f) << 16) | ((unsigned int)(o.g * 255.0f) << 8) | (unsigned int)(o.b * 255.0f);
}
