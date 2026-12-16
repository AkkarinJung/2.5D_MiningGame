#pragma once
// Crafting (C3): the craft menu. C opens it (only when no prompt or card pick is open) and
// pauses the game; C or Esc closes it. Three groups: Gear (pickaxe, armor and lamp, one tier
// at a time), Items (potion, bomb, torch, which go into the bag) and Upgrades. A row is enabled
// only when the bag holds the cost and, for items, has room for the result.
// C5: a Weapons group lists the weapons the class may hold (Craft, then Equip).
// Drawn with Dear ImGui until the pixel-art UI.

#include "GameObject.h"
#include "MaterialData.h"

class Player;

class Crafting : public GameObject
{
public:
    struct Settings
    {
        bool freeCrafting = false;          // debug: ignore costs (F1 -> Crafting)
        bool ignoreClassLock = false;       // debug: any class may craft and hold any weapon (F1 -> Weapons, never saved)
    };

private:
    char  m_Message[64] = {};               // "Crafted X!" at the top of the menu
    float m_MessageTimer = 0.0f;
    bool  m_MenuShown = false;              // the window was drawn last update (opens on the Craft tab)

    bool CanAfford(const Player& player, const Cost& cost) const;
    void Pay(Player& player, const Cost& cost);
    void Crafted(Player& player, const char* name);
    void DrawMenu(Player& player);         // the window (named so it never hides GameObject::Draw)

    // One recipe row: name, description, cost chips, a button. Returns true when pressed.
    // action is the button text when the row is enabled (default "Craft"); icon a Deepvein_UI
    // icon id drawn before the name (UiTheme::GameIcon).
    bool Row(Player& player, const char* id, const char* name, const char* description,
             const Cost& cost, const char* blocked, const char* action = nullptr, const char* icon = nullptr);
    void WeaponRows(Player& player);
    void CardList();                        // the Cards tab: every card you own

public:
    void Init() override;
    void Uninit() override;
    void Update() override;

    static Settings& GetSettings();
};
