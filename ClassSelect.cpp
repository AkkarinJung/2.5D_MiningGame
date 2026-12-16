// ClassSelect.cpp
// Four class cards side by side, each its own parchment sheet: name, role, stat pips, skill and
// trait in a few words (the full texts on hover), with each class's hero standing in 3D above its
// card (ClassShowcase). Point at a card or a hero and the hero turns to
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

    // Largest value of each stat, so the pips compare the classes
    const float maxHp = 30.0f, maxAttack = 4.0f, maxMining = 5.0f, maxSpeed = 5.6f;

    // Four parchment cards side by side in the lower part of the screen; the heroes stand above
    // them (ClassShowcase). Each card: name and key, a two-word role, the stats as five pips, the
    // skill and trait as tags, the Choose button. Pointing at the card's text shows the full
    // description, the numbers and the long skill and trait texts.
    const float s = UiScale();          // C9 UI scale
    const float gap = 18.0f * s;
    const float cardW = std::min(240.0f * s, (SCREEN_WIDTH - 20.0f - 3.0f * gap) / kClassCount);
    const float cardH = std::min(262.0f * s, SCREEN_HEIGHT * 0.55f);
    const float spanW = kClassCount * cardW + (kClassCount - 1) * gap;
    const float x0 = (SCREEN_WIDTH - spanW) * 0.5f, y0 = SCREEN_HEIGHT - cardH - 14.0f * s;
    const ImGuiWindowFlags kCardFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings;

    // Language button (also in Options): a small sheet in the top-left corner (Esc opens Options)
    ImGui::SetNextWindowPos(ImVec2(10.0f, 10.0f));
    ImGui::Begin("##classlang", nullptr, kCardFlags | ImGuiWindowFlags_AlwaysAutoResize);
    UiTheme::WindowFrame(0.9f);
    ImGui::PushFont(NULL, 18.0f);
    if (UiTheme::Button(LanguageButtonLabel(), 100.0f * s, 0.0f))
        ToggleLanguage();
    ImGui::PopFont();
    ImGui::End();

    // Which hero to show off: the card under the mouse, or the hero above it
    int hover = -1;
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    if (mouse.x >= x0 && mouse.x < x0 + spanW && mouse.y >= 0.0f && mouse.y < y0 + cardH)
        hover = std::min(kClassCount - 1, (int)((mouse.x - x0) / (cardW + gap)));
    if (padPoints)
        hover = m_PadSel;
    if (m_Showcase)
    {
        m_Showcase->SetLayout(x0, spanW, y0);
        m_Showcase->SetHover(hover);
        // a click on a hero (above the cards, not on any ImGui window) chooses it
        if (ImGui::IsMouseClicked(0) && !ImGui::GetIO().WantCaptureMouse)
        {
            const int hero = m_Showcase->HeroAt(mouse.x, mouse.y);
            if (hero >= 0)
                Choose(hero);
        }
    }

    const ImVec4 gold = UiTheme::Ink(ImVec4(0.88f, 0.66f, 0.23f, 1.0f));
    const ImVec4 teal = UiTheme::Ink(ImVec4(0.44f, 0.86f, 0.92f, 1.0f));
    const ImVec4 dim = UiTheme::Ink(ImVec4(0.61f, 0.55f, 0.48f, 1.0f));
    for (int i = 0; i < kClassCount; i++)
    {
        const ClassDef& c = kClass[i];
        const bool lit = i == hover;    // the card pointed at rises a little and brightens
        ImGui::SetNextWindowPos(ImVec2(x0 + i * (cardW + gap), y0 - (lit ? 8.0f * s : 0.0f)));
        ImGui::SetNextWindowSize(ImVec2(cardW, cardH));
        char id[24];
        snprintf(id, sizeof(id), "##classcard%d", i);
        ImGui::Begin(id, nullptr, kCardFlags);
        UiTheme::WindowFrame(lit ? 1.0f : 0.9f);
        ImGui::PushFont(NULL, 20.0f);

        ImGui::BeginGroup();
        ImGui::PushFont(NULL, 30.0f);
        UiTheme::GameIconText(UiTheme::GameIconName(c.name), 38.0f * s);     // the class's Deepvein icon
        ImGui::TextColored(gold, "%s", Tr(c.name));
        ImGui::PopFont();
        if (!padPoints)
        {
            char key[4];
            snprintf(key, sizeof(key), "%d", i + 1);
            ImGui::SameLine(cardW - 34.0f * s);
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 7.0f * s);
            UiTheme::Tag(key, UiTheme::kBrown);
        }
        ImGui::PushFont(NULL, 17.0f);
        ImGui::TextColored(dim, "%s", Tr(c.role));
        ImGui::PopFont();
        ImGui::Spacing();

        // each row: the stat's icon (its name and number are in the hover tooltip), then five pips;
        // the text label comes back if the icon pack is missing
        const struct { const char* label; const char* icon; float value, max; } stats[] =
        {
            { "HP",   "max_health",     (float)c.hp, maxHp },
            { "ATK",  "attack_power",   c.attack,    maxAttack },
            { "MINE", "mining_power",   c.mining,    maxMining },
            { "SPD",  "movement_speed", c.speed,     maxSpeed },
        };
        ImGui::PushFont(NULL, 16.0f);
        for (const auto& st : stats)
        {
            if (UiTheme::HasGameIcon(st.icon))
            {
                UiTheme::GameIconItem(st.icon, ImGui::GetTextLineHeight());
                ImGui::SameLine(0.0f, 10.0f * s);
            }
            else
            {
                ImGui::TextColored(dim, "%s", Tr(st.label));
                ImGui::SameLine(62.0f * s);
            }
            // five pips: filled red up to the stat's share of the largest, tan after
            const int on = std::max(1, std::min(5, (int)lroundf(st.value / st.max * 5.0f)));
            ImDrawList* draw = ImGui::GetWindowDrawList();
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const float h = ImGui::GetTextLineHeight(), q = 15.0f * s, g = 6.0f * s, y = p.y + (h - q) * 0.5f;
            for (int k = 0; k < 5; k++)
            {
                const ImVec2 a(p.x + k * (q + g), y), b(a.x + q, y + q);
                draw->AddRectFilled(a, b, k < on ? IM_COL32(176, 42, 26, 255) : IM_COL32(216, 190, 136, 255), 2.0f * s);
                draw->AddRect(a, b, IM_COL32(106, 62, 24, 255), 2.0f * s);
            }
            ImGui::Dummy(ImVec2(5.0f * (q + g), h));
        }
        ImGui::PopFont();
        ImGui::Spacing();

        // the short note after the tag, on the same line (the card's height is fixed: the Choose
        // button sits at its bottom); drawn a little smaller when both do not fit
        const float lineRoom = ImGui::GetContentRegionAvail().x;
        const float tagW = UiTheme::IconTagWidth(UiTheme::GameIconName(c.skillName), Tr(c.skillName));
        UiTheme::IconTag(UiTheme::GameIconName(c.skillName), Tr(c.skillName), teal);
        ImGui::SameLine();
        ImGui::PushFont(NULL, 16.0f);
        const float noteRoom = lineRoom - tagW - ImGui::GetStyle().ItemSpacing.x;
        const float noteW = ImGui::CalcTextSize(Tr(c.skillShort)).x;
        const float k = noteW > noteRoom && noteRoom > 0.0f ? noteRoom / noteW : 1.0f;
        ImGui::PopFont();
        ImGui::PushFont(NULL, 16.0f * k);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 2.0f * s + 8.0f * s * (1.0f - k));  // stays on the tag's middle
        ImGui::TextColored(dim, "%s", Tr(c.skillShort));
        ImGui::PopFont();
        UiTheme::Tag(Tr(c.traitShort), UiTheme::kDeepRed);
        ImGui::EndGroup();
        if (ImGui::IsItemHovered())
        {
            // the full texts and the numbers
            ImGui::BeginTooltip();
            ImGui::PushTextWrapPos(320.0f * s);
            ImGui::TextWrapped("%s", Tr(c.description));
            ImGui::Spacing();
            ImGui::Text("%s %d   %s %g   %s %g   %s %g", Tr("HP"), c.hp, Tr("Attack"), c.attack,
                Tr("Mining"), c.mining, Tr("Speed"), c.speed);
            ImGui::Spacing();
            ImGui::TextColored(teal, Tr("Skill: %s"), Tr(c.skillName));
            ImGui::TextWrapped("%s", Tr(c.skillDescription));
            ImGui::TextColored(teal, "%s", Tr("Trait"));
            ImGui::TextWrapped("%s", Tr(c.trait));
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }

        // the Choose button at the bottom of the card; the controller's pick: lit, with its hint
        ImGui::SetCursorPosY(cardH - 40.0f * s - ImGui::GetStyle().WindowPadding.y);
        const bool marked = padPoints && i == m_PadSel;
        if (marked)
            ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        if (UiTheme::IconButton(Tr("Choose"), marked ? "pA" : "", -1.0f, 40.0f * s))
            Choose(i);
        if (marked)
            ImGui::PopStyleColor();

        ImGui::PopFont();
        ImGui::End();
    }
}

void ClassSelect::Draw()
{
}