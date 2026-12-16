// Prompts.cpp
// Stairs: "Stay and mine" or "Descend" (heals 15%, next floor, records the deepest floor).
// Restart (R): same class, new class, or keep playing (Esc). Death: run stats and retry.

#include "main.h"
#include "renderer.h"
#include "manager.h"
#include "input.h"
#include "Prompts.h"
#include "Player.h"
#include "TileMap.h"
#include "Cards.h"
#include "Fade.h"
#include "Loading.h"
#include "Game.h"
#include "ClassSelect.h"
#include "GameState.h"
#include "DebugUI.h"
#include "SaveData.h"
#include "Text.h"
#include "OptionsMenu.h"
#include "Camera.h"
#include "FrameRate.h"
#include "Monsters.h"
#include "Projectiles.h"
#include <cmath>
#include <cfloat>

#include "imgui/imgui.h"

namespace
{
    bool g_RestartRequested = false;        // C9: Options "Restart run"
    bool g_SkipTutorialAsk = false;         // the tutorial was skipped: the fresh town does not ask again

    // A centred, fixed window for one prompt (scaled by the Options UI scale).
    bool BeginPrompt(const char* id, float width, float height)
    {
        width *= UiScale();
        height *= UiScale();
        ImGui::SetNextWindowPos(ImVec2((SCREEN_WIDTH - width) * 0.5f, (SCREEN_HEIGHT - height) * 0.5f));
        ImGui::SetNextWindowSize(ImVec2(width, height));
        const bool open = ImGui::Begin(id, nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar);
        UiTheme::WindowFrame();
        ImGui::PushFont(NULL, 20.0f);
        return open;
    }

    void EndPrompt()
    {
        ImGui::PopFont();
        ImGui::End();
    }

    // Treasure Map: deep red with a cream outline (or the colour given, 0xRRGGBB); icon: a
    // Deepvein_UI icon before it, as high as the text (the prompts' heights are fixed)
    void PromptTitle(const char* text, unsigned int rgb = UiTheme::kDeepRed, const char* icon = nullptr)
    {
        ImGui::PushFont(NULL, 30.0f);
        if (icon)
            UiTheme::GameIconText(icon, ImGui::GetTextLineHeight());
        UiTheme::Title(text, rgb);
        ImGui::PopFont();
        ImGui::Spacing();
    }

    // Two buttons side by side; returns 1 or 2 when clicked, 0 otherwise.
    // aIcons / bIcons: each button's key icons (UiTheme::Icons spec), nullptr for none
    int TwoButtons(const char* a, const char* b, const char* aIcons = nullptr, const char* bIcons = nullptr)
    {
        const float w = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
        int pressed = 0;
        if (UiTheme::IconButton(a, aIcons ? aIcons : "", w, 44.0f)) pressed = 1;
        ImGui::SameLine();
        if (UiTheme::IconButton(b, bIcons ? bIcons : "", w, 44.0f)) pressed = 2;
        return pressed;
    }
}

void Prompts::RequestRestart() { g_RestartRequested = true; }

void Prompts::Init()
{
    m_Layer = 4;
    m_State = State::None;
    PromptOpen() = false;
    g_RestartRequested = false;
}

