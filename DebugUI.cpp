// DebugUI.cpp
// The "Debug (F1)" window: FPS, player, mining, floor and render sections, and a
// message log. Each new game system adds its own collapsing section here.

#include "main.h"
#include "renderer.h"
#include "manager.h"
#include "DebugUI.h"
#include "Player.h"
#include "animationModel.h"
#include "TileMap.h"
#include "OreData.h"
#include "CraftData.h"
#include "Monsters.h"
#include "ClassData.h"
#include "Cards.h"
#include "Text.h"
#include "SaveData.h"
#include "Lighting.h"
#include "ShadowMap.h"
#include "Juice.h"
#include "VFX.h"
#include "Sfx.h"
#include "CharacterData.h"
#include "GameState.h"
#include "PostFX.h"
#include "Pickups.h"
#include "Crafting.h"
#include "Elements.h"
#include "WeaponSkills.h"
#include "MouseAim.h"
#include "Culling.h"
#include "input.h"
#include "FrameRate.h"
#include "OptionsMenu.h"
#include "GpuStats.h"
#include <shellapi.h>

#include "imgui/imgui.h"
#include "imgui/imgui_impl_win32.h"
#include "imgui/imgui_impl_dx11.h"

#include <cstdarg>
#include <random>

namespace
{
    bool g_Visible = true;
    ImGuiStyle g_DebugStyle;            // ImGui's plain dark look, kept for this panel (the game uses Treasure Map)

    // Draw the F1 panel (and the ImGui demo) in the plain dark look, then put the game's look back.
    // The font sizes and scale stay the game's (UI scale).
    struct DebugStyleScope
    {
        ImGuiStyle saved;
        DebugStyleScope() : saved(ImGui::GetStyle())
        {
            ImGuiStyle dbg = g_DebugStyle;
            dbg.FontSizeBase = saved.FontSizeBase;
            dbg.FontScaleMain = saved.FontScaleMain;
            dbg.FontScaleDpi = saved.FontScaleDpi;
            ImGui::GetStyle() = dbg;
        }
        ~DebugStyleScope() { ImGui::GetStyle() = saved; }
    };
    bool g_InFrame = false;     // BeginFrame ran and EndFrame has not finished it yet
    bool g_HasDrawData = false; // EndFrame has finished at least one UI frame to draw
    bool g_ShowDemo = false;

    // Fixed-size ring buffer: no allocations while playing.
    const int kLogLines = 64;
    const int kLogWidth = 128;
    char g_Log[kLogLines][kLogWidth];
    int  g_LogHead = 0;     // next slot to write
    int  g_LogCount = 0;

    void NewFloor(TileMap* map, Player* player, uint32_t seed, int floorNo)
    {
        map->Generate(seed, floorNo);
        if (player)
            player->SetPosition(map->GetStartPosition());
    }
}

void DebugUI::Init()
{
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::StyleColorsDark();
    g_DebugStyle = ImGui::GetStyle();   // the F1 panel keeps this
    UiTheme::Apply();                   // the game's look

    // Fonts, in order (ImGui takes each character from the first font that has it):
    //   1. Bad Comic (GGBotNet, SIL Open Font License): English, digits, symbols. Its katakana
    //      and few kanji are kept out (no hiragana), so Japanese never mixes it in.
    //      ImGui's default font if the file is missing.
    //   2. Keinan Mugimaru JP (Maiyuan Project, SIL Open Font License): all the Japanese,
    //      kana and every kanji the game uses, and the arrows.
    //   3. A Windows Japanese font: a last fallback, for Japanese text added later that
    //      Mugimaru might lack, or if its file is missing.
    ImGuiIO& io = ImGui::GetIO();
    const char* const mainFont = "asset\\Front\\BadComic-Regular.ttf";
    static const ImWchar kJapanese[] =
    {
        0x2190, 0x21FF,     // arrows
        0x3000, 0x30FF,     // CJK punctuation, hiragana, katakana
        0x31F0, 0x31FF,     // katakana extensions
        0x4E00, 0x9FFF,     // kanji
        0xFF00, 0xFFEF,     // full-width forms
        0,
    };
    if (GetFileAttributesA(mainFont) != INVALID_FILE_ATTRIBUTES)
    {
        ImFontConfig config;
        config.GlyphExcludeRanges = kJapanese;
        io.Fonts->AddFontFromFileTTF(mainFont, 13.0f, &config);
    }
    else
        io.Fonts->AddFontDefault();
    const char* const japaneseFont = "asset\\Front\\KeinanMugimaruJP.ttf";
    if (GetFileAttributesA(japaneseFont) != INVALID_FILE_ATTRIBUTES)
    {
        ImFontConfig config;
        config.MergeMode = true;
        io.Fonts->AddFontFromFileTTF(japaneseFont, 13.0f, &config);
    }
    const char* const japaneseFonts[] = { "C:\\Windows\\Fonts\\YuGothM.ttc",
                                          "C:\\Windows\\Fonts\\meiryo.ttc",
                                          "C:\\Windows\\Fonts\\msgothic.ttc" };
    for (const char* path : japaneseFonts)
    {
        if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES)
            continue;
        ImFontConfig config;
        config.MergeMode = true;
        io.Fonts->AddFontFromFileTTF(path, 13.0f, &config);     // same base size as the default font
        break;
    }

    ImGui_ImplWin32_Init(GetWindow());
    ImGui_ImplDX11_Init(Renderer::GetDevice(), Renderer::GetDeviceContext());
}

void DebugUI::Uninit()
{
    UiTheme::ReleaseIcons();            // the button icons' textures, before ImGui goes
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
}

bool DebugUI::WantsKeyboard()
{
    return ImGui::GetCurrentContext() != nullptr && ImGui::GetIO().WantCaptureKeyboard;
}

bool DebugUI::WantsMouse()
{
    return ImGui::GetCurrentContext() != nullptr && ImGui::GetIO().WantCaptureMouse;
}

void DebugUI::Log(const char* format, ...)
{
    char* line = g_Log[g_LogHead];

    va_list args;
    va_start(args, format);
    vsnprintf(line, kLogWidth, Tr(format), args);    // lines keep the language they were written in
    va_end(args);

    OutputDebugStringA(line);
    OutputDebugStringA("\n");

    g_LogHead = (g_LogHead + 1) % kLogLines;
    if (g_LogCount < kLogLines)
        g_LogCount++;
}

int DebugUI::LogCount()
{
    return g_LogCount;
}

const char* DebugUI::LogLine(int index)
{
    if (index < 0 || index >= g_LogCount)
        return "";
    return g_Log[(g_LogHead - 1 - index + kLogLines) % kLogLines];
}

// ImGui's Win32 backend reads only the first Xbox pad. A DualSense (or an Xbox pad in another
// slot) is passed in here, so the D-pad / left stick and Cross / A work in the menus too.
static void FeedPadToImGui(ImGuiIO& io)
{
    static bool fed = false;                // keys were sent last frame (let them go when it stops)
    const bool feed = Input::PadNeedsImGuiFeed();
    if (!feed && !fed)
        return;
    fed = feed;
    struct Map { ImGuiKey key; Input::PadButton button; };
    static const Map kMap[] =
    {
        { ImGuiKey_GamepadFaceDown,  Input::PadA },     // Cross / A: press
        { ImGuiKey_GamepadFaceRight, Input::PadB },     // Circle / B: back
        { ImGuiKey_GamepadFaceLeft,  Input::PadX },
        { ImGuiKey_GamepadFaceUp,    Input::PadY },
        { ImGuiKey_GamepadL1,        Input::PadLB },
        { ImGuiKey_GamepadR1,        Input::PadRB },
        { ImGuiKey_GamepadL2,        Input::PadLT },
        { ImGuiKey_GamepadR2,        Input::PadRT },
        { ImGuiKey_GamepadBack,      Input::PadView },
        { ImGuiKey_GamepadStart,     Input::PadMenu },
        { ImGuiKey_GamepadDpadUp,    Input::PadUp },
        { ImGuiKey_GamepadDpadDown,  Input::PadDown },
        { ImGuiKey_GamepadDpadLeft,  Input::PadLeft },
        { ImGuiKey_GamepadDpadRight, Input::PadRight },
    };
    for (const Map& m : kMap)
        io.AddKeyEvent(m.key, feed && Input::PadPress(m.button));
    const float lx = feed ? Input::PadLX() : 0.0f, ly = feed ? Input::PadLY() : 0.0f;
    io.AddKeyAnalogEvent(ImGuiKey_GamepadLStickLeft,  lx < -0.1f, lx < 0.0f ? -lx : 0.0f);
    io.AddKeyAnalogEvent(ImGuiKey_GamepadLStickRight, lx > 0.1f,  lx > 0.0f ? lx : 0.0f);
    io.AddKeyAnalogEvent(ImGuiKey_GamepadLStickUp,    ly > 0.1f,  ly > 0.0f ? ly : 0.0f);
    io.AddKeyAnalogEvent(ImGuiKey_GamepadLStickDown,  ly < -0.1f, ly < 0.0f ? -ly : 0.0f);
    if (feed)
        io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
}

