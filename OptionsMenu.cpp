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
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "imgui/imgui.h"
#include "imgui/imgui_impl_dx11.h"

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

// The UI was laid out for 1280 x 720 at 100%; past 150% of that it no longer fits (the HUD panel
// meets the map and the log), so the scale is limited by the window's size
float UiScaleLimit()
{
    return std::max(1.0f, std::min(SCREEN_WIDTH / (1280.0f / 1.5f), SCREEN_HEIGHT / (720.0f / 1.5f)));
}

float UiScale() { return std::min(g_Options.uiScale / 100.0f, UiScaleLimit()); }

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

namespace
{
    struct { float x0, y0, x1, y1; int frame; } g_Rect[UiTheme::RectCount] = {};
}

void UiTheme::SetRect(ScreenRect which, float x0, float y0, float x1, float y1)
{
    g_Rect[which] = { x0, y0, x1, y1, ImGui::GetFrameCount() };
}

bool UiTheme::GetRect(ScreenRect which, float& x0, float& y0, float& x1, float& y1)
{
    const auto& r = g_Rect[which];
    if (r.frame <= 0 || ImGui::GetFrameCount() - r.frame > 1)
        return false;           // not drawn this frame or the last one
    x0 = r.x0; y0 = r.y0; x1 = r.x1; y1 = r.y1;
    return true;
}

void UiTheme::IconTag(const char* icon, const char* text, unsigned int rgb)
{
    IconTag(icon, text, Rgb(rgb));
}

void UiTheme::IconTag(const char* icon, const char* text, const ImVec4& color)
{
    if (!HasGameIcon(icon))
    {
        Tag(text, color);
        return;
    }
    const float s = UiScale(), padX = 4.0f * s, padY = 1.0f * s;
    const ImVec2 p = ImGui::GetCursorScreenPos(), ts = ImGui::CalcTextSize(text);
    const float side = ts.y + padY * 2.0f, gap = 3.0f * s;      // the icon fills the tag's height
    const ImVec2 q(p.x + padX + side + gap + ts.x + padX, p.y + side);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(p, q, Rgb32(kPaper), 2.0f * s);
    GameIcon(draw, icon, p.x + padX * 0.5f, p.y, p.x + padX * 0.5f + side, p.y + side);
    draw->AddText(ImVec2(p.x + padX + side + gap, p.y + padY), ImGui::GetColorU32(color), text);
    ImGui::Dummy(ImVec2(q.x - p.x, q.y - p.y));
}

float UiTheme::IconTagWidth(const char* icon, const char* text)
{
    const float s = UiScale(), ts = ImGui::CalcTextSize(text).x;
    if (!HasGameIcon(icon))
        return ts + 8.0f * s;
    return ts + 8.0f * s + ImGui::GetTextLineHeight() + 2.0f * s + 3.0f * s;
}

void UiTheme::Note(const char* text, float alpha, float maxWidth)
{
    const float s = UiScale(), padX = 10.0f * s, padY = 4.0f * s;
    const float wrap = maxWidth > padX * 2.0f ? maxWidth - padX * 2.0f : 0.0f;    // 0: one line
    const ImVec2 p = ImGui::GetCursorScreenPos(), ts = ImGui::CalcTextSize(text, nullptr, false, wrap > 0.0f ? wrap : -1.0f);
    const ImVec2 q(p.x + ts.x + padX * 2.0f, p.y + ts.y + padY * 2.0f);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(p, q, Rgb32(kPaper, alpha), 2.0f * s);
    draw->AddRect(p, q, Rgb32(kBrown, alpha), 2.0f * s, 0, 1.0f);
    draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(p.x + padX, p.y + padY), Rgb32(0x4a2a10, alpha), text,
                  nullptr, wrap);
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

namespace
{
    // A button's width as ImGui works it out: w > 0 as given, w < 0 the room to the right edge
    // less -w (0: auto, not used here)
    float ButtonWidth(float w)
    {
        return w > 0.0f ? w : std::max(4.0f, ImGui::GetContentRegionAvail().x + w);
    }
}

bool UiTheme::Button(const char* label, float w, float h, bool redText)
{
    // A label wider than the button is drawn smaller, just enough to fit (as the card names are),
    // so no language ever cuts it off. w <= 0 (auto or "to the edge") is measured as ImGui does.
    const float room = ButtonWidth(w) - ImGui::GetStyle().FramePadding.x * 2.0f;
    const float textW = ImGui::CalcTextSize(label, nullptr, true).x;
    const bool shrink = w != 0.0f && room > 0.0f && textW > room;
    const float frameH = h > 0.0f ? h : ImGui::GetFrameHeight();    // the height the normal font gives it
    if (shrink)
    {
        const ImGuiStyle& st = ImGui::GetStyle();
        const float base = ImGui::GetFontSize() / std::max(0.01f, st.FontScaleMain * st.FontScaleDpi);  // unscaled
        ImGui::PushFont(NULL, base * room / textW);
    }
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    if (redText)
        ImGui::PushStyleColor(ImGuiCol_Text, Rgb(kDeepRed));
    const bool pressed = ImGui::Button(label, ImVec2(w, frameH));
    if (redText)
        ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    if (shrink)
        ImGui::PopFont();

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
    // the font follows the UI scale, which also changes with the window size (UiScaleLimit)
    ImGui::GetStyle().FontScaleMain = UiScale();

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
        // no button on screen: Esc (or the controller's Menu button) opens it
        if (esc && !blocked && !m_BlockedLastFrame)
            Open();
    }
    m_BlockedLastFrame = blocked;
}

// ---------------------------------------------------------------- button icons
// Keys drawn as parchment key caps, mouse buttons as a small mouse, controller buttons in
// Xbox or PlayStation style. A spec string lists them (see UiTheme::Icons in OptionsMenu.h).
namespace
{
    enum IconKind : unsigned char { IKey, IArrows, IMouse, IFace, IShoulder, IStick, IDpad, ISmall, IText, ISep };
    struct IconTok
    {
        IconKind kind = IText;
        int arg = 0;
        char text[48] = "";
    };

    ImU32 Rgba32(unsigned int rgb, float a)
    {
        return IM_COL32((rgb >> 16) & 0xff, (rgb >> 8) & 0xff, rgb & 0xff, (int)(255.0f * std::min(1.0f, std::max(0.0f, a))));
    }
    const unsigned int kPadBody = 0x2e2a2a, kPadText = 0xf4ecdc, kPadRing = 0x706864, kPadDim = 0x807874;

