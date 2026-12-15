// ClassSelect.cpp
// Four class cards side by side: description, stat bars, skill and trait, with each class's hero
// standing in 3D above its card (ClassShowcase). Point at a card or a hero and the hero turns to
// you and shows off; click a card's button or the hero, or press 1-4: the choice is stored in
// SelectedClass(), the hero swings, and the game starts.

#include "main.h"
#include "FrameRate.h"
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
#include "ClassShowcase.h"
#include <algorithm>

#include "imgui/imgui.h"

void ClassSelect::LoadAssets()
{
    ClassShowcase::LoadAssets();
}

void ClassSelect::Init()
{
    FrameRate::SetSceneCap(60);     // a menu: 60 frames a second is plenty
    m_Chosen = false;
    m_Showcase = Manager::AddGameObj<ClassShowcase>();     // the four heroes over the cards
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
    if (m_Showcase)
        m_Showcase->SetChosen(index);       // the hero swings as the loading screen comes in
    Loading::Go(new Game(), Game::LoadAssets);
}

void ClassSelect::Update()
{
    if (OptionsOpen())
        return;                             // the options menu is in front: no class cards, no keys

    for (int i = 0; i < kClassCount; i++)
        if (Input::GetKeyTrigger((BYTE)('1' + i)))
            Choose(i);
    // the controller: D-pad / left stick left and right point at a class, A chooses it
    if (Input::GetKeyTrigger(VK_LEFT))
        m_PadSel = (m_PadSel + kClassCount - 1) % kClassCount;
    if (Input::GetKeyTrigger(VK_RIGHT))
        m_PadSel = (m_PadSel + 1) % kClassCount;
    const bool padPoints = Input::UsingPad();
    if (padPoints && Input::PadTrigger(Input::PadA))
        Choose(m_PadSel);

    // Largest value of each stat, so the bars compare the classes
    const float maxHp = 30.0f, maxAttack = 4.0f, maxMining = 5.0f, maxSpeed = 5.6f;

    // The cards sit in the lower part of the screen; the heroes stand above them (ClassShowcase)
    const ImVec2 size(std::min(1080.0f * UiScale(), SCREEN_WIDTH - 20.0f),
                      std::min(470.0f * UiScale(), SCREEN_HEIGHT * 0.62f));   // C9 UI scale
    const ImVec2 pos((SCREEN_WIDTH - size.x) * 0.5f, SCREEN_HEIGHT - size.y - 12.0f);
    ImGui::SetNextWindowPos(pos);
    ImGui::SetNextWindowSize(size);
    char windowTitle[96];
    snprintf(windowTitle, sizeof(windowTitle), "%s###classselect", Tr("Choose your class"));
    ImGui::Begin(windowTitle, nullptr,
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse);
    UiTheme::WindowFrame();

    ImGui::PushFont(NULL, 20.0f);
    // The intro text wraps before the language button, which sits top right beside it
    const ImVec2 introStart = ImGui::GetCursorPos();
    const float langW = 100.0f * UiScale(), langX = size.x - 120.0f * UiScale();
    ImGui::PushTextWrapPos(langX - 10.0f * UiScale());
    ImGui::TextWrapped("%s", Tr("Pick a class and head down. Mine ore for materials, defeat monsters to level up and collect cards, and see how deep you can go."));
    ImGui::PopTextWrapPos();
    const float textEndY = ImGui::GetCursorPosY();
    // Language button (also in Options): shows the language you would switch to
    ImGui::SetCursorPos(ImVec2(langX, introStart.y));
    if (UiTheme::Button(LanguageButtonLabel(), langW, 0.0f))
        ToggleLanguage();
    ImGui::SetCursorPosY(std::max(textEndY, ImGui::GetCursorPosY()));   // below the taller of the two
    ImGui::Spacing();

    // Which hero to show off: the card under the mouse, or the hero under it above the window
    int hover = -1;
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const float colW = size.x / kClassCount;
    if (mouse.x >= pos.x && mouse.x < pos.x + size.x && mouse.y >= 0.0f && mouse.y < pos.y + size.y)
        hover = std::min(kClassCount - 1, (int)((mouse.x - pos.x) / colW));
    if (padPoints)
        hover = m_PadSel;
    if (m_Showcase)
    {
        m_Showcase->SetLayout(pos.x, size.x, pos.y);
        m_Showcase->SetHover(hover);
        // a click on a hero (above the window, not on any ImGui window) chooses it
        if (ImGui::IsMouseClicked(0) && !ImGui::GetIO().WantCaptureMouse)
        {
            const int hero = m_Showcase->HeroAt(mouse.x, mouse.y);
            if (hero >= 0)
                Choose(hero);
        }
    }

    if (ImGui::BeginTable("classes", kClassCount, ImGuiTableFlags_BordersInnerV))
    {
        for (int i = 0; i < kClassCount; i++)
        {
            const ClassDef& c = kClass[i];
            ImGui::TableNextColumn();
            ImGui::PushID(i);

            ImGui::PushFont(NULL, 28.0f);
            ImGui::TextColored(UiTheme::Ink(ImVec4(0.88f, 0.66f, 0.23f, 1.0f)), "%s", Tr(c.name));
            ImGui::PopFont();
            if (padPoints)
                ImGui::TextDisabled("%s", Tr(i != m_PadSel ? "left / right" :
                    Input::PlayStationStyle() ? "\xC3\x97 to choose" : "A to choose"));
            else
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
            ImGui::TextColored(UiTheme::Ink(ImVec4(0.44f, 0.86f, 0.92f, 1.0f)), Tr("Skill: %s"), Tr(c.skillName));
            ImGui::TextWrapped("%s", Tr(c.skillDescription));
            ImGui::TextColored(UiTheme::Ink(ImVec4(0.44f, 0.86f, 0.92f, 1.0f)), "%s", Tr("Trait"));
            ImGui::TextWrapped("%s", Tr(c.trait));

            ImGui::Spacing();
            const bool marked = padPoints && i == m_PadSel;     // the controller's pick: a lit button
            if (marked)
                ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
            if (UiTheme::Button(Tr("Choose"), -1.0f, 40.0f))
                Choose(i);
            if (marked)
                ImGui::PopStyleColor();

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