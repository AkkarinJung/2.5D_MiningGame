#pragma once
// DebugUI: the F1 Dear ImGui debug panel plus an on-screen message log.
// This is the only GUI code allowed to change game state; game code reports
// events through DebugUI::Log instead of OutputDebugString.

class DebugUI
{
public:
    static void Init();             // after Renderer::Init (needs the window and device)
    static void Uninit();           // before Renderer::Uninit
    static void BeginFrame();       // start of Manager::Update: game UI may use ImGui from here on
    static void EndFrame();         // end of Manager::Update: builds the debug window, finishes the UI
    static void Draw();             // every drawn frame, after the scene: draws the finished UI

    static void Log(const char* format, ...);   // printf-style, also goes to VS Output
    static bool WantsKeyboard();    // true while typing in / dragging a debug widget
    static bool WantsMouse();       // true while the cursor is over (or dragging) an ImGui window

    // The message log, newest first (index 0 = newest). Used by the HUD.
    static int LogCount();
    static const char* LogLine(int index);
};