void DebugUI::BeginFrame()
{
    // Controller in menus: the D-pad / left stick moves between the buttons and A presses one,
    // in the windows that are menus (Options, crafting, prompts). Off the rest of the time, so
    // the pad never "clicks" a HUD button in play. The title and the class and card picks read
    // the pad themselves.
    ImGuiIO& io = ImGui::GetIO();
    if (OptionsOpen() || CraftMenuOpen() || PromptOpen())
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
    else
        io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad;

    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    FeedPadToImGui(io);
    ImGui::NewFrame();
    g_InFrame = true;
}

void DebugUI::EndFrame()
{
    if (!g_InFrame)
        return;
    g_InFrame = false;

    if (ImGui::IsKeyPressed(ImGuiKey_F1, false))
        g_Visible = !g_Visible;
    if (ImGui::IsKeyPressed(ImGuiKey_F2, false))        // triangle view (wireframe) on / off
        Renderer::SetWireframe(!Renderer::GetWireframe());

    if (g_ShowDemo)
    {
        DebugStyleScope plain;
        ImGui::ShowDemoWindow(&g_ShowDemo);
    }

    if (g_Visible)
    {
        DebugStyleScope plain;
        ImGui::SetNextWindowPos(ImVec2(SCREEN_WIDTH - 340.0f, 10.0f), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(330.0f, 560.0f), ImGuiCond_FirstUseEver);

        if (ImGui::Begin("Debug (F1)", &g_Visible))
        {
            // Frames actually drawn (io.Framerate would count ImGui frames, which now run once
            // per game update, so it always shows 60)
            const float fps = FrameRate::Fps();
            ImGui::Text("%.1f FPS  (%.2f ms/frame)", fps, fps > 0.0f ? 1000.0f / fps : 0.0f);

            Player* player = Manager::GetGameObj<Player>();
            TileMap* map = Manager::GetGameObj<TileMap>();

            // ---- Player
            if (player && ImGui::CollapsingHeader("Player", ImGuiTreeNodeFlags_DefaultOpen))
            {
                const Vector3 p = player->GetPosition();
                ImGui::Text("Class     %s", kClass[(int)player->GetClass()].name);
                ImGui::Text("Position  %.2f, %.2f", p.x, p.z);
                ImGui::Text("Tile      %d, %d", (int)floorf(p.x), (int)floorf(p.z));

                const int hp = player->GetHp(), maxHp = player->GetMaxHp();
                char hpText[32];
                snprintf(hpText, sizeof(hpText), "HP %d / %d", hp, maxHp);
                ImGui::ProgressBar((float)std::max(0, hp) / (float)maxHp, ImVec2(-1.0f, 0.0f), hpText);
                if (ImGui::Checkbox("God mode", &player->GodMode()))
                    Log("[debug] god mode %s", player->GodMode() ? "on" : "off");
                ImGui::SameLine();
                if (ImGui::Button("Heal to full"))
                {
                    player->HealFull();
                    Log("[debug] healed to full");
                }
                const float skillLeft = std::max(0.0f, player->GetSkillTimer());
                char skillText[64];
                if (skillLeft > 0.0f)
                    snprintf(skillText, sizeof(skillText), "%s  %.1fs",
                        kClass[(int)player->GetClass()].skillName, skillLeft);
                else
                    snprintf(skillText, sizeof(skillText), "%s  ready (K / Shift)",
                        kClass[(int)player->GetClass()].skillName);
                ImGui::ProgressBar(1.0f - skillLeft / player->GetSkillCooldown(), ImVec2(-1.0f, 0.0f), skillText);

                ImGui::Text("Potions %d  (Q to drink)", player->GetPotions());
                ImGui::SameLine();
                if (ImGui::Button("+1 potion"))
                {
                    player->AddPotion();
                    Log("[debug] added a potion");
                }

                // Model level of detail (MeshSimplify): drag down to see how few triangles
                // still look right. The first move simplifies the model once (a short pause).
                if (AnimationModel* model = player->GetAnimationModel())
                {
                    ImGui::Separator();
                    float detail = model->GetDetail();
                    if (ImGui::SliderFloat("Model detail", &detail, 0.0f, 1.0f, "%.2f"))
                        model->SetDetail(detail);
                    ImGui::SameLine();
                    if (ImGui::Button("Full"))
                        model->SetDetail(1.0f);
                    ImGui::Text("Triangles %u / %u  (lowest %u)", model->GetTriangleCount(),
                        model->GetFullTriangleCount(), model->GetMinTriangleCount());
                    // GPU skinning (M9/M10): off = the old CPU skinning, to compare the frame rate
                    ImGui::Checkbox("GPU skinning", &AnimationModel::GpuSkinning());
                    ImGui::SameLine();
                    ImGui::TextDisabled(model->UsesGpu() ? "(on GPU, %d bones)" : "(on CPU, %d bones)",
                        model->GetSkinBoneCount());
                }
            }

            // ---- Level (C4): combat level from kills
            if (player && ImGui::CollapsingHeader("Level", ImGuiTreeNodeFlags_DefaultOpen))
            {
                const int need = XpToNextLevel(player->GetLevel());
                ImGui::Text("Level %d    kills %d", player->GetLevel(), player->GetKills());
                char overlay[32];
                snprintf(overlay, sizeof(overlay), "%d / %d XP", player->GetXp(), need);
                ImGui::ProgressBar((float)player->GetXp() / need, ImVec2(-1.0f, 0.0f), overlay);
                if (ImGui::Button("Give 10 XP##combat"))
                {
                    player->GainXp(10, MonsterType::Slime);
                    Log("[debug] gave 10 combat XP");
                }
                ImGui::SameLine();
                if (ImGui::Button("Level up##combat"))
                {
                    player->GainXp(need - player->GetXp(), MonsterType::Goblin);
                    Log("[debug] forced a combat level-up (goblin odds)");
                }
                ImGui::TextDisabled("XP per kill on this floor:");
                for (int t = 0; t < kMonsterTypeCount; t++)
                {
                    if (t % 5 != 0)
                        ImGui::SameLine();      // five to a line
                    ImGui::TextDisabled("%s %d", kMonster[t].name, KillXp(kMonster[t].xp, map ? map->GetFloor() : 1));
                }
            }


            // ---- Mining
            if (player && ImGui::CollapsingHeader("Mining", ImGuiTreeNodeFlags_DefaultOpen))
            {
                // C2: the pickaxe tier decides which ore can be mined (until crafting arrives in C3)
                int tier = player->GetPickTier();
                if (ImGui::SliderInt("Pickaxe tier", &tier, 0, kPickTierCount - 1, kPickTier[tier].name))
                    player->SetPickTier(tier);
                ImGui::Text("Mining power %.0f  (class %.0f + pick %.0f)", player->GetMinePower(),
                    player->GetMinePower() - kPickTier[player->GetPickTier()].value, kPickTier[player->GetPickTier()].value);

                if (map)
                    ImGui::Text("Blocks left on this floor: %d", map->GetBlocksLeft());

                if (ImGui::BeginTable("ore", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg))
                {
                    ImGui::TableSetupColumn("Ore");
                    ImGui::TableSetupColumn("Needs");
                    ImGui::TableSetupColumn("Drops");
                    ImGui::TableSetupColumn("Base HP");
                    ImGui::TableHeadersRow();
                    for (int g = 0; g < kOreCount; g++)
                    {
                        const OreDef& ore = kOre[g];
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn();
                        ImGui::TextColored(ImVec4(ore.r, ore.g, ore.b, 1.0f), "%s", ore.name);
                        ImGui::TableNextColumn();
                        if (PickCanMine(player->GetPickTier(), g))
                            ImGui::Text("%s", kPickTier[g].name);
                        else
                            ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.45f, 1.0f), "%s", kPickTier[g].name);
                        ImGui::TableNextColumn();
                        ImGui::Text("%d-%d %s + %d-%d stone", ore.dropMin, ore.dropMax, kMat[(int)kOreMaterial[g]].name,
                            kStoneDropMin, kStoneDropMax);
                        ImGui::TableNextColumn();
                        ImGui::Text("%.0f", ore.baseHp);
                    }
                    ImGui::EndTable();
                }
            }

            // ---- Floor
            if (map && ImGui::CollapsingHeader("Floor", ImGuiTreeNodeFlags_DefaultOpen))
            {
                ImGui::Text("Seed %u    Floor %d", map->GetSeed(), map->GetFloor());
                ImGui::Text("Walls drawn this frame: %d", map->GetDrawnWalls());

                if (ImGui::Button("Regenerate"))
                {
                    NewFloor(map, player, std::random_device{}(), map->GetFloor());
                    Log("[debug] regenerated floor %d (seed %u)", map->GetFloor(), map->GetSeed());
                }
                ImGui::SameLine();
                if (ImGui::Button("Next floor"))
                {
                    NewFloor(map, player, map->GetSeed(), map->GetFloor() + 1);
                    Log("[debug] went down to floor %d", map->GetFloor());
                }
                // C8: the town (floor 0) and its sun
                if (ImGui::Button("Go to floor 0 (town)"))
                {
                    NewFloor(map, player, map->GetSeed(), 0);
                    Log("[debug] went to the town");
                }
                ImGui::SameLine();
                if (ImGui::Button("Go to floor 1"))
                {
                    NewFloor(map, player, map->GetSeed(), 1);
                    Log("[debug] went to floor 1");
                }
                if (map->IsTown())
                {
                    ShadowMap::Settings& sun = ShadowMap::GetSettings();
                    Lighting::Settings& town = Lighting::GetSettings();
                    ImGui::SliderFloat3("Sun direction", sun.sunDir, -30.0f, 30.0f, "%.1f");
                    ImGui::SliderFloat("Sun intensity", &sun.sunIntensity, 0.0f, 3.0f, "%.2f");
                    ImGui::ColorEdit3("Sun colour", sun.sunColor);
                    ImGui::SliderFloat("Sun shadow ambient", &sun.sunShadowedAmbient, 0.0f, 1.0f, "%.2f");
                    ImGui::ColorEdit3("Town ambient", town.townAmbient, ImGuiColorEditFlags_HDR);
                    ImGui::ColorEdit3("Town fog / sky", town.townFogColor);
                    ImGui::DragFloatRange2("Town fog", &town.townFogStart, &town.townFogEnd, 0.1f, 0.0f, 80.0f);

                    // Nature models (TownDecor)
                    TownDecor& decor = map->GetDecor();
                    TownDecor::Settings& ds = TownDecor::GetSettings();
                    ImGui::SeparatorText("Town decoration");
                    bool rebuild = ImGui::Checkbox("Nature models", &ds.enabled);
                    ImGui::SetItemTooltip("Off: the old code-made trees, no path, flowers or rocks.");
                    ImGui::SameLine();
                    ImGui::Checkbox("Cast shadows##decor", &ds.shadows);
                    ImGui::SameLine();
                    ImGui::Checkbox("Instancing##decor", &ds.instancing);
                    ImGui::SetItemTooltip(decor.InstancingReady()
                        ? "On: all copies of one model in one draw call (culled per copy first).\nOff: one draw call per copy, to compare."
                        : "instancedVS.cso missing: drawing one by one.");
                    ImGui::SliderFloat("Density##decor", &ds.density, 0.3f, 1.8f, "%.2f");
                    if (ImGui::IsItemDeactivatedAfterEdit())
                        rebuild = true;         // re-placed once the slider is let go
                    ImGui::Checkbox("Grass sway##decor", &ds.sway);
                    ImGui::SetItemTooltip("Grass, flowers, clover, ferns and plants bend away when you walk through them.");
                    if (ds.sway)
                    {
                        ImGui::SliderFloat("Sway strength##decor", &ds.swayStrength, 0.0f, 2.0f, "%.2f");
                        ImGui::SliderFloat("Sway radius##decor", &ds.swayRadius, 0.2f, 2.0f, "%.2f tiles");
                        ImGui::SliderFloat("Wind##decor", &ds.wind, 0.0f, 0.3f, "%.2f");
                    }
                    if (ImGui::Button("Re-place props") || rebuild)
                        map->RebuildTownDecor();
                    ImGui::SameLine();
                    ImGui::Text("%d props, %d visible, %d draw calls", decor.PropCount(), decor.DrawnLastFrame(), decor.DrawCallsLastFrame());
                }
                else
                {
                    // Cave grass (TownDecor::BuildCave)
                    TownDecor& decor = map->GetDecor();
                    TownDecor::Settings& ds = TownDecor::GetSettings();
                    ImGui::SeparatorText("Cave grass and dungeon props");
                    bool rebuild = ImGui::Checkbox("Grass on the floor##cave", &ds.caveGrass);
                    ImGui::SetItemTooltip("Grass, ferns and mushrooms spread thinly over open floor tiles (Nature models).");
                    if (ds.caveGrass && !ds.enabled)
                    {
                        ImGui::SameLine();
                        ImGui::TextDisabled("(needs Nature models on in the town)");
                    }
                    ImGui::SliderFloat("Cover##cave", &ds.caveDensity, 0.0f, 2.0f, "%.2f");
                    if (ImGui::IsItemDeactivatedAfterEdit())
                        rebuild = true;
                    ImGui::Checkbox("Grass sway##cave", &ds.sway);
                    if (ds.sway)
                    {
                        ImGui::SliderFloat("Sway strength##cave", &ds.swayStrength, 0.0f, 2.0f, "%.2f");
                        ImGui::SliderFloat("Sway radius##cave", &ds.swayRadius, 0.2f, 2.0f, "%.2f tiles");
                        ImGui::SliderFloat("Wind##cave", &ds.wind, 0.0f, 0.3f, "%.2f");
                    }
                    ImGui::SeparatorText("Dungeon kit (3D floor and walls)");
                    if (ImGui::Checkbox("Stone floor tiles", &ds.kitFloor))
                        rebuild = true;
                    ImGui::SameLine();
                    if (ImGui::Checkbox("Stone wall faces", &ds.kitWalls))
                        rebuild = true;
                    ImGui::SetItemTooltip("asset/model/Dungeon: a floor tile on every tile that is not wall, and a wall face on\nevery wall side that faces open ground. Off: the old flat floor and textured cubes.");
                    ImGui::SliderFloat("Rocky floor tiles", &ds.kitRockyFloor, 0.0f, 0.3f, "%.2f");
                    if (ImGui::IsItemDeactivatedAfterEdit())
                        rebuild = true;
                    ImGui::SliderFloat("Wall height", &ds.kitWallHeight, 0.6f, 2.0f, "%.2f");
                    if (ImGui::IsItemDeactivatedAfterEdit())
                        rebuild = true;
                    ImGui::SliderFloat("Height steps", &ds.kitWallStep, 0.0f, 0.15f, "%.3f");
                    ImGui::SetItemTooltip("Each wall tile is 0-4 of these taller than the next, so the tops step up and down.\nBoth wall sliders work with the stone wall faces on or off.");
                    if (ImGui::IsItemDeactivatedAfterEdit())
                        rebuild = true;
                    ImGui::SeparatorText("Dungeon props");
                    if (ImGui::Checkbox("Small props along the walls", &ds.dungeonProps))
                        rebuild = true;
                    ImGui::SetItemTooltip("Barrels, crates, kegs, trunks and candles against the walls; torches, banners,\nplaques and shelves on the wall faces (asset/model/Dungeon).");
                    ImGui::SliderFloat("Amount##dungeon", &ds.dungeonDensity, 0.0f, 3.0f, "%.2f");
                    if (ImGui::IsItemDeactivatedAfterEdit())
                        rebuild = true;
                    ImGui::Checkbox("Wall torches give light", &ds.wallTorches);
                    ImGui::SameLine();
                    ImGui::Text("(%d)", (int)decor.WallLights().size());
                    ImGui::SeparatorText("Ore blocks");
                    ImGui::Checkbox("Ore as rocks with ore pieces", &ds.oreRocks);
                    ImGui::SetItemTooltip("A lumpy grey rock with nuggets (copper, silver, gold) or crystals sticking out.\nThe pieces come off as you mine it. Off: the old tinted cubes.");
                    if (ds.oreRocks)
                    {
                        ImGui::SliderFloat("Ore pieces", &ds.oreAmount, 0.3f, 2.5f, "%.2f");
                        ImGui::SliderFloat("Ore piece size", &ds.orePieceSize, 0.5f, 2.0f, "%.2f");
                    }
                    if (ImGui::Button("Re-place grass") || rebuild)
                        map->RebuildTownDecor();
                    ImGui::SameLine();
                    ImGui::Text("%d props, %d visible, %d draw calls", decor.PropCount(), decor.DrawnLastFrame(), decor.DrawCallsLastFrame());
                }
            }

            // ---- Monsters
            Monsters* monsters = Manager::GetGameObj<Monsters>();
            if (monsters && ImGui::CollapsingHeader("Monsters", ImGuiTreeNodeFlags_DefaultOpen))
            {
                Pickups* loot = Manager::GetGameObj<Pickups>();

                ImGui::Text("Count %d    awake %d    potions on floor %d",
                    monsters->Count(), monsters->AwakeCount(), loot ? loot->CountOf(MatId::Potion) : 0);
                ImGui::Checkbox("Freeze AI", &monsters->Frozen());
                // the 3D models: on / off, and each type's size and height
                ImGui::Checkbox("3D models", &monsters->Use3D());       // off: every monster a sprite
                if (monsters->Use3D())
                {
                    // the models' toon look (the bands are the player's: F1 > Character)
                    ImGui::Checkbox("Toon##models", &monsters->ModelToon());
                    ImGui::SameLine();
                    ImGui::Checkbox("Outline##models", &monsters->ModelOutline());
                    if (monsters->ModelOutline())
                        ImGui::SliderFloat("Outline width##models", &monsters->OutlineWidth(), 0.0f, 0.03f, "%.3f");
                    static int s_ModelType = (int)MonsterType::Slime;
                    if (ImGui::BeginCombo("Model of", kMonster[s_ModelType].name))
                    {
                        for (int t = 0; t < kMonsterTypeCount; t++)
                            if (monsters->HasModel((MonsterType)t) && ImGui::Selectable(kMonster[t].name, t == s_ModelType))
                                s_ModelType = t;
                        ImGui::EndCombo();
                    }
                    const MonsterType mt = (MonsterType)s_ModelType;
                    if (monsters->HasModel(mt))
                    {
                        ImGui::SliderFloat("Model size", &monsters->ModelSize(mt), 0.2f, 3.0f, "%.2f tiles");
                        ImGui::SliderFloat("Model height", &monsters->ModelLift(mt), -0.3f, 1.0f, "%.2f");
                    }
                    else
                        ImGui::TextDisabled("%s: no model (sprite)", kMonster[s_ModelType].name);
                }

                for (int t = 0; t < kMonsterTypeCount; t++)
                {
                    if (t % 2 == 1)
                        ImGui::SameLine();
                    char label[48];
                    snprintf(label, sizeof(label), "+ %s", kMonster[t].name);
                    if (ImGui::Button(label) && player && map)
                    {
                        // Spawn on the first free tile around the player, 3 tiles out if possible
                        const Vector3 p = player->GetPosition();
                        const int px = (int)floorf(p.x), pz = (int)floorf(p.z);
                        int sx = px, sz = pz;
                        const int offsets[8][2] = { { 3,0 },{ -3,0 },{ 0,3 },{ 0,-3 },{ 2,2 },{ -2,2 },{ 2,-2 },{ -2,-2 } };
                        for (const auto& o : offsets)
                            if (map->Get(px + o[0], pz + o[1]) == Tile::Floor) { sx = px + o[0]; sz = pz + o[1]; break; }
                        monsters->Spawn((MonsterType)t, sx + 0.5f, sz + 0.5f);
                        Log("[debug] spawned a %s", kMonster[t].name);
                    }
                }
                if (ImGui::Button("Kill all"))
                {
                    monsters->KillAll();
                    Log("[debug] killed all monsters");
                }
                // C6: statuses on every monster
                if (ImGui::Button("Freeze all"))  { monsters->ApplyStatusAll(Elem::Frost); Log("[debug] froze every monster"); }
                ImGui::SameLine();
                if (ImGui::Button("Burn all"))    { monsters->ApplyStatusAll(Elem::Fire);  Log("[debug] set every monster burning"); }
                ImGui::SameLine();
                if (ImGui::Button("Poison all"))  { monsters->ApplyStatusAll(Elem::Venom); Log("[debug] poisoned every monster"); }
            }

            // ---- Elements (C6)
            if (ImGui::CollapsingHeader("Elements"))
            {
                Elements::Settings& es = Elements::GetSettings();
                ImGui::SliderFloat("Weak multiplier", &es.weakMultiplier, 1.0f, 3.0f, "x%.2f");
                ImGui::SliderFloat("Resist multiplier", &es.resistMultiplier, 0.0f, 1.0f, "x%.2f");
                ImGui::SeparatorText("Fire");
                ImGui::SliderFloat("Burn time", &es.burnTime, 0.5f, 8.0f, "%.1f s");
                ImGui::SliderFloat("Burn tick", &es.burnTick, 0.1f, 2.0f, "%.2f s");
                ImGui::SliderFloat("Burn attack scale", &es.burnAttackScale, 0.0f, 1.0f, "%.2f");
                ImGui::SliderFloat("Burn spread radius", &es.burnSpreadRadius, 0.0f, 5.0f, "%.1f");
                ImGui::SeparatorText("Frost");
                ImGui::SliderInt("Stacks to freeze", &es.freezeStacks, 1, 6);
                ImGui::SliderFloat("Chill speed", &es.chillSpeed, 0.1f, 1.0f, "x%.2f");
                ImGui::SliderFloat("Chill reset", &es.chillReset, 0.5f, 6.0f, "%.1f s");
                ImGui::SliderFloat("Freeze time", &es.freezeTime, 0.2f, 5.0f, "%.1f s");
                ImGui::SliderFloat("Shatter (of max HP)", &es.shatterFraction, 0.0f, 1.0f, "%.2f");
                ImGui::SliderFloat("Shatter radius", &es.shatterRadius, 0.0f, 5.0f, "%.1f");
                ImGui::SeparatorText("Shock");
                ImGui::SliderInt("Chain count", &es.chainCount, 0, 8);
                ImGui::SliderFloat("Chain radius", &es.chainRadius, 0.5f, 6.0f, "%.1f");
                ImGui::SliderFloat("Chain damage", &es.chainFraction, 0.0f, 1.5f, "x%.2f");
                ImGui::SliderFloat("Line time", &es.chainDrawTime, 0.05f, 1.0f, "%.2f s");
                ImGui::SeparatorText("Venom / Earth");
                ImGui::SliderFloat("Poison time", &es.poisonTime, 0.5f, 10.0f, "%.1f s");
                ImGui::SliderFloat("Poison attack scale", &es.poisonAttackScale, 0.0f, 1.0f, "%.2f");
                ImGui::SliderFloat("Earth knockback", &es.knockbackMultiplier, 1.0f, 4.0f, "x%.1f");
                ImGui::SliderFloat("Stagger time", &es.staggerTime, 0.0f, 2.0f, "%.2f s");
                ImGui::SliderFloat("Earth mining", &es.miningMultiplier, 1.0f, 3.0f, "x%.2f");
                ImGui::SliderFloat("Vein delay", &es.veinDelay, 0.02f, 0.5f, "%.2f s");
                if (ImGui::Button("Reset element settings"))
                    es = Elements::Settings();
            }

            // ---- Bag (C1)
            Pickups* pickups = Manager::GetGameObj<Pickups>();
            if (player && ImGui::CollapsingHeader("Bag"))
            {
                Inventory& bag = player->GetBag();
                ImGui::Text("Slots %d / %d used    pickups on floor %d", bag.UsedSlots(), bag.SlotCount(),
                    pickups ? pickups->Count() : 0);

                // Add any material x1 / x10 (anything that does not fit drops at your feet)
                if (ImGui::BeginTable("##addmat", 3, ImGuiTableFlags_SizingFixedFit))
                {
                    for (int m = 0; m < kMatCount; m++)
                    {
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn();
                        ImGui::Text("%s (%d)", kMat[m].name, bag.Count((MatId)m));
                        ImGui::TableNextColumn();
                        ImGui::PushID(m);
                        if (ImGui::SmallButton("+1"))
                            player->AddToBagOrDrop((MatId)m, 1);
                        ImGui::TableNextColumn();
                        if (ImGui::SmallButton("+10"))
                            player->AddToBagOrDrop((MatId)m, 10);
                        ImGui::PopID();
                    }
                    ImGui::EndTable();
                }

                // Drop a slot (tests "not grabbed again until you step away")
                for (int i = 0; i < bag.SlotCount(); i++)
                {
                    const Inventory::Slot s = bag.GetSlot(i);      // a copy: dropping empties the slot
                    if (!s.used)
                        continue;
                    ImGui::PushID(1000 + i);
                    if (ImGui::SmallButton("x"))
                    {
                        Log("[debug] dropped %d %s", s.n, kMat[(int)s.id].name);
                        player->DropBagSlot(i);
                    }
                    ImGui::PopID();
                    ImGui::SameLine();
                    ImGui::Text("slot %d: %s x%d", i + 1, kMat[(int)s.id].name, s.n);
                }

                if (ImGui::Button("Clear bag"))
                {
                    bag.Clear();
                    Log("[debug] emptied the bag");
                }
                ImGui::SameLine();
                if (ImGui::Button("Fill bag (Bag full test)"))
                {
                    bag.Add(MatId::Stone, bag.Room(MatId::Stone));
                    Log("[debug] filled the bag with stone");
                }
                ImGui::SameLine();
                if (ImGui::Button("Spawn copper here") && pickups)
                {
                    const Vector3 p = player->GetPosition();
                    for (int k = 0; k < 3; k++)
                        pickups->Spawn(MatId::Copper, 2, p.x, p.z);
                }

                int slots = bag.SlotCount();
                if (ImGui::SliderInt("Slot count", &slots, kBagSlotsStart, Inventory::kMaxSlots))
                    bag.SetSlotCount(slots);
                Pickups::Settings& ps = Pickups::GetSettings();
                ImGui::SliderFloat("Magnet radius", &ps.magnetRadius, 0.5f, 5.0f, "%.2f");
                ImGui::Checkbox("3D potion bottle", &ps.potion3D);
                ImGui::SameLine();
                ImGui::SetNextItemWidth(120.0f);
                ImGui::SliderFloat("Bottle size", &ps.potionSize, 0.2f, 0.8f, "%.2f");
                if (ps.potion3D)
                {
                    ImGui::SliderFloat("Bottle float", &ps.potionHover, 0.0f, 0.5f, "%.2f");
                    ImGui::SliderFloat("Bottle bob", &ps.potionBob, 0.0f, 0.2f, "%.2f");
                    ImGui::SliderFloat("Bottle spin", &ps.potionSpin, 0.0f, 6.0f, "%.1f rad/s");
                    ImGui::Checkbox("Bottle shine (light + glint)", &ps.potionShine);
                    ImGui::SetItemTooltip("Only the 3 bottles nearest you get a light, so a pile of potions never turns the torches off.");
                }
                ImGui::SliderFloat("Dropped: walk past magnet by", &ps.dropAwayMargin, 0.0f, 3.0f, "%.2f tiles");
                ImGui::SliderFloat("Retry delay (bag full)", &ps.retryDelay, 0.2f, 3.0f, "%.1f s");
            }


            // ---- Crafting (C3)
            if (player && ImGui::CollapsingHeader("Crafting"))
            {
                Crafting::Settings& cs = Crafting::GetSettings();
                ImGui::Checkbox("Free crafting (ignore costs)", &cs.freeCrafting);
                int armor = player->GetArmorTier();
                if (ImGui::SliderInt("Armor tier", &armor, 0, kArmorTierCount - 1, kArmorTier[armor].name))
                    player->SetArmorTier(armor);
                int lamp = player->GetLampTier();
                if (ImGui::SliderInt("Lamp tier", &lamp, 0, kLampTierCount - 1, kLampTier[lamp].name))
                    player->SetLampTier(lamp);
                ImGui::Text("Armor %d    max HP %d    torches on floor %d / %d", player->GetArmor(), player->GetMaxHp(),
                    map ? map->TorchCount() : 0, kTorchMaxPerFloor);
                if (ImGui::Button("Give one of each item"))
                {
                    player->AddToBagOrDrop(MatId::Potion, 1);
                    player->AddToBagOrDrop(MatId::Bomb, 1);
                    player->AddToBagOrDrop(MatId::Torch, 1);
                    Log("[debug] gave a potion, a bomb and a torch");
                }
                for (int i = 0; i < kUpgradeCount; i++)
                    ImGui::Text("%s  %d / %d", kUpgrade[i].name, player->GetUpgradeCount((UpgradeId)i), kUpgrade[i].max);
            }

            // ---- Weapons (C5)
            if (player && ImGui::CollapsingHeader("Weapons"))
            {
                Crafting::Settings& cs = Crafting::GetSettings();
                ImGui::Checkbox("Ignore class lock (debug only)", &cs.ignoreClassLock);
                const WeaponDef& held = player->GetWeaponDef();
                ImGui::Text("Held: %s (%s)   Atk %.0f = base %.0f + %d   Mine %.1f",
                    held.name, kElem[(int)held.elem].name, player->GetAttack(), player->GetBaseAttack(), held.atk,
                    player->GetMinePower());
                WeaponSkills* skills = Manager::GetGameObj<WeaponSkills>();
                if (skills)
                {
                    ImGui::Checkbox("No weapon-skill cooldown", &WeaponSkills::GetSettings().noCooldown);
                    ImGui::SameLine();
                    if (ImGui::Button("Reset skill cooldown"))
                        skills->ResetCooldown();
                    ImGui::Text("Skill: %s   %.1f / %.1f s", kWeaponSkill[(int)player->GetWeapon()].name,
                        skills->GetTimer(), skills->GetCooldown(*player));
                }
                if (ImGui::Button("Give all class weapons"))
                {
                    for (int i = 0; i < kWeaponCount; i++)
                        if (player->CanUseWeapon((WeaponId)i))
                            player->GiveWeapon((WeaponId)i);
                    Log("[debug] gave every weapon this class can hold");
                }
                for (int i = 0; i < kWeaponCount; i++)
                {
                    const WeaponId id = (WeaponId)i;
                    if (!player->CanUseWeapon(id))
                        continue;
                    ImGui::PushID(i);
                    const bool isHeld = player->GetWeapon() == id;
                    if (ImGui::Button(isHeld ? "Held" : "Equip"))
                    {
                        player->GiveWeapon(id);         // equip from here even when not crafted
                        player->EquipWeapon(id);
                    }
                    ImGui::SameLine();
                    ImGui::Text("%s%s", kWeapon[i].name, player->OwnsWeapon(id) ? "" : "  (not owned)");
                    ImGui::PopID();
                }
            }

            // ---- Cards
            Cards* cards = Manager::GetGameObj<Cards>();
            if (cards && player && ImGui::CollapsingHeader("Cards"))
            {
                ImGui::Text("Armor %d   crit %.0f%%   luck %.0f%%", player->GetArmor(),
                    player->GetCrit() * 100.0f, player->GetLuck() * 100.0f);

                bool any = false;
                for (int i = 0; i < kCardCount; i++)
                {
                    const int owned = cards->Owned((CardId)i);
                    if (owned <= 0)
                        continue;
                    const float* rc = kRarityColor[(int)kCard[i].rarity];
                    ImGui::TextColored(ImVec4(rc[0], rc[1], rc[2], 1.0f), "%s x%d", kCard[i].name, owned);
                    any = true;
                }
                if (!any)
                    ImGui::TextDisabled("No cards yet. Each level-up (from kills) lets you pick one.");

                static int addIndex = 0;
                ImGui::SetNextItemWidth(180.0f);
                if (ImGui::BeginCombo("##addcard", kCard[addIndex].name))
                {
                    for (int i = 0; i < kCardCount; i++)
                        if (ImGui::Selectable(kCard[i].name, i == addIndex))
                            addIndex = i;
                    ImGui::EndCombo();
                }
                ImGui::SameLine();
                if (ImGui::Button("Add card"))
                {
                    cards->Grant((CardId)addIndex);
                    Log("[debug] added card %s", kCard[addIndex].name);
                }
                if (ImGui::Button("Force a level-up pick"))
                {
                    player->GainXp(XpToNextLevel(player->GetLevel()) - player->GetXp(), MonsterType::Brute);
                    Log("[debug] forced a level-up (brute odds)");
                }
            }

            // ---- Juice
            if (ImGui::CollapsingHeader("Juice"))
            {
                Juice::Settings& js = Juice::GetSettings();
                auto row = [](const char* name, bool* on, float* strength, float maxValue)
                {
                    ImGui::PushID(name);
                    ImGui::Checkbox(name, on);
                    if (strength)
                    {
                        ImGui::SameLine(150.0f);
                        ImGui::SetNextItemWidth(-1.0f);
                        ImGui::SliderFloat("##strength", strength, 0.0f, maxValue, "%.2f");
                    }
                    ImGui::PopID();
                };
                row("Hit-stop", &js.hitStop, &js.hitStopStrength, 2.0f);
                row("Screen shake", &js.shake, &js.shakeStrength, 3.0f);
                row("Damage numbers", &js.numbers, &js.numberSize, 2.0f);
                row("Debris", &js.debris, &js.debrisAmount, 3.0f);
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::SliderFloat("##debrisSize", &js.debrisSize, 0.02f, 0.2f, "Debris size %.2f");
                row("Block wobble", &js.wobble, &js.wobbleStrength, 3.0f);
                row("Block cracks", &js.cracks, nullptr, 0.0f);
                row("Dust ring", &js.dustRing, nullptr, 0.0f);
                row("Level-up burst", &js.levelUpBurst, nullptr, 0.0f);
                ImGui::SeparatorText("Impact (P2)");
                row("Camera kick", &js.kick, &js.kickStrength, 3.0f);
                row("Impact sparks", &js.sparks, &js.sparkSize, 3.0f);
                row("Slash arc", &js.slash, &js.slashAlpha, 1.0f);
                row("Hit lights", &js.hitLight, nullptr, 0.0f);
                row("Number pop", &js.numberPop, nullptr, 0.0f);
                row("Sound effects", &Sfx::Enabled(), &Sfx::Volume(), 1.0f);
                ImGui::SeparatorText("Getting hit (P3)");
                row("Hurt vignette", &js.hurtVignette, &js.hurtVignetteStrength, 2.0f);
                row("Low-HP pulse", &js.lowHpPulse, nullptr, 0.0f);
                row("Hurt arrow", &js.hurtArrow, nullptr, 0.0f);
                row("Blink i-frames (old)", &js.hurtBlink, nullptr, 0.0f);
                ImGui::SeparatorText("Ambient (P5b)");
                row("Soft embers / dust", &js.motes, &js.moteAmount, 3.0f);
                row("Lamp dust specks", &js.lampDust, &js.lampDustAmount, 1.75f);
                row("Fireflies", &js.fireflies, &js.fireflyAmount, 2.0f);
                if (js.fireflies)
                {
                    ImGui::Indent();
                    ImGui::Checkbox("Fireflies light the floor", &js.fireflyLight);
                    ImGui::SetItemTooltip("The 4 brightest add a small green light.");
                    ImGui::Unindent();
                }
                row("Lamp sway", &js.lampSway, &js.lampSwayStrength, 2.0f);
                row("Death dissolve", &js.deathDissolve, &js.dissolveTime, 1.5f);
                ImGui::TextDisabled("Textured effects (hits, explosions, sword...): F1 > VFX");
                ImGui::Text("Particles: %d / 320   Motes: %d", Juice::ParticleCount(), Juice::MoteCount());
                ImGui::SeparatorText("Performance (P6)");
                row("Instancing (one draw per batch)", &js.instancing, nullptr, 0.0f);
                if (js.instancing && !Juice::InstancingReady())
                    ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.4f, 1.0f), "instancedVS.cso missing: rebuild");
                ImGui::Text("Debris + mote draw calls: %d", Juice::DrawCalls());
            }

            // ---- VFX (its own class: VFX.h, sword part in VFXSword.cpp)
            if (ImGui::CollapsingHeader("VFX"))
                VFX::DrawDebugUI();

            // ---- Post-processing (P5)
            if (ImGui::CollapsingHeader("Post FX"))
            {
                PostFX::Settings& ps = PostFX::GetSettings();
                ImGui::Checkbox("Post-processing (HDR)", &ps.enabled);
                if (ps.enabled && !PostFX::Active())
                    ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.4f, 1.0f), "Shaders missing: rebuild (shader\\post*.hlsl)");
                ImGui::Checkbox("Bloom", &ps.bloom);
                ImGui::SliderFloat("Bloom strength", &ps.bloomIntensity, 0.0f, 3.0f, "%.2f");
                ImGui::SliderFloat("Bloom threshold", &ps.bloomThreshold, 0.3f, 2.0f, "%.2f");
                ImGui::SliderFloat("Bloom knee", &ps.bloomKnee, 0.0f, 1.0f, "%.2f");
                const char* toneMaps[] = { "Off (clip)", "Soft (keeps the look)", "ACES filmic" };
                ImGui::Combo("Tone map", &ps.toneMap, toneMaps, 3);
                ImGui::SliderFloat("Exposure", &ps.exposure, 0.3f, 3.0f, "%.2f");
                ImGui::SliderFloat("Saturation", &ps.saturation, 0.0f, 2.0f, "%.2f");
                ImGui::SliderFloat("Contrast", &ps.contrast, 0.5f, 1.5f, "%.2f");
                ImGui::SliderFloat("Vignette", &ps.vignette, 0.0f, 1.0f, "%.2f");
                ImGui::Checkbox("Hurt colour split", &ps.chroma);
                ImGui::SameLine();
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::SliderFloat("##chroma", &ps.chromaStrength, 0.0f, 3.0f, "%.2f");
                if (ImGui::Button("Test pulse"))
                    PostFX::Pulse(6.0f);
                // toon outline from the depth buffer (the game only, not title / class select)
                ImGui::Checkbox("Outline (toon ink lines)", &ps.outline);
                if (ps.outline)
                {
                    ImGui::SliderFloat("Line strength", &ps.outlineStrength, 0.0f, 1.0f, "%.2f");
                    ImGui::SliderFloat("Line sensitivity", &ps.outlineThreshold, 0.002f, 0.1f, "%.3f (lower = more)");
                    ImGui::SliderFloat("Line width", &ps.outlineWidth, 1.0f, 3.0f, "%.0f px at 720p");
                    ImGui::SliderFloat("Line fade start", &ps.outlineFadeStart, 5.0f, 40.0f, "%.0f");
                    ImGui::SliderFloat("Line fade end", &ps.outlineFadeEnd, 6.0f, 60.0f, "%.0f");
                }
                ImGui::Checkbox("FXAA anti-aliasing (P5b)", &ps.fxaa);
                if (ps.fxaa && PostFX::Active() && !PostFX::FxaaReady())
                    ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.4f, 1.0f), "fxaaPS.cso missing: rebuild");
            }

            // ---- Character template (P4)
            if (ImGui::CollapsingHeader("Character"))
            {
                CharacterSettings& cs = GetCharacterSettings();
                ImGui::Checkbox("Held weapons", &cs.weapons);
                ImGui::Checkbox("Legs run under attacks", &cs.legLayer);
                ImGui::Checkbox("Smooth turning", &cs.smoothTurn);
                ImGui::SameLine();
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::SliderFloat("##turn", &cs.turnSpeed, 4.0f, 40.0f, "%.0f rad/s");
                ImGui::SeparatorText("Shading (P5)");
                ImGui::Checkbox("Toon bands", &cs.toon);
                ImGui::SameLine();
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::SliderFloat("##bands", &cs.toonBands, 1.0f, 6.0f, "%.0f bands");
                ImGui::SliderFloat("Band softness", &cs.toonSoftness, 0.0f, 0.5f, "%.2f");
                ImGui::Checkbox("Rim light", &cs.rim);
                ImGui::SameLine();
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::SliderFloat("##rim", &cs.rimStrength, 0.0f, 2.0f, "%.2f");
                ImGui::SliderFloat("Rim thinness", &cs.rimPower, 1.0f, 8.0f, "%.1f");
                ImGui::SliderFloat("Minimum light", &cs.minLight, 0.0f, 0.6f, "%.2f");
                ImGui::Checkbox("Outline", &cs.outline);
                ImGui::SameLine();
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::SliderFloat("##outline", &cs.outlineWidth, 0.001f, 0.02f, "%.3f");
                ImGui::Checkbox("Weapon toon", &cs.weaponToon);
                ImGui::SameLine();
                ImGui::Checkbox("Weapon outline", &cs.weaponOutline);
                ImGui::Checkbox("See player behind walls", &cs.silhouette);
                const char* styles[] = { "Dither (pixel holes)", "Flat class colour" };
                ImGui::Combo("Behind-wall style", &cs.silhouetteStyle, styles, 2);
                if (cs.silhouetteStyle == 1)
                    ImGui::SliderFloat("Flat opacity", &cs.silhouetteAlpha, 0.0f, 1.0f, "%.2f");

                // Moving hair: springs on the hair below the head (AnimationModel::SetHair)
                ImGui::SeparatorText("Hair");
                {
                    HairPhysics& hp = AnimationModel::HairSettings();
                    AnimationModel* body = player ? player->GetAnimationModel() : nullptr;
                    if (body && body->HasHair())
                        ImGui::Text("%d hair vertices swing", body->GetHairVertexCount());
                    else
                        ImGui::TextDisabled("This character has no moving hair.");
                    ImGui::Checkbox("Hair moves", &hp.enabled);
                    ImGui::SameLine();
                    ImGui::Checkbox("Hair stays out of body", &hp.collide);
                    ImGui::SliderFloat("Swing amount", &hp.amount, 0.0f, 1.0f, "%.2f");
                    if (body && player)
                    {
                        CharacterDef& chh = CharacterTable()[(int)player->GetClass()];
                        if (ImGui::SliderFloat("This character's swing", &chh.hairSwing, 0.0f, 1.5f, "%.2f"))
                            body->SetHairSwing(chh.hairSwing);
                    }
                    ImGui::SliderFloat("Stiffness", &hp.stiffness, 10.0f, 300.0f, "%.0f");
                    ImGui::SliderFloat("Bounce damping", &hp.damping, 0.0f, 30.0f, "%.1f");
                    ImGui::SliderFloat("Trail (air drag)", &hp.drag, 0.0f, 5.0f, "%.2f");
                    ImGui::SliderFloat("Gravity", &hp.gravity, 0.0f, 15.0f, "%.1f");
                    ImGui::SliderFloat("Max swing", &hp.maxAngle, 5.0f, 90.0f, "%.0f deg");
                    ImGui::SliderFloat("Idle wind", &hp.wind, 0.0f, 3.0f, "%.2f");
                    if (ImGui::Button("Reset hair") && body)
                        body->ResetHair();
                    ImGui::SameLine();
                    if (ImGui::Button("Hair defaults"))
                        hp = HairPhysics();
                }

                if (AnimationModel* body = player ? player->GetAnimationModel() : nullptr)
                {
                    CharacterDef& chr = CharacterTable()[(int)player->GetClass()];
                    if (ImGui::SliderFloat("Stand up (deg)", &chr.rootPitch, -180.0f, 180.0f, "%.0f"))
                        body->SetRootPitch(chr.rootPitch);
                    ImGui::TextDisabled("Turns the whole body about X. Mage (Tripo rig): -90 or 90");
                }

                if (player)
                {
                    // Live tuning of the held weapon; copy the numbers into CharacterData.h when happy
                    bool dual = false;
                    const WeaponMesh mesh = WeaponMeshFor(player->GetWeapon(), &dual);
                    dual = dual && CharacterTable()[(int)player->GetClass()].dualWield;
                    if (mesh == WeaponMesh::None)
                        ImGui::TextDisabled("This weapon has no mesh yet.");
                    else
                    {
                        WeaponMeshDef& wm = WeaponMeshTable()[(int)mesh];
                        CharacterDef& ch = CharacterTable()[(int)player->GetClass()];
                        ImGui::SeparatorText(player->GetWeaponDef().name);
                        ImGui::SliderFloat("Length", &wm.length, 0.1f, 1.5f, "%.2f");
                        ImGui::DragFloat3("Grip (mesh)", wm.grip, 0.005f, -1.0f, 1.0f, "%.3f");
                        ImGui::DragFloat3("Right rot", wm.right, 0.5f, -180.0f, 180.0f, "%.1f");
                        ImGui::DragFloat3("Right palm", ch.rightGrip, 0.001f, -0.2f, 0.2f, "%.4f");
                        ImGui::DragFloat3("Walk rot", ch.walkWeaponRot, 0.5f, -180.0f, 180.0f, "%.1f");
                        ImGui::SameLine(); ImGui::TextDisabled("(while walking)");
                        ImGui::SliderFloat("Walk upright", &ch.walkUpright, 0.0f, 1.0f, "%.2f");
                        ImGui::DragFloat3("Idle rot", ch.idleWeaponRot, 0.5f, -180.0f, 180.0f, "%.1f");
                        ImGui::SameLine(); ImGui::TextDisabled("(standing still)");
                        ImGui::Checkbox("Idle rot in attacks", &ch.idleRotInAttack);
                        ImGui::Checkbox("Reverse grip", &ch.reverseGrip);
                        if (dual)
                        {
                            ImGui::DragFloat3("Left rot", wm.left, 0.5f, -180.0f, 180.0f, "%.1f");
                            ImGui::DragFloat3("Left palm", ch.leftGrip, 0.001f, -0.2f, 0.2f, "%.4f");
                        }
                        ImGui::TextDisabled("rot = pitch, yaw, roll (degrees)");

                        // Copy every value above as text, ready to paste back into CharacterData.h
                        // (the weapon line as written in WeaponMeshTable, then this class's grip values)
                        if (ImGui::Button("Copy to clipboard"))
                        {
                            std::string file = wm.file ? wm.file : "";
                            std::string escaped;
                            for (char c : file)
                            {
                                escaped += c;
                                if (c == '\\')
                                    escaped += '\\';      // as the path is written in the source
                            }
                            char text[1024];
                            snprintf(text, sizeof(text),
                                "// %s - %s (F1 > Character)\n"
                                "{ \"%s\", { %.3ff, %.3ff, %.3ff }, %.2ff, { %.1ff, %.1ff, %.1ff }, { %.1ff, %.1ff, %.1ff } },\n"
                                "rightGrip { %.4ff, %.4ff, %.4ff }  leftGrip { %.4ff, %.4ff, %.4ff }\n"
                                "walkWeaponRot { %.1ff, %.1ff, %.1ff }  walkUpright %.2ff  reverseGrip %s\n"
                                "idleWeaponRot { %.1ff, %.1ff, %.1ff }  idleRotInAttack %s\n",
                                kClass[(int)player->GetClass()].name, player->GetWeaponDef().name,
                                escaped.c_str(), wm.grip[0], wm.grip[1], wm.grip[2], wm.length,
                                wm.right[0], wm.right[1], wm.right[2], wm.left[0], wm.left[1], wm.left[2],
                                ch.rightGrip[0], ch.rightGrip[1], ch.rightGrip[2],
                                ch.leftGrip[0], ch.leftGrip[1], ch.leftGrip[2],
                                ch.walkWeaponRot[0], ch.walkWeaponRot[1], ch.walkWeaponRot[2],
                                ch.walkUpright, ch.reverseGrip ? "true" : "false",
                                ch.idleWeaponRot[0], ch.idleWeaponRot[1], ch.idleWeaponRot[2], ch.idleRotInAttack ? "true" : "false");
                            ImGui::SetClipboardText(text);
                            DebugUI::Log("Weapon values copied to the clipboard.");
                        }
                        ImGui::SameLine();
                        ImGui::TextDisabled("paste them in chat or into CharacterData.h");
                    }
                }
            }

            // ---- Lighting (M7)
            if (ImGui::CollapsingHeader("Lighting"))
            {
                Lighting::Settings& ls = Lighting::GetSettings();
                ImGui::Text("Lights: %d requested, %d used (max 16)", Lighting::LightsRequested(), Lighting::LightsUsed());
                ImGui::Checkbox("Lighting on", &ls.enabled);
                ImGui::ColorEdit3("Ambient", ls.ambient);
                ImGui::SliderFloat("Lamp radius", &ls.lampRadius, 2.0f, 14.0f, "%.1f");
                ImGui::SliderFloat("Lamp intensity", &ls.lampIntensity, 0.0f, 5.0f, "%.2f");
                ImGui::Checkbox("Flicker", &ls.flicker);
                ImGui::SameLine();
                ImGui::SetNextItemWidth(120.0f);
                ImGui::SliderFloat("Strength##flicker", &ls.flickerStrength, 0.0f, 4.0f, "%.1f");
                ImGui::Checkbox("Fog", &ls.fog);
                ImGui::SliderFloat("Fog start", &ls.fogStart, 0.0f, 30.0f, "%.1f");
                ImGui::SliderFloat("Fog end", &ls.fogEnd, 1.0f, 40.0f, "%.1f");
                // world toon: lamp, torch and moon light in hard bands (the ambient stays smooth)
                ImGui::Checkbox("Toon world", &ls.toon);
                if (ls.toon)
                {
                    ImGui::SliderFloat("Bands##world", &ls.toonBands, 1.0f, 8.0f, "%.0f");
                    ImGui::SliderFloat("Edge softness##world", &ls.toonSoftness, 0.0f, 0.5f, "%.2f");
                }
                ImGui::Separator();
                ImGui::Checkbox("Fog of war", &ls.fogOfWar);
                ImGui::SliderFloat("View = lamp +", &ls.viewExtra, 0.0f, 6.0f, "%.1f tiles");
                ImGui::SliderFloat("Seen brightness", &ls.seenBrightness, 0.0f, 1.0f, "%.2f");
                // Fog-of-war polish
                ImGui::SliderFloat("Fog fade speed", &ls.fogFadeSpeed, 0.0f, 20.0f, "%.1f /s (0 = instant)");
                ImGui::ColorEdit3("Remembered tint", ls.seenTint);
                ImGui::SliderFloat("Tint strength", &ls.seenTintStrength, 0.0f, 1.0f, "%.2f");
                ImGui::Checkbox("Clean wall edges", &ls.fogWallEdges);
                ImGui::SliderFloat("Monster / loot fade", &ls.objectFadeSpeed, 0.0f, 20.0f, "%.1f /s (0 = instant)");
                if (ImGui::Button("Reveal map") && map)
                {
                    map->RevealAll();
                    Log("[debug] map revealed");
                }
                ImGui::SameLine();
                if (ImGui::Button("Test flash at player") && player)
                {
                    const Vector3 p = player->GetPosition();
                    Lighting::Flash(p.x, 1.2f, p.z, 6.0f, 0xffa050, 5.0f);
                }
            }

            // ---- Shadows: the lamp is the main shadow caster; the moon is optional and faint
            if (ImGui::CollapsingHeader("Shadows"))
            {
                ShadowMap::Settings& ss = ShadowMap::GetSettings();

                ImGui::Checkbox("Lamp shadows (cube map, 6 extra passes)", &ss.lampShadows);
                const int sizes[3] = { 256, 512, 1024 };
                const char* sizeNames[3] = { "256", "512", "1024" };
                int sizeIndex = ss.lampFaceSize == 256 ? 0 : (ss.lampFaceSize == 1024 ? 2 : 1);
                if (ImGui::Combo("Lamp face size", &sizeIndex, sizeNames, 3))
                    ss.lampFaceSize = sizes[sizeIndex];
                ImGui::SliderFloat("Lamp bias", &ss.lampBias, 0.0f, 0.15f, "%.3f");
                ImGui::SliderFloat("Slope bias (all shadows)", &ss.slopeBias, 0.0f, 6.0f, "%.2f");

                if (ImGui::TreeNode("Moon (faint light from above, off by default)"))
                {
                    ImGui::Checkbox("Moon shadows", &ss.enabled);
                    ImGui::SameLine();
                    ImGui::Checkbox("3x3 PCF", &ss.pcf);
                    ImGui::SliderFloat("Moon intensity", &ss.moonIntensity, 0.0f, 2.0f, "%.2f");
                    ImGui::SliderFloat3("Moon direction", ss.moonDir, -12.0f, 12.0f, "%.1f");
                    ImGui::ColorEdit3("Moon colour", ss.moonColor);
                    ImGui::SliderFloat("Ambient in shadow", &ss.shadowedAmbient, 0.0f, 1.0f, "%.2f");
                    ImGui::SliderFloat("Moon bias", &ss.bias, 0.0f, 0.01f, "%.4f");
                    ImGui::SliderFloat("Box half size", &ss.boxHalfSize, 6.0f, 40.0f, "%.1f");
                    ImGui::TextDisabled("Moon shadow map (depth, red = far):");
                    ImGui::Image((ImTextureID)(intptr_t)ShadowMap::GetSRV(), ImVec2(160.0f, 160.0f));
                    ImGui::TreePop();
                }
            }


            // ---- Save
            if (ImGui::CollapsingHeader("Save"))
            {
                const SaveData::RecordsData& r = SaveData::Records();
                ImGui::Text("Deepest floor %d    runs %d", r.deepestFloor, r.runs);
                ImGui::Text("By class: Warrior %d  Miner %d  Mage %d  Rogue %d",
                            r.deepestByClass[0], r.deepestByClass[1], r.deepestByClass[2], r.deepestByClass[3]);
                ImGui::TextWrapped("Last: %s", SaveData::LastStatus());
                if (ImGui::Button("Open save folder"))
                    ShellExecuteW(nullptr, L"open", SaveData::Folder(), nullptr, nullptr, SW_SHOWNORMAL);
                ImGui::SameLine();
                if (ImGui::Button("Reset records"))
                {
                    SaveData::ResetRecords();
                    Log("[debug] records reset");
                }
            }

            // ---- Frame rate (FrameRate.h): the game logic stays at 60 updates a second
            // ---- Screen: resolution and window mode (saved in settings.json)
            if (ImGui::CollapsingHeader("Screen", ImGuiTreeNodeFlags_DefaultOpen))
            {
                Screen::Settings& sc = Screen::GetSettings();
                static const char* kModes[] = { "Windowed", "Borderless fullscreen" };
                int mode = (int)sc.mode;
                if (ImGui::Combo("Mode", &mode, kModes, 2))
                {
                    sc.mode = (Screen::Mode)mode;
                    Screen::RequestApply();
                    SaveData::SaveSettings();
                }
                // Windowed resolutions that fit this monitor (borderless always uses the monitor's size)
                const int count = Screen::ResolutionCount();
                char preview[32];
                snprintf(preview, sizeof(preview), "%d x %d", sc.width, sc.height);
                ImGui::BeginDisabled(sc.mode == Screen::Mode::Borderless);
                if (ImGui::BeginCombo("Resolution", preview))
                {
                    for (int i = 0; i < count; i++)
                    {
                        int w, h;
                        Screen::GetResolution(i, w, h);
                        char item[32];
                        snprintf(item, sizeof(item), i == count - 1 ? "%d x %d (monitor)" : "%d x %d", w, h);
                        const bool selected = w == sc.width && h == sc.height;
                        if (ImGui::Selectable(item, selected))
                        {
                            sc.width = w;
                            sc.height = h;
                            Screen::RequestApply();
                            SaveData::SaveSettings();
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::EndDisabled();
                ImGui::Text("Drawing at %d x %d", SCREEN_WIDTH, SCREEN_HEIGHT);
            }

            // ---- Mouse aim
            if (ImGui::CollapsingHeader("Mouse"))
            {
                MouseAim::Settings& ms = MouseAim::GetSettings();
                ImGui::Checkbox("Mouse aim", &ms.enabled);
                ImGui::SliderFloat("Back to auto-aim after", &ms.idleSeconds, 0.5f, 10.0f, "%.1f s idle");
                ImGui::Checkbox("Show aim ring", &ms.showMarker);
                ImGui::Checkbox("Hold to aim throws", &ms.holdToAim);
                ImGui::SetItemTooltip("Bombs (E), Dynamite, Meteor, Toxic Cloud, Blink: hold the key, release to throw.\nOff: thrown the moment you press.");
                ImGui::Checkbox("Show throw range", &ms.showRange);
                ImGui::SetItemTooltip("While aiming: a ring of how far you can throw, and the landing area at the cursor.");
                float ax = 0.0f, az = 0.0f;
                const bool hit = MouseAim::GetPoint(ax, az);
                ImGui::Text("Cursor %d, %d   floor %s %.1f, %.1f   %s", Input::GetMouseX(), Input::GetMouseY(),
                    hit ? "" : "(none)", ax, az, MouseAim::Active() ? "mouse aim" : "auto-aim");
            }

            if (ImGui::CollapsingHeader("Frame rate", ImGuiTreeNodeFlags_DefaultOpen))
            {
                FrameRate::Settings& fr = FrameRate::GetSettings();
                static const int   kLimits[] = { 30, 60, 120, 144, 165, 240, 0 };
                static const char* kNames[]  = { "30", "60", "120", "144", "165", "240", "Unlimited" };
                int current = 6;
                for (int i = 0; i < 7; i++)
                    if (kLimits[i] == fr.limit)
                        current = i;
                if (ImGui::Combo("FPS limit", &current, kNames, 7))
                {
                    fr.limit = kLimits[current];
                    SaveData::SaveSettings();       // remembered in settings.json
                }
                if (ImGui::Checkbox("VSync (cap at the monitor's refresh rate)", &fr.vsync))
                    SaveData::SaveSettings();
                ImGui::Text("FPS %.0f   (game logic %.0f updates/s)", FrameRate::Fps(),
                    FrameRate::kUpdatesPerSecond);
            }

            // ---- GPU stats: vertices, triangles, pixel shader runs, GPU time, memory (GPU queries)
            if (ImGui::CollapsingHeader("GPU stats", ImGuiTreeNodeFlags_DefaultOpen))
                GpuStats::DrawUI();

            // ---- Profiler: where the frame time goes (CPU per object, GPU wait in Present)
            if (ImGui::CollapsingHeader("Profiler"))
                Manager::DrawProfilerUI();

            // ---- Render
            if (ImGui::CollapsingHeader("Render"))
            {
                ImGui::TextDisabled("Language: in the Options menu (Esc)");     // C9: moved there
                ImGui::ColorEdit3("Clear colour", Renderer::GetClearColor());
                // Frustum culling: off draws everything, to compare the numbers and the frame rate
                Culling::Settings& cs = Culling::GetSettings();
                ImGui::Checkbox("Frustum culling", &cs.enabled);
                ImGui::SameLine();
                ImGui::SetNextItemWidth(120.0f);
                ImGui::SliderFloat("Margin", &cs.margin, 0.0f, 2.0f, "%.2f");
                const Culling::Stats& st = Culling::LastFrame();
                ImGui::Text("Last frame: %d tested, %d culled (%.0f%%), all passes", st.tested, st.culled,
                    st.tested > 0 ? 100.0f * st.culled / st.tested : 0.0f);
                ImGui::Checkbox("ImGui demo window", &g_ShowDemo);
            }

            // ---- Log (newest first)
            if (ImGui::CollapsingHeader("Log", ImGuiTreeNodeFlags_DefaultOpen))
            {
                ImGui::BeginChild("log", ImVec2(0.0f, 160.0f), ImGuiChildFlags_Borders);
                for (int i = 0; i < g_LogCount; i++)
                {
                    const int index = (g_LogHead - 1 - i + kLogLines) % kLogLines;
                    ImGui::TextUnformatted(g_Log[index]);
                }
                ImGui::EndChild();
            }
        }
        ImGui::End();
    }

    ImGui::Render();
    g_HasDrawData = true;
}

// Every drawn frame: the UI finished by the last update. With more frames than updates the
// same UI is drawn again, which is fine: it only changes when the game updates.
void DebugUI::Draw()
{
    if (g_HasDrawData)
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
}

