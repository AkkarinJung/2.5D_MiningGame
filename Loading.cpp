// Loading.cpp (see Loading.h)

#include "main.h"
#include "manager.h"
#include "renderer.h"
#include "Loading.h"
#include "Spinner.h"
#include "Fade.h"
#include "Lighting.h"
#include "Text.h"
#include <algorithm>
#include <cfloat>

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
}

void Loading::Init()
{
    g_WasTown = Lighting::IsTown();
    g_WasForest = Lighting::IsForest();
    Lighting::ApplyFloorPreset(1);      // the cave look: the dark clear colour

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
    m_Spinner->SetAlpha(alpha);
    DrawCorner(ImGui::GetBackgroundDrawList(), alpha, m_Time, nullptr);    // the spinner object draws the icon
}

void Loading::Go(Scene* next, Work work)
{
    Manager::AddGameObj<Fade>()->Init(true, new Loading(next, work));
}

void Loading::DrawCorner(ImDrawList* draw, float alpha, float time, ID3D11ShaderResourceView* icon)
{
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
