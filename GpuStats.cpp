// GpuStats.cpp
// GPU-side frame statistics with D3D11 queries, plus memory use, for the F1 panel.
// See GpuStats.h.

#include "main.h"
#include "renderer.h"
#include "GpuStats.h"
#include "imgui/imgui.h"
#include <dxgi1_4.h>
#include <psapi.h>
#pragma comment(lib, "psapi.lib")
#include <cstdio>
#include <cstring>
#include <cfloat>

namespace
{
    // A ring of query sets: frame N is read back while frames N+1.. are still being drawn
    const int kRing = 4;
    struct QuerySet
    {
        ID3D11Query* pipeline = nullptr;    // D3D11_QUERY_PIPELINE_STATISTICS
        ID3D11Query* disjoint = nullptr;    // D3D11_QUERY_TIMESTAMP_DISJOINT: the tick rate, and
                                            // whether the clock was steady (no power-state change)
        ID3D11Query* start = nullptr;       // D3D11_QUERY_TIMESTAMP
        ID3D11Query* end = nullptr;
        bool pending = false;               // issued and not read back yet
    };
    QuerySet g_Ring[kRing];
    int g_Write = 0;                        // the set this frame uses
    bool g_InFrame = false;
    bool g_Ok = false;

    // The queries only run while the F1 "GPU stats" panel is drawn: counting costs the GPU a
    // little on some drivers, so normal play pays nothing for it
    unsigned g_Frame = 0;                   // BeginFrame calls
    unsigned g_ShownFrame = 0;              // the frame the panel was last drawn
    bool g_EverShown = false;

    GpuStats::Frame g_Last;

    // History for the graphs (GPU ms, triangles)
    const int kHistory = 120;
    float g_MsHistory[kHistory] = {};
    float g_TriHistory[kHistory] = {};
    int g_HistoryPos = 0;

    // Peaks since the panel's Reset button
    GpuStats::Frame g_Peak;

    // The adapter, for its name and video memory
    IDXGIAdapter3* g_Adapter3 = nullptr;
    char g_AdapterName[128] = "";
    unsigned long long g_DedicatedVram = 0;

    void Release(ID3D11Query*& q)
    {
        if (q) { q->Release(); q = nullptr; }
    }

    void ReadBack()
    {
        ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
        // The oldest pending set first: g_Write is the next set to reuse, so the oldest written
        for (int i = 0; i < kRing; i++)
        {
            QuerySet& qs = g_Ring[(g_Write + i) % kRing];
            if (!qs.pending)
                continue;
            D3D11_QUERY_DATA_PIPELINE_STATISTICS ps = {};
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj = {};
            UINT64 t0 = 0, t1 = 0;
            // DONOTFLUSH: just ask; not ready yet = try again next frame (never wait)
            const UINT flags = D3D11_ASYNC_GETDATA_DONOTFLUSH;
            if (ctx->GetData(qs.pipeline, &ps, sizeof(ps), flags) != S_OK) return;
            if (ctx->GetData(qs.disjoint, &dj, sizeof(dj), flags) != S_OK) return;
            if (ctx->GetData(qs.start, &t0, sizeof(t0), flags) != S_OK) return;
            if (ctx->GetData(qs.end, &t1, sizeof(t1), flags) != S_OK) return;
            qs.pending = false;

            GpuStats::Frame f;
            f.valid = true;
            f.gpuMs = (!dj.Disjoint && dj.Frequency > 0 && t1 >= t0)
                ? (double)(t1 - t0) * 1000.0 / (double)dj.Frequency : g_Last.gpuMs;
            f.iaVertices = ps.IAVertices;
            f.iaTriangles = ps.IAPrimitives;
            f.vsRuns = ps.VSInvocations;
            f.rasterTriangles = ps.CInvocations;
            f.clippedTriangles = ps.CPrimitives;
            f.psRuns = ps.PSInvocations;
            g_Last = f;

            g_MsHistory[g_HistoryPos] = (float)f.gpuMs;
            g_TriHistory[g_HistoryPos] = (float)f.iaTriangles;
            g_HistoryPos = (g_HistoryPos + 1) % kHistory;

            auto peak = [](unsigned long long& p, unsigned long long v) { if (v > p) p = v; };
            g_Peak.valid = true;
            if (f.gpuMs > g_Peak.gpuMs) g_Peak.gpuMs = f.gpuMs;
            peak(g_Peak.iaVertices, f.iaVertices);
            peak(g_Peak.iaTriangles, f.iaTriangles);
            peak(g_Peak.vsRuns, f.vsRuns);
            peak(g_Peak.rasterTriangles, f.rasterTriangles);
            peak(g_Peak.clippedTriangles, f.clippedTriangles);
            peak(g_Peak.psRuns, f.psRuns);
        }
    }

