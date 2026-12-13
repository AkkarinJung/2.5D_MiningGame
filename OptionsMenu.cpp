// OptionsMenu.cpp
// The settings window, Esc handling, applying each option to the system it drives, and
// "Reset settings". Saving goes through SaveData (settings.json).

#include "main.h"
#include "renderer.h"
#include "manager.h"
#include "input.h"
#include "VFX.h"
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
#include <fstream>
#include <string>
#include <vector>

#include "imgui/imgui.h"

namespace
{
    PlayerOptions g_Options;
    bool g_ConfirmQuit = false;             // "Quit game" was clicked once: ask Yes / Cancel

    const ImVec4 kGold(0.88f, 0.66f, 0.23f, 1.0f);
    const ImVec4 kDim(0.61f, 0.55f, 0.48f, 1.0f);

    // Credits: asset\text\credits.txt (UTF-8), read the first time the page opens.
    // "# Heading" lines are headings, blank lines are gaps, the rest is shown as written
    // (through Tr, so a line can be given a Japanese version in ja.txt like any UI text).
    std::vector<std::string> g_Credits;
    bool g_CreditsLoaded = false;

    void LoadCredits()
    {
        g_CreditsLoaded = true;
        g_Credits.clear();
        std::ifstream file("asset\\text\\credits.txt", std::ios::binary);
        std::string line;
        while (std::getline(file, line))
        {
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            if (g_Credits.empty() && line.size() >= 3 && (unsigned char)line[0] == 0xEF &&
                (unsigned char)line[1] == 0xBB && (unsigned char)line[2] == 0xBF)
                line.erase(0, 3);           // UTF-8 byte order mark
            g_Credits.push_back(line);
        }
    }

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

// ---------------------------------------------------------------- Comic Noir look
namespace
{
    ImVec4 Rgb(unsigned int rgb, float a = 1.0f)
    {
        return ImVec4(((rgb >> 16) & 0xff) / 255.0f, ((rgb >> 8) & 0xff) / 255.0f, (rgb & 0xff) / 255.0f, a);
    }
    ImU32 Rgb32(unsigned int rgb, float a = 1.0f)
    {
        return ImGui::GetColorU32(Rgb(rgb, a));
    }
}

void ComicNoir::Apply()
{
    ImGuiStyle& st = ImGui::GetStyle();
    ImGui::StyleColorsDark(&st);
    st.WindowRounding = 8.0f;
    st.ChildRounding = 6.0f;
    st.PopupRounding = 6.0f;
    st.FrameRounding = 5.0f;
    st.GrabRounding = 4.0f;
    st.TabRounding = 5.0f;
    st.ScrollbarRounding = 6.0f;
    st.WindowBorderSize = 3.0f;         // the thick white outline
    st.ChildBorderSize = 2.0f;
    st.PopupBorderSize = 2.0f;
    st.FrameBorderSize = 2.0f;
    st.TabBorderSize = 1.0f;

    ImVec4* c = st.Colors;
    const ImVec4 panel(0.086f, 0.086f, 0.118f, 0.95f);          // #16161e
    c[ImGuiCol_Text] = ImVec4(0.91f, 0.91f, 0.94f, 1.0f);
    c[ImGuiCol_TextDisabled] = ImVec4(0.50f, 0.50f, 0.58f, 1.0f);
    c[ImGuiCol_WindowBg] = panel;
    c[ImGuiCol_ChildBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_PopupBg] = ImVec4(0.09f, 0.09f, 0.12f, 0.98f);
    c[ImGuiCol_Border] = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
    c[ImGuiCol_BorderShadow] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_FrameBg] = ImVec4(0.13f, 0.13f, 0.17f, 1.0f);
    c[ImGuiCol_FrameBgHovered] = ImVec4(0.18f, 0.18f, 0.25f, 1.0f);
    c[ImGuiCol_FrameBgActive] = ImVec4(0.22f, 0.22f, 0.32f, 1.0f);
    c[ImGuiCol_TitleBg] = ImVec4(0.06f, 0.06f, 0.08f, 1.0f);
    c[ImGuiCol_TitleBgActive] = ImVec4(0.06f, 0.06f, 0.08f, 1.0f);
    c[ImGuiCol_TitleBgCollapsed] = ImVec4(0.06f, 0.06f, 0.08f, 1.0f);
    c[ImGuiCol_MenuBarBg] = ImVec4(0.10f, 0.10f, 0.13f, 1.0f);
    c[ImGuiCol_ScrollbarBg] = ImVec4(0.05f, 0.05f, 0.07f, 0.6f);
    c[ImGuiCol_ScrollbarGrab] = ImVec4(0.75f, 0.75f, 0.80f, 0.8f);
    c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.90f, 0.90f, 0.95f, 0.9f);
    c[ImGuiCol_ScrollbarGrabActive] = Rgb(kYellow);
    c[ImGuiCol_CheckMark] = Rgb(kYellow);
    c[ImGuiCol_SliderGrab] = Rgb(kYellow);
    c[ImGuiCol_SliderGrabActive] = ImVec4(1.0f, 0.92f, 0.45f, 1.0f);
    c[ImGuiCol_Button] = Rgb(kRed);
    c[ImGuiCol_ButtonHovered] = ImVec4(1.0f, 0.45f, 0.40f, 1.0f);
    c[ImGuiCol_ButtonActive] = ImVec4(0.80f, 0.14f, 0.14f, 1.0f);
    c[ImGuiCol_Header] = Rgb(kBlue, 0.45f);
    c[ImGuiCol_HeaderHovered] = Rgb(kBlue, 0.65f);
    c[ImGuiCol_HeaderActive] = Rgb(kBlue, 0.85f);
    c[ImGuiCol_Separator] = ImVec4(1.0f, 1.0f, 1.0f, 0.45f);
    c[ImGuiCol_SeparatorHovered] = Rgb(kBlue, 0.8f);
    c[ImGuiCol_SeparatorActive] = Rgb(kBlue);
    c[ImGuiCol_ResizeGrip] = ImVec4(1.0f, 1.0f, 1.0f, 0.2f);
    c[ImGuiCol_ResizeGripHovered] = Rgb(kBlue, 0.7f);
    c[ImGuiCol_ResizeGripActive] = Rgb(kBlue);
    c[ImGuiCol_Tab] = ImVec4(0.13f, 0.13f, 0.17f, 1.0f);
    c[ImGuiCol_TabHovered] = Rgb(kBlue, 0.7f);
    c[ImGuiCol_TabSelected] = Rgb(kBlue, 0.55f);
    c[ImGuiCol_PlotHistogram] = Rgb(kYellow);
    c[ImGuiCol_PlotHistogramHovered] = ImVec4(1.0f, 0.92f, 0.45f, 1.0f);
    c[ImGuiCol_TableHeaderBg] = ImVec4(0.13f, 0.13f, 0.17f, 1.0f);
    c[ImGuiCol_TableBorderStrong] = ImVec4(1.0f, 1.0f, 1.0f, 0.6f);
    c[ImGuiCol_TableBorderLight] = ImVec4(1.0f, 1.0f, 1.0f, 0.25f);
    c[ImGuiCol_TextSelectedBg] = Rgb(kBlue, 0.35f);
    c[ImGuiCol_NavCursor] = Rgb(kYellow);
}

