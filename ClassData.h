#pragma once
// ClassData.h: the four playable classes as a data table (values from the Deepvein prototype) plus the class chosen for the current run.
// C5: attack speed, reach, arc and bolts moved to the weapon (WeaponData.h). Each class starts
// holding its class weapon; the class still decides HP, speed, base attack, skill and trait.

#include <cstdint>

enum class PlayerClass : uint8_t { Warrior, Miner, Mage, Rogue, Count };

struct ClassDef
{
    const char* name;
    const char* description;
    int   hp;
    float speed;            // tiles per second
    float attack;
    float mining;           // starting mining power (C5: the held weapon multiplies it)
    const char* skillName;
    const char* skillDescription;
    float skillCooldown;    // seconds (skills arrive in the next step)
    const char* trait;
    float invincibility;    // seconds after being hit
    float crit;             // starting crit chance (0..1)
    int   cardChoices;      // cards offered per level-up
    int   extraOre;         // C2: extra pieces of metal from every ore block (Miner trait)
    // the class select cards: a two-word role, a note on the skill, the trait in short (the full
    // texts above show when the card is pointed at)
    const char* role;
    const char* skillShort;
    const char* traitShort;
};

static const int kClassCount = (int)PlayerClass::Count;

static const ClassDef kClass[kClassCount] =
{
    { "Warrior", "Sweeps a wide arc with a sword. Tough enough to fight head-on.",
      30, 4.2f, 4.0f, 2.0f,
      "Whirlwind", "Spin and slash everything around you, blocks included.", 4.0f,
      "Longer invincibility after a hit", 1.0f, 0.0f, 3, 0,
      "Tough fighter", "Spin attack", "Longer invincibility" },

    { "Miner", "A pickaxe pro. Blocks crumble in a couple of swings.",
      24, 4.0f, 3.0f, 5.0f,
      "Dynamite", "Throw a bomb that blasts monsters and blocks alike.", 5.0f,
      "+1 ore from every block", 0.6f, 0.0f, 3, 1,
      "Fast digger", "Throw a bomb", "+1 ore per block" },

    { "Mage", "Fires magic bolts from range. Fragile, but rarely in reach.",
      16, 4.2f, 4.0f, 2.0f,
      "Frost Nova", "Damage nearby monsters and freeze them to a crawl.", 6.0f,
      "Ranged attacks", 0.6f, 0.0f, 3, 0,
      "Ranged caster", "Freeze nearby", "Attacks from range" },

    { "Rogue", "Rapid dagger strikes. Fast on foot and crits often.",
      18, 5.6f, 2.0f, 2.0f,
      "Shadow Dash", "Dash while invincible, cutting everything in your path.", 2.5f,
      "+15% crit chance", 0.6f, 0.15f, 3, 0,
      "Quick striker", "Invincible dash", "+15% crit" },
};

// The class picked on the class select screen; read by Player::Init.
inline PlayerClass& SelectedClass()
{
    static PlayerClass selected = PlayerClass::Miner;
    return selected;
}