#pragma once
#include <cstdint>
// MouseAim: aiming with the mouse. The cursor is projected onto the floor (y = 0); attacks,
// skills, bombs and dashes go toward that point. The player faces the move direction, and
// turns to the cursor only while an attack is playing (Player::UpdateGround).
// Keyboard players keep the old auto-aim: once the mouse has not moved or clicked for
// idleSeconds, aiming falls back to the nearest visible monster (or the last move direction).
// A small ring on the floor shows the aim point while mouse aim is active.
// Controller: the right stick aims the same way, from the player: the stick's direction, and
// how far it is pushed sets the distance (for throws). Let go and the aim stays there for
// idleSeconds, so a throw can still be released; then auto-aim again. The mouse takes over
// as soon as it moves or clicks, and the stick takes over again when pushed.

namespace MouseAim
{
    struct Settings
    {
        bool  enabled = true;           // false = keyboard auto-aim only
        float idleSeconds = 3.0f;       // no mouse use for this long: back to auto-aim
        bool  showMarker = true;        // ring on the floor at the aim point
        // Targeted throws (bombs, Dynamite, Meteor, Toxic Cloud, Blink): hold the key to aim
        // at the cursor, release to throw. Off: thrown at the cursor the moment you press.
        bool  holdToAim = true;
        bool  showRange = true;         // while aiming: the reach around you and the landing area
    };
    Settings& GetSettings();

    void Update(float playerX, float playerZ);  // once per game update (Player::Update), even while paused
    bool Active();                      // aim with the mouse (or the right stick) right now
    bool GetPoint(float& x, float& z);  // the cursor on the floor; false if it misses the floor
    void DrawMarker();                  // ImGui background ring at the aim point (Player::Update)
    // A ring on the floor at (x, z), drawn on ImGui's background list. fill > 0: also a
    // see-through disc of that alpha (0..1). False if it is behind the camera.
    bool DrawFloorCircle(float x, float z, float radius, uint32_t rgb, float alpha, float thickness, float fill = 0.0f);
    // While a throw is aimed: a faint ring of the reach around the player (px, pz) and the
    // landing area (radius) at (tx, tz), with a dotted line between them.
    void DrawThrowPreview(float px, float pz, float reach, float tx, float tz, float radius, uint32_t rgb);
}
