// Loading.cpp (see Loading.h)

#include "main.h"
#include "manager.h"
#include "renderer.h"
#include "Loading.h"
#include "Spinner.h"
#include "Fade.h"
#include "Lighting.h"
#include "Text.h"
#include "OptionsMenu.h"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "imgui/imgui.h"

namespace
{
    const float kMinTime = 0.8f;        // seconds the screen stays up at least
    const float kFadeTime = 0.5f;       // Fade's length (Fade.cpp)
    const float kIconSize = 96.0f;      // spinner size in pixels
    const float kMargin = 48.0f;        // from the bottom-right corner
    // The screen behind the spinner is the renderer's clear colour. In the town look (the town,
    // the class select) Lighting::Upload sets it to the light-blue sky every frame, so the
    // loading screen switches to the cave look (dark) and puts the old look back after.
    bool g_WasTown = false;             // one loading screen at a time
    bool g_WasForest = false;

    // ---- the cute corner: "Loading" in bobbing letters with three hopping slimes for its dots
    // (the Lantern Depths slime, from the pixel-art sheet the game's monsters use), and a tip on a
    // paper note in the other corner

    struct Tip { const char* text; const char* keyboard; const char* pad; };   // keys: may be null
    const Tip kTips[] =
    {
        { "Drink a potion when your HP runs low.", "[Q]", "pUp" },
        { "Place a crafted torch to light up the floor.", "[F]", "pDown" },
        { "Mined ore crafts better gear.", "[C]", "pView" },
        { "A bomb blasts monsters and blocks alike.", "[E]", "pLB" },
        { "Level up on a tough monster for rarer cards.", nullptr, nullptr },
        { "The Miner gets +1 ore from every block.", nullptr, nullptr },
        { "Craft the Cave Map to see the floor in the corner.", nullptr, nullptr },
    };
    const int kTipCount = (int)(sizeof(kTips) / sizeof(kTips[0]));
    int g_Tip = -1;                     // the tip on this loading screen

    // The monster sheet (asset\Monster\Lantern Depths\dungeon-atlas.png): 32 x 32 cells, one
    // monster a row (10), idle in columns 0-3 and attack in 4-7; each cell's feet at (16, 28).
    // Kept in memory as pixels and drawn as small squares, so the pixel art stays sharp at any
    // size (ImGui's sampler would blur it). Loaded once, on the main thread, and kept.
    const int kCell = 32, kSheetCols = 8, kSheetRows = 10;
    std::vector<uint32_t> g_Sheet;      // RGBA8, kCell * kSheetCols wide (ImU32 order: R in the low byte)
    bool g_SheetTried = false;

    bool LoadSheet()
    {
        if (!g_SheetTried)
        {
            g_SheetTried = true;
            TexMetadata meta;
            ScratchImage loaded, converted;
            if (SUCCEEDED(LoadFromWICFile(L"asset\\Monster\\Lantern Depths\\dungeon-atlas.png", WIC_FLAGS_IGNORE_SRGB, &meta, loaded)))
            {
                const Image* img = loaded.GetImage(0, 0, 0);
                if (img && img->format != DXGI_FORMAT_R8G8B8A8_UNORM)
                    img = SUCCEEDED(Convert(*img, DXGI_FORMAT_R8G8B8A8_UNORM, TEX_FILTER_DEFAULT, TEX_THRESHOLD_DEFAULT,
                        converted)) ? converted.GetImage(0, 0, 0) : nullptr;
                if (img && img->width >= (size_t)(kCell * kSheetCols) && img->height >= (size_t)(kCell * kSheetRows))
                {
                    const int w = kCell * kSheetCols, h = kCell * kSheetRows;
                    g_Sheet.resize((size_t)w * h);
                    for (int y = 0; y < h; y++)
                        memcpy(&g_Sheet[(size_t)y * w], img->pixels + (size_t)y * img->rowPitch, (size_t)w * 4);
                }
            }
        }
        return !g_Sheet.empty();
    }

    // a new tip for each loading screen (never the same one twice in a row)
    void PickScreen()
    {
        g_Tip = g_Tip < 0 ? rand() % kTipCount : (g_Tip + 1 + rand() % (kTipCount - 1)) % kTipCount;
        LoadSheet();
    }