void Prompts::Update()
{
    Player* player = Manager::GetGameObj<Player>();
    TileMap* map = Manager::GetGameObj<TileMap>();
    Cards* cards = Manager::GetGameObj<Cards>();
    if (!player || !map)
        return;

    const float dt = 1.0f / 60.0f;

    if (m_Leaving)
    {
        PromptOpen() = true;        // keep everything frozen until the scene changes
        return;
    }

    // Stairs: the loading screen fades in, the next floor is built behind it, then it fades out
    if (m_State == State::Descending)
    {
        PromptOpen() = true;        // frozen while it shows
        if (m_Loading.Update())
            BuildNextFloor();
        if (!m_Loading.Busy())
        {
            m_State = State::None;
            PromptOpen() = false;
        }
        return;
    }

    // Every run starts in the town with "Tutorial: Play / Skip"
    if (!m_TutAsked && map->IsTown() && m_State == State::None && !player->IsDead())
    {
        m_TutAsked = true;
        if (g_SkipTutorialAsk)
            g_SkipTutorialAsk = false;      // restarted by Skip tutorial: straight into the normal run
        else
            m_State = State::TutorialAsk;
    }

    const bool tutorial = TutorialRun();
    if (tutorial)
    {
        UpdateTutorial();
        if (g_RestartRequested)
        {
            // Options "Skip tutorial": a fresh town as if Skip was picked at the start (no tutorial
            // ore, slimes or loot; Level 1, no cards, an empty bag). Not a finished run in the records.
            g_RestartRequested = false;
            g_SkipTutorialAsk = true;
            m_State = State::None;
            m_Leaving = true;
            PromptOpen() = true;            // frozen until the new town loads
            Loading::Go(new Game(), Game::LoadAssets);      // SelectedClass() is unchanged
            return;
        }
    }

    if (m_State == State::None)
    {
        if (player->IsDead())
        {
            m_DeathTimer += dt;
            if (m_DeathTimer >= 0.9f)
            {
                if (tutorial)
                {
                    // The tutorial: no death screen, no record; back on your feet at the start
                    m_DeathTimer = 0.0f;
                    player->Respawn(map->GetStartPosition());
                    DebugUI::Log("%s", Tr("You wake up at the start. Try again!"));
                }
                else
                {
                    SaveData::RecordRunEnd(player->GetClass(), map->GetFloor());   // +1 run, deepest floor
                    m_State = State::Death;
                }
            }
        }
        else if (!cards || !cards->IsPicking())     // queued card picks come first
        {
            if (map->IsStairs(player->GetPosition()))
            {
                if (!m_StairLock)
                {
                    if (!tutorial)
                        m_State = State::Stairs;
                    else if (m_TutStep == TutGate)
                        m_State = State::TutorialDone;
                    else
                    {
                        m_TutNotYet = 2.5f;     // the gate stays shut until the other steps are done
                        m_StairLock = true;
                    }
                }
            }
            else
                m_StairLock = false;

            if (!tutorial && m_State == State::None && !CraftMenuOpen() && !OptionsOpen() &&
                (Input::GetKeyTrigger('R') || g_RestartRequested))
                m_State = State::Restart;
            g_RestartRequested = false;
        }
    }

    PromptOpen() = m_State != State::None;
    if (tutorial && m_State == State::None)
        DrawTutorialPanel();

    switch (m_State)
    {
    case State::TutorialAsk:      DrawTutorialAsk();      break;
    case State::TutorialControls: DrawTutorialControls(); break;
    case State::TutorialDone:     DrawTutorialDone();     break;
    case State::Stairs:  DrawStairs();  break;
    case State::Restart: DrawRestart(); break;
    case State::Death:   DrawDeath();   break;
    default: break;
    }
}

// ---------------------------------------------------------------- actions

void Prompts::Uninit()
{
    m_Loading.Release();
    GameObject::Uninit();
}

void Prompts::Descend()
{
    m_State = State::Descending;
    m_Loading.Start();
}

void Prompts::BuildNextFloor()
{
    Player* player = Manager::GetGameObj<Player>();
    TileMap* map = Manager::GetGameObj<TileMap>();
    if (!player || !map)
        return;

    const bool fromTown = map->IsTown();
    if (!fromTown)
        player->Heal((int)ceilf(player->GetMaxHp() * 0.15f));
    map->Generate(map->GetSeed(), map->GetFloor() + 1);
    player->SetPosition(map->GetStartPosition());
    if (Projectiles* projectiles = Manager::GetGameObj<Projectiles>())
        projectiles->Clear();       // shots, bombs and queued blasts stay on the floor they were made on
    SaveData::RecordFloor(player->GetClass(), map->GetFloor());

    if (fromTown)
        DebugUI::Log("You step into the dungeon.");
    else
        DebugUI::Log("Floor %d. The air feels more hostile.", map->GetFloor());

    m_StairLock = false;            // the loading screen fades out next (Update), then play goes on
}

void Prompts::RestartRun(bool sameClass)
{
    // Restarting a live run also counts as a finished run (the death screen counted already)
    Player* player = Manager::GetGameObj<Player>();
    TileMap* map = Manager::GetGameObj<TileMap>();
    if (m_State == State::Restart && player && map)
        SaveData::RecordRunEnd(player->GetClass(), map->GetFloor());

    m_State = State::None;
    m_Leaving = true;
    if (sameClass)
        Loading::Go(new Game(), Game::LoadAssets);      // SelectedClass() is unchanged
    else
        Loading::Go(new ClassSelect(), ClassSelect::LoadAssets);
}