// Only the part that shows (a strip along the right and one along the bottom), so a
// see-through window (the HUD's) does not turn blue where the shadow would sit behind it.
void ComicNoir::WindowShadow(unsigned int rgb, float alpha)
{
    const float off = 6.0f * UiScale();
    const ImVec2 p = ImGui::GetWindowPos(), sz = ImGui::GetWindowSize();
    const float x1 = p.x + sz.x, y1 = p.y + sz.y;
    const float r = std::min(ImGui::GetStyle().WindowRounding, off);
    ImDrawList* bg = ImGui::GetBackgroundDrawList();
    const ImU32 col = Rgb32(rgb, alpha);
    bg->AddRectFilled(ImVec2(x1 - r, p.y + off), ImVec2(x1 + off, y1 + off), col, r, ImDrawFlags_RoundCornersRight);
    bg->AddRectFilled(ImVec2(p.x + off, y1 - r), ImVec2(x1 - r, y1 + off), col, r, ImDrawFlags_RoundCornersBottomLeft);
}

void ComicNoir::ItemShadow(float w, float h, unsigned int rgb, float alpha)
{
    const float off = 4.0f * UiScale();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    if (w <= 0.0f)
        w = ImGui::GetContentRegionAvail().x;
    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(p.x + off, p.y + off), ImVec2(p.x + w + off, p.y + h + off),
        Rgb32(rgb, alpha), ImGui::GetStyle().FrameRounding);
}

