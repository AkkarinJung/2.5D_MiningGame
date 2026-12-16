// PostFX.cpp (see PostFX.h)

#include "main.h"
#include "renderer.h"
#include "PostFX.h"
#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <vector>

namespace
{
    const int kLevels = 6;              // bloom chain: 1/2, 1/4 ... 1/64 of the screen
    const DXGI_FORMAT kFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;

    struct Target
    {
        ID3D11Texture2D* texture = nullptr;
        ID3D11RenderTargetView* rtv = nullptr;
        ID3D11ShaderResourceView* srv = nullptr;
        int width = 0, height = 0;
    };

    struct PostConstants                // matches PostBuffer in shader\post.hlsl (b10)
    {
        float texel[4];
        float bloom[4];
        float grade[4];
        float lens[4];
        float outline[4];               // x = strength (0 = off), y = threshold, z = width (pixels)
        float depth[4];                 // x = near, y = far, z = fade start, w = fade end
    };

    PostFX::Settings g_Settings;
    Target g_Scene;
    Target g_Bloom[kLevels];
    Target g_Ldr;                       // P5b: the finished picture before FXAA (8 bits per channel)
    int g_Width = 0, g_Height = 0;

    ID3D11VertexShader* g_VS = nullptr;
    ID3D11PixelShader* g_DownPS = nullptr;
    ID3D11PixelShader* g_UpPS = nullptr;
    ID3D11PixelShader* g_CompositePS = nullptr;
    ID3D11PixelShader* g_FxaaPS = nullptr;     // P5b (optional: without it, no anti-aliasing)
    ID3D11Buffer* g_Constants = nullptr;
    ID3D11SamplerState* g_Sampler = nullptr;
    ID3D11BlendState* g_Opaque = nullptr;
    ID3D11BlendState* g_Additive = nullptr;
    ID3D11DepthStencilState* g_NoDepth = nullptr;
    ID3D11RasterizerState* g_NoCull = nullptr;
    bool g_ShadersReady = false;

    float g_Pulse = 0.0f;               // chromatic split, pixels
    double g_LastTime = 0.0;

    template <typename T> void Release(T*& p)
    {
        if (p)
        {
            p->Release();
            p = nullptr;
        }
    }

    bool ReadFile(const char* fileName, std::vector<char>& data)
    {
        FILE* f = nullptr;
        if (fopen_s(&f, fileName, "rb") != 0 || !f)
            return false;
        fseek(f, 0, SEEK_END);
        const long size = ftell(f);
        fseek(f, 0, SEEK_SET);
        data.resize(size > 0 ? (size_t)size : 0);
        const bool ok = size > 0 && fread(data.data(), 1, data.size(), f) == data.size();
        fclose(f);
        return ok;
    }

    ID3D11PixelShader* LoadPS(const char* fileName)
    {
        std::vector<char> code;
        ID3D11PixelShader* ps = nullptr;
        if (ReadFile(fileName, code))
            Renderer::GetDevice()->CreatePixelShader(code.data(), code.size(), nullptr, &ps);
        if (!ps)
        {
            OutputDebugStringA(fileName);
            OutputDebugStringA(" not found: post-processing off\n");
        }
        return ps;
    }