// ---------------------------------------------------------------- the tutorial

namespace
{
    // The marker for the Move step: 4 tiles up the path from the start
    Vector3 TutorialMoveSpot(const TileMap& map)
    {
        const Vector3 s = map.GetStartPosition();
        return Vector3(s.x, 0.0f, s.z + 4.0f);
    }
}

void Prompts::StartTutorial()
{
    TileMap* map = Manager::GetGameObj<TileMap>();
    Monsters* monsters = Manager::GetGameObj<Monsters>();
    if (Player* player = Manager::GetGameObj<Player>())
    {
        player->SaveTutorialStart();        // put back when the tutorial ends
        player->SetHasLantern(false);       // the tutorial's craft step makes the Old Lantern
    }
    TutorialRun() = true;
    m_TutStep = TutControls;
    FrameRate::SetSceneCap(0);              // no 60 cap in the tutorial: the Options FPS limit / VSync decide
    if (map)
    {
        map->PlaceTutorialOre();
        if (monsters)
            monsters->SpawnTutorialSlimes(*map);
    }
    m_State = State::TutorialControls;
    DebugUI::Log("%s", Tr("Tutorial started."));
}

void Prompts::EndTutorial(bool finished)
{
    if (finished)
    {
        SaveData::Settings().tutorialDone = true;   // from now on Skip is the default choice
        SaveData::SaveSettings();
    }
    TutorialRun() = false;

    if (!finished)
        FrameRate::SetSceneCap(60);         // skipped, still in the town: its 60 cap is back (the dungeon has none)

    // The real run starts fresh: Level 1, no cards (and their effects undone), the Potion Pouch
    // potions taken back. The lantern and the rest of the bag stay.
    Player* player = Manager::GetGameObj<Player>();
    Cards* cards = Manager::GetGameObj<Cards>();
    if (player && cards)
    {
        const int pouch = 2 * cards->Owned(CardId::PotionPouch);
        const int take = std::min(pouch, player->GetBag().Count(MatId::Potion));
        if (take > 0)
            player->GetBag().Take(MatId::Potion, take);
        cards->ClearAll();
    }
    if (player)
        player->RestoreTutorialStart();
    DebugUI::Log("%s", Tr(finished ? "Level and cards reset for the real run." : "Tutorial skipped. Level and cards reset."));
}

void Prompts::DrawTutorialAsk()
{
    if (BeginPrompt("tutorial ask", 480.0f, 230.0f))
    {
        PromptTitle(Tr("Tutorial"), UiTheme::kDeepRed, "tutorial");
        ImGui::TextWrapped("%s", Tr("Learn the controls, fighting, mining and crafting here in the town before the dungeon?"));
        ImGui::Spacing();
        // Play is the default until the tutorial was finished once, then Skip (Enter / A picks it)
        const bool skipFirst = SaveData::Settings().tutorialDone;
        const float w = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
        const bool play = UiTheme::IconButton(Tr("Play"), UiTheme::PickIcons("[1]", ""), w, 44.0f);
        if (!skipFirst)
            ImGui::SetItemDefaultFocus();
        ImGui::SameLine();
        const bool skip = UiTheme::IconButton(Tr("Skip"), UiTheme::PickIcons("[2]", ""), w, 44.0f);
        if (skipFirst)
            ImGui::SetItemDefaultFocus();
        const bool enter = Input::GetKeyTrigger(VK_RETURN);    // the controller's A goes through ImGui instead
        if (play || Input::GetKeyTrigger('1') || (enter && !skipFirst))
            StartTutorial();
        else if (skip || Input::GetKeyTrigger('2') || (enter && skipFirst))
        {
            m_State = State::None;
            TutorialRun() = false;
        }
    }
    EndPrompt();
}