    // 1234567 -> "1,234,567"
    const char* Num(unsigned long long v, char* buf, int size)
    {
        char raw[32];
        snprintf(raw, sizeof(raw), "%llu", v);
        const int len = (int)strlen(raw);
        int o = 0;
        for (int i = 0; i < len && o < size - 2; i++)
        {
            if (i > 0 && (len - i) % 3 == 0)
                buf[o++] = ',';
            buf[o++] = raw[i];
        }
        buf[o] = '\0';
        return buf;
    }

    void Row(const char* name, unsigned long long now, unsigned long long peak, const char* note)
    {
        char a[32], b[32];
        ImGui::TableNextRow();
        ImGui::TableNextColumn(); ImGui::TextUnformatted(name);
        ImGui::TableNextColumn(); ImGui::TextUnformatted(Num(now, a, sizeof(a)));
        ImGui::TableNextColumn(); ImGui::TextUnformatted(Num(peak, b, sizeof(b)));
        ImGui::TableNextColumn(); ImGui::TextDisabled("%s", note);
    }
}

void GpuStats::Init()
{
    ID3D11Device* device = Renderer::GetDevice();
    g_Ok = true;
    for (QuerySet& qs : g_Ring)
    {
        D3D11_QUERY_DESC d = {};
        d.Query = D3D11_QUERY_PIPELINE_STATISTICS;
        g_Ok &= SUCCEEDED(device->CreateQuery(&d, &qs.pipeline));
        d.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
        g_Ok &= SUCCEEDED(device->CreateQuery(&d, &qs.disjoint));
        d.Query = D3D11_QUERY_TIMESTAMP;
        g_Ok &= SUCCEEDED(device->CreateQuery(&d, &qs.start));
        g_Ok &= SUCCEEDED(device->CreateQuery(&d, &qs.end));
    }

    // The graphics card: name and dedicated video memory (DXGI), and IDXGIAdapter3 for live use
    IDXGIDevice* dxgiDevice = nullptr;
    if (SUCCEEDED(device->QueryInterface(__uuidof(IDXGIDevice), (void**)&dxgiDevice)))
    {
        IDXGIAdapter* adapter = nullptr;
        if (SUCCEEDED(dxgiDevice->GetAdapter(&adapter)))
        {
            DXGI_ADAPTER_DESC desc = {};
            if (SUCCEEDED(adapter->GetDesc(&desc)))
            {
                WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, g_AdapterName, sizeof(g_AdapterName), nullptr, nullptr);
                g_DedicatedVram = desc.DedicatedVideoMemory;
            }
            adapter->QueryInterface(__uuidof(IDXGIAdapter3), (void**)&g_Adapter3);   // Windows 10+
            adapter->Release();
        }
        dxgiDevice->Release();
    }
}

void GpuStats::Uninit()
{
    for (QuerySet& qs : g_Ring)
    {
        Release(qs.pipeline);
        Release(qs.disjoint);
        Release(qs.start);
        Release(qs.end);
        qs.pending = false;
    }
    if (g_Adapter3) { g_Adapter3->Release(); g_Adapter3 = nullptr; }
    g_Ok = false;
}

void GpuStats::BeginFrame()
{
    if (!g_Ok || g_InFrame)
        return;
    g_Frame++;
    ReadBack();                 // still collects what is in flight after the panel closes
    if (!g_EverShown || g_Frame - g_ShownFrame > 2)
        return;                 // the panel is not open: no queries this frame
    QuerySet& qs = g_Ring[g_Write];
    if (qs.pending)             // the GPU is more than kRing frames behind: skip this frame
        return;
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ctx->Begin(qs.disjoint);
    ctx->End(qs.start);         // a timestamp query has only End
    ctx->Begin(qs.pipeline);
    g_InFrame = true;
}

void GpuStats::EndFrame()
{
    if (!g_InFrame)
        return;
    QuerySet& qs = g_Ring[g_Write];
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ctx->End(qs.pipeline);
    ctx->End(qs.end);
    ctx->End(qs.disjoint);
    qs.pending = true;
    g_Write = (g_Write + 1) % kRing;
    g_InFrame = false;
}

const GpuStats::Frame& GpuStats::Last()
{
    return g_Last;
}