void ComicNoir::OutlinedText(ImDrawList* draw, float x, float y, float size, unsigned int rgb, const char* text)
{
    const float o = std::max(1.0f, size * 0.08f);
    const ImU32 black = IM_COL32(0, 0, 0, 255);
    ImFont* font = ImGui::GetFont();
    for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++)
            if (dx || dy)
                draw->AddText(font, size, ImVec2(x + dx * o, y + dy * o), black, text);
    draw->AddText(font, size, ImVec2(x + o, y + o * 1.6f), black, text);     // a little drop below
    draw->AddText(font, size, ImVec2(x, y), Rgb32(rgb), text);
}

void ComicNoir::Title(const char* text, unsigned int rgb)
{
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float size = ImGui::GetFontSize();
    const ImVec2 ts = ImGui::CalcTextSize(text);
    OutlinedText(ImGui::GetWindowDrawList(), p.x, p.y, size, rgb, text);
    ImGui::Dummy(ImVec2(ts.x + size * 0.1f, ts.y + size * 0.1f));
}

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
    m_ShowCredits = false;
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
        const bool back = esc || Input::PadTrigger(Input::PadB);     // the controller's B: back as Esc
        if (back && m_ShowCredits)
            m_ShowCredits = false;          // Esc on the Credits page goes back to the options
        else if (back)
            Close();
        else if (m_ShowCredits)
            DrawCredits();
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
    ComicNoir::WindowShadow();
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
    ComicNoir::WindowShadow();
    ImGui::PushFont(NULL, 18.0f);

    ImGui::PushFont(NULL, 26.0f);
    ComicNoir::Title(Tr("Options"));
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
    // the melee reach ring on the floor (VFX)
    const char* rings[3] = { Tr("Off"), Tr("While attacking"), Tr("Always") };
    int& ringMode = VFX::GetSettings().reachRing;
    ringMode = std::min(std::max(ringMode, 0), 2);
    const bool ring = ImGui::Combo(Tr("Attack range ring"), &ringMode, rings, 3);
    const bool mouse = ImGui::Checkbox(Tr("Mouse aim"), &MouseAim::GetSettings().enabled);
    const bool holdAim = ImGui::Checkbox(Tr("Hold to aim throws"), &MouseAim::GetSettings().holdToAim);
    // Controls: Auto (keyboard first, follows what you use), keyboard only, or one controller
    const char* controls[Input::ControlModeCount] = { Tr("Auto (keyboard first)"), Tr("Keyboard & mouse"),
                                                      Tr("Xbox controller"), Tr("PlayStation controller") };
    const bool mode = ImGui::Combo(Tr("Input device"), &Input::ControlModeSetting(), controls, Input::ControlModeCount);
    if (Input::ControlModeSetting() != Input::ControlKeyboard)
    {
        const char* name = Input::PadName();
        if (name[0])
            ImGui::TextColored(kDim, Tr("Controller found: %s"), Tr(name));
        else
            ImGui::TextColored(kDim, "%s", Tr("No controller found"));
    }
    const bool rumble = ImGui::Checkbox(Tr("Controller vibration"), &Input::RumbleEnabled());
    if (rumble && Input::RumbleEnabled())
        Input::Rumble(0.5f, 0.2f);                  // a short buzz to show it is on
    if (numbers || markers || ring || mouse || holdAim || rumble || mode)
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
    if (Input::PadConnected())
    {
        ImGui::PopFont();
        ImGui::SeparatorText(Tr("Controller"));
        ImGui::PushFont(NULL, 15.0f);
        const bool ps = Input::PlayStationStyle();
        ImGui::TextColored(kDim, "%s", ps ? Tr("L stick move   R stick aim   R2 / \xE2\x96\xA1 attack & mine (hold)")
                                          : Tr("L stick move   R stick aim   RT / X attack & mine (hold)"));
        ImGui::TextColored(kDim, "%s", ps ? Tr("L2 / \xC3\x97 skill   R1 / \xE2\x96\xB3 weapon skill   L1 bomb")
                                          : Tr("LT / A skill   RB / Y weapon skill   LB bomb"));
        ImGui::TextColored(kDim, "%s", ps ? Tr("D-pad up potion   D-pad down torch   Create craft   Options options")
                                          : Tr("D-pad up potion   D-pad down torch   View craft   Menu options"));
        ImGui::TextColored(kDim, "%s", ps ? Tr("Hold L1, the Miner skill or R1, aim with the R stick, release to throw")
                                          : Tr("Hold LB, the Miner skill or RB, aim with the R stick, release to throw"));
        ImGui::TextColored(kDim, "%s", ps ? Tr("Menus: D-pad to move, \xC3\x97 to confirm, \xE2\x97\x8B to go back")
                                          : Tr("Menus: D-pad to move, A to confirm, B to go back"));
    }
    ImGui::PopFont();

    // ---- Buttons
    ImGui::Spacing();
    Prompts* prompts = Manager::GetGameObj<Prompts>();
    const float bw = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 3.0f) / 4.0f;
    if (ImGui::Button(m_FromTitle ? Tr("Back") : Tr("Back to game"), ImVec2(bw, 40.0f * s)))
        Close();
    ImGui::SameLine();
    ImGui::BeginDisabled(prompts == nullptr);       // only during a run
    // in the tutorial the same button skips it: a fresh town, as if Skip was picked at the start
    if (ImGui::Button(TutorialRun() ? Tr("Skip tutorial") : Tr("Restart run"), ImVec2(bw, 40.0f * s)))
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
        Input::RumbleEnabled() = true;
        Input::ControlModeSetting() = Input::ControlAuto;
        VFX::GetSettings().reachRing = 1;           // while attacking
        ApplyOptions();
        SaveData::SaveSettings();                   // language stays as it is
    }
    ImGui::SameLine();
    if (ImGui::Button(Tr("Credits"), ImVec2(bw, 40.0f * s)))
    {
        g_ConfirmQuit = false;
        m_ShowCredits = true;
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

// The Credits page, in the same window as the options: credits.txt in a scrolling area, Back below
void OptionsMenu::DrawCredits()
{
    if (!g_CreditsLoaded)
        LoadCredits();
    const float s = UiScale();
    const ImVec2 size(std::min(560.0f * s, SCREEN_WIDTH - 20.0f), std::min(710.0f * s, SCREEN_HEIGHT - 20.0f));
    ImGui::SetNextWindowPos(ImVec2((SCREEN_WIDTH - size.x) * 0.5f, (SCREEN_HEIGHT - size.y) * 0.5f));
    ImGui::SetNextWindowSize(size);
    ImGui::Begin("##options", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar);
    ComicNoir::WindowShadow();
    ImGui::PushFont(NULL, 18.0f);

    ImGui::PushFont(NULL, 26.0f);
    ComicNoir::Title(Tr("Credits"));
    ImGui::PopFont();
    ImGui::SameLine();
    ImGui::TextColored(kDim, "%s", Tr("Esc to go back"));
    ImGui::Separator();

    // the list scrolls; the Back button stays at the bottom
    const float buttonH = 40.0f * s;
    ImGui::BeginChild("##credits", ImVec2(0.0f, -(buttonH + ImGui::GetStyle().ItemSpacing.y * 2.0f)));
    if (g_Credits.empty())
        ImGui::TextColored(kDim, "asset\\text\\credits.txt not found");
    for (const std::string& line : g_Credits)
    {
        if (line.empty())
            ImGui::Spacing();
        else if (line[0] == '#')
        {
            size_t start = 1;
            while (start < line.size() && line[start] == ' ')
                start++;
            ImGui::Spacing();
            ImGui::PushStyleColor(ImGuiCol_Text, kGold);
            ImGui::SeparatorText(Tr(line.c_str() + start));
            ImGui::PopStyleColor();
        }
        else if (line.compare(0, 4, "http") == 0)
            ImGui::TextColored(kDim, "%s", line.c_str());   // links: shown dim, not clickable
        else
            ImGui::TextWrapped("%s", Tr(line.c_str()));
    }
    ImGui::EndChild();

    if (ImGui::Button(Tr("Back"), ImVec2(-1.0f, buttonH)))
        m_ShowCredits = false;

    ImGui::PopFont();
    ImGui::End();
}
