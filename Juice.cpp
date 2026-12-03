// Juice.cpp
// Fixed-size pools (no allocation while playing): 320 debris particles and 48 floating
// numbers. When a pool is full, the oldest entry is reused. Debris are small lit cubes;
// numbers are drawn with ImGui's background draw list (over the 3D scene, under the UI).

#include "main.h"
#include "renderer.h"
#include "manager.h"
#include "Juice.h"
#include "Culling.h"
#include "Camera.h"
#include "TileMap.h"
#include "Projectiles.h"
#include "Lighting.h"
#include "GameState.h"
#include "Text.h"
#include "Sfx.h"
#include "PostFX.h"
#include "Player.h"
#include "Elements.h"
#include <random>
#include <cmath>
#include <algorithm>
#include <cfloat>
#include <cstring>

#include "imgui/imgui.h"

namespace
{
    const int kMaxParticles = 320;
    const int kMaxNumbers = 48;
    const int kMaxSparks = 32;
    const int kMaxSlashes = 8;
    const int kSlashSegments = 20;
    const float kSparkLife = 0.14f;
    const float kSlashSweep = 0.07f;    // seconds for the arc to sweep across
    const float kSlashLife = 0.20f;     // then it fades out by here

    struct Particle
    {
        float x, y, z, vx, vy, vz;
        float life;
        float angle, spin;
        float r, g, b;
    };

    struct FloatingNumber
    {
        float x, y, z;
        float life;                 // 1 -> 0
        float r, g, b;
        bool  big;
        float drift;                // sideways speed (tiles/s) so stacked numbers separate
        char  text[40];
    };

    struct Spark
    {
        float x, y, z, size, life, angle;
        float r, g, b;
        int   tex;                  // VFX texture (a star), see VfxTex
    };

    struct SlashArc
    {
        float x, z, angle, reach, arc, dir, t;
        float r, g, b;
        bool  big;
    };

    Juice::Settings g_Settings;
    Juice* g_Instance = nullptr;

    Particle g_Particles[kMaxParticles];
    int g_ParticleCount = 0;
    int g_ParticleNext = 0;         // oldest slot to reuse when full

    FloatingNumber g_Numbers[kMaxNumbers];
    int g_NumberCount = 0;
    int g_NumberNext = 0;

    Spark g_Sparks[kMaxSparks];
    int g_SparkCount = 0;
    SlashArc g_Slashes[kMaxSlashes];
    int g_SlashCount = 0;

    float g_Time = 0.0f;

    // P3 hurt overlay
    float g_HurtFlash = 0.0f;           // 1 -> 0 over 0.4 s: red screen edges
    float g_HurtArrow = 0.0f;           // 1 -> 0 over 0.6 s: arc toward the attacker
    float g_HurtPX = 0.0f, g_HurtPZ = 0.0f, g_HurtFX = 0.0f, g_HurtFZ = 0.0f;
    float g_NeedPickTime = -10.0f;  // "Need a ... Pick" popups at most every 0.9 s

    std::mt19937 g_Rng(1234);       // cosmetic only: never affects gameplay

    ID3D11Buffer* g_CubeVB = nullptr;
    ID3D11InputLayout* g_Layout = nullptr;
    ID3D11VertexShader* g_VS = nullptr;
    ID3D11PixelShader* g_PS = nullptr;
    // P2: unlit additive effects (sparks, slash arcs)
    ID3D11InputLayout* g_UnlitLayout = nullptr;
    ID3D11VertexShader* g_UnlitVS = nullptr;
    ID3D11PixelShader* g_UnlitPS = nullptr;
    ID3D11ShaderResourceView* g_SparkTexture = nullptr;
    ID3D11Buffer* g_QuadVB = nullptr;           // camera-facing unit quad (centred)
    ID3D11Buffer* g_SlashVB = nullptr;          // dynamic: rebuilt for each arc
    const int kSlashVertices = kSlashSegments * 12;     // 2 triangles x 2 sides per segment

    // ---- P5b: soft particles and lamp dust
    const int kMaxMotes = 384;
    const int kMaxSpecks = 64;

    enum MoteKind { MoteEmber, MoteGlow, MoteDust };

    struct SoftMote
    {
        float x, y, z, vx, vy, vz;
        float life, maxLife;
        float size, grow;           // world units; growth per second
        float r, g, b, seed;
        int   kind;
    };

    struct LampSpeck                // a speck of dust drifting in the lamp light
    {
        float x, y, z, phase, life, maxLife;
    };

    SoftMote g_Motes[kMaxMotes];
    int g_MoteCount = 0;
    LampSpeck g_Specks[kMaxSpecks];
    int g_SpeckCount = 0;

    ID3D11ShaderResourceView* g_SoftTexture = nullptr;      // round, soft-edged dot (white)

    // ---- VFX textures (asset\VFX\particle_pack): white shapes on transparency, tinted per use.
    // Their alpha peaks around 0.56, so additive uses multiply the colour up (kVfxBoost).
    enum VfxTex
    {
        VfxStar1, VfxStar2, VfxStar3, VfxStar4,     // impact sparks
        VfxFire1, VfxFire2,                         // fireball
        VfxFlame1, VfxFlame2,                       // flame tongues (pointing +x)
        VfxSmoke1, VfxSmoke2, VfxSmoke3, VfxSmoke4,
        VfxRing,                                    // shockwave on the floor
        VfxLight,                                   // explosion flash
        VfxDirt,                                    // rock spray
        VfxTrailSoft, VfxTrailWisp,                 // sword swing (horizontal streaks)
        VfxFlare,                                   // bright point at the blade tip
        VfxGlint,                                   // small four-point twinkle
        VfxScratch,                                 // three claw lines across a hit
        VfxStreak,                                  // thin line (pointing +x): spark streaks
        VfxGlow,                                    // soft round glow
        VfxHitRing,                                 // thick ring (crits)
        VfxBolt1, VfxBolt2,                         // lightning (Shock hits)
        VfxDirtBurst, VfxDirtSmall,                 // rock bursts (breaks, mining)
        VfxTwirl,                                   // swirl (level-up, healing)
        VfxCrystal,                                 // star with a halo (Frost hits)
        VfxCount
    };
    const wchar_t* const kVfxFile[VfxCount] =
    {
        L"asset\\VFX\\particle_pack\\star_06.png",
        L"asset\\VFX\\particle_pack\\star_07.png",
        L"asset\\VFX\\particle_pack\\star_08.png",
        L"asset\\VFX\\particle_pack\\star_09.png",
        L"asset\\VFX\\particle_pack\\fire_01.png",
        L"asset\\VFX\\particle_pack\\fire_02.png",
        L"asset\\VFX\\particle_pack\\Rotated\\muzzle_02_rotated.png",
        L"asset\\VFX\\particle_pack\\Rotated\\muzzle_04_rotated.png",
        L"asset\\VFX\\particle_pack\\smoke_02.png",
        L"asset\\VFX\\particle_pack\\smoke_04.png",
        L"asset\\VFX\\particle_pack\\smoke_05.png",
        L"asset\\VFX\\particle_pack\\smoke_07.png",
        L"asset\\VFX\\particle_pack\\circle_02.png",
        L"asset\\VFX\\particle_pack\\light_01.png",
        L"asset\\VFX\\particle_pack\\dirt_02.png",
        L"asset\\VFX\\particle_pack\\Rotated\\trace_06_rotated.png",
        L"asset\\VFX\\particle_pack\\Rotated\\trace_03_rotated.png",
        L"asset\\VFX\\particle_pack\\flare_01.png",
        L"asset\\VFX\\particle_pack\\star_04.png",
        L"asset\\VFX\\particle_pack\\scratch_01.png",
        L"asset\\VFX\\particle_pack\\Rotated\\trace_01_rotated.png",
        L"asset\\VFX\\particle_pack\\circle_05.png",
        L"asset\\VFX\\particle_pack\\circle_03.png",
        L"asset\\VFX\\particle_pack\\spark_01.png",
        L"asset\\VFX\\particle_pack\\spark_02.png",
        L"asset\\VFX\\particle_pack\\dirt_01.png",
        L"asset\\VFX\\particle_pack\\dirt_03.png",
        L"asset\\VFX\\particle_pack\\twirl_01.png",
        L"asset\\VFX\\particle_pack\\star_02.png",
    };
    const float kVfxBoost = 2.6f;
    ID3D11ShaderResourceView* g_VfxTex[VfxCount] = {};

    // A textured VFX sprite (explosion layers). Camera-facing unless flat (lying on the floor).
    struct VfxSprite
    {
        float x, y, z, vx, vy, vz;
        float life, maxLife, delay;     // delay: seconds before it appears
        float size0, size1, stretch;    // size grows from size0 to size1 (eased); width x stretch
        float angle, spin;              // screen rotation (radians) and its speed
        float r, g, b, a;
        float drag;                     // velocity kept per second (exp(-drag t))
        int   tex;
        bool  additive, flat, lit, base;    // base: the quad's left edge sits on the point (flame tongues)
        bool  cools;                    // fire: shifts from yellow toward red as it fades
        float fadeIn;                   // seconds to fade in (0 = full from the first frame)
    };
    const int kMaxSprites = 384;
    VfxSprite g_Sprites[kMaxSprites];
    int g_SpriteCount = 0;

    bool VfxOn(int tex)
    {
        return g_Settings.vfxTextures && g_VfxTex[tex] != nullptr;
    }

    // ---- P6 instancing: many debris cubes / motes in one DrawInstanced. Each instance is a
    // world matrix and a colour in g_InstanceVB (vertex buffer slot 1, stepped per instance).
    struct Instance
    {
        XMFLOAT4X4 world;           // row-major, not transposed (instancedVS builds the matrix from rows)
        XMFLOAT4 color;
    };
    const int kMaxInstances = 512;  // one batch; a bigger one is drawn in several
    Instance g_Batch[kMaxInstances];
    int g_BatchCount = 0;
    UINT g_BatchVertices = 0;       // vertices of the mesh being batched (36 cube, 12 quad)
    ID3D11VertexShader* g_InstancedVS = nullptr;
    ID3D11InputLayout* g_InstancedLayout = nullptr;
    ID3D11Buffer* g_InstanceVB = nullptr;
    int g_DrawCalls = 0;            // Juice's draw calls in the last main pass (F1)

    float Rand(float a, float b)
    {
        return std::uniform_real_distribution<float>(a, b)(g_Rng);
    }

    void Rgb(uint32_t rgb, float& r, float& g, float& b)
    {
        r = ((rgb >> 16) & 0xFF) / 255.0f;
        g = ((rgb >> 8) & 0xFF) / 255.0f;
        b = (rgb & 0xFF) / 255.0f;
    }

