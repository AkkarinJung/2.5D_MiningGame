// Crafting.cpp
// The craft menu window (left: bag grid with a drop button per slot, then what is equipped;
// right: the recipe groups) and the crafting rules. Recipes and numbers live in CraftData.h.

#include "main.h"
#include "renderer.h"
#include "manager.h"
#include "input.h"
#include "Crafting.h"
#include "CraftData.h"
#include "Player.h"
#include "GameState.h"
#include "Juice.h"
#include "Lighting.h"
#include "DebugUI.h"
#include "Text.h"
#include "OreData.h"
#include "OptionsMenu.h"
#include <algorithm>
#include "WeaponData.h"
#include "ElementData.h"
#include <cstdio>

#include "imgui/imgui.h"

namespace
{
    Crafting::Settings g_Settings;

    const ImVec4 kGold(0.88f, 0.66f, 0.23f, 1.0f);
    const ImVec4 kDim(0.61f, 0.55f, 0.48f, 1.0f);
    const ImVec4 kShort(0.90f, 0.40f, 0.36f, 1.0f);
    const ImVec4 kOk(0.73f, 0.88f, 0.48f, 1.0f);
    const Cost kNoCost = { {}, 0 };         // maxed rows show no cost chips

    ImVec4 Rgb(uint32_t c)
    {
        return ImVec4(((c >> 16) & 0xFF) / 255.0f, ((c >> 8) & 0xFF) / 255.0f, (c & 0xFF) / 255.0f, 1.0f);
    }

    ImVec4 MatColor(MatId id) { return Rgb(kMat[(int)id].color); }
}

Crafting::Settings& Crafting::GetSettings() { return g_Settings; }

void Crafting::Init()
{
    m_Layer = 4;
    CraftMenuOpen() = false;
}

void Crafting::Uninit()
{
    CraftMenuOpen() = false;
    GameObject::Uninit();
}

void Crafting::Update()
{
    Player* player = Manager::GetGameObj<Player>();
    if (!player)
        return;
    const float dt = 1.0f / 60.0f;
    if (m_MessageTimer > 0.0f)
        m_MessageTimer -= dt;

    if (CraftMenuOpen())
    {
        // C, Esc or the controller's B closes; dying (cannot happen while paused) or a prompt also closes it
        if (Input::GetKeyTrigger('C') || Input::GetKeyTrigger(VK_ESCAPE) || Input::PadTrigger(Input::PadB) ||
            player->IsDead() || PromptOpen())
        {
            CraftMenuOpen() = false;
            return;
        }
        DrawMenu(*player);
        return;
    }

    // Opens only when nothing else is: no card pick, no prompt, not dead
    if (Input::GetKeyTrigger('C') && !CardPickOpen() && !PromptOpen() && !OptionsOpen() && !player->IsDead())
    {
        CraftMenuOpen() = true;
        m_MessageTimer = 0.0f;
    }
}

// ---------------------------------------------------------------- rules

bool Crafting::CanAfford(const Player& player, const Cost& cost) const
{
    return g_Settings.freeCrafting || player.GetBag().CanPay(cost);
}

void Crafting::Pay(Player& player, const Cost& cost)
{
    if (!g_Settings.freeCrafting)
        player.GetBag().Pay(cost);
}

void Crafting::Crafted(Player& player, const char* name)
{
    snprintf(m_Message, sizeof(m_Message), Tr("Crafted %s!"), Tr(name));
    m_MessageTimer = 2.0f;
    DebugUI::Log("Crafted %s.", Tr(name));
    CurrentRun().itemsCrafted++;

    // A small burst at the player (like the level-up one)
    const Vector3 p = player.GetPosition();
    Juice::Debris(p.x, 0.4f, p.z, 0xffd36b, 14, 0.9f);
    Lighting::Flash(p.x, 1.2f, p.z, 4.0f, 0xffd36b, 2.0f);
}

