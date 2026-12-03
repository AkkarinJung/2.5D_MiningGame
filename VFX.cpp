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

    void Rgb(uint32_t rgb, float& r, float& g, float& b)
    {
        r = ((rgb >> 16) & 0xFF) / 255.0f;
        g = ((rgb >> 8) & 0xFF) / 255.0f;
        b = (rgb & 0xFF) / 255.0f;
    }

    float Boost(int tex)
    {
        return g_TexLoaded[tex] ? VFX::kBoost : 1.0f;
    }

    uint32_t Pack(float r, float g, float b)
    {
        auto c = [](float v) { return (uint32_t)(std::min(1.0f, std::max(0.0f, v)) * 255.0f + 0.5f); };
        return (c(r) << 16) | (c(g) << 8) | c(b);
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
    };

    template<typename T>
    void SafeRelease(T*& p)
    {
        if (p) { p->Release(); p = nullptr; }
    }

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

    // A world-effect texture can be used: object alive, F1 on, file found
    bool TexOn(int tex)
    {
        return g_Instance && g_Settings.enabled && g_Settings.textures && g_TexLoaded[tex];
    }

    uint32_t Lighten(uint32_t rgb)
    {
        float r, g, b;
        Rgb(rgb, r, g, b);
        auto up = [](float c) { return (uint32_t)(std::min(1.0f, c * 0.5f + 0.5f) * 255.0f); };
        return (up(r) << 16) | (up(g) << 8) | up(b);
    }

    // How much lamp light reaches a point: smoke and dirt are not lit by a shader, so they
    // darken away from the lamp themselves (same rule as Juice's dust)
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
        float fadeIn;                   // seconds to fade in (0 = full from the first frame)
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
        s.fadeIn = additive ? 0.0f : 0.06f;     // flashes are full at once; smoke and dirt ease in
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
                const float gain = VFX::kBoost * g_Settings.intensity;
                r *= gain; g *= gain; b *= gain;
            }
            else
                a = std::min(1.0f, a * 1.6f);       // the textures' alpha peaks near 0.56
            const XMFLOAT4 col(r, g, b, a);
            const float c = cosf(sp.angle), s = sinf(sp.angle);
            if (sp.flat)
            {
                // on the floor: the quad's x along world x, its y along world z
                const float h = size * 0.5f;
                auto P = [&](float lx, float ly)
                    {
                        return XMFLOAT3(sp.x + (lx * c - ly * s), sp.y, sp.z + (lx * s + ly * c));
                    };
                Quad(P(-h, h), P(h, h), P(-h, -h), P(h, -h),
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

int VFX::LookForColor(uint32_t rgb)
{
    for (int e = 1; e < kElemCount; e++)
        if (kElem[e].color == rgb)
            return LookFor((Elem)e);
    return LookSteel;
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

void VFX::Clear()
{
    g_SpriteCount = 0;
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
    for (int t = 0; t < kFileTextures; t++)
    {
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
    for (auto& t : g_Tex)
        SafeRelease(t);
    for (bool& l : g_TexLoaded)
        l = false;
    g_SpriteCount = 0;
    if (g_Instance == this)
        g_Instance = nullptr;
    GameObject::Uninit();
}

void VFX::Update()
{
    // World sprites keep playing through hit-stop (like Juice's motes); ribbons, particles and
    // the sword hold still (F1: freeze in hit-stop) and always in menus
    const float dt = 1.0f / 60.0f;
    UpdateSprites(dt);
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
            DrawRibbons(material, view);    // trails: their own shader, one draw per ribbon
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
            Flush();
        }
    }

    Renderer::SetDepthEnable(true);
    Renderer::SetAddBlendEnable(false);
}