    ImU32 Rgba(unsigned int rgb, float a)
    {
        return IM_COL32((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF, (int)(std::max(0.0f, std::min(1.0f, a)) * 255.0f));
    }

    // one cell of the sheet, its feet at (x, y), each sprite pixel px screen pixels; runs of the
    // same colour on a row are one rectangle
    void DrawSprite(ImDrawList* draw, int row, int frame, float x, float y, float px, float alpha)
    {
        const int w = kCell * kSheetCols;
        const float x0 = x - 16.0f * px, y0 = y - 28.0f * px;
        const int a = (int)(std::max(0.0f, std::min(1.0f, alpha)) * 255.0f);
        for (int cy = 0; cy < kCell; cy++)
        {
            const uint32_t* line = &g_Sheet[(size_t)(row * kCell + cy) * w + frame * kCell];
            for (int cx = 0; cx < kCell;)
            {
                const uint32_t c = line[cx];
                int end = cx + 1;
                while (end < kCell && line[end] == c)
                    end++;
                const int ca = (int)(c >> 24) * a / 255;
                if (ca > 0)
                    draw->AddRectFilled(ImVec2(floorf(x0 + cx * px), floorf(y0 + cy * px)),
                                        ImVec2(floorf(x0 + end * px), floorf(y0 + (cy + 1) * px)), (c & 0x00FFFFFF) | ((ImU32)ca << 24));
                cx = end;
            }
        }
    }

    // "Loading" with each letter bobbing in a wave (cream on a brown outline), then three slimes
    // hopping in turn as its dots; its right end at x, centred on y
    void DrawWord(ImDrawList* draw, float x, float y, float u, float alpha, float time)
    {
        const char* text = Tr("Loading");
        ImFont* font = ImGui::GetFont();
        const float size = 32.0f * u, px = 1.25f * u, slime = 32.0f * u;
        const float textW = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text).x;
        float cx = x - (textW + 8.0f * u + 3.0f * slime);
        const float top = y - size * 0.5f;
        const float o = std::max(1.5f, size * 0.07f);
        int i = 0;
        for (const char* c = text; *c; i++)
        {
            const unsigned char b = (unsigned char)*c;
            const int len = b < 0x80 ? 1 : b < 0xE0 ? 2 : b < 0xF0 ? 3 : 4;
            const char* end = c + len;
            const float w = font->CalcTextSizeA(size, FLT_MAX, 0.0f, c, end).x;
            const float gy = top - std::max(0.0f, sinf(time * 5.0f - i * 0.55f)) * 5.0f * u;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++)
                    if (dx || dy)
                        draw->AddText(font, size, ImVec2(cx + dx * o, gy + dy * o), Rgba(0x5a3010, alpha), c, end);
            draw->AddText(font, size, ImVec2(cx, gy), Rgba(0xfff0d0, alpha), c, end);
            cx += w;
            c = end;
        }
        cx += 8.0f * u;
        for (int k = 0; k < 3; k++)
        {
            const float ph = fmodf(time * 1.4f - k * 0.16f, 1.0f);
            const float hop = ph < 0.3f ? sinf(3.14159f * ph / 0.3f) * 10.0f * u : 0.0f;
            const float feet = y + size * 0.35f;
            draw->AddEllipseFilled(ImVec2(cx + slime * 0.5f, feet), ImVec2(10.0f * u - hop * 0.4f, 3.0f * u), Rgba(0x000000, 0.35f * alpha));
            DrawSprite(draw, 0, (int)(time / 0.18f + k) % 4, cx + slime * 0.5f, feet - hop, px, alpha);
            cx += slime;
        }
    }

    // the tip on a paper note, bottom left: a small red "Tip", the text, then its keys
    void DrawTip(ImDrawList* draw, float u, float alpha)
    {
        if (g_Tip < 0)
            return;
        const Tip& tip = kTips[g_Tip];
        ImFont* font = ImGui::GetFont();
        const float margin = 28.0f * u, pad = 14.0f * u, iconSize = 30.0f * u, keyH = 26.0f * u;
        const char* label = Tr("Tip");
        const char* text = Tr(tip.text);
        const char* keys = tip.keyboard ? UiTheme::PickIcons(tip.keyboard, tip.pad) : nullptr;
        float size = 19.0f * u;
        const float labelW = font->CalcTextSizeA(16.0f * u, FLT_MAX, 0.0f, label).x;
        const float keysW = keys ? UiTheme::IconsWidth(keys, keyH) + 10.0f * u : 0.0f;
        // a long tip (or a narrow window) draws the text smaller rather than past the screen's middle
        const float room = SCREEN_WIDTH * 0.55f - margin - pad * 2.0f - iconSize - 10.0f * u - keysW;
        float textW = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text).x;
        if (textW > room && room > 0.0f)
        {
            size *= room / textW;
            textW = room;
        }
        const float w = pad * 2.0f + iconSize + 10.0f * u + std::max(textW, labelW) + keysW;
        const float h = pad * 2.0f + std::max(iconSize, 16.0f * u + size + 4.0f * u);
        const ImVec2 a(margin, SCREEN_HEIGHT - margin - h), b(margin + w, SCREEN_HEIGHT - margin);
        UiTheme::Parchment(draw, a, b, alpha);
        const float cy = (a.y + b.y) * 0.5f;
        UiTheme::GameIcon(draw, "tutorial", a.x + pad, cy - iconSize * 0.5f, a.x + pad + iconSize, cy + iconSize * 0.5f, alpha);
        const float tx = a.x + pad + iconSize + 10.0f * u, ty = a.y + pad;
        draw->AddText(font, 16.0f * u, ImVec2(tx, ty), Rgba(UiTheme::kDeepRed, alpha), label);
        draw->AddText(font, size, ImVec2(tx, ty + 16.0f * u + 4.0f * u), Rgba(UiTheme::kInk, alpha), text);
        if (keys)
            UiTheme::DrawIcons(draw, tx + textW + 10.0f * u, ty + 16.0f * u + 4.0f * u + size * 0.5f - keyH * 0.5f,
                               keys, keyH, UiTheme::kInk, alpha);
    }
}

