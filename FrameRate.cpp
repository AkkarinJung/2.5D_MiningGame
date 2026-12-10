#include "FrameRate.h"
#include <atomic>

namespace FrameRate
{
    namespace
    {
        Settings g_Settings;
        double   g_WindowStart = 0.0;   // measuring window
        int      g_Frames = 0;
        float    g_Fps = 0.0f;
        std::atomic<int> g_SceneCap{ 0 };
    }

    void SetSceneCap(int fps) { g_SceneCap = fps; }
    int  SceneCap() { return g_SceneCap; }

    Settings& GetSettings()
    {
        return g_Settings;
    }

    void FrameDrawn(double seconds)
    {
        if (g_Frames == 0 && g_WindowStart == 0.0)
            g_WindowStart = seconds;
        g_Frames++;

        const double elapsed = seconds - g_WindowStart;
        if (elapsed >= 0.5)             // update the reading twice a second
        {
            g_Fps = (float)(g_Frames / elapsed);
            g_Frames = 0;
            g_WindowStart = seconds;
        }
    }

    float Fps()
    {
        return g_Fps;
    }
}