    uint32_t Lighten(uint32_t rgb)
    {
        float r, g, b;
        Rgb(rgb, r, g, b);
        auto up = [](float c) { return (uint32_t)(std::min(1.0f, c * 0.5f + 0.5f) * 255.0f); };
        return (up(r) << 16) | (up(g) << 8) | up(b);
    }

    // Unit cube (-0.5..0.5), all 6 faces, clockwise triangles (front faces)
    void AddFace(std::vector<VERTEX_3D>& out, XMFLOAT3 n, XMFLOAT3 r, XMFLOAT3 u)
    {
        auto P = [&](float sr, float su)
            {
                return XMFLOAT3(n.x * 0.5f + r.x * sr + u.x * su, n.y * 0.5f + r.y * sr + u.y * su,
                    n.z * 0.5f + r.z * sr + u.z * su);
            };
        const XMFLOAT4 white(1, 1, 1, 1);
        const VERTEX_3D tl = { P(-0.5f, 0.5f), n, white, XMFLOAT2(0, 0) };
        const VERTEX_3D tr = { P(0.5f, 0.5f), n, white, XMFLOAT2(1, 0) };
        const VERTEX_3D bl = { P(-0.5f, -0.5f), n, white, XMFLOAT2(0, 1) };
        const VERTEX_3D br = { P(0.5f, -0.5f), n, white, XMFLOAT2(1, 1) };
        out.push_back(tl); out.push_back(tr); out.push_back(bl);
        out.push_back(tr); out.push_back(br); out.push_back(bl);
    }

    template<typename T>
    void SafeRelease(T*& p)
    {
        if (p) { p->Release(); p = nullptr; }
    }

    bool InstancingOn()
    {
        return g_Settings.instancing && g_InstancedVS && g_InstancedLayout && g_InstanceVB;
    }

