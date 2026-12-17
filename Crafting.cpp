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
#include "Pickups.h"
#include "Cards.h"
#include "CardData.h"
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

    if (!CraftMenuOpen())
        m_MenuShown = false;                // next open starts on the Craft tab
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

void Crafting::CardList()
{
    Cards* cards = Manager::GetGameObj<Cards>();
    if (!cards || cards->TotalOwned() <= 0)
    {
        ImGui::TextColored(UiTheme::Ink(kDim), "%s", Tr("No cards yet. Defeat monsters to level up and pick one."));
        return;
    }
    ImGui::TextColored(UiTheme::Ink(kDim), Tr("Cards owned: %d"), cards->TotalOwned());
    ImGui::Separator();

    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float icon = 40.0f;
    for (int i = 0; i < kCardCount; i++)
    {
        const int owned = cards->Owned((CardId)i);
        if (owned <= 0)
            continue;
        const CardDef& c = kCard[i];
        const float* rc = kRarityColor[(int)c.rarity];
        const ImVec4 rarity(rc[0], rc[1], rc[2], 1.0f);

        // The picture in a dark leather box with a rarity-coloured outline
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        const ImVec2 p1(p0.x + icon, p0.y + icon);
        draw->AddRectFilled(p0, p1, IM_COL32(74, 42, 16, 255), 4.0f);
        cards->DrawIcon(draw, c.id, p0.x + 4.0f, p0.y + 4.0f, p1.x - 4.0f, p1.y - 4.0f);
        draw->AddRect(p0, p1, ImGui::GetColorU32(rarity), 4.0f, 0, 2.0f);
        ImGui::Dummy(ImVec2(icon, icon));
        ImGui::SameLine(0.0f, 10.0f);

        // Name (rarity colour) x count, stack limit, then the effect
        ImGui::BeginGroup();
        ImGui::TextColored(UiTheme::Ink(rarity), "%s", Tr(c.name));
        if (owned > 1)
        {
            ImGui::SameLine();
            ImGui::TextColored(UiTheme::Ink(kGold), "x%d", owned);
        }
        if (c.maxStacks > 0)
        {
            ImGui::SameLine();
            ImGui::TextColored(UiTheme::Ink(kDim), "%d / %d", owned, c.maxStacks);
        }
        ImGui::TextWrapped("%s", Tr(c.description));
        ImGui::EndGroup();
        ImGui::Separator();
    }
}

