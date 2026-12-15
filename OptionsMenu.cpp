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
            if (UiTheme::Button(names[i], w, 0.0f) && !on)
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

// ---------------------------------------------------------------- Treasure Map look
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

void UiTheme::Apply()
{
    ImGuiStyle& st = ImGui::GetStyle();
    ImGui::StyleColorsLight(&st);
    st.WindowRounding = 3.0f;           // paper: nearly square corners
    st.ChildRounding = 3.0f;
    st.PopupRounding = 3.0f;
    st.FrameRounding = 2.0f;
    st.GrabRounding = 2.0f;
    st.TabRounding = 2.0f;
    st.ScrollbarRounding = 2.0f;
    st.WindowBorderSize = 0.0f;         // the torn edge is the sheet itself (WindowFrame)
    st.ChildBorderSize = 1.0f;
    st.PopupBorderSize = 2.0f;
    st.FrameBorderSize = 2.0f;
    st.TabBorderSize = 1.0f;

    ImVec4* c = st.Colors;
    c[ImGuiCol_Text] = Rgb(kInk);
    c[ImGuiCol_TextDisabled] = Rgb(0x8a6a48);
    c[ImGuiCol_WindowBg] = Rgb(kParchment, 0.0f);    // clear: UiTheme::WindowFrame draws the sheet
    c[ImGuiCol_ChildBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_PopupBg] = Rgb(kParchment, 0.99f);
    c[ImGuiCol_Border] = Rgb(kBrown);
    c[ImGuiCol_BorderShadow] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_FrameBg] = Rgb(kPaper);
    c[ImGuiCol_FrameBgHovered] = Rgb(0xeedcae);
    c[ImGuiCol_FrameBgActive] = Rgb(kTan);
    c[ImGuiCol_TitleBg] = Rgb(kBurnt);
    c[ImGuiCol_TitleBgActive] = Rgb(kBurnt);
    c[ImGuiCol_TitleBgCollapsed] = Rgb(kBurnt);
    c[ImGuiCol_MenuBarBg] = Rgb(kPaper);
    c[ImGuiCol_ScrollbarBg] = Rgb(kPaper, 0.6f);
    c[ImGuiCol_ScrollbarGrab] = Rgb(kBurnt, 0.8f);
    c[ImGuiCol_ScrollbarGrabHovered] = Rgb(kBrown, 0.9f);
    c[ImGuiCol_ScrollbarGrabActive] = Rgb(kRed);
    c[ImGuiCol_CheckMark] = Rgb(kRed);
    c[ImGuiCol_SliderGrab] = Rgb(kRed);
    c[ImGuiCol_SliderGrabActive] = Rgb(kDeepRed);
    c[ImGuiCol_Button] = Rgb(kRed, 0.0f);            // see-through: only the dashed border shows
    c[ImGuiCol_ButtonHovered] = Rgb(kRed, 0.12f);
    c[ImGuiCol_ButtonActive] = Rgb(kRed, 0.22f);
    c[ImGuiCol_Header] = Rgb(kRed, 0.22f);
    c[ImGuiCol_HeaderHovered] = Rgb(kRed, 0.35f);
    c[ImGuiCol_HeaderActive] = Rgb(kRed, 0.5f);
    c[ImGuiCol_Separator] = Rgb(kBrown, 0.5f);
    c[ImGuiCol_SeparatorHovered] = Rgb(kRed, 0.8f);
    c[ImGuiCol_SeparatorActive] = Rgb(kRed);
    c[ImGuiCol_ResizeGrip] = Rgb(kBrown, 0.25f);
    c[ImGuiCol_ResizeGripHovered] = Rgb(kRed, 0.6f);
    c[ImGuiCol_ResizeGripActive] = Rgb(kRed);
    c[ImGuiCol_Tab] = Rgb(0xe2c690);
    c[ImGuiCol_TabHovered] = Rgb(kRed, 0.35f);
    c[ImGuiCol_TabSelected] = Rgb(kParchment);
    c[ImGuiCol_PlotHistogram] = Rgb(kRed);
    c[ImGuiCol_PlotHistogramHovered] = Rgb(kDeepRed);
    c[ImGuiCol_TableHeaderBg] = Rgb(kPaper);
    c[ImGuiCol_TableBorderStrong] = Rgb(kBrown, 0.7f);
    c[ImGuiCol_TableBorderLight] = Rgb(kBrown, 0.3f);
    c[ImGuiCol_TextSelectedBg] = Rgb(kRed, 0.3f);
    c[ImGuiCol_NavCursor] = Rgb(kRed);
}

