// Hud.cpp
// Top-left panel: class, HP bar, potions, bag / floor, pickaxe, attack, mining, armor /
// level + XP bar,
// armor / skill cooldown bar / owned cards as coloured chips.
// Bottom-left: the last 4 log lines, newest on top, older ones fading.
// Bottom-right: key help.

#include "main.h"
#include "renderer.h"
#include "manager.h"
#include "Hud.h"
#include "OptionsMenu.h"
#include "Player.h"
#include "TileMap.h"
#include "Cards.h"
#include "OreData.h"
#include "DebugUI.h"
#include "Text.h"
#include "Camera.h"
#include "CraftData.h"
#include <cfloat>
#include <cmath>
#include <cstring>

#include "imgui/imgui.h"
#include "input.h"
#include "GameState.h"

namespace
{
    const ImVec4 kLamp(0.88f, 0.66f, 0.23f, 1.0f);
    const ImVec4 kBlood(0.82f, 0.33f, 0.31f, 1.0f);
    const ImVec4 kXp(0.73f, 0.88f, 0.48f, 1.0f);
    const ImVec4 kGem(0.44f, 0.86f, 0.92f, 1.0f);
    const ImVec4 kDim(0.61f, 0.55f, 0.48f, 1.0f);

    const ImGuiWindowFlags kOverlay = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoBringToFrontOnFocus;

    void Bar(float fraction, const ImVec4& color, float width, const char* overlay)
    {
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, color);
        ImGui::ProgressBar(std::max(0.0f, std::min(1.0f, fraction)), ImVec2(width, 0.0f), overlay);
        ImGui::PopStyleColor();
    }

    // P3 ghost HP bar: the HP just lost stays as a pale segment, holds for a moment, then
    // drains away, so a hit reads clearly even in a busy fight
    float g_GhostHp = 1.0f;         // fraction shown by the ghost
    float g_GhostHold = 0.0f;       // seconds before it starts draining
    float g_LastHp = 1.0f;

    void HpBar(float fraction, float width, const char* overlay)
    {
        const float dt = std::min(0.1f, ImGui::GetIO().DeltaTime);   // drawn per frame, not per tick
        fraction = std::max(0.0f, std::min(1.0f, fraction));
        if (fraction >= g_GhostHp)
        {
            g_GhostHp = fraction;       // healing: no ghost
            g_GhostHold = 0.0f;
        }
        else
        {
            if (fraction < g_LastHp)
                g_GhostHold = 0.45f;    // a new hit restarts the hold
            if (g_GhostHold > 0.0f)
                g_GhostHold -= dt;
            else
                g_GhostHp = std::max(fraction, g_GhostHp - 0.6f * dt);
        }
        g_LastHp = fraction;

        Bar(fraction, kBlood, width, "");
        const ImVec2 p0 = ImGui::GetItemRectMin(), p1 = ImGui::GetItemRectMax();
        ImDrawList* draw = ImGui::GetWindowDrawList();
        if (g_GhostHp > fraction)
        {
            const float w = p1.x - p0.x;
            // bright while holding, then the normal pale colour while it drains
            const int alpha = g_GhostHold > 0.0f ? 230 : 160;
            draw->AddRectFilled(ImVec2(p0.x + w * fraction, p0.y + 1.0f), ImVec2(p0.x + w * g_GhostHp, p1.y - 1.0f),
                IM_COL32(255, 228, 200, alpha));
        }
        // the text on top (drawn here so the ghost never covers it)
        const ImVec2 ts = ImGui::CalcTextSize(overlay);
        const ImVec2 tp((p0.x + p1.x - ts.x) * 0.5f, (p0.y + p1.y - ts.y) * 0.5f);
        draw->AddText(ImVec2(tp.x + 1.0f, tp.y + 1.0f), IM_COL32(0, 0, 0, 200), overlay);
        draw->AddText(tp, ImGui::GetColorU32(ImGuiCol_Text), overlay);
    }
}

void Hud::Init()
{
    m_Layer = 4;
    g_GhostHp = g_LastHp = 1.0f;
    g_GhostHold = 0.0f;
}

