#pragma once
// ShadowMap (M8): one directional "moon" shadow map, 2048x2048, with 3x3 PCF.
// Each frame, before the normal drawing, Manager runs a shadow pass: every object's
// DrawShadow() renders its depth as seen from the moon into this texture. In the main
// pass shader\pointLitPS compares each pixel against it (texture t1, sampler s1, buffer b7).
// The light's box follows the player and is snapped to whole shadow-map texels, so
// shadows do not shimmer while moving.
// Lamp shadows: the player's lamp also casts shadows in every direction, using a small
// cube map (6 faces, 90-degree cameras at the lamp) rendered in the same shadow pass
// (texture t2). Needs main.h included first.
//
// Static shadow cache (the title): a scene whose lights and walls never move can hand ShadowMap
// one object (SetStaticCaster) that draws its never-moving parts on their own. The first frame
// (or when a light, map size or bias changes) each map is drawn with only those parts and saved
// (a GPU copy); every later frame starts from that copy and only the moving things are drawn
// on top. Objects ask Phase() what to draw: kStaticOnly while baking, kDynamicOnly after.

class GameObject;

namespace ShadowMap
{
    struct Settings
    {
        bool  enabled = false;              // moon shadows: off by default (the moon is faint since the darker lighting)
        bool  pcf = true;                   // 3x3 soft edges
        float bias = 0.0015f;               // compare bias in the shader (raise if you see acne)
        float slopeBias = 1.5f;             // rasterizer slope-scaled bias in the shadow pass
        float boxHalfSize = 18.0f;          // tiles around the player covered by the map
        float moonDir[3] = { 4.0f, -10.0f, 6.0f };      // direction the moonlight travels
        float moonColor[3] = { 0.44f, 0.53f, 0.69f };
        float moonIntensity = 0.08f;      // faint: just enough to hint at walls in the dark
        float shadowedAmbient = 0.5f;       // ambient light kept inside shadows (0..1)

        // Lamp shadows (omnidirectional, cube map)
        bool  lampShadows = true;
        int   lampFaceSize = 512;           // 256 / 512 / 1024 per face
        int   moonMapSize = 2048;           // moon / sun map: 1024 / 2048 (C9 render quality)
        bool  allShadows = true;            // C9 Options "Shadows": off skips both shadow passes
        float lampBias = 0.03f;             // fraction of the distance (raise if you see acne)

        // Floor 0 sun (C8): the same light and map as the moon, with daylight values.
        // Always casts shadows in the town, whatever "enabled" says.
        float sunDir[3] = { 10.0f, -24.0f, 12.0f };     // from the front-left, high up
        float sunColor[3] = { 1.0f, 0.94f, 0.82f };     // #fff0d0
        float sunIntensity = 1.25f;
        float sunShadowedAmbient = 0.55f;
    };

    void Init();                            // after Renderer::Init
    void Uninit();

    // One shadow pass per frame, in this order:
    //   BeginPass  -> every object's DrawShadow()   (the moon's 2D map)
    //   for face 0..5 while LampShadowsActive(): BeginLampFace(face) -> every DrawShadow()
    //   EndPass                                     (back to the screen, maps bound for drawing)
    void BeginPass(float focusX, float focusZ); // save the screen state, moon view/projection
    bool MoonShadowsActive();               // moon shadows on and the moon bright enough to matter
    bool LampShadowsActive();               // lamp shadows on and the player has a lamp this frame
    void BeginLampFace(int face);           // render into one cube face, camera at the lamp
    bool IsLampPass();                      // true between BeginLampFace and EndPass (Player skips itself)
    void EndPass();                         // restore the screen target; bind t1 and t2

    Settings& GetSettings();
    ID3D11ShaderResourceView* GetSRV();     // for the debug-panel preview
    int  LampFace();                        // the cube face being drawn (0..5), -1 outside a lamp pass

    // Static shadow cache (see the top of this file)
    enum CachePhase { kAll, kStaticOnly, kDynamicOnly };
    void SetStaticCaster(GameObject* caster);   // nullptr: off (frees the copies)
    GameObject* StaticCaster();
    CachePhase Phase();                     // what DrawShadow should draw now
    void SetPhase(CachePhase phase);        // Manager
    bool RestoreStatic(int face);           // -1 moon map, 0..5 lamp face: copy the saved static
                                            // depth in; false = nothing valid saved (bake it)
    void SaveStatic(int face);              // keep what was just drawn as that map's static depth
    void InvalidateStatic();                // the static parts changed: bake again next frame
}