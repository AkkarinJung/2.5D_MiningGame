#pragma once
// Screen: resolution and window mode.
//
// The game draws at the window's client size, so the back buffer, the viewport, the camera's
// aspect ratio, ImGui's mouse and every SCREEN_WIDTH / SCREEN_HEIGHT use always agree.
// Windowed: a fixed-size window of the chosen resolution, centred on its monitor.
// Borderless: a window covering the whole monitor at the monitor's own resolution.
// Settings are saved in settings.json (SaveData); F1 -> Render now, the Options menu (C9) later.
// No other header is included here: main.h includes it for SCREEN_WIDTH / SCREEN_HEIGHT.

namespace Screen
{
    enum class Mode : int { Windowed = 0, Borderless = 1 };

    struct Settings
    {
        int  width = 1280;          // windowed resolution
        int  height = 720;
        Mode mode = Mode::Windowed;
    };
    Settings& GetSettings();

    int Width();                    // the size being drawn right now (the back buffer)
    int Height();

    // Move / resize the window to match the settings. The size change reaches the renderer
    // through WM_SIZE (OnResize), so the back buffer always follows the window.
    void Apply();
    // From UI code (F1, Options): apply at the next safe moment, between update and drawing
    void RequestApply();
    void ApplyIfRequested();        // main loop, once per frame before Manager::Draw
    void OnResize(int width, int height);   // main.cpp WndProc, WM_SIZE (not when minimised)

    // Resolutions offered for windowed mode: common 16:9 sizes that fit the monitor's work
    // area, plus the monitor's own size. Index 0 is the smallest.
    int  ResolutionCount();
    void GetResolution(int index, int& width, int& height);
    void GetMonitorSize(int& width, int& height);
}
