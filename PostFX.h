#pragma once
// PostFX (P5): the 3D scene is drawn into an HDR texture (16-bit float per channel, so the
// lamp, glowing ore and sparks can go brighter than white), then one pass puts it on the
// screen with bloom, tone mapping, a vignette and a short chromatic split when you get hurt.
//
// Frame order (Manager::Draw): Renderer::Begin binds the scene texture -> layers 0..3 (the
// world) -> PostFX::Apply draws it to the back buffer -> layer 4 (2D UI, fades) and ImGui on top.
//
// Bloom: the bright parts are cut out at half size, blurred down a chain of smaller textures
// and back up (dual Kawase filter: a wide, smooth glow for very few samples), then added.
// If a shader file is missing, or the F1 switch is off, the scene draws straight to the
// back buffer as before.

struct ID3D11RenderTargetView;

namespace PostFX
{
    struct Settings
    {
        bool  enabled = true;
        bool  bloom = true;
        float bloomThreshold = 0.7f;    // brightness where bloom starts (soft knee below it)
        float bloomKnee = 0.5f;
        float bloomIntensity = 0.95f;
        int   toneMap = 1;              // 0 off (clip), 1 soft (keeps the look below 0.8), 2 ACES filmic
        float exposure = 1.0f;
        float saturation = 1.05f;
        float contrast = 1.03f;
        float vignette = 0.28f;         // 0 = none, 1 = black corners
        bool  chroma = true;            // chromatic split pulse on hurt / explosions
        float chromaStrength = 1.0f;
        bool  fxaa = true;              // P5b: smooth jagged edges (last pass)
        // Toon outline: dark ink lines where the depth jumps (walls, decor, sprites, models), drawn
        // in the composite from the depth buffer. Only while the game camera says so (SetDepthRange).
        bool  outline = true;
        float outlineStrength = 0.8f;   // 0..1: how dark the line is
        float outlineThreshold = 0.01f; // how big a depth jump draws a line (lower = more lines)
        float outlineWidth = 1.0f;      // pixels at 720p (scales with the window height)
        float outlineFadeStart = 16.0f; // distance from the camera where lines start to fade
        float outlineFadeEnd = 28.0f;   // and are gone
    };

    void Init();                        // after Renderer::Init (loads the shaders)
    void Uninit();
    void CreateTargets(int width, int height);  // Renderer calls this on init and every resize
    void ReleaseTargets();

    bool Active();                      // enabled and everything was created
    bool FxaaReady();                   // P5b: the FXAA shader and its texture exist
    ID3D11RenderTargetView* SceneTarget();      // where the 3D scene draws while Active
    void Apply();                       // scene -> back buffer (Manager::Draw, before layer 4)
    // The game camera's near / far planes for this frame: the outline pass reads the depth buffer
    // with them. Without a call this frame (title, class select) no outline is drawn.
    void SetDepthRange(float nearZ, float farZ);

    // A chromatic split pulse: amount in pixels at the screen edge (about 4-8), fades in 0.25 s
    void Pulse(float amount);

    Settings& GetSettings();
}
