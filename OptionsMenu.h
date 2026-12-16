#pragma once
// OptionsMenu (C9): the player-facing options menu. Esc (when nothing else is open) or the
// "Options (Esc)" button opens it and pauses the game; Esc or "Back to game" closes it.
// Language, brightness, render quality, shadows, camera distance, screen shake, damage
// numbers, UI scale, plus the window mode, resolution, frame-rate and mouse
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
    int  uiScale = 100;             // 75..200 %, step 25: ImGui fonts and the main windows
};

PlayerOptions& Options();
void ApplyOptions();                // push the values into Lighting, ShadowMap, Camera, Juice, ImGui
float UiScale();                    // uiScale / 100, for window sizes in the UI code; limited to what
                                    // fits the window (150% at 1280 x 720, 200% from 1920 x 1080)
float UiScaleLimit();               // that limit (at least 1)

// The game's UI look, Treasure Map (chosen Dec 2026, replacing Comic Noir): old parchment
// sheets with torn edges fading to burnt brown, dark brown ink, deep red titles with a cream
// outline, paper tags over the scene for the HUD, red bars, a thin dashed red XP trail, round
// parchment slots and see-through buttons with a dashed red border. Everything that sets the
// look lives here, so another style later means changing these.
struct ImDrawList;
struct ImVec2;
struct ImVec4;
namespace UiTheme
{
    const unsigned int kParchment = 0xf4e4bc;   // panels
    const unsigned int kPaper = 0xe8d2a0;       // frames, labels, slots
    const unsigned int kTan = 0xd8be88;         // bar backgrounds, the XP strip
    const unsigned int kBurnt = 0x8a5a28;       // the burnt rim of each sheet
    const unsigned int kBrown = 0x6a3e18;       // borders
    const unsigned int kInk = 0x3a2010;         // text
    const unsigned int kRed = 0xb02a1a;         // HP, buttons, checkmarks, the XP trail
    const unsigned int kDeepRed = 0x8a1a0a;     // titles

    void Apply();                           // the ImGui colours and sizes (DebugUI::Init)
    // Right after ImGui::Begin: the window's background, a sheet of parchment with torn edges,
    // cream in the middle and burnt brown at the rim, reaching 6 px past the window (the theme's
    // WindowBg is clear, so a window without this has no background). alpha: how solid it is.
    void WindowFrame(float alpha = 1.0f);
    // The same torn parchment, a to b in screen pixels, on any draw list
    void Parchment(ImDrawList* draw, const ImVec2& a, const ImVec2& b, float alpha = 1.0f);
    // A paper tag as an ImGui item at the cursor: the text on a small paper label, so it reads
    // over the dark scene with no panel behind it
    void Tag(const char* text, const ImVec4& color);
    void Tag(const char* text, unsigned int rgb = kInk);
    // A tag with a Deepvein_UI icon (GameIcon) before the text; a plain Tag when the icon is missing
    void IconTag(const char* icon, const char* text, const ImVec4& color);
    void IconTag(const char* icon, const char* text, unsigned int rgb = kInk);
    float IconTagWidth(const char* icon, const char* text);
    // A paper note (the message log): a tag with a thin brown border; alpha fades the whole note
    void Note(const char* text, float alpha = 1.0f, float maxWidth = 0.0f);   // maxWidth > 0: wraps to fit
    // A round parchment slot of diameter d at the cursor, as an ImGui item: cream in the middle,
    // tan at the rim, brown border. Returns its top-left; draw the icon on top.
    ImVec2 Slot(float d);
    // A paper ring around an item about to be drawn at the cursor, w x h pixels (w <= 0: the rest of the line)
    void ItemFrame(float w, float h);
    // Text with an outline at pos (screen pixels), size in pixels: ink-coloured text on a
    // cream outline by default, so it reads on parchment and over the dark cave alike
    void OutlinedText(ImDrawList* draw, float x, float y, float size, unsigned int rgb, const char* text,
                      unsigned int outlineRgb = kParchment);
    // A title as an ImGui item at the cursor, in the current font size: deep red, cream outline
    void Title(const char* text, unsigned int rgb = kDeepRed);
    // A text colour made dark enough to read on the parchment, keeping its hue (rarity, element
    // and ore colours were picked for dark panels)
    ImVec4 Ink(const ImVec4& c);
    // A game button: see-through (a faint red tint while hovered), a dashed red border around
    // it (deeper red while hovered) and deep red text (redText false: the caller's text colour).
    // size as ImGui::Button: (0, 0) fits the label, -1 fills the width.
    bool Button(const char* label, float w = 0.0f, float h = 0.0f, bool redText = true);

    // Button icons from the Input_UI pack (asset\texture\Input_UI, its 32 and 64 px images): keys (A D E S W
    // Enter Esc Space as they are, any other key as a blank key with its name written on), the
    // mouse (the middle button: the plain mouse with its wheel lit), the generic face buttons with the one to press lit, the d-pad, the sticks and the plus.
    // The shoulders (LB RB LT RT / L1 R1 L2 R2) and View / Menu (Create / Options) have no image
    // and are drawn, in Xbox or PlayStation names (Input::PlayStationStyle); so is any icon whose
    // image failed to load. A spec lists them, split by spaces:
    //   [J] [Space] [Esc]  a key cap with that text      [arrows]  the arrow keys on one cap
    //   mL mR mM  a mouse with that button lit           mouse     the mouse itself (aim)
    //   pA pB pX pY  the face buttons (PlayStation: Cross, Circle, Square, Triangle)
    //   pLB pRB pLT pRT  the shoulders (L1 R1 L2 R2)     pLS pRS   the sticks
    //   pUp pDown pLeft pRight  the d-pad with that arm lit; pLR left and right; pDpad none
    //   pView pMenu  (Create, Options)                   / + -     separators
    //   {some text} or any other word: text, translated with Tr
    // e.g. "[J] / [Space] / mL" or "pRT / pX". Hints in the game show the keyboard spec or the
    // controller one by what the player last used (PickIcons, Hint).
    float IconHeight();                             // the default height: the font size + 11 px
    float IconsWidth(const char* spec, float h = 0.0f);
    void  Icons(const char* spec, float h = 0.0f);  // as an ImGui item at the cursor
    // On any draw list, top-left at (x, y), h high; text and separators in textRgb
    void  DrawIcons(ImDrawList* draw, float x, float y, const char* spec, float h, unsigned int textRgb,
                    float alpha = 1.0f);
    const char* PickIcons(const char* keyboard, const char* pad);   // by Input::UsingPad
    // A hint as one ImGui item: the icons for the device in use, then the text (dim)
    void  Hint(const char* keyboard, const char* pad, const char* text);
    // Button with the icons drawn after its label, inside it
    bool  IconButton(const char* label, const char* spec, float w = 0.0f, float h = 0.0f);
    // Screen rectangles other windows keep clear of: the HUD's status panel (top left), as last
    // drawn. GetRect is false when it was not drawn last frame.
    enum ScreenRect { RectHudStatus, RectCount };
    void  SetRect(ScreenRect which, float x0, float y0, float x1, float y1);
    bool  GetRect(ScreenRect which, float& x0, float& y0, float& x1, float& y1);
    void  ReleaseIcons();                           // the packs' textures (DebugUI::Uninit; loaded again on use)

    // Deepvein_UI icons (asset\texture\Deepvein_UI): id is one from its icons.csv, e.g. "copper",
    // "attack_power", "settings". Drawn square and centred in the box. False (nothing drawn) when
    // the id is unknown or the atlas failed to load, so callers can draw their old picture instead.
    bool  GameIcon(ImDrawList* draw, const char* id, float x0, float y0, float x1, float y1, float alpha = 1.0f);
    bool  HasGameIcon(const char* id);
    bool  GameIconItem(const char* id, float size);     // as an ImGui item (an empty Dummy when missing)
    void  GameIconText(const char* id, float size);     // before text on the same line (centred on it); nothing when missing
    // A game name as an icon id: "Warrior's Sword" -> "warriors_sword", "Stone Pick" -> "starter_pick"
    const char* GameIconName(const char* name);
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
    void DrawCredits();             // the Credits page: asset\text\credits.txt, scrolling, and Back

public:
    void SetTitleMode(bool on) { m_FromTitle = on; }
    void Show() { Open(); }         // the title menu's "Options"

    void Init() override;
    void Uninit() override;
    void Update() override;
};