// Step 1: the controls for the device in use (keyboard and mouse, Xbox or PlayStation)
void Prompts::DrawTutorialControls()
{
    // the action, then its icons on the keyboard and on the controller (see UiTheme::Icons)
    struct Line { const char* action; const char* keyboard; const char* pad; };
    static const Line kLines[] =
    {
        { "Move", "[W] [A] [S] [D]", "pLS" },
        { "Aim", "mouse", "pRS" },
        { "Attack & mine (hold)", "[J] / [Space] / mL", "pRT / pX" },
        { "Class skill", "[K] / [Shift] / mR", "pLT / pA" },
        { "Weapon skill", "[Z] / mM", "pRB / pY" },
        { "Potion", "[Q]", "pUp" },
        { "Bomb", "[E]", "pLB" },
        { "Torch", "[F]", "pDown" },
        { "Craft", "[C]", "pView" },
        { "Options", "[Esc]", "pMenu" },
    };
    const bool pad = Input::UsingPad(), ps = Input::PlayStationStyle();

    if (BeginPrompt("tutorial controls", 520.0f, 500.0f))
    {
        PromptTitle(Tr("Controls"), UiTheme::kDeepRed, "keyboard");
        ImGui::TextColored(UiTheme::Ink(ImVec4(0.80f, 0.74f, 0.62f, 1.0f)), "%s",
            !pad ? Tr("Keyboard & mouse") : ps ? Tr("PlayStation controller") : Tr("Xbox controller"));
        ImGui::Spacing();
        ImGui::PushFont(NULL, 17.0f);       // a little smaller than the prompt, so the icons fit the window
        if (ImGui::BeginTable("controls", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH))
        {
            ImGui::TableSetupColumn("action", ImGuiTableColumnFlags_WidthStretch, 1.0f);
            ImGui::TableSetupColumn("keys", ImGuiTableColumnFlags_WidthStretch, 1.1f);
            const float h = UiTheme::IconHeight();
            for (const Line& line : kLines)
            {
                ImGui::TableNextRow(0, h);
                ImGui::TableNextColumn();
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (h - ImGui::GetTextLineHeight()) * 0.5f);
                ImGui::TextUnformatted(Tr(line.action));
                ImGui::TableNextColumn();
                UiTheme::Icons(UiTheme::PickIcons(line.keyboard, line.pad), h);
            }
            ImGui::EndTable();
        }
        ImGui::PopFont();
        ImGui::TextColored(UiTheme::Ink(ImVec4(0.70f, 0.66f, 0.58f, 1.0f)), "%s", Tr("Change the device in Options > Controls."));
        ImGui::Spacing();
        if (UiTheme::IconButton(Tr("Got it"), UiTheme::PickIcons("[Enter]", "pA"), -1.0f, 40.0f) ||
            Input::GetKeyTrigger(VK_RETURN) || Input::PadTrigger(Input::PadA))
        {
            m_TutStep = TutMove;
            m_State = State::None;
        }
    }
    EndPrompt();
}

void Prompts::UpdateTutorial()
{
    Player* player = Manager::GetGameObj<Player>();
    TileMap* map = Manager::GetGameObj<TileMap>();
    if (!player || !map)
        return;
    if (m_TutNotYet > 0.0f)
        m_TutNotYet -= 1.0f / 60.0f;

    const bool lamp = player->HasLantern();
    const int gel = player->GetBag().Count(MatId::Gel);
    const int copper = player->GetBag().Count(MatId::Copper);

    // The ore ran out (or the copper went on something else) before the lantern: put it back
    if (!lamp && copper < 2 && map->GetBlocksLeft() == 0 && !player->IsDead())
        map->PlaceTutorialOre();

    // Advance through every step that is already done (gathering in another order is fine)
    for (;;)
    {
        bool done = false;
        switch (m_TutStep)
        {
        case TutMove:
        {
            const Vector3 p = player->GetPosition(), spot = TutorialMoveSpot(*map);
            const float dx = p.x - spot.x, dz = p.z - spot.z;
            done = dx * dx + dz * dz < 1.2f * 1.2f || lamp;
            break;
        }
        case TutFight: done = gel >= 2 || lamp; break;
        case TutMine:  done = copper >= 2 || lamp; break;
        case TutCraft: done = lamp; break;
        default: break;             // the controls card is closed by its button, the gate by walking in
        }
        if (!done)
            break;
        m_TutStep++;
        DebugUI::Log("%s", Tr("Tutorial step done!"));
    }
}