    // the next token of a spec; false at its end
    bool NextIcon(const char*& s, IconTok& t)
    {
        while (*s == ' ')
            s++;
        if (!*s)
            return false;
        int n = 0;
        auto put = [&](char c) { if (n < (int)sizeof(t.text) - 1) t.text[n++] = c; };
        t.arg = 0;
        if (*s == '[' || *s == '{')
        {
            const bool key = *s == '[';
            const char close = key ? ']' : '}';
            s++;
            while (*s && *s != close)
                put(*s++);
            if (*s)
                s++;
            t.text[n] = 0;
            t.kind = !key ? IText : strcmp(t.text, "arrows") == 0 ? IArrows : IKey;
            return true;
        }
        while (*s && *s != ' ')
            put(*s++);
        t.text[n] = 0;
        static const struct { const char* name; IconKind kind; int arg; } kNames[] =
        {
            { "/", ISep, 0 }, { "+", ISep, 0 }, { "-", ISep, 0 },
            { "mL", IMouse, 0 }, { "mR", IMouse, 1 }, { "mM", IMouse, 2 }, { "mouse", IMouse, 3 },
            { "pA", IFace, 0 }, { "pB", IFace, 1 }, { "pX", IFace, 2 }, { "pY", IFace, 3 },
            { "pLB", IShoulder, 0 }, { "pRB", IShoulder, 1 }, { "pLT", IShoulder, 2 }, { "pRT", IShoulder, 3 },
            { "pLS", IStick, 0 }, { "pRS", IStick, 1 },
            { "pUp", IDpad, 0 }, { "pDown", IDpad, 1 }, { "pLeft", IDpad, 2 }, { "pRight", IDpad, 3 },
            { "pDpad", IDpad, 4 }, { "pLR", IDpad, 5 },
            { "pView", ISmall, 0 }, { "pMenu", ISmall, 1 },
        };
        for (const auto& k : kNames)
            if (strcmp(t.text, k.name) == 0)
            {
                t.kind = k.kind;
                t.arg = k.arg;
                return true;
            }
        t.kind = IText;                 // any other word: text
        return true;
    }

    const char* ShoulderName(int arg, bool ps)
    {
        static const char* xb[4] = { "LB", "RB", "LT", "RT" };
        static const char* pl[4] = { "L1", "R1", "L2", "R2" };
        return ps ? pl[arg & 3] : xb[arg & 3];
    }
    const char* SmallName(int arg, bool ps)
    {
        static const char* xb[2] = { "View", "Menu" };
        static const char* pl[2] = { "Create", "Options" };
        return ps ? pl[arg & 1] : xb[arg & 1];
    }
    // ---- the Input_UI pack (asset\texture\Input_UI, 64 px): keys, mouse and generic controller
    // buttons as images. Loaded on first use; an icon whose image is missing is drawn instead.
    enum PackTex { PKeyA, PKeyD, PKeyE, PKeyS, PKeyW, PKeyEnter, PKeyEsc, PKeySpace, PBlank, PBlankWide,
                   PMouseLeft, PMouseRight, PMousePlain, PFaceDown, PFaceRight, PFaceLeft, PFaceUp,
                   PDpad, PStick, PPlus, PackCount };
    const wchar_t* const kPackPath[PackCount] =
    {
        L"asset\\texture\\Input_UI\\normal\\64\\Keyboard\\inp_key_a.png",
        L"asset\\texture\\Input_UI\\normal\\64\\Keyboard\\inp_key_d.png",
        L"asset\\texture\\Input_UI\\normal\\64\\Keyboard\\inp_key_e.png",
        L"asset\\texture\\Input_UI\\normal\\64\\Keyboard\\inp_key_s.png",
        L"asset\\texture\\Input_UI\\normal\\64\\Keyboard\\inp_key_w.png",
        L"asset\\texture\\Input_UI\\normal\\64\\Keyboard\\inp_key_enter.png",
        L"asset\\texture\\Input_UI\\normal\\64\\Keyboard\\inp_key_esc.png",
        L"asset\\texture\\Input_UI\\normal\\64\\Keyboard\\inp_key_space.png",
        L"asset\\texture\\Input_UI\\normal_notext\\64\\Keyboard\\inp_key_a.png",       // a blank key
        L"asset\\texture\\Input_UI\\normal_notext\\64\\Keyboard\\inp_key_enter.png",   // a blank wide key
        L"asset\\texture\\Input_UI\\normal\\64\\Mouse\\inp_mouse_left.png",
        L"asset\\texture\\Input_UI\\normal\\64\\Mouse\\inp_mouse_right.png",
        L"asset\\texture\\Input_UI\\normal\\64\\Mouse\\inp_mouse_plain.png",
        L"asset\\texture\\Input_UI\\normal\\64\\Generic\\inp_gen_face_down.png",
        L"asset\\texture\\Input_UI\\normal\\64\\Generic\\inp_gen_face_right.png",
        L"asset\\texture\\Input_UI\\normal\\64\\Generic\\inp_gen_face_left.png",
        L"asset\\texture\\Input_UI\\normal\\64\\Generic\\inp_gen_face_up.png",
        L"asset\\texture\\Input_UI\\normal\\64\\Generic\\inp_gen_dpad.png",
        L"asset\\texture\\Input_UI\\normal\\64\\Generic\\inp_gen_stick.png",
        L"asset\\texture\\Input_UI\\normal\\64\\Flairs\\inp_flair_plus.png",
    };
    ID3D11ShaderResourceView* g_Pack[2][PackCount] = {};    // [0] the 32 px images, [1] the 64 px ones
    bool g_PackTried = false;
    const unsigned int kPackInk = 0x2f1e1e;     // the pack's letter colour, for letters drawn on blank keys

    // A PNG as a texture. ImGui's sampler reads only the top mip level, so small icons use the
    // pack's 32 px images and big ones its 64 px images (Pack), rather than mipmaps.
    ID3D11ShaderResourceView* LoadPackImage(const wchar_t* path)
    {
        TexMetadata meta;
        ScratchImage loaded, converted;
        if (FAILED(LoadFromWICFile(path, WIC_FLAGS_IGNORE_SRGB, &meta, loaded)))
            return nullptr;
        const ScratchImage* src = &loaded;
        if (meta.format != DXGI_FORMAT_R8G8B8A8_UNORM)
        {
            if (FAILED(Convert(*loaded.GetImage(0, 0, 0), DXGI_FORMAT_R8G8B8A8_UNORM, TEX_FILTER_DEFAULT,
                               TEX_THRESHOLD_DEFAULT, converted)))
                return nullptr;
            src = &converted;
        }
        ID3D11ShaderResourceView* srv = nullptr;
        if (FAILED(CreateShaderResourceView(Renderer::GetDevice(), src->GetImages(), src->GetImageCount(),
                                            src->GetMetadata(), &srv)))
            return nullptr;
        return srv;
    }
    // The image for an icon h pixels high: the 32 px one up to 40 px, else the 64 px one (either
    // when the other is missing)
    ID3D11ShaderResourceView* Pack(PackTex i, float h)
    {
        if (!g_PackTried)
        {
            g_PackTried = true;
            for (int k = 0; k < PackCount; k++)
            {
                // (not named "small": the Windows headers #define small as char)
                std::wstring path32 = kPackPath[k];
                const size_t at = path32.find(L"\\64\\");
                if (at != std::wstring::npos)
                    path32.replace(at, 4, L"\\32\\");
                g_Pack[0][k] = LoadPackImage(path32.c_str());
                g_Pack[1][k] = LoadPackImage(kPackPath[k]);
            }
        }
        const int want = h <= 40.0f ? 0 : 1;
        return g_Pack[want][i] ? g_Pack[want][i] : g_Pack[1 - want][i];
    }

