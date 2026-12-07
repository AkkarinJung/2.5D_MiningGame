// OptionsMenu.cpp
// The settings window, Esc handling, applying each option to the system it drives, and
// "Reset settings". Saving goes through SaveData (settings.json).

#include "main.h"
#include "renderer.h"
#include "manager.h"
#include "input.h"
#include "OptionsMenu.h"
#include "GameState.h"
#include "SaveData.h"
#include "Text.h"
#include "Lighting.h"
#include "ShadowMap.h"
#include "Camera.h"
#include "Juice.h"
#include "Elements.h"
#include "Screen.h"
#include "FrameRate.h"
#include "MouseAim.h"
#include "Prompts.h"
#include <algorithm>
#include <cstdio>

#include "imgui/imgui.h"

namespace
{
    PlayerOptions g_Options;
    bool g_ConfirmQuit = false;             // "Quit game" was clicked once: ask Yes / Cancel

    const ImVec4 kGold(0.88f, 0.66f, 0.23f, 1.0f);
    const ImVec4 kDim(0.61f, 0.55f, 0.48f, 1.0f);

    // A slider over whole steps (value in %); returns true when it changed
    bool StepSlider(const char* label, int& value, int lo, int hi, int step)
    {
        int v = value;
        if (!ImGui::SliderInt(label, &v, lo, hi, "%d%%"))
            return false;
        v = lo + ((v - lo + step / 2) / step) * step;   // snap to the step
        v = std::min(std::max(v, lo), hi);
        if (v == value)
            return false;
        value = v;
        return true;
    }

    // Segmented buttons (one highlighted); returns true when another one was clicked
    bool Segments(const char* id, int& value, const char* const* names, int count)
    {
        bool changed = false;
        ImGui::PushID(id);
        const float w = (ImGui::CalcItemWidth() - ImGui::GetStyle().ItemSpacing.x * (count - 1)) / count;
        for (int i = 0; i < count; i++)
        {
            if (i > 0)
                ImGui::SameLine();
            const bool on = value == i;
            if (on)
                ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
            if (ImGui::Button(names[i], ImVec2(w, 0.0f)) && !on)
            {
                value = i;
                changed = true;
            }
            if (on)
                ImGui::PopStyleColor();
        }
        ImGui::PopID();
        return changed;
    }
}

PlayerOptions& Options() { return g_Options; }

float UiScale() { return g_Options.uiScale / 100.0f; }

// Push every option into the system it drives. Safe to call any time (also before any
// game object exists): each target is a settings struct or a static.
void ApplyOptions()
{
    PlayerOptions& o = g_Options;
    o.brightness = std::min(std::max(o.brightness, 60), 160);
    o.quality = std::min(std::max(o.quality, 0), 2);
    o.cameraDistance = std::min(std::max(o.cameraDistance, 75), 135);
    o.shake = std::min(std::max(o.shake, 0), 100);
    o.uiScale = std::min(std::max(o.uiScale, 75), 200);

    Lighting::GetSettings().brightness = o.brightness / 100.0f;

    ShadowMap::Settings& shadow = ShadowMap::GetSettings();
    static const int kLamp[3] = { 256, 512, 1024 };
    static const int kSun[3] = { 1024, 2048, 2048 };
    shadow.lampFaceSize = kLamp[o.quality];
    shadow.moonMapSize = kSun[o.quality];
    shadow.allShadows = o.shadows;

    Camera::DistanceScale() = o.cameraDistance / 100.0f;

    Juice::Settings& juice = Juice::GetSettings();
    juice.optionShake = o.shake / 100.0f;
    juice.optionMonsterNumbers = o.damageNumbers;

    Elements::GetSettings().showMarkers = o.weaknessMarkers;

    if (ImGui::GetCurrentContext())
        ImGui::GetStyle().FontScaleMain = UiScale();
}

// ---------------------------------------------------------------- object

void OptionsMenu::Init()
{
    m_Layer = 4;
    OptionsOpen() = false;
    m_BlockedLastFrame = true;
    ApplyOptions();
}

void OptionsMenu::Uninit()
{
    if (OptionsOpen())
        Close();
    GameObject::Uninit();
}

void OptionsMenu::Open()
{
    OptionsOpen() = true;
    m_Dirty = false;
}

void OptionsMenu::Close()
{
    OptionsOpen() = false;
    g_ConfirmQuit = false;
    if (m_Dirty)
        SaveData::SaveSettings();       // sliders save once, when the menu closes
    m_Dirty = false;
}

