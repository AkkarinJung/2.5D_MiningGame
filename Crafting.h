#pragma once
// Crafting (C3): the craft menu. C opens it (only when no prompt or card pick is open) and
// pauses the game; C or Esc closes it. Three groups: Gear (pickaxe, armor and lamp, one tier
// at a time), Items (potion, bomb, torch, which go into the bag) and Upgrades. A row is enabled
// only when the bag holds the cost and, for items, has room for the result.
// The Weapons group arrives with C5. Drawn with Dear ImGui until the pixel-art UI.

#include "GameObject.h"
#include "MaterialData.h"

class Player;

class Crafting : public GameObject
{
public:
    struct Settings
    {
        bool freeCrafting = false;          // debug: ignore costs (F1 -> Crafting)
    };

private:
    char  m_Message[64] = {};               // "Crafted X!" at the top of the menu
    float m_MessageTimer = 0.0f;

    bool CanAfford(const Player& player, const Cost& cost) const;
    void Pay(Player& player, const Cost& cost);
    void Crafted(Player& player, const char* name);
    void Draw(Player& player);

    // One recipe row: name, description, cost chips, a button. Returns true when crafted.
    bool Row(Player& player, const char* id, const char* name, const char* description,
             const Cost& cost, const char* blocked);

public:
    void Init() override;
    void Uninit() override;
    void Update() override;

    static Settings& GetSettings();
};
