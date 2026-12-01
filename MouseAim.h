#pragma once
// MouseAim: aiming with the mouse. The cursor is projected onto the floor (y = 0); attacks,
// skills, bombs and dashes go toward that point. The player faces the move direction, and
// turns to the cursor only while an attack is playing (Player::UpdateGround).
// Keyboard players keep the old auto-aim: once the mouse has not moved or clicked for
// idleSeconds, aiming falls back to the nearest visible monster (or the last move direction).
// A small ring on the floor shows the aim point while mouse aim is active.

namespace MouseAim
{
    struct Settings
    {
        bool  enabled = true;           // false = keyboard auto-aim only
        float idleSeconds = 3.0f;       // no mouse use for this long: back to auto-aim
        bool  showMarker = true;        // ring on the floor at the aim point
    };
    Settings& GetSettings();

    void Update();                      // once per game update (Player::Update), even while paused
    bool Active();                      // aim with the mouse right now
    bool GetPoint(float& x, float& z);  // the cursor on the floor; false if it misses the floor
    void DrawMarker();                  // ImGui background ring at the aim point (Player::Update)
}
