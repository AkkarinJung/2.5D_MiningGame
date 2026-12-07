#pragma once
// Prompts: the stairs prompt (stay or descend), the restart prompt (R) and the death
// screen. Only one is open at a time and the game is paused while it is. Queued card
// picks always open first. Drawn with Dear ImGui until the pixel-font UI.

#include "GameObject.h"
#include "Loading.h"

class Prompts : public GameObject
{
private:
    enum class State { None, Stairs, Restart, Death, Descending };

    State m_State = State::None;
    bool  m_StairLock = false;      // chose "Stay": no prompt until the player steps off the stairs
    float m_DeathTimer = 0.0f;      // the death screen opens 0.9 s after HP hits 0
    bool  m_Leaving = false;        // a restart was chosen: stay paused while the screen fades out
    LoadingOverlay m_Loading;       // the stairs: the loading screen while the next floor is built

    void Descend();                 // starts the loading screen; the floor is built once it is black
    void BuildNextFloor();
    void RestartRun(bool sameClass);
    void DrawStairs();
    void DrawRestart();
    void DrawDeath();

public:
    void Init() override;
    void Uninit() override;
    void Update() override;

    // C9: the options menu's "Restart run" button opens the restart prompt (next update)
    static void RequestRestart();
};