// ---------------------------------------------------------------- window

bool Crafting::Row(Player& player, const char* id, const char* name, const char* description,
                   const Cost& cost, const char* blocked, const char* action)
{
    const Inventory& bag = player.GetBag();
    ImGui::PushID(id);
    ImGui::TextColored(kGold, "%s", Tr(name));
    ImGui::SameLine();
    ImGui::TextColored(kDim, "%s", Tr(description));

    // Cost chips: have / need, red when short
    for (int k = 0; k < cost.count; k++)
    {
        const CostItem& c = cost.item[k];
        const int have = bag.Count(c.id);
        if (k > 0)
            ImGui::SameLine(0.0f, 14.0f);
        ImGui::TextColored(MatColor(c.id), "%s", Tr(kMat[(int)c.id].name));
        ImGui::SameLine(0.0f, 4.0f);
        ImGui::TextColored(have >= c.n || g_Settings.freeCrafting ? kOk : kShort, "%d/%d", have, c.n);
    }

    // The button: Craft, or why not
    const bool affordable = CanAfford(player, cost);
    const char* label = blocked ? blocked : (affordable ? (action ? action : Tr("Craft")) : Tr("Need more"));
    const bool enabled = !blocked && affordable;
    ImGui::SameLine();
    const float avail = ImGui::GetContentRegionAvail().x;
    if (avail > 120.0f)
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + avail - 120.0f);     // right-aligned button
    ImGui::BeginDisabled(!enabled);
    const bool pressed = ImGui::Button(label, ImVec2(120.0f, 0.0f));
    ImGui::EndDisabled();
    ImGui::PopID();
    ImGui::Separator();
    return pressed && enabled;
}