void GpuStats::DrawUI()
{
    if (!g_Ok)
    {
        ImGui::TextDisabled("GPU queries could not be created.");
        return;
    }
    g_ShownFrame = g_Frame;     // keep the queries running while this panel is drawn
    g_EverShown = true;
    if (!g_Last.valid)
        ImGui::TextDisabled("Counting starts now (the counters only run while this panel is open).");
    const Frame& f = g_Last;
    const int w = SCREEN_WIDTH, h = SCREEN_HEIGHT;
    const double pixels = (double)w * h;

    // Triangle view: the 3D scene as wireframe, to see the triangles counted below
    bool wire = Renderer::GetWireframe();
    if (ImGui::Checkbox("Triangle view (wireframe)   F2", &wire))
        Renderer::SetWireframe(wire);

    ImGui::Text("%s", g_AdapterName);
    ImGui::Text("GPU time %.2f ms (peak %.2f)   %d x %d", f.gpuMs, g_Peak.gpuMs, w, h);

    if (ImGui::BeginTable("gpu", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit))
    {
        ImGui::TableSetupColumn("Last frame");
        ImGui::TableSetupColumn("Count");
        ImGui::TableSetupColumn("Peak");
        ImGui::TableSetupColumn("");
        ImGui::TableHeadersRow();
        Row("Vertices", f.iaVertices, g_Peak.iaVertices, "read by the input assembler");
        Row("Vertex shader runs", f.vsRuns, g_Peak.vsRuns, "fewer = shared vertices reused");
        Row("Triangles", f.iaTriangles, g_Peak.iaTriangles, "submitted, all passes");
        Row("Triangles rasterized", f.clippedTriangles, g_Peak.clippedTriangles, "after clipping");
        Row("Pixel shader runs", f.psRuns, g_Peak.psRuns, "pixels shaded");
        ImGui::EndTable();
    }

    // Derived numbers
    const double reuse = f.iaVertices > 0 ? 100.0 * (1.0 - (double)f.vsRuns / (double)f.iaVertices) : 0.0;
    const double kept = f.iaTriangles > 0 ? 100.0 * (double)f.clippedTriangles / (double)f.iaTriangles : 0.0;
    const double overdraw = pixels > 0 ? (double)f.psRuns / pixels : 0.0;
    ImGui::Text("Vertex reuse %.0f%%   triangles kept %.0f%%   shading %.2f x screen", reuse, kept, overdraw);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Vertex reuse: indexed vertices the GPU did not have to shade again.\n"
                          "Triangles kept: the rest were outside the view or facing away.\n"
                          "Shading: pixel shader runs / screen pixels, all passes\n"
                          "(shadow maps, scene, post FX); above 1 = overdraw and extra passes.");

    // Graphs of the last 120 frames
    char label[48];
    snprintf(label, sizeof(label), "%.2f ms", f.gpuMs);
    ImGui::PlotLines("GPU ms", g_MsHistory, kHistory, g_HistoryPos, label, 0.0f, FLT_MAX, ImVec2(0.0f, 40.0f));
    char tri[32];
    snprintf(label, sizeof(label), "%s tris", Num(f.iaTriangles, tri, sizeof(tri)));
    ImGui::PlotLines("Triangles", g_TriHistory, kHistory, g_HistoryPos, label, 0.0f, FLT_MAX, ImVec2(0.0f, 40.0f));

    // Memory: video memory in use by this process (Windows 10+), and the process's RAM
    if (g_Adapter3)
    {
        DXGI_QUERY_VIDEO_MEMORY_INFO local = {};
        if (SUCCEEDED(g_Adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &local)))
            ImGui::Text("Video memory %.0f MB used   budget %.0f MB   card %.0f MB",
                local.CurrentUsage / 1048576.0, local.Budget / 1048576.0, g_DedicatedVram / 1048576.0);
    }
    else
        ImGui::Text("Video memory on card %.0f MB", g_DedicatedVram / 1048576.0);
    PROCESS_MEMORY_COUNTERS pmc = {};
    pmc.cb = sizeof(pmc);
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc)))
        ImGui::Text("RAM %.0f MB (peak %.0f MB)", pmc.WorkingSetSize / 1048576.0, pmc.PeakWorkingSetSize / 1048576.0);

    if (ImGui::Button("Reset peaks"))
        g_Peak = Frame();
    ImGui::SameLine();
    ImGui::TextDisabled("Counted by the GPU (pipeline statistics query), F1 panel not included.");
}