    bool CreateTarget(Target& t, int width, int height, DXGI_FORMAT format = kFormat)
    {
        ID3D11Device* device = Renderer::GetDevice();
        t.width = std::max(1, width);
        t.height = std::max(1, height);
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = (UINT)t.width;
        desc.Height = (UINT)t.height;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = format;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(device->CreateTexture2D(&desc, nullptr, &t.texture)))
            return false;
        device->CreateRenderTargetView(t.texture, nullptr, &t.rtv);
        device->CreateShaderResourceView(t.texture, nullptr, &t.srv);
        return t.rtv && t.srv;
    }

    void ReleaseTarget(Target& t)
    {
        Release(t.srv);
        Release(t.rtv);
        Release(t.texture);
        t.width = t.height = 0;
    }

    double Now()
    {
        using namespace std::chrono;
        return duration<double>(steady_clock::now().time_since_epoch()).count();
    }

    // One full-screen pass from source into target (target size viewport)
    void Pass(const Target& target, ID3D11ShaderResourceView* source, int sourceW, int sourceH,
        ID3D11PixelShader* ps, PostConstants& constants, ID3D11ShaderResourceView* second = nullptr)
    {
        ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
        constants.texel[0] = 1.0f / (float)std::max(1, sourceW);
        constants.texel[1] = 1.0f / (float)std::max(1, sourceH);
        constants.texel[2] = 1.0f / (float)target.width;
        constants.texel[3] = 1.0f / (float)target.height;
        ctx->UpdateSubresource(g_Constants, 0, nullptr, &constants, 0, 0);

        ID3D11ShaderResourceView* none[2] = { nullptr, nullptr };
        ctx->PSSetShaderResources(0, 2, none);          // the target may have been bound as a source
        ctx->OMSetRenderTargets(1, &target.rtv, nullptr);
        D3D11_VIEWPORT vp{ 0.0f, 0.0f, (float)target.width, (float)target.height, 0.0f, 1.0f };
        ctx->RSSetViewports(1, &vp);
        ctx->PSSetShaderResources(0, 1, &source);
        if (second)
            ctx->PSSetShaderResources(1, 1, &second);
        ctx->PSSetShader(ps, nullptr, 0);
        ctx->Draw(3, 0);
    }
}

PostFX::Settings& PostFX::GetSettings() { return g_Settings; }

namespace
{
    float g_Near = 0.1f, g_Far = 100.0f;
    bool  g_DepthSet = false;           // the game camera set the range this frame
}

void PostFX::SetDepthRange(float nearZ, float farZ)
{
    g_Near = nearZ;
    g_Far = farZ;
    g_DepthSet = true;
}

void PostFX::Init()
{
    ID3D11Device* device = Renderer::GetDevice();
    std::vector<char> code;
    if (ReadFile("shader\\postVS.cso", code))
        device->CreateVertexShader(code.data(), code.size(), nullptr, &g_VS);
    g_DownPS = LoadPS("shader\\bloomDownPS.cso");
    g_UpPS = LoadPS("shader\\bloomUpPS.cso");
    g_CompositePS = LoadPS("shader\\postCompositePS.cso");
    g_FxaaPS = LoadPS("shader\\fxaaPS.cso");

    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = sizeof(PostConstants);
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    device->CreateBuffer(&bd, nullptr, &g_Constants);

    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    device->CreateSamplerState(&sd, &g_Sampler);

    D3D11_BLEND_DESC blend{};
    blend.RenderTarget[0].BlendEnable = FALSE;
    blend.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    device->CreateBlendState(&blend, &g_Opaque);
    blend.RenderTarget[0].BlendEnable = TRUE;
    blend.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
    blend.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
    blend.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    blend.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    blend.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
    blend.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    device->CreateBlendState(&blend, &g_Additive);

    D3D11_DEPTH_STENCIL_DESC ds{};
    ds.DepthEnable = FALSE;
    ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    ds.DepthFunc = D3D11_COMPARISON_ALWAYS;
    device->CreateDepthStencilState(&ds, &g_NoDepth);

    D3D11_RASTERIZER_DESC rs{};
    rs.FillMode = D3D11_FILL_SOLID;
    rs.CullMode = D3D11_CULL_NONE;
    rs.DepthClipEnable = TRUE;
    device->CreateRasterizerState(&rs, &g_NoCull);

    g_ShadersReady = g_VS && g_DownPS && g_UpPS && g_CompositePS && g_Constants && g_Sampler &&
        g_Opaque && g_Additive && g_NoDepth && g_NoCull;
    g_LastTime = Now();
}

void PostFX::Uninit()
{
    ReleaseTargets();
    Release(g_VS);
    Release(g_DownPS);
    Release(g_UpPS);
    Release(g_CompositePS);
    Release(g_FxaaPS);
    Release(g_Constants);
    Release(g_Sampler);
    Release(g_Opaque);
    Release(g_Additive);
    Release(g_NoDepth);
    Release(g_NoCull);
    g_ShadersReady = false;
}