    float TextW(const char* text, float size)
    {
        return ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.0f, text).x;
    }
    // the font size of an icon h high
    float IconFont(float h) { return h * 0.68f; }

    // The pack image for an icon, or nullptr (then it is drawn): wide = twice as wide as high;
    // overlay = text to write on a blank key or a stick
    ID3D11ShaderResourceView* PackImage(const IconTok& t, float h, bool& wide, const char*& overlay)
    {
        wide = false;
        overlay = nullptr;
        switch (t.kind)
        {
        case IKey:
        {
            static const struct { const char* name; PackTex tex; bool wide; } kKeys[] =
            {
                { "A", PKeyA, false }, { "D", PKeyD, false }, { "E", PKeyE, false }, { "S", PKeyS, false },
                { "W", PKeyW, false }, { "Enter", PKeyEnter, true }, { "Esc", PKeyEsc, false }, { "Space", PKeySpace, true },
            };
            for (const auto& k : kKeys)
                if (strcmp(t.text, k.name) == 0 && Pack(k.tex, h))
                {
                    wide = k.wide;
                    return Pack(k.tex, h);
                }
            // any other key: a blank key with its name written on (wide when the name is long)
            overlay = t.text;
            wide = TextW(t.text, h * 0.42f) > h * 0.5f;
            return Pack(wide ? PBlankWide : PBlank, h);
        }
        case IArrows:
            wide = true;
            return Pack(PBlankWide, h);
        case IMouse:
        {
            // the pack has no middle-button mouse: the middle one is the plain mouse with its
            // wheel lit (drawn over it in DrawIcon); its scroll icon reads as "scroll"
            static const PackTex kMouse[4] = { PMouseLeft, PMouseRight, PMousePlain, PMousePlain };
            return Pack(kMouse[t.arg & 3], h);
        }
        case IFace:
        {
            // the pack's generic buttons, the one to press lit: A / Cross bottom, B / Circle right,
            // X / Square left, Y / Triangle top
            static const PackTex kFace[4] = { PFaceDown, PFaceRight, PFaceLeft, PFaceUp };
            return Pack(kFace[t.arg & 3], h);
        }
        case IStick:
            overlay = t.arg == 0 ? "L" : "R";
            return Pack(PStick, h);
        case IDpad:
            return Pack(PDpad, h);
        case ISep:
            return t.text[0] == '+' ? Pack(PPlus, h) : nullptr;
        default:
            return nullptr;
        }
    }

    float IconWidth(const IconTok& t, bool ps, float h)
    {
        const float s = UiScale(), fs = IconFont(h);
        bool wide;
        const char* overlay;
        if (PackImage(t, h, wide, overlay))
            return t.kind == ISep ? h * 0.6f : t.kind == IMouse ? h * 0.75f : wide ? h * 2.0f : h;
        switch (t.kind)
        {
        case IKey:      return std::max(h, TextW(t.text, fs) + 10.0f * s);
        case IArrows:   return h * 1.5f;
        case IMouse:    return h * 0.7f;
        case IShoulder: return TextW(ShoulderName(t.arg, ps), fs * 0.75f) + 12.0f * s;
        case ISmall:    return TextW(SmallName(t.arg, ps), fs * 0.7f) + 12.0f * s;
        case IText:     return TextW(Tr(t.text), fs);
        case ISep:      return TextW(t.text, fs);
        default:        return h;   // face buttons, sticks, d-pad
        }
    }

    // a small filled triangle pointing dir (0 up, 1 down, 2 left, 3 right) around c
    void Arrow(ImDrawList* draw, ImVec2 c, float r, int dir, ImU32 col)
    {
        const float dx[4] = { 0, 0, -1, 1 }, dy[4] = { -1, 1, 0, 0 };
        const ImVec2 tip(c.x + dx[dir] * r, c.y + dy[dir] * r);
        const ImVec2 a(c.x - dx[dir] * r * 0.6f - dy[dir] * r, c.y - dy[dir] * r * 0.6f + dx[dir] * r);
        const ImVec2 b(c.x - dx[dir] * r * 0.6f + dy[dir] * r, c.y - dy[dir] * r * 0.6f - dx[dir] * r);
        draw->AddTriangleFilled(tip, a, b, col);
    }

    // one icon with its top-left at p, h high; text and separators in textCol
    void DrawIcon(ImDrawList* draw, const IconTok& t, bool ps, ImVec2 p, float h, ImU32 textCol, float alpha)
    {
        using namespace UiTheme;
        const float s = UiScale(), w = IconWidth(t, ps, h), fs = IconFont(h);
        const ImVec2 q(p.x + w, p.y + h), c(p.x + w * 0.5f, p.y + h * 0.5f);
        ImFont* font = ImGui::GetFont();
        auto col = [&](unsigned int rgb) { return Rgba32(rgb, alpha); };
        auto centred = [&](const char* text, float size, ImU32 colour, ImVec2 at)
        {
            const ImVec2 ts = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
            draw->AddText(font, size, ImVec2(at.x - ts.x * 0.5f, at.y - ts.y * 0.5f), colour, text);
        };
        // the pack's image, with the key's name, the stick's letter or the d-pad's direction on it
        bool wide;
        const char* overlay;
        if (ID3D11ShaderResourceView* img = PackImage(t, h, wide, overlay))
        {
            const ImU32 tint = col(0xffffff);
            if (t.kind == IMouse)       // the mouse image is narrow: centre the square on the icon
            {
                draw->AddImage((ImTextureID)(intptr_t)img, ImVec2(c.x - h * 0.5f, p.y), ImVec2(c.x + h * 0.5f, q.y),
                               ImVec2(0, 0), ImVec2(1, 1), tint);
                if (t.arg == 2)
                {
                    // the middle button: the wheel (x 30-34, y 13-24 of the 64 px image) in the
                    // pack's orange, as the left and right icons light their button
                    const float x0 = c.x + (29.5f / 64.0f - 0.5f) * h, x1 = c.x + (35.0f / 64.0f - 0.5f) * h;
                    const float y0 = p.y + 12.5f / 64.0f * h, y1 = p.y + 25.0f / 64.0f * h;
                    draw->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), col(0xc3612d), (x1 - x0) * 0.5f);
                }
            }
            else if (t.kind == ISep)
                draw->AddImage((ImTextureID)(intptr_t)img, ImVec2(c.x - h * 0.3f, c.y - h * 0.3f),
                               ImVec2(c.x + h * 0.3f, c.y + h * 0.3f), ImVec2(0, 0), ImVec2(1, 1), tint);
            else
                draw->AddImage((ImTextureID)(intptr_t)img, p, q, ImVec2(0, 0), ImVec2(1, 1), tint);
            const ImVec2 face(c.x, p.y + h * 0.45f);      // the middle of a key's top face
            if (t.kind == IKey && overlay)
            {
                // as big and heavy as the pack's own letters: drawn twice, half a pixel apart
                float size = h * 0.56f;
                const float room = (wide ? h * 2.0f : h) * 0.66f;
                const float tw = TextW(overlay, size);
                if (tw > room)
                    size *= room / tw;
                const float o = std::max(0.5f, h / 52.0f);
                centred(overlay, size, col(kPackInk), ImVec2(face.x - o * 0.5f, face.y));
                centred(overlay, size, col(kPackInk), ImVec2(face.x + o * 0.5f, face.y));
            }
            else if (t.kind == IArrows)
            {
                const float a = h * 0.13f;
                Arrow(draw, ImVec2(face.x, face.y - a * 1.2f), a * 0.8f, 0, col(kPackInk));
                Arrow(draw, ImVec2(face.x, face.y + a * 1.2f), a * 0.8f, 1, col(kPackInk));
                Arrow(draw, ImVec2(face.x - a * 2.6f, face.y), a * 0.8f, 2, col(kPackInk));
                Arrow(draw, ImVec2(face.x + a * 2.6f, face.y), a * 0.8f, 3, col(kPackInk));
            }
            else if (t.kind == IStick && overlay)
            {
                const float o = std::max(0.5f, h / 52.0f);
                centred(overlay, h * 0.42f, col(kPackInk), ImVec2(c.x - o * 0.5f, c.y));
                centred(overlay, h * 0.42f, col(kPackInk), ImVec2(c.x + o * 0.5f, c.y));
            }
            else if (t.kind == IDpad && t.arg != 4)
            {
                // the direction to press: an orange arrow on that arm (pLR: left and right)
                const float dx[4] = { 0, 0, -1, 1 }, dy[4] = { -1, 1, 0, 0 };
                for (int d = 0; d < 4; d++)
                    if (d == t.arg || (t.arg == 5 && d >= 2))
                        Arrow(draw, ImVec2(c.x + dx[d] * h * 0.31f, c.y + dy[d] * h * 0.31f), h * 0.15f, d, col(0xe0702a));
            }
            return;
        }
        switch (t.kind)
        {
        case IKey:
        case IArrows:
        {
            // a key cap: a darker edge below the parchment face
            const float r = 3.0f * s, edge = 2.0f * s;
            draw->AddRectFilled(p, q, col(0xc8a868), r);
            draw->AddRectFilled(p, ImVec2(q.x, q.y - edge), col(kParchment), r);
            draw->AddRect(p, q, col(kBrown), r, 0, 1.0f * s);
            const ImVec2 face(c.x, c.y - edge * 0.5f);
            if (t.kind == IKey)
                centred(t.text, fs, col(kInk), face);
            else
            {
                const float a = h * 0.17f;
                Arrow(draw, ImVec2(face.x, face.y - a * 1.1f), a * 0.75f, 0, col(kInk));
                Arrow(draw, ImVec2(face.x, face.y + a * 1.1f), a * 0.75f, 1, col(kInk));
                Arrow(draw, ImVec2(face.x - a * 2.2f, face.y), a * 0.75f, 2, col(kInk));
                Arrow(draw, ImVec2(face.x + a * 2.2f, face.y), a * 0.75f, 3, col(kInk));
            }
            break;
        }
        case IMouse:
        {
            const float r = w * 0.48f, split = p.y + h * 0.45f;
            draw->AddRectFilled(p, q, col(kParchment), r);
            if (t.arg == 0)
                draw->AddRectFilled(p, ImVec2(c.x, split), col(kRed), r, ImDrawFlags_RoundCornersTopLeft);
            else if (t.arg == 1)
                draw->AddRectFilled(ImVec2(c.x, p.y), ImVec2(q.x, split), col(kRed), r, ImDrawFlags_RoundCornersTopRight);
            draw->AddRect(p, q, col(kBrown), r, 0, 1.0f * s);
            draw->AddLine(ImVec2(p.x, split), ImVec2(q.x, split), col(kBrown), 1.0f * s);
            draw->AddLine(ImVec2(c.x, p.y), ImVec2(c.x, split), col(kBrown), 1.0f * s);
            // the wheel
            const ImVec2 wa(c.x - w * 0.11f, p.y + h * 0.12f), wb(c.x + w * 0.11f, p.y + h * 0.33f);
            draw->AddRectFilled(wa, wb, t.arg == 2 ? col(kRed) : col(kPaper), w * 0.1f);
            draw->AddRect(wa, wb, col(kBrown), w * 0.1f, 0, 1.0f * s);
            break;
        }
        case IFace:
        {
            const float r = h * 0.5f - 0.5f * s;
            if (!ps)
            {
                // Xbox: a coloured button with its white letter
                static const unsigned int colour[4] = { 0x3c9a3c, 0xc23a2a, 0x2e6cc4, 0xd2a21e };
                static const char* letter[4] = { "A", "B", "X", "Y" };
                draw->AddCircleFilled(c, r, col(colour[t.arg]));
                centred(letter[t.arg], fs * 0.9f, col(kPadText), c);
            }
            else
            {
                // PlayStation: a dark button with the coloured shape
                static const unsigned int colour[4] = { 0x7c9ce8, 0xe86a6a, 0xe08ac8, 0x4cc8a8 };
                const ImU32 k = col(colour[t.arg]);
                const float a = r * 0.45f, th = 1.6f * s;
                draw->AddCircleFilled(c, r, col(kPadBody));
                if (t.arg == 0)
                {
                    draw->AddLine(ImVec2(c.x - a, c.y - a), ImVec2(c.x + a, c.y + a), k, th);
                    draw->AddLine(ImVec2(c.x - a, c.y + a), ImVec2(c.x + a, c.y - a), k, th);
                }
                else if (t.arg == 1)
                    draw->AddCircle(c, a * 1.05f, k, 0, th);
                else if (t.arg == 2)
                    draw->AddRect(ImVec2(c.x - a * 0.9f, c.y - a * 0.9f), ImVec2(c.x + a * 0.9f, c.y + a * 0.9f), k, 0.0f, 0, th);
                else
                    draw->AddTriangle(ImVec2(c.x, c.y - a * 1.1f), ImVec2(c.x - a * 1.1f, c.y + a * 0.75f),
                                      ImVec2(c.x + a * 1.1f, c.y + a * 0.75f), k, th);
            }
            break;
        }
        case IShoulder:
            // bumpers flat, triggers rounded on top
            // (inset a little, to sit with the pack's images, which have a margin)
            if (t.arg < 2)
                draw->AddRectFilled(ImVec2(p.x, p.y + h * 0.2f), ImVec2(q.x, q.y - h * 0.2f), col(kPadBody), 3.0f * s);
            else
                draw->AddRectFilled(ImVec2(p.x, p.y + h * 0.1f), ImVec2(q.x, q.y - h * 0.1f), col(kPadBody), h * 0.4f,
                                    ImDrawFlags_RoundCornersTop);
            centred(ShoulderName(t.arg, ps), fs * 0.75f, col(kPadText), c);
            break;
        case IStick:
        {
            const float r = h * 0.5f - 0.5f * s;
            draw->AddCircleFilled(c, r, col(kPadBody));
            draw->AddCircle(c, r * 0.68f, col(kPadRing), 0, 1.5f * s);
            centred(t.arg == 0 ? "L" : "R", fs * 0.8f, col(kPadText), c);
            break;
        }
        case IDpad:
        {
            const float a = h * 0.17f, l = h * 0.5f - 0.5f * s;
            const float dx[4] = { 0, 0, -1, 1 }, dy[4] = { -1, 1, 0, 0 };
            draw->AddRectFilled(ImVec2(c.x - a, c.y - l), ImVec2(c.x + a, c.y + l), col(kPadBody), 1.5f * s);
            draw->AddRectFilled(ImVec2(c.x - l, c.y - a), ImVec2(c.x + l, c.y + a), col(kPadBody), 1.5f * s);
            for (int d = 0; d < 4; d++)
            {
                // the direction to press: its arm lit orange (pLR: left and right)
                const bool lit = d == t.arg || (t.arg == 5 && d >= 2);
                if (lit)
                {
                    const ImVec2 e(c.x + dx[d] * l, c.y + dy[d] * l), m(c.x + dx[d] * a, c.y + dy[d] * a);
                    const float ox = dx[d] == 0 ? a : 0.0f, oy = dy[d] == 0 ? a : 0.0f;
                    draw->AddRectFilled(ImVec2(std::min(e.x, m.x) - ox, std::min(e.y, m.y) - oy),
                                        ImVec2(std::max(e.x, m.x) + ox, std::max(e.y, m.y) + oy), col(0xf0a040), 1.5f * s);
                }
                Arrow(draw, ImVec2(c.x + dx[d] * l * 0.6f, c.y + dy[d] * l * 0.6f), a * 0.7f, d,
                      lit ? col(kPadBody) : col(kPadDim));
            }
            break;
        }
        case ISmall:
            draw->AddRectFilled(ImVec2(p.x, p.y + h * 0.2f), ImVec2(q.x, q.y - h * 0.2f), col(kPadBody), h * 0.3f);
            centred(SmallName(t.arg, ps), fs * 0.7f, col(kPadText), c);
            break;
        case IText:
        case ISep:
        {
            const char* text = t.kind == IText ? Tr(t.text) : t.text;
            const float th = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, text).y;
            draw->AddText(font, fs, ImVec2(p.x, c.y - th * 0.5f), textCol, text);
            break;
        }
        }
    }

    float SpecWidth(const char* spec, bool ps, float h)
    {
        const float gap = 4.0f * UiScale();
        float w = 0.0f;
        IconTok t;
        for (const char* s = spec; NextIcon(s, t); )
            w += IconWidth(t, ps, h) + gap;
        return std::max(0.0f, w - gap);
    }
    void DrawSpec(ImDrawList* draw, ImVec2 p, const char* spec, bool ps, float h, ImU32 textCol, float alpha)
    {
        const float gap = 4.0f * UiScale();
        IconTok t;
        for (const char* s = spec; NextIcon(s, t); )
        {
            DrawIcon(draw, t, ps, p, h, textCol, alpha);
            p.x += IconWidth(t, ps, h) + gap;
        }
    }
    // the spec as an ImGui item at the cursor
    void SpecItem(const char* spec, bool ps, float h)
    {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        DrawSpec(ImGui::GetWindowDrawList(), p, spec, ps, h, ImGui::GetColorU32(UiTheme::Ink(kDim)), 1.0f);
        ImGui::Dummy(ImVec2(std::max(1.0f, SpecWidth(spec, ps, h)), h));
    }
}