void Hud::Update()
{
    Player* player = Manager::GetGameObj<Player>();
    TileMap* map = Manager::GetGameObj<TileMap>();
    Cards* cards = Manager::GetGameObj<Cards>();
    if (!player || !map)
        return;

    const ClassDef& cls = kClass[(int)player->GetClass()];

    // ---- top-left status panel
    const float panelW = 470.0f * UiScale();                    // C9 UI scale
    ImGui::SetNextWindowPos(ImVec2(10.0f, 10.0f));
    ImGui::SetNextWindowSize(ImVec2(panelW, 0.0f));         // 0 height = fit the contents
    ImGui::SetNextWindowBgAlpha(0.6f);
    ImGui::Begin("##hud_status", nullptr, kOverlay);
    ImGui::PushFont(NULL, 18.0f);

    // Row 1: class, HP, potions
    ImGui::TextColored(kLamp, "%s", Tr(cls.name));
    ImGui::SameLine(90.0f);
    char text[64];
    snprintf(text, sizeof(text), Tr("HP %d / %d"), std::max(0, player->GetHp()), player->GetMaxHp());
    HpBar((float)player->GetHp() / player->GetMaxHp(), 230.0f, text);    // P3: with the ghost of lost HP
    ImGui::SameLine();
    ImGui::Text(Tr("Potion x%d"), player->GetPotions());

    // Bag strip (C1): one box per slot, material colour + count
    {
        const Inventory& bag = player->GetBag();
        const float box = 26.0f, gap = 4.0f;
        ImDrawList* draw = ImGui::GetWindowDrawList();
        ImGui::PushFont(NULL, 13.0f);
        for (int i = 0; i < bag.SlotCount(); i++)
        {
            if (i > 0)
            {
                ImGui::SameLine(0.0f, gap);
                if (ImGui::GetContentRegionAvail().x < box)
                    ImGui::NewLine();
            }
            const ImVec2 p0 = ImGui::GetCursorScreenPos();
            const ImVec2 p1(p0.x + box, p0.y + box);
            ImGui::Dummy(ImVec2(box, box));
            const Inventory::Slot& s = bag.GetSlot(i);
            draw->AddRectFilled(p0, p1, IM_COL32(20, 16, 14, 200), 3.0f);
            if (s.used)
            {
                const uint32_t c = kMat[(int)s.id].color;
                draw->AddRectFilled(ImVec2(p0.x + 4, p0.y + 4), ImVec2(p1.x - 4, p1.y - 9),
                    IM_COL32((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF, 255), 2.0f);
                char n[8];
                snprintf(n, sizeof(n), "%d", s.n);
                const ImVec2 ts = ImGui::CalcTextSize(n);
                draw->AddText(ImVec2(p1.x - ts.x - 2, p1.y - ts.y), IM_COL32(240, 232, 220, 255), n);
            }
            draw->AddRect(p0, p1, IM_COL32(110, 96, 80, 200), 3.0f);
        }
        ImGui::PopFont();
    }

    // Row 2: floor, pickaxe (C2), stats
    if (map->IsTown())
        ImGui::TextUnformatted(TutorialRun() ? Tr("Tutorial") : Tr("Town"));
    else
        ImGui::Text(Tr("Floor %d"), map->GetFloor());      // Japanese: B%dF
    ImGui::SameLine(90.0f);
    {
        // The pickaxe name in its tier's colour (stone grey, then copper, silver, gold, crystal)
        const int tier = player->GetPickTier();
        ImVec4 pickColor(0.62f, 0.62f, 0.66f, 1.0f);
        if (tier > 0)
        {
            const OreDef& o = kOre[std::min(tier - 1, kOreCount - 1)];
            pickColor = ImVec4(o.r, o.g, o.b, 1.0f);
        }
        ImGui::TextColored(pickColor, "%s", Tr(kPickTier[tier].name));
    }
    ImGui::SameLine();
    {
        // C5: the held weapon, "Name - Element" in the element colour
        const WeaponDef& w = player->GetWeaponDef();
        const uint32_t c = kElem[(int)w.elem].color;
        const ImVec4 col(((c >> 16) & 0xFF) / 255.0f, ((c >> 8) & 0xFF) / 255.0f, (c & 0xFF) / 255.0f, 1.0f);
        if (w.elem == Elem::None)
            ImGui::TextColored(col, "%s", Tr(w.name));
        else
            ImGui::TextColored(col, "%s \xC2\xB7 %s", Tr(w.name), Tr(kElem[(int)w.elem].name));
    }
    ImGui::SameLine();
    ImGui::TextColored(kDim, "%s", Tr("Atk"));
    ImGui::SameLine();
    ImGui::Text("%.0f", player->GetAttack());
    ImGui::SameLine();
    ImGui::TextColored(kDim, "%s", Tr("Mine"));
    ImGui::SameLine();
    ImGui::Text("%.0f", player->GetMinePower());
    ImGui::SameLine();
    ImGui::TextColored(kDim, "%s", Tr("Armor"));
    ImGui::SameLine();
    ImGui::Text("%d", player->GetArmor());


    // Row 2b (C4): combat level + XP bar
    {
        const int lvNeed = XpToNextLevel(player->GetLevel());
        ImGui::TextColored(kDim, "%s", Tr("Level"));
        ImGui::SameLine(90.0f);
        ImGui::TextColored(kLamp, "%d", player->GetLevel());
        ImGui::SameLine();
        char xpText[32];
        snprintf(xpText, sizeof(xpText), "%d / %d XP", player->GetXp(), lvNeed);
        Bar((float)player->GetXp() / lvNeed, kLamp, -1.0f, xpText);
    }

    // Row 3: skill cooldown
    const float left = std::max(0.0f, player->GetSkillTimer());
    if (left > 0.0f)
        snprintf(text, sizeof(text), "%s  %.1fs", Tr(cls.skillName), left);
    else
        snprintf(text, sizeof(text), Tr("%s  ready"), Tr(cls.skillName));
    Bar(1.0f - left / player->GetSkillCooldown(), left > 0.0f ? kDim : kGem, -1.0f, text);

    // Row 4+: owned cards as chips, wrapped to the panel width
    if (cards && cards->TotalOwned() > 0)
    {
        ImGui::PushFont(NULL, 15.0f);
        bool first = true;
        for (int i = 0; i < kCardCount; i++)
        {
            const int owned = cards->Owned((CardId)i);
            if (owned <= 0)
                continue;
            char chip[48];
            if (owned > 1)
                snprintf(chip, sizeof(chip), "%s x%d", Tr(kCard[i].name), owned);
            else
                snprintf(chip, sizeof(chip), "%s", Tr(kCard[i].name));

            const float w = ImGui::CalcTextSize(chip).x;
            if (!first)
            {
                ImGui::SameLine(0.0f, 12.0f);
                if (ImGui::GetContentRegionAvail().x < w)
                    ImGui::NewLine();           // wrap to the next row
            }
            const float* rc = kRarityColor[(int)kCard[i].rarity];
            ImGui::TextColored(ImVec4(rc[0], rc[1], rc[2], 1.0f), "%s", chip);
            first = false;
        }
        ImGui::PopFont();
    }
    else
        ImGui::TextColored(kDim, "%s", Tr("No cards yet. Defeat monsters to level up and pick one."));

    ImGui::PopFont();
    ImGui::End();

    // ---- bottom-left message log: 4 lines, newest on top, older ones fade
    ImGui::SetNextWindowPos(ImVec2(10.0f, SCREEN_HEIGHT - 10.0f), 0, ImVec2(0.0f, 1.0f));
    ImGui::SetNextWindowBgAlpha(0.35f);
    ImGui::Begin("##hud_log", nullptr, kOverlay | ImGuiWindowFlags_AlwaysAutoResize);
    ImGui::PushFont(NULL, 17.0f);
    int shown = 0;
    for (int i = 0; i < DebugUI::LogCount() && shown < 4; i++)
    {
        const char* line = DebugUI::LogLine(i);
        if (strncmp(line, "[debug]", 7) == 0)
            continue;                           // debug-panel actions stay out of the game log
        const float alpha = std::max(0.25f, 1.0f - 0.22f * shown);
        ImGui::TextColored(ImVec4(0.92f, 0.87f, 0.81f, alpha), "%s", line);
        shown++;
    }
    if (shown == 0)
        ImGui::TextColored(kDim, "%s", Tr("Mine ore for materials. Defeat monsters to level up."));
    ImGui::PopFont();
    ImGui::End();

    // ---- town (C8): "Dungeon" label floating above the gate
    Camera* camera = Manager::GetGameObj<Camera>();
    if (map->IsTown() && camera)
    {
        const Vector3 gate = map->GetStairsPosition();
        const XMMATRIX viewProj = camera->GetViewMatrix() * camera->GetProjectionMatrix();
        const XMVECTOR clip = XMVector3TransformCoord(XMVectorSet(gate.x, 2.45f, gate.z, 1.0f), viewProj);
        const float cz = XMVectorGetZ(clip);
        if (cz >= 0.0f && cz <= 1.0f)
        {
            const float sx = (XMVectorGetX(clip) + 1.0f) * 0.5f * SCREEN_WIDTH;
            const float sy = (1.0f - XMVectorGetY(clip)) * 0.5f * SCREEN_HEIGHT;
            const char* label = Tr("Dungeon");
            const float size = 22.0f;
            const ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.0f, label);
            const ImVec2 pos(sx - ts.x * 0.5f, sy - ts.y * 0.5f);
            ImDrawList* draw = ImGui::GetBackgroundDrawList();
            draw->AddText(ImGui::GetFont(), size, ImVec2(pos.x + 1.5f, pos.y + 1.5f), IM_COL32(0, 0, 0, 180), label);
            draw->AddText(ImGui::GetFont(), size, pos, IM_COL32(240, 200, 120, 255), label);
        }
    }

    // ---- C2: locked ore within 6 tiles shows the pickaxe it needs, in the ore's colour
    if (camera && !map->IsTown())
    {
        const Vector3 pp = player->GetPosition();
        const int px = (int)floorf(pp.x), pz = (int)floorf(pp.z);
        const XMMATRIX viewProj = camera->GetViewMatrix() * camera->GetProjectionMatrix();
        ImDrawList* draw = ImGui::GetBackgroundDrawList();
        const float size = 15.0f;
        for (int z = pz - 6; z <= pz + 6; z++)
            for (int x = px - 6; x <= px + 6; x++)
            {
                const int grade = map->GetOreGrade(x, z);
                if (grade < 0 || grade <= player->GetPickTier() || !map->IsVisible(x, z))
                    continue;
                const float dx = x + 0.5f - pp.x, dz = z + 0.5f - pp.z;
                if (dx * dx + dz * dz > 36.0f)
                    continue;
                const XMVECTOR clip = XMVector3TransformCoord(XMVectorSet(x + 0.5f, 1.0f, z + 0.5f, 1.0f), viewProj);
                const float cz = XMVectorGetZ(clip);
                if (cz < 0.0f || cz > 1.0f)
                    continue;
                const float sx = (XMVectorGetX(clip) + 1.0f) * 0.5f * SCREEN_WIDTH;
                const float sy = (1.0f - XMVectorGetY(clip)) * 0.5f * SCREEN_HEIGHT;
                const char* label = Tr(kPickTier[grade].name);
                const ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.0f, label);
                const ImVec2 pos(sx - ts.x * 0.5f, sy - ts.y * 0.5f);
                const OreDef& o = kOre[grade];
                draw->AddText(ImGui::GetFont(), size, ImVec2(pos.x + 1.0f, pos.y + 1.0f), IM_COL32(0, 0, 0, 170), label);
                draw->AddText(ImGui::GetFont(), size, pos,
                    IM_COL32((int)(o.r * 255), (int)(o.g * 255), (int)(o.b * 255), 255), label);
            }
    }

    // ---- bottom-right key help
    ImGui::SetNextWindowPos(ImVec2(SCREEN_WIDTH - 10.0f, SCREEN_HEIGHT - 10.0f), 0, ImVec2(1.0f, 1.0f));
    ImGui::SetNextWindowBgAlpha(0.35f);
    ImGui::Begin("##hud_keys", nullptr, kOverlay | ImGuiWindowFlags_AlwaysAutoResize);
    ImGui::PushFont(NULL, 15.0f);
    if (Input::UsingPad() && Input::PlayStationStyle())     // a DualSense: PlayStation symbols
    {
        ImGui::TextColored(kDim, "%s", Tr("L stick move   R stick aim   R2 / \xE2\x96\xA1 attack & mine (hold)"));
        ImGui::TextColored(kDim, "%s", Tr("L2 / \xC3\x97 skill   R1 / \xE2\x96\xB3 weapon skill   L1 bomb"));
        ImGui::TextColored(kDim, "%s", Tr("D-pad up potion   D-pad down torch   Create craft   Options options"));
    }
    else if (Input::UsingPad())     // the last input came from the controller: its buttons
    {
        ImGui::TextColored(kDim, "%s", Tr("L stick move   R stick aim   RT / X attack & mine (hold)"));
        ImGui::TextColored(kDim, "%s", Tr("LT / A skill   RB / Y weapon skill   LB bomb"));
        ImGui::TextColored(kDim, "%s", Tr("D-pad up potion   D-pad down torch   View craft   Menu options"));
    }
    else
    {
        ImGui::TextColored(kDim, "%s", Tr("WASD move   Mouse aim   J / Space / Left click attack & mine (hold)"));
        ImGui::TextColored(kDim, "%s", Tr("K / Shift / Right click skill   Z / Middle click weapon skill"));
        ImGui::TextColored(kDim, "%s", TutorialRun() ? Tr("Q potion   C craft   E bomb   F torch   Esc options   F1 debug") :
            Tr("Q potion   C craft   E bomb   F torch   R restart   Esc options   F1 debug"));
    }
    ImGui::PopFont();
    ImGui::End();
}