bool Crafting::Row(Player& player, const char* id, const char* name, const char* description,
                   const Cost& cost, const char* blocked, const char* action, const char* icon)
{
    const Inventory& bag = player.GetBag();
    ImGui::PushID(id);
    if (icon)
        UiTheme::GameIconText(icon, 30.0f);
    ImGui::TextColored(UiTheme::Ink(kGold), "%s", Tr(name));
    // The explanation on its own line under the name (wraps in narrow windows)
    if (description && description[0])
    {
        ImGui::PushStyleColor(ImGuiCol_Text, UiTheme::Ink(kDim));
        ImGui::TextWrapped("%s", Tr(description));
        ImGui::PopStyleColor();
    }

    // Cost chips: have / need, red when short
    for (int k = 0; k < cost.count; k++)
    {
        const CostItem& c = cost.item[k];
        const int have = bag.Count(c.id);
        if (k > 0)
            ImGui::SameLine(0.0f, 14.0f);
        // The item's icon, then its name
        const float iconSize = ImGui::GetTextLineHeight();
        const ImVec2 ip = ImGui::GetCursorScreenPos();
        if (UiTheme::GameIcon(ImGui::GetWindowDrawList(), UiTheme::GameIconName(kMat[(int)c.id].name),
                              ip.x - 2.0f, ip.y - 2.0f, ip.x + iconSize + 2.0f, ip.y + iconSize + 2.0f) ||
            Pickups::DrawIcon(ImGui::GetWindowDrawList(), c.id, ip.x, ip.y, ip.x + iconSize, ip.y + iconSize))
        {
            ImGui::Dummy(ImVec2(iconSize, iconSize));
            ImGui::SameLine(0.0f, 4.0f);
        }
        ImGui::TextColored(UiTheme::Ink(MatColor(c.id)), "%s", Tr(kMat[(int)c.id].name));
        ImGui::SameLine(0.0f, 4.0f);
        ImGui::TextColored(UiTheme::Ink(have >= c.n || g_Settings.freeCrafting ? kOk : kShort), "%d/%d", have, c.n);
    }

    // The button: Craft, or why not
    const bool affordable = CanAfford(player, cost);
    const char* label = blocked ? blocked : (affordable ? (action ? action : Tr("Craft")) : Tr("Need more"));
    const bool enabled = !blocked && affordable;
    ImGui::SameLine();
    // one width for every row: 120 px (UI scaled), or the widest label it can show and a margin
    float bw = 120.0f * UiScale();
    for (const char* l : { Tr("Craft"), Tr("Need more"), Tr("Bag full"), Tr("Maxed"), Tr("Crafted"), Tr("Equipped"),
                           Tr("Equip"), label })
        bw = std::max(bw, ImGui::CalcTextSize(l).x + ImGui::GetStyle().FramePadding.x * 2.0f + 12.0f * UiScale());
    const float avail = ImGui::GetContentRegionAvail().x;
    if (avail > bw)
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + avail - bw);         // right-aligned button
    ImGui::BeginDisabled(!enabled);
    const bool pressed = UiTheme::Button(label, bw, 0.0f);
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
    UiTheme::WindowFrame();
    ImGui::PushFont(NULL, 18.0f);

    ImGui::PushFont(NULL, 26.0f);
    UiTheme::Title(Tr("Craft"));
    ImGui::PopFont();
    ImGui::SameLine();
    if (m_MessageTimer > 0.0f)
        ImGui::TextColored(UiTheme::Ink(kOk), "%s", m_Message);
    else
        UiTheme::Hint("[C] / [Esc]", "pB", Tr("Close"));
    ImGui::Separator();

    Inventory& bag = player.GetBag();

    // ---- left column: bag grid (4 per row) with a drop button, then equipped gear
    ImGui::BeginChild("##bag", ImVec2(250.0f * UiScale(), 0.0f), ImGuiChildFlags_Borders);   // grows with the font
    ImGui::TextColored(UiTheme::Ink(kDim), Tr("Bag %d / %d"), bag.UsedSlots(), bag.SlotCount());
    for (int i = 0; i < bag.SlotCount(); i++)
    {
        if (i % 4 != 0)
            ImGui::SameLine();
        const Inventory::Slot s = bag.GetSlot(i);
        ImGui::PushID(i);
        ImGui::BeginGroup();
        // The slot box (same size as before): paper, brown outline, the item's icon inside
        const ImVec2 b0 = ImGui::GetCursorScreenPos();
        const ImVec2 b1(b0.x + 36.0f, b0.y + 22.0f);
        ImGui::Dummy(ImVec2(36.0f, 22.0f));
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(b0, b1, IM_COL32(242, 224, 180, 255), 3.0f);
        if (s.used && !UiTheme::GameIcon(draw, UiTheme::GameIconName(kMat[(int)s.id].name), b0.x, b0.y, b1.x, b1.y) &&
            !Pickups::DrawIcon(draw, s.id, b0.x + 2.0f, b0.y + 2.0f, b1.x - 2.0f, b1.y - 2.0f))
            draw->AddRectFilled(ImVec2(b0.x + 3.0f, b0.y + 3.0f), ImVec2(b1.x - 3.0f, b1.y - 3.0f),
                ImGui::GetColorU32(MatColor(s.id)), 2.0f);     // icons not loaded: the colour square
        draw->AddRect(b0, b1, IM_COL32(106, 62, 24, 255), 3.0f, 0, 1.5f);
        if (s.used)
        {
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s x%d", Tr(kMat[(int)s.id].name), s.n);
            ImGui::Text("%d", s.n);
            ImGui::SameLine();
            if (ImGui::SmallButton("x"))
                player.DropBagSlot(i);          // lands at your feet; not picked up until you walk out of magnet range
        }
        else
            ImGui::TextUnformatted(" ");
        ImGui::EndGroup();
        ImGui::PopID();
    }
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextColored(UiTheme::Ink(kDim), "%s", Tr("Equipped"));
    {
        // each with its Deepvein icon before it
        const float ic = 22.0f;
        const char* cls = kClass[(int)player.GetClass()].name;
        UiTheme::GameIconText(UiTheme::GameIconName(cls), ic);
        ImGui::Text("%s", Tr(cls));
        const WeaponDef& w = player.GetWeaponDef();
        UiTheme::GameIconText(UiTheme::GameIconName(w.name), ic);
        ImGui::TextColored(UiTheme::Ink(Rgb(kElem[(int)w.elem].color)), "%s", Tr(w.name));
        const char* pick = kPickTier[player.GetPickTier()].name;
        UiTheme::GameIconText(UiTheme::GameIconName(pick), ic);
        ImGui::Text("%s", Tr(pick));
        const char* armor = kArmorTier[player.GetArmorTier()].name;
        UiTheme::GameIconText(UiTheme::GameIconName(armor), ic);
        ImGui::Text("%s", Tr(armor));
        const char* lamp = kLampTier[player.GetLampTier()].name;
        if (player.HasLantern())
            UiTheme::GameIconText(UiTheme::GameIconName(lamp), ic);
        ImGui::Text("%s", player.HasLantern() ? Tr(lamp) : Tr("No lantern"));
    }
    ImGui::EndChild();

    ImGui::SameLine();

    // ---- right column: recipe groups
    ImGui::BeginChild("##recipes", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders);

    // Two tabs: Craft (the recipes, picked each time the menu opens) and Cards (every card you own)
    const bool justOpened = !m_MenuShown;
    m_MenuShown = true;
    bool showCards = false;
    if (ImGui::BeginTabBar("##craft_tabs"))
    {
        if (ImGui::BeginTabItem(Tr("Craft"), nullptr, justOpened ? ImGuiTabItemFlags_SetSelected : 0))
            ImGui::EndTabItem();
        if (ImGui::BeginTabItem(Tr("Cards")))
        {
            showCards = true;
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }

    if (showCards)
        CardList();
    else
    {
        // The tutorial (before the dungeon): only the beginner lamp is shown
        const bool tutorial = TutorialRun();

        // Gear: only the next tier of each slot, or Maxed
        ImGui::TextColored(UiTheme::Ink(kDim), "%s", Tr("Gear"));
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
                if (Row(player, "pick", next.name, desc, maxed ? kNoCost : next.cost, maxed ? Tr("Maxed") : nullptr,
                        nullptr, UiTheme::GameIconName(next.name)))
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
                if (Row(player, "armor", next.name, desc, maxed ? kNoCost : next.cost, maxed ? Tr("Maxed") : nullptr,
                        nullptr, UiTheme::GameIconName(next.name)))
                {
                    Pay(player, next.cost);
                    player.SetArmorTier(t + 1);
                    Crafted(player, next.name);
                }
            }
        }
        if (tutorial)
        {
            // The tutorial starts with no lantern: craft the Old Lantern (the lantern a run starts
            // with), for the Copper Lantern's materials. Crafted once it is made.
            const bool has = player.HasLantern();
            const Cost& cost = kLampTier[1].cost;
            if (Row(player, "lamp", kLampTier[0].name, "A lantern for the dungeon. Every run starts with one.",
                    has ? kNoCost : cost, has ? Tr("Crafted") : nullptr, nullptr, UiTheme::GameIconName(kLampTier[0].name)))
            {
                Pay(player, cost);
                player.SetHasLantern(true);
                Crafted(player, kLampTier[0].name);
            }
        }
        else
        {
            const int t = player.GetLampTier();
            const bool maxed = t + 1 >= kLampTierCount;
            const GearTier& next = kLampTier[maxed ? t : t + 1];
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
            if (Row(player, "lamp", next.name, desc, maxed ? kNoCost : next.cost, maxed ? Tr("Maxed") : nullptr,
                    nullptr, UiTheme::GameIconName(next.name)))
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
            ImGui::TextColored(UiTheme::Ink(kDim), "%s", Tr("Items"));
            ImGui::Separator();
            for (int i = 0; i < kItemRecipeCount; i++)
            {
                const ItemRecipe& r = kItemRecipe[i];
                const int room = g_Settings.freeCrafting ? bag.Room(r.result) : bag.RoomAfterPay(r.cost, r.result);
                char id[16];
                snprintf(id, sizeof(id), "item%d", i);
                if (Row(player, id, kMat[(int)r.result].name, r.description, r.cost, room < 1 ? Tr("Bag full") : nullptr,
                        nullptr, UiTheme::GameIconName(kMat[(int)r.result].name)))
                {
                    Pay(player, r.cost);
                    bag.Add(r.result, 1);
                    Crafted(player, kMat[(int)r.result].name);
                }
            }

            // Upgrades: permanent for the run, each up to its maximum
            ImGui::Spacing();
            ImGui::TextColored(UiTheme::Ink(kDim), "%s", Tr("Upgrades"));
            ImGui::Separator();
            for (int i = 0; i < kUpgradeCount; i++)
            {
                const UpgradeDef& u = kUpgrade[i];
                const int owned = player.GetUpgradeCount((UpgradeId)i);
                char name[64];
                snprintf(name, sizeof(name), "%s (%d/%d)", Tr(u.name), owned, u.max);
                char id[16];
                snprintf(id, sizeof(id), "upg%d", i);
                const Cost& cost = UpgradeCost(i, owned);
                if (Row(player, id, name, UpgradeDescription(i, owned), owned >= u.max ? kNoCost : cost, owned >= u.max ? Tr("Maxed") : nullptr,
                        nullptr, UiTheme::GameIconName(u.name)))
                {
                    Pay(player, cost);
                    player.ApplyUpgrade((UpgradeId)i);
                    Crafted(player, u.name);
                }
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
    ImGui::TextColored(UiTheme::Ink(kDim), "%s", Tr("Weapons"));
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
            if (Row(player, rowId, w.name, desc, kNoCost, held ? Tr("Equipped") : nullptr, Tr("Equip"), UiTheme::GameIconName(w.name)))
                player.EquipWeapon(id);
        }
        else if (Row(player, rowId, w.name, desc, w.cost, nullptr, nullptr, UiTheme::GameIconName(w.name)))
        {
            Pay(player, w.cost);
            player.GiveWeapon(id);
            player.EquipWeapon(id);
            Crafted(player, w.name);
            CurrentRun().weaponsCrafted++;
        }
    }
}
