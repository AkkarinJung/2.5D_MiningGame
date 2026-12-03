// ClassSelect.cpp
// Four class cards side by side: description, stat bars, skill and trait.
// Click a card or press 1-4; the choice is stored in SelectedClass() and the game starts.

#include "main.h"
#include "manager.h"
#include "renderer.h"
#include "input.h"
#include "ClassSelect.h"
#include "ClassData.h"
#include "Game.h"
#include "Fade.h"
#include "Loading.h"
#include "Text.h"
#include "GameObject.h"
#include "GameState.h"
#include "OptionsMenu.h"
#include <algorithm>

#include "imgui/imgui.h"

void ClassSelect::Init()
{
    m_Chosen = false;
    Manager::AddGameObj<Fade>()->Init(false, nullptr);
    Manager::AddGameObj<OptionsMenu>();     // C9: Options (Esc) also works here
}

void ClassSelect::Uninit()
{
}

void ClassSelect::Choose(int index)
{
    if (m_Chosen || index < 0 || index >= kClassCount)
        return;
    m_Chosen = true;
    SelectedClass() = (PlayerClass)index;
    Manager::AddGameObj<Fade>()->Init(true, new Loading(new Game(), Game::LoadAssets));
}

void ClassSelect::Update()
{
    if (OptionsOpen())
        return;                             // the options menu is in front: no class cards, no keys

    for (int i = 0; i < kClassCount; i++)
        if (Input::GetKeyTrigger((BYTE)('1' + i)))
            Choose(i);

    // Largest value of each stat, so the bars compare the classes
    const float maxHp = 30.0f, maxAttack = 4.0f, maxMining = 5.0f, maxSpeed = 5.6f;

    const ImVec2 size(std::min(1080.0f * UiScale(), SCREEN_WIDTH - 20.0f),
                      std::min(470.0f * UiScale(), SCREEN_HEIGHT - 20.0f));   // C9 UI scale
    ImGui::SetNextWindowPos(ImVec2((SCREEN_WIDTH - size.x) * 0.5f, (SCREEN_HEIGHT - size.y) * 0.5f));
    ImGui::SetNextWindowSize(size);
    char windowTitle[96];
    snprintf(windowTitle, sizeof(windowTitle), "%s###classselect", Tr("Choose your class"));
    ImGui::Begin(windowTitle, nullptr,
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse);

    ImGui::PushFont(NULL, 20.0f);
    ImGui::TextWrapped("%s", Tr("Pick a class and head down. Mine ore for materials, defeat monsters to level up and collect cards, and see how deep you can go."));
    // Language button (also in Options): shows the language you would switch to
    ImGui::SameLine(size.x - 120.0f * UiScale());
    if (ImGui::Button(LanguageButtonLabel(), ImVec2(100.0f * UiScale(), 0.0f)))
        ToggleLanguage();
    ImGui::Spacing();

    if (ImGui::BeginTable("classes", kClassCount, ImGuiTableFlags_BordersInnerV))
    {
        for (int i = 0; i < kClassCount; i++)
        {
            const ClassDef& c = kClass[i];
            ImGui::TableNextColumn();
            ImGui::PushID(i);

            ImGui::PushFont(NULL, 28.0f);
            ImGui::TextColored(ImVec4(0.88f, 0.66f, 0.23f, 1.0f), "%s", Tr(c.name));
            ImGui::PopFont();
            ImGui::TextDisabled(Tr("press %d"), i + 1);
            ImGui::TextWrapped("%s", Tr(c.description));
            ImGui::Spacing();

            const struct { const char* label; float value, max; } stats[] =
            {
                { "HP",     (float)c.hp, maxHp },
                { "Attack", c.attack,    maxAttack },
                { "Mining", c.mining,    maxMining },
                { "Speed",  c.speed,     maxSpeed },
            };
            for (const auto& s : stats)
            {
                char overlay[16];
                snprintf(overlay, sizeof(overlay), "%s %g", Tr(s.label), s.value);
                ImGui::ProgressBar(s.value / s.max, ImVec2(-1.0f, 0.0f), overlay);
            }

            ImGui::Spacing();
            ImGui::TextColored(ImVec4(0.44f, 0.86f, 0.92f, 1.0f), Tr("Skill: %s"), Tr(c.skillName));
            ImGui::TextWrapped("%s", Tr(c.skillDescription));
            ImGui::TextColored(ImVec4(0.44f, 0.86f, 0.92f, 1.0f), "%s", Tr("Trait"));
            ImGui::TextWrapped("%s", Tr(c.trait));

            ImGui::Spacing();
            if (ImGui::Button(Tr("Choose"), ImVec2(-1.0f, 40.0f)))
                Choose(i);

            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    ImGui::PopFont();
    ImGui::End();
}

void ClassSelect::Draw()
{
}