void Prompts::DrawTutorialPanel()
{
    Player* player = Manager::GetGameObj<Player>();
    TileMap* map = Manager::GetGameObj<TileMap>();
    if (!player || !map)
        return;
    const int gel = std::min(2, player->GetBag().Count(MatId::Gel));
    const int copper = std::min(2, player->GetBag().Count(MatId::Copper));

    char goal[160] = "";
    const char* hint = "";
    const char* hintKeys = nullptr;     // the hint's icons (UiTheme::Hint): keyboard, controller
    const char* hintPad = nullptr;
    Vector3 target(0.0f, 0.0f, 0.0f);
    bool hasTarget = false;
    switch (m_TutStep)
    {
    case TutMove:
        snprintf(goal, sizeof(goal), "%s", Tr("Walk to the marker."));
        hint = Tr("Move");
        hintKeys = "[W] [A] [S] [D]";
        hintPad = "pLS";
        target = TutorialMoveSpot(*map);
        hasTarget = true;
        break;
    case TutFight:
    {
        snprintf(goal, sizeof(goal), Tr("Defeat the slimes and pick up 2 Gel (%d/2)."), gel);
        hint = Tr("Attack");
        hintKeys = "[J] / [Space] / mL";
        hintPad = "pRT / pX";
        // the nearest slime
        const Monsters* monsters = Manager::GetGameObj<Monsters>();
        const Vector3 p = player->GetPosition();
        float best = FLT_MAX;
        if (monsters)
            for (const Monster& m : monsters->GetList())
            {
                const float d = (m.x - p.x) * (m.x - p.x) + (m.z - p.z) * (m.z - p.z);
                if (m.hp > 0.0f && d < best)
                {
                    best = d;
                    target = Vector3(m.x, 0.0f, m.z);
                    hasTarget = true;
                }
            }
        break;
    }
    case TutMine:
    {
        snprintf(goal, sizeof(goal), Tr("Mine the copper ore and pick up 2 Copper (%d/2)."), copper);
        hint = Tr("Hold next to the ore");
        hintKeys = "[J] / mL";
        hintPad = "pRT / pX";
        // the nearest ore block
        const Vector3 p = player->GetPosition();
        float best = FLT_MAX;
        for (int z = 0; z < TileMap::H; z++)
            for (int x = 0; x < TileMap::W; x++)
            {
                if (map->GetOreGrade(x, z) < 0)
                    continue;
                const float d = (x + 0.5f - p.x) * (x + 0.5f - p.x) + (z + 0.5f - p.z) * (z + 0.5f - p.z);
                if (d < best)
                {
                    best = d;
                    target = Vector3(x + 0.5f, 0.4f, z + 0.5f);
                    hasTarget = true;
                }
            }
        break;
    }
    case TutCraft:
        snprintf(goal, sizeof(goal), "%s", Tr("Open crafting and make the Old Lantern."));
        hint = Tr("Open crafting");
        hintKeys = "[C]";
        hintPad = "pView";
        break;
    default:
        snprintf(goal, sizeof(goal), "%s", Tr("Walk into the dungeon gate to finish."));
        hint = Tr("The gate is at the end of the stone path.");
        target = map->GetStairsPosition();
        hasTarget = true;
        break;
    }

    // ---- the panel: at the top, right of the HUD's status panel (top left), centred in that
    // room; under the status panel if the room is too narrow. 12 px apart: each window's
    // parchment reaches 6 px past it.
    const float ui = UiScale();
    const float W = (float)SCREEN_WIDTH;
    float left = 10.0f, statusBottom = 0.0f;
    float x0, y0, x1, y1;
    if (UiTheme::GetRect(UiTheme::RectHudStatus, x0, y0, x1, y1))
    {
        left = x1 + 12.0f;
        statusBottom = y1;
    }
    const float right = W - 10.0f;
    float width = std::min(520.0f * ui, right - left);
    ImVec2 pos((left + right - width) * 0.5f, 12.0f * ui);
    if (width < 300.0f * ui)
    {
        width = std::min(520.0f * ui, W - 20.0f);
        pos = ImVec2(10.0f, statusBottom + 12.0f);
    }
    ImGui::SetNextWindowPos(pos);
    ImGui::SetNextWindowSize(ImVec2(width, 0.0f));
    if (ImGui::Begin("tutorial", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
        ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_AlwaysAutoResize))
    {
        UiTheme::WindowFrame(0.85f);        // a little see-through: the map shows under it
        ImGui::PushFont(NULL, 16.0f * ui);
        char head[64];
        snprintf(head, sizeof(head), Tr("Tutorial  %d / %d"), std::min(m_TutStep + 1, (int)TutStepCount), (int)TutStepCount);
        UiTheme::Title(head);
        ImGui::PopFont();
        ImGui::PushFont(NULL, 21.0f * ui);
        ImGui::PushTextWrapPos(width - 16.0f * ui);
        ImGui::TextUnformatted(goal);
        ImGui::PopTextWrapPos();
        ImGui::PopFont();
        ImGui::PushFont(NULL, 16.0f * ui);
        if (hintKeys)
            UiTheme::Hint(hintKeys, hintPad, hint);
        else
            ImGui::TextColored(UiTheme::Ink(ImVec4(0.80f, 0.74f, 0.62f, 1.0f)), "%s", hint);
        if (m_TutNotYet > 0.0f)
            ImGui::TextColored(UiTheme::Ink(ImVec4(0.92f, 0.42f, 0.36f, 1.0f)), "%s", Tr("The gate opens once the steps above are done."));
        ImGui::PopFont();
    }
    ImGui::End();

    // ---- a bobbing arrow over the target
    Camera* camera = Manager::GetGameObj<Camera>();
    if (!hasTarget || !camera)
        return;
    const XMMATRIX viewProj = camera->GetViewMatrix() * camera->GetProjectionMatrix();
    const float bob = 0.18f * sinf((float)ImGui::GetTime() * 4.0f);
    const XMVECTOR clip = XMVector3TransformCoord(XMVectorSet(target.x, target.y + 1.6f + bob, target.z, 1.0f), viewProj);
    const float cz = XMVectorGetZ(clip);
    if (cz < 0.0f || cz > 1.0f)
        return;
    const float sx = (XMVectorGetX(clip) + 1.0f) * 0.5f * SCREEN_WIDTH;
    const float sy = (1.0f - XMVectorGetY(clip)) * 0.5f * SCREEN_HEIGHT;
    const float r = 14.0f * ui;
    ImDrawList* draw = ImGui::GetBackgroundDrawList();
    draw->AddTriangleFilled(ImVec2(sx - r + 2.0f, sy - r + 2.0f), ImVec2(sx + r + 2.0f, sy - r + 2.0f), ImVec2(sx + 2.0f, sy + r * 0.6f + 2.0f),
        IM_COL32(0, 0, 0, 150));
    draw->AddTriangleFilled(ImVec2(sx - r, sy - r), ImVec2(sx + r, sy - r), ImVec2(sx, sy + r * 0.6f), IM_COL32(255, 205, 90, 255));
    draw->AddTriangle(ImVec2(sx - r, sy - r), ImVec2(sx + r, sy - r), ImVec2(sx, sy + r * 0.6f), IM_COL32(90, 45, 10, 255), 2.0f);
}