    // instancedVS with its two-buffer input layout (Renderer::CreateVertexShader only knows VERTEX_3D)
    void CreateInstancing()
    {
        FILE* file = nullptr;
        if (fopen_s(&file, "shader\\instancedVS.cso", "rb") != 0 || !file)
        {
            OutputDebugStringA("shader\\instancedVS.cso not found: instancing off\n");
            return;
        }
        fseek(file, 0, SEEK_END);
        const long size = ftell(file);
        fseek(file, 0, SEEK_SET);
        std::vector<char> code(size > 0 ? (size_t)size : 0);
        const bool ok = size > 0 && fread(code.data(), 1, code.size(), file) == code.size();
        fclose(file);
        if (!ok)
            return;
        ID3D11Device* device = Renderer::GetDevice();
        device->CreateVertexShader(code.data(), code.size(), nullptr, &g_InstancedVS);
        const D3D11_INPUT_ELEMENT_DESC layout[] =
        {
            { "POSITION",  0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 0,      D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "NORMAL",    0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 4 * 3,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "COLOR",     0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 4 * 6,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD",  0, DXGI_FORMAT_R32G32_FLOAT,       0, 4 * 10, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "INSTWORLD", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0,      D3D11_INPUT_PER_INSTANCE_DATA, 1 },
            { "INSTWORLD", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16,     D3D11_INPUT_PER_INSTANCE_DATA, 1 },
            { "INSTWORLD", 2, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 32,     D3D11_INPUT_PER_INSTANCE_DATA, 1 },
            { "INSTWORLD", 3, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 48,     D3D11_INPUT_PER_INSTANCE_DATA, 1 },
            { "INSTCOLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 64,     D3D11_INPUT_PER_INSTANCE_DATA, 1 },
        };
        device->CreateInputLayout(layout, ARRAYSIZE(layout), code.data(), code.size(), &g_InstancedLayout);

        D3D11_BUFFER_DESC bd{};
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.ByteWidth = sizeof(Instance) * kMaxInstances;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        device->CreateBuffer(&bd, nullptr, &g_InstanceVB);
    }

    // Start a batch of copies of mesh (vertices each); binds the instanced shader and both buffers.
    // The pixel shader, material, texture and blend state are the caller's.
    void BeginBatch(ID3D11Buffer* mesh, UINT vertices)
    {
        ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
        ctx->IASetInputLayout(g_InstancedLayout);
        ctx->VSSetShader(g_InstancedVS, NULL, 0);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ID3D11Buffer* buffers[2] = { mesh, g_InstanceVB };
        UINT strides[2] = { sizeof(VERTEX_3D), sizeof(Instance) };
        UINT offsets[2] = { 0, 0 };
        ctx->IASetVertexBuffers(0, 2, buffers, strides, offsets);
        g_BatchCount = 0;
        g_BatchVertices = vertices;
    }

    // Draw what is queued (call before changing blend state or texture, and at the end)
    void FlushBatch(bool countIt = true)
    {
        if (g_BatchCount == 0)
            return;
        ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
        D3D11_MAPPED_SUBRESOURCE mapped;
        if (SUCCEEDED(ctx->Map(g_InstanceVB, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
        {
            memcpy(mapped.pData, g_Batch, sizeof(Instance) * g_BatchCount);
            ctx->Unmap(g_InstanceVB, 0);
            ctx->DrawInstanced(g_BatchVertices, (UINT)g_BatchCount, 0, 0);
            if (countIt)
                g_DrawCalls++;
        }
        g_BatchCount = 0;
    }

    void AddInstance(const XMMATRIX& world, float r, float g, float b, float a, bool countIt = true)
    {
        if (g_BatchCount >= kMaxInstances)
            FlushBatch(countIt);
        Instance& i = g_Batch[g_BatchCount++];
        XMStoreFloat4x4(&i.world, world);
        i.color = XMFLOAT4(r, g, b, a);
    }

    // Leave slot 1 empty again so nothing else draws with a stale instance buffer bound
    void EndBatch()
    {
        ID3D11Buffer* none = nullptr;
        UINT zero = 0;
        Renderer::GetDeviceContext()->IASetVertexBuffers(1, 1, &none, &zero, &zero);
    }

    void DrawParticles(bool shadowPass)
    {
        if (g_ParticleCount == 0 || !g_CubeVB)
            return;
        ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();

        if (InstancingOn())
        {
            // P6: every visible chunk in one batch (the colour rides along per instance)
            MATERIAL material{};
            material.Ambient = XMFLOAT4(1, 1, 1, 1);
            material.Diffuse = XMFLOAT4(1, 1, 1, 1);
            material.TextureEnable = FALSE;
            if (!shadowPass)
                Renderer::SetMaterial(material);
            ctx->PSSetShader(shadowPass ? nullptr : g_PS, NULL, 0);
            BeginBatch(g_CubeVB, 36);
            for (int i = 0; i < g_ParticleCount; i++)
            {
                const Particle& p = g_Particles[i];
                const float size = g_Settings.debrisSize * std::min(1.0f, p.life / 0.3f);
                if (!Culling::SphereVisible(p.x, p.y, p.z, size))
                    continue;
                AddInstance(XMMatrixScaling(size, size, size) *
                    XMMatrixRotationRollPitchYaw(p.angle, p.angle * 0.7f, 0.0f) *
                    XMMatrixTranslation(p.x, p.y, p.z), p.r, p.g, p.b, 1.0f, !shadowPass);
            }
            FlushBatch(!shadowPass);
            EndBatch();
            return;
        }

        ctx->IASetInputLayout(g_Layout);
        ctx->VSSetShader(g_VS, NULL, 0);
        ctx->PSSetShader(shadowPass ? nullptr : g_PS, NULL, 0);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        UINT stride = sizeof(VERTEX_3D), offset = 0;
        ctx->IASetVertexBuffers(0, 1, &g_CubeVB, &stride, &offset);

        MATERIAL material{};
        material.Ambient = XMFLOAT4(1, 1, 1, 1);
        material.TextureEnable = FALSE;
        for (int i = 0; i < g_ParticleCount; i++)
        {
            const Particle& p = g_Particles[i];
            const float size = g_Settings.debrisSize * std::min(1.0f, p.life / 0.3f);   // shrink away at the end
            if (!Culling::SphereVisible(p.x, p.y, p.z, size))
                continue;                   // frustum culling (main pass and every shadow camera)
            if (!shadowPass)
            {
                material.Diffuse = XMFLOAT4(p.r, p.g, p.b, 1.0f);
                Renderer::SetMaterial(material);
            }
            Renderer::SetWorldMatrix(XMMatrixScaling(size, size, size) *
                XMMatrixRotationRollPitchYaw(p.angle, p.angle * 0.7f, 0.0f) *
                XMMatrixTranslation(p.x, p.y, p.z));
            ctx->Draw(36, 0);
            if (!shadowPass)
                g_DrawCalls++;
        }
    }

    // Two triangles on both sides (the effects are seen from either side, so no culling issues)
    void AddDoubleQuad(VERTEX_3D* v, int& n, const VERTEX_3D& a, const VERTEX_3D& b, const VERTEX_3D& c, const VERTEX_3D& d)
    {
        // a-b on one edge, c-d on the other (a next to c, b next to d)
        v[n++] = a; v[n++] = b; v[n++] = c;
        v[n++] = b; v[n++] = d; v[n++] = c;
        v[n++] = a; v[n++] = c; v[n++] = b;
        v[n++] = b; v[n++] = c; v[n++] = d;
    }

    // P2: slash arcs and impact sparks, additive, unlit, over everything near them (no depth
    // test: they last a fifth of a second and are always at the fight)
    void DrawEffects()
    {
        if ((g_SparkCount == 0 && g_SlashCount == 0) || !g_UnlitVS || !g_SlashVB || !g_QuadVB)
            return;
        Camera* camera = Manager::GetGameObj<Camera>();
        if (!camera)
            return;
        ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
        ctx->IASetInputLayout(g_UnlitLayout);
        ctx->VSSetShader(g_UnlitVS, NULL, 0);
        ctx->PSSetShader(g_UnlitPS, NULL, 0);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        Renderer::SetAddBlendEnable(true);
        Renderer::SetDepthEnable(false);
        UINT stride = sizeof(VERTEX_3D), offset = 0;
        MATERIAL material{};
        material.Ambient = XMFLOAT4(1, 1, 1, 1);

        // Slash arcs: a crescent whose head sweeps from one side of the swing to the other,
        // brightest at the head, fading along the tail, then fading out as a whole
        material.TextureEnable = FALSE;
        material.Diffuse = XMFLOAT4(1, 1, 1, g_Settings.slashAlpha);
        Renderer::SetMaterial(material);
        Renderer::SetWorldMatrix(XMMatrixIdentity());
        ctx->IASetVertexBuffers(0, 1, &g_SlashVB, &stride, &offset);
        const XMFLOAT3 up(0, 1, 0);
        // VFX swing: the band is textured with two streaks, a soft glow and a wispy bright edge
        // line along the outside (u runs tail -> head, v from the outer edge inward)
        const bool textured = VfxOn(VfxTrailSoft) && VfxOn(VfxTrailWisp);
        for (int i = 0; i < g_SlashCount; i++)
        {
            const SlashArc& s = g_Slashes[i];
            const float p = std::min(1.0f, s.t / kSlashSweep);                     // how far the head got
            const float fade = s.t < kSlashSweep ? 1.0f : std::max(0.0f, 1.0f - (s.t - kSlashSweep) / (kSlashLife - kSlashSweep));
            if (p <= 0.0f || fade <= 0.0f)
                continue;
            const float a0 = s.angle - s.dir * s.arc * 0.5f;
            const float outer = s.reach * (s.big ? 1.1f : 1.0f);
            const float y = 0.5f;
            // VFX: an afterimage first (a fainter copy, a little inside and behind the swing),
            // then the swing itself
            for (int layer = textured ? 0 : 1; layer < 2; layer++)
            {
            const bool ghost = layer == 0;
            const float pl = ghost ? std::max(0.0f, std::min(1.0f, (s.t - 0.03f) / kSlashSweep)) : p;
            const float rl = ghost ? outer * 0.9f : outer;
            if (pl <= 0.0f)
                continue;
            D3D11_MAPPED_SUBRESOURCE mapped;
            if (FAILED(ctx->Map(g_SlashVB, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
                continue;
            VERTEX_3D* v = (VERTEX_3D*)mapped.pData;
            int n = 0;
            auto edge = [&](float k, VERTEX_3D& o, VERTEX_3D& in)
                {
                    // k: 0 = tail (start of the swing) .. 1 = head
                    const float a = a0 + s.dir * s.arc * pl * k;
                    const float alpha = powf(k, 1.5f) * fade * (ghost ? 0.35f : 1.0f);
                    const float outer = rl;
                    float width = (s.big ? 0.55f : 0.42f) * outer * (0.35f + 0.65f * k);  // thin tail
                    if (textured)
                        width *= 1.3f;                  // the texture fades the inner edge itself
                    const float ca = cosf(a), sa = sinf(a);
                    const XMFLOAT4 color(s.r, s.g, s.b, alpha);
                    // u: from the streak's faded left end to its bright middle, so the head is brightest
                    const float u = 0.1f + 0.4f * k;
                    o = { XMFLOAT3(s.x + ca * outer, y, s.z + sa * outer), up, color, XMFLOAT2(u, 0.5f) };
                    in = { XMFLOAT3(s.x + ca * (outer - width), y, s.z + sa * (outer - width)), up,
                           XMFLOAT4(s.r, s.g, s.b, alpha * (textured ? 0.8f : 0.25f)), XMFLOAT2(u, 0.98f) };
                };
            VERTEX_3D o0, i0, o1, i1;
            edge(0.0f, o0, i0);
            for (int k = 1; k <= kSlashSegments; k++)
            {
                edge((float)k / kSlashSegments, o1, i1);
                AddDoubleQuad(v, n, o0, o1, i0, i1);
                o0 = o1; i0 = i1;
            }
            ctx->Unmap(g_SlashVB, 0);
            if (textured && ghost)
            {
                material.TextureEnable = TRUE;
                material.Diffuse = XMFLOAT4(1.4f, 1.4f, 1.4f, g_Settings.slashAlpha);
                Renderer::SetMaterial(material);
                ctx->PSSetShaderResources(0, 1, &g_VfxTex[VfxTrailSoft]);
                ctx->Draw(n, 0);
                material.TextureEnable = FALSE;
                continue;
            }
            if (textured)
            {
                const float glow = s.big ? 2.2f : 1.8f, edgeLine = s.big ? 3.6f : 3.0f;   // above 1: blooms
                material.TextureEnable = TRUE;
                material.Diffuse = XMFLOAT4(glow, glow, glow, g_Settings.slashAlpha);
                Renderer::SetMaterial(material);
                ctx->PSSetShaderResources(0, 1, &g_VfxTex[VfxTrailSoft]);
                ctx->Draw(n, 0);
                material.Diffuse = XMFLOAT4(edgeLine, edgeLine, edgeLine, g_Settings.slashAlpha);
                Renderer::SetMaterial(material);
                ctx->PSSetShaderResources(0, 1, &g_VfxTex[VfxTrailWisp]);
                ctx->Draw(n, 0);
                material.TextureEnable = FALSE;
                material.Diffuse = XMFLOAT4(1, 1, 1, g_Settings.slashAlpha);
                Renderer::SetMaterial(material);
            }
            else
                ctx->Draw(n, 0);
            }
        }

        // Sparks: a star that pops open and fades, facing the camera
        if (g_SparkCount > 0 && g_SparkTexture)
        {
            XMMATRIX invView = XMMatrixInverse(nullptr, camera->GetViewMatrix());
            invView.r[3] = XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f);
            material.TextureEnable = TRUE;
            ctx->PSSetShaderResources(0, 1, &g_SparkTexture);
            ctx->IASetVertexBuffers(0, 1, &g_QuadVB, &stride, &offset);
            for (int i = 0; i < g_SparkCount; i++)
            {
                const Spark& sp = g_Sparks[i];
                const float k = 1.0f - sp.life / kSparkLife;       // 0 -> 1 over its life
                float scale = sp.size * (0.55f + 0.6f * sqrtf(k));
                float boost = 1.0f;
                if (VfxOn(sp.tex))
                {
                    // VFX star: drawn a bit bigger (its rays reach the corners), brighter (its
                    // alpha is soft), and it turns a little as it fades
                    ctx->PSSetShaderResources(0, 1, &g_VfxTex[sp.tex]);
                    scale *= 1.35f;
                    boost = kVfxBoost;
                }
                else
                    ctx->PSSetShaderResources(0, 1, &g_SparkTexture);
                material.Diffuse = XMFLOAT4(sp.r * boost, sp.g * boost, sp.b * boost, 1.0f - k * k);
                Renderer::SetMaterial(material);
                Renderer::SetWorldMatrix(XMMatrixScaling(scale, scale, 1.0f) * XMMatrixRotationZ(sp.angle + k * 0.6f) *
                    invView * XMMatrixTranslation(sp.x, sp.y, sp.z));
                ctx->Draw(12, 0);
            }
        }

        Renderer::SetDepthEnable(true);
        Renderer::SetAddBlendEnable(false);
    }

    // ---- P5b helpers

    ID3D11ShaderResourceView* MakeTexture(const std::vector<uint32_t>& pixels, int size)
    {
        D3D11_TEXTURE2D_DESC td{};
        td.Width = td.Height = size;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_IMMUTABLE;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA init{};
        init.pSysMem = pixels.data();
        init.SysMemPitch = size * 4;
        ID3D11Texture2D* texture = nullptr;
        ID3D11ShaderResourceView* srv = nullptr;
        Renderer::GetDevice()->CreateTexture2D(&td, &init, &texture);
        if (texture)
        {
            Renderer::GetDevice()->CreateShaderResourceView(texture, nullptr, &srv);
            texture->Release();
        }
        return srv;
    }

    uint32_t Pack(float r, float g, float b, float a)
    {
        auto c = [](float v) { return (uint32_t)(std::min(1.0f, std::max(0.0f, v)) * 255.0f + 0.5f); };
        return (c(a) << 24) | (c(b) << 16) | (c(g) << 8) | c(r);      // R8G8B8A8: r in the low byte
    }

    void CreateSoftTextures()
    {
        const int size = 64;
        std::vector<uint32_t> pixels(size * size);

        // Soft dot: a gaussian that reaches zero at the edge
        for (int y = 0; y < size; y++)
            for (int x = 0; x < size; x++)
            {
                const float dx = (x + 0.5f) / (size * 0.5f) - 1.0f, dy = (y + 0.5f) / (size * 0.5f) - 1.0f;
                const float d2 = dx * dx + dy * dy;
                const float a = expf(-d2 * 4.0f) * std::max(0.0f, 1.0f - d2);
                pixels[y * size + x] = Pack(1.0f, 1.0f, 1.0f, a);
            }
        g_SoftTexture = MakeTexture(pixels, size);
    }

    // ---- VFX textures and sprites

    ID3D11ShaderResourceView* LoadVfxTexture(const wchar_t* path)
    {
        TexMetadata metadata;
        ScratchImage image;
        if (FAILED(LoadFromWICFile(path, WIC_FLAGS_NONE, &metadata, image)))
        {
            OutputDebugStringW(path);
            OutputDebugStringW(L" not found: that effect uses its built-in look\n");
            return nullptr;
        }
        // 512 px drawn much smaller: mipmaps keep it from shimmering
        ScratchImage mips;
        const bool hasMips = SUCCEEDED(GenerateMipMaps(image.GetImages(), image.GetImageCount(),
            image.GetMetadata(), TEX_FILTER_DEFAULT, 0, mips));
        const ScratchImage& use = hasMips ? mips : image;
        ID3D11ShaderResourceView* srv = nullptr;
        CreateShaderResourceView(Renderer::GetDevice(), use.GetImages(), use.GetImageCount(), use.GetMetadata(), &srv);
        return srv;
    }

    VfxSprite& NewSprite(int tex, bool additive, float x, float y, float z, float size0, float size1, float life,
                         uint32_t rgb, float alpha)
    {
        const int slot = g_SpriteCount < kMaxSprites ? g_SpriteCount++ : (int)Rand(0.0f, kMaxSprites - 0.01f);
        VfxSprite& s = g_Sprites[slot];
        s.x = x; s.y = y; s.z = z;
        s.vx = s.vy = s.vz = 0.0f;
        s.maxLife = s.life = life;
        s.delay = 0.0f;
        s.size0 = size0; s.size1 = size1; s.stretch = 1.0f;
        s.angle = Rand(0.0f, 6.283f); s.spin = 0.0f;
        Rgb(rgb, s.r, s.g, s.b);
        s.a = alpha;
        s.drag = 0.0f;
        s.tex = tex;
        s.additive = additive;
        s.flat = s.lit = s.base = s.cools = false;
        s.fadeIn = additive ? 0.0f : 0.06f;     // flashes are full at once; smoke and dirt ease in
        return s;
    }

    uint32_t ToRgb(float r, float g, float b)
    {
        auto c = [](float v) { return (uint32_t)(std::min(1.0f, std::max(0.0f, v)) * 255.0f); };
        return (c(r) << 16) | (c(g) << 8) | c(b);
    }

    // Small twinkles that drift off (blade tip, crystals, level-up, healing)
    void Glints(float x, float y, float z, uint32_t rgb, int count, float speed, float rise, float life)
    {
        if (!VfxOn(VfxGlint))
            return;
        for (int k = 0; k < count; k++)
        {
            VfxSprite& g = NewSprite(VfxGlint, true, x + Rand(-0.08f, 0.08f), y + Rand(-0.08f, 0.08f),
                z + Rand(-0.08f, 0.08f), Rand(0.16f, 0.26f), 0.04f, life * Rand(0.7f, 1.3f), rgb, 1.0f);
            g.vx = Rand(-1.0f, 1.0f) * speed;
            g.vz = Rand(-1.0f, 1.0f) * speed;
            g.vy = rise + Rand(-0.3f, 0.3f) * speed;
            g.drag = 2.5f;
            g.spin = Rand(-4.0f, 4.0f);
        }
    }

    // A weapon hit: glow, claw scratch, streaks bursting out, a ring on crits, and a touch of
    // the element (fire puff, lightning, frost crystal, venom cloud, rock burst)
    void ImpactSprites(float x, float y, float z, uint32_t rgb, bool big, Elem elem)
    {
        const uint32_t light = Lighten(rgb);
        if (VfxOn(VfxGlow))
            NewSprite(VfxGlow, true, x, y, z, 0.3f, big ? 1.3f : 0.9f, 0.16f, rgb, 0.9f);
        if (VfxOn(VfxScratch))
        {
            VfxSprite& sc = NewSprite(VfxScratch, true, x, y, z, big ? 0.7f : 0.5f, big ? 0.95f : 0.7f, 0.18f, light, 1.0f);
            sc.angle = Rand(-0.6f, 0.6f);
        }
        if (VfxOn(VfxStreak))
        {
            const int n = big ? 9 : 5;
            for (int k = 0; k < n; k++)
            {
                VfxSprite& st = NewSprite(VfxStreak, true, x, y, z, 0.08f, big ? 0.32f : 0.24f, Rand(0.1f, 0.18f), light, 1.0f);
                st.angle = k * 6.283f / n + Rand(-0.35f, 0.35f);
                st.stretch = 4.0f;
                st.base = true;
            }
        }
        if (big && VfxOn(VfxHitRing))
            NewSprite(VfxHitRing, true, x, y, z, 0.3f, 1.5f, 0.22f, rgb, 0.8f);

        switch (elem)
        {
        case Elem::Fire:
            for (int k = 0; k < 2 && VfxOn(VfxFire1); k++)
            {
                VfxSprite& f = NewSprite(k ? VfxFire2 : VfxFire1, true, x, y, z, 0.3f, 0.8f, 0.3f, 0xffb050, 0.9f);
                f.vy = 0.8f;
                f.spin = Rand(-3.0f, 3.0f);
                f.cools = true;
            }
            break;
        case Elem::Shock:
            for (int k = 0; k < 2 && VfxOn(VfxBolt1); k++)
                NewSprite(k ? VfxBolt2 : VfxBolt1, true, x, y, z, 0.6f, 0.85f, 0.12f, light, 1.0f);
            break;
        case Elem::Frost:
            if (VfxOn(VfxCrystal))
                NewSprite(VfxCrystal, true, x, y, z, 0.4f, 0.75f, 0.3f, light, 1.0f);
            Glints(x, y, z, light, 4, 1.2f, -0.2f, 0.4f);
            break;
        case Elem::Venom:
            if (VfxOn(VfxSmoke3))
            {
                VfxSprite& v = NewSprite(VfxSmoke3, false, x, y, z, 0.4f, 1.0f, 0.7f, rgb, 0.7f);
                v.vy = 0.3f;
                v.spin = Rand(-1.0f, 1.0f);
                v.lit = true;
            }
            break;
        case Elem::Earth:
            if (VfxOn(VfxDirtSmall))
            {
                VfxSprite& d = NewSprite(VfxDirtSmall, false, x, y, z, 0.4f, 1.0f, 0.4f, 0x7a6450, 0.9f);
                d.lit = true;
            }
            break;
        default:
            break;
        }
    }

    // The textured explosion: flash, fireball, flame tongues, floor shockwave, dirt spray, smoke
    void ExplosionSprites(float x, float z, float radius)
    {
        // Flash: a bright burst that opens fast
        NewSprite(VfxLight, true, x, 0.6f, z, 1.0f, 3.2f, 0.2f, 0xfff0d0, 1.0f);
        // Fireball: overlapping fire sprites that swell, turn and cool from yellow to red
        for (int k = 0; k < 4; k++)
        {
            VfxSprite& s = NewSprite(k & 1 ? VfxFire2 : VfxFire1, true, x + Rand(-0.15f, 0.15f), 0.6f + Rand(0.0f, 0.2f),
                z + Rand(-0.15f, 0.15f), 0.8f, 2.0f + Rand(0.0f, 0.5f), Rand(0.32f, 0.45f), 0xffb050, 1.0f);
            s.spin = Rand(-2.5f, 2.5f);
            s.vy = 0.8f;
            s.drag = 2.0f;
            s.cools = true;
        }
        // Flame tongues bursting outward around the screen
        const int tongues = 7;
        for (int k = 0; k < tongues; k++)
        {
            VfxSprite& s = NewSprite(k & 1 ? VfxFlame2 : VfxFlame1, true, x, 0.6f, z, 0.35f, 1.0f + Rand(0.0f, 0.4f),
                Rand(0.18f, 0.26f), 0xffc060, 0.9f);
            s.angle = k * 6.283f / tongues + Rand(-0.3f, 0.3f);
            s.stretch = 1.8f;
            s.base = true;
            s.cools = true;
        }
        // Shockwave ring flat on the floor, out to the blast radius
        VfxSprite& ring = NewSprite(VfxRing, true, x, 0.05f, z, 0.4f, radius * 2.2f, 0.32f, 0xffd8a0, 0.8f);
        ring.flat = true;
        // Rock and dirt thrown out
        VfxSprite& dirt = NewSprite(VfxDirt, false, x, 0.5f, z, 0.8f, 2.4f, 0.5f, 0x6e5a48, 0.95f);
        dirt.lit = true;
        // Smoke: appears as the fire dies, rises, spreads, turns slowly and hangs
        for (int k = 0; k < 7; k++)
        {
            const float a = Rand(0.0f, 6.283f), d = Rand(0.1f, 0.5f);
            VfxSprite& s = NewSprite(VfxSmoke1 + k % 4, false, x + cosf(a) * d, 0.8f, z + sinf(a) * d,
                0.7f, 2.0f + Rand(0.0f, 0.8f), Rand(1.4f, 2.2f), 0x3a3634, 0.8f);
            s.delay = Rand(0.05f, 0.18f);
            s.vx = cosf(a) * Rand(0.4f, 1.0f);
            s.vz = sinf(a) * Rand(0.4f, 1.0f);
            s.vy = Rand(0.5f, 1.0f);
            s.drag = 1.2f;
            s.spin = Rand(-0.6f, 0.6f);
            s.lit = true;
        }
    }

    void UpdateSprites(float dt)
    {
        for (int i = 0; i < g_SpriteCount;)
        {
            VfxSprite& s = g_Sprites[i];
            if (s.delay > 0.0f)
            {
                s.delay -= dt;
                i++;
                continue;
            }
            s.life -= dt;
            if (s.life <= 0.0f)
            {
                g_Sprites[i] = g_Sprites[--g_SpriteCount];
                continue;
            }
            const float keep = expf(-s.drag * dt);
            s.vx *= keep; s.vz *= keep;
            if (!s.lit)
                s.vy *= keep;                   // smoke keeps rising
            s.x += s.vx * dt; s.y += s.vy * dt; s.z += s.vz * dt;
            s.angle += s.spin * dt;
            i++;
        }
    }

    SoftMote& NewMote()
    {
        const int slot = g_MoteCount < kMaxMotes ? g_MoteCount++ : (int)Rand(0.0f, kMaxMotes - 0.01f);
        return g_Motes[slot];
    }

    // How much lamp light reaches a point: dust and specks are not lit by the shader, so they
    // dim on the CPU (full brightness in the town's daylight)
    float LampLightAt(float x, float y, float z)
    {
        if (Lighting::IsTown())
            return 1.0f;
        float lx, ly, lz, radius;
        if (!Lighting::GetLamp(lx, ly, lz, radius) || radius <= 0.0f)
            return 0.15f;
        const float dx = x - lx, dy = y - ly, dz = z - lz;
        const float f = std::max(0.0f, 1.0f - sqrtf(dx * dx + dy * dy + dz * dz) / radius);
        return 0.15f + 0.85f * f * f;
    }

    void UpdateSoft(float dt)
    {
        // Motes
        for (int i = 0; i < g_MoteCount;)
        {
            SoftMote& m = g_Motes[i];
            m.life -= dt;
            if (m.life <= 0.0f)
            {
                g_Motes[i] = g_Motes[--g_MoteCount];
                continue;
            }
            switch (m.kind)
            {
            case MoteEmber:             // rise, slow down, flutter sideways
            {
                const float drag = expf(-2.2f * dt);
                m.vx *= drag; m.vz *= drag;
                m.vy = m.vy * expf(-1.2f * dt) + 0.9f * dt;
                m.x += (m.vx + sinf(g_Time * 9.0f + m.seed) * 0.35f) * dt;
                m.z += (m.vz + cosf(g_Time * 7.0f + m.seed) * 0.35f) * dt;
                m.y += m.vy * dt;
                break;
            }
            case MoteDust:              // a puff that spreads, drifts up a little and hangs
            {
                const float drag = expf(-3.5f * dt);
                m.vx *= drag; m.vy *= drag; m.vz *= drag;
                m.x += m.vx * dt; m.y += m.vy * dt; m.z += m.vz * dt;
                break;
            }
            default:
                break;
            }
            m.size += m.grow * dt;
            i++;
        }

        // Lamp specks: keep a cloud of them around the lamp, respawn the ones that drift out
        float lx = 0.0f, ly = 0.0f, lz = 0.0f, radius = 0.0f;
        const bool lamp = g_Settings.lampDust && !Lighting::IsTown() && Lighting::GetLamp(lx, ly, lz, radius);
        if (!lamp)
        {
            g_SpeckCount = 0;
            return;
        }
        const float area = std::min(radius * 0.6f, 3.5f);
        const int want = std::min(kMaxSpecks, (int)(36.0f * g_Settings.lampDustAmount));
        while (g_SpeckCount < want)
        {
            LampSpeck& s = g_Specks[g_SpeckCount++];
            s.life = 0.0f;              // spawns below
        }
        g_SpeckCount = std::max(0, std::min(g_SpeckCount, want));
        for (int i = 0; i < g_SpeckCount; i++)
        {
            LampSpeck& s = g_Specks[i];
            s.life -= dt;
            const float dx = s.x - lx, dz = s.z - lz;
            if (s.life <= 0.0f || dx * dx + dz * dz > area * area * 1.3f)
            {
                const float a = Rand(0.0f, 6.283f), d = sqrtf(Rand(0.0f, 1.0f)) * area;
                s.x = lx + cosf(a) * d;
                s.z = lz + sinf(a) * d;
                s.y = Rand(0.25f, 2.0f);
                s.phase = Rand(0.0f, 100.0f);
                s.maxLife = s.life = Rand(3.0f, 7.0f);
                continue;
            }
            s.x += sinf(g_Time * 0.5f + s.phase) * 0.12f * dt;
            s.z += cosf(g_Time * 0.43f + s.phase * 1.3f) * 0.12f * dt;
            s.y += sinf(g_Time * 0.37f + s.phase * 2.0f) * 0.06f * dt;
        }
    }

    // Soft motes and lamp specks: depth test, no depth write. Dust first (normal blending),
    // then embers, glow and specks added on top
    void DrawMotes()
    {
        if ((g_MoteCount == 0 && g_SpeckCount == 0 && g_SpriteCount == 0) || !g_SoftTexture || !g_UnlitVS || !g_QuadVB)
            return;
        Camera* camera = Manager::GetGameObj<Camera>();
        if (!camera)
            return;
        ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
        ctx->IASetInputLayout(g_UnlitLayout);
        ctx->VSSetShader(g_UnlitVS, NULL, 0);
        ctx->PSSetShader(g_UnlitPS, NULL, 0);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        UINT stride = sizeof(VERTEX_3D), offset = 0;
        ctx->IASetVertexBuffers(0, 1, &g_QuadVB, &stride, &offset);
        ctx->PSSetShaderResources(0, 1, &g_SoftTexture);
        XMMATRIX invView = XMMatrixInverse(nullptr, camera->GetViewMatrix());
        invView.r[3] = XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f);
        Renderer::SetDepthEnable(false);
        MATERIAL material{};
        material.Ambient = XMFLOAT4(1, 1, 1, 1);
        material.TextureEnable = TRUE;

        // P6: with instancing, motes are queued and drawn one batch per blend mode
        const bool instanced = InstancingOn();
        if (instanced)
        {
            material.Diffuse = XMFLOAT4(1, 1, 1, 1);
            Renderer::SetMaterial(material);
            BeginBatch(g_QuadVB, 12);
        }

        // One quad with any world matrix (batched when instancing is on)
        auto emit = [&](const XMMATRIX& world, float r, float g, float b, float a)
            {
                if (instanced)
                {
                    AddInstance(world, r, g, b, a);
                    return;
                }
                g_DrawCalls++;
                material.Diffuse = XMFLOAT4(r, g, b, a);
                Renderer::SetMaterial(material);
                Renderer::SetWorldMatrix(world);
                ctx->Draw(12, 0);
            };
        auto draw = [&](float x, float y, float z, float size, float r, float g, float b, float a)
            {
                if (a <= 0.004f || !Culling::SphereVisible(x, y, z, size))
                    return;
                emit(XMMatrixScaling(size, size, 1.0f) * invView * XMMatrixTranslation(x, y, z), r, g, b, a);
            };
        // Texture change: the batch so far is drawn with the old one first
        auto bind = [&](ID3D11ShaderResourceView* srv)
            {
                if (instanced)
                    FlushBatch();
                ctx->PSSetShaderResources(0, 1, &srv);
            };
        // VFX sprites of this blend mode, grouped by texture
        auto drawSprites = [&](bool additive)
            {
                for (int t = 0; t < VfxCount; t++)
                {
                    if (!g_VfxTex[t])
                        continue;
                    bool bound = false;
                    for (int i = 0; i < g_SpriteCount; i++)
                    {
                        const VfxSprite& sp = g_Sprites[i];
                        if (sp.tex != t || sp.additive != additive || sp.delay > 0.0f)
                            continue;
                        const float k = 1.0f - sp.life / std::max(sp.maxLife, 0.001f);     // 0 -> 1
                        const float ease = 1.0f - (1.0f - k) * (1.0f - k);
                        const float size = sp.size0 + (sp.size1 - sp.size0) * ease;
                        if (!Culling::SphereVisible(sp.x, sp.y, sp.z, size * std::max(1.0f, sp.stretch)))
                            continue;
                        const float fadeIn = sp.fadeIn > 0.0f ? std::min(1.0f, (sp.maxLife - sp.life) / sp.fadeIn) : 1.0f;
                        float a = sp.a * fadeIn * (additive ? (1.0f - k) * (1.0f - k) : (1.0f - k));
                        if (a <= 0.004f)
                            continue;
                        float r = sp.r, g = sp.g, b = sp.b;
                        if (sp.cools)
                        {
                            g *= 1.0f - 0.55f * k;
                            b *= 1.0f - 0.9f * k;
                        }
                        if (sp.lit)
                        {
                            const float light = std::max(0.35f, LampLightAt(sp.x, sp.y, sp.z));
                            r *= light; g *= light; b *= light;
                        }
                        if (additive)
                        {
                            r *= kVfxBoost; g *= kVfxBoost; b *= kVfxBoost;
                        }
                        else
                            a = std::min(1.0f, a * 1.6f);       // the textures' alpha peaks near 0.56
                        if (!bound)
                        {
                            bind(g_VfxTex[t]);
                            bound = true;
                        }
                        XMMATRIX world;
                        if (sp.flat)
                            world = XMMatrixScaling(size, size, 1.0f) * XMMatrixRotationZ(sp.angle) *
                                XMMatrixRotationX(XM_PIDIV2) * XMMatrixTranslation(sp.x, sp.y, sp.z);
                        else
                            world = XMMatrixScaling(size * sp.stretch, size, 1.0f) *
                                XMMatrixTranslation(sp.base ? size * sp.stretch * 0.5f : 0.0f, 0.0f, 0.0f) *
                                XMMatrixRotationZ(sp.angle) * invView * XMMatrixTranslation(sp.x, sp.y, sp.z);
                        emit(world, r, g, b, a);
                    }
                }
            };

        for (int pass = 0; pass < 2; pass++)
        {
            if (instanced)
                FlushBatch();               // the dust batch goes out with normal blending
            Renderer::SetAddBlendEnable(pass == 1);
            ctx->PSSetShaderResources(0, 1, &g_SoftTexture);
            for (int i = 0; i < g_MoteCount; i++)
            {
                const SoftMote& m = g_Motes[i];
                const float k = 1.0f - m.life / std::max(m.maxLife, 0.001f);      // 0 -> 1 over its life
                if (m.kind == MoteDust)
                {
                    if (pass != 0)
                        continue;
                    const float light = LampLightAt(m.x, m.y, m.z);
                    const float a = 0.45f * std::min(1.0f, k * 8.0f) * (1.0f - k) * (1.0f - k);
                    draw(m.x, m.y, m.z, m.size, m.r * light, m.g * light, m.b * light, a);
                }
                else
                {
                    if (pass != 1)
                        continue;
                    if (m.kind == MoteEmber)
                    {
                        // bright and hot at first, cooling toward red, flickering
                        const float flicker = 0.75f + 0.25f * sinf(g_Time * 31.0f + m.seed * 5.0f);
                        const float heat = 1.8f * (1.0f - k * 0.6f);
                        draw(m.x, m.y, m.z, m.size * (1.0f - 0.5f * k), m.r * heat, m.g * heat * (1.0f - 0.6f * k),
                            m.b * heat * (1.0f - k), (1.0f - k * k) * flicker);
                    }
                    else                // glow: a big soft flash that opens and fades fast
                        draw(m.x, m.y, m.z, m.size, m.r * 1.5f, m.g * 1.5f, m.b * 1.5f, (1.0f - k) * (1.0f - k));
                }
            }
            drawSprites(pass == 1);         // VFX: smoke and dirt, then fire, flash, tongues, ring
        }
        bind(g_SoftTexture);

        // Lamp specks: tiny, twinkling, brighter close to the lamp
        float lx, ly, lz, radius;
        if (g_SpeckCount > 0 && Lighting::GetLamp(lx, ly, lz, radius))
        {
            for (int i = 0; i < g_SpeckCount; i++)
            {
                const LampSpeck& s = g_Specks[i];
                const float dx = s.x - lx, dy = s.y - ly, dz = s.z - lz;
                float f = std::max(0.0f, 1.0f - sqrtf(dx * dx + dy * dy + dz * dz) / std::max(radius, 0.01f));
                f *= f;
                const float envelope = std::min(1.0f, std::min(s.life, s.maxLife - s.life));   // 1 s fade in and out
                const float twinkle = 0.6f + 0.4f * sinf(g_Time * 3.0f + s.phase);
                draw(s.x, s.y, s.z, 0.05f, 1.0f, 0.85f, 0.62f, f * envelope * twinkle * 0.9f);
            }
        }
        if (instanced)
        {
            FlushBatch();                   // embers, glow and specks: additive
            EndBatch();
        }

        Renderer::SetAddBlendEnable(false);
        Renderer::SetDepthEnable(true);
    }
}

// ---------------------------------------------------------------- static API

Juice::Settings& Juice::GetSettings() { return g_Settings; }
int Juice::ParticleCount() { return g_ParticleCount; }
int Juice::MoteCount() { return g_MoteCount + g_SpeckCount; }
int Juice::DrawCalls() { return g_DrawCalls; }
bool Juice::InstancingReady() { return g_InstancedVS && g_InstancedLayout && g_InstanceVB; }
int Juice::VfxTexturesLoaded()
{
    int n = 0;
    for (auto* t : g_VfxTex)
        n += t ? 1 : 0;
    return n;
}

void Juice::HitStop(float seconds)
{
    if (!g_Instance || !g_Settings.hitStop)
        return;
    const float s = std::min(0.12f, seconds) * g_Settings.hitStopStrength;
    HitStopTimer() = std::max(HitStopTimer(), s);
}

void Juice::Shake(float amount)
{
    if (!g_Instance || !g_Settings.shake)
        return;
    Camera* camera = Manager::GetGameObj<Camera>();
    if (camera)
    {
        const float a = amount * g_Settings.shakeStrength * g_Settings.optionShake;   // C9: Options shake
        camera->AddShake(a);
    }
}

void Juice::Kick(float dirX, float dirZ, float amount)
{
    if (!g_Instance || !g_Settings.kick)
        return;
    Camera* camera = Manager::GetGameObj<Camera>();
    if (camera)
        camera->Kick(dirX, dirZ, amount * g_Settings.kickStrength * g_Settings.optionShake);   // Options shake covers it too
}

void Juice::Spark(float x, float y, float z, uint32_t rgb, float size)
{
    if (!g_Instance || !g_Settings.sparks)
        return;
    int slot = g_SparkCount < kMaxSparks ? g_SparkCount++ : (int)Rand(0.0f, kMaxSparks - 0.01f);
    ::Spark& s = g_Sparks[slot];
    s.x = x; s.y = y; s.z = z;
    s.size = 0.55f * size * g_Settings.sparkSize;
    s.life = kSparkLife;
    s.angle = Rand(0.0f, 1.57f);
    s.tex = VfxStar1 + (int)Rand(0.0f, 3.99f);     // one of the four VFX stars
    Rgb(rgb, s.r, s.g, s.b);
}

void Juice::Slash(float x, float z, float angle, float reach, float arc, uint32_t rgb, float dir, bool big)
{
    if (!g_Instance || !g_Settings.slash)
        return;
    int slot = g_SlashCount < kMaxSlashes ? g_SlashCount++ : 0;
    SlashArc& s = g_Slashes[slot];
    s.x = x; s.z = z; s.angle = angle;
    s.reach = reach; s.arc = std::max(0.4f, std::min(arc, XM_2PI)); s.dir = dir >= 0.0f ? 1.0f : -1.0f;
    s.t = 0.0f;
    s.big = big;
    Rgb(rgb, s.r, s.g, s.b);
    if (big && VfxOn(VfxRing))
    {
        // Combo finisher: a shockwave on the floor out to the swing's reach
        VfxSprite& ring = NewSprite(VfxRing, true, x, 0.05f, z, 0.4f, reach * 2.3f, 0.3f, Lighten(rgb), 0.7f);
        ring.flat = true;
    }
}

void Juice::Number(float x, float y, float z, const char* text, uint32_t rgb, bool big)
{
    if (!g_Instance || !g_Settings.numbers)
        return;
    int slot = g_NumberCount;
    if (g_NumberCount < kMaxNumbers)
        g_NumberCount++;
    else
        slot = g_NumberNext = (g_NumberNext + 1) % kMaxNumbers;     // full: reuse the oldest
    FloatingNumber& n = g_Numbers[slot];
    n.x = x; n.y = y; n.z = z;
    n.life = 1.0f;
    Rgb(rgb, n.r, n.g, n.b);
    n.big = big;
    n.drift = Rand(-0.35f, 0.35f);
    snprintf(n.text, sizeof(n.text), "%s", text);
}

void Juice::Debris(float x, float y, float z, uint32_t rgb, int count, float speed)
{
    if (!g_Instance || !g_Settings.debris)
        return;
    const int n = (int)roundf(count * g_Settings.debrisAmount);
    for (int k = 0; k < n; k++)
    {
        int slot = g_ParticleCount;
        if (g_ParticleCount < kMaxParticles)
            g_ParticleCount++;
        else
            slot = g_ParticleNext = (g_ParticleNext + 1) % kMaxParticles;
        Particle& p = g_Particles[slot];
        p.x = x; p.y = y; p.z = z;
        p.vx = Rand(-2.5f, 2.5f) * speed;
        p.vy = Rand(2.0f, 5.5f) * speed;
        p.vz = Rand(-2.5f, 2.5f) * speed;
        p.life = Rand(0.8f, 1.6f);
        p.angle = Rand(0.0f, 6.28f);
        p.spin = Rand(-12.0f, 12.0f);
        Rgb(rgb, p.r, p.g, p.b);
    }
}

// ---- P5b soft particles

void Juice::Embers(float x, float y, float z, uint32_t rgb, int count, float speed)
{
    if (!g_Instance || !g_Settings.motes)
        return;
    const int n = (int)roundf(count * g_Settings.moteAmount);
    for (int k = 0; k < n; k++)
    {
        SoftMote& m = NewMote();
        m.x = x + Rand(-0.1f, 0.1f); m.y = y; m.z = z + Rand(-0.1f, 0.1f);
        m.vx = Rand(-1.4f, 1.4f) * speed;
        m.vy = Rand(0.8f, 2.6f) * speed;
        m.vz = Rand(-1.4f, 1.4f) * speed;
        m.maxLife = m.life = Rand(0.5f, 1.2f);
        m.size = Rand(0.06f, 0.11f);
        m.grow = 0.0f;
        m.seed = Rand(0.0f, 100.0f);
        m.kind = MoteEmber;
        Rgb(rgb, m.r, m.g, m.b);
    }
}

void Juice::Dust(float x, float y, float z, uint32_t rgb, int count, float speed)
{
    if (!g_Instance || !g_Settings.motes)
        return;
    const int n = (int)roundf(count * g_Settings.moteAmount);
    for (int k = 0; k < n; k++)
    {
        SoftMote& m = NewMote();
        m.x = x + Rand(-0.15f, 0.15f); m.y = y + Rand(-0.05f, 0.1f); m.z = z + Rand(-0.15f, 0.15f);
        m.vx = Rand(-1.0f, 1.0f) * speed;
        m.vy = Rand(0.15f, 0.8f) * speed;
        m.vz = Rand(-1.0f, 1.0f) * speed;
        m.maxLife = m.life = Rand(0.8f, 1.6f);
        m.size = Rand(0.22f, 0.38f);
        m.grow = Rand(0.4f, 0.8f);
        m.seed = Rand(0.0f, 100.0f);
        m.kind = MoteDust;
        Rgb(rgb, m.r, m.g, m.b);
    }
}

void Juice::Glow(float x, float y, float z, uint32_t rgb, float size)
{
    if (!g_Instance || !g_Settings.motes)
        return;
    SoftMote& m = NewMote();
    m.x = x; m.y = y; m.z = z;
    m.vx = m.vy = m.vz = 0.0f;
    m.maxLife = m.life = 0.3f;
    m.size = 0.9f * size;
    m.grow = 2.5f * size;
    m.seed = 0.0f;
    m.kind = MoteGlow;
    Rgb(rgb, m.r, m.g, m.b);
}

void Juice::ClearAmbient()
{
    g_MoteCount = 0;
    g_SpriteCount = 0;
    g_SpeckCount = 0;
}

void Juice::BlockHit(int tileX, int tileZ, uint32_t oreRgb)
{
    const float x = tileX + 0.5f, z = tileZ + 0.5f;
    Debris(x, 0.6f, z, oreRgb, 4, 0.7f);
    Debris(x, 0.6f, z, 0x6e6b71, 3, 0.6f);         // stone chips
    Shake(0.03f);
    Spark(x, 0.6f, z, 0xffe2b0, 0.6f);
    Dust(x, 0.5f, z, 0x8a7d6e, 1, 0.5f);            // P5b: a little stone dust
    if (g_Instance && VfxOn(VfxDirtSmall))          // VFX: a puff of grit off the rock
    {
        VfxSprite& d = NewSprite(VfxDirtSmall, false, x, 0.6f, z, 0.25f, 0.65f, 0.35f, 0x7a6a5a, 0.75f);
        d.lit = true;
    }
    Sfx::Play(SfxId::Mine, 0.8f);
}

// C2: hitting ore the pickaxe cannot mine: a small shake, grey chips, and which pick is needed
void Juice::NeedPick(int tileX, int tileZ, const char* pickName)
{
    const float x = tileX + 0.5f, z = tileZ + 0.5f;
    Debris(x, 0.6f, z, 0x8a8a90, 3, 0.5f);
    Shake(0.02f);
    Sfx::Play(SfxId::Mine, 0.6f, 0.05f, 0.75f);    // dull: the pick bounces off
    if (g_Time - g_NeedPickTime < 0.9f)
        return;
    g_NeedPickTime = g_Time;
    char text[48];
    snprintf(text, sizeof(text), Tr("Need a %s"), Tr(pickName));
    Number(x, 1.1f, z, text, 0xff8a7a);
}

void Juice::BlockBreak(int tileX, int tileZ, uint32_t oreRgb, int grade)
{
    const float x = tileX + 0.5f, z = tileZ + 0.5f;
    Debris(x, 0.4f, z, oreRgb, 18 + grade * 8, 1.1f);
    Debris(x, 0.4f, z, Lighten(oreRgb), 6 + grade * 4, 1.3f);
    Debris(x, 0.4f, z, 0x5d5a5f, 10, 1.0f);
    Dust(x, 0.35f, z, 0x8a7d6e, 7 + grade * 2, 1.0f);  // P5b: a dust cloud where the block stood
    if (grade >= 2)
        Glow(x, 0.5f, z, Lighten(oreRgb), 0.8f);    // rare ore flashes as it breaks
    if (g_Instance && VfxOn(VfxDirtBurst))
    {
        // VFX: a burst of rock, a cloud of stone dust, and on rare ore a flare and twinkles
        VfxSprite& d = NewSprite(VfxDirtBurst, false, x, 0.5f, z, 0.6f, 1.7f, 0.5f, 0x6e6258, 0.9f);
        d.lit = true;
        for (int k = 0; k < 2 && VfxOn(VfxSmoke3); k++)
        {
            VfxSprite& c = NewSprite(VfxSmoke3, false, x + Rand(-0.2f, 0.2f), 0.5f, z + Rand(-0.2f, 0.2f),
                0.5f, 1.4f, Rand(0.9f, 1.3f), 0x8a8078, 0.55f);
            c.vy = 0.35f;
            c.spin = Rand(-0.8f, 0.8f);
            c.lit = true;
        }
        if (grade >= 2)
        {
            if (VfxOn(VfxCrystal))
                NewSprite(VfxCrystal, true, x, 0.6f, z, 0.5f, 1.5f, 0.3f, Lighten(oreRgb), 1.0f);
            Glints(x, 0.5f, z, Lighten(oreRgb), 4 + grade * 2, 1.4f, 0.8f, 0.7f);
        }
    }
    Shake(0.06f + grade * 0.04f);                   // rarer ore, bigger shake
    Sfx::Play(SfxId::Break, 0.9f, 0.1f, 1.0f - grade * 0.05f);    // rarer ore sounds a bit deeper
    if (grade >= 2)
        HitStop(0.04f);                             // gold and crystal feel weighty
    if (g_Instance && g_Settings.dustRing)
    {
        Projectiles* projectiles = Manager::GetGameObj<Projectiles>();
        if (projectiles)
            projectiles->AddRing(x, z, 0.9f, 0x9b8b7a, 0.35f);
    }
}

void Juice::MonsterHit(float x, float height, float z, int damage, bool crit, bool executed, bool direct,
                       uint32_t elemRgb, int weakness)
{
    char text[16];
    snprintf(text, sizeof(text), "%d%s", damage, weakness > 0 ? "!" : (weakness < 0 ? "..." : ""));
    uint32_t color = direct ? 0x9fbf5a : 0xffffff;
    if (elemRgb != 0)
        color = elemRgb;                // C6: the element's colour
    if (crit)
        color = 0xffd166;
    if (executed)
        color = 0xd58cf0;
    if (g_Settings.optionMonsterNumbers)        // C9 Options: damage numbers
        Number(x, height * 0.9f, z, text, color, crit || executed || weakness > 0);
    Debris(x, 0.5f, z, 0xd0554f, 4, 0.6f);
    if (crit || executed)
        HitStop(0.08f);
    if (!direct)                                // weapon and chain hits (not burn / poison ticks)
    {
        const uint32_t flash = (crit || executed) ? 0xffd166 : (elemRgb != 0 ? elemRgb : 0xfff1d6);
        Spark(x, std::min(height * 0.55f, 0.8f), z, flash, (crit || executed) ? 1.5f : 1.0f);
        Embers(x, std::min(height * 0.55f, 0.8f), z, flash, (crit || executed) ? 6 : 3, 0.8f);   // P5b
        if (g_Instance && g_Settings.vfxTextures)
        {
            Elem elem = Elem::None;                 // which element coloured the hit
            for (int e = 1; e < (int)Elem::Count && elemRgb != 0; e++)
                if (Elements::Color((Elem)e) == elemRgb)
                    elem = (Elem)e;
            ImpactSprites(x, std::min(height * 0.55f, 0.8f), z, flash, crit || executed, elem);
        }
        if (g_Instance && g_Settings.hitLight)
            Lighting::Flash(x, 0.8f, z, 2.2f, flash, (crit || executed) ? 2.2f : 1.4f);
        Sfx::Play((crit || executed) ? SfxId::HitCrit : SfxId::Hit, (crit || executed) ? 1.0f : 0.85f);
    }
}

void Juice::MonsterKilled(float x, float z, uint32_t gooRgb)
{
    Debris(x, 0.5f, z, gooRgb, 12, 0.9f);
    Dust(x, 0.2f, z, 0x7a6e64, 3, 0.6f);
    if (g_Instance && VfxOn(VfxGlow))
    {
        // VFX: a glow and a puff in the monster's colour as it goes
        NewSprite(VfxGlow, true, x, 0.4f, z, 0.3f, 1.3f, 0.25f, gooRgb, 0.9f);
        if (VfxOn(VfxSmoke3))
        {
            VfxSprite& c = NewSprite(VfxSmoke3, false, x, 0.4f, z, 0.5f, 1.3f, 0.8f, gooRgb, 0.6f);
            c.vy = 0.4f;
            c.spin = Rand(-1.0f, 1.0f);
            c.lit = true;
        }
    }
    HitStop(0.08f);
    Sfx::Play(SfxId::Kill, 0.9f);
}

void Juice::PlayerHurt(float x, float z, int damage)
{
    char text[16];
    snprintf(text, sizeof(text), "-%d", damage);
    Number(x, 1.3f, z, text, 0xff6b5e, true);
    Debris(x, 0.6f, z, 0xd0554f, 8, 0.8f);
    Shake(0.12f);
    HitStop(0.07f);                     // getting hit must be undeniable
    Sfx::Play(SfxId::Hurt, 1.0f);
    PostFX::Pulse(6.0f);                // P5: a quick red/blue split at the screen edges
}

void Juice::HurtFrom(float px, float pz, float fromX, float fromZ)
{
    g_HurtFlash = 1.0f;
    g_HurtPX = px; g_HurtPZ = pz;
    g_HurtFX = fromX; g_HurtFZ = fromZ;
    g_HurtArrow = (fabsf(px - fromX) + fabsf(pz - fromZ) > 0.01f) ? 1.0f : 0.0f;
}

void Juice::Heal(float x, float z, int amount)
{
    char text[16];
    snprintf(text, sizeof(text), "+%d", amount);
    Number(x, 1.3f, z, text, 0xffb3a8, true);
    if (g_Instance && VfxOn(VfxTwirl))
    {
        // VFX: a soft swirl at the feet and twinkles rising around the player
        VfxSprite& t = NewSprite(VfxTwirl, true, x, 0.06f, z, 0.6f, 1.6f, 0.6f, 0xff9c8c, 0.7f);
        t.flat = true;
        t.spin = 5.0f;
        Glints(x, 0.4f, z, 0xffc2b8, 8, 0.5f, 1.4f, 0.8f);
    }
}

void Juice::Explosion(float x, float z, float radius)
{
    Debris(x, 0.3f, z, 0xffb35a, 20, 1.4f);
    Debris(x, 0.3f, z, 0x5d5a5f, 14, 1.2f);
    // VFX textures: flash, fireball, flame tongues, shockwave, dirt and smoke. Without them
    // (or switched off in F1) the P5b soft fireball and dust puffs instead
    if (g_Instance && VfxOn(VfxFire1) && VfxOn(VfxSmoke1))
        ExplosionSprites(x, z, radius);
    else
    {
        Glow(x, 0.45f, z, 0xffa040, 2.0f);
        Dust(x, 0.3f, z, 0x5a524c, 10, 1.4f);
    }
    Embers(x, 0.35f, z, 0xff8a3a, 18, 1.3f);
    Shake(0.25f);
    HitStop(0.06f);
    Sfx::Play(SfxId::Explosion, 1.0f, 0.06f);      // (Projectiles already flashes the light)
    PostFX::Pulse(3.5f);
}

void Juice::LevelUp(float x, float z, int level, bool mining)
{
    char text[32];
    snprintf(text, sizeof(text), mining ? Tr("Mining Lv%d!") : Tr("Level %d!"), level);
    Number(x, 1.5f, z, text, 0xb9e07a, true);
    if (!g_Instance || !g_Settings.levelUpBurst)
        return;
    Debris(x, 0.3f, z, 0xb9e07a, 22, 1.0f);
    Embers(x, 0.3f, z, 0xb9e07a, 14, 1.0f);         // P5b
    if (VfxOn(VfxTwirl))
    {
        // VFX: a spinning swirl on the floor, a flash and a column of twinkles
        VfxSprite& t = NewSprite(VfxTwirl, true, x, 0.06f, z, 0.8f, 2.6f, 0.9f, 0xb9e07a, 0.8f);
        t.flat = true;
        t.spin = 6.0f;
        if (VfxOn(VfxGlow))
            NewSprite(VfxGlow, true, x, 0.8f, z, 0.5f, 2.2f, 0.35f, 0xd8f0a8, 0.8f);
        Glints(x, 0.3f, z, 0xd8f0a8, 14, 0.7f, 2.2f, 1.0f);
    }
    Projectiles* projectiles = Manager::GetGameObj<Projectiles>();
    if (projectiles)
        projectiles->AddRing(x, z, 1.4f, 0xb9e07a, 0.4f);
    Lighting::Flash(x, 1.2f, z, 5.0f, 0xb9e07a, 2.5f);
}

// ---------------------------------------------------------------- object

void Juice::Init()
{
    m_Layer = 1;
    g_Instance = this;
    g_ParticleCount = g_NumberCount = 0;
    HitStopTimer() = 0.0f;

    Renderer::CreateVertexShader(&g_VS, &g_Layout, "shader\\pointLitVS.cso");
    Renderer::CreatePixelShader(&g_PS, "shader\\pointLitPS.cso");

    std::vector<VERTEX_3D> cube;
    cube.reserve(36);
    AddFace(cube, XMFLOAT3(0, 1, 0), XMFLOAT3(1, 0, 0), XMFLOAT3(0, 0, 1));
    AddFace(cube, XMFLOAT3(0, -1, 0), XMFLOAT3(1, 0, 0), XMFLOAT3(0, 0, -1));
    AddFace(cube, XMFLOAT3(0, 0, -1), XMFLOAT3(1, 0, 0), XMFLOAT3(0, 1, 0));
    AddFace(cube, XMFLOAT3(0, 0, 1), XMFLOAT3(-1, 0, 0), XMFLOAT3(0, 1, 0));
    AddFace(cube, XMFLOAT3(1, 0, 0), XMFLOAT3(0, 0, 1), XMFLOAT3(0, 1, 0));
    AddFace(cube, XMFLOAT3(-1, 0, 0), XMFLOAT3(0, 0, -1), XMFLOAT3(0, 1, 0));

    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.ByteWidth = sizeof(VERTEX_3D) * (UINT)cube.size();
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA sd{};
    sd.pSysMem = cube.data();
    Renderer::GetDevice()->CreateBuffer(&bd, &sd, &g_CubeVB);

    // ---- P2: sparks and slash arcs (unlit, additive)
    Renderer::CreateVertexShader(&g_UnlitVS, &g_UnlitLayout, "shader\\unlitTextureVS.cso");
    Renderer::CreatePixelShader(&g_UnlitPS, "shader\\unlitTexturePS.cso");

    // Spark texture: a soft glow with a four-point star through it (white; tinted per spark)
    const int size = 64;
    std::vector<uint32_t> pixels(size * size);
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++)
        {
            const float dx = (x + 0.5f) / (size * 0.5f) - 1.0f, dy = (y + 0.5f) / (size * 0.5f) - 1.0f;
            const float d2 = dx * dx + dy * dy;
            const float glow = expf(-d2 * 9.0f);
            const float rays = expf(-fabsf(dx) * 16.0f) * expf(-fabsf(dy) * 2.6f) +
                               expf(-fabsf(dy) * 16.0f) * expf(-fabsf(dx) * 2.6f);
            const float edge = std::max(0.0f, 1.0f - sqrtf(d2));        // nothing reaches the corners
            const float a = std::min(1.0f, (glow * 0.8f + rays) * edge);
            pixels[y * size + x] = ((uint32_t)(a * 255.0f) << 24) | 0x00FFFFFFu;
        }
    D3D11_TEXTURE2D_DESC td{};
    td.Width = td.Height = size;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = pixels.data();
    init.SysMemPitch = size * 4;
    ID3D11Texture2D* texture = nullptr;
    Renderer::GetDevice()->CreateTexture2D(&td, &init, &texture);
    if (texture)
    {
        Renderer::GetDevice()->CreateShaderResourceView(texture, nullptr, &g_SparkTexture);
        texture->Release();
    }

    // Unit quad centred on the origin, both sides
    {
        const XMFLOAT3 n(0, 0, -1);
        const XMFLOAT4 white(1, 1, 1, 1);
        const VERTEX_3D tl = { XMFLOAT3(-0.5f, 0.5f, 0), n, white, XMFLOAT2(0, 0) };
        const VERTEX_3D tr = { XMFLOAT3(0.5f, 0.5f, 0), n, white, XMFLOAT2(1, 0) };
        const VERTEX_3D bl = { XMFLOAT3(-0.5f, -0.5f, 0), n, white, XMFLOAT2(0, 1) };
        const VERTEX_3D br = { XMFLOAT3(0.5f, -0.5f, 0), n, white, XMFLOAT2(1, 1) };
        VERTEX_3D quad[12];
        int count = 0;
        AddDoubleQuad(quad, count, tl, tr, bl, br);
        D3D11_BUFFER_DESC qd{};
        qd.Usage = D3D11_USAGE_IMMUTABLE;
        qd.ByteWidth = sizeof(quad);
        qd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA qs{};
        qs.pSysMem = quad;
        Renderer::GetDevice()->CreateBuffer(&qd, &qs, &g_QuadVB);
    }
    // Slash arc vertices, rewritten for every arc drawn
    {
        D3D11_BUFFER_DESC sb{};
        sb.Usage = D3D11_USAGE_DYNAMIC;
        sb.ByteWidth = sizeof(VERTEX_3D) * kSlashVertices;
        sb.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        sb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        Renderer::GetDevice()->CreateBuffer(&sb, nullptr, &g_SlashVB);
    }
    g_SparkCount = g_SlashCount = 0;

    // ---- P5b soft particles
    CreateSoftTextures();
    g_MoteCount = g_SpeckCount = 0;

    // ---- P6 instancing (optional: without instancedVS.cso everything draws one by one)
    CreateInstancing();

    // ---- VFX textures (a missing file only switches that effect back to its built-in look)
    for (int t = 0; t < VfxCount; t++)
        g_VfxTex[t] = LoadVfxTexture(kVfxFile[t]);
    g_SpriteCount = 0;
}

void Juice::Uninit()
{
    SafeRelease(g_CubeVB);
    SafeRelease(g_Layout);
    SafeRelease(g_VS);
    SafeRelease(g_PS);
    SafeRelease(g_UnlitLayout);
    SafeRelease(g_UnlitVS);
    SafeRelease(g_UnlitPS);
    SafeRelease(g_SparkTexture);
    SafeRelease(g_QuadVB);
    SafeRelease(g_SlashVB);
    SafeRelease(g_SoftTexture);
    SafeRelease(g_InstancedVS);
    SafeRelease(g_InstancedLayout);
    SafeRelease(g_InstanceVB);
    for (auto& t : g_VfxTex)
        SafeRelease(t);
    if (g_Instance == this)
        g_Instance = nullptr;
    HitStopTimer() = 0.0f;
    GameObject::Uninit();
}

void Juice::Update()
{
    const float dt = 1.0f / 60.0f;
    g_Time += dt;

    // Hit-stop counts down here (this object keeps updating while the game is frozen)
    if (HitStopTimer() > 0.0f)
        HitStopTimer() = std::max(0.0f, HitStopTimer() - dt);

    // Debris: gravity, bounce on the floor, lose speed, shrink and vanish
    for (int i = 0; i < g_ParticleCount;)
    {
        Particle& p = g_Particles[i];
        p.life -= dt;
        if (p.life <= 0.0f)
        {
            g_Particles[i] = g_Particles[--g_ParticleCount];    // swap-and-pop
            continue;
        }
        p.vy -= 16.0f * dt;
        p.x += p.vx * dt;
        p.y += p.vy * dt;
        p.z += p.vz * dt;
        p.angle += p.spin * dt;
        const float halfSize = g_Settings.debrisSize * 0.5f;
        if (p.y < halfSize)                         // bounce when the chunk touches the floor
        {
            p.y = halfSize;
            p.vy *= -0.35f;
            p.vx *= 0.55f;
            p.vz *= 0.55f;
            p.spin *= 0.5f;
        }
        i++;
    }
    if (g_ParticleNext >= g_ParticleCount)
        g_ParticleNext = 0;

    // P5b soft motes and lamp specks (they keep moving through hit-stop too)
    UpdateSoft(dt);
    UpdateSprites(dt);

    // Sparks and slash arcs (they keep playing through hit-stop, like the camera shake)
    for (int i = 0; i < g_SparkCount;)
    {
        g_Sparks[i].life -= dt;
        if (g_Sparks[i].life <= 0.0f)
            g_Sparks[i] = g_Sparks[--g_SparkCount];
        else
            i++;
    }
    for (int i = 0; i < g_SlashCount;)
    {
        // VFX: while the swing sweeps, a flare rides the blade tip and sheds twinkles
        const SlashArc& sa = g_Slashes[i];
        if (sa.t < kSlashSweep && g_Settings.vfxTextures)
        {
            const float p = std::min(1.0f, sa.t / kSlashSweep);
            const float a = sa.angle - sa.dir * sa.arc * 0.5f + sa.dir * sa.arc * p;
            const float outer = sa.reach * (sa.big ? 1.1f : 1.0f);
            const float hx = sa.x + cosf(a) * outer, hz = sa.z + sinf(a) * outer;
            const uint32_t tip = ToRgb(sa.r * 0.5f + 0.5f, sa.g * 0.5f + 0.5f, sa.b * 0.5f + 0.5f);
            if (VfxOn(VfxFlare))
                NewSprite(VfxFlare, true, hx, 0.5f, hz, sa.big ? 0.9f : 0.65f, sa.big ? 0.7f : 0.5f, 0.05f, tip, 1.0f);
            Glints(hx, 0.5f, hz, tip, sa.big ? 3 : 2, 0.6f, 0.3f, 0.25f);
        }
        g_Slashes[i].t += dt;
        if (g_Slashes[i].t >= kSlashLife)
            g_Slashes[i] = g_Slashes[--g_SlashCount];
        else
            i++;
    }

    // Floating numbers rise and fade (about 0.8 s); drawn here because the ImGui frame is open
    Camera* camera = Manager::GetGameObj<Camera>();
    TileMap* map = Manager::GetGameObj<TileMap>();
    const XMMATRIX viewProj = camera ? camera->GetViewMatrix() * camera->GetProjectionMatrix() : XMMatrixIdentity();
    ImDrawList* draw = ImGui::GetBackgroundDrawList();
    for (int i = 0; i < g_NumberCount;)
    {
        FloatingNumber& n = g_Numbers[i];
        n.life -= dt * 1.2f;
        n.y += dt * 0.8f;
        n.x += dt * n.drift;
        if (n.life <= 0.0f)
        {
            g_Numbers[i] = g_Numbers[--g_NumberCount];
            continue;
        }
        i++;
        if (!camera || (map && !map->IsVisible((int)floorf(n.x), (int)floorf(n.z))))
            continue;                               // fog of war hides numbers out of sight

        const XMVECTOR clip = XMVector3TransformCoord(XMVectorSet(n.x, n.y, n.z, 1.0f), viewProj);
        const float cz = XMVectorGetZ(clip);
        if (cz < 0.0f || cz > 1.0f)
            continue;
        const float sx = (XMVectorGetX(clip) + 1.0f) * 0.5f * SCREEN_WIDTH;
        const float sy = (1.0f - XMVectorGetY(clip)) * 0.5f * SCREEN_HEIGHT;
        // Pop: numbers appear at 1.6x and settle to normal size in 0.12 s
        const float age = (1.0f - n.life) / 1.2f;
        const float pop = g_Settings.numberPop ? 1.0f + 0.6f * std::max(0.0f, 1.0f - age / 0.12f) : 1.0f;
        const float size = (n.big ? 24.0f : 19.0f) * g_Settings.numberSize * pop;
        const float alpha = std::min(1.0f, n.life * 2.0f);
        const ImVec2 textSize = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.0f, n.text);
        const ImVec2 pos(sx - textSize.x * 0.5f, sy - textSize.y * 0.5f);
        draw->AddText(ImGui::GetFont(), size, ImVec2(pos.x + 1.5f, pos.y + 1.5f), IM_COL32(0, 0, 0, (int)(alpha * 200)), n.text);
        draw->AddText(ImGui::GetFont(), size, pos,
            IM_COL32((int)(n.r * 255), (int)(n.g * 255), (int)(n.b * 255), (int)(alpha * 255)), n.text);
    }
    if (g_NumberNext >= g_NumberCount)
        g_NumberNext = 0;

    // ---- P3 hurt overlay: red screen edges (hit flash + low-HP pulse) and the arc toward the attacker
    g_HurtFlash = std::max(0.0f, g_HurtFlash - dt / 0.4f);
    g_HurtArrow = std::max(0.0f, g_HurtArrow - dt / 0.6f);
    {
        float edge = 0.0f;
        if (g_Settings.hurtVignette)
            edge += g_HurtFlash * g_HurtFlash * 0.55f * g_Settings.hurtVignetteStrength;
        Player* player = Manager::GetGameObj<Player>();
        if (player && g_Settings.lowHpPulse && !player->IsDead() && player->GetMaxHp() > 0)
        {
            const float frac = (float)player->GetHp() / player->GetMaxHp();
            if (frac < 0.3f)            // a heartbeat: stronger the lower it gets
                edge += (0.3f - frac) / 0.3f * (0.20f + 0.12f * sinf(g_Time * 6.5f));
        }
        edge = std::min(edge, 0.75f);
        if (edge > 0.01f)
        {
            const float w = (float)SCREEN_WIDTH, h = (float)SCREEN_HEIGHT, t = 0.2f * std::min(w, h);
            const ImU32 c = IM_COL32(190, 18, 14, (int)(edge * 255.0f)), z = IM_COL32(190, 18, 14, 0);
            draw->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(w, t), c, c, z, z);          // top
            draw->AddRectFilledMultiColor(ImVec2(0, h - t), ImVec2(w, h), z, z, c, c);      // bottom
            draw->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(t, h), c, z, z, c);          // left
            draw->AddRectFilledMultiColor(ImVec2(w - t, 0), ImVec2(w, h), z, c, c, z);      // right
        }
        if (g_HurtArrow > 0.0f && g_Settings.hurtArrow && camera)
        {
            auto toScreen = [&](float x, float z, ImVec2& out)
                {
                    const XMVECTOR clip = XMVector3TransformCoord(XMVectorSet(x, 0.5f, z, 1.0f), viewProj);
                    out = ImVec2((XMVectorGetX(clip) + 1.0f) * 0.5f * SCREEN_WIDTH,
                                 (1.0f - XMVectorGetY(clip)) * 0.5f * SCREEN_HEIGHT);
                };
            ImVec2 sp, sa;
            toScreen(g_HurtPX, g_HurtPZ, sp);
            toScreen(g_HurtFX, g_HurtFZ, sa);
            if (fabsf(sa.x - sp.x) + fabsf(sa.y - sp.y) > 0.5f)
            {
                const float a = atan2f(sa.y - sp.y, sa.x - sp.x);
                const float radius = 0.12f * SCREEN_HEIGHT;
                const int alpha = (int)(g_HurtArrow * 230.0f);
                draw->PathArcTo(sp, radius, a - 0.45f, a + 0.45f, 16);
                draw->PathStroke(IM_COL32(220, 30, 24, alpha), 0, 7.0f);
                draw->PathArcTo(sp, radius, a - 0.25f, a + 0.25f, 10);
                draw->PathStroke(IM_COL32(255, 150, 120, alpha), 0, 3.0f);
            }
        }
    }

    GameObject::Update();
}

void Juice::Draw()
{
    g_DrawCalls = 0;                    // P6: counted for F1 (debris and motes, main pass only)
    DrawParticles(false);
    DrawMotes();                        // P5b: soft embers, glow and dust, lamp specks
    DrawEffects();
}

void Juice::DrawShadow()
{
    DrawParticles(true);                // debris cast small shadows (moon and lamp)
}