void Loading::Init()
{
    g_WasTown = Lighting::IsTown();
    g_WasForest = Lighting::IsForest();
    Lighting::ApplyFloorPreset(1);      // the cave look: the dark clear colour
    PickScreen();

    m_Spinner = Manager::AddGameObj<Spinner>();
    m_Spinner->Init(-kIconSize * 0.5f, -kIconSize * 0.5f, kIconSize, kIconSize, L"asset\\texture\\load.png");
    m_Spinner->SetPosition({ SCREEN_WIDTH - kMargin - kIconSize * 0.5f, SCREEN_HEIGHT - kMargin - kIconSize * 0.5f, 0.0f });
    Manager::AddGameObj<Fade>()->Init(false, nullptr);     // fade in from black

    m_Finish = false;
    m_OldFinish = false;
    m_Time = 0.0f;
    // The work runs here while the main thread keeps updating and drawing (the spinner turns).
    // Joined in Uninit rather than detached, so closing the game mid-load cannot leave the
    // thread writing into a deleted scene.
    m_Thread = std::thread([this]
        {
            if (m_Work)
                m_Work();
            m_Finish = true;
        });
}

void Loading::Uninit()
{
    if (m_Thread.joinable())
        m_Thread.join();
    // the next scene starts as it did before
    if (g_WasTown)
        Lighting::ApplyFloorPreset(0);
    else if (g_WasForest)
        Lighting::ApplyFloorPreset(1, true);
    if (!m_OldFinish)
    {
        delete m_Next;                  // closed before loading ended: the next scene never ran
        m_Next = nullptr;
    }
}

void Loading::Update()
{
    const float dt = 1.0f / 60.0f;
    m_Time += dt;

    // Keep the spinner in the corner if the window size changes
    m_Spinner->SetPosition({ SCREEN_WIDTH - kMargin - kIconSize * 0.5f, SCREEN_HEIGHT - kMargin - kIconSize * 0.5f, 0.0f });

    if (m_Finish && !m_OldFinish && m_Time >= kMinTime)
    {
        m_OldFinish = true;
        m_DoneTime = m_Time;
        Manager::AddGameObj<Fade>()->Init(true, m_Next);   // the fade changes the scene when it ends
    }

    // "Loading..." beside the spinner, dots counting up. ImGui draws over the fade, so the
    // text fades in and out by itself to match it.
    float alpha = std::min(1.0f, m_Time / kFadeTime);
    if (m_OldFinish)
        alpha = std::max(0.0f, 1.0f - (m_Time - m_DoneTime) / kFadeTime);
    m_Spinner->SetAlpha(LoadSheet() ? 0.0f : alpha);   // the slime dots replace it
    DrawCorner(ImGui::GetBackgroundDrawList(), alpha, m_Time, nullptr);    // the spinner object draws the icon
}

void Loading::Go(Scene* next, Work work)
{
    Manager::AddGameObj<Fade>()->Init(true, new Loading(next, work));
}