void Prompts::DrawTutorialDone()
{
    if (BeginPrompt("tutorial done", 480.0f, 210.0f))
    {
        PromptTitle(Tr("Tutorial complete!"), UiTheme::kDeepRed, "confirm");
        ImGui::TextWrapped("%s", Tr("You know the basics: fight, mine and craft. The real dungeon is waiting."));
        ImGui::Spacing();
        if (UiTheme::IconButton(Tr("Enter the dungeon"), UiTheme::PickIcons("[Enter]", "pA"), -1.0f, 44.0f) || Input::GetKeyTrigger(VK_RETURN) || Input::PadTrigger(Input::PadA))
        {
            EndTutorial(true);
            Descend();              // the stairs' loading screen, then floor 1: a normal run from here
        }
    }
    EndPrompt();
}

// ---------------------------------------------------------------- windows

void Prompts::DrawStairs()
{
    TileMap* map = Manager::GetGameObj<TileMap>();
    if (map->IsTown())
    {
        // Floor 0 (C8): the dungeon gate
        if (BeginPrompt("gate", 460.0f, 200.0f))
        {
            PromptTitle(Tr("Dungeon entrance"), UiTheme::kDeepRed, "descend");
            ImGui::TextWrapped("%s", Tr("Ready? Monsters wait inside."));
            ImGui::Spacing();

            const int choice = TwoButtons(Tr("Stay in town"), Tr("Enter"), UiTheme::PickIcons("[1]", "pB"), UiTheme::PickIcons("[2]", ""));
            if (choice == 1 || Input::GetKeyTrigger('1') || Input::PadTrigger(Input::PadB))     // B: stay
            {
                m_State = State::None;
                m_StairLock = true;
            }
            else if (choice == 2 || Input::GetKeyTrigger('2'))
                Descend();
        }
        EndPrompt();
        return;
    }

    if (BeginPrompt("stairs", 460.0f, 230.0f))
    {
        char title[48];
        snprintf(title, sizeof(title), Tr("Stairs to floor %d"), map->GetFloor() + 1);
        PromptTitle(title, UiTheme::kDeepRed, "descend");

        const int left = map->GetBlocksLeft();
        if (left > 1)
            ImGui::TextWrapped(Tr("%d ore blocks still here. Those materials stay behind if you go. Monsters below hit harder."), left);
        else if (left == 1)
            ImGui::TextWrapped("%s", Tr("1 ore block still here. Its materials stay behind if you go. Monsters below hit harder."));
        else
            ImGui::TextWrapped("%s", Tr("This floor is mined out. Monsters below hit harder."));
        ImGui::Spacing();

        const int choice = TwoButtons(Tr("Stay and mine"), Tr("Descend"), UiTheme::PickIcons("[1]", "pB"), UiTheme::PickIcons("[2]", ""));
        if (choice == 1 || Input::GetKeyTrigger('1') || Input::PadTrigger(Input::PadB))       // B: stay
        {
            m_State = State::None;
            m_StairLock = true;
        }
        else if (choice == 2 || Input::GetKeyTrigger('2'))
            Descend();
    }
    EndPrompt();
}