void OptionsMenu::Update()
{
    // Esc priority: a prompt, the craft menu or a card pick closes first. Esc opens Options
    // only when nothing else was open last frame either (so the same press never does both).
    const bool blocked = PromptOpen() || CraftMenuOpen() || CardPickOpen();
    const bool esc = Input::GetKeyTrigger(VK_ESCAPE);

    if (OptionsOpen())
    {
        if (esc)
            Close();
        else
            DrawMenu();
    }
    else if (!m_FromTitle)
    {
        if (esc && !blocked && !m_BlockedLastFrame)
            Open();
        else if (!blocked)
            DrawButton();
    }
    m_BlockedLastFrame = blocked;
}

// "Options (Esc)" in the top-right corner
void OptionsMenu::DrawButton()
{
    const float s = UiScale();
    ImGui::SetNextWindowPos(ImVec2(SCREEN_WIDTH - 10.0f, 10.0f), 0, ImVec2(1.0f, 0.0f));
    ImGui::SetNextWindowBgAlpha(0.35f);
    ImGui::Begin("##optionsbutton", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
        ImGuiWindowFlags_AlwaysAutoResize);
    if (ImGui::Button(Tr("Options (Esc)"), ImVec2(130.0f * s, 0.0f)))
        Open();
    ImGui::End();
}

