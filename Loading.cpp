// Loading.cpp (see Loading.h)

#include "main.h"
#include "manager.h"
#include "renderer.h"
#include "Loading.h"
#include "Spinner.h"
#include "Fade.h"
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
}

void Loading::Init()
{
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

    static const char* const kDots[4] = { "", ".", "..", "..." };
    char text[64];
    snprintf(text, sizeof(text), "%s%s", Tr("Loading"), kDots[(int)(m_Time * 3.0f) % 4]);
    char widest[64];
    snprintf(widest, sizeof(widest), "%s...", Tr("Loading"));   // measure with all dots: the text must not jump

    const float size = 28.0f;
    const ImVec2 textSize = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.0f, widest);
    const ImVec2 pos(SCREEN_WIDTH - kMargin - kIconSize - 16.0f - textSize.x,
                     SCREEN_HEIGHT - kMargin - kIconSize * 0.5f - textSize.y * 0.5f);
    ImDrawList* draw = ImGui::GetBackgroundDrawList();
    draw->AddText(ImGui::GetFont(), size, ImVec2(pos.x + 2.0f, pos.y + 2.0f), IM_COL32(0, 0, 0, (int)(alpha * 180)), text);
    draw->AddText(ImGui::GetFont(), size, pos, IM_COL32(255, 210, 150, (int)(alpha * 255)), text);
}
