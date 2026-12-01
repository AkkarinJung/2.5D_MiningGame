// Screen.cpp
// Window style and placement for each mode, the resolution list, and the WM_SIZE hand-off to
// Renderer::Resize.

#include "main.h"
#include "renderer.h"
#include "Screen.h"
#include <algorithm>

namespace
{
    Screen::Settings g_Settings;
    int g_Width = 1280;             // current back buffer size
    int g_Height = 720;

    const int kPresets[][2] =
    {
        { 1280, 720 }, { 1366, 768 }, { 1600, 900 }, { 1920, 1080 }, { 2560, 1440 }, { 3840, 2160 },
    };
    const int kPresetCount = (int)(sizeof(kPresets) / sizeof(kPresets[0]));

    // The monitor the window is on: its full rectangle and its work area (without the taskbar)
    void MonitorRects(RECT& full, RECT& work)
    {
        MONITORINFO info{};
        info.cbSize = sizeof(info);
        GetMonitorInfo(MonitorFromWindow(GetWindow(), MONITOR_DEFAULTTOPRIMARY), &info);
        full = info.rcMonitor;
        work = info.rcWork;
    }

    const DWORD kWindowedStyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;   // fixed size
}

Screen::Settings& Screen::GetSettings() { return g_Settings; }
int Screen::Width() { return g_Width; }
int Screen::Height() { return g_Height; }

void Screen::GetMonitorSize(int& width, int& height)
{
    RECT full, work;
    MonitorRects(full, work);
    width = full.right - full.left;
    height = full.bottom - full.top;
}

int Screen::ResolutionCount()
{
    int count = 0;
    RECT full, work;
    MonitorRects(full, work);
    const int maxW = work.right - work.left, maxH = work.bottom - work.top;
    int monW, monH;
    GetMonitorSize(monW, monH);
    for (int i = 0; i < kPresetCount; i++)
        if (kPresets[i][0] <= maxW && kPresets[i][1] <= maxH && !(kPresets[i][0] == monW && kPresets[i][1] == monH))
            count++;
    return count + 1;                   // + the monitor's own size
}

void Screen::GetResolution(int index, int& width, int& height)
{
    RECT full, work;
    MonitorRects(full, work);
    const int maxW = work.right - work.left, maxH = work.bottom - work.top;
    int monW, monH;
    GetMonitorSize(monW, monH);
    int n = 0;
    for (int i = 0; i < kPresetCount; i++)
    {
        if (kPresets[i][0] > maxW || kPresets[i][1] > maxH || (kPresets[i][0] == monW && kPresets[i][1] == monH))
            continue;
        if (n == index)
        {
            width = kPresets[i][0];
            height = kPresets[i][1];
            return;
        }
        n++;
    }
    width = monW;                       // last entry (or anything past the end): the monitor
    height = monH;
}

void Screen::Apply()
{
    HWND window = GetWindow();
    if (!window)
        return;
    RECT full, work;
    MonitorRects(full, work);

    if (g_Settings.mode == Mode::Borderless)
    {
        SetWindowLongPtr(window, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowPos(window, HWND_TOP, full.left, full.top, full.right - full.left, full.bottom - full.top,
            SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        return;
    }

    // Windowed: the client area is the chosen resolution, shrunk to fit the work area if needed
    RECT rc = { 0, 0, std::max(320, g_Settings.width), std::max(240, g_Settings.height) };
    AdjustWindowRect(&rc, kWindowedStyle, FALSE);
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    const int workW = work.right - work.left, workH = work.bottom - work.top;
    if (w > workW || h > workH)
    {
        const float s = std::min((float)workW / w, (float)workH / h);
        w = (int)(w * s);
        h = (int)(h * s);
    }
    const int x = work.left + (workW - w) / 2, y = work.top + (workH - h) / 2;
    SetWindowLongPtr(window, GWL_STYLE, kWindowedStyle | WS_VISIBLE);
    SetWindowPos(window, HWND_NOTOPMOST, x, y, w, h, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
}

namespace { bool g_ApplyRequested = false; }

void Screen::RequestApply() { g_ApplyRequested = true; }

void Screen::ApplyIfRequested()
{
    if (!g_ApplyRequested)
        return;
    g_ApplyRequested = false;
    Apply();
}

void Screen::OnResize(int width, int height)
{
    if (width <= 0 || height <= 0 || (width == g_Width && height == g_Height))
        return;
    if (Renderer::GetDevice() == nullptr)
    {
        g_Width = width;                // before the renderer exists: Init uses this size
        g_Height = height;
        return;
    }
    g_Width = width;
    g_Height = height;
    Renderer::Resize(width, height);
}