void Loading::DrawCorner(ImDrawList* draw, float alpha, float time, ID3D11ShaderResourceView* icon)
{
    const float u = UiScale();
    DrawTip(draw, u, alpha);            // the tip note, bottom left
    if (LoadSheet())
    {
        // "Loading" and its slimes in the bottom-right corner
        DrawWord(draw, SCREEN_WIDTH - 36.0f * u, SCREEN_HEIGHT - 58.0f * u, u, alpha, time);
        return;
    }

    // without the monster sheet: the turning icon and "Loading..." with counting dots
    if (icon)
    {
        // the icon, turning like the Spinner object (1.2 turns a second)
        const float cx = SCREEN_WIDTH - kMargin - kIconSize * 0.5f, cy = SCREEN_HEIGHT - kMargin - kIconSize * 0.5f;
        const float a = time * 1.2f * XM_2PI, h = kIconSize * 0.5f;
        const float c = cosf(a), s = sinf(a);
        auto corner = [&](float x, float y) { return ImVec2(cx + x * c - y * s, cy + x * s + y * c); };
        draw->AddImageQuad((ImTextureID)(intptr_t)icon, corner(-h, -h), corner(h, -h), corner(h, h), corner(-h, h),
            ImVec2(0, 0), ImVec2(1, 0), ImVec2(1, 1), ImVec2(0, 1), IM_COL32(255, 255, 255, (int)(alpha * 255)));
    }

    static const char* const kDots[4] = { "", ".", "..", "..." };
    char text[64];
    snprintf(text, sizeof(text), "%s%s", Tr("Loading"), kDots[(int)(time * 3.0f) % 4]);
    char widest[64];
    snprintf(widest, sizeof(widest), "%s...", Tr("Loading"));   // measure with all dots: the text must not jump

    const float size = 28.0f;
    const ImVec2 textSize = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.0f, widest);
    const ImVec2 pos(SCREEN_WIDTH - kMargin - kIconSize - 16.0f - textSize.x,
                     SCREEN_HEIGHT - kMargin - kIconSize * 0.5f - textSize.y * 0.5f);
    draw->AddText(ImGui::GetFont(), size, ImVec2(pos.x + 2.0f, pos.y + 2.0f), IM_COL32(0, 0, 0, (int)(alpha * 180)), text);
    draw->AddText(ImGui::GetFont(), size, pos, IM_COL32(255, 210, 150, (int)(alpha * 255)), text);
}

// ------------------------------------------------------------------------------- overlay

void LoadingOverlay::Start()
{
    if (m_Active)
        return;
    m_Active = true;
    PickScreen();
    m_Done = false;
    m_Time = 0.0f;
    if (!m_Icon)
    {
        TexMetadata metadata;
        ScratchImage image;
        if (SUCCEEDED(LoadFromWICFile(L"asset\\texture\\load.png", WIC_FLAGS_NONE, &metadata, image)))
            CreateShaderResourceView(Renderer::GetDevice(), image.GetImages(), image.GetImageCount(), metadata, &m_Icon);
    }
}

bool LoadingOverlay::Update()
{
    if (!m_Active)
        return false;
    const float dt = 1.0f / 60.0f;
    m_Time += dt;

    // black: fades in over kFadeTime, holds while loading (at least kMinTime), fades out
    bool doWork = false;
    if (!m_Done && m_Time >= kFadeTime)
    {
        m_Done = true;
        m_DoneTime = m_Time;
        doWork = true;              // the screen is fully black now
    }
    const float fadeBack = m_Done ? m_DoneTime + kMinTime : FLT_MAX;
    float black = std::min(1.0f, m_Time / kFadeTime);
    if (m_Time > fadeBack)
        black = std::max(0.0f, 1.0f - (m_Time - fadeBack) / kFadeTime);
    // the corner shows once the screen is black, and goes with the black
    float corner = m_Done ? std::min(1.0f, (m_Time - m_DoneTime) / 0.2f) : 0.0f;
    if (m_Time > fadeBack)
        corner = black;

    ImDrawList* draw = ImGui::GetForegroundDrawList();
    draw->AddRectFilled(ImVec2(0, 0), ImVec2((float)SCREEN_WIDTH, (float)SCREEN_HEIGHT), IM_COL32(0, 0, 0, (int)(black * 255)));
    if (corner > 0.0f)
        Loading::DrawCorner(draw, corner, m_Time, m_Icon);

    if (m_Done && m_Time >= fadeBack + kFadeTime)
        m_Active = false;           // faded back into the game
    return doWork;
}

void LoadingOverlay::Release()
{
    if (m_Icon)
    {
        m_Icon->Release();
        m_Icon = nullptr;
    }
    m_Active = false;
}