// The torn parchment sheet. The outline is the mock-up's: 19 points around the box, most on
// the edges, nudged in by up to ~6 px (scaled) so the edge looks torn. Then rings of the same
// outline drawn inward (26, 14, 7, 3 px), each a colour of the gradient: plain parchment in the
// middle, tan near the edge and burnt brown on the edge itself. Drawn as one mesh of triangles
// with per-vertex colours, so the fade is smooth.
void UiTheme::Parchment(ImDrawList* draw, const ImVec2& a, const ImVec2& b, float alpha)
{
    if (b.x - a.x < 4.0f || b.y - a.y < 4.0f || alpha <= 0.0f)
        return;
    const float s = UiScale();
    // the outline in percent of the box (x, y), clockwise from the top-left
    static const float kPoly[][2] = {
        { 2, 4 }, { 12, 0 }, { 30, 3 }, { 52, 0 }, { 70, 4 }, { 90, 1 }, { 100, 6 }, { 97, 30 }, { 100, 55 },
        { 98, 80 }, { 100, 96 }, { 80, 100 }, { 60, 97 }, { 38, 100 }, { 16, 97 }, { 0, 100 }, { 3, 75 },
        { 0, 50 }, { 2, 25 } };
    const int n = (int)(sizeof(kPoly) / sizeof(kPoly[0]));
    // ring 0 is the middle (all points meet there), ring kRings-1 the torn edge
    const int kRings = 6;
    const float kInset[kRings] = { 0.0f, 26.0f, 14.0f, 7.0f, 3.0f, 0.0f };     // px inside the edge
    const unsigned int kCol[kRings] = { kParchment, kParchment, 0xecd8aa, 0xd8b880, 0xb48a50, kBurnt };

    ImVec2 edge[n];
    for (int i = 0; i < n; i++)
    {
        // a point on an edge (within a few percent of it) sits a few pixels in, not a few
        // percent, so a big window is no more torn than a small one
        const float u = kPoly[i][0] / 100.0f, v = kPoly[i][1] / 100.0f;
        const float x = u <= 0.03f ? a.x + u * 200.0f * s : u >= 0.97f ? b.x - (1.0f - u) * 200.0f * s : a.x + (b.x - a.x) * u;
        const float y = v <= 0.06f ? a.y + v * 100.0f * s : v >= 0.94f ? b.y - (1.0f - v) * 100.0f * s : a.y + (b.y - a.y) * v;
        edge[i] = ImVec2(x, y);
    }
    const ImVec2 mid((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
    const float half = std::min(b.x - a.x, b.y - a.y) * 0.5f;

    draw->PushClipRect(a, b, false);        // the whole sheet, also the window's padding
    draw->PrimReserve(n * (kRings - 1) * 6, n * kRings);
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    const unsigned int base = draw->_VtxCurrentIdx;
    for (int r = 0; r < kRings; r++)
    {
        const ImU32 col = Rgb32(kCol[r], alpha);
        for (int i = 0; i < n; i++)
        {
            const ImVec2 d(mid.x - edge[i].x, mid.y - edge[i].y);
            const float len = std::max(1.0f, sqrtf(d.x * d.x + d.y * d.y));
            const float k = r == 0 ? 1.0f : std::min(1.0f, std::min(kInset[r] * s, half) / len);
            draw->PrimWriteVtx(ImVec2(edge[i].x + d.x * k, edge[i].y + d.y * k), uv, col);
        }
    }
    for (int r = 0; r + 1 < kRings; r++)
        for (int i = 0; i < n; i++)
        {
            const int j = (i + 1) % n;
            const ImDrawIdx a0 = (ImDrawIdx)(base + r * n + i), a1 = (ImDrawIdx)(base + r * n + j);
            const ImDrawIdx b0 = (ImDrawIdx)(base + (r + 1) * n + i), b1 = (ImDrawIdx)(base + (r + 1) * n + j);
            draw->PrimWriteIdx(a0); draw->PrimWriteIdx(b0); draw->PrimWriteIdx(b1);
            draw->PrimWriteIdx(a0); draw->PrimWriteIdx(b1); draw->PrimWriteIdx(a1);
        }
    draw->PopClipRect();
}

// The window's background: the theme's WindowBg is clear, so this sheet is all there is. It
// reaches 6 px (scaled) past the window on every side, so the torn edge and its burnt rim stay
// in that margin and never touch the window's contents.
void UiTheme::WindowFrame(float alpha)
{
    const float out = 6.0f * UiScale();
    const ImVec2 p = ImGui::GetWindowPos(), sz = ImGui::GetWindowSize();
    Parchment(ImGui::GetWindowDrawList(), ImVec2(p.x - out, p.y - out), ImVec2(p.x + sz.x + out, p.y + sz.y + out), alpha);
}

void UiTheme::Tag(const char* text, unsigned int rgb)
{
    Tag(text, Rgb(rgb));
}

void UiTheme::Tag(const char* text, const ImVec4& color)
{
    const float s = UiScale(), padX = 4.0f * s, padY = 1.0f * s;
    const ImVec2 p = ImGui::GetCursorScreenPos(), ts = ImGui::CalcTextSize(text);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(p, ImVec2(p.x + ts.x + padX * 2.0f, p.y + ts.y + padY * 2.0f), Rgb32(kPaper), 2.0f * s);
    draw->AddText(ImVec2(p.x + padX, p.y + padY), ImGui::GetColorU32(color), text);
    ImGui::Dummy(ImVec2(ts.x + padX * 2.0f, ts.y + padY * 2.0f));
}

void UiTheme::Note(const char* text, float alpha)
{
    const float s = UiScale(), padX = 10.0f * s, padY = 4.0f * s;
    const ImVec2 p = ImGui::GetCursorScreenPos(), ts = ImGui::CalcTextSize(text);
    const ImVec2 q(p.x + ts.x + padX * 2.0f, p.y + ts.y + padY * 2.0f);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(p, q, Rgb32(kPaper, alpha), 2.0f * s);
    draw->AddRect(p, q, Rgb32(kBrown, alpha), 2.0f * s, 0, 1.0f);
    draw->AddText(ImVec2(p.x + padX, p.y + padY), Rgb32(0x4a2a10, alpha), text);
    ImGui::Dummy(ImVec2(q.x - p.x, q.y - p.y));
}

ImVec2 UiTheme::Slot(float d)
{
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImVec2 c(p.x + d * 0.5f, p.y + d * 0.5f);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    // tan at the rim (#d2b078) to cream in the middle (#f2e0b4), in 6 steps
    for (int i = 0; i <= 5; i++)
    {
        const float k = i / 5.0f;
        const int r = 0xd2 + (int)((0xf2 - 0xd2) * k), g = 0xb0 + (int)((0xe0 - 0xb0) * k), bl = 0x78 + (int)((0xb4 - 0x78) * k);
        draw->AddCircleFilled(c, d * 0.5f * (1.0f - k * 0.85f), IM_COL32(r, g, bl, 255));
    }
    draw->AddCircle(c, d * 0.5f - 1.0f, Rgb32(kBrown), 0, 2.0f * UiScale());
    ImGui::Dummy(ImVec2(d, d));
    return p;
}

void UiTheme::ItemFrame(float w, float h)
{
    const float ring = 2.0f * UiScale();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    if (w <= 0.0f)
        w = ImGui::GetContentRegionAvail().x;
    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(p.x - ring, p.y - ring), ImVec2(p.x + w + ring, p.y + h + ring),
        Rgb32(kPaper), ImGui::GetStyle().FrameRounding + ring);
}

void UiTheme::OutlinedText(ImDrawList* draw, float x, float y, float size, unsigned int rgb, const char* text,
                           unsigned int outlineRgb)
{
    const float o = std::max(1.0f, size * 0.07f);
    const ImU32 outline = Rgb32(outlineRgb);
    ImFont* font = ImGui::GetFont();
    for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++)
            if (dx || dy)
                draw->AddText(font, size, ImVec2(x + dx * o, y + dy * o), outline, text);
    draw->AddText(font, size, ImVec2(x, y), Rgb32(rgb), text);
}

