#pragma once
// Culling: view-frustum culling for everything drawn one object at a time.
//
// Renderer::SetViewMatrix / SetProjectionMatrix pass every view and projection here, so the
// frustum always matches the pass being drawn: the camera in the main pass, the moon / sun
// box in the moon shadow pass, and each of the 6 lamp cube faces in the lamp shadow pass.
// Objects test a bounding sphere with SphereVisible and skip their draw call when it is
// completely outside. The six planes come straight from view x projection (Gribb-Hartmann),
// so perspective and orthographic cameras work the same way.
// The baked wall mesh is one draw call for the whole floor and is not culled.

#include "main.h"

namespace Culling
{
    struct Settings
    {
        bool  enabled = true;           // F1 -> Render: off draws everything (for comparison)
        float margin = 0.1f;            // extra radius, so nothing pops at the screen edge
    };
    Settings& GetSettings();

    // From Renderer: the view and projection now in use
    void SetView(const XMMATRIX& view);
    void SetProjection(const XMMATRIX& projection);

    // True if a sphere at (x, y, z) with this radius may be visible in the current pass
    bool SphereVisible(float x, float y, float z, float radius);

    struct Stats
    {
        int tested = 0;                 // spheres tested in one drawn frame (all passes)
        int culled = 0;                 // of those, skipped
    };
    void BeginFrame();                  // Renderer::Begin: keep last frame's numbers, start counting
    const Stats& LastFrame();
}