void Prompts::DrawRestart()
{
    Player* player = Manager::GetGameObj<Player>();
    TileMap* map = Manager::GetGameObj<TileMap>();
    Cards* cards = Manager::GetGameObj<Cards>();

    if (BeginPrompt("restart", 480.0f, 290.0f))
    {
        PromptTitle(Tr("Restart this run?"), UiTheme::kDeepRed, "restart");
        const int cardCount = cards ? cards->TotalOwned() : 0;
        ImGui::TextWrapped(Tr("Your run (%s, floor %d, Level %d, %d kills, %d cards) will be lost."),
            Tr(kClass[(int)player->GetClass()].name), map->GetFloor(),
            player->GetLevel(), player->GetKills(), cardCount);
        ImGui::TextWrapped("%s", Tr("Everything in your bag will be lost."));
        ImGui::Spacing();

        const int choice = TwoButtons(Tr("Same class"), Tr("New class"));
        if (choice != 0)
        {
            RestartRun(choice == 1);
            EndPrompt();
            return;
        }
        if (UiTheme::IconButton(Tr("Keep playing"), UiTheme::PickIcons("[Esc]", "pB"), -1.0f, 40.0f) || Input::GetKeyTrigger(VK_ESCAPE) ||
            Input::PadTrigger(Input::PadB))
            m_State = State::None;
    }
    EndPrompt();
}

void Prompts::DrawDeath()
{
    Player* player = Manager::GetGameObj<Player>();
    TileMap* map = Manager::GetGameObj<TileMap>();
    Cards* cards = Manager::GetGameObj<Cards>();

    if (BeginPrompt("death", 520.0f, 300.0f))
    {
        char title[64];
        snprintf(title, sizeof(title), Tr("Slain by the %s"), Tr(player->GetKilledBy()));
        PromptTitle(title, UiTheme::kRed, "death");

        ImGui::Text(Tr("%s  -  floor %d  -  Level %d"), Tr(kClass[(int)player->GetClass()].name),
            map->GetFloor(), player->GetLevel());
        ImGui::Text(Tr("%d kills   %d blocks   %d cards"), player->GetKills(), player->GetBlocksBroken(),
            cards ? cards->TotalOwned() : 0);
        const SaveData::RecordsData& records = SaveData::Records();
        ImGui::TextColored(UiTheme::Ink(ImVec4(0.44f, 0.86f, 0.92f, 1.0f)), Tr("Deepest run: floor %d  (%s: floor %d)"),
            records.deepestFloor, Tr(kClass[(int)player->GetClass()].name),
            records.deepestByClass[(int)player->GetClass()]);
        ImGui::TextDisabled(Tr("Runs: %d"), records.runs);
        ImGui::Spacing();
        ImGui::Spacing();

        const int choice = TwoButtons(Tr("Retry same class"), Tr("Choose a new class"));
        if (choice != 0)
        {
            RestartRun(choice == 1);
            EndPrompt();
            return;
        }
    }
    EndPrompt();
}