// ImGui is built during Update; GameObject::Draw (called while rendering) must never open a window
void OptionsMenu::DrawMenu()
{
    PlayerOptions& o = g_Options;
    const float s = UiScale();
    const ImVec2 size(std::min(560.0f * s, SCREEN_WIDTH - 20.0f), std::min(710.0f * s, SCREEN_HEIGHT - 20.0f));
    ImGui::SetNextWindowPos(ImVec2((SCREEN_WIDTH - size.x) * 0.5f, (SCREEN_HEIGHT - size.y) * 0.5f));
    ImGui::SetNextWindowSize(size);
    ImGui::Begin("##options", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar);
    ImGui::PushFont(NULL, 18.0f);

    ImGui::PushFont(NULL, 26.0f);
    ImGui::TextColored(kGold, "%s", Tr("Options"));
    ImGui::PopFont();
    ImGui::SameLine();
    ImGui::TextColored(kDim, "%s", Tr("Esc to close"));
    ImGui::Separator();
    ImGui::PushItemWidth(-200.0f * s);

    // ---- Language: its own section at the top; applies and saves on click
    ImGui::SeparatorText(Tr("Language"));
    {
        int lang = CurrentLanguage() == Language::Japanese ? 1 : 0;
        const char* names[2] = { "English", "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E" };   // "Nihongo" (Japanese) as UTF-8 bytes
        if (Segments("lang", lang, names, 2))
            SetLanguage(lang == 1 ? Language::Japanese : Language::English);   // also saves
    }

    // ---- Display
    ImGui::SeparatorText(Tr("Display"));
    if (StepSlider(Tr("Brightness"), o.brightness, 60, 160, 5))
    {
        ApplyOptions();
        m_Dirty = true;
    }
    {
        Screen::Settings& sc = Screen::GetSettings();
        int mode = (int)sc.mode;
        const char* modes[2] = { Tr("Windowed"), Tr("Borderless fullscreen") };
        if (Segments("mode", mode, modes, 2))
        {
            sc.mode = (Screen::Mode)mode;
            Screen::RequestApply();
            SaveData::SaveSettings();
        }
        ImGui::SameLine();
        ImGui::TextUnformatted(Tr("Window mode"));

        char preview[32];
        snprintf(preview, sizeof(preview), "%d x %d", sc.width, sc.height);
        ImGui::BeginDisabled(sc.mode == Screen::Mode::Borderless);
        if (ImGui::BeginCombo(Tr("Resolution"), preview))
        {
            const int count = Screen::ResolutionCount();
            for (int i = 0; i < count; i++)
            {
                int w, h;
                Screen::GetResolution(i, w, h);
                char item[32];
                snprintf(item, sizeof(item), "%d x %d", w, h);
                if (ImGui::Selectable(item, w == sc.width && h == sc.height))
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
    }
    if (StepSlider(Tr("UI scale"), o.uiScale, 75, 200, 25))
    {
        ApplyOptions();
        m_Dirty = true;
    }

    // ---- Graphics
    ImGui::SeparatorText(Tr("Graphics"));
    {
        const char* q[3] = { Tr("Low"), Tr("Medium"), Tr("High") };
        if (Segments("quality", o.quality, q, 3))
        {
            ApplyOptions();
            SaveData::SaveSettings();
        }
        ImGui::SameLine();
        ImGui::TextUnformatted(Tr("Render quality"));
    }
    if (ImGui::Checkbox(Tr("Shadows"), &o.shadows))
    {
        ApplyOptions();
        SaveData::SaveSettings();
    }
    {
        FrameRate::Settings& fr = FrameRate::GetSettings();
        static const int kLimits[] = { 30, 60, 120, 144, 165, 240, 0 };
        const char* names[7] = { "30", "60", "120", "144", "165", "240", Tr("Unlimited") };
        int current = 6;
        for (int i = 0; i < 7; i++)
            if (kLimits[i] == fr.limit)
                current = i;
        if (ImGui::Combo(Tr("FPS limit"), &current, names, 7))
        {
            fr.limit = kLimits[current];
            SaveData::SaveSettings();
        }
        if (ImGui::Checkbox(Tr("VSync"), &fr.vsync))
            SaveData::SaveSettings();
    }

    // ---- Gameplay
    ImGui::SeparatorText(Tr("Gameplay"));
    const bool cam = StepSlider(Tr("Camera distance"), o.cameraDistance, 75, 135, 5);
    const bool shake = StepSlider(Tr("Screen shake"), o.shake, 0, 100, 10);
    if (cam || shake)
    {
        ApplyOptions();
        m_Dirty = true;
    }
    const bool numbers = ImGui::Checkbox(Tr("Damage numbers"), &o.damageNumbers);
    const bool markers = ImGui::Checkbox(Tr("Weakness markers"), &o.weaknessMarkers);
    const bool mouse = ImGui::Checkbox(Tr("Mouse aim"), &MouseAim::GetSettings().enabled);
    const bool holdAim = ImGui::Checkbox(Tr("Hold to aim throws"), &MouseAim::GetSettings().holdToAim);
    if (numbers || markers || mouse || holdAim)
    {
        ApplyOptions();
        SaveData::SaveSettings();
    }
    ImGui::PopItemWidth();

    // ---- Controls (read only)
    ImGui::SeparatorText(Tr("Controls"));
    ImGui::PushFont(NULL, 15.0f);
    ImGui::TextColored(kDim, "%s", Tr("WASD move   Mouse aim   J / Space / Left click attack & mine (hold)"));
    ImGui::TextColored(kDim, "%s", Tr("K / Shift / Right click skill   Z / Middle click weapon skill"));
    ImGui::TextColored(kDim, "%s", Tr("Q potion   C craft   E bomb   F torch   R restart   Esc options"));
    ImGui::TextColored(kDim, "%s", Tr("Hold E, the Miner skill or Z to aim a throw, release to throw"));
    ImGui::PopFont();

    // ---- Buttons
    ImGui::Spacing();
    Prompts* prompts = Manager::GetGameObj<Prompts>();
    const float bw = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2.0f) / 3.0f;
    if (ImGui::Button(m_FromTitle ? Tr("Back") : Tr("Back to game"), ImVec2(bw, 40.0f * s)))
        Close();
    ImGui::SameLine();
    ImGui::BeginDisabled(prompts == nullptr);       // only during a run
    if (ImGui::Button(Tr("Restart run"), ImVec2(bw, 40.0f * s)))
    {
        Close();
        Prompts::RequestRestart();                  // opens the existing restart prompt
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button(Tr("Reset settings"), ImVec2(bw, 40.0f * s)))
    {
        g_Options = PlayerOptions();
        Screen::Settings& sc = Screen::GetSettings();
        sc = Screen::Settings();
        Screen::RequestApply();
        FrameRate::GetSettings() = FrameRate::Settings();
        MouseAim::GetSettings().enabled = true;
        MouseAim::GetSettings().holdToAim = true;
        ApplyOptions();
        SaveData::SaveSettings();                   // language stays as it is
    }

    // Quit: needed in borderless fullscreen, which has no title bar to close. Asks once first.
    // WM_CLOSE goes through the normal message loop, so the game shuts down cleanly (Alt+F4 too).
    if (!g_ConfirmQuit)
    {
        if (ImGui::Button(Tr("Quit game"), ImVec2(-1.0f, 34.0f * s)))
            g_ConfirmQuit = true;
    }
    else
    {
        const float hw = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.55f, 0.18f, 0.15f, 1.0f));
        if (ImGui::Button(Tr("Yes, quit"), ImVec2(hw, 34.0f * s)))
        {
            if (m_Dirty)
                SaveData::SaveSettings();
            PostMessage(GetWindow(), WM_CLOSE, 0, 0);
        }
        ImGui::PopStyleColor();
        ImGui::SameLine();
        if (ImGui::Button(Tr("Cancel"), ImVec2(hw, 34.0f * s)))
            g_ConfirmQuit = false;
    }

    ImGui::PopFont();
    ImGui::End();
}