float UiTheme::IconHeight()
{
    return ImGui::GetFontSize() + 11.0f * UiScale();      // the pack's images have a small margin
}

float UiTheme::IconsWidth(const char* spec, float h)
{
    return SpecWidth(spec, Input::PlayStationStyle(), h > 0.0f ? h : IconHeight());
}

void UiTheme::Icons(const char* spec, float h)
{
    SpecItem(spec, Input::PlayStationStyle(), h > 0.0f ? h : IconHeight());
}

void UiTheme::DrawIcons(ImDrawList* draw, float x, float y, const char* spec, float h, unsigned int textRgb, float alpha)
{
    DrawSpec(draw, ImVec2(x, y), spec, Input::PlayStationStyle(), h, Rgba32(textRgb, alpha), alpha);
}

// ---------------------------------------------------------------- Deepvein_UI icons
// asset\texture\Deepvein_UI\atlas\ui_128.png: 176 icons of 128 px, 16 across and 11 down, in the
// order of its icons.csv (kGameIconId). Loaded once with mipmaps; drawn with a sampler that reads
// them (ImGui's own reads only the top level), so a 20 px icon is as smooth as a 64 px one.
namespace
{
    const int kGameIconCols = 16, kGameIconRows = 11;
    const char* const kGameIconId[kGameIconCols * kGameIconRows] =
    {
        "stone", "copper", "silver", "gold", "crystal", "gel", "fang", "stone_core",
        "potion", "bomb", "torch", "bigger_bag", "heart_charm", "swift_boots", "cave_map", "health",
        "starter_pick", "copper_pick", "silver_pick", "gold_pick", "starter_armor", "copper_mail", "silver_mail", "gold_mail",
        "old_lantern", "copper_lantern", "gold_lantern", "crystal_lantern", "crystal_drill", "crystal_mail", "armor", "craft",
        "warriors_sword", "miners_pickaxe", "mages_staff", "rogues_daggers", "ember_sword", "crystal_blade", "quarry_axe", "thunder_hammer",
        "barbed_spear", "rockbreaker_maul", "fire_staff", "frost_wand", "spark_bow", "venom_bow", "frostfang_daggers", "equipment",
        "lunge", "ground_slam", "blink", "fan_of_knives", "flame_arc", "crystal_storm", "earthsplitter", "thunderclap",
        "javelin", "quake", "meteor", "ice_nova", "volley", "toxic_cloud", "blizzard_step", "stun",
        "whirlwind", "dynamite", "frost_nova", "shadow_dash", "warrior", "miner", "mage", "rogue",
        "fire", "frost", "shock", "venom", "earth", "burn", "frozen", "poison",
        "settings", "attack_power", "mining_power", "movement_speed", "critical_hit", "attack_speed", "attack_range", "cooldown",
        "experience", "level_up", "floor", "lamp_radius", "max_health", "healing", "armor_up", "luck",
        "language", "brightness", "render_quality", "shadows", "camera_distance", "screen_shake", "damage_numbers", "window_mode",
        "resolution", "fps_limit", "vsync", "ui_scale", "mouse_aim", "hold_to_aim", "input_device", "vibration",
        "potion_pouch", "iron_skin", "big_bomb", "prospector", "sword_wave", "chain_blast", "split_bolt", "venom_blade",
        "broad_blade", "life_steal", "pierce", "knockback", "chain_lightning", "chill", "shatter", "stagger",
        "cards", "quest_log", "tutorial", "compass", "play", "pause", "restart", "exit",
        "confirm", "close", "locked", "unlocked", "warning", "death", "boss", "descend",
        "pointer", "pointer_pressed", "crosshair", "crosshair_attack", "aim_ring", "aim_ring_attack", "back", "drop",
        "interact", "expand_bag", "upgrade", "loot", "key", "journal", "keyboard", "movement",
        "focus", "leech", "motherlode", "combo", "dodge", "regeneration", "magnet", "guard",
        "strength", "potion_reserve", "reach", "blast_radius", "treasure", "tier_1", "tier_2", "tier_3",
    };
    ID3D11ShaderResourceView* g_GameIcons = nullptr;
    ID3D11SamplerState* g_GameIconSampler = nullptr;
    bool g_GameIconsTried = false;