void Crafting::DrawMenu(Player& player)
{
    const ImVec2 size(std::min(900.0f * UiScale(), SCREEN_WIDTH - 20.0f),
                      std::min(560.0f * UiScale(), SCREEN_HEIGHT - 20.0f));   // C9 UI scale
    ImGui::SetNextWindowPos(ImVec2((SCREEN_WIDTH - size.x) * 0.5f, (SCREEN_HEIGHT - size.y) * 0.5f));
    ImGui::SetNextWindowSize(size);
    ImGui::Begin("##craft", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar);
    ImGui::PushFont(NULL, 18.0f);

    ImGui::PushFont(NULL, 26.0f);
    ImGui::TextColored(kGold, "%s", Tr("Craft"));
    ImGui::PopFont();
    ImGui::SameLine();
    if (m_MessageTimer > 0.0f)
        ImGui::TextColored(kOk, "%s", m_Message);
    else
        ImGui::TextColored(kDim, "%s", !Input::UsingPad() ? Tr("C or Esc to close") :
            Input::PlayStationStyle() ? Tr("\xE2\x97\x8B to close") : Tr("B to close"));
    ImGui::Separator();

    Inventory& bag = player.GetBag();

    // ---- left column: bag grid (4 per row) with a drop button, then equipped gear
    ImGui::BeginChild("##bag", ImVec2(250.0f, 0.0f), ImGuiChildFlags_Borders);
    ImGui::TextColored(kDim, Tr("Bag %d / %d"), bag.UsedSlots(), bag.SlotCount());
    for (int i = 0; i < bag.SlotCount(); i++)
    {
        if (i % 4 != 0)
            ImGui::SameLine();
        const Inventory::Slot s = bag.GetSlot(i);
        ImGui::PushID(i);
        ImGui::BeginGroup();
        if (s.used)
        {
            ImGui::ColorButton("##c", MatColor(s.id), ImGuiColorEditFlags_NoTooltip, ImVec2(36.0f, 22.0f));
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s x%d", Tr(kMat[(int)s.id].name), s.n);
            ImGui::Text("%d", s.n);
            ImGui::SameLine();
            if (ImGui::SmallButton("x"))
                player.DropBagSlot(i);          // lands at your feet; not picked up until you walk out of magnet range
        }
        else
        {
            ImGui::ColorButton("##c", ImVec4(0.12f, 0.10f, 0.09f, 1.0f), ImGuiColorEditFlags_NoTooltip, ImVec2(36.0f, 22.0f));
            ImGui::TextUnformatted(" ");
        }
        ImGui::EndGroup();
        ImGui::PopID();
    }
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextColored(kDim, "%s", Tr("Equipped"));
    ImGui::Text("%s", Tr(kClass[(int)player.GetClass()].name));
    {
        const WeaponDef& w = player.GetWeaponDef();
        ImGui::TextColored(Rgb(kElem[(int)w.elem].color), "%s", Tr(w.name));
    }
    ImGui::Text("%s", Tr(kPickTier[player.GetPickTier()].name));
    ImGui::Text("%s", Tr(kArmorTier[player.GetArmorTier()].name));
    ImGui::Text("%s", Tr(kLampTier[player.GetLampTier()].name));
    ImGui::EndChild();

    ImGui::SameLine();

    // ---- right column: recipe groups
    ImGui::BeginChild("##recipes", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders);

    // The tutorial (before the dungeon): only the beginner lamp is shown
    const bool tutorial = TutorialRun();

    // Gear: only the next tier of each slot, or Maxed
    ImGui::TextColored(kDim, "%s", Tr("Gear"));
    ImGui::Separator();
    if (!tutorial)
    {
        {
            const int t = player.GetPickTier();
            const bool maxed = t + 1 >= kPickTierCount;
            const GearTier& next = kPickTier[maxed ? t : t + 1];
            char desc[96];
            if (!maxed && t + 1 < kOreCount)        // tier t mines ore grade t: the next pick opens the next ore
                snprintf(desc, sizeof(desc), Tr("Mining +%.0f, mines %s"), next.value, Tr(kOre[t + 1].name));
            else
                snprintf(desc, sizeof(desc), Tr("Mining +%.0f"), next.value);
            if (Row(player, "pick", next.name, desc, maxed ? kNoCost : next.cost, maxed ? Tr("Maxed") : nullptr))
            {
                Pay(player, next.cost);
                player.SetPickTier(t + 1);
                Crafted(player, next.name);
            }
        }
        {
            const int t = player.GetArmorTier();
            const bool maxed = t + 1 >= kArmorTierCount;
            const GearTier& next = kArmorTier[maxed ? t : t + 1];
            char desc[96];
            snprintf(desc, sizeof(desc), Tr("Armor %.0f, max HP +%d"), next.value, next.maxHp);
            if (Row(player, "armor", next.name, desc, maxed ? kNoCost : next.cost, maxed ? Tr("Maxed") : nullptr))
            {
                Pay(player, next.cost);
                player.SetArmorTier(t + 1);
                Crafted(player, next.name);
            }
        }
    }
    {
        const int t = player.GetLampTier();
        // the tutorial: only the beginner lamp (the Copper Lantern), Crafted once it is made
        const bool maxed = tutorial ? t >= 1 : t + 1 >= kLampTierCount;
        const GearTier& next = kLampTier[tutorial ? 1 : (maxed ? t : t + 1)];
        char desc[96];
        // the light one tile from the player, against the Old Lantern's (radius and brightness together)
        const float baseRadius = Lighting::GetSettings().lampRadius;
        auto nearLight = [&](int tier)
        {
            const float f = std::max(0.0f, 1.0f - 1.0f / std::max(baseRadius + kLampTier[tier].value, 1.0f));
            return kLampLight[tier].brightness * f * f;
        };
        const float gain = nearLight(maxed ? t : t + 1) / std::max(nearLight(0), 1e-4f) - 1.0f;
        snprintf(desc, sizeof(desc), Tr("Lamp radius +%.0f, light +%d%%"), next.value, (int)(gain * 100.0f + 0.5f));
        if (Row(player, "lamp", next.name, desc, maxed ? kNoCost : next.cost, maxed ? (tutorial ? Tr("Crafted") : Tr("Maxed")) : nullptr))
        {
            Pay(player, next.cost);
            player.SetLampTier(t + 1);
            Crafted(player, next.name);
        }
    }

    if (!tutorial)
    {
        WeaponRows(player);

        // Items: go into the bag; refused when the bag has no room for the result
        ImGui::Spacing();
        ImGui::TextColored(kDim, "%s", Tr("Items"));
        ImGui::Separator();
        for (int i = 0; i < kItemRecipeCount; i++)
        {
            const ItemRecipe& r = kItemRecipe[i];
            const int room = g_Settings.freeCrafting ? bag.Room(r.result) : bag.RoomAfterPay(r.cost, r.result);
            char id[16];
            snprintf(id, sizeof(id), "item%d", i);
            if (Row(player, id, kMat[(int)r.result].name, r.description, r.cost, room < 1 ? Tr("Bag full") : nullptr))
            {
                Pay(player, r.cost);
                bag.Add(r.result, 1);
                Crafted(player, kMat[(int)r.result].name);
            }
        }

        // Upgrades: permanent for the run, each up to its maximum
        ImGui::Spacing();
        ImGui::TextColored(kDim, "%s", Tr("Upgrades"));
        ImGui::Separator();
        for (int i = 0; i < kUpgradeCount; i++)
        {
            const UpgradeDef& u = kUpgrade[i];
            const int owned = player.GetUpgradeCount((UpgradeId)i);
            char name[64];
            snprintf(name, sizeof(name), "%s (%d/%d)", Tr(u.name), owned, u.max);
            char id[16];
            snprintf(id, sizeof(id), "upg%d", i);
            if (Row(player, id, name, u.description, owned >= u.max ? kNoCost : u.cost, owned >= u.max ? Tr("Maxed") : nullptr))
            {
                Pay(player, u.cost);
                player.ApplyUpgrade((UpgradeId)i);
                Crafted(player, u.name);
            }
        }

    }

    ImGui::EndChild();
    ImGui::PopFont();
    ImGui::End();
}

