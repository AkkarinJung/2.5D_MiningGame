#pragma once
// Loading: a scene shown while slow work runs on a worker thread.
//
//   Manager::AddGameObj<Fade>()->Init(true, new Loading(new Game(), Game::LoadAssets));
//
// Init starts the work on a std::thread and shows a spinner and "Loading..." while it runs.
// When the work is done (and the screen has been up at least kMinTime, so it never just
// flickers) it fades out into the next scene.
//
// The work must not touch the Manager's object list or the device context (neither is
// thread-safe). File reading and Assimp imports are fine: see ModelCache.
#include "Scene.h"
#include <atomic>
#include <thread>

class Loading : public Scene
{
public:
    typedef void (*Work)();

    Loading(Scene* next, Work work) : m_Next(next), m_Work(work) {}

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
