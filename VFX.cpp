// VFX.cpp: textures, the clock, the quad renderer, the world effects (hit impacts, explosions,
// mining, deaths, level-up, healing) and the F1 page. Ribbons, particles / hit sparks and the
// sword live in VFXRibbon.cpp, VFXParticles.cpp and VFXSword.cpp.
// Fixed pools, no allocation while playing; when a pool is full a random entry is reused.

#include "VFXInternal.h"
#include "manager.h"
#include "Camera.h"
#include "Culling.h"
#include "Lighting.h"
#include "Juice.h"
#include "Player.h"
#include "GameState.h"
#include <random>
#include <cmath>
#include <algorithm>
#include <vector>
#include <cstring>
#include <atomic>
#include <thread>
#include <objbase.h>

#include "imgui/imgui.h"

constexpr float VFX::kBoost;

// ---- shared with the other VFX*.cpp files (VFXInternal.h) ------------------------------------
namespace vfx
{
    VFX::Settings g_Settings;
    VFX* g_Instance = nullptr;
    ID3D11ShaderResourceView* g_Tex[VFX::TexCount] = {};
    bool g_TexLoaded[VFX::TexCount] = {};

    std::mt19937 g_Rng(1357);           // cosmetic only: never affects gameplay

    float Rand(float a, float b)
    {
        return std::uniform_real_distribution<float>(a, b)(g_Rng);
    }

    float Boost(int tex)
    {
        return g_TexLoaded[tex] ? VFX::kBoost : 1.0f;
    }

    bool On()
    {
        return g_Instance && g_Settings.enabled;
    }

    XMFLOAT3 Lerp3(const XMFLOAT3& a, const XMFLOAT3& b, float t)
    {
        return XMFLOAT3(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t);
    }

    // ---- clock
    float g_Clock = 0.0f;
    bool  g_Frozen = false;

    float DrawClock()
    {
        return g_Clock + (g_Frozen ? 0.0f : Manager::GetRenderAlpha() / 60.0f);
    }

    // ---- quad renderer
    ID3D11Buffer* g_VB = nullptr;
    const int kMaxVerts = 8192;
    std::vector<VERTEX_3D> g_Verts;
    int g_DrawCalls = 0;