    bool LoadGameIcons()
    {
        if (g_GameIconsTried)
            return g_GameIcons != nullptr;
        g_GameIconsTried = true;
        TexMetadata meta;
        ScratchImage loaded, converted, mips;
        if (FAILED(LoadFromWICFile(L"asset\\texture\\Deepvein_UI\\atlas\\ui_128.png", WIC_FLAGS_IGNORE_SRGB, &meta, loaded)))
            return false;
        const ScratchImage* src = &loaded;
        if (meta.format != DXGI_FORMAT_R8G8B8A8_UNORM)
        {
            if (FAILED(Convert(*loaded.GetImage(0, 0, 0), DXGI_FORMAT_R8G8B8A8_UNORM, TEX_FILTER_DEFAULT,
                               TEX_THRESHOLD_DEFAULT, converted)))
                return false;
            src = &converted;
        }
        // 2048 x 1408: the 128 px cells stay whole down to 4 px, so icons do not bleed into each other
        if (SUCCEEDED(GenerateMipMaps(*src->GetImage(0, 0, 0), TEX_FILTER_BOX | TEX_FILTER_SEPARATE_ALPHA, 6, mips)))
            src = &mips;
        if (FAILED(CreateShaderResourceView(Renderer::GetDevice(), src->GetImages(), src->GetImageCount(),
                                            src->GetMetadata(), &g_GameIcons)))
        {
            g_GameIcons = nullptr;
            return false;
        }
        D3D11_SAMPLER_DESC sd = {};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.ComparisonFunc = D3D11_COMPARISON_ALWAYS;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        if (FAILED(Renderer::GetDevice()->CreateSamplerState(&sd, &g_GameIconSampler)))
            g_GameIconSampler = nullptr;
        return true;
    }

