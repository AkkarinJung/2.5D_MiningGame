#pragma once
// Loading: a scene shown while slow work runs on a worker thread.
//
//   Loading::Go(new Game(), Game::LoadAssets);
//
// Init starts the work on a std::thread and shows a spinner and "Loading..." while it runs.
// When the work is done (and the screen has been up at least kMinTime, so it never just
// flickers) it fades out into the next scene.
//
// The work must not touch the Manager's object list or the device context (neither is
// thread-safe). File reading and Assimp imports are fine: see ModelCache.
//
// Every scene change goes through this screen: use Loading::Go(next, work) (work may be null).
// Changes inside a scene that rebuild the world (the stairs: Prompts::Descend) use
// LoadingOverlay, the same screen drawn over the game.
#include "Scene.h"
#include <atomic>
#include <thread>

struct ImDrawList;
struct ID3D11ShaderResourceView;

class Loading : public Scene
{
public:
    typedef void (*Work)();

    Loading(Scene* next, Work work) : m_Next(next), m_Work(work) {}

    // Fade out of this scene into the loading screen, then into next (work runs on the thread)
    static void Go(Scene* next, Work work = nullptr);
    // The loading corner (both screens use it): a tip on a paper note in the bottom left (a new
    // one each screen), and in the bottom right "Loading" in bobbing letters with three hopping
    // slimes (from the Lantern Depths monster sheet) for its dots; without the sheet,
    // "Loading..." and the turning icon
    static void DrawCorner(ImDrawList* draw, float alpha, float time, ID3D11ShaderResourceView* icon);

    void Init() override;
    void Uninit() override;
    void Update() override;
    void Draw() override {}

private:
    Scene* m_Next;                  // handed to the fade-out when loading ends
    Work m_Work;
    std::thread m_Thread;
    std::atomic<bool> m_Finish{ false };
    bool m_OldFinish = false;       // the fade-out has started
    float m_Time = 0.0f;            // seconds on this screen
    float m_DoneTime = 0.0f;        // m_Time when the fade-out started
    class Spinner* m_Spinner = nullptr;
};

// The loading screen over a running scene (no scene change): fades to black, shows "Loading..."
// and the icon for at least kMinTime while the caller rebuilds the world, then fades back in.
// Drawn with ImGui's foreground list, so it covers the HUD too.
//
//   m_Overlay.Start();                          // fade to black begins
//   each update: if (m_Overlay.Update()) DoTheWork();   // true once, when the screen is black
//   m_Overlay.Busy()                             // still showing (keep the game paused)
class LoadingOverlay
{
public:
    void Start();
    bool Update();                  // true on the one update to do the work in
    bool Busy() const { return m_Active; }
    void Release();                 // the icon texture (call from the owner's Uninit)

private:
    bool m_Active = false;
    bool m_Done = false;            // the work has run
    float m_Time = 0.0f;
    float m_DoneTime = 0.0f;
    ID3D11ShaderResourceView* m_Icon = nullptr;
};