    void Flush()
    {
        if (g_Verts.empty() || !g_VB)
            return;
        ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
        D3D11_MAPPED_SUBRESOURCE mapped;
        if (SUCCEEDED(ctx->Map(g_VB, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
        {
            memcpy(mapped.pData, g_Verts.data(), sizeof(VERTEX_3D) * g_Verts.size());
            ctx->Unmap(g_VB, 0);
            ctx->Draw((UINT)g_Verts.size(), 0);
            g_DrawCalls++;
        }
        g_Verts.clear();
    }

    void Quad(const XMFLOAT3& tl, const XMFLOAT3& tr, const XMFLOAT3& bl, const XMFLOAT3& br,
              const XMFLOAT2& uvTl, const XMFLOAT2& uvTr, const XMFLOAT2& uvBl, const XMFLOAT2& uvBr,
              const XMFLOAT4& cTl, const XMFLOAT4& cTr, const XMFLOAT4& cBl, const XMFLOAT4& cBr)
    {
        if ((int)g_Verts.size() + 12 > kMaxVerts)
            Flush();                    // same texture and state: just another draw call
        const XMFLOAT3 n(0, 1, 0);
        const VERTEX_3D a = { tl, n, cTl, uvTl }, b = { tr, n, cTr, uvTr }, c = { bl, n, cBl, uvBl }, d = { br, n, cBr, uvBr };
        g_Verts.push_back(a); g_Verts.push_back(b); g_Verts.push_back(c);
        g_Verts.push_back(b); g_Verts.push_back(d); g_Verts.push_back(c);
        g_Verts.push_back(a); g_Verts.push_back(c); g_Verts.push_back(b);     // back side
        g_Verts.push_back(b); g_Verts.push_back(c); g_Verts.push_back(d);
    }

    void Billboard(const XMFLOAT3& c, float size, float rot, const View& view, const XMFLOAT4& col)
    {
        const float h = size * 0.5f, cr = cosf(rot) * h, sr = sinf(rot) * h;
        const XMFLOAT3& R = view.right;
        const XMFLOAT3& U = view.up;
        const XMFLOAT3 r(R.x * cr + U.x * sr, R.y * cr + U.y * sr, R.z * cr + U.z * sr);
        const XMFLOAT3 u(-R.x * sr + U.x * cr, -R.y * sr + U.y * cr, -R.z * sr + U.z * cr);
        Quad(XMFLOAT3(c.x - r.x + u.x, c.y - r.y + u.y, c.z - r.z + u.z),
             XMFLOAT3(c.x + r.x + u.x, c.y + r.y + u.y, c.z + r.z + u.z),
             XMFLOAT3(c.x - r.x - u.x, c.y - r.y - u.y, c.z - r.z - u.z),
             XMFLOAT3(c.x + r.x - u.x, c.y + r.y - u.y, c.z + r.z - u.z),
             XMFLOAT2(0, 0), XMFLOAT2(1, 0), XMFLOAT2(0, 1), XMFLOAT2(1, 1), col, col, col, col);
    }
}

using namespace vfx;

// ---- textures, sprites, world effects ------------------------------------------------------
namespace
{
    const wchar_t* const kFile[VFX::kFileTextures] =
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
        L"asset\\VFX\\particle_pack\\flame_01.png",
        L"asset\\VFX\\particle_pack\\flame_03.png",
        L"asset\\VFX\\particle_pack\\circle_04.png",
    };

    ID3D11ShaderResourceView* LoadTexture(const wchar_t* path)
    {
        TexMetadata metadata;
        ScratchImage image;
        if (FAILED(LoadFromWICFile(path, WIC_FLAGS_NONE, &metadata, image)))
        {
            OutputDebugStringW(path);
            OutputDebugStringW(L" not found: that effect is off\n");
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

    ID3D11ShaderResourceView* MakeSoftDot()
    {
        const int size = 64;
        std::vector<uint32_t> pixels(size * size);
        for (int y = 0; y < size; y++)
            for (int x = 0; x < size; x++)
            {
                const float dx = (x + 0.5f) / (size * 0.5f) - 1.0f, dy = (y + 0.5f) / (size * 0.5f) - 1.0f;
                const float d = std::min(1.0f, sqrtf(dx * dx + dy * dy));
                const float a = (1.0f - d) * (1.0f - d);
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
        ID3D11ShaderResourceView* srv = nullptr;
        Renderer::GetDevice()->CreateTexture2D(&td, &init, &texture);
        if (texture)
        {
            Renderer::GetDevice()->CreateShaderResourceView(texture, nullptr, &srv);
            texture->Release();
        }
        return srv;
    }

    // A texture made in code (RGBA, 0xAABBGGRR per pixel), with mipmaps so it does not shimmer small
    ID3D11ShaderResourceView* MakeTexture(int w, int h, const std::vector<uint32_t>& pixels)
    {
        ScratchImage image;
        if (FAILED(image.Initialize2D(DXGI_FORMAT_R8G8B8A8_UNORM, w, h, 1, 1)))
            return nullptr;
        const Image* img = image.GetImage(0, 0, 0);
        for (int y = 0; y < h; y++)
            memcpy(img->pixels + y * img->rowPitch, &pixels[y * w], w * 4);
        ScratchImage mips;
        const bool hasMips = SUCCEEDED(GenerateMipMaps(image.GetImages(), image.GetImageCount(),
            image.GetMetadata(), TEX_FILTER_DEFAULT, 0, mips));
        const ScratchImage& use = hasMips ? mips : image;
        ID3D11ShaderResourceView* srv = nullptr;
        CreateShaderResourceView(Renderer::GetDevice(), use.GetImages(), use.GetImageCount(), use.GetMetadata(), &srv);
        return srv;
    }

    uint32_t Pack(float r, float g, float b, float a)
    {
        auto c = [](float v) { return (uint32_t)(std::min(1.0f, std::max(0.0f, v)) * 255.0f + 0.5f); };
        return (c(a) << 24) | (c(b) << 16) | (c(g) << 8) | c(r);
    }

    float SegDist(float px, float py, float ax, float ay, float bx, float by)
    {
        const float dx = bx - ax, dy = by - ay;
        const float t = std::min(1.0f, std::max(0.0f, ((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy)));
        const float ex = ax + dx * t - px, ey = ay + dy * t - py;
        return sqrtf(ex * ex + ey * ey);
    }

    // Magic circle, white on transparent: two outer rings with rune marks between them, a hexagram,
    // an inner ring and a centre ring. Every line has a soft glow around it.
    ID3D11ShaderResourceView* MakeMagicCircle()
    {
        const int n = 256;
        std::vector<uint32_t> px(n * n);
        const float aa = 1.6f / n;
        // hexagram: two triangles on radius 0.80
        float tri[6][2];
        for (int k = 0; k < 6; k++)
        {
            const float a = k * XM_2PI / 6.0f + XM_PIDIV2;
            tri[k][0] = cosf(a) * 0.80f;
            tri[k][1] = sinf(a) * 0.80f;
        }
        for (int y = 0; y < n; y++)
            for (int x = 0; x < n; x++)
            {
                const float u = (x + 0.5f) / n * 2.0f - 1.0f, v = (y + 0.5f) / n * 2.0f - 1.0f;
                const float r = sqrtf(u * u + v * v);
                const float ang = atan2f(v, u);
                float d = 10.0f;
                auto ring = [&](float radius, float width) { d = std::min(d, fabsf(r - radius) - width * 0.5f); };
                ring(0.95f, 0.035f);
                ring(0.84f, 0.018f);
                ring(0.44f, 0.022f);
                ring(0.14f, 0.020f);
                // runes: a short mark every 10 degrees between the outer rings, every third a dot
                const float step = XM_2PI / 36.0f;
                const float slot = floorf(ang / step + 0.5f);
                const float ma = slot * step;
                const float mx = cosf(ma), my = sinf(ma);
                if (((int)slot % 3 + 3) % 3 == 0)
                {
                    const float cx = mx * 0.895f, cy = my * 0.895f;
                    d = std::min(d, sqrtf((u - cx) * (u - cx) + (v - cy) * (v - cy)) - 0.022f);
                }
                else
                    d = std::min(d, SegDist(u, v, mx * 0.865f, my * 0.865f, mx * 0.925f, my * 0.925f) - 0.007f);
                // the hexagram and the spokes inside the inner ring
                for (int k = 0; k < 6; k++)
                {
                    const int a = k, b = (k + 2) % 6;
                    d = std::min(d, SegDist(u, v, tri[a][0], tri[a][1], tri[b][0], tri[b][1]) - 0.008f);
                    if (r < 0.44f)
                        d = std::min(d, SegDist(u, v, tri[k][0] * 0.17f, tri[k][1] * 0.17f,
                                                tri[k][0] * 0.53f, tri[k][1] * 0.53f) - 0.005f);
                }
                if (r > 0.99f)
                    d = std::max(d, (r - 0.99f) * 4.0f);
                const float line = std::min(1.0f, std::max(0.0f, 1.0f - d / aa));
                const float glow = 0.35f * std::max(0.0f, 1.0f - std::max(0.0f, d) / 0.06f);
                px[y * n + x] = Pack(1.0f, 1.0f, 1.0f, std::max(line, glow * glow));
            }
        return MakeTexture(n, n, px);
    }

    // A bubble: a thin bright rim, a faint inside and a small shine at the upper left
    ID3D11ShaderResourceView* MakeBubble()
    {
        const int n = 64;
        std::vector<uint32_t> px(n * n);
        for (int y = 0; y < n; y++)
            for (int x = 0; x < n; x++)
            {
                const float u = (x + 0.5f) / (n * 0.5f) - 1.0f, v = (y + 0.5f) / (n * 0.5f) - 1.0f;
                const float r = sqrtf(u * u + v * v);
                float a = 0.0f;
                if (r < 1.0f)
                {
                    const float rim = std::max(0.0f, 1.0f - fabsf(r - 0.86f) / 0.1f);
                    a = std::max(0.18f * r * r, rim);
                }
                const float sx = u + 0.38f, sy = v + 0.38f;
                const float shine = std::max(0.0f, 1.0f - sqrtf(sx * sx + sy * sy) / 0.2f);
                a = std::min(1.0f, std::max(a, shine * 1.2f));
                px[y * n + x] = Pack(1.0f, 1.0f, 1.0f, a);
            }
        return MakeTexture(n, n, px);
    }

    // A spike pointing +x, its wide base on the left edge: the upper facet light, the lower one
    // darker (tinted per use: glowing ice, or lit rock)
    ID3D11ShaderResourceView* MakeShard()
    {
        const int w = 128, h = 64;
        std::vector<uint32_t> px(w * h);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
            {
                const float u = (x + 0.5f) / w, v = (y + 0.5f) / h * 2.0f - 1.0f;     // v: -1..1 across
                const float half = 0.92f * powf(1.0f - u, 0.85f);                      // tapers to the tip
                const float edge = (half - fabsf(v)) * h * 0.5f;                       // pixels inside the edge
                const float a = std::min(1.0f, std::max(0.0f, edge));
                const float shade = v < 0.0f ? 1.0f : 0.62f;                           // two facets
                const float rim = std::max(0.0f, 1.0f - edge / 3.0f) * 0.35f;          // bright outline
                const float c = std::min(1.0f, shade + rim);
                px[y * w + x] = Pack(c, c, c, a);
            }
        return MakeTexture(w, h, px);
    }

    // A jagged lightning bolt from the left edge to the right one, with a branch: a white core and a glow
    ID3D11ShaderResourceView* MakeZap(uint32_t seed)
    {
        const int w = 256, h = 64;
        std::vector<uint32_t> px(w * h);
        std::mt19937 rng(seed);
        std::uniform_real_distribution<float> jit(-1.0f, 1.0f);
        const int pts = 12;
        float py[pts + 1];
        py[0] = 0.0f;
        for (int k = 1; k <= pts; k++)
            py[k] = std::min(0.55f, std::max(-0.55f, py[k - 1] + jit(rng) * 0.35f));
        py[pts] *= 0.3f;
        // branch from point 5, going off to one side
        float bx[4], by[4];
        bx[0] = 5.0f / pts; by[0] = py[5];
        for (int k = 1; k < 4; k++)
        {
            bx[k] = bx[k - 1] + 0.07f;
            by[k] = by[k - 1] + 0.22f + jit(rng) * 0.1f;
        }
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
            {
                const float u = (x + 0.5f) / w, v = (y + 0.5f) / h * 2.0f - 1.0f;
                // distance in "u" units (the texture is 4x wider than tall)
                float d = 10.0f;
                for (int k = 0; k < pts; k++)
                    d = std::min(d, SegDist(u * 4.0f, v, (float)k / pts * 4.0f, py[k], (float)(k + 1) / pts * 4.0f, py[k + 1]));
                for (int k = 0; k < 3; k++)
                    d = std::min(d, SegDist(u * 4.0f, v, bx[k] * 4.0f, by[k], bx[k + 1] * 4.0f, by[k + 1]) + 0.02f);
                const float core = std::min(1.0f, std::max(0.0f, 1.0f - (d - 0.03f) / 0.03f));
                const float glow = std::max(0.0f, 1.0f - d / 0.28f);
                px[y * w + x] = Pack(1.0f, 1.0f, 1.0f, std::max(core, glow * glow * 0.55f));
            }
        return MakeTexture(w, h, px);
    }

    // A world-effect texture can be used: object alive, F1 on, file found
    bool TexOn(int tex)
    {
        return g_Instance && g_Settings.enabled && g_Settings.textures && g_TexLoaded[tex];
    }

    // ---- sprites: one textured quad each, camera-facing unless flat (lying on the floor)
    struct Sprite
    {
        float x, y, z, vx, vy, vz;
        float life, maxLife, delay;     // delay: seconds before it appears
        float size0, size1, stretch;    // size grows from size0 to size1 (eased); width x stretch
        float angle, spin;              // screen rotation (radians) and its speed
        float r, g, b, a;
        float drag;                     // velocity kept per second (exp(-drag t))
        int   tex;
        bool  additive, flat, lit, base;    // base: the quad's left edge sits on the point (tongues, streaks)
        bool  cools;                    // fire: shifts from yellow toward red as it fades
        float pop;                      // > 0: reaches size1 at this share of its life, then holds (spikes)
        bool  hold;                     // stays fully visible for 60% of its life, then fades
        bool  upright;                  // stands up facing along yaw (a cast circle in front of the staff)
        float yaw;                      // upright: the direction it faces (radians, like the aim angle)
        bool  beam;                     // a bolt from (x, y, z) to (bx, by, bz), its width turned to the camera
        float bx, by, bz;
        bool  flipV;                    // mirror the texture across (another bolt shape from the same one)
        float fadeIn;                   // seconds to fade in (0 = full from the first frame)
        float fall;                     // gravity (units/s^2): droplets arc down and stop on the floor
    };
    const int kMaxSprites = 384;
    Sprite g_Sprites[kMaxSprites];
    int g_SpriteCount = 0;

    Sprite& NewSprite(int tex, bool additive, float x, float y, float z, float size0, float size1, float life,
                      uint32_t rgb, float alpha)
    {
        const int slot = g_SpriteCount < kMaxSprites ? g_SpriteCount++ : (int)Rand(0.0f, kMaxSprites - 0.01f);
        Sprite& s = g_Sprites[slot];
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
        s.pop = 0.0f;
        s.hold = false;
        s.upright = false;
        s.yaw = 0.0f;
        s.beam = false;
        s.bx = s.by = s.bz = 0.0f;
        s.flipV = false;
        s.fadeIn = additive ? 0.0f : 0.06f;     // flashes are full at once; smoke and dirt ease in
        s.fall = 0.0f;
        return s;
    }

    // Small twinkles that drift off (blade tip, crystals, level-up, healing)
    void Glints(float x, float y, float z, uint32_t rgb, int count, float speed, float rise, float life)
    {
        if (!TexOn(VFX::TexGlint))
            return;
        for (int k = 0; k < count; k++)
        {
            Sprite& g = NewSprite(VFX::TexGlint, true, x + Rand(-0.08f, 0.08f), y + Rand(-0.08f, 0.08f),
                z + Rand(-0.08f, 0.08f), Rand(0.16f, 0.26f), 0.04f, life * Rand(0.7f, 1.3f), rgb, 1.0f);
            g.vx = Rand(-1.0f, 1.0f) * speed;
            g.vz = Rand(-1.0f, 1.0f) * speed;
            g.vy = rise + Rand(-0.3f, 0.3f) * speed;
            g.drag = 2.5f;
            g.spin = Rand(-4.0f, 4.0f);
        }
    }

    void UpdateSprites(float dt)
    {
        for (int i = 0; i < g_SpriteCount;)
        {
            Sprite& s = g_Sprites[i];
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
            if (s.fall > 0.0f)
            {
                s.vy -= s.fall * dt;
                if (s.y + s.vy * dt < 0.03f)
                {
                    s.y = 0.03f;           // landed: it stops there and fades
                    s.vx = s.vy = s.vz = 0.0f;
                    s.fall = 0.0f;
                }
            }
            s.x += s.vx * dt; s.y += s.vy * dt; s.z += s.vz * dt;
            s.angle += s.spin * dt;
            i++;
        }
    }

    // The quads of every sprite with this texture and blend mode
    void BuildSprites(int tex, bool additive, const View& view)
    {
        for (int i = 0; i < g_SpriteCount; i++)
        {
            const Sprite& sp = g_Sprites[i];
            if (sp.tex != tex || sp.additive != additive || sp.delay > 0.0f)
                continue;
            const float k = 1.0f - sp.life / std::max(sp.maxLife, 0.001f);     // 0 -> 1
            float ease = 1.0f - (1.0f - k) * (1.0f - k);
            if (sp.pop > 0.0f)
            {
                const float e = std::min(1.0f, k / sp.pop);
                ease = 1.0f - (1.0f - e) * (1.0f - e) * (1.0f - e);        // shoots out, then holds
            }
            const float size = sp.size0 + (sp.size1 - sp.size0) * ease;
            if (sp.beam)
            {
                // a bolt between two points: as wide as size, the width across the view
                const XMVECTOR a = XMVectorSet(sp.x, sp.y, sp.z, 0.0f), b = XMVectorSet(sp.bx, sp.by, sp.bz, 0.0f);
                const XMVECTOR mid = (a + b) * 0.5f;
                const float len = XMVectorGetX(XMVector3Length(b - a));
                if (len < 0.01f || !Culling::SphereVisible(XMVectorGetX(mid), XMVectorGetY(mid), XMVectorGetZ(mid), len * 0.5f + size))
                    continue;
                XMVECTOR side = XMVector3Cross(b - a, XMLoadFloat3(&view.fwd));
                if (XMVectorGetX(XMVector3LengthSq(side)) < 1e-8f)
                    side = XMLoadFloat3(&view.right);
                side = XMVector3Normalize(side) * (size * 0.5f);
                float ba = sp.a * (1.0f - k);
                const float gain = additive ? VFX::kBoost * g_Settings.intensity : 1.0f;
                const XMFLOAT4 col(sp.r * gain, sp.g * gain, sp.b * gain, ba);
                XMFLOAT3 p0, p1, p2, p3;
                XMStoreFloat3(&p0, a + side); XMStoreFloat3(&p1, b + side);
                XMStoreFloat3(&p2, a - side); XMStoreFloat3(&p3, b - side);
                const float v0 = sp.flipV ? 1.0f : 0.0f, v1 = 1.0f - v0;
                Quad(p0, p1, p2, p3, XMFLOAT2(0, v0), XMFLOAT2(1, v0), XMFLOAT2(0, v1), XMFLOAT2(1, v1), col, col, col, col);
                continue;
            }
            if (!Culling::SphereVisible(sp.x, sp.y, sp.z, size * std::max(1.0f, sp.stretch)))
                continue;
            const float fadeIn = sp.fadeIn > 0.0f ? std::min(1.0f, (sp.maxLife - sp.life) / sp.fadeIn) : 1.0f;
            float a = sp.a * fadeIn * (additive ? (1.0f - k) * (1.0f - k) : (1.0f - k));
            if (sp.hold)
                a = sp.a * fadeIn * (k < 0.6f ? 1.0f : 1.0f - (k - 0.6f) / 0.4f);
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
                const float light = std::max(0.35f, Lighting::LampLightAt(sp.x, sp.y, sp.z));
                r *= light; g *= light; b *= light;
            }
            if (additive)
            {
                const float gain = VFX::kBoost * g_Settings.intensity;
                r *= gain; g *= gain; b *= gain;
            }
            else
                a = std::min(1.0f, a * 1.6f);       // the textures' alpha peaks near 0.56
            const XMFLOAT4 col(r, g, b, a);
            const float c = cosf(sp.angle), s = sinf(sp.angle);
            if (sp.upright)
            {
                // standing up, its face toward yaw: x across the aim, y straight up
                const float h = size * 0.5f;
                const float ax = -sinf(sp.yaw), az = cosf(sp.yaw);
                auto P = [&](float lx, float ly)
                    {
                        const float px = lx * c - ly * s, py = lx * s + ly * c;
                        return XMFLOAT3(sp.x + ax * px, sp.y + py, sp.z + az * px);
                    };
                Quad(P(-h, h), P(h, h), P(-h, -h), P(h, -h),
                     XMFLOAT2(0, 0), XMFLOAT2(1, 0), XMFLOAT2(0, 1), XMFLOAT2(1, 1), col, col, col, col);
            }
            else if (sp.flat)
            {
                // on the floor: the quad's x along world x, its y along world z (stretch and base as standing)
                const float h = size * 0.5f, w = size * sp.stretch;
                const float x0 = sp.base ? 0.0f : -w * 0.5f, x1 = x0 + w;
                auto P = [&](float lx, float ly)
                    {
                        return XMFLOAT3(sp.x + (lx * c - ly * s), sp.y, sp.z + (lx * s + ly * c));
                    };
                Quad(P(x0, h), P(x1, h), P(x0, -h), P(x1, -h),
                     XMFLOAT2(0, 0), XMFLOAT2(1, 0), XMFLOAT2(0, 1), XMFLOAT2(1, 1), col, col, col, col);
            }
            else
            {
                const float w = size * sp.stretch, h = size * 0.5f;
                const float x0 = sp.base ? 0.0f : -w * 0.5f, x1 = x0 + w;
                const XMFLOAT3& R = view.right;
                const XMFLOAT3& U = view.up;
                auto P = [&](float lx, float ly)
                    {
                        const float px = lx * c - ly * s, py = lx * s + ly * c;
                        return XMFLOAT3(sp.x + R.x * px + U.x * py, sp.y + R.y * px + U.y * py, sp.z + R.z * px + U.z * py);
                    };
                Quad(P(x0, h), P(x1, h), P(x0, -h), P(x1, -h),
                     XMFLOAT2(0, 0), XMFLOAT2(1, 0), XMFLOAT2(0, 1), XMFLOAT2(1, 1), col, col, col, col);
            }
        }
    }

    // ---- GPU
    ID3D11VertexShader* g_VS = nullptr;
    ID3D11InputLayout* g_Layout = nullptr;
    ID3D11PixelShader* g_PS = nullptr;
}

// ---- static API -----------------------------------------------------------------------------

VFX::Settings& VFX::GetSettings() { return g_Settings; }
int VFX::SpriteCount() { return g_SpriteCount; }
int VFX::ParticleCount() { return PartsCount(); }

int VFX::LookFor(Elem elem)
{
    switch (elem)
    {
    case Elem::Fire:  return LookFire;
    case Elem::Frost: return LookFrost;
    case Elem::Shock: return LookShock;
    case Elem::Venom: return LookVenom;
    case Elem::Earth: return LookEarth;
    default:          return LookSteel;
    }
}

const char* VFX::LookName(int look)
{
    static const char* const kName[LookCount] = { "Steel", "Fire", "Frost", "Shock", "Venom", "Earth" };
    return (look >= 0 && look < LookCount) ? kName[look] : "?";
}
int VFX::DrawCalls() { return g_DrawCalls; }

ID3D11ShaderResourceView* VFX::Texture(int tex)
{
    return (tex >= 0 && tex < kFileTextures && TexOn(tex)) ? g_Tex[tex] : nullptr;
}

int VFX::TexturesLoaded()
{
    int n = 0;
    for (int t = 0; t < kFileTextures; t++)
        n += g_TexLoaded[t] ? 1 : 0;
    return n;
}

// A weapon hit: glow, claw scratch, streaks bursting out, a ring on crits, and a touch of the
// element (fire puff, lightning, frost crystal, venom cloud, rock burst)
bool VFX::Impact(float x, float y, float z, uint32_t rgb, bool big, Elem elem)
{
    if (!g_Instance || !g_Settings.enabled || !g_Settings.textures)
        return false;
    const uint32_t light = Lighten(rgb);
    if (g_Settings.impacts)
    {
        if (TexOn(TexGlow))
            NewSprite(TexGlow, true, x, y, z, 0.3f, big ? 1.3f : 0.9f, 0.16f, rgb, 0.9f);
        if (TexOn(TexScratch))
        {
            Sprite& sc = NewSprite(TexScratch, true, x, y, z, big ? 0.7f : 0.5f, big ? 0.95f : 0.7f, 0.18f, light, 1.0f);
            sc.angle = Rand(-0.6f, 0.6f);
        }
        if (TexOn(TexStreak))
        {
            const int n = big ? 9 : 5;
            for (int k = 0; k < n; k++)
            {
                Sprite& st = NewSprite(TexStreak, true, x, y, z, 0.08f, big ? 0.32f : 0.24f, Rand(0.1f, 0.18f), light, 1.0f);
                st.angle = k * 6.283f / n + Rand(-0.35f, 0.35f);
                st.stretch = 4.0f;
                st.base = true;
            }
        }
        if (big && TexOn(TexHitRing))
            NewSprite(TexHitRing, true, x, y, z, 0.3f, 1.5f, 0.22f, rgb, 0.8f);
    }
    if (!g_Settings.elementTouch)
        return true;
    switch (elem)
    {
    case Elem::Fire:
        for (int k = 0; k < 2 && TexOn(TexFire1); k++)
        {
            Sprite& f = NewSprite(k ? TexFire2 : TexFire1, true, x, y, z, 0.3f, 0.8f, 0.3f, 0xffb050, 0.9f);
            f.vy = 0.8f;
            f.spin = Rand(-3.0f, 3.0f);
            f.cools = true;
        }
        break;
    case Elem::Shock:
        for (int k = 0; k < 2 && TexOn(TexBolt1); k++)
            NewSprite(k ? TexBolt2 : TexBolt1, true, x, y, z, 0.6f, 0.85f, 0.12f, light, 1.0f);
        break;
    case Elem::Frost:
        if (TexOn(TexCrystal))
            NewSprite(TexCrystal, true, x, y, z, 0.4f, 0.75f, 0.3f, light, 1.0f);
        Glints(x, y, z, light, 4, 1.2f, -0.2f, 0.4f);
        break;
    case Elem::Venom:
        if (TexOn(TexSmoke3))
        {
            Sprite& v = NewSprite(TexSmoke3, false, x, y, z, 0.4f, 1.0f, 0.7f, rgb, 0.7f);
            v.vy = 0.3f;
            v.spin = Rand(-1.0f, 1.0f);
            v.lit = true;
        }
        break;
    case Elem::Earth:
        if (TexOn(TexDirtSmall))
        {
            Sprite& d = NewSprite(TexDirtSmall, false, x, y, z, 0.4f, 1.0f, 0.4f, 0x7a6450, 0.9f);
            d.lit = true;
        }
        break;
    default:
        break;
    }
    return true;
}

// The textured explosion: flash, fireball, flame tongues, floor shockwave, dirt spray, smoke
bool VFX::Explosion(float x, float z, float radius)
{
    if (!g_Settings.explosions || !TexOn(TexFire1) || !TexOn(TexSmoke1))
        return false;                   // Juice draws its soft fireball instead
    // Flash: a bright burst that opens fast
    NewSprite(TexLight, true, x, 0.6f, z, 1.0f, 3.2f, 0.2f, 0xfff0d0, 1.0f);
    // Fireball: overlapping fire sprites that swell, turn and cool from yellow to red
    for (int k = 0; k < 4; k++)
    {
        Sprite& s = NewSprite(k & 1 ? TexFire2 : TexFire1, true, x + Rand(-0.15f, 0.15f), 0.6f + Rand(0.0f, 0.2f),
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
        Sprite& s = NewSprite(k & 1 ? TexFlame2 : TexFlame1, true, x, 0.6f, z, 0.35f, 1.0f + Rand(0.0f, 0.4f),
            Rand(0.18f, 0.26f), 0xffc060, 0.9f);
        s.angle = k * 6.283f / tongues + Rand(-0.3f, 0.3f);
        s.stretch = 1.8f;
        s.base = true;
        s.cools = true;
    }
    // Shockwave ring flat on the floor, out to the blast radius
    Sprite& ring = NewSprite(TexRing, true, x, 0.05f, z, 0.4f, radius * 2.2f, 0.32f, 0xffd8a0, 0.8f);
    ring.flat = true;
    // Rock and dirt thrown out
    Sprite& dirt = NewSprite(TexDirt, false, x, 0.5f, z, 0.8f, 2.4f, 0.5f, 0x6e5a48, 0.95f);
    dirt.lit = true;
    // Smoke: appears as the fire dies, rises, spreads, turns slowly and hangs
    for (int k = 0; k < 7; k++)
    {
        const float a = Rand(0.0f, 6.283f), d = Rand(0.1f, 0.5f);
        Sprite& s = NewSprite(TexSmoke1 + k % 4, false, x + cosf(a) * d, 0.8f, z + sinf(a) * d,
            0.7f, 2.0f + Rand(0.0f, 0.8f), Rand(1.4f, 2.2f), 0x3a3634, 0.8f);
        s.delay = Rand(0.05f, 0.18f);
        s.vx = cosf(a) * Rand(0.4f, 1.0f);
        s.vz = sinf(a) * Rand(0.4f, 1.0f);
        s.vy = Rand(0.5f, 1.0f);
        s.drag = 1.2f;
        s.spin = Rand(-0.6f, 0.6f);
        s.lit = true;
    }
    return true;
}

// Mining: a puff of grit off the rock
void VFX::BlockHit(float x, float z)
{
    if (!g_Settings.mining || !TexOn(TexDirtSmall))
        return;
    Sprite& d = NewSprite(TexDirtSmall, false, x, 0.6f, z, 0.25f, 0.65f, 0.35f, 0x7a6a5a, 0.75f);
    d.lit = true;
}

// A block breaks: a burst of rock, a cloud of stone dust, and on rare ore a flare and twinkles
void VFX::BlockBreak(float x, float z, uint32_t oreRgb, int grade)
{
    if (!g_Settings.mining || !TexOn(TexDirtBurst))
        return;
    Sprite& d = NewSprite(TexDirtBurst, false, x, 0.5f, z, 0.6f, 1.7f, 0.5f, 0x6e6258, 0.9f);
    d.lit = true;
    for (int k = 0; k < 2 && TexOn(TexSmoke3); k++)
    {
        Sprite& c = NewSprite(TexSmoke3, false, x + Rand(-0.2f, 0.2f), 0.5f, z + Rand(-0.2f, 0.2f),
            0.5f, 1.4f, Rand(0.9f, 1.3f), 0x8a8078, 0.55f);
        c.vy = 0.35f;
        c.spin = Rand(-0.8f, 0.8f);
        c.lit = true;
    }
    if (grade >= 2)
    {
        if (TexOn(TexCrystal))
            NewSprite(TexCrystal, true, x, 0.6f, z, 0.5f, 1.5f, 0.3f, Lighten(oreRgb), 1.0f);
        Glints(x, 0.5f, z, Lighten(oreRgb), 4 + grade * 2, 1.4f, 0.8f, 0.7f);
    }
}

// A glow and a puff in the monster's colour as it goes
void VFX::MonsterKilled(float x, float z, uint32_t gooRgb)
{
    if (!g_Settings.monsterDeath || !TexOn(TexGlow))
        return;
    NewSprite(TexGlow, true, x, 0.4f, z, 0.3f, 1.3f, 0.25f, gooRgb, 0.9f);
    if (TexOn(TexSmoke3))
    {
        Sprite& c = NewSprite(TexSmoke3, false, x, 0.4f, z, 0.5f, 1.3f, 0.8f, gooRgb, 0.6f);
        c.vy = 0.4f;
        c.spin = Rand(-1.0f, 1.0f);
        c.lit = true;
    }
}

// A soft swirl at the feet and twinkles rising around the player
void VFX::Heal(float x, float z)
{
    if (!g_Settings.levelUpHeal || !TexOn(TexTwirl))
        return;
    Sprite& t = NewSprite(TexTwirl, true, x, 0.06f, z, 0.6f, 1.6f, 0.6f, 0xff9c8c, 0.7f);
    t.flat = true;
    t.spin = 5.0f;
    Glints(x, 0.4f, z, 0xffc2b8, 8, 0.5f, 1.4f, 0.8f);
}

// A spinning swirl on the floor, a flash and a column of twinkles
void VFX::LevelUp(float x, float z)
{
    if (!g_Settings.levelUpHeal || !TexOn(TexTwirl))
        return;
    Sprite& t = NewSprite(TexTwirl, true, x, 0.06f, z, 0.8f, 2.6f, 0.9f, 0xb9e07a, 0.8f);
    t.flat = true;
    t.spin = 6.0f;
    if (TexOn(TexGlow))
        NewSprite(TexGlow, true, x, 0.8f, z, 0.5f, 2.2f, 0.35f, 0xd8f0a8, 0.8f);
    Glints(x, 0.3f, z, 0xd8f0a8, 14, 0.7f, 2.2f, 1.0f);
}

// The old slash band's head: a flare rides the blade tip and sheds twinkles
void VFX::SwingTip(float x, float z, uint32_t rgb, bool big)
{
    if (!g_Settings.swingTip || !g_Settings.textures)
        return;
    if (TexOn(TexFlare))
        NewSprite(TexFlare, true, x, 0.5f, z, big ? 0.9f : 0.65f, big ? 0.7f : 0.5f, 0.05f, rgb, 1.0f);
    Glints(x, 0.5f, z, rgb, big ? 3 : 2, 0.6f, 0.3f, 0.25f);
}

// Combo finisher: a shockwave on the floor out to the swing's reach
void VFX::FinisherRing(float x, float z, float reach, uint32_t rgb)
{
    if (!g_Settings.swingTip || !TexOn(TexRing))
        return;
    Sprite& ring = NewSprite(TexRing, true, x, 0.05f, z, 0.4f, reach * 2.3f, 0.3f, Lighten(rgb), 0.7f);
    ring.flat = true;
}

// ---- skills -----------------------------------------------------------------------------------

namespace
{
    // Defined further down with the fire effects; MeteorMark uses it first
    void Embers(float x, float y, float z, int count, float spread, float delay);
}

namespace
{
    float g_LastCast = -10.0f;          // CastCircle: only one floor circle every 0.3 s (fast casters)

    // ---- 3D spikes: ice crystals and rock spikes that burst out of the floor (lit meshes made in
    // code). Without the lit shaders they fall back to the flat TexShard sprite.
    struct Spike3D
    {
        float x, z, height, radius;
        float out, tilt;                // leans tilt radians toward the out angle
        float yaw;
        float delay, t, life;
        bool  ice;
        int   shape;                    // rock: which of the rock meshes
        float r, g, b;
        bool  shattered;                // ice: glints thrown when it breaks
    };
    std::vector<Spike3D> g_Spikes;
    const int kMaxSpikes = 220;
    const int kRockShapes = 3;
    ID3D11Buffer* g_IceVB = nullptr;
    UINT g_IceCount = 0;
    ID3D11Buffer* g_RockVB[kRockShapes] = {};
    UINT g_RockCount[kRockShapes] = {};
    ID3D11VertexShader* g_LitVS = nullptr;
    ID3D11InputLayout* g_LitLayout = nullptr;
    ID3D11PixelShader* g_LitPS = nullptr;

    // A flat-shaded triangle whose front faces away from centre (the winding TileMap uses)
    void FlatTri(std::vector<VERTEX_3D>& out, XMFLOAT3 a, XMFLOAT3 b, XMFLOAT3 c, XMFLOAT3 centre)
    {
        const XMVECTOR va = XMLoadFloat3(&a), vb = XMLoadFloat3(&b), vc = XMLoadFloat3(&c);
        XMVECTOR n = XMVector3Normalize(XMVector3Cross(vb - va, vc - va));
        const XMVECTOR mid = (va + vb + vc) / 3.0f - XMLoadFloat3(&centre);
        if (XMVectorGetX(XMVector3Dot(n, mid)) < 0.0f)
        {
            std::swap(b, c);
            n = -n;
        }
        VERTEX_3D v{};
        XMStoreFloat3(&v.Normal, n);
        v.Diffuse = XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f);
        v.Position = a; out.push_back(v);
        v.Position = b; out.push_back(v);
        v.Position = c; out.push_back(v);
    }

    // A spike from rings of points: base ring at y0, a middle ring, a tip (all in unit space, y 0..1)
    void SpikeMesh(std::vector<VERTEX_3D>& out, const std::vector<XMFLOAT3>& base, const std::vector<XMFLOAT3>& mid,
                   XMFLOAT3 tip)
    {
        const int n = (int)base.size();
        for (int k = 0; k < n; k++)
        {
            const int j = (k + 1) % n;
            const XMFLOAT3 c1(0.0f, (base[k].y + mid[k].y) * 0.5f, 0.0f);
            FlatTri(out, base[k], mid[k], mid[j], c1);
            FlatTri(out, base[k], mid[j], base[j], c1);
            FlatTri(out, mid[k], tip, mid[j], XMFLOAT3(0.0f, mid[k].y * 0.8f, 0.0f));
        }
    }

    void BuildSpikeMeshes()
    {
        std::vector<VERTEX_3D> v;
        // Ice: a six-sided crystal, straight sides, a long point
        {
            std::vector<XMFLOAT3> base, mid;
            for (int k = 0; k < 6; k++)
            {
                const float a = k * XM_2PI / 6.0f;
                base.push_back(XMFLOAT3(cosf(a), -0.05f, sinf(a)));
                mid.push_back(XMFLOAT3(cosf(a) * 0.85f, 0.6f, sinf(a) * 0.85f));
            }
            SpikeMesh(v, base, mid, XMFLOAT3(0.0f, 1.0f, 0.0f));
            g_IceCount = (UINT)v.size();
            D3D11_BUFFER_DESC bd{};
            bd.Usage = D3D11_USAGE_DEFAULT;
            bd.ByteWidth = sizeof(VERTEX_3D) * g_IceCount;
            bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            D3D11_SUBRESOURCE_DATA sd{};
            sd.pSysMem = v.data();
            Renderer::GetDevice()->CreateBuffer(&bd, &sd, &g_IceVB);
        }
        // Rock: lumpy five or six-sided spikes, the middle and the tip off centre
        std::mt19937 rng(0x5E0Cu);
        std::uniform_real_distribution<float> u(-1.0f, 1.0f);
        for (int s = 0; s < kRockShapes; s++)
        {
            v.clear();
            const int n = 5 + s % 2;
            std::vector<XMFLOAT3> base, mid;
            const float mx = u(rng) * 0.12f, mz = u(rng) * 0.12f;
            for (int k = 0; k < n; k++)
            {
                const float a = k * XM_2PI / n + u(rng) * 0.25f;
                const float rb = 1.0f + u(rng) * 0.18f, rm = 0.58f + u(rng) * 0.12f;
                base.push_back(XMFLOAT3(cosf(a) * rb, -0.08f, sinf(a) * rb));
                mid.push_back(XMFLOAT3(mx + cosf(a) * rm, 0.42f + u(rng) * 0.08f, mz + sinf(a) * rm));
            }
            SpikeMesh(v, base, mid, XMFLOAT3(mx * 1.6f + u(rng) * 0.08f, 1.0f, mz * 1.6f + u(rng) * 0.08f));
            g_RockCount[s] = (UINT)v.size();
            D3D11_BUFFER_DESC bd{};
            bd.Usage = D3D11_USAGE_DEFAULT;
            bd.ByteWidth = sizeof(VERTEX_3D) * g_RockCount[s];
            bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            D3D11_SUBRESOURCE_DATA sd{};
            sd.pSysMem = v.data();
            Renderer::GetDevice()->CreateBuffer(&bd, &sd, &g_RockVB[s]);
        }
    }

    bool Spikes3DReady() { return g_LitVS && g_LitPS && g_LitLayout && g_IceVB && g_RockVB[0]; }

    // One spike out of the floor at (x, z), leaning tilt radians toward the out angle. Ice is a
    // glowing crystal (with two small ones at its foot); rock is lit stone.
    void Spike(bool ice, float x, float z, float length, float thick, float out, float tilt, float delay, float life, uint32_t rgb)
    {
        if (!Spikes3DReady())
        {
            // flat fallback: the TexShard sprite, leaning on screen
            Sprite& s = NewSprite(VFX::TexShard, ice, x, 0.0f, z, thick * 0.15f, thick, life, rgb, ice ? 0.9f : 1.0f);
            s.angle = XM_PIDIV2 - cosf(out) * tilt;
            s.stretch = length / thick;
            s.base = true;
            s.delay = delay;
            s.pop = 0.14f;
            s.hold = true;
            s.lit = !ice;
            s.fadeIn = 0.0f;
            return;
        }
        auto add = [&](float px, float pz, float h, float r, float o, float t, float d)
        {
            Spike3D sp{};
            sp.x = px; sp.z = pz; sp.height = h; sp.radius = r;
            sp.out = o; sp.tilt = t;
            sp.yaw = Rand(0.0f, XM_2PI);
            sp.delay = d; sp.t = 0.0f; sp.life = life;
            sp.ice = ice;
            sp.shape = (int)Rand(0.0f, kRockShapes - 0.01f);
            Rgb(rgb, sp.r, sp.g, sp.b);
            if ((int)g_Spikes.size() < kMaxSpikes)
                g_Spikes.push_back(sp);
            else
                g_Spikes[(size_t)Rand(0.0f, kMaxSpikes - 0.01f)] = sp;
        };
        add(x, z, length, thick * (ice ? 0.42f : 0.62f), out, tilt, delay);
        if (ice)
            for (int k = 0; k < 2; k++)
            {
                const float a = out + (k ? 1.3f : -1.3f) + Rand(-0.3f, 0.3f);
                add(x + cosf(a) * thick * 0.45f, z + sinf(a) * thick * 0.45f, length * Rand(0.35f, 0.55f),
                    thick * 0.24f, a, std::min(1.35f, tilt + 0.4f), delay + 0.03f);
            }
    }

    void UpdateSpikes(float dt)
    {
        for (size_t i = 0; i < g_Spikes.size();)
        {
            Spike3D& s = g_Spikes[i];
            if (s.delay > 0.0f)
            {
                s.delay -= dt;
                i++;
                continue;
            }
            s.t += dt;
            const float k = s.t / s.life;
            if (s.ice && !s.shattered && k > 0.72f)
            {
                s.shattered = true;         // the crystal breaks: a burst of ice twinkles
                Glints(s.x, s.height * 0.5f, s.z, 0xd8f2ff, 2, 1.2f, 0.4f, 0.4f);
            }
            if (k >= 1.0f)
            {
                g_Spikes[i] = g_Spikes.back();
                g_Spikes.pop_back();
                continue;
            }
            i++;
        }
    }

    // Lit, solid meshes (depth written), drawn before the see-through sprites
    void DrawSpikes()
    {
        if (g_Spikes.empty() || !Spikes3DReady())
            return;
        ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
        ctx->IASetInputLayout(g_LitLayout);
        ctx->VSSetShader(g_LitVS, NULL, 0);
        ctx->PSSetShader(g_LitPS, NULL, 0);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        UINT stride = sizeof(VERTEX_3D), offset = 0;
        MATERIAL m{};
        m.Ambient = XMFLOAT4(1, 1, 1, 1);
        m.TextureEnable = FALSE;
        for (const Spike3D& s : g_Spikes)
        {
            if (s.delay > 0.0f)
                continue;
            const float k = s.t / s.life;
            // bursts out (fast, a little overshoot), holds, then ice shrinks away and rock sinks back
            const float e = std::min(1.0f, k / 0.12f);
            float rise = 1.0f - (1.0f - e) * (1.0f - e) * (1.0f - e);
            if (k < 0.12f)
                rise *= 1.0f + 0.12f * sinf(e * XM_PI);
            float width = 1.0f, sink = 0.0f;
            if (s.ice && k > 0.72f)
            {
                const float f = (k - 0.72f) / 0.28f;
                rise *= 1.0f - f;
                width = 1.0f - f * 0.7f;
            }
            else if (!s.ice && k > 0.65f)
                sink = s.height * (k - 0.65f) / 0.35f;
            if (rise <= 0.01f || !Culling::SphereVisible(s.x, s.height * 0.5f, s.z, s.height))
                continue;
            const XMVECTOR axis = XMVectorSet(sinf(s.out), 0.0f, -cosf(s.out), 0.0f);    // up x out: + tilt leans outward
            const XMMATRIX world = XMMatrixScaling(s.radius * width, s.height * rise, s.radius * width) *
                XMMatrixRotationY(s.yaw) * XMMatrixRotationAxis(axis, s.tilt) *
                XMMatrixTranslation(s.x, -sink - (s.ice ? s.radius * width * sinf(s.tilt) * 0.5f : 0.0f), s.z);   // tilted ice: foot under the floor
            Renderer::SetWorldMatrix(world);
            if (s.ice)
            {
                // pale glassy blue that glows from inside (blooms), facets catch the lamp
                m.Diffuse = XMFLOAT4(0.62f + s.r * 0.2f, 0.85f + s.g * 0.1f, 1.0f, 1.0f);
                m.Emission = XMFLOAT4(s.r * 0.25f, s.g * 0.45f, s.b * 0.7f, 0.0f);
                ctx->IASetVertexBuffers(0, 1, &g_IceVB, &stride, &offset);
                Renderer::SetMaterial(m);
                ctx->Draw(g_IceCount, 0);
            }
            else
            {
                m.Diffuse = XMFLOAT4(s.r, s.g, s.b, 1.0f);
                m.Emission = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);
                ctx->IASetVertexBuffers(0, 1, &g_RockVB[s.shape], &stride, &offset);
                Renderer::SetMaterial(m);
                ctx->Draw(g_RockCount[s.shape], 0);
            }
        }
    }
}

// The rune circle: the big one turning one way, a smaller copy turning the other, twinkles rising
void VFX::MagicCircle(float x, float z, float radius, uint32_t rgb, float life)
{
    if (!g_Settings.magicCircles || !TexOn(TexMagic))
        return;
    const float d = radius * 2.0f * g_Settings.skillSize;
    Sprite& a = NewSprite(TexMagic, true, x, 0.04f, z, d * 0.55f, d, life, rgb, 0.85f);
    a.flat = true;
    a.spin = 1.1f;
    a.pop = 0.25f;
    a.hold = true;
    Sprite& b = NewSprite(TexMagic, true, x, 0.05f, z, d * 0.3f, d * 0.55f, life, Lighten(rgb), 0.6f);
    b.flat = true;
    b.spin = -2.2f;
    b.pop = 0.3f;
    b.hold = true;
    if (TexOn(TexGlow))
    {
        Sprite& g = NewSprite(TexGlow, true, x, 0.06f, z, d * 0.4f, d * 0.9f, life * 0.8f, rgb, 0.35f);
        g.flat = true;
    }
    Glints(x, 0.1f, z, Lighten(rgb), 4 + (int)(radius * 4.0f), radius * 0.7f, 1.3f, life);
}

// A bolt cast: a rune circle standing up in front of the staff, facing where the bolt goes (the
// bolt flies out through it), and a flare at its centre. Fast casters: one circle every 0.15 s.
void VFX::CastCircle(float x, float z, float angle, uint32_t rgb)
{
    if (!g_Settings.magicCircles || !g_Instance)
        return;
    const float fx = x + cosf(angle) * 0.7f, fz = z + sinf(angle) * 0.7f;
    const float y = 0.75f;
    if ((g_Clock - g_LastCast > 0.15f || g_Clock < g_LastCast) && TexOn(TexMagic))
    {
        const float d = 1.0f * g_Settings.skillSize;
        const float life = 0.2f;        // gone quickly: a flash of runes as the bolt leaves
        Sprite& a = NewSprite(TexMagic, true, fx, y, fz, d * 0.4f, d, life, rgb, 0.9f);
        a.upright = true;
        a.yaw = angle;
        a.spin = 4.0f;
        a.pop = 0.35f;
        Sprite& b = NewSprite(TexMagic, true, fx + cosf(angle) * 0.12f, y, fz + sinf(angle) * 0.12f,
            d * 0.2f, d * 0.55f, life, Lighten(rgb), 0.7f);
        b.upright = true;
        b.yaw = angle;
        b.spin = -6.0f;
        b.pop = 0.35f;
        g_LastCast = g_Clock;
    }
    if (TexOn(TexFlare))
        NewSprite(TexFlare, true, fx, y, fz, 0.3f, 0.9f * g_Settings.skillSize, 0.14f, Lighten(rgb), 1.0f);
    if (g_Settings.staffFx && TexOn(TexGlint))
        for (int k = 0; k < 5; k++)
        {
            // sparkles thrown forward off the circle with the shot
            const float a = angle + Rand(-0.6f, 0.6f), sp = Rand(1.5f, 3.5f);
            Sprite& g = NewSprite(TexGlint, true, fx, y + Rand(-0.15f, 0.15f), fz, Rand(0.12f, 0.2f), 0.04f, Rand(0.25f, 0.4f),
                k & 1 ? 0xffffff : Lighten(rgb), 1.0f);
            g.vx = cosf(a) * sp;
            g.vz = sinf(a) * sp;
            g.vy = Rand(-0.3f, 0.5f);
            g.drag = 3.0f;
            g.spin = Rand(-8.0f, 8.0f);
        }
}

// Blink: a circle where you left and where you land, and a line of twinkles between them
void VFX::BlinkFx(float fromX, float fromZ, float toX, float toZ)
{
    const uint32_t violet = 0xb090ff;
    MagicCircle(fromX, fromZ, 0.75f, violet, 0.5f);
    MagicCircle(toX, toZ, 0.75f, violet, 0.6f);
    if (!g_Settings.magicCircles)
        return;
    for (int k = 1; k < 6; k++)
    {
        const float t = k / 6.0f;
        Glints(fromX + (toX - fromX) * t, 0.6f, fromZ + (toZ - fromZ) * t, 0xd8c8ff, 2, 0.3f, 0.4f, 0.4f);
    }
    if (TexOn(TexLight))
        NewSprite(TexLight, true, toX, 0.6f, toZ, 0.4f, 1.6f * g_Settings.skillSize, 0.18f, violet, 0.9f);
}

// Meteor: the circle marks the spot while a fireball falls onto it (time = until it lands)
void VFX::MeteorMark(float x, float z, float radius, float time)
{
    MagicCircle(x, z, radius, 0xff7030, time + 0.15f);
    if (!g_Settings.stormFx || !TexOn(TexFire1))
        return;
    const float h = 6.0f;
    for (int k = 0; k < 3; k++)
    {
        Sprite& f = NewSprite(k == 1 ? TexFire2 : TexFire1, true, x - 1.2f, h + k * 0.25f, z + 0.6f,
            0.9f - k * 0.2f, 1.3f - k * 0.25f, time, 0xffb050, 1.0f - k * 0.25f);
        f.vx = 1.2f / time;
        f.vy = -(h + k * 0.25f - 0.4f) / time;
        f.vz = -0.6f / time;
        f.spin = Rand(-4.0f, 4.0f);
        f.fadeIn = 0.0f;
        f.delay = k * 0.03f;
    }
    // a trail of flame and smoke left along the fall, each piece appearing as the fireball passes
    const int steps = 12;
    for (int k = 0; k < steps; k++)
    {
        const float t = (float)k / steps;
        const float px = x - 1.2f + 1.2f * t, py = h - (h - 0.4f) * t, pz = z + 0.6f - 0.6f * t;
        Sprite& f = NewSprite(k & 1 ? TexFire1 : TexFire2, true, px, py, pz, 0.7f, 0.15f, 0.3f, 0xffa040, 0.85f);
        f.delay = t * time;
        f.spin = Rand(-5.0f, 5.0f);
        f.cools = true;
        f.fadeIn = 0.0f;
        if (k % 3 == 0 && TexOn(TexSmoke2))
        {
            Sprite& sm = NewSprite(TexSmoke1 + k % 4, false, px, py, pz, 0.4f, 1.1f, 0.9f, 0x3a3634, 0.5f);
            sm.delay = t * time;
            sm.vy = 0.3f;
            sm.spin = Rand(-1.0f, 1.0f);
            sm.lit = true;
        }
    }
    // when it lands: a ring of flames left burning round the crater, embers
    if (TexOn(TexLick1))
        for (int k = 0; k < 10; k++)
        {
            const float a = k * XM_2PI / 10 + Rand(-0.2f, 0.2f), d = radius * Rand(0.5f, 0.85f);
            Sprite& l = NewSprite(k & 1 ? TexLick2 : TexLick1, true, x + cosf(a) * d, 0.0f, z + sinf(a) * d,
                0.2f, Rand(0.6f, 0.9f) * g_Settings.skillSize, Rand(0.6f, 0.9f), 0xffa040, 1.0f);
            l.angle = XM_PIDIV2 + Rand(-0.2f, 0.2f);
            l.stretch = 1.4f;
            l.base = true;
            l.cools = true;
            l.delay = time + Rand(0.0f, 0.1f);
        }
    Embers(x, 0.3f, z, 10, radius * 0.5f, time);
}

// Ice Nova: a frost circle, rings of ice spikes shooting out of the floor from the centre outward,
// frost mist rolling out, shards flying and a cold flash
namespace
{
    // Defined further down with the other frost effects; Ice Nova uses them first
    void Snow(float x, float y, float z, float spread, int count, float delay);
    void FrostPatch(float x, float z, float size, float life, float delay);
}

void VFX::IceNova(float x, float z, float radius)
{
    if (!g_Settings.iceFx || !TexOn(TexShard))
        return;
    const float S = g_Settings.skillSize;
    const uint32_t ice = 0x9ad8ff;
    if (TexOn(TexMagic))
    {
        Sprite& c = NewSprite(TexMagic, true, x, 0.04f, z, radius * 1.2f, radius * 2.1f * S, 0.8f, 0x70c8ff, 0.7f);
        c.flat = true;
        c.spin = 0.6f;
        c.pop = 0.2f;
        c.hold = true;
    }
    // The ice bursts out from the centre: a star of crystals at the caster's feet pointing out
    // along the floor, then rings further out, each a little later and standing a little more
    // upright, all pointing away from the centre, so it reads as one wave of ice spreading out
    const int rings = 4;
    for (int ring = 0; ring < rings; ring++)
    {
        const float f = (float)ring / (rings - 1);                  // 0 centre .. 1 edge
        const int n = 6 + ring * 4;
        const float rr = radius * (0.12f + 0.78f * f);
        const float tilt = 1.2f - 0.45f * f;                        // flat out at the centre, steeper at the edge
        for (int k = 0; k < n; k++)
        {
            const float a = k * XM_2PI / n + Rand(-0.12f, 0.12f) + ring * 0.4f;
            const float d = rr * Rand(0.9f, 1.08f);
            const float len = (0.55f + 0.5f * f) * Rand(0.85f, 1.2f) * S;
            Spike(true, x + cosf(a) * d, z + sinf(a) * d, len, Rand(0.2f, 0.3f) * S,
                a, tilt + Rand(-0.08f, 0.08f), 0.03f + f * 0.22f, 0.95f - f * 0.1f, ice);
        }
    }
    if (TexOn(TexLight))
        NewSprite(TexLight, true, x, 0.6f, z, 0.6f, radius * 1.6f * S, 0.22f, 0xc8ecff, 1.0f);
    for (int k = 0; k < 10 && TexOn(TexSmoke2); k++)
    {
        const float a = Rand(0.0f, XM_2PI);
        Sprite& m = NewSprite(TexSmoke1 + k % 4, true, x, 0.25f, z, 0.6f, 1.6f * S, Rand(0.7f, 1.0f), 0x5aa8e0, 0.35f);
        m.vx = cosf(a) * radius * 1.4f;
        m.vz = sinf(a) * radius * 1.4f;
        m.drag = 2.2f;
        m.spin = Rand(-1.0f, 1.0f);
    }
    for (int k = 0; k < 12 && TexOn(TexCrystal); k++)
    {
        const float a = Rand(0.0f, XM_2PI);
        Sprite& c = NewSprite(TexCrystal, true, x, 0.5f, z, Rand(0.15f, 0.3f), 0.05f, Rand(0.5f, 0.8f), 0xd8f2ff, 1.0f);
        c.vx = cosf(a) * Rand(2.0f, 4.5f);
        c.vz = sinf(a) * Rand(2.0f, 4.5f);
        c.vy = Rand(1.0f, 2.5f);
        c.drag = 1.8f;
        c.spin = Rand(-8.0f, 8.0f);
    }
    // the floor frosts over behind the wave, and snow drifts down over it
    FrostPatch(x, z, radius * 2.2f * S, 1.6f, 0.1f);
    Snow(x, 1.4f, z, radius * 0.7f * S, 10, 0.15f);
}

// A few ice spikes in a tight cluster, a crystal flash and mist (dash start, a freeze)
void VFX::IceBurst(float x, float z, float size)
{
    if (!g_Settings.iceFx || !TexOn(TexShard))
        return;
    const float S = g_Settings.skillSize * size;
    for (int k = 0; k < 5; k++)
    {
        const float a = Rand(0.0f, XM_2PI), d = Rand(0.05f, 0.35f) * S;
        Spike(true, x + cosf(a) * d, z + sinf(a) * d, Rand(0.4f, 0.75f) * S, Rand(0.16f, 0.24f) * S,
            a, 0.5f, Rand(0.0f, 0.05f), 0.7f, 0x9ad8ff);
    }
    if (TexOn(TexCrystal))
        NewSprite(TexCrystal, true, x, 0.5f, z, 0.3f, 1.1f * S, 0.3f, 0xd8f2ff, 1.0f);
    Glints(x, 0.4f, z, 0xd8f2ff, 5, 1.0f, 0.6f, 0.5f);
}

namespace
{
    const uint32_t kIce      = 0x9ad8ff;        // crystals
    const uint32_t kIceWhite = 0xd8f2ff;        // sparkles, snow
    const uint32_t kIceMist  = 0x5aa8e0;        // cold mist
    const uint32_t kFrostFloor = 0xc0e8ff;      // the frost left on the floor

    // Snowflakes drifting down and settling
    void Snow(float x, float y, float z, float spread, int count, float delay)
    {
        if (!TexOn(VFX::TexGlint))
            return;
        for (int k = 0; k < count; k++)
        {
            Sprite& f = NewSprite(VFX::TexGlint, true, x + Rand(-spread, spread), y + Rand(0.0f, 0.4f),
                z + Rand(-spread, spread), Rand(0.08f, 0.14f), Rand(0.06f, 0.1f), Rand(0.9f, 1.4f), kIceWhite, 0.9f);
            f.vx = Rand(-0.25f, 0.25f);
            f.vz = Rand(-0.25f, 0.25f);
            f.vy = -Rand(0.4f, 0.8f);
            f.spin = Rand(-2.0f, 2.0f);
            f.delay = delay + Rand(0.0f, 0.3f);
        }
    }

    // Shards of ice flung out in arcs; they land and glint
    void Shards(float x, float y, float z, int count, float speed, float delay)
    {
        if (!TexOn(VFX::TexCrystal))
            return;
        for (int k = 0; k < count; k++)
        {
            const float a = Rand(0.0f, XM_2PI), sp = speed * Rand(0.4f, 1.0f);
            Sprite& c = NewSprite(VFX::TexCrystal, true, x, y, z, Rand(0.16f, 0.28f), Rand(0.1f, 0.16f),
                Rand(0.7f, 1.0f), k & 1 ? kIce : kIceWhite, 1.0f);
            c.vx = cosf(a) * sp;
            c.vz = sinf(a) * sp;
            c.vy = Rand(2.0f, 4.0f);
            c.fall = 12.0f;
            c.spin = Rand(-10.0f, 10.0f);
            c.delay = delay;
        }
    }

    // A patch of frost on the floor that lingers and melts away
    void FrostPatch(float x, float z, float size, float life, float delay)
    {
        if (!TexOn(VFX::TexGlow))
            return;
        Sprite& p = NewSprite(VFX::TexGlow, false, x, 0.025f, z, size * 0.4f, size, life, kFrostFloor, 0.55f);
        p.flat = true;
        p.pop = 0.2f;
        p.hold = true;
        p.delay = delay;
        Sprite& g = NewSprite(VFX::TexGlow, true, x, 0.03f, z, size * 0.3f, size * 0.8f, life * 0.5f, 0x70c8ff, 0.35f);
        g.flat = true;
        g.pop = 0.2f;
        g.delay = delay;
    }
}

// A frost bolt in flight: an icy glowing head with a crystal in it, cold mist peeling off,
// snowflakes and sparkles left drifting behind
void VFX::FrostTrail(float x, float z, float vx, float vz)
{
    if (!g_Settings.iceFx || !TexOn(TexGlow))
        return;
    const float S = g_Settings.skillSize;
    NewSprite(TexGlow, true, x, 0.55f, z, 0.4f * S, 0.3f * S, 0.06f, 0x70c8ff, 1.0f);
    if (TexOn(TexCrystal))
    {
        Sprite& c = NewSprite(TexCrystal, true, x, 0.55f, z, 0.3f * S, 0.25f * S, 0.06f, kIceWhite, 1.0f);
        c.spin = 6.0f;
    }
    if (TexOn(TexSmoke1))
    {
        Sprite& m = NewSprite(TexSmoke1 + (int)Rand(0.0f, 3.99f), true, x - vx * 0.02f, 0.55f, z - vz * 0.02f,
            0.15f * S, 0.45f * S, Rand(0.3f, 0.4f), kIceMist, 0.3f);
        m.vx = -vx * 0.1f;
        m.vz = -vz * 0.1f;
        m.vy = -0.2f;
        m.drag = 3.0f;
        m.spin = Rand(-2.0f, 2.0f);
    }
    if (Rand(0.0f, 1.0f) < 0.4f)
        Snow(x, 0.45f, z, 0.08f, 1, 0.0f);
}

// Where frost lands: a ring of frost spreading over the floor, a small cluster of ice, shards, a cold puff
void VFX::FrostBurst(float x, float z, float size)
{
    if (!g_Settings.iceFx || !TexOn(TexGlow))
        return;
    const float S = g_Settings.skillSize * size;
    if (TexOn(TexRing))
    {
        Sprite& r = NewSprite(TexRing, true, x, 0.04f, z, 0.2f, 1.6f * S, 0.4f, 0x9ad8ff, 0.8f);
        r.flat = true;
    }
    FrostPatch(x, z, 1.3f * S, 1.4f, 0.0f);
    for (int k = 0; k < 3 && TexOn(TexShard); k++)
    {
        const float a = k * XM_2PI / 3 + Rand(-0.5f, 0.5f), d = Rand(0.05f, 0.2f) * S;
        Spike(true, x + cosf(a) * d, z + sinf(a) * d, Rand(0.3f, 0.5f) * S, Rand(0.14f, 0.2f) * S, a, 0.55f,
            0.0f, 0.6f, kIce);
    }
    Shards(x, 0.4f, z, (int)(4 + 3 * size), 1.6f * S, 0.0f);
    if (TexOn(TexSmoke1))
        for (int k = 0; k < 3; k++)
        {
            const float a = Rand(0.0f, XM_2PI);
            Sprite& m = NewSprite(TexSmoke1 + k, true, x, 0.25f, z, 0.3f * S, 0.9f * S, 0.6f, kIceMist, 0.35f);
            m.vx = cosf(a) * 1.2f;
            m.vz = sinf(a) * 1.2f;
            m.drag = 2.5f;
            m.spin = Rand(-1.0f, 1.0f);
        }
    Snow(x, 0.9f, z, 0.4f * S, 4, 0.05f);
}

// A monster freezes solid: ice crystals close up around it and hold for the freeze, then break
void VFX::FreezeEncase(float x, float z, float height, float radius, float seconds)
{
    if (!g_Settings.iceFx || !TexOn(TexShard))
        return;
    const float h = std::max(0.5f, height);
    const int n = 5;                    // each is 3 meshes: keeps room in the spike pool for several at once
    for (int k = 0; k < n; k++)
    {
        const float a = k * XM_2PI / n + Rand(-0.2f, 0.2f), d = radius * Rand(0.55f, 0.8f);
        // leaning in toward the monster, tall enough to cover it
        Spike(true, x + cosf(a) * d, z + sinf(a) * d, h * Rand(0.8f, 1.15f), Rand(0.22f, 0.32f) * h,
            a + XM_PI, 0.3f + Rand(-0.08f, 0.08f), Rand(0.0f, 0.06f), seconds + 0.2f, kIce);
    }
    if (TexOn(TexCrystal))
        NewSprite(TexCrystal, true, x, h * 0.5f, z, 0.3f, 1.2f * h, 0.3f, kIceWhite, 1.0f);
    FrostPatch(x, z, radius * 2.6f, seconds + 0.4f, 0.0f);
    Glints(x, h * 0.6f, z, kIceWhite, 6, 1.0f, 0.5f, 0.5f);
}

// A frozen monster shatters: shards everywhere, a cold flash, mist rolling out, snow settling
void VFX::IceShatter(float x, float z, float size)
{
    if (!g_Settings.iceFx || !TexOn(TexGlow))
        return;
    const float S = g_Settings.skillSize * size;
    if (TexOn(TexLight))
        NewSprite(TexLight, true, x, 0.6f, z, 0.4f, 1.8f * S, 0.18f, 0xc8ecff, 1.0f);
    Shards(x, 0.6f, z, 14, 3.0f * S, 0.0f);
    Glints(x, 0.6f, z, kIceWhite, 8, 2.5f, 0.8f, 0.6f);
    if (TexOn(TexSmoke1))
        for (int k = 0; k < 6; k++)
        {
            const float a = k * XM_2PI / 6 + Rand(-0.3f, 0.3f);
            Sprite& m = NewSprite(TexSmoke1 + k % 4, true, x, 0.3f, z, 0.4f, 1.2f * S, 0.8f, kIceMist, 0.35f);
            m.vx = cosf(a) * 2.2f * S;
            m.vz = sinf(a) * 2.2f * S;
            m.drag = 2.5f;
            m.spin = Rand(-1.0f, 1.0f);
        }
    FrostPatch(x, z, 2.0f * S, 1.6f, 0.0f);
    Snow(x, 1.2f, z, 0.6f * S, 6, 0.1f);
}

// A chilled or slowed monster: cold mist curling off it and a snowflake now and then
void VFX::ChillFrost(float x, float z, float height)
{
    if (!g_Settings.iceFx || Rand(0.0f, 1.0f) > 0.1f)
        return;
    const float h = std::max(0.5f, height);
    if (TexOn(TexSmoke1))
    {
        Sprite& m = NewSprite(TexSmoke1 + (int)Rand(0.0f, 3.99f), true, x + Rand(-0.2f, 0.2f), h * Rand(0.3f, 0.7f),
            z + Rand(-0.15f, 0.15f), 0.15f, 0.5f * h, 0.6f, kIceMist, 0.25f);
        m.vy = -0.3f;
        m.spin = Rand(-1.0f, 1.0f);
    }
    Snow(x, h * 0.9f, z, 0.2f, 1, 0.0f);
}

// Rock spikes bursting out of the floor (in a ring, or scattered over the radius), with a crack
// wave, a dirt burst and dust
namespace
{
    const uint32_t kEarthCrack = 0x241a12;      // cracks in the floor
    const uint32_t kEarthDust  = 0xa08c6c;      // dust kicked up
    const uint32_t kEarthRock  = 0x7a6650;      // chunks of rock

    // A jagged crack racing over the floor from (x, z) along angle
    void Crack(float x, float z, float angle, float len, float width, float delay, float life)
    {
        if (!TexOn(VFX::TexZap))
            return;
        Sprite& c = NewSprite(VFX::TexZap, false, x, 0.035f, z, width, width, life, kEarthCrack, 1.0f);
        c.flat = true;
        c.base = true;
        c.angle = angle;
        c.stretch = len / width;
        c.pop = 0.12f;
        c.hold = true;
        c.flipV = Rand(0.0f, 1.0f) < 0.5f;
        c.delay = delay;
        c.fadeIn = 0.0f;
    }

    // Chunks of rock thrown up in arcs: they tumble, land and stay a moment
    void Chunks(float x, float y, float z, int count, float speed, float delay)
    {
        if (!TexOn(VFX::TexDirtSmall))
            return;
        for (int k = 0; k < count; k++)
        {
            const float a = Rand(0.0f, XM_2PI), sp = speed * Rand(0.4f, 1.0f);
            Sprite& c = NewSprite(VFX::TexDirtSmall, false, x, y, z, Rand(0.14f, 0.26f), Rand(0.14f, 0.24f),
                Rand(0.8f, 1.1f), k & 1 ? kEarthRock : 0x5e4e3e, 1.0f);
            c.vx = cosf(a) * sp;
            c.vz = sinf(a) * sp;
            c.vy = Rand(2.5f, 4.5f);
            c.fall = 14.0f;
            c.spin = Rand(-8.0f, 8.0f);
            c.lit = true;
            c.hold = true;
            c.delay = delay + Rand(0.0f, 0.04f);
            c.fadeIn = 0.0f;
        }
    }

    // A ring of dust rolling outward along the floor
    void DustRing(float x, float z, float radius, float delay, int count)
    {
        if (!TexOn(VFX::TexSmoke1))
            return;
        for (int k = 0; k < count; k++)
        {
            const float a = k * XM_2PI / count + Rand(-0.2f, 0.2f);
            Sprite& d = NewSprite(VFX::TexSmoke1 + k % 4, false, x + cosf(a) * radius * 0.3f, 0.2f,
                z + sinf(a) * radius * 0.3f, 0.3f, Rand(0.7f, 1.0f) * std::max(0.6f, radius * 0.6f), Rand(0.6f, 0.8f),
                kEarthDust, 0.6f);
            d.vx = cosf(a) * radius * 2.2f;
            d.vz = sinf(a) * radius * 2.2f;
            d.vy = 0.25f;
            d.drag = 3.0f;
            d.spin = Rand(-1.0f, 1.0f);
            d.lit = true;
            d.delay = delay;
        }
    }
}

void VFX::RockSpikes(float x, float z, float radius, int count, bool ring, float delay)
{
    if (!g_Settings.rockFx || !TexOn(TexShard))
        return;
    const float S = g_Settings.skillSize;
    static const uint32_t kRock[3] = { 0x8a7560, 0x6e5e4e, 0x9a8a78 };
    for (int k = 0; k < count; k++)
    {
        float a, d;
        if (ring)
        {
            a = k * XM_2PI / count + Rand(-0.12f, 0.12f);
            d = radius * Rand(0.75f, 1.0f);
        }
        else
        {
            a = Rand(0.0f, XM_2PI);
            d = radius * sqrtf(Rand(0.0f, 1.0f));
        }
        const float sx = x + cosf(a) * d, sz = z + sinf(a) * d;
        const float wait = delay + d * 0.07f;
        Spike(false, sx, sz, Rand(0.55f, 1.05f) * S, Rand(0.3f, 0.45f) * S, a, 0.25f + Rand(-0.1f, 0.15f),
            wait, Rand(0.75f, 0.95f), kRock[k % 3]);
        if (k % 2 == 0 && TexOn(TexDirtSmall))
        {
            Sprite& p = NewSprite(TexDirtSmall, false, sx, 0.25f, sz, 0.3f, 0.8f * S, 0.45f, 0x7a6a5a, 0.8f);
            p.delay = wait;
            p.lit = true;
        }
    }
    if (TexOn(TexRing))
    {
        Sprite& crack = NewSprite(TexRing, false, x, 0.04f, z, 0.3f, radius * 2.3f * S, 0.45f, 0x3a2e24, 0.9f);
        crack.flat = true;
        crack.delay = delay;
    }
    if (TexOn(TexDirtBurst))
    {
        Sprite& b = NewSprite(TexDirtBurst, false, x, 0.4f, z, 0.5f, std::min(2.2f, radius * 1.3f) * S, 0.5f, 0x6e6258, 0.9f);
        b.lit = true;
        b.delay = delay;
    }
    // cracks race out from the centre, rocks fly, dust rolls away along the floor
    const int cracks = ring ? 7 : 4;
    for (int k = 0; k < cracks; k++)
        Crack(x, z, k * XM_2PI / cracks + Rand(-0.3f, 0.3f), radius * Rand(0.9f, 1.25f) * S, 0.3f * S, delay, 1.1f);
    Chunks(x, 0.3f, z, std::min(10, 2 + count / 2), radius * 1.6f, delay + 0.03f);
    DustRing(x, z, radius * S, delay + 0.05f, ring ? 10 : 6);
}

// An axe or hammer blow lands in the floor: a short star of cracks, chips thrown up, a burst of dust
// and a little shake. A finisher splits the floor ahead along the swing and throws more.
void VFX::AxeChop(float x, float z, float angle, bool big, Elem elem)
{
    if (!g_Settings.axeFx)
        return;
    const float S = g_Settings.skillSize * (big ? 1.3f : 1.0f);
    for (int k = 0; k < (big ? 5 : 3); k++)
        Crack(x, z, angle + Rand(-1.3f, 1.3f), Rand(0.35f, 0.6f) * S, 0.2f * S, 0.0f, 0.8f);
    if (big)
        Crack(x, z, angle + Rand(-0.1f, 0.1f), 1.4f * S, 0.32f * S, 0.0f, 1.1f);
    Chunks(x, 0.15f, z, big ? 7 : 4, 1.4f * S, 0.0f);
    if (TexOn(TexDirtBurst))
    {
        Sprite& b = NewSprite(TexDirtBurst, false, x, 0.3f, z, 0.3f, (big ? 1.4f : 0.9f) * S, 0.4f, 0x7a6e60, 0.85f);
        b.lit = true;
    }
    DustRing(x, z, (big ? 0.8f : 0.5f) * S, 0.0f, big ? 8 : 5);
    if (elem != Elem::None && TexOn(TexGlow))
    {
        // a flash of the weapon's element where it bites
        Sprite& g = NewSprite(TexGlow, true, x, 0.06f, z, 0.3f, (big ? 1.3f : 0.8f) * S, 0.25f, kElem[(int)elem].color, 0.6f);
        g.flat = true;
    }
    Juice::Shake(big ? 0.12f : 0.05f);
}

// A hammer smashes into the floor: an impact star, a shockwave ring rolling out over the floor, a dark
// crater with cracks running out of it all round, rocks jumping, a ring of dust and a solid shake.
// A finisher sends a second ring and pushes a ring of small rock spikes up round the crater.
void VFX::HammerSmash(float x, float z, bool big, Elem elem)
{
    if (!g_Settings.hammerFx)
        return;
    const float S = g_Settings.skillSize * (big ? 1.35f : 1.0f);
    const uint32_t rgb = elem == Elem::None ? 0xfff0d0 : kElem[(int)elem].color;
    if (TexOn(TexStar1))
    {
        Sprite& f = NewSprite(TexStar1, true, x, 0.35f, z, 0.2f, 1.1f * S, 0.12f, 0xffffff, 1.0f);
        f.spin = 2.0f;
    }
    if (TexOn(TexHitRing))
        for (int k = 0; k < (big ? 2 : 1); k++)
        {
            Sprite& r = NewSprite(TexHitRing, true, x, 0.05f, z, 0.3f, (1.8f + 0.9f * k) * S, 0.3f + 0.08f * k, rgb, 0.8f);
            r.flat = true;
            r.delay = 0.07f * k;
        }
    if (TexOn(TexGlow))
    {
        // the crater: a dark dent that stays a moment
        Sprite& c = NewSprite(TexGlow, false, x, 0.03f, z, 0.3f, 0.9f * S, 1.0f, 0x1e160e, 0.8f);
        c.flat = true;
        c.pop = 0.1f;
        c.hold = true;
    }
    for (int k = 0; k < (big ? 8 : 6); k++)
        Crack(x, z, k * XM_2PI / (big ? 8 : 6) + Rand(-0.25f, 0.25f), Rand(0.5f, 0.85f) * S, 0.24f * S, 0.0f, 0.9f);
    Chunks(x, 0.2f, z, big ? 9 : 6, 1.8f * S, 0.0f);
    DustRing(x, z, (big ? 1.0f : 0.7f) * S, 0.02f, big ? 10 : 7);
    if (big && TexOn(TexShard))
        for (int k = 0; k < 6; k++)
        {
            const float a = k * XM_2PI / 6 + Rand(-0.2f, 0.2f), d = 0.55f * S;
            Spike(false, x + cosf(a) * d, z + sinf(a) * d, Rand(0.3f, 0.5f) * S, Rand(0.18f, 0.26f) * S, a, 0.35f,
                0.04f, 0.6f, k & 1 ? 0x8a7560 : 0x6e5e4e);
        }
    Juice::Shake(big ? 0.2f : 0.09f);
}

// The pickaxe's point bites the floor: a hot white glint where it strikes, stone sparks spraying
// up and bouncing, a few chips, a short star of cracks and a puff of dust. Lighter than the axe or
// hammer (it swings fast). A finisher bites harder: a crack runs on ahead, more sparks, a small shake.
void VFX::PickStrike(float x, float z, float angle, bool big)
{
    if (!g_Settings.pickaxeFx)
        return;
    const float S = g_Settings.skillSize * (big ? 1.25f : 1.0f);
    if (TexOn(TexGlint))
    {
        Sprite& g = NewSprite(TexGlint, true, x, 0.12f, z, 0.25f, 0.6f * S, 0.12f, 0xfff4d8, 1.0f);
        g.spin = 6.0f;
    }
    if (TexOn(TexGlow))
    {
        Sprite& h = NewSprite(TexGlow, true, x, 0.04f, z, 0.15f, 0.5f * S, 0.25f, 0xffb050, 0.6f);
        h.flat = true;
    }
    if (TexOn(TexGlow))
        for (int k = 0; k < (big ? 10 : 6); k++)
        {
            // stone sparks: thrown up and back toward the swinger, they fall and blink out
            const float a = angle + XM_PI + Rand(-1.4f, 1.4f), sp = Rand(1.0f, 2.6f) * S;
            Sprite& s = NewSprite(TexGlow, true, x, 0.1f, z, Rand(0.06f, 0.1f), 0.03f, Rand(0.3f, 0.5f),
                Rand(0.0f, 1.0f) < 0.5f ? 0xffe0a0 : 0xff9a40, 1.0f);
            s.vx = cosf(a) * sp;
            s.vz = sinf(a) * sp;
            s.vy = Rand(1.5f, 3.2f);
            s.fall = 12.0f;
        }
    for (int k = 0; k < 3; k++)
        Crack(x, z, angle + Rand(-1.2f, 1.2f), Rand(0.25f, 0.4f) * S, 0.16f * S, 0.0f, 0.7f);
    if (big)
        Crack(x, z, angle + Rand(-0.1f, 0.1f), 0.9f * S, 0.24f * S, 0.0f, 0.9f);
    Chunks(x, 0.1f, z, big ? 5 : 3, 1.1f * S, 0.0f);
    if (TexOn(TexSmoke1))
    {
        Sprite& d = NewSprite(TexSmoke1 + (int)Rand(0.0f, 3.99f), false, x, 0.12f, z, 0.15f, 0.5f * S, 0.45f, 0xa08c6c, 0.5f);
        d.vy = 0.3f;
        d.spin = Rand(-1.5f, 1.5f);
        d.lit = true;
    }
    if (big)
        Juice::Shake(0.06f);
}

// The pickaxe's own swing: an overhead chop. A bright arc traces the pick head's path in the
// vertical plane along angle, from up behind the shoulder over and down onto the point at reach.
// It dissolves from the top down, so the eye follows it into the strike. Replaces the sword flair.
void VFX::PickChop(float x, float z, float angle, float reach, bool big)
{
    if (!g_Settings.pickaxeFx || !TexOn(TexStreak))
        return;
    const float S = g_Settings.skillSize * (big ? 1.2f : 1.0f);
    const float fx = cosf(angle), fz = sinf(angle);
    const float cf = reach * 0.2f, cy = 0.25f, R = reach * 0.8f;     // the arc's centre and radius
    const float th0 = XMConvertToRadians(118.0f), th1 = XMConvertToRadians(-6.0f);
    const int segs = 9;
    auto at = [&](float t, float& px, float& py, float& pz)
    {
        const float th = th0 + (th1 - th0) * t, f = cf + cosf(th) * R;
        px = x + fx * f;
        pz = z + fz * f;
        py = cy + sinf(th) * R;
    };
    for (int k = 0; k < segs; k++)
    {
        const float t0 = (float)k / segs, t1 = (float)(k + 1) / segs;
        float ax, ay, az, bx, by, bz;
        at(t0, ax, ay, az);
        at(t1, bx, by, bz);
        // thin and dim at the top, thick and white-hot where it lands; the top goes first
        const float w = (0.05f + 0.13f * t1) * S, life = 0.06f + 0.16f * t1;
        Sprite& b = NewSprite(TexStreak, true, ax, ay, az, w, w, life, t1 > 0.7f ? 0xfff4d8 : 0xffd9a0, 0.5f + 0.5f * t1);
        b.beam = true;
        b.bx = bx; b.by = by; b.bz = bz;
        b.fadeIn = 0.0f;
        if (big)
        {
            // a warm glow band under the white line
            Sprite& g = NewSprite(TexStreak, true, ax, ay, az, w * 2.4f, w * 2.4f, life * 0.8f, 0xff9a40, 0.35f);
            g.beam = true;
            g.bx = bx; g.by = by; g.bz = bz;
            g.fadeIn = 0.0f;
        }
    }
    // speed lines falling with the blow, just behind the arc's lower half
    for (int k = 0; k < (big ? 3 : 2); k++)
    {
        float px, py, pz;
        at(Rand(0.55f, 0.85f), px, py, pz);
        const float side = Rand(-0.12f, 0.12f);
        px += -fz * side;
        pz += fx * side;
        Sprite& l = NewSprite(TexStreak, true, px, py + 0.35f, pz, 0.035f * S, 0.035f * S, 0.12f, 0xfff0d0, 0.7f);
        l.beam = true;
        l.bx = px; l.by = py; l.bz = pz;
        l.fadeIn = 0.0f;
    }
}

// The pick bites a block: sparks and chips in the ore's colour fly out of the face toward the
// swinger (angle points from the block back toward them). broken: a bigger spray and a flash in
// the ore's colour. locked (the pick is too weak): a dull grey clank, a few sparks, no chips.
void VFX::OreSparks(float x, float z, float angle, uint32_t rgb, bool broken, bool locked)
{
    if (!g_Settings.pickaxeFx)
        return;
    const float S = g_Settings.skillSize;
    const float y = 0.55f;
    if (TexOn(TexGlint))
    {
        Sprite& g = NewSprite(TexGlint, true, x, y, z, 0.2f, (locked ? 0.35f : 0.55f) * S, 0.12f,
            locked ? 0xc8c8c8 : 0xffffff, 1.0f);
        g.spin = 7.0f;
    }
    if (TexOn(TexGlow))
    {
        NewSprite(TexGlow, true, x, y, z, 0.2f, (broken ? 0.9f : 0.45f) * S, broken ? 0.3f : 0.18f,
            locked ? 0x9a9a9a : rgb, locked ? 0.4f : 0.7f);
        const int n = locked ? 4 : broken ? 12 : 7;
        for (int k = 0; k < n; k++)
        {
            const float a = angle + Rand(-1.1f, 1.1f), sp = Rand(1.2f, 3.0f) * S;
            const uint32_t c = locked ? (k & 1 ? 0xd0d0d0 : 0x8a8a8a) : (k % 3 == 0 ? 0xffffff : rgb);
            Sprite& s = NewSprite(TexGlow, true, x, y + Rand(-0.15f, 0.2f), z, Rand(0.06f, 0.11f), 0.03f,
                Rand(0.3f, 0.55f), c, 1.0f);
            s.vx = cosf(a) * sp;
            s.vz = sinf(a) * sp;
            s.vy = Rand(0.8f, 2.6f);
            s.fall = 11.0f;
        }
    }
    if (!locked && TexOn(TexDirtSmall))
        for (int k = 0; k < (broken ? 7 : 3); k++)
        {
            // chips of the ore itself, tumbling out and landing
            const float a = angle + Rand(-1.0f, 1.0f), sp = Rand(0.8f, 2.0f);
            Sprite& c = NewSprite(TexDirtSmall, false, x, y, z, Rand(0.1f, 0.18f), Rand(0.1f, 0.16f),
                Rand(0.7f, 1.0f), k & 1 ? rgb : 0x6e5e4e, 1.0f);
            c.vx = cosf(a) * sp;
            c.vz = sinf(a) * sp;
            c.vy = Rand(1.5f, 3.2f);
            c.fall = 14.0f;
            c.spin = Rand(-9.0f, 9.0f);
            c.lit = true;
            c.hold = true;
        }
    if (broken && TexOn(TexStar1))
    {
        Sprite& st = NewSprite(TexStar1, true, x, y, z, 0.3f, 1.0f * S, 0.2f, rgb, 0.9f);
        st.pop = 0.3f;
    }
}

// The pick lands on a monster: a sharp "clink" - a white star that pops and snaps away, a glint
// and stone-hard sparks spraying off it. big (a finisher): a larger star and a second ring of sparks.
void VFX::PickClink(float x, float y, float z, float angle, bool big)
{
    if (!g_Settings.pickaxeFx)
        return;
    const float S = g_Settings.skillSize * (big ? 1.3f : 1.0f);
    if (TexOn(TexStar1))
    {
        Sprite& st = NewSprite(TexStar1 + (int)Rand(0.0f, 1.99f), true, x, y, z, 0.2f, 0.75f * S, 0.14f, 0xffffff, 1.0f);
        st.pop = 0.25f;
        st.spin = Rand(-3.0f, 3.0f);
    }
    if (TexOn(TexGlint))
    {
        Sprite& g = NewSprite(TexGlint, true, x, y + 0.05f, z, 0.3f, 0.9f * S, 0.1f, 0xfff8e8, 1.0f);
        g.angle = 0.0f;
    }
    if (TexOn(TexStreak))
        for (int k = 0; k < (big ? 10 : 6); k++)
        {
            // sharp rays snapping out of the point, mostly back and up (static lines, gone in a blink)
            const float a = angle + XM_PI + Rand(-1.6f, 1.6f), len = Rand(0.25f, 0.45f) * S, up = Rand(-0.1f, 0.35f);
            Sprite& s = NewSprite(TexStreak, true, x, y, z, 0.05f * S, 0.05f * S, Rand(0.08f, 0.13f),
                k & 1 ? 0xffe6b0 : 0xffffff, 1.0f);
            s.beam = true;
            s.bx = x + cosf(a) * len; s.by = y + up; s.bz = z + sinf(a) * len;
            s.fadeIn = 0.0f;
        }
    if (TexOn(TexGlow))
        for (int k = 0; k < (big ? 6 : 3); k++)
        {
            const float a = Rand(0.0f, XM_2PI), sp = Rand(0.8f, 1.8f);
            Sprite& s = NewSprite(TexGlow, true, x, y, z, 0.08f, 0.03f, Rand(0.3f, 0.45f), 0xffb050, 1.0f);
            s.vx = cosf(a) * sp;
            s.vz = sinf(a) * sp;
            s.vy = Rand(1.5f, 2.8f);
            s.fall = 12.0f;
        }
}

// Earthsplitter: the floor splits open along the line, cracks branching off it, dust puffing up as
// the split runs, chunks thrown out of it
void VFX::Fissure(float ax, float az, float bx, float bz, float delay)
{
    if (!g_Settings.rockFx || !TexOn(TexZap))
        return;
    const float S = g_Settings.skillSize;
    const float dx = bx - ax, dz = bz - az, len = sqrtf(dx * dx + dz * dz);
    if (len < 0.01f)
        return;
    const float a = atan2f(dz, dx);
    const int segs = std::max(2, (int)(len / 0.8f));
    const float step = len / segs;
    for (int k = 0; k < segs; k++)
    {
        const float sx = ax + cosf(a) * step * k, sz = az + sinf(a) * step * k;
        const float wait = delay + 0.02f * k;
        Crack(sx, sz, a + Rand(-0.12f, 0.12f), step * 1.15f, 0.42f * S, wait, 1.3f);
        if (k % 2 == 1)
            Crack(sx, sz, a + (Rand(0.0f, 1.0f) < 0.5f ? 1.0f : -1.0f) * Rand(0.6f, 1.1f), step * Rand(0.5f, 0.8f),
                0.25f * S, wait + 0.03f, 1.0f);
        if (TexOn(TexSmoke1))
        {
            Sprite& d = NewSprite(TexSmoke1 + k % 4, false, sx, 0.2f, sz, 0.3f, 0.9f * S, 0.6f, kEarthDust, 0.55f);
            d.vy = 0.6f;
            d.spin = Rand(-1.0f, 1.0f);
            d.lit = true;
            d.delay = wait;
        }
        Chunks(sx, 0.1f, sz, 2, 1.0f, wait);
    }
}

// An earth bolt in flight: a trail of dust, now and then a pebble dropping off
void VFX::RockTrail(float x, float z, float vx, float vz)
{
    if (!g_Settings.rockFx || !TexOn(TexSmoke1))
        return;
    const float S = g_Settings.skillSize;
    Sprite& d = NewSprite(TexSmoke1 + (int)Rand(0.0f, 3.99f), false, x - vx * 0.02f, 0.5f, z - vz * 0.02f,
        0.15f * S, 0.45f * S, Rand(0.3f, 0.4f), kEarthDust, 0.45f);
    d.vx = -vx * 0.1f;
    d.vz = -vz * 0.1f;
    d.drag = 3.0f;
    d.spin = Rand(-2.0f, 2.0f);
    d.lit = true;
    if (Rand(0.0f, 1.0f) < 0.25f && TexOn(TexDirtSmall))
    {
        Sprite& p = NewSprite(TexDirtSmall, false, x, 0.5f, z, 0.12f, 0.12f, 0.7f, kEarthRock, 1.0f);
        p.vx = vx * 0.1f;
        p.vz = vz * 0.1f;
        p.fall = 12.0f;
        p.spin = Rand(-8.0f, 8.0f);
        p.lit = true;
        p.hold = true;
    }
}

// Where an earth bolt lands: a few rock spikes jut out, a crack star, chunks and dust
void VFX::RockBurst(float x, float z, float size)
{
    if (!g_Settings.rockFx || !TexOn(TexShard))
        return;
    const float S = g_Settings.skillSize * size;
    for (int k = 0; k < 4; k++)
    {
        const float a = k * XM_2PI / 4 + Rand(-0.4f, 0.4f), d = Rand(0.15f, 0.35f) * S;
        Spike(false, x + cosf(a) * d, z + sinf(a) * d, Rand(0.35f, 0.6f) * S, Rand(0.2f, 0.3f) * S, a, 0.4f,
            0.0f, Rand(0.6f, 0.8f), k & 1 ? 0x8a7560 : 0x6e5e4e);
    }
    for (int k = 0; k < 4; k++)
        Crack(x, z, k * XM_PIDIV2 + Rand(-0.4f, 0.4f), Rand(0.5f, 0.8f) * S, 0.22f * S, 0.0f, 0.9f);
    Chunks(x, 0.3f, z, 4, 1.4f * S, 0.0f);
    DustRing(x, z, 0.6f * S, 0.02f, 6);
}

// An earth weapon's hit: a puff of dust and a couple of chips knocked off
void VFX::EarthHit(float x, float z)
{
    if (!g_Settings.rockFx)
        return;
    if (TexOn(TexSmoke1))
    {
        Sprite& d = NewSprite(TexSmoke1 + (int)Rand(0.0f, 3.99f), false, x, 0.4f, z, 0.3f, 0.8f, 0.5f, kEarthDust, 0.5f);
        d.vy = 0.4f;
        d.spin = Rand(-1.5f, 1.5f);
        d.lit = true;
    }
    Chunks(x, 0.5f, z, 3, 1.2f, 0.0f);
}

namespace
{
    // One bolt between two points that flickers: a few short-lived beams one after another, each a
    // different bolt shape, plus a thin white-hot core that lasts the whole strike
    void Bolt(float ax, float ay, float az, float bx, float by, float bz, float width, float delay, float time,
              uint32_t rgb, int flickers)
    {
        if (!TexOn(VFX::TexZap))
            return;
        for (int f = 0; f < flickers; f++)
        {
            Sprite& s = NewSprite(f & 1 ? VFX::TexZap2 : VFX::TexZap, true, ax + Rand(-0.08f, 0.08f), ay,
                az + Rand(-0.08f, 0.08f), width, width, time / flickers * 1.3f, rgb, 1.0f);
            s.beam = true;
            s.bx = bx; s.by = by; s.bz = bz;
            s.flipV = Rand(0.0f, 1.0f) < 0.5f;
            s.delay = delay + f * time / flickers;
            s.fadeIn = 0.0f;
        }
        Sprite& core = NewSprite(VFX::TexZap, true, ax, ay, az, width * 0.45f, width * 0.45f, time, 0xffffff, 0.8f);
        core.beam = true;
        core.bx = bx; core.by = by; core.bz = bz;
        core.delay = delay;
        core.fadeIn = 0.0f;
    }

    // Where a strike lands: a white flash, a glow and a scorch on the floor, sparks bursting out
    void StrikeGround(float x, float z, float size, float delay, uint32_t rgb)
    {
        if (TexOn(VFX::TexLight))
        {
            Sprite& f = NewSprite(VFX::TexLight, true, x, 0.4f, z, 0.3f, 1.4f * size, 0.14f, 0xfff8e0, 1.0f);
            f.delay = delay;
        }
        if (TexOn(VFX::TexGlow))
        {
            Sprite& g = NewSprite(VFX::TexGlow, true, x, 0.05f, z, 0.4f, 1.6f * size, 0.35f, rgb, 0.7f);
            g.flat = true;
            g.delay = delay;
        }
        if (TexOn(VFX::TexRing))
        {
            Sprite& r = NewSprite(VFX::TexRing, false, x, 0.03f, z, 0.3f, 1.0f * size, 0.6f, 0x241c14, 0.7f);
            r.flat = true;
            r.delay = delay;
        }
        if (TexOn(VFX::TexStreak))
            for (int k = 0; k < 7; k++)
            {
                Sprite& st = NewSprite(VFX::TexStreak, true, x, 0.2f, z, 0.06f, 0.26f * size, Rand(0.12f, 0.2f), rgb, 1.0f);
                st.angle = k * 6.283f / 7 + Rand(-0.3f, 0.3f);
                st.stretch = 4.0f;
                st.base = true;
                st.delay = delay;
            }
    }
}

namespace
{
    const uint32_t kShock = 0xfff07a;

    // Short arcs snapping between random points around (x, y, z), one after another
    void Crackle(float x, float y, float z, float spread, int count, float delay)
    {
        if (!TexOn(VFX::TexZap))
            return;
        for (int k = 0; k < count; k++)
        {
            const float a = Rand(0.0f, XM_2PI), b = a + Rand(1.8f, 4.4f);
            const float ay = y + Rand(-spread, spread) * 0.6f, by = y + Rand(-spread, spread) * 0.6f;
            Bolt(x + cosf(a) * spread, ay, z + sinf(a) * spread, x + cosf(b) * spread, by, z + sinf(b) * spread,
                 0.22f, delay + k * Rand(0.04f, 0.08f), 0.08f, kShock, 2);
        }
    }

    // Bright sparks spraying out: they fall, hit the floor and blink out
    void Sparks(float x, float y, float z, int count, float speed, float delay)
    {
        if (!TexOn(VFX::TexGlow))
            return;
        for (int k = 0; k < count; k++)
        {
            const float a = Rand(0.0f, XM_2PI), sp = speed * Rand(0.4f, 1.0f);
            Sprite& s = NewSprite(VFX::TexGlow, true, x, y, z, Rand(0.07f, 0.12f), 0.05f, Rand(0.35f, 0.6f),
                Rand(0.0f, 1.0f) < 0.6f ? 0xffffff : kShock, 1.0f);
            s.vx = cosf(a) * sp;
            s.vz = sinf(a) * sp;
            s.vy = Rand(1.0f, 3.0f);
            s.fall = 12.0f;
            s.delay = delay + Rand(0.0f, 0.05f);
        }
    }
}

// Thunderclap: bolts crash down around the hammer one after another, each flickering through a
// few shapes with a white-hot core; arcs crawl over the floor between where they land
void VFX::ThunderStrike(float x, float z, float radius)
{
    if (!g_Settings.stormFx || !TexOn(TexZap))
        return;
    const float S = g_Settings.skillSize;
    const uint32_t rgb = 0xfff07a;
    const int n = 7;
    float px[n], pz[n];
    for (int k = 0; k < n; k++)
    {
        const float a = k * XM_2PI / (n - 1) + Rand(-0.3f, 0.3f), d = k == 0 ? 0.0f : radius * Rand(0.4f, 0.85f);
        px[k] = x + cosf(a) * d;
        pz[k] = z + sinf(a) * d;
        const float delay = k == 0 ? 0.0f : 0.04f + k * 0.035f;
        Bolt(px[k] + Rand(-0.6f, 0.6f), 7.0f, pz[k] + Rand(-0.3f, 0.3f), px[k], 0.0f, pz[k],
             (k == 0 ? 1.3f : 0.9f) * S, delay, 0.22f, rgb, 3);
        StrikeGround(px[k], pz[k], (k == 0 ? 1.4f : 1.0f) * S, delay, rgb);
    }
    // arcs over the floor from the centre strike out to the others, and around the ring
    for (int k = 1; k < n; k++)
    {
        Bolt(px[0], 0.15f, pz[0], px[k], 0.15f, pz[k], 0.45f * S, 0.05f + k * 0.035f, 0.18f, rgb, 2);
        const int j = k == n - 1 ? 1 : k + 1;
        Bolt(px[k], 0.12f, pz[k], px[j], 0.12f, pz[j], 0.35f * S, 0.12f + k * 0.03f, 0.15f, rgb, 2);
    }
    if (TexOn(TexLight))
        NewSprite(TexLight, true, x, 0.8f, z, 0.8f, radius * 1.8f * S, 0.2f, 0xfff8d0, 1.0f);
    if (TexOn(TexHitRing))
    {
        Sprite& r = NewSprite(TexHitRing, true, x, 0.05f, z, 0.5f, radius * 2.2f * S, 0.3f, rgb, 0.8f);
        r.flat = true;
    }
    // the ground stays live for a moment: arcs keep crawling where the bolts hit, sparks bounce
    for (int k = 0; k < n; k++)
    {
        const float delay = k == 0 ? 0.0f : 0.04f + k * 0.035f;
        Sparks(px[k], 0.2f, pz[k], k == 0 ? 8 : 4, 2.5f * S, delay);
        Crackle(px[k], 0.15f, pz[k], 0.4f * S, 2, delay + 0.15f);
    }
}

// One strike where a Thunder Hammer swing lands: a bolt from above, short arcs over the floor
void VFX::ZapStrike(float x, float z, float size)
{
    if (!g_Settings.stormFx || !TexOn(TexZap))
        return;
    const float S = g_Settings.skillSize * size;
    const uint32_t rgb = 0xfff07a;
    Bolt(x + Rand(-0.4f, 0.4f), 5.0f, z + Rand(-0.2f, 0.2f), x, 0.0f, z, 0.8f * S, 0.0f, 0.16f, rgb, 2);
    StrikeGround(x, z, 0.9f * S, 0.0f, rgb);
    for (int k = 0; k < 3; k++)
    {
        const float a = Rand(0.0f, XM_2PI), d = Rand(0.6f, 1.0f) * S;
        Bolt(x, 0.12f, z, x + cosf(a) * d, 0.12f, z + sinf(a) * d, 0.3f * S, 0.02f, 0.12f, rgb, 2);
    }
    Sparks(x, 0.2f, z, 5, 2.2f * S, 0.0f);
}

// A shock chain: a bolt jumps from one monster to the next at body height
void VFX::ChainZap(float ax, float az, float bx, float bz)
{
    if (!g_Settings.stormFx || !TexOn(TexZap))
        return;
    Bolt(ax, 0.6f, az, bx, 0.6f, bz, 0.45f * g_Settings.skillSize, 0.0f, 0.18f, 0xfff07a, 3);
    if (TexOn(TexGlow))
        NewSprite(TexGlow, true, bx, 0.6f, bz, 0.2f, 0.8f, 0.18f, 0xfff07a, 0.9f);
    Sparks(bx, 0.6f, bz, 4, 2.0f, 0.0f);
    Crackle(bx, 0.6f, bz, 0.35f, 2, 0.02f);
}

// A shock bolt in flight: a white-hot crackling ball, little arcs snapping off it, a fading streak behind
void VFX::ShockTrail(float x, float z, float vx, float vz)
{
    if (!g_Settings.stormFx || !TexOn(TexGlow))
        return;
    const float S = g_Settings.skillSize;
    NewSprite(TexGlow, true, x, 0.55f, z, 0.45f * S, 0.35f * S, 0.05f, kShock, 1.0f);
    NewSprite(TexGlow, true, x, 0.55f, z, 0.2f * S, 0.15f * S, 0.05f, 0xffffff, 1.0f);
    if (TexOn(TexStreak))
    {
        // the streak it leaves, pointing back along its path
        Sprite& st = NewSprite(TexStreak, true, x, 0.55f, z, 0.08f * S, 0.08f * S, 0.1f, kShock, 0.8f);
        st.stretch = 6.0f;
        st.base = true;
        st.angle = 0.0f;
        st.beam = true;
        st.bx = x - vx * 0.05f; st.by = 0.55f; st.bz = z - vz * 0.05f;
    }
    if (Rand(0.0f, 1.0f) < 0.5f)
        Crackle(x, 0.55f, z, 0.35f * S, 1, 0.0f);
    if (Rand(0.0f, 1.0f) < 0.2f)
        Sparks(x, 0.55f, z, 1, 1.0f, 0.0f);
}

// Where shock lands: a white flash, a scorch, arcs crawling out over the floor, sparks bouncing
void VFX::ShockBurst(float x, float z, float size)
{
    if (!g_Settings.stormFx || !TexOn(TexZap))
        return;
    const float S = g_Settings.skillSize * size;
    StrikeGround(x, z, 0.8f * S, 0.0f, kShock);
    for (int k = 0; k < 4; k++)
    {
        const float a = k * XM_PIDIV2 + Rand(-0.5f, 0.5f), d = Rand(0.6f, 1.0f) * S;
        Bolt(x, 0.1f, z, x + cosf(a) * d, 0.08f, z + sinf(a) * d, 0.3f * S, k * 0.03f, 0.14f, kShock, 2);
    }
    Crackle(x, 0.4f, z, 0.5f * S, 3, 0.05f);
    Sparks(x, 0.3f, z, (int)(5 + 4 * size), 2.5f * S, 0.0f);
}

// A shock weapon's hit: an arc snapping across the body and a spray of sparks
void VFX::ShockHit(float x, float z, float height)
{
    if (!g_Settings.stormFx || !TexOn(TexZap))
        return;
    const float h = std::max(0.5f, height);
    Crackle(x, h * 0.5f, z, 0.4f * h, 2, 0.0f);
    Sparks(x, h * 0.5f, z, 4, 2.0f, 0.0f);
    if (TexOn(TexGlow))
        NewSprite(TexGlow, true, x, h * 0.5f, z, 0.3f, 0.9f * h, 0.12f, kShock, 0.9f);
}

// A shocked monster (a shock hit, or stunned by Thunderclap): arcs crawling over it now and then, a spark dropping off
void VFX::ShockStatic(float x, float z, float height)
{
    if (!g_Settings.stormFx || Rand(0.0f, 1.0f) > 0.12f)
        return;
    const float h = std::max(0.5f, height);
    Crackle(x, h * Rand(0.3f, 0.7f), z, 0.35f * h, 1, 0.0f);
    if (Rand(0.0f, 1.0f) < 0.4f)
        Sparks(x, h * 0.5f, z, 1, 1.0f, 0.0f);
}

namespace
{
    // Tiny hot embers drifting up and out, flickering away
    void Embers(float x, float y, float z, int count, float spread, float delay)
    {
        if (!TexOn(VFX::TexGlow))
            return;
        for (int k = 0; k < count; k++)
        {
            Sprite& e = NewSprite(VFX::TexGlow, true, x + Rand(-spread, spread), y, z + Rand(-spread, spread),
                Rand(0.08f, 0.14f), 0.02f, Rand(0.5f, 0.9f), Rand(0.0f, 1.0f) < 0.5f ? 0xffb040 : 0xff7020, 1.0f);
            e.vx = Rand(-0.6f, 0.6f);
            e.vz = Rand(-0.6f, 0.6f);
            e.vy = Rand(1.0f, 2.2f);
            e.drag = 1.5f;
            e.delay = delay + Rand(0.0f, 0.1f);
        }
    }
}

// Flame Arc: a wall of fire sweeps round the arc. Flames lick up along it from the start of the
// sweep to its end, fireballs roll outward, the floor glows where it passed, embers rise.
void VFX::FlameArc(float x, float z, float facing, float reach, float arc)
{
    if (!g_Settings.stormFx || !TexOn(TexLick1))
        return;
    const float S = g_Settings.skillSize;
    const int n = 18;
    for (int k = 0; k < n; k++)
    {
        const float t = (float)k / (n - 1);
        const float a = facing - arc * 0.5f + arc * t;
        const float delay = t * 0.14f;
        for (int layer = 0; layer < 2; layer++)
        {
            const float d = reach * (layer ? Rand(0.45f, 0.7f) : Rand(0.75f, 1.0f));
            Sprite& f = NewSprite(k & 1 ? TexLick2 : TexLick1, true, x + cosf(a) * d, 0.0f, z + sinf(a) * d,
                0.3f, (layer ? 0.7f : 1.05f) * Rand(0.85f, 1.15f) * S, Rand(0.4f, 0.55f), 0xffa040, 1.0f);
            f.angle = XM_PIDIV2 + Rand(-0.15f, 0.15f);
            f.stretch = 1.5f;
            f.base = true;
            f.delay = delay + layer * 0.03f;
            f.cools = true;
            f.vy = 0.7f;
        }
        if (k % 2 == 0 && TexOn(TexFire1))
        {
            // a fireball rolling outward from the sweep
            Sprite& b = NewSprite(k & 2 ? TexFire2 : TexFire1, true, x + cosf(a) * reach * 0.6f, 0.4f,
                z + sinf(a) * reach * 0.6f, 0.4f, 0.9f * S, 0.35f, 0xffb050, 0.9f);
            b.vx = cosf(a) * 3.0f;
            b.vz = sinf(a) * 3.0f;
            b.vy = 0.6f;
            b.drag = 3.0f;
            b.spin = Rand(-4.0f, 4.0f);
            b.delay = delay;
            b.cools = true;
        }
        if (k % 3 == 0 && TexOn(TexGlow))
        {
            // the floor stays hot for a moment where the fire passed
            Sprite& g = NewSprite(TexGlow, true, x + cosf(a) * reach * 0.75f, 0.04f, z + sinf(a) * reach * 0.75f,
                0.6f, 1.2f * S, 0.7f, 0xff5010, 0.55f);
            g.flat = true;
            g.delay = delay;
        }
        if (k % 3 == 1)
            Embers(x + cosf(a) * reach * 0.8f, 0.3f, z + sinf(a) * reach * 0.8f, 2, 0.15f, delay);
    }
}

// A fire bolt in flight: a burning head and flames peeling off behind it, now and then an ember
void VFX::FireTrail(float x, float z, float vx, float vz)
{
    if (!g_Settings.stormFx || !TexOn(TexFire1))
        return;
    const float S = g_Settings.skillSize;
    Sprite& head = NewSprite(Rand(0.0f, 1.0f) < 0.5f ? TexFire1 : TexFire2, true, x, 0.55f, z,
        0.45f * S, 0.35f * S, 0.06f, 0xffc060, 1.0f);
    head.spin = Rand(-6.0f, 6.0f);
    Sprite& t = NewSprite(Rand(0.0f, 1.0f) < 0.5f ? TexFire1 : TexFire2, true, x - vx * 0.02f, 0.55f, z - vz * 0.02f,
        0.3f * S, 0.05f, Rand(0.16f, 0.24f), 0xffa040, 0.85f);
    t.vx = -vx * 0.15f + Rand(-0.3f, 0.3f);
    t.vz = -vz * 0.15f + Rand(-0.3f, 0.3f);
    t.vy = 0.5f;
    t.drag = 2.0f;
    t.spin = Rand(-5.0f, 5.0f);
    t.cools = true;
    if (Rand(0.0f, 1.0f) < 0.3f)
        Embers(x, 0.55f, z, 1, 0.05f, 0.0f);
}

// Where fire lands: a puff of flame, flames licking up around it, embers and a scorch
void VFX::FireBurst(float x, float z, float size)
{
    if (!g_Settings.stormFx || !TexOn(TexFire1))
        return;
    const float S = g_Settings.skillSize * size;
    for (int k = 0; k < 2; k++)
    {
        Sprite& f = NewSprite(k ? TexFire2 : TexFire1, true, x, 0.5f, z, 0.3f * S, 1.0f * S, 0.3f, 0xffb050, 1.0f);
        f.vy = 0.8f;
        f.spin = Rand(-3.0f, 3.0f);
        f.cools = true;
    }
    for (int k = 0; k < 4 && TexOn(TexLick1); k++)
    {
        const float a = Rand(0.0f, XM_2PI), d = Rand(0.1f, 0.35f) * S;
        Sprite& l = NewSprite(k & 1 ? TexLick2 : TexLick1, true, x + cosf(a) * d, 0.0f, z + sinf(a) * d,
            0.2f, Rand(0.5f, 0.75f) * S, Rand(0.35f, 0.5f), 0xffa040, 1.0f);
        l.angle = XM_PIDIV2 + Rand(-0.2f, 0.2f);
        l.stretch = 1.4f;
        l.base = true;
        l.cools = true;
        l.delay = Rand(0.0f, 0.06f);
    }
    if (TexOn(TexRing))
    {
        Sprite& r = NewSprite(TexRing, false, x, 0.03f, z, 0.3f, 1.1f * S, 0.8f, 0x2a1a10, 0.6f);
        r.flat = true;
    }
    Embers(x, 0.4f, z, 5, 0.2f, 0.0f);
}

// A burning monster: a small flame licking up its body now and then, and embers
void VFX::BurnFlames(float x, float z, float height)
{
    if (!g_Settings.stormFx || !TexOn(TexLick1) || Rand(0.0f, 1.0f) > 0.35f)
        return;
    Sprite& l = NewSprite(Rand(0.0f, 1.0f) < 0.5f ? TexLick1 : TexLick2, true, x + Rand(-0.2f, 0.2f), height * Rand(0.1f, 0.5f),
        z + Rand(-0.15f, 0.15f), 0.15f, Rand(0.35f, 0.55f) * std::max(0.6f, height), Rand(0.25f, 0.4f), 0xffa040, 0.9f);
    l.angle = XM_PIDIV2 + Rand(-0.25f, 0.25f);
    l.stretch = 1.3f;
    l.base = true;
    l.cools = true;
    l.vy = 0.5f;
    if (Rand(0.0f, 1.0f) < 0.3f)
        Embers(x, height * 0.6f, z, 1, 0.15f, 0.0f);
}

namespace
{
    const uint32_t kVenomBright = 0xa8ff4a;     // glowing drops, bubble shine
    const uint32_t kVenomMid    = 0x6ad02a;
    const uint32_t kVenomDark   = 0x2c5a14;     // the pool on the floor, the heavy vapour

    // A bubble that swells, holds a moment and pops into a few specks
    void Bubble(float x, float y, float z, float size, float delay, float rise)
    {
        if (!TexOn(VFX::TexBubble))
            return;
        Sprite& b = NewSprite(VFX::TexBubble, true, x, y, z, size * 0.3f, size, Rand(0.35f, 0.6f), kVenomBright, 0.9f);
        b.pop = 0.6f;
        b.hold = true;
        b.vy = rise;
        b.drag = 1.0f;
        b.delay = delay;
        b.angle = 0.0f;
        if (!TexOn(VFX::TexGlow))
            return;
        // the pop: specks fly off right as it bursts
        const float popAt = delay + b.maxLife * 0.85f, py = y + rise * b.maxLife * 0.6f;
        for (int k = 0; k < 3; k++)
        {
            const float a = Rand(0.0f, XM_2PI);
            Sprite& s = NewSprite(VFX::TexGlow, true, x, py, z, size * 0.25f, 0.02f, 0.25f, kVenomBright, 1.0f);
            s.vx = cosf(a) * 1.2f;
            s.vz = sinf(a) * 1.2f;
            s.vy = Rand(0.6f, 1.4f);
            s.fall = 6.0f;
            s.delay = popAt;
        }
    }

    // Drops of venom thrown out in arcs; they land and leave a small green splat
    void Droplets(float x, float y, float z, int count, float speed, float delay)
    {
        if (!TexOn(VFX::TexGlow))
            return;
        for (int k = 0; k < count; k++)
        {
            const float a = Rand(0.0f, XM_2PI), sp = speed * Rand(0.5f, 1.0f);
            Sprite& d = NewSprite(VFX::TexGlow, true, x, y, z, Rand(0.1f, 0.16f), 0.1f, Rand(0.6f, 0.9f),
                Rand(0.0f, 1.0f) < 0.5f ? kVenomBright : kVenomMid, 1.0f);
            d.vx = cosf(a) * sp;
            d.vz = sinf(a) * sp;
            d.vy = Rand(1.5f, 3.0f);
            d.fall = 9.0f;
            d.delay = delay + Rand(0.0f, 0.05f);
        }
    }

    // A dark green pool soaking the floor, glowing a little at its heart
    void Pool(float x, float z, float size, float life, float delay)
    {
        if (TexOn(VFX::TexGlow))
        {
            Sprite& p = NewSprite(VFX::TexGlow, false, x, 0.02f, z, size * 0.4f, size, life, kVenomDark, 0.75f);
            p.flat = true;
            p.pop = 0.15f;
            p.hold = true;
            p.delay = delay;
        }
        if (TexOn(VFX::TexGlow))
        {
            Sprite& g = NewSprite(VFX::TexGlow, true, x, 0.03f, z, size * 0.3f, size * 0.7f, life * 0.8f, kVenomMid, 0.4f);
            g.flat = true;
            g.pop = 0.2f;
            g.delay = delay;
        }
    }
}

// Toxic Cloud tick: a sickly pool on the floor, heavy green vapour rolling low over it with a
// lighter haze curling up, bubbles swelling and popping, now and then a drop flicked out
void VFX::ToxicPuff(float x, float z, float radius)
{
    if (!g_Settings.poisonFx || !TexOn(TexSmoke1))
        return;
    const float S = g_Settings.skillSize;
    Pool(x, z, radius * 2.0f * S, 0.9f, 0.0f);
    // heavy vapour: low, wide, drifting outward and barely rising
    for (int k = 0; k < 5; k++)
    {
        const float a = Rand(0.0f, XM_2PI), d = Rand(0.2f, radius * 0.85f);
        Sprite& v = NewSprite(TexSmoke1 + k % 4, false, x + cosf(a) * d, 0.2f, z + sinf(a) * d,
            0.7f * S, 1.6f * S, Rand(0.9f, 1.3f), k & 1 ? kVenomDark : 0x4a8a22, 0.6f);
        v.vx = cosf(a) * 0.35f;
        v.vz = sinf(a) * 0.35f;
        v.vy = 0.12f;
        v.drag = 0.8f;
        v.spin = Rand(-0.6f, 0.6f);
        v.lit = true;
        v.fadeIn = 0.2f;
    }
    // light haze curling up, glowing faintly
    for (int k = 0; k < 2; k++)
    {
        const float a = Rand(0.0f, XM_2PI), d = Rand(0.0f, radius * 0.5f);
        Sprite& h = NewSprite(TexSmoke1 + (k + 2) % 4, true, x + cosf(a) * d, 0.4f, z + sinf(a) * d,
            0.5f * S, 1.2f * S, Rand(0.7f, 1.0f), kVenomMid, 0.25f);
        h.vy = 0.5f;
        h.spin = Rand(-1.0f, 1.0f);
        h.delay = Rand(0.0f, 0.2f);
    }
    // bubbles on the pool
    for (int k = 0; k < 4; k++)
    {
        const float a = Rand(0.0f, XM_2PI), d = Rand(0.0f, radius * 0.8f);
        Bubble(x + cosf(a) * d, 0.08f, z + sinf(a) * d, Rand(0.15f, 0.3f) * S, Rand(0.0f, 0.4f), 0.15f);
    }
    if (Rand(0.0f, 1.0f) < 0.5f)
    {
        const float a = Rand(0.0f, XM_2PI), d = Rand(0.0f, radius * 0.6f);
        Droplets(x + cosf(a) * d, 0.1f, z + sinf(a) * d, 2, 0.8f, Rand(0.0f, 0.3f));
    }
}

// A venom bolt in flight: a glowing green head, a thin wisp behind it and drops falling off
void VFX::VenomTrail(float x, float z, float vx, float vz)
{
    if (!g_Settings.poisonFx || !TexOn(TexGlow))
        return;
    const float S = g_Settings.skillSize;
    Sprite& head = NewSprite(TexGlow, true, x, 0.55f, z, 0.4f * S, 0.3f * S, 0.06f, kVenomBright, 1.0f);
    head.spin = Rand(-4.0f, 4.0f);
    if (TexOn(TexSmoke1))
    {
        Sprite& w = NewSprite(TexSmoke1 + (int)Rand(0.0f, 3.99f), true, x - vx * 0.02f, 0.55f, z - vz * 0.02f,
            0.15f * S, 0.4f * S, Rand(0.25f, 0.35f), kVenomMid, 0.35f);
        w.vx = -vx * 0.1f;
        w.vz = -vz * 0.1f;
        w.drag = 3.0f;
        w.spin = Rand(-2.0f, 2.0f);
    }
    if (Rand(0.0f, 1.0f) < 0.35f)
    {
        // a drop falls off and splats on the floor
        Sprite& d = NewSprite(TexGlow, true, x, 0.5f, z, 0.12f, 0.08f, 0.6f, kVenomBright, 1.0f);
        d.vx = vx * 0.1f;
        d.vz = vz * 0.1f;
        d.fall = 9.0f;
    }
}

// Where venom lands: a splash of drops in every direction, a pool, bubbles and a puff of vapour
void VFX::VenomSplash(float x, float z, float size)
{
    if (!g_Settings.poisonFx || !TexOn(TexGlow))
        return;
    const float S = g_Settings.skillSize * size;
    Sprite& f = NewSprite(TexGlow, true, x, 0.45f, z, 0.3f * S, 1.0f * S, 0.2f, kVenomBright, 0.9f);
    f.angle = 0.0f;
    Droplets(x, 0.45f, z, (int)(6 + 4 * size), 2.0f * S, 0.0f);
    Pool(x, z, 1.1f * S, 1.2f, 0.08f);
    for (int k = 0; k < 3; k++)
        Bubble(x + Rand(-0.25f, 0.25f) * S, 0.08f, z + Rand(-0.25f, 0.25f) * S, Rand(0.12f, 0.22f) * S,
               0.15f + Rand(0.0f, 0.4f), 0.1f);
    if (TexOn(TexSmoke1))
        for (int k = 0; k < 2; k++)
        {
            Sprite& v = NewSprite(TexSmoke1 + k, false, x, 0.35f, z, 0.3f * S, 0.9f * S, 0.7f, 0x4a8a22, 0.5f);
            v.vy = 0.3f;
            v.spin = Rand(-1.0f, 1.0f);
            v.lit = true;
        }
}

// A poisoned monster: green bubbles rising off it and popping, now and then a drip
void VFX::PoisonBubbles(float x, float z, float height)
{
    if (!g_Settings.poisonFx || Rand(0.0f, 1.0f) > 0.12f)
        return;
    const float h = std::max(0.5f, height);
    Bubble(x + Rand(-0.25f, 0.25f), h * Rand(0.4f, 0.9f), z + Rand(-0.2f, 0.2f), Rand(0.1f, 0.18f) * h, 0.0f, 0.5f);
    if (Rand(0.0f, 1.0f) < 0.3f && TexOn(TexGlow))
    {
        Sprite& d = NewSprite(TexGlow, true, x + Rand(-0.2f, 0.2f), h * 0.5f, z + Rand(-0.15f, 0.15f),
            0.1f, 0.07f, 0.6f, kVenomMid, 1.0f);
        d.fall = 6.0f;
    }
}

// A bow shot: a flash and a ring of air at the bow, speed lines rushing out along the shot, a puff of
// dust at the feet; in the element's colour (white for none)
void VFX::BowRelease(float x, float z, float angle, Elem elem, bool volley)
{
    if (!g_Settings.bowFx)
        return;
    const uint32_t rgb = elem == Elem::None ? 0xfff6e0 : kElem[(int)elem].color;
    const float S = g_Settings.skillSize * (volley ? 1.3f : 1.0f);
    const float dx = cosf(angle), dz = sinf(angle);
    const float bx = x + dx * 0.35f, bz = z + dz * 0.35f;
    if (TexOn(TexGlow))
        NewSprite(TexGlow, true, bx, 0.5f, bz, 0.15f, 0.6f * S, 0.1f, rgb, 0.9f);
    if (TexOn(TexRing))
    {
        // a ring of air standing up, facing the shot
        Sprite& r = NewSprite(TexRing, true, bx + dx * 0.15f, 0.5f, bz + dz * 0.15f, 0.1f, 0.55f * S, 0.16f, rgb, 0.7f);
        r.upright = true;
        r.yaw = angle;
    }
    if (TexOn(TexStreak))
        for (int k = 0; k < (volley ? 7 : 4); k++)
        {
            const float side = Rand(-0.18f, 0.18f) * S, up = Rand(-0.12f, 0.12f);
            Sprite& st = NewSprite(TexStreak, true, bx - dz * side, 0.5f + up, bz + dx * side, 0.05f, 0.05f, Rand(0.1f, 0.15f), rgb, 0.9f);
            st.beam = true;
            const float len = Rand(0.5f, 0.9f) * S;
            st.bx = st.x + dx * len; st.by = st.y; st.bz = st.z + dz * len;     // beams do not move: just flash
            st.fadeIn = 0.0f;
        }
    if (TexOn(TexSmoke1))
        for (int k = 0; k < 2; k++)
        {
            Sprite& d = NewSprite(TexSmoke1 + k, false, x - dx * 0.15f, 0.12f, z - dz * 0.15f, 0.15f, 0.45f * S, 0.4f, 0xb0a490, 0.45f);
            d.vx = -dx * 0.7f + Rand(-0.3f, 0.3f);
            d.vz = -dz * 0.7f + Rand(-0.3f, 0.3f);
            d.drag = 3.0f;
            d.lit = true;
        }
}

// An arrow in flight: a thin white streak from where it was a moment ago, fading, so it draws a line
// of air behind it; now and then a little wisp
void VFX::ArrowTrail(float x, float z, float vx, float vz)
{
    if (!g_Settings.bowFx || !TexOn(TexStreak))
        return;
    const float dt = 1.0f / 60.0f;
    Sprite& st = NewSprite(TexStreak, true, x - vx * dt * 0.5f, 0.45f, z - vz * dt * 0.5f, 0.035f, 0.02f, 0.14f, 0xf4f8ff, 0.55f);
    st.beam = true;
    st.bx = x - vx * dt * 1.6f; st.by = 0.45f; st.bz = z - vz * dt * 1.6f;
    st.fadeIn = 0.0f;
    if (Rand(0.0f, 1.0f) < 0.15f && TexOn(TexSmoke1))
    {
        Sprite& w = NewSprite(TexSmoke1 + (int)Rand(0.0f, 3.99f), true, x, 0.45f, z, 0.08f, 0.25f, 0.25f, 0xe8f0ff, 0.18f);
        w.spin = Rand(-3.0f, 3.0f);
    }
}

// An arrow strikes: a sharp flash, a spray of streaks carrying on the way it flew, wood splinters
// falling, a small ring; tinted by the arrow's element
void VFX::ArrowHit(float x, float z, float angle, uint32_t rgb)
{
    if (!g_Settings.bowFx)
        return;
    const float dx = cosf(angle), dz = sinf(angle);
    if (TexOn(TexStar1))
    {
        Sprite& f = NewSprite(TexStar1, true, x, 0.45f, z, 0.15f, 0.6f, 0.1f, 0xffffff, 1.0f);
        f.angle = angle;
    }
    if (TexOn(TexGlow))
        NewSprite(TexGlow, true, x, 0.45f, z, 0.2f, 0.7f, 0.14f, rgb, 0.8f);
    if (TexOn(TexStreak))
        for (int k = 0; k < 5; k++)
        {
            const float a = angle + Rand(-0.5f, 0.5f), len = Rand(0.3f, 0.6f);
            Sprite& st = NewSprite(TexStreak, true, x, 0.45f + Rand(-0.08f, 0.08f), z, 0.04f, 0.03f, Rand(0.08f, 0.13f), k & 1 ? 0xffffff : rgb, 1.0f);
            st.beam = true;
            st.bx = x + cosf(a) * len; st.by = st.y; st.bz = z + sinf(a) * len;
            st.fadeIn = 0.0f;
        }
    if (TexOn(TexDirtSmall))
        for (int k = 0; k < 3; k++)
        {
            Sprite& c = NewSprite(TexDirtSmall, false, x, 0.45f, z, 0.08f, 0.08f, 0.6f, 0x8c5a2a, 1.0f);
            c.vx = dx * Rand(0.5f, 1.5f) + Rand(-0.8f, 0.8f);
            c.vz = dz * Rand(0.5f, 1.5f) + Rand(-0.8f, 0.8f);
            c.vy = Rand(1.0f, 2.2f);
            c.fall = 10.0f;
            c.spin = Rand(-10.0f, 10.0f);
            c.lit = true;
            c.fadeIn = 0.0f;
        }
    if (TexOn(TexRing))
    {
        Sprite& r = NewSprite(TexRing, true, x, 0.45f, z, 0.1f, 0.5f, 0.15f, rgb, 0.6f);
        r.upright = true;
        r.yaw = angle;
    }
}

// An arrow sticks in the floor (ran out) or a wall: a puff of dust or stone chips and a quiver
void VFX::ArrowThud(float x, float z, float angle, bool wall)
{
    if (!g_Settings.bowFx)
        return;
    const float dx = cosf(angle), dz = sinf(angle);
    const float y = wall ? 0.45f : 0.05f;
    if (TexOn(TexSmoke1))
    {
        Sprite& d = NewSprite(TexSmoke1 + (int)Rand(0.0f, 3.99f), false, x + dx * 0.3f, y, z + dz * 0.3f, 0.1f, 0.35f, 0.4f,
            wall ? 0x8a8278 : 0xa08c6c, 0.5f);
        d.vy = 0.3f;
        d.lit = true;
    }
    if (TexOn(TexDirtSmall))
        for (int k = 0; k < (wall ? 4 : 2); k++)
        {
            Sprite& c = NewSprite(TexDirtSmall, false, x + dx * 0.3f, y, z + dz * 0.3f, 0.07f, 0.07f, 0.5f, wall ? 0x6e665c : 0x7a6650, 1.0f);
            c.vx = -dx * Rand(0.5f, 1.2f) + Rand(-0.6f, 0.6f);
            c.vz = -dz * Rand(0.5f, 1.2f) + Rand(-0.6f, 0.6f);
            c.vy = Rand(0.8f, 1.8f);
            c.fall = 10.0f;
            c.spin = Rand(-10.0f, 10.0f);
            c.lit = true;
            c.fadeIn = 0.0f;
        }
}

// Fan of Knives: a ring of steel flashing out from the Rogue, a puff of shadow, glints
void VFX::KnifeFan(float x, float z)
{
    if (!g_Settings.daggerFx)
        return;
    if (TexOn(TexHitRing))
    {
        Sprite& r = NewSprite(TexHitRing, true, x, 0.45f, z, 0.3f, 3.2f * g_Settings.skillSize, 0.22f, 0xe8e0d0, 0.7f);
        r.flat = true;
    }
    if (TexOn(TexSmoke1))
        for (int k = 0; k < 8; k++)
        {
            const float a = k * XM_2PI / 8 + Rand(-0.2f, 0.2f);
            Sprite& d = NewSprite(TexSmoke1 + k % 4, false, x, 0.4f, z, 0.2f, 0.6f, 0.45f, 0x382a4a, 0.55f);
            d.vx = cosf(a) * 2.2f;
            d.vz = sinf(a) * 2.2f;
            d.drag = 3.5f;
            d.spin = Rand(-2.0f, 2.0f);
        }
    Glints(x, 0.5f, z, 0xffffff, 6, 2.5f, 0.3f, 0.35f);
}

// A thrown knife: a thin bright streak behind it and a glint now and then
void VFX::KnifeTrail(float x, float z, float vx, float vz)
{
    if (!g_Settings.daggerFx || !TexOn(TexStreak))
        return;
    const float dt = 1.0f / 60.0f;
    Sprite& st = NewSprite(TexStreak, true, x, 0.45f, z, 0.04f, 0.02f, 0.12f, 0xf0ecff, 0.7f);
    st.beam = true;
    st.bx = x - vx * dt * 1.8f; st.by = 0.45f; st.bz = z - vz * dt * 1.8f;
    st.fadeIn = 0.0f;
    if (Rand(0.0f, 1.0f) < 0.25f)
        Glints(x, 0.45f, z, 0xffffff, 1, 0.3f, 0.0f, 0.2f);
}

// Shadow Dash, every update: a dark afterimage left behind, speed lines streaking past
void VFX::ShadowTrail(float x, float z, float angle)
{
    if (!g_Settings.daggerFx)
        return;
    const float dx = cosf(angle), dz = sinf(angle);
    if (TexOn(TexSmoke1))
    {
        Sprite& g = NewSprite(TexSmoke1 + (int)Rand(0.0f, 3.99f), false, x, 0.45f, z, 0.55f, 0.75f, 0.35f, 0x2a2038, 0.6f);
        g.spin = Rand(-1.0f, 1.0f);
        g.fadeIn = 0.0f;
        Sprite& f = NewSprite(TexSmoke1 + (int)Rand(0.0f, 3.99f), false, x, 0.12f, z, 0.25f, 0.5f, 0.4f, 0x3a3048, 0.45f);
        f.vx = -dx * 0.6f + Rand(-0.3f, 0.3f);
        f.vz = -dz * 0.6f + Rand(-0.3f, 0.3f);
        f.lit = true;
    }
    if (TexOn(TexStreak))
        for (int k = 0; k < 2; k++)
        {
            const float side = Rand(-0.35f, 0.35f), up = Rand(0.15f, 0.8f);
            Sprite& st = NewSprite(TexStreak, true, x - dz * side, up, z + dx * side, 0.035f, 0.02f, 0.12f, 0xd8c8ff, 0.7f);
            st.beam = true;
            const float len = Rand(0.5f, 0.9f);
            st.bx = st.x - dx * len; st.by = up; st.bz = st.z - dz * len;
            st.fadeIn = 0.0f;
        }
}

// The Mage's Staff bolt: a white-hot core in a violet halo, two sparks circling it, stars left
// twinkling behind and a faint streak. halo / pale recolour it (the witch's orbs: her gold).
void VFX::ArcaneTrail(float x, float z, float vx, float vz, uint32_t halo, uint32_t pale)
{
    if (!g_Settings.staffFx || !TexOn(TexGlow))
        return;
    const uint32_t violet = halo;
    const float S = g_Settings.skillSize;
    NewSprite(TexGlow, true, x, 0.5f, z, 0.55f * S, 0.45f * S, 0.05f, violet, 0.9f);
    NewSprite(TexGlow, true, x, 0.5f, z, 0.22f * S, 0.18f * S, 0.05f, 0xffffff, 1.0f);
    // two sparks circling the flight line (turning about it as it flies)
    const float sp = sqrtf(vx * vx + vz * vz);
    if (sp > 0.01f)
    {
        const float nx = -vz / sp, nz = vx / sp;
        for (int k = 0; k < 2; k++)
        {
            const float ph = g_Clock * 20.0f + k * XM_PI;
            const float r = 0.2f * S;
            NewSprite(TexGlow, true, x + nx * cosf(ph) * r, 0.5f + sinf(ph) * r, z + nz * cosf(ph) * r,
                0.1f * S, 0.04f, 0.18f, pale, 1.0f);
        }
    }
    if (Rand(0.0f, 1.0f) < 0.45f && TexOn(TexGlint))
    {
        Sprite& g = NewSprite(TexGlint, true, x + Rand(-0.1f, 0.1f), 0.5f + Rand(-0.1f, 0.1f), z + Rand(-0.1f, 0.1f),
            Rand(0.1f, 0.18f), 0.03f, Rand(0.3f, 0.5f), Rand(0.0f, 1.0f) < 0.5f ? pale : violet, 1.0f);
        g.vy = 0.2f;
        g.spin = Rand(-4.0f, 4.0f);
    }
    if (TexOn(TexStreak))
    {
        const float dt = 1.0f / 60.0f;
        Sprite& st = NewSprite(TexStreak, true, x, 0.5f, z, 0.08f * S, 0.04f, 0.15f, violet, 0.5f);
        st.beam = true;
        st.bx = x - vx * dt * 1.8f; st.by = 0.5f; st.bz = z - vz * dt * 1.8f;
        st.fadeIn = 0.0f;
    }
}

// A spear stab: rings of air standing across the stab line, popping open one after another from
// the hands to past the tip (a drill of wind), a sharp flash at the tip, a puff at the feet. A
// finisher drives more rings further and bursts at the tip.
void VFX::SpearRings(float x, float z, float angle, float reach, bool big, Elem elem)
{
    if (!g_Settings.spearFx)
        return;
    const uint32_t rgb = elem == Elem::None ? 0xfff6e0 : kElem[(int)elem].color;
    const float S = g_Settings.skillSize * (big ? 1.25f : 1.0f);
    const float dx = cosf(angle), dz = sinf(angle);
    const int rings = big ? 5 : 3;
    const float len = reach * (big ? 1.25f : 1.0f);
    if (TexOn(TexRing))
        for (int k = 0; k < rings; k++)
        {
            const float t = (k + 1.0f) / rings;                 // near the hands .. past the tip
            const float d = 0.4f + (len - 0.4f) * t;
            Sprite& r = NewSprite(TexRing, true, x + dx * d, 0.5f, z + dz * d, 0.1f, (0.35f + 0.3f * t) * S,
                0.16f, k == rings - 1 ? 0xffffff : rgb, 0.75f);
            r.upright = true;
            r.yaw = angle;
            r.angle = 0.0f;
            r.delay = 0.025f * k;
            r.pop = 0.4f;
        }
    const float tx = x + dx * len, tz = z + dz * len;
    if (TexOn(TexStar1))
    {
        Sprite& f = NewSprite(TexStar1, true, tx, 0.5f, tz, 0.15f, (big ? 0.9f : 0.55f) * S, 0.1f, 0xffffff, 1.0f);
        f.delay = 0.025f * (rings - 1);
    }
    if (TexOn(TexGlow))
    {
        Sprite& g = NewSprite(TexGlow, true, tx, 0.5f, tz, 0.2f, (big ? 1.0f : 0.6f) * S, 0.14f, rgb, 0.8f);
        g.delay = 0.025f * (rings - 1);
    }
    if (big && TexOn(TexStreak))
        for (int k = 0; k < 6; k++)
        {
            // the finisher bursts out of the tip
            const float a = angle + Rand(-0.9f, 0.9f), l = Rand(0.3f, 0.6f) * S;
            Sprite& st = NewSprite(TexStreak, true, tx, 0.5f + Rand(-0.1f, 0.1f), tz, 0.04f, 0.03f, 0.12f, k & 1 ? 0xffffff : rgb, 1.0f);
            st.beam = true;
            st.bx = tx + cosf(a) * l; st.by = st.y; st.bz = tz + sinf(a) * l;
            st.delay = 0.025f * (rings - 1);
            st.fadeIn = 0.0f;
        }
    if (TexOn(TexSmoke1))
    {
        Sprite& p = NewSprite(TexSmoke1 + (int)Rand(0.0f, 3.99f), false, x - dx * 0.1f, 0.1f, z - dz * 0.1f, 0.12f, 0.4f * S, 0.4f, 0xb0a490, 0.45f);
        p.vx = -dx * 0.8f;
        p.vz = -dz * 0.8f;
        p.drag = 3.0f;
        p.lit = true;
    }
}

void VFX::Clear()
{
    g_SpriteCount = 0;
    g_Spikes.clear();
    PartsClear();
    RibbonClear();
    SwordClear();
}

// ---- F1 ---------------------------------------------------------------------------------------

void VFX::DrawDebugUI()
{
    VFX::Settings& s = g_Settings;
    ImGui::Checkbox("VFX on", &s.enabled);
    ImGui::SameLine();
    ImGui::Checkbox("Textures", &s.textures);
    ImGui::SameLine();
    ImGui::TextDisabled("%d/%d loaded", TexturesLoaded(), kFileTextures);
    ImGui::SameLine();
    ImGui::Checkbox("Freeze in hit-stop", &s.freezeInHitStop);
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::SliderFloat("##vfxIntensity", &s.intensity, 0.0f, 3.0f, "Intensity %.2f");

    if (ImGui::TreeNodeEx("World effects", ImGuiTreeNodeFlags_DefaultOpen))
    {
        ImGui::Checkbox("Hit impacts (no sparks)", &s.impacts);
        ImGui::SameLine(170.0f);
        ImGui::Checkbox("Element touch", &s.elementTouch);
        ImGui::Checkbox("Explosions", &s.explosions);
        ImGui::SameLine(170.0f);
        ImGui::Checkbox("Mining", &s.mining);
        ImGui::Checkbox("Monster death", &s.monsterDeath);
        ImGui::SameLine(170.0f);
        ImGui::Checkbox("Level-up / heal", &s.levelUpHeal);
        ImGui::Checkbox("Old slash: tip flare + finisher ring", &s.swingTip);
        if (Player* p = Manager::GetGameObj<Player>())
        {
            const Vector3 pos = p->GetPosition();
            if (ImGui::Button("Test: explosion"))
                Juice::Explosion(pos.x + 1.5f, pos.z);         // looks only: no damage
            ImGui::SameLine();
            if (ImGui::Button("Level-up"))
                LevelUp(pos.x, pos.z);
            ImGui::SameLine();
            if (ImGui::Button("Heal"))
                Heal(pos.x, pos.z);
            ImGui::SameLine();
            if (ImGui::Button("Rock burst"))
                BlockBreak(pos.x + 1.2f, pos.z, 0x58c8e8, 3);
        }
        ImGui::TreePop();
    }
    if (ImGui::TreeNodeEx("Skills", ImGuiTreeNodeFlags_DefaultOpen))
    {
        ImGui::Checkbox("Magic circles", &s.magicCircles);
        ImGui::SetItemTooltip("Mage bolt casts (a circle standing in front of the staff, facing the shot), Blink, the Meteor's mark.");
        ImGui::SameLine(170.0f);
        ImGui::Checkbox("Ice", &s.iceFx);
        ImGui::SetItemTooltip("Frost Nova (Mage), Ice Nova and Blizzard Step: 3D ice crystals, frost mist, flying shards, snow.\nFrost bolts: icy trail and burst. Monsters: frost mist when chilled, ice closing round them when frozen, shatter.");
        ImGui::Checkbox("Rock", &s.rockFx);
        ImGui::SetItemTooltip("Ground Slam, Earthsplitter, Quake: 3D rock spikes, cracks, flying chunks, dust.\nEarth bolts: dust trail and a rock burst. Earth hits: dust and chips.");
        ImGui::SameLine(170.0f);
        ImGui::Checkbox("Lightning / flame", &s.stormFx);
        ImGui::SetItemTooltip("Thunderclap bolts, Flame Arc, fire bolts and burning monsters, the falling meteor.\nShock bolts, shock hits, chains, crackle on shocked monsters, sparks.");
        ImGui::Checkbox("Poison", &s.poisonFx);
        ImGui::SameLine(170.0f);
        ImGui::Checkbox("Bow", &s.bowFx);
        ImGui::Checkbox("Dagger", &s.daggerFx);
        ImGui::SameLine(170.0f);
        ImGui::Checkbox("Staff", &s.staffFx);
        ImGui::Checkbox("Axe", &s.axeFx);
        ImGui::SameLine(170.0f);
        ImGui::Checkbox("Spear", &s.spearFx);
        ImGui::SetItemTooltip("Barbed Spear: every attack shows as a stab, with rings of air drilling along it and a\nflash at the tip (finishers: more rings, a burst). Javelin: a thrown spear and a big stab flash.");
        ImGui::SetItemTooltip("Quarry Axe: a thicker crescent and heavy speed lines; the blow chops into the floor in front\n(cracks, chips, dust, element flash, a little shake). Finishers split the floor.");
        ImGui::SameLine(170.0f);
        ImGui::Checkbox("Hammer", &s.hammerFx);
        ImGui::Checkbox("Pickaxe", &s.pickaxeFx);
        ImGui::SetItemTooltip("Miner's Pickaxe: the pick point bites the floor in front: a hot glint, stone sparks,\nchips, a short star of cracks, dust. Finishers: a crack running ahead and a small shake.");
        ImGui::SetItemTooltip("Thunder Hammer, Rockbreaker Maul: a thicker crescent; the blow smashes the floor in front\n(shockwave ring, crater, cracks all round, rocks, dust, a solid shake). Finishers: a second ring, rock spikes.");
        ImGui::SetItemTooltip("Mage's Staff bolt: arcane orb with circling sparks and stars.\nEvery staff cast throws sparkles forward off the cast circle.");
        ImGui::SetItemTooltip("Dagger slashes: X cut marks, a shadow wisp, glints (finishers: a big X).\nFan of Knives: spinning knives, a burst of shadow. Shadow Dash: afterimages and speed lines.");
        ImGui::SetItemTooltip("Bow release flash and speed lines, the air streak behind arrows, arrow hits,\narrows sticking in the floor and walls for a moment.");
        ImGui::SetItemTooltip("Toxic Cloud pool, vapour and bubbles, venom bolt drips and splashes, bubbles on poisoned monsters.");
        ImGui::SliderFloat("Skill effect size", &s.skillSize, 0.5f, 2.0f, "%.2f");
        if (Player* p = Manager::GetGameObj<Player>())
        {
            const Vector3 pos = p->GetPosition();
            if (ImGui::Button("Magic circle"))
                MagicCircle(pos.x, pos.z, 1.2f, 0xb090ff, 1.2f);
            ImGui::SameLine();
            if (ImGui::Button("Ice nova"))
                IceNova(pos.x, pos.z, 3.2f);
            ImGui::SameLine();
            if (ImGui::Button("Rock spikes"))
                RockSpikes(pos.x, pos.z, 2.8f, 18, true);
            ImGui::SameLine();
            if (ImGui::Button("Thunder"))
                ThunderStrike(pos.x, pos.z, 2.5f);
            ImGui::SameLine();
            if (ImGui::Button("Zap"))
            {
                ZapStrike(pos.x + 1.1f, pos.z, 1.0f);
                ChainZap(pos.x + 1.1f, pos.z, pos.x + 2.6f, pos.z + 1.2f);
            }
            if (ImGui::Button("Meteor mark"))
                MeteorMark(pos.x + 2.0f, pos.z, 2.0f, 0.45f);
            ImGui::SameLine();
            if (ImGui::Button("Flame arc"))
                FlameArc(pos.x, pos.z, 0.0f, 1.9f, 4.2f);
            ImGui::SameLine();
            if (ImGui::Button("Fire burst"))
                FireBurst(pos.x + 1.5f, pos.z, 1.0f);
            ImGui::SameLine();
            if (ImGui::Button("Toxic"))
                ToxicPuff(pos.x + 2.0f, pos.z, 1.7f);
            ImGui::SameLine();
            if (ImGui::Button("Venom splash"))
                VenomSplash(pos.x + 1.5f, pos.z, 1.0f);
            if (ImGui::Button("Fissure"))
                Fissure(pos.x, pos.z, pos.x + 3.8f, pos.z, 0.0f);
            ImGui::SameLine();
            if (ImGui::Button("Rock burst"))
                RockBurst(pos.x + 1.5f, pos.z, 1.0f);
            ImGui::SameLine();
            if (ImGui::Button("Frost burst"))
                FrostBurst(pos.x + 1.5f, pos.z, 1.0f);
            ImGui::SameLine();
            if (ImGui::Button("Freeze"))
                FreezeEncase(pos.x + 1.5f, pos.z, 0.8f, 0.45f, 1.6f);
            ImGui::SameLine();
            if (ImGui::Button("Shatter"))
                IceShatter(pos.x + 1.5f, pos.z, 1.0f);
            if (ImGui::Button("Shock burst"))
                ShockBurst(pos.x + 1.5f, pos.z, 1.0f);
            ImGui::SameLine();
            if (ImGui::Button("Chain zap"))
                ChainZap(pos.x + 1.0f, pos.z, pos.x + 3.0f, pos.z + 1.0f);
            ImGui::SameLine();
            if (ImGui::Button("Arrow hit"))
                ArrowHit(pos.x + 1.5f, pos.z, 0.0f, 0xfff07a);
            ImGui::SameLine();
            if (ImGui::Button("Axe chop"))
                AxeChop(pos.x + 1.2f, pos.z, 0.0f, true, Elem::Earth);
            ImGui::SameLine();
            if (ImGui::Button("Hammer smash"))
                HammerSmash(pos.x + 1.2f, pos.z, true, Elem::Shock);
            ImGui::SameLine();
            if (ImGui::Button("Pick strike"))
                PickStrike(pos.x + 1.0f, pos.z, 0.0f, true);
            ImGui::SameLine();
            if (ImGui::Button("Spear stab"))
                SpearRings(pos.x, pos.z, 0.0f, 2.4f, true, Elem::Venom);
            if (ImGui::Button("Pick chop"))
            {
                PickChop(pos.x, pos.z, 0.0f, 1.3f, true);
                PickStrike(pos.x + 1.04f, pos.z, 0.0f, true);
            }
            ImGui::SameLine();
            if (ImGui::Button("Ore sparks"))
                OreSparks(pos.x + 1.0f, pos.z, XM_PI, 0x5ad0ff, true, false);
            ImGui::SameLine();
            if (ImGui::Button("Pick clink"))
                PickClink(pos.x + 0.9f, 0.55f, pos.z, 0.0f, true);

        }
        ImGui::TreePop();
    }
    if (ImGui::TreeNodeEx("Trails (ribbons)", ImGuiTreeNodeFlags_DefaultOpen))
    {
        RibbonDebugUI();
        ImGui::TreePop();
    }
    if (ImGui::TreeNodeEx("Hit sparks", ImGuiTreeNodeFlags_DefaultOpen))
    {
        HitDebugUI();
        ImGui::TreePop();
    }
    if (ImGui::TreeNodeEx("Sword", ImGuiTreeNodeFlags_DefaultOpen))
    {
        SwordDebugUI();
        ImGui::TreePop();
    }
    ImGui::Text("Sprites: %d / %d   Particles: %d   Ribbons: %d (%d points)   Draw calls: %d",
                g_SpriteCount, kMaxSprites, PartsCount(), RibbonsLive(), RibbonPoints(), g_DrawCalls);
}

// ---- GameObject ---------------------------------------------------------------------------------

namespace
{
    std::atomic<ID3D11ShaderResourceView*> g_PreTex[VFX::kFileTextures];     // PreloadTextures -> Init
}

void VFX::PreloadTextures()
{
    std::atomic<int> next(0);
    auto work = [&]()
    {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);      // WIC needs COM on this thread
        for (int t = next++; t < kFileTextures; t = next++)
        {
            if (g_PreTex[t].load())
                continue;               // already preloaded
            ID3D11ShaderResourceView* old = g_PreTex[t].exchange(LoadTexture(kFile[t]));
            if (old)
                old->Release();
        }
        CoUninitialize();
    };
    const int cores = std::max(1, (int)std::thread::hardware_concurrency());
    std::vector<std::thread> threads;
    for (int i = 1; i < std::min(cores, 6); i++)
        threads.emplace_back(work);
    work();
    for (std::thread& t : threads)
        t.join();
}

void VFX::DropPreloaded()
{
    for (auto& t : g_PreTex)
        if (ID3D11ShaderResourceView* srv = t.exchange(nullptr))
            srv->Release();
}

void VFX::Init()
{
    m_Layer = 1;
    g_Instance = this;
    Renderer::CreateVertexShader(&g_VS, &g_Layout, "shader\\unlitTextureVS.cso");
    Renderer::CreatePixelShader(&g_PS, "shader\\unlitTexturePS.cso");

    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.ByteWidth = sizeof(VERTEX_3D) * kMaxVerts;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    Renderer::GetDevice()->CreateBuffer(&bd, nullptr, &g_VB);
    g_Verts.reserve(kMaxVerts);

    g_Tex[TexDot] = MakeSoftDot();
    g_TexLoaded[TexDot] = false;
    // Drawn in code: the pack has no magic circle, spike or long bolt
    g_Tex[TexMagic] = MakeMagicCircle();
    g_Tex[TexShard] = MakeShard();
    g_Tex[TexZap] = MakeZap(0x2A9u);
    g_Tex[TexZap2] = MakeZap(0x51F3u);
    g_Tex[TexBubble] = MakeBubble();
    for (int t : { (int)TexMagic, (int)TexShard, (int)TexZap, (int)TexZap2, (int)TexBubble })
        g_TexLoaded[t] = g_Tex[t] != nullptr;
    for (int t = 0; t < kFileTextures; t++)
    {
        g_Tex[t] = g_PreTex[t].exchange(nullptr);      // decoded on the loading screen?
        if (!g_Tex[t])
            g_Tex[t] = LoadTexture(kFile[t]);
        g_TexLoaded[t] = g_Tex[t] != nullptr;
        if (!g_Tex[t] && g_Tex[TexDot])
        {
            g_Tex[t] = g_Tex[TexDot];   // stand-in for the sword's particles (one more reference)
            g_Tex[t]->AddRef();
        }
    }
    g_SpriteCount = 0;
    PartsClear();
    RibbonInit();
    SwordInit();
    // 3D ice and rock spikes: the world's lit shaders and meshes made here
    Renderer::CreateVertexShader(&g_LitVS, &g_LitLayout, "shader\\pointLitVS.cso");
    Renderer::CreatePixelShader(&g_LitPS, "shader\\pointLitPS.cso");
    BuildSpikeMeshes();
    g_Spikes.clear();
}

void VFX::Uninit()
{
    RibbonUninit();
    SwordClear();
    PartsClear();
    SafeRelease(g_VS);
    SafeRelease(g_Layout);
    SafeRelease(g_PS);
    SafeRelease(g_VB);
    SafeRelease(g_LitVS);
    SafeRelease(g_LitLayout);
    SafeRelease(g_LitPS);
    SafeRelease(g_IceVB);
    for (ID3D11Buffer*& vb : g_RockVB)
        SafeRelease(vb);
    g_Spikes.clear();
    for (auto& t : g_Tex)
        SafeRelease(t);
    for (bool& l : g_TexLoaded)
        l = false;
    g_SpriteCount = 0;
    if (g_Instance == this)
        g_Instance = nullptr;
    GameObject::Uninit();
}

// ---- the melee reach ring -----------------------------------------------------------------
namespace
{
    struct ReachState
    {
        bool  requested = false;        // Player asked for it this update
        float x = 0.0f, z = 0.0f, reach = 1.0f, arc = 1.0f, angle = 0.0f;
        uint32_t rgb = 0xffd36b;
        float alpha = 0.0f;             // 0..1, faded in and out
        float swing = 0.0f;             // seconds the "while attacking" ring stays after a swing
    };
    ReachState g_Reach;
    const float kRingPeak = 0.613f;     // circle_04.png: the ring's radius as a share of the half size

    // Fade toward shown / hidden. Paused (menus, hit-stop): hold as it is, so hits do not blink it.
    void ReachUpdate(float dt)
    {
        if (GamePaused())
            return;
        const int mode = VFX::GetSettings().reachRing;
        bool show = false;
        if (g_Reach.requested)
            show = mode == 2 || (mode == 1 && g_Reach.swing > 0.0f);
        g_Reach.swing = std::max(0.0f, g_Reach.swing - dt);
        g_Reach.alpha = show ? std::min(1.0f, g_Reach.alpha + dt / 0.12f) : std::max(0.0f, g_Reach.alpha - dt / 0.35f);
        g_Reach.requested = false;
    }

    // Floor UVs of circle_04: the texture laid flat, centred on the player, half size h
    XMFLOAT2 RingUv(float dx, float dz, float h)
    {
        return XMFLOAT2(0.5f + dx / (2.0f * h), 0.5f - dz / (2.0f * h));
    }

    // One copy of the ring with the ring's peak at radius `radius`: the whole ring (fullA) and
    // the swing's part on top (litA, soft at both ends). col is the colour before alpha.
    void RingLayer(float radius, float y, float cr, float cg, float cb, float fullA, float litA)
    {
        const ReachState& r = g_Reach;
        const float h = radius / kRingPeak;
        if (fullA > 0.0f)
        {
            const XMFLOAT4 full(cr, cg, cb, fullA);
            Quad(XMFLOAT3(r.x - h, y, r.z + h), XMFLOAT3(r.x + h, y, r.z + h),
                 XMFLOAT3(r.x - h, y, r.z - h), XMFLOAT3(r.x + h, y, r.z - h),
                 RingUv(-h, h, h), RingUv(h, h, h), RingUv(-h, -h, h), RingUv(h, -h, h), full, full, full, full);
        }
        if (litA <= 0.0f)
            return;
        // the swing's part: a fan of thin slices from the centre (the texture is clear there)
        const float arc = std::min(r.arc, XM_2PI);
        const int n = std::max(6, (int)ceilf(arc / (XM_PI / 24.0f)));
        const float outer = h * 0.8f / cosf(arc / n * 0.5f);   // past the ring's outer edge between slices
        const float start = r.angle - arc * 0.5f;
        auto edge = [&](int k)
        {
            const float t = (float)k / n;
            const float e = std::min(1.0f, std::min(t, 1.0f - t) / 0.12f);    // fades over the end 12 %
            return (arc >= XM_2PI - 0.01f) ? 1.0f : e * e * (3.0f - 2.0f * e);
        };
        const XMFLOAT3 c(r.x, y + 0.002f, r.z);
        for (int k = 0; k < n; k++)
        {
            const float a0 = start + arc * k / n, a1 = start + arc * (k + 1) / n;
            const float x0 = cosf(a0) * outer, z0 = sinf(a0) * outer, x1 = cosf(a1) * outer, z1 = sinf(a1) * outer;
            const float w0 = litA * edge(k), w1 = litA * edge(k + 1);
            const XMFLOAT4 c0(cr, cg, cb, w0), c1(cr, cg, cb, w1), cc(cr, cg, cb, 0.5f * (w0 + w1));
            Quad(c, c, XMFLOAT3(r.x + x0, y + 0.002f, r.z + z0), XMFLOAT3(r.x + x1, y + 0.002f, r.z + z1),
                 RingUv(0.0f, 0.0f, h), RingUv(0.0f, 0.0f, h), RingUv(x0, z0, h), RingUv(x1, z1, h), cc, cc, c0, c1);
        }
    }

    // Drawn in VFX::Draw's texture loop:
    //  - see-through pass, the ring texture: a dark copy a little wider (an outline, so the glow
    //    still shows on the bright town grass)
    //  - additive pass, the ring texture: the faint whole ring, and the swing's part twice
    //    (two radii a little apart: a solid band)
    //  - additive pass, the streak texture: a short bright tick at each end of the swing's part
    void ReachBuild(int tex, bool additive)
    {
        const ReachState& r = g_Reach;
        if (r.alpha <= 0.01f || !g_TexLoaded[VFX::TexReachRing])
            return;
        const float y = 0.035f;
        const float gain = VFX::kBoost * VFX::GetSettings().intensity;
        const float cr = ((r.rgb >> 16) & 0xff) / 255.0f, cg = ((r.rgb >> 8) & 0xff) / 255.0f, cb = (r.rgb & 0xff) / 255.0f;

        if (tex == VFX::TexReachRing && !additive)
        {
            // the dark outline: just inside and just outside the ring
            const float d = 0.05f;
            for (int s = -1; s <= 1; s += 2)
                RingLayer(r.reach + s * d, y - 0.004f, 0.0f, 0.0f, 0.0f, 0.38f * r.alpha, 0.30f * r.alpha);
            return;
        }
        if (tex == VFX::TexReachRing && additive)
        {
            RingLayer(r.reach, y, cr * gain, cg * gain, cb * gain, 0.55f * r.alpha, 0.0f);
            const float d = 0.03f;
            for (int s = -1; s <= 1; s += 2)
                RingLayer(r.reach + s * d, y, cr * gain, cg * gain, cb * gain, 0.0f, 1.0f * r.alpha);
            return;
        }
        if (tex == VFX::TexStreak && additive && g_TexLoaded[VFX::TexStreak] && r.arc < XM_2PI - 0.01f)
        {
            // a tick across the ring at each end of the swing, pointing out from the player
            const float len = 0.45f, w = 0.14f;
            const XMFLOAT4 col(std::min(1.0f, cr * 0.5f + 0.5f) * gain, std::min(1.0f, cg * 0.5f + 0.5f) * gain,
                               std::min(1.0f, cb * 0.5f + 0.5f) * gain, 0.9f * r.alpha);
            for (int s = -1; s <= 1; s += 2)
            {
                const float a = r.angle + s * std::min(r.arc, XM_2PI) * 0.5f;
                const float ux = cosf(a), uz = sinf(a);         // along the tick (outward)
                const float vx = -uz * w * 0.5f, vz = ux * w * 0.5f;
                const float r0 = r.reach - len * 0.55f, r1 = r.reach + len * 0.45f;
                const float ax = r.x + ux * r0, az = r.z + uz * r0, bx = r.x + ux * r1, bz = r.z + uz * r1;
                Quad(XMFLOAT3(ax - vx, y + 0.004f, az - vz), XMFLOAT3(bx - vx, y + 0.004f, bz - vz),
                     XMFLOAT3(ax + vx, y + 0.004f, az + vz), XMFLOAT3(bx + vx, y + 0.004f, bz + vz),
                     XMFLOAT2(0, 0), XMFLOAT2(1, 0), XMFLOAT2(0, 1), XMFLOAT2(1, 1), col, col, col, col);
            }
        }
    }
}

void VFX::ReachRing(float x, float z, float reach, float arc, float angle, Elem elem)
{
    g_Reach.requested = true;
    g_Reach.x = x;
    g_Reach.z = z;
    g_Reach.reach = std::max(0.3f, reach);
    g_Reach.arc = arc;
    g_Reach.angle = angle;
    g_Reach.rgb = elem == Elem::None || elem == Elem::Count ? 0xffd36b : kElem[(int)elem].color;   // no element: gold
}

void VFX::ReachSwing()
{
    g_Reach.swing = 0.6f;               // "while attacking": shown for 0.6 s after each swing
}

void VFX::Update()
{
    // World sprites keep playing through hit-stop (like Juice's motes); ribbons, particles and
    // the sword hold still (F1: freeze in hit-stop) and always in menus
    const float dt = 1.0f / 60.0f;
    ReachUpdate(dt);
    UpdateSprites(dt);
    UpdateSpikes(dt);
    g_Frozen = GamePaused() && (g_Settings.freezeInHitStop || MenuOpen());
    if (g_Frozen)
        return;
    g_Clock += dt;
    SwordUpdate();
    PartsUpdate(dt);
    RibbonUpdate();
}

void VFX::Draw()
{
    g_DrawCalls = 0;
    SwordSample();                      // the blade, from the pose Player::Draw just set
    Camera* camera = Manager::GetGameObj<Camera>();
    if (!camera || !g_VS || !g_PS || !g_VB)
        return;
    DrawSpikes();                       // solid ice and rock first: the sprites test against them

    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ctx->IASetInputLayout(g_Layout);
    ctx->VSSetShader(g_VS, NULL, 0);
    ctx->PSSetShader(g_PS, NULL, 0);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    UINT stride = sizeof(VERTEX_3D), offset = 0;
    ctx->IASetVertexBuffers(0, 1, &g_VB, &stride, &offset);
    Renderer::SetWorldMatrix(XMMatrixIdentity());
    Renderer::SetDepthEnable(false);    // test against the scene, write nothing

    const XMMATRIX invView = XMMatrixInverse(nullptr, camera->GetViewMatrix());
    View view;
    XMStoreFloat3(&view.right, XMVector3Normalize(invView.r[0]));
    XMStoreFloat3(&view.up, XMVector3Normalize(invView.r[1]));
    XMStoreFloat3(&view.fwd, XMVector3Normalize(invView.r[2]));

    MATERIAL material{};
    material.Ambient = XMFLOAT4(1, 1, 1, 1);
    material.Diffuse = XMFLOAT4(1, 1, 1, 1);
    material.TextureEnable = TRUE;
    Renderer::SetMaterial(material);

    // Pass 1: see-through (smoke, dirt), then pass 2: additive (fire, flashes, sparks, trails)
    for (int pass = 0; pass < 2; pass++)
    {
        const bool additive = pass == 1;
        Renderer::SetAddBlendEnable(additive);
        if (additive)
        {
            DrawRibbons(material);          // sword trails: their own shader, one draw per ribbon
            SwordDrawCrescents(material);
            ctx->PSSetShader(g_PS, NULL, 0);
            Renderer::SetMaterial(material);
        }
        for (int t = 0; t < TexCount; t++)
        {
            if (!g_Tex[t])
                continue;
            ctx->PSSetShaderResources(0, 1, &g_Tex[t]);     // bound first: a full buffer flushes on its own
            if (g_TexLoaded[t])
                BuildSprites(t, additive, view);
            PartsBuild(t, additive, view);
            SwordBuild(t, additive, view);
            ReachBuild(t, additive);
            Flush();
        }
    }

    Renderer::SetDepthEnable(true);
    Renderer::SetAddBlendEnable(false);
}