    // ImGui draw callback: the next images read the mip levels
    void UseGameIconSampler(const ImDrawList*, const ImDrawCmd*)
    {
        ImGui_ImplDX11_RenderState* rs = (ImGui_ImplDX11_RenderState*)ImGui::GetPlatformIO().Renderer_RenderState;
        if (rs && g_GameIconSampler)
            rs->DeviceContext->PSSetSamplers(0, 1, &g_GameIconSampler);
    }

    int GameIconIndex(const char* id)
    {
        if (!id || !id[0])
            return -1;
        for (int i = 0; i < kGameIconCols * kGameIconRows; i++)
            if (strcmp(kGameIconId[i], id) == 0)
                return i;
        return -1;
    }
}

bool UiTheme::HasGameIcon(const char* id)
{
    return GameIconIndex(id) >= 0 && LoadGameIcons();
}

bool UiTheme::GameIcon(ImDrawList* draw, const char* id, float x0, float y0, float x1, float y1, float alpha)
{
    const int i = GameIconIndex(id);
    if (!draw || i < 0 || !LoadGameIcons())
        return false;
    const float side = std::min(x1 - x0, y1 - y0);
    if (side <= 0.0f)
        return false;
    const float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f;
    const ImVec2 p0(cx - side * 0.5f, cy - side * 0.5f), p1(cx + side * 0.5f, cy + side * 0.5f);
    // the whole cell (its own transparent margin included, as the pack's README asks)
    const ImVec2 uv0((float)(i % kGameIconCols) / kGameIconCols, (float)(i / kGameIconCols) / kGameIconRows);
    const ImVec2 uv1(uv0.x + 1.0f / kGameIconCols, uv0.y + 1.0f / kGameIconRows);
    const int a = (int)(std::max(0.0f, std::min(1.0f, alpha)) * 255.0f + 0.5f);
    if (g_GameIconSampler)
        draw->AddCallback(UseGameIconSampler, nullptr);
    draw->AddImage((ImTextureID)(intptr_t)g_GameIcons, p0, p1, uv0, uv1, IM_COL32(255, 255, 255, a));
    if (g_GameIconSampler)
        draw->AddCallback(ImDrawCallback_ResetRenderState, nullptr);   // back to ImGui's own sampler
    return true;
}

bool UiTheme::GameIconItem(const char* id, float size)
{
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(size, size));
    return GameIcon(ImGui::GetWindowDrawList(), id, p.x, p.y, p.x + size, p.y + size);
}

void UiTheme::GameIconText(const char* id, float size)
{
    if (!HasGameIcon(id))
        return;
    const float line = ImGui::GetTextLineHeight();
    const float y = ImGui::GetCursorPosY();
    GameIconItem(id, size);
    ImGui::SameLine(0.0f, 4.0f * UiScale());
    if (size > line)
        ImGui::SetCursorPosY(y + (size - line) * 0.5f);   // the text centred on the icon
}