void PostFX::CreateTargets(int width, int height)
{
    ReleaseTargets();
    g_Width = width;
    g_Height = height;
    bool ok = CreateTarget(g_Scene, width, height);
    int w = width, h = height;
    for (int i = 0; i < kLevels; i++)
    {
        w = std::max(1, w / 2);
        h = std::max(1, h / 2);
        ok = CreateTarget(g_Bloom[i], w, h) && ok;
    }
    if (!CreateTarget(g_Ldr, width, height, DXGI_FORMAT_R8G8B8A8_UNORM))
        ReleaseTarget(g_Ldr);           // no FXAA, everything else still works
    if (!ok)
        ReleaseTargets();
}

void PostFX::ReleaseTargets()
{
    ReleaseTarget(g_Scene);
    ReleaseTarget(g_Ldr);
    for (Target& t : g_Bloom)
        ReleaseTarget(t);
}

bool PostFX::Active()
{
    return g_Settings.enabled && g_ShadersReady && g_Scene.rtv != nullptr;
}

bool PostFX::FxaaReady()
{
    return g_FxaaPS != nullptr && g_Ldr.rtv != nullptr;
}

ID3D11RenderTargetView* PostFX::SceneTarget()
{
    return g_Scene.rtv;
}

void PostFX::Pulse(float amount)
{
    if (g_Settings.chroma)
        g_Pulse = std::max(g_Pulse, amount * g_Settings.chromaStrength);
}

