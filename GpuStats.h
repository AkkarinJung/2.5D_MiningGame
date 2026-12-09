#pragma once
// GpuStats: what the GPU really did in a frame, counted by the GPU itself with D3D11 queries.
//
//   D3D11_QUERY_PIPELINE_STATISTICS  vertices and triangles read, vertex / pixel shader runs,
//                                    triangles left after clipping
//   D3D11_QUERY_TIMESTAMP(_DISJOINT) how long the GPU took for the frame, in ms
//
// Manager::Draw calls BeginFrame before anything is drawn and EndFrame just before the F1 panel
// itself is drawn, so the numbers are the whole game frame (shadow passes, scene, post FX) and
// not the debug window. The queries only run while the F1 "GPU stats" panel is open (some drivers
// slow down a little while counting). Results come back a few frames later (a ring of query sets), so reading
// them never makes the CPU wait for the GPU. Shown in F1 -> "GPU stats".

class GpuStats
{
public:
    struct Frame
    {
        bool   valid = false;
        double gpuMs = 0.0;             // GPU time from BeginFrame to EndFrame
        unsigned long long iaVertices = 0;   // vertices the input assembler read (every draw, every pass)
        unsigned long long iaTriangles = 0;  // triangles (primitives) it built from them
        unsigned long long vsRuns = 0;       // vertex shader runs (fewer than iaVertices: the
                                             // post-transform cache reuses shared indexed vertices)
        unsigned long long rasterTriangles = 0;  // triangles sent to the rasterizer (after culling stages)
        unsigned long long clippedTriangles = 0; // triangles left after clipping (actually rasterized)
        unsigned long long psRuns = 0;       // pixel shader runs (pixels shaded, overdraw included)
    };

    static void Init();             // after Renderer::Init
    static void Uninit();           // before Renderer::Uninit
    static void BeginFrame();       // start of Manager::Draw
    static void EndFrame();         // before DebugUI::Draw
    static const Frame& Last();     // the newest finished frame
    static void DrawUI();           // the F1 section
};