// C5: every weapon this class may hold (other classes' weapons are hidden). Not owned: Craft
// (it is equipped right away). Owned: Equip, or Equipped for the one in hand.
void Crafting::WeaponRows(Player& player)
{
    ImGui::Spacing();
    ImGui::TextColored(kDim, "%s", Tr("Weapons"));
    ImGui::Separator();
    for (int i = 0; i < kWeaponCount; i++)
    {
        const WeaponId id = (WeaponId)i;
        if (!player.CanUseWeapon(id))
            continue;
        const WeaponDef& w = kWeapon[i];

        char desc[128];
        char shape[48];
        if (w.bolt)
            snprintf(shape, sizeof(shape), Tr("bolt, speed %.0f"), w.boltSpeed);
        else
            snprintf(shape, sizeof(shape), Tr("reach %.2f"), w.range);
        snprintf(desc, sizeof(desc), Tr("%s, Atk +%d, %s, %.2fs, Mining x%.1f"),
            Tr(kElem[(int)w.elem].name), w.atk, shape, w.cooldown, w.mine);

        char rowId[16];
        snprintf(rowId, sizeof(rowId), "wpn%d", i);
        if (player.OwnsWeapon(id))
        {
            const bool held = player.GetWeapon() == id;
            if (Row(player, rowId, w.name, desc, kNoCost, held ? Tr("Equipped") : nullptr, Tr("Equip")))
                player.EquipWeapon(id);
        }
        else if (Row(player, rowId, w.name, desc, w.cost, nullptr))
        {
            Pay(player, w.cost);
            player.GiveWeapon(id);
            player.EquipWeapon(id);
            Crafted(player, w.name);
            CurrentRun().weaponsCrafted++;
        }
    }
}
