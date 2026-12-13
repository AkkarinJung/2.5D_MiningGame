#pragma once
// OptionsMenu (C9): the player-facing options menu. Esc (when nothing else is open) or the
// "Options (Esc)" button opens it and pauses the game; Esc or "Back to game" closes it.
// Language, brightness, render quality, shadows, camera distance, screen shake, damage
// numbers, weakness markers, UI scale, plus the window mode, resolution, frame-rate and mouse
// settings that already existed (their F1 copies stay for testing).
// Values are saved in settings.json under "options" (SaveData), so they never overwrite the
// F1 tuning values; language, frame rate and screen keep their existing top-level keys.
// Drawn with Dear ImGui until the pixel-art UI.

#include "GameObject.h"

// The options this menu owns (the others live in their own modules: Screen, FrameRate,
// MouseAim, Text). Defaults here are the "Reset settings" values.
struct PlayerOptions
{
    int  brightness = 100;          // 60..160 %, step 5: final colour multiplier in pointLitPS
    int  quality = 2;               // 0 Low, 1 Medium, 2 High: shadow-map sizes
    bool shadows = true;            // off: both shadow passes skipped
    int  cameraDistance = 100;      // 75..135 %, step 5: camera height and back offset
    int  shake = 100;               // 0..100 %, step 10: multiplies Juice shake
    bool damageNumbers = true;      // monster damage numbers only
    bool weaknessMarkers = true;    // the element diamonds
    int  uiScale = 100;             // 75..200 %, step 25: ImGui fonts and the main windows
};

PlayerOptions& Options();
void ApplyOptions();                // push the values into Lighting, ShadowMap, Camera, Juice, Elements, ImGui
float UiScale();                    // uiScale / 100, for window sizes in the UI code

// The game's UI look, Comic Noir (chosen Dec 2026, "for now"): dark panels, thick white
// outlines, hard coloured offset shadows, yellow titles with a black outline, red buttons.
// Everything that sets the look lives here, so another style later means changing these.
struct ImDrawList;
namespace ComicNoir
{
    const unsigned int kBlue = 0x3ab0ff;    // panel shadows, highlights
    const unsigned int kRed = 0xff3b3b;     // HP, buttons
    const unsigned int kYellow = 0xffd400;  // titles, XP, checkmarks

    void Apply();                           // the ImGui colours and sizes (DebugUI::Init)
    // Right after ImGui::Begin: the window's hard shadow, offset down-right, under every window
    void WindowShadow(unsigned int rgb = kBlue, float alpha = 1.0f);
    // A hard shadow under an item about to be drawn at the cursor, w x h pixels (w <= 0: the rest of the line)
    void ItemShadow(float w, float h, unsigned int rgb, float alpha = 1.0f);
    // Text with a thick black outline at pos (screen pixels), size in pixels
    void OutlinedText(ImDrawList* draw, float x, float y, float size, unsigned int rgb, const char* text);
    // A title as an ImGui item at the cursor, in the current font size: yellow, outlined
    void Title(const char* text, unsigned int rgb = kYellow);
}
// OptionsOpen() (GameState.h) is true while the menu is open: the game is paused.

class OptionsMenu : public GameObject
{
private:
    bool m_BlockedLastFrame = true; // something else was open last frame: Esc belongs to it
    bool m_Dirty = false;           // a slider changed: save when the menu closes
    bool m_FromTitle = false;       // on the title screen: opened from its menu, no corner button,
                                    // Esc only closes it, "Back" instead of "Back to game"
    bool m_ShowCredits = false;     // the Credits page is showing in place of the options

    void Open();
    void Close();
    void DrawMenu();                // the window (named so it never overrides GameObject::Draw)
    void DrawButton();              // "Options (Esc)" in the top-right corner while it is closed
    void DrawCredits();             // the Credits page: asset\text\credits.txt, scrolling, and Back

public:
    void SetTitleMode(bool on) { m_FromTitle = on; }
    void Show() { Open(); }         // the title menu's "Options"

    void Init() override;
    void Uninit() override;
    void Update() override;
};