void UiTheme::Title(const char* text, unsigned int rgb)
{
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float size = ImGui::GetFontSize();
    const ImVec2 ts = ImGui::CalcTextSize(text);
    OutlinedText(ImGui::GetWindowDrawList(), p.x, p.y, size, rgb, text);
    ImGui::Dummy(ImVec2(ts.x + size * 0.1f, ts.y + size * 0.1f));
}

bool UiTheme::Button(const char* label, float w, float h, bool redText)
{
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    if (redText)
        ImGui::PushStyleColor(ImGuiCol_Text, Rgb(kDeepRed));
    const bool pressed = ImGui::Button(label, ImVec2(w, h));
    if (redText)
        ImGui::PopStyleColor();
    ImGui::PopStyleVar();

    // the dashes: each edge from its corner, 7 px dash, 4 px gap (UI scaled)
    const float s = UiScale(), dash = 7.0f * s, gap = 4.0f * s, t = 2.0f * s;
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    const ImU32 col = Rgb32(ImGui::IsItemHovered() ? kDeepRed : kRed);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    auto dashes = [&](ImVec2 from, ImVec2 to)
    {
        const float len = sqrtf((to.x - from.x) * (to.x - from.x) + (to.y - from.y) * (to.y - from.y));
        if (len <= 0.0f)
            return;
        const float dx = (to.x - from.x) / len, dy = (to.y - from.y) / len;
        for (float d = 0.0f; d < len; d += dash + gap)
        {
            const float e = std::min(d + dash, len);
            draw->AddLine(ImVec2(from.x + dx * d, from.y + dy * d), ImVec2(from.x + dx * e, from.y + dy * e), col, t);
        }
    };
    const float i = t * 0.5f;           // inside the item, so the line is not clipped
    dashes(ImVec2(a.x + i, a.y + i), ImVec2(b.x - i, a.y + i));
    dashes(ImVec2(b.x - i, a.y + i), ImVec2(b.x - i, b.y - i));
    dashes(ImVec2(b.x - i, b.y - i), ImVec2(a.x + i, b.y - i));
    dashes(ImVec2(a.x + i, b.y - i), ImVec2(a.x + i, a.y + i));
    return pressed;
}

