#pragma once
// Prompts: the stairs prompt (stay or descend), the restart prompt (R) and the death
// screen. Only one is open at a time and the game is paused while it is. Queued card
// picks always open first. Drawn with Dear ImGui until the pixel-font UI.

#include "GameObject.h"
#include "Loading.h"

class Prompts : public GameObject
{
private:
    enum class State { None, Stairs, Restart, Death, Descending, TutorialAsk, TutorialControls, TutorialDone };

    // The tutorial (every run starts with "Play / Skip" in the town). Its steps, in order; a
    // step already done when reached is skipped at once.
    enum TutorialStep { TutControls, TutMove, TutFight, TutMine, TutCraft, TutGate, TutStepCount };
    bool  m_TutAsked = false;       // Play / Skip was shown this run
    int   m_TutStep = TutControls;
    float m_TutNotYet = 0.0f;       // "the gate opens once..." shows this long after touching the gate early
    void  StartTutorial();          // Play: ore and slimes in the town, then the controls card
    void  EndTutorial(bool finished);   // finished (the gate) or skipped (Options): a normal run from here
    void  UpdateTutorial();         // advance the steps, refill the ore if it ran out
    void  DrawTutorialAsk();        // "Tutorial: Play / Skip"
    void  DrawTutorialControls();   // step 1: every control for the device in use
    void  DrawTutorialPanel();      // the goal panel at the top and the marker over the target
    void  DrawTutorialDone();       // "Tutorial complete!" -> into the dungeon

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