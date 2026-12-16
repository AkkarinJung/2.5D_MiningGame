#pragma once
// Lighting (M7): point lights for the dungeon.
// Each frame game code adds lights during Update (the player's lamp, crystals, stairs)
// and short flashes (block breaks, explosions). At the start of drawing, the 16 lights
// nearest the player go into one constant buffer (b6) that shader\pointLitPS reads.
// Needs main.h included first.

#include <cstdint>

namespace Lighting
{
    struct Settings
    {
        bool  enabled = true;
        float ambient[3] = { 0.025f, 0.02f, 0.035f };  // almost black: only lights reveal the cave
        float lampRadius = 3.0f;
        float lampIntensity = 2.6f;
        bool  flicker = false;                         // juice: on/off + strength (off: with the toon
                                                       // light bands it made the rings blink)
        float flickerStrength = 1.0f;
        bool  fog = true;
        float fogStart = 11.0f;                        // distance from the camera
        float fogEnd = 21.0f;
        float brightness = 1.0f;                       // C9 Options: final colour multiplier (0.6..1.6)
        // World toon (pointLitPS): lamp, torch and moon light in hard bands, the ambient smooth
        bool  toon = true;
        float toonBands = 3.0f;
        float toonSoftness = 0.06f;                    // soft edge between bands (0..0.5)

        // Fog of war: unseen tiles are black, seen tiles stay dim, visible tiles are lit
        bool  fogOfWar = true;
        float viewExtra = 0.0f;                        // view radius = lamp radius + this
        float seenBrightness = 0.2f;                   // remembered but out of sight
        // Fog-of-war polish
        float fogFadeSpeed = 7.0f;                     // tile brightness change per second (0 = instant)
        float seenTint[3] = { 0.62f, 0.72f, 1.0f };    // remembered tiles lean cool blue-grey
        float seenTintStrength = 0.6f;                 // 0 = only dimmed, 1 = fully tinted
        bool  fogWallEdges = true;                     // walls / ore touching visible floor count as visible
        float objectFadeSpeed = 6.0f;                  // monsters, pickups, torches fade in / out per second

        // Floor 0, the town (C8): daylight instead of the dark cave. The sun itself is the
        // moon light in ShadowMap (sun settings there); the player's lamp is off.
        float townAmbient[3] = { 0.42f, 0.395f, 0.356f };     // #fff0d8 x 0.42
        float townFogStart = 14.0f;
        float townFogEnd = 30.0f;
        float townFogColor[3] = { 0.612f, 0.769f, 0.847f };   // #9cc4d8, also the clear colour

        // The dark forest floor (TileMap::IsForestFloor): still dark with the lamp, but a cold
        // moonlit blue-violet instead of the cave's black, so the tree line reads beyond the lamp
        float forestAmbient[3] = { 0.07f, 0.08f, 0.13f };
        float forestFogColor[3] = { 0.035f, 0.045f, 0.080f };  // also the clear colour
    };

    void Init();                    // after Renderer::Init
    void Uninit();

    void BeginFrame();              // start of Manager::Update: forget last frame's lights
    void SetFocus(float x, float z);// the player: nearest lights win when there are more than 16
    void AddLight(float x, float y, float z, float radius, float r, float g, float b, float intensity);
    void AddLight(float x, float y, float z, float radius, uint32_t rgb, float intensity);
    // The player's lamp: always light 0 in the shader, and the one light that casts shadows.
    void SetLamp(float x, float y, float z, float radius, uint32_t rgb, float intensity);
    bool GetLamp(float& x, float& y, float& z, float& radius);  // false if no lamp this frame
    // A light that fades out on its own over about half a second.
    void Flash(float x, float y, float z, float radius, uint32_t rgb, float intensity);

    void Upload();                  // start of Manager::Draw: pick the 16 nearest, fill the buffer
    // C8: switch between the town (floor 0) and dungeon looks. TileMap calls it after
    // every Generate, so per-frame code only asks IsTown().
    void ApplyFloorPreset(int floor, bool forest = false);
    bool IsTown();
    bool IsForest();                // the dark forest floor's preset is on
    float LampLightAt(float x, float y, float z);  // 0.15..1: lamp light reaching a point (unlit effects)
    void SetFogMap(int width, int height);  // the tile map has a fog texture bound this frame (t3, s2)
    float FocusX();                 // where SetFocus put the player (the shadow box follows it)
    float FocusZ();

    float Flicker(float seed);      // ~1.0 with a slight wobble (1.0 when flicker is off)
    Settings& GetSettings();
    int LightsRequested();          // lights added this frame (debug panel)
    int LightsUsed();               // lights sent to the shader
}