const char* UiTheme::GameIconName(const char* name)
{
    // a few names in a row may be in use at once (e.g. two in one ImGui call)
    static char buf[4][48];
    static int next = 0;
    char* out = buf[next];
    next = (next + 1) % 4;
    size_t n = 0;
    for (const char* c = name ? name : ""; *c && n + 1 < sizeof(buf[0]); c++)
    {
        if (*c >= 'A' && *c <= 'Z')
            out[n++] = (char)(*c - 'A' + 'a');
        else if ((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9'))
            out[n++] = *c;
        else if ((*c == ' ' || *c == '-') && n > 0 && out[n - 1] != '_')
            out[n++] = '_';
    }
    out[n] = 0;
    // the starting gear has its own names in the pack
    if (strcmp(out, "stone_pick") == 0) return "starter_pick";
    if (strcmp(out, "no_armor") == 0)   return "starter_armor";
    return out;
}

void UiTheme::ReleaseIcons()
{
    if (g_GameIcons)
    {
        g_GameIcons->Release();
        g_GameIcons = nullptr;
    }
    if (g_GameIconSampler)
    {
        g_GameIconSampler->Release();
        g_GameIconSampler = nullptr;
    }
    g_GameIconsTried = false;
    for (auto& size : g_Pack)
        for (ID3D11ShaderResourceView*& srv : size)
            if (srv)
            {
                srv->Release();
                srv = nullptr;
            }
    g_PackTried = false;
}

const char* UiTheme::PickIcons(const char* keyboard, const char* pad)
{
    return Input::UsingPad() ? pad : keyboard;
}

void UiTheme::Hint(const char* keyboard, const char* pad, const char* text)
{
    const float h = IconHeight();
    const char* spec = PickIcons(keyboard, pad);
    ImGui::BeginGroup();
    Icons(spec, h);
    if (text && text[0])
    {
        ImGui::SameLine(0.0f, 6.0f * UiScale());
        const float y = ImGui::GetCursorPosY();
        ImGui::SetCursorPosY(y + (h - ImGui::GetTextLineHeight()) * 0.5f);
        ImGui::TextColored(Ink(kDim), "%s", text);
    }
    ImGui::EndGroup();
}

bool UiTheme::IconButton(const char* label, const char* spec, float w, float h)
{
    if (!spec || !spec[0])
        return Button(label, w, h);     // nothing to show (e.g. no controller button for it)
    const float s = UiScale();
    const float ih = std::min(IconHeight(), h > 0.0f ? h - 8.0f * s : IconHeight());
    const float iw = IconsWidth(spec, ih);
    // room for the icons: spaces after the label (the label stays the button's id)
    const float space = std::max(1.0f, ImGui::CalcTextSize(" ").x);
    std::string text = label;
    text.append((size_t)ceilf((iw + 10.0f * s) / space), ' ');
    text += "##";
    text += label;
    // no room for the label and the icons: the label alone (Button shrinks it if it must)
    if (w != 0.0f && ImGui::CalcTextSize(text.c_str(), nullptr, true).x >
        ButtonWidth(w) - ImGui::GetStyle().FramePadding.x * 2.0f)
        return Button(label, w, h);
    const bool pressed = Button(text.c_str(), w, h);
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    // the text is centred: the icons go right after the label, in the room the spaces left
    const float full = ImGui::CalcTextSize(text.c_str(), nullptr, true).x;
    const float x = (a.x + b.x) * 0.5f - full * 0.5f + ImGui::CalcTextSize(label).x + 8.0f * s;
    DrawSpec(ImGui::GetWindowDrawList(), ImVec2(x, (a.y + b.y - ih) * 0.5f), spec, Input::PlayStationStyle(), ih,
             ImGui::GetColorU32(Ink(kDim)), 1.0f);
    return pressed;
}

// ---------------------------------------------------------------- the Controls table
// Every control as a row: the action, its keyboard and mouse icons and its controller buttons
// (Xbox or PlayStation, switchable). Read only. The pad column follows kPadMap in input.cpp.
namespace
{
    int g_PadStyle = -1;                // which controller symbols the table shows: -1 the one in use

    // An option row's Deepvein icon, as high as the widget after it, on the same line
    void RowIcon(const char* id)
    {
        if (!UiTheme::HasGameIcon(id))
            return;
        UiTheme::GameIconItem(id, ImGui::GetFrameHeight());
        ImGui::SameLine(0.0f, 6.0f * UiScale());
    }

    struct ControlRow
    {
        const char* action;
        const char* keyboard;           // nullptr: a group heading
        const char* pad;
    };
    const ControlRow kControls[] =
    {
        { "Moving", nullptr, nullptr },
        { "Move", "[W] [A] [S] [D]", "pLS" },
        { "Aim", "mouse", "pRS" },
        { "Combat", nullptr, nullptr },
        { "Attack & mine (hold)", "[J] / [Space] / mL", "pRT / pX" },
        { "Class skill", "[K] / [Shift] / mR", "pLT / pA" },
        { "Weapon skill", "[Z] / mM", "pRB / pY" },
        { "Bomb", "[E]", "pLB" },
        { "Throw: hold to aim, let go", "[E] / [Z] / [K] {(Miner)}", "pLB / pRB / pLT + pRS" },
        { "Items", nullptr, nullptr },
        { "Potion", "[Q]", "pUp" },
        { "Torch", "[F]", "pDown" },
        { "Craft", "[C]", "pView" },
        { "Game & menus", nullptr, nullptr },
        { "Options", "[Esc]", "pMenu" },
        { "Restart run", "[R]", "{Options menu}" },
        { "Pick a card or class", "[1] - [4]", "pLR + pA" },
        { "Menus: move, choose, back", "[arrows] [Enter] [Esc]", "pDpad pA pB" },
    };
}

// The Controls tab's table, with the switch for the controller symbols above it
static void DrawControlsTable()
{
    const float s = UiScale();
    const bool ps = g_PadStyle < 0 ? Input::PlayStationStyle() : g_PadStyle == 1;
    {
        int style = ps ? 1 : 0;
        const char* names[2] = { "Xbox", "PlayStation" };
        if (Segments("padstyle", style, names, 2))
            g_PadStyle = style;
        ImGui::SameLine();
        ImGui::TextUnformatted(Tr("Controller buttons"));
    }

    ImGui::PushFont(NULL, 15.0f);
    const float h = UiTheme::IconHeight();
    if (ImGui::BeginTable("##controls", 3, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp |
                                            ImGuiTableFlags_PadOuterX))
    {
        ImGui::TableSetupColumn(Tr("Action"), ImGuiTableColumnFlags_WidthStretch, 1.15f);
        ImGui::TableSetupColumn(Tr("Keyboard & mouse"), ImGuiTableColumnFlags_WidthStretch, 1.1f);
        ImGui::TableSetupColumn(Tr("Controller"), ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableHeadersRow();
        for (const ControlRow& row : kControls)
        {
            ImGui::TableNextRow(0, row.keyboard ? h : 0.0f);
            ImGui::TableSetColumnIndex(0);
            if (!row.keyboard)
            {
                // a group heading: deep red, a little space above
                ImGui::Dummy(ImVec2(1.0f, 2.0f * s));
                ImGui::TextColored(UiTheme::Ink(Rgb(UiTheme::kDeepRed)), "%s", Tr(row.action));
                continue;
            }
            // the action wraps in its column (long in Japanese); the row grows, the icons stay centred
            const char* action = Tr(row.action);
            const float colW = ImGui::GetContentRegionAvail().x;
            const ImVec2 p = ImGui::GetCursorScreenPos(), ts = ImGui::CalcTextSize(action, nullptr, false, colW);
            const float rowH = std::max(h, ts.y);
            ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(p.x, p.y + (rowH - ts.y) * 0.5f),
                                                Rgb32(UiTheme::kInk), action, nullptr, colW);
            ImGui::Dummy(ImVec2(ts.x, rowH));
            ImGui::TableSetColumnIndex(1);
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (rowH - h) * 0.5f);
            SpecItem(row.keyboard, ps, h);
            ImGui::TableSetColumnIndex(2);
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (rowH - h) * 0.5f);
            SpecItem(row.pad, ps, h);
        }
        ImGui::EndTable();
    }
    ImGui::TextColored(UiTheme::Ink(kDim), "%s", Tr("K and LT aim a throw only with the Miner's skill"));
    ImGui::PopFont();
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
    UiTheme::Hint("[Esc]", "pB", Tr("Close"));
    ImGui::Separator();

    // two tabs: General (language, display, gameplay) and Controls (input, every control's icons),
    // each with its Deepvein icon before the name
    int tab = 0;
    if (ImGui::BeginTabBar("##optiontabs"))
    {
        const char* tabIcon[2] = { "settings", "keyboard" };
        const char* tabName[2] = { Tr("General"), Tr("Controls") };
        const float ic = ImGui::GetTextLineHeight() + 2.0f * s;
        for (int t = 0; t < 2; t++)
        {
            std::string label;
            if (UiTheme::HasGameIcon(tabIcon[t]))
                label.append((size_t)ceilf((ic + 4.0f * s) / std::max(1.0f, ImGui::CalcTextSize(" ").x)), ' ');
            label += tabName[t];
            label += t == 0 ? "###general" : "###controls";       // the same tab in either language
            const bool open = ImGui::BeginTabItem(label.c_str());
            const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
            const float x = a.x + ImGui::GetStyle().FramePadding.x, y = (a.y + b.y - ic) * 0.5f;
            UiTheme::GameIcon(ImGui::GetWindowDrawList(), tabIcon[t], x, y, x + ic, y + ic);
            if (open)
            {
                tab = t;
                ImGui::EndTabItem();
            }
        }
        ImGui::EndTabBar();
    }
    ImGui::PushItemWidth(-200.0f * s);

    if (tab == 0)
    {
        // ---- Language: its own section at the top; applies and saves on click
        ImGui::SeparatorText(Tr("Language"));
        {
            RowIcon("language");
            int lang = CurrentLanguage() == Language::Japanese ? 1 : 0;
            const char* names[2] = { "English", "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E" };   // "Nihongo" (Japanese) as UTF-8 bytes
            if (Segments("lang", lang, names, 2))
                SetLanguage(lang == 1 ? Language::Japanese : Language::English);   // also saves
        }

        // ---- Display
        ImGui::SeparatorText(Tr("Display"));
        RowIcon("brightness");
        if (StepSlider(Tr("Brightness"), o.brightness, 60, 160, 5))
        {
            ApplyOptions();
            m_Dirty = true;
        }
        {
            Screen::Settings& sc = Screen::GetSettings();
            int mode = (int)sc.mode;
            const char* modes[2] = { Tr("Windowed"), Tr("Borderless fullscreen") };
            RowIcon("window_mode");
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
            RowIcon("resolution");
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
        RowIcon("ui_scale");
        if (StepSlider(Tr("UI scale"), o.uiScale, 75, 200, 25))
        {
            ApplyOptions();
            m_Dirty = true;
        }
        if (o.uiScale / 100.0f > UiScaleLimit())
            ImGui::TextColored(UiTheme::Ink(kDim), Tr("Limited to %d%% at this window size"), (int)(UiScaleLimit() * 100.0f + 0.5f));

        // ---- Graphics
        ImGui::SeparatorText(Tr("Graphics"));
        {
            const char* q[3] = { Tr("Low"), Tr("Medium"), Tr("High") };
            RowIcon("render_quality");
            if (Segments("quality", o.quality, q, 3))
            {
                ApplyOptions();
                SaveData::SaveSettings();
            }
            ImGui::SameLine();
            ImGui::TextUnformatted(Tr("Render quality"));
        }
        RowIcon("shadows");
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
            RowIcon("fps_limit");
            if (ImGui::Combo(Tr("FPS limit"), &current, names, 7))
            {
                fr.limit = kLimits[current];
                SaveData::SaveSettings();
            }
            RowIcon("vsync");
            if (ImGui::Checkbox(Tr("VSync"), &fr.vsync))
                SaveData::SaveSettings();
        }

        // ---- Gameplay
        ImGui::SeparatorText(Tr("Gameplay"));
        RowIcon("camera_distance");
        const bool cam = StepSlider(Tr("Camera distance"), o.cameraDistance, 75, 135, 5);
        RowIcon("screen_shake");
        const bool shake = StepSlider(Tr("Screen shake"), o.shake, 0, 100, 10);
        if (cam || shake)
        {
            ApplyOptions();
            m_Dirty = true;
        }
        RowIcon("damage_numbers");
        const bool numbers = ImGui::Checkbox(Tr("Damage numbers"), &o.damageNumbers);
        // the melee reach ring on the floor (VFX)
        const char* rings[3] = { Tr("Off"), Tr("While attacking"), Tr("Always") };
        int& ringMode = VFX::GetSettings().reachRing;
        ringMode = std::min(std::max(ringMode, 0), 2);
        RowIcon("attack_range");
        const bool ring = ImGui::Combo(Tr("Attack range ring"), &ringMode, rings, 3);
        if (numbers || ring)
        {
            ApplyOptions();
            SaveData::SaveSettings();
        }
    }
    else
    {
        // ---- Controls: aiming, the input device and vibration, then every control with its icons
        ImGui::SeparatorText(Tr("Input"));
        RowIcon("mouse_aim");
        const bool mouse = ImGui::Checkbox(Tr("Mouse aim"), &MouseAim::GetSettings().enabled);
        RowIcon("hold_to_aim");
        const bool holdAim = ImGui::Checkbox(Tr("Hold to aim throws"), &MouseAim::GetSettings().holdToAim);
        // Auto (keyboard first, follows what you use), keyboard only, or one controller
        const char* controls[Input::ControlModeCount] = { Tr("Auto (keyboard first)"), Tr("Keyboard & mouse"),
                                                          Tr("Xbox controller"), Tr("PlayStation controller") };
        RowIcon("input_device");
        const bool mode = ImGui::Combo(Tr("Input device"), &Input::ControlModeSetting(), controls, Input::ControlModeCount);
        if (Input::ControlModeSetting() != Input::ControlKeyboard)
        {
            const char* name = Input::PadName();
            if (name[0])
                ImGui::TextColored(UiTheme::Ink(kDim), Tr("Controller found: %s"), Tr(name));
            else
                ImGui::TextColored(UiTheme::Ink(kDim), "%s", Tr("No controller found"));
        }
        RowIcon("vibration");
        const bool rumble = ImGui::Checkbox(Tr("Controller vibration"), &Input::RumbleEnabled());
        if (rumble && Input::RumbleEnabled())
            Input::Rumble(0.5f, 0.2f);              // a short buzz to show it is on
        if (mouse || holdAim || rumble || mode)
        {
            ApplyOptions();
            SaveData::SaveSettings();
        }
        ImGui::SeparatorText(Tr("Controls"));
        DrawControlsTable();
    }
    ImGui::PopItemWidth();

    // ---- Buttons
    ImGui::Spacing();
    Prompts* prompts = Manager::GetGameObj<Prompts>();
    const char* backLabel = m_FromTitle ? Tr("Back") : Tr("Back to game");
    const char* runLabel = TutorialRun() ? Tr("Skip tutorial") : Tr("Restart run");
    // four in a row; two rows of two when a label would not fit (long in Japanese)
    float widest = 0.0f;
    for (const char* l : { backLabel, runLabel, Tr("Reset settings"), Tr("Credits") })
        widest = std::max(widest, ImGui::CalcTextSize(l).x);
    const float spacing = ImGui::GetStyle().ItemSpacing.x, avail = ImGui::GetContentRegionAvail().x;
    const bool twoRows = (avail - spacing * 3.0f) / 4.0f < widest + ImGui::GetStyle().FramePadding.x * 2.0f + 8.0f * s;
    const float bw = twoRows ? (avail - spacing) / 2.0f : (avail - spacing * 3.0f) / 4.0f;
    if (UiTheme::Button(backLabel, bw, 40.0f * s))
        Close();
    ImGui::SameLine();
    ImGui::BeginDisabled(prompts == nullptr);       // only during a run
    // in the tutorial the same button skips it: a fresh town, as if Skip was picked at the start
    if (UiTheme::Button(runLabel, bw, 40.0f * s))
    {
        Close();
        Prompts::RequestRestart();                  // opens the existing restart prompt
    }
    ImGui::EndDisabled();
    if (!twoRows)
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
    UiTheme::Hint("[Esc]", "pB", Tr("Back"));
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