// Keep the hue, cap the brightness: the brightest channel becomes at most 0.45 (dark enough on
// #f4e4bc), and greys stay greys
ImVec4 UiTheme::Ink(const ImVec4& c)
{
    const float mx = std::max(c.x, std::max(c.y, c.z));
    const float k = mx > 0.45f ? 0.45f / mx : 1.0f;
    return ImVec4(c.x * k, c.y * k, c.z * k, c.w);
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
    ImGui::Begin("##optionsbutton", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
        ImGuiWindowFlags_AlwaysAutoResize);
    UiTheme::WindowFrame(0.9f);         // a small parchment sheet, so the red text reads over the cave
    if (UiTheme::Button(Tr("Options (Esc)"), 130.0f * s, 0.0f))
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
    UiTheme::WindowFrame();
    ImGui::PushFont(NULL, 18.0f);

    ImGui::PushFont(NULL, 26.0f);
    UiTheme::Title(Tr("Options"));
    ImGui::PopFont();
    ImGui::SameLine();
    ImGui::TextColored(UiTheme::Ink(kDim), "%s", Tr("Esc to close"));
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
            ImGui::TextColored(UiTheme::Ink(kDim), Tr("Controller found: %s"), Tr(name));
        else
            ImGui::TextColored(UiTheme::Ink(kDim), "%s", Tr("No controller found"));
    }
    const bool rumble = ImGui::Checkbox(Tr("Controller vibration"), &Input::RumbleEnabled());
    if (rumble && Input::RumbleEnabled())
        Input::Rumble(0.5f, 0.2f);                  // a short buzz to show it is on
    if (numbers || ring || mouse || holdAim || rumble || mode)
    {
        ApplyOptions();
        SaveData::SaveSettings();
    }
    ImGui::PopItemWidth();

    // ---- Controls (read only)
    ImGui::SeparatorText(Tr("Controls"));
    ImGui::PushFont(NULL, 15.0f);
    ImGui::TextColored(UiTheme::Ink(kDim), "%s", Tr("WASD move   Mouse aim   J / Space / Left click attack & mine (hold)"));
    ImGui::TextColored(UiTheme::Ink(kDim), "%s", Tr("K / Shift / Right click skill   Z / Middle click weapon skill"));
    ImGui::TextColored(UiTheme::Ink(kDim), "%s", Tr("Q potion   C craft   E bomb   F torch   R restart   Esc options"));
    ImGui::TextColored(UiTheme::Ink(kDim), "%s", Tr("Hold E, the Miner skill or Z to aim a throw, release to throw"));
    if (Input::PadConnected())
    {
        ImGui::PopFont();
        ImGui::SeparatorText(Tr("Controller"));
        ImGui::PushFont(NULL, 15.0f);
        const bool ps = Input::PlayStationStyle();
        ImGui::TextColored(UiTheme::Ink(kDim), "%s", ps ? Tr("L stick move   R stick aim   R2 / \xE2\x96\xA1 attack & mine (hold)")
                                          : Tr("L stick move   R stick aim   RT / X attack & mine (hold)"));
        ImGui::TextColored(UiTheme::Ink(kDim), "%s", ps ? Tr("L2 / \xC3\x97 skill   R1 / \xE2\x96\xB3 weapon skill   L1 bomb")
                                          : Tr("LT / A skill   RB / Y weapon skill   LB bomb"));
        ImGui::TextColored(UiTheme::Ink(kDim), "%s", ps ? Tr("D-pad up potion   D-pad down torch   Create craft   Options options")
                                          : Tr("D-pad up potion   D-pad down torch   View craft   Menu options"));
        ImGui::TextColored(UiTheme::Ink(kDim), "%s", ps ? Tr("Hold L1, the Miner skill or R1, aim with the R stick, release to throw")
                                          : Tr("Hold LB, the Miner skill or RB, aim with the R stick, release to throw"));
        ImGui::TextColored(UiTheme::Ink(kDim), "%s", ps ? Tr("Menus: D-pad to move, \xC3\x97 to confirm, \xE2\x97\x8B to go back")
                                          : Tr("Menus: D-pad to move, A to confirm, B to go back"));
    }
    ImGui::PopFont();

    // ---- Buttons
    ImGui::Spacing();
    Prompts* prompts = Manager::GetGameObj<Prompts>();
    const float bw = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 3.0f) / 4.0f;
    if (UiTheme::Button(m_FromTitle ? Tr("Back") : Tr("Back to game"), bw, 40.0f * s))
        Close();
    ImGui::SameLine();
    ImGui::BeginDisabled(prompts == nullptr);       // only during a run
    // in the tutorial the same button skips it: a fresh town, as if Skip was picked at the start
    if (UiTheme::Button(TutorialRun() ? Tr("Skip tutorial") : Tr("Restart run"), bw, 40.0f * s))
    {
        Close();
        Prompts::RequestRestart();                  // opens the existing restart prompt
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (UiTheme::Button(Tr("Reset settings"), bw, 40.0f * s))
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
    if (UiTheme::Button(Tr("Credits"), bw, 40.0f * s))
    {
        g_ConfirmQuit = false;
        m_ShowCredits = true;
    }

    // Quit: needed in borderless fullscreen, which has no title bar to close. Asks once first.
    // WM_CLOSE goes through the normal message loop, so the game shuts down cleanly (Alt+F4 too).
    if (!g_ConfirmQuit)
    {
        if (UiTheme::Button(Tr("Quit game"), -1.0f, 34.0f * s))
            g_ConfirmQuit = true;
    }
    else
    {
        const float hw = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.86f, 0.53f, 0.42f, 1.0f));     // red clay: ink still reads on it
        if (UiTheme::Button(Tr("Yes, quit"), hw, 34.0f * s))
        {
            if (m_Dirty)
                SaveData::SaveSettings();
            PostMessage(GetWindow(), WM_CLOSE, 0, 0);
        }
        ImGui::PopStyleColor();
        ImGui::SameLine();
        if (UiTheme::Button(Tr("Cancel"), hw, 34.0f * s))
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
    UiTheme::WindowFrame();
    ImGui::PushFont(NULL, 18.0f);

    ImGui::PushFont(NULL, 26.0f);
    UiTheme::Title(Tr("Credits"));
    ImGui::PopFont();
    ImGui::SameLine();
    ImGui::TextColored(UiTheme::Ink(kDim), "%s", Tr("Esc to go back"));
    ImGui::Separator();

    // the list scrolls; the Back button stays at the bottom
    const float buttonH = 40.0f * s;
    ImGui::BeginChild("##credits", ImVec2(0.0f, -(buttonH + ImGui::GetStyle().ItemSpacing.y * 2.0f)));
    if (g_Credits.empty())
        ImGui::TextColored(UiTheme::Ink(kDim), "asset\\text\\credits.txt not found");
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
            ImGui::PushStyleColor(ImGuiCol_Text, UiTheme::Ink(kGold));
            ImGui::SeparatorText(Tr(line.c_str() + start));
            ImGui::PopStyleColor();
        }
        else if (line.compare(0, 4, "http") == 0)
            ImGui::TextColored(UiTheme::Ink(kDim), "%s", line.c_str());   // links: shown dim, not clickable
        else
            ImGui::TextWrapped("%s", Tr(line.c_str()));
    }
    ImGui::EndChild();

    if (UiTheme::Button(Tr("Back"), -1.0f, buttonH))
        m_ShowCredits = false;

    ImGui::PopFont();
    ImGui::End();
}