void PostFX::Apply()
{
    const double now = Now();
    const float dt = (float)std::min(0.1, now - g_LastTime);
    g_LastTime = now;
    g_Pulse = std::max(0.0f, g_Pulse - dt * 24.0f);     // about 0.25 s from 6 px

    if (!Active())
        return;

    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();

    // Keep what the rest of the frame expects: sampler s0, blend, depth, rasterizer, viewport
    ID3D11SamplerState* savedSampler = nullptr;
    ctx->PSGetSamplers(0, 1, &savedSampler);
    ID3D11BlendState* savedBlend = nullptr;
    float savedFactor[4];
    UINT savedMask = 0;
    ctx->OMGetBlendState(&savedBlend, savedFactor, &savedMask);
    ID3D11DepthStencilState* savedDepth = nullptr;
    UINT savedRef = 0;
    ctx->OMGetDepthStencilState(&savedDepth, &savedRef);
    ID3D11RasterizerState* savedRaster = nullptr;
    ctx->RSGetState(&savedRaster);
    D3D11_VIEWPORT savedViewport;
    UINT viewports = 1;
    ctx->RSGetViewports(&viewports, &savedViewport);

    // Full-screen triangle setup
    ctx->IASetInputLayout(nullptr);
    ctx->IASetVertexBuffers(0, 0, nullptr, nullptr, nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(g_VS, nullptr, 0);
    ctx->GSSetShader(nullptr, nullptr, 0);
    ctx->PSSetSamplers(0, 1, &g_Sampler);
    ctx->PSSetConstantBuffers(10, 1, &g_Constants);
    ctx->OMSetDepthStencilState(g_NoDepth, 0);
    ctx->RSSetState(g_NoCull);
    const float zero[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

    PostConstants c{};
    const Settings& s = g_Settings;
    c.bloom[0] = s.bloomThreshold;
    c.bloom[1] = s.bloomKnee;
    c.bloom[2] = s.bloom ? s.bloomIntensity / (float)kLevels * 2.0f : 0.0f;  // the chain adds kLevels layers
    c.grade[0] = s.exposure;
    c.grade[1] = (float)s.toneMap;
    c.grade[2] = s.saturation;
    c.grade[3] = s.contrast;
    c.lens[0] = s.vignette;
    c.lens[1] = s.chroma ? g_Pulse : 0.0f;
    c.lens[2] = (float)g_Width / (float)std::max(1, g_Height);
    c.lens[3] = (float)now;
    ID3D11ShaderResourceView* depth = Renderer::GetDepthTexture();
    const bool outline = s.outline && g_DepthSet && depth;
    g_DepthSet = false;                 // the camera sets it again next frame
    c.outline[0] = outline ? s.outlineStrength : 0.0f;
    c.outline[1] = std::max(0.001f, s.outlineThreshold);
    c.outline[2] = std::max(1.0f, roundf(s.outlineWidth * (float)g_Height / 720.0f));
    c.depth[0] = g_Near;
    c.depth[1] = g_Far;
    c.depth[2] = s.outlineFadeStart;
    c.depth[3] = std::max(s.outlineFadeStart + 0.1f, s.outlineFadeEnd);

    if (s.bloom)
    {
        // Down: scene -> 1/2 (keeping only the bright parts) -> 1/4 ... -> 1/64
        ctx->OMSetBlendState(g_Opaque, zero, 0xffffffff);
        c.bloom[3] = 1.0f;
        Pass(g_Bloom[0], g_Scene.srv, g_Scene.width, g_Scene.height, g_DownPS, c);
        c.bloom[3] = 0.0f;
        for (int i = 1; i < kLevels; i++)
            Pass(g_Bloom[i], g_Bloom[i - 1].srv, g_Bloom[i - 1].width, g_Bloom[i - 1].height, g_DownPS, c);
        // Up: each level blurred and added onto the next bigger one
        ctx->OMSetBlendState(g_Additive, zero, 0xffffffff);
        for (int i = kLevels - 1; i > 0; i--)
            Pass(g_Bloom[i - 1], g_Bloom[i].srv, g_Bloom[i].width, g_Bloom[i].height, g_UpPS, c);
    }

    // Composite onto the back buffer (t2: the depth buffer for the outline; the passes bind no
    // depth target, so it can be read)
    ctx->OMSetBlendState(g_Opaque, zero, 0xffffffff);
    ID3D11ShaderResourceView* savedT2 = nullptr;      // the lamp's shadow cube (pointLitPS t2)
    ctx->PSGetShaderResources(2, 1, &savedT2);
    ID3D11ShaderResourceView* depthIn = outline ? depth : nullptr;
    ctx->PSSetShaderResources(2, 1, &depthIn);
    ID3D11ShaderResourceView* none[2] = { nullptr, nullptr };
    Target back;
    back.rtv = Renderer::GetBackBuffer();
    back.width = g_Width;
    back.height = g_Height;
    if (s.fxaa && g_FxaaPS && g_Ldr.rtv)
    {
        // P5b: composite into an 8-bit texture, then FXAA from it onto the screen
        Pass(g_Ldr, g_Scene.srv, g_Scene.width, g_Scene.height, g_CompositePS, c, g_Bloom[0].srv);
        Pass(back, g_Ldr.srv, g_Ldr.width, g_Ldr.height, g_FxaaPS, c);
    }
    else
        Pass(back, g_Scene.srv, g_Scene.width, g_Scene.height, g_CompositePS, c, g_Bloom[0].srv);
    ctx->PSSetShaderResources(0, 2, none);
    ctx->PSSetShaderResources(2, 1, &savedT2);          // before the depth buffer is a target again
    if (savedT2)
        savedT2->Release();

    // Back to normal drawing on the back buffer (layer 4 and ImGui), with the depth buffer
    ID3D11RenderTargetView* rtv = Renderer::GetBackBuffer();
    ctx->OMSetRenderTargets(1, &rtv, Renderer::GetDepthView());
    ctx->PSSetSamplers(0, 1, &savedSampler);
    ctx->OMSetBlendState(savedBlend, savedFactor, savedMask);
    ctx->OMSetDepthStencilState(savedDepth, savedRef);
    ctx->RSSetState(savedRaster);
    ctx->RSSetViewports(1, &savedViewport);
    Release(savedSampler);
    Release(savedBlend);
    Release(savedDepth);
    Release(savedRaster);
}
