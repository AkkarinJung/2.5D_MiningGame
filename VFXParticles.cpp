// VFXParticles.cpp: the particle pool (sword aura and hit sparks share it) and the element hit
// bursts. Every hit: spark streaks (white-hot core inside a coloured glow, gravity, floor
// bounce) and a star / burst / glow flash, all in the element's F1 colour. Then each element
// adds its own touch:
//   steel   bright fast sparks only
//   fire    flame burst, embers, smoke
//   frost   slow drifting sparks, spinning ice shards, a cold mist
//   shock   very fast zigzag sparks with no gravity, lightning arcs
//   venom   heavy droplets that splat on the floor, a toxic vapour
//   earth   dim sparks, tumbling rock chips, a dust cloud
// Crits tint toward the crit colour, are bigger and add a ring.

#include "VFXInternal.h"
#include "manager.h"
#include "Player.h"
#include "Lighting.h"
#include <cmath>
#include <algorithm>
#include <cstdio>

#include "imgui/imgui.h"

using namespace vfx;

namespace
{
    const int kMaxParts = 768;
    Part g_Parts[kMaxParts];
    int g_PartCount = 0;

    bool Additive(int kind)
    {
        return kind != KSmoke && kind != KChip;
    }

    // The playground's flame ramp: white-yellow when young, orange, then dull red (k = age 0..1)
    XMFLOAT3 FlameColor(float k)
    {
        if (k < 0.25f)
        {
            const float t = k / 0.25f;
            return XMFLOAT3(3.0f - 0.6f * t, 2.3f - 1.2f * t, 1.1f - 0.85f * t);
        }
        if (k < 0.65f)
        {
            const float t = (k - 0.25f) / 0.4f;
            return XMFLOAT3(2.4f - 1.4f * t, 1.1f - 0.85f * t, 0.25f - 0.2f * t);
        }
        const float t = std::min(1.0f, (k - 0.65f) / 0.35f);
        return XMFLOAT3(1.0f - 0.7f * t, 0.25f - 0.22f * t, 0.05f - 0.04f * t);
    }

    float Age(const Part& q) { return 1.0f - q.life / q.maxLife; }

    XMFLOAT4 PartColor(const Part& q)
    {
        const float age = Age(q);
        const float gain = Additive(q.kind) ? g_Settings.intensity * Boost(q.tex) : 1.0f;
        switch (q.kind)
        {
        case KFlame:
        {
            const XMFLOAT3 c = FlameColor(age);
            return XMFLOAT4(c.x * gain, c.y * gain, c.z * gain, std::min(1.0f, age / 0.1f) * (1.0f - age));
        }
        case KEmber:
        {
            const float flicker = 0.7f + 0.3f * sinf(g_Clock * 30.0f + q.seed * 7.0f);
            return XMFLOAT4(q.r * gain, q.g * gain, q.b * gain, (1.0f - age) * flicker);
        }
        case KArc:
        {
            const float on = sinf(g_Clock * 70.0f + q.seed * 13.0f) > -0.3f ? 1.0f : 0.15f;   // flicker
            return XMFLOAT4(q.r * gain, q.g * gain, q.b * gain, (1.0f - age) * on);
        }
        case KMist:
        {
            const float a = std::min(1.0f, age / 0.2f) * (1.0f - age) * 0.35f;
            return XMFLOAT4(q.r * gain, q.g * gain, q.b * gain, a);
        }
        case KSmoke:
        {
            const float a = std::min(1.0f, age / 0.15f) * (1.0f - age) * 0.55f * (g_TexLoaded[q.tex] ? 1.6f : 1.0f);
            return XMFLOAT4(q.r, q.g, q.b, a);
        }
        case KChip:
            return XMFLOAT4(q.r, q.g, q.b, std::min(1.0f, (1.0f - age) * 3.0f));
        case KFlash:
            return XMFLOAT4(q.r * gain, q.g * gain, q.b * gain, (1.0f - age) * (1.0f - age));
        default:        // sparks, shards, drops
            return XMFLOAT4(q.r * gain, q.g * gain, q.b * gain, 1.0f - age * age);
        }
    }

    float PartSize(const Part& q)
    {
        const float age = Age(q);
        switch (q.kind)
        {
        case KEmber:
        case KChip:
        case KArc:
            return q.size0;
        case KShard:
            return q.size0 * (1.0f - 0.6f * age);
        case KFlame:                                        // swells, then shrinks away at the top
            return (q.size0 + (q.size1 - q.size0) * std::min(1.0f, age * 2.0f)) * (1.0f - 0.4f * age * age);
        default:
        {
            const float e = 1.0f - (1.0f - age) * (1.0f - age);     // ease out
            return q.size0 + (q.size1 - q.size0) * e;
        }
        }
    }

    // A streak from where it was a moment ago to where it is, facing the camera
    void Streak(const XMFLOAT3& at, const XMFLOAT3& vel, float width, float length, const XMFLOAT3& fwd, const XMFLOAT4& col)
    {
        XMVECTOR v = XMLoadFloat3(&vel);
        const float speed = XMVectorGetX(XMVector3Length(v));
        if (speed < 1e-3f)
            return;
        const XMVECTOR d = v / speed;
        XMVECTOR side = XMVector3Cross(d, XMLoadFloat3(&fwd));
        const float sl = XMVectorGetX(XMVector3Length(side));
        if (sl < 1e-3f)
            return;
        side = side * (width * 0.5f / sl);
        const float len = length * std::min(1.0f, speed / 3.0f + 0.25f);
        const XMVECTOR head = XMLoadFloat3(&at), tail = head - d * len;
        XMFLOAT3 tl, tr, bl, br;
        XMStoreFloat3(&tl, tail + side); XMStoreFloat3(&tr, head + side);
        XMStoreFloat3(&bl, tail - side); XMStoreFloat3(&br, head - side);
        Quad(tl, tr, bl, br, XMFLOAT2(0, 0), XMFLOAT2(1, 0), XMFLOAT2(0, 1), XMFLOAT2(1, 1), col, col, col, col);
    }

    XMFLOAT3 Scale3(const XMFLOAT3& c, float k) { return XMFLOAT3(c.x * k, c.y * k, c.z * k); }
    XMFLOAT3 Mix3(const XMFLOAT3& a, const XMFLOAT3& b, float t) { return Lerp3(a, b, t); }

    Part& Spark(const XMFLOAT3& at, const XMFLOAT3& dir, float sMin, float sMax, float spread, const XMFLOAT3& c,
                float lifeMin, float lifeMax, float lenMin, float lenMax, float gravity)
    {
        Part& q = NewPart(KSpark, VFX::TexStreak, at, Rand(lifeMin, lifeMax), Rand(0.025f, 0.04f), 0.0f);
        const float s = Rand(sMin, sMax);
        q.v = XMFLOAT3(dir.x * s + Rand(-spread, spread), dir.y * s + Rand(0.0f, spread * 1.3f), dir.z * s + Rand(-spread, spread));
        q.len = Rand(lenMin, lenMax);
        q.r = c.x; q.g = c.y; q.b = c.z;
        q.gravity = gravity;
        return q;
    }
}

// ---- shared (VFXInternal.h) -------------------------------------------------------------------

namespace vfx
{
    Part& NewPart(int kind, int tex, const XMFLOAT3& p, float life, float size0, float size1)
    {
        const int slot = g_PartCount < kMaxParts ? g_PartCount++ : (int)Rand(0.0f, kMaxParts - 0.01f);
        Part& q = g_Parts[slot];
        q.p = p;
        q.v = XMFLOAT3(0, 0, 0);
        q.life = q.maxLife = std::max(0.01f, life);
        q.size0 = size0; q.size1 = size1;
        q.rot = 0.0f; q.spin = 0.0f;
        q.seed = Rand(0.0f, 100.0f);
        q.len = 0.0f;
        q.r = q.g = q.b = 1.0f;
        q.gravity = 0.0f;
        q.jitter = false;
        q.tex = tex;
        q.kind = kind;
        return q;
    }

    void PartsClear() { g_PartCount = 0; }
    int PartsCount() { return g_PartCount; }

    XMFLOAT3 SparkColor(int look)
    {
        const float* c = g_Settings.hit.color[std::max(0, std::min(look, (int)VFX::LookCount - 1))];
        const float g = g_Settings.hit.glow;
        return XMFLOAT3(c[0] * g, c[1] * g, c[2] * g);
    }

    void PartsUpdate(float dt)
    {
        const float gravity = g_Settings.hit.gravity;
        for (int i = 0; i < g_PartCount; )
        {
            Part& q = g_Parts[i];
            q.life -= dt;
            if (q.life <= 0.0f)
            {
                q = g_Parts[--g_PartCount];
                continue;
            }
            q.v.y -= gravity * q.gravity * dt;
            switch (q.kind)
            {
            case KFlame:
                q.v.y += 2.2f * dt;                     // hot air rises
                q.v.x *= expf(-3.0f * dt); q.v.z *= expf(-3.0f * dt);
                break;
            case KEmber:
                q.v.y += 0.6f * dt;
                q.v.x += sinf(g_Clock * 9.0f + q.seed) * 0.8f * dt;
                q.v.z += cosf(g_Clock * 7.0f + q.seed) * 0.8f * dt;
                q.v.x *= expf(-1.2f * dt); q.v.y *= expf(-1.2f * dt); q.v.z *= expf(-1.2f * dt);
                break;
            case KSpark:
            case KChip:
            {
                const float drag = expf(-2.0f * dt);
                q.v.x *= drag; q.v.y *= drag; q.v.z *= drag;
                if (q.jitter)                           // shock: a new direction every update
                {
                    const float speed = sqrtf(q.v.x * q.v.x + q.v.y * q.v.y + q.v.z * q.v.z);
                    q.v.x += Rand(-1.0f, 1.0f) * speed * 0.7f;
                    q.v.y += Rand(-1.0f, 1.0f) * speed * 0.5f;
                    q.v.z += Rand(-1.0f, 1.0f) * speed * 0.7f;
                    const float now = sqrtf(q.v.x * q.v.x + q.v.y * q.v.y + q.v.z * q.v.z);
                    if (now > 1e-4f)
                    {
                        q.v.x *= speed / now; q.v.y *= speed / now; q.v.z *= speed / now;
                    }
                }
                if (q.p.y < 0.02f && q.v.y < 0.0f)      // bounce on the floor
                {
                    q.p.y = 0.02f;
                    q.v.y = -q.v.y * g_Settings.hit.bounce;
                    q.v.x *= 0.7f; q.v.z *= 0.7f;
                    q.spin *= 0.5f;
                }
                break;
            }
            case KDrop:
                if (q.p.y < 0.02f && q.v.y < 0.0f)      // splat: it stays where it landed
                {
                    q.p.y = 0.02f;
                    q.v = XMFLOAT3(0, 0, 0);
                    q.gravity = 0.0f;
                    q.life = std::min(q.life, 0.25f);
                }
                break;
            case KShard:
                q.v.x *= expf(-1.8f * dt); q.v.y *= expf(-1.8f * dt); q.v.z *= expf(-1.8f * dt);
                break;
            case KArc:
                if (Rand(0.0f, 1.0f) < 0.35f)           // the bolt jumps to a new angle
                    q.rot = Rand(0.0f, 6.283f);
                break;
            case KSmoke:
            case KMist:
                q.v.y += 0.25f * dt;
                q.v.x *= expf(-1.5f * dt); q.v.z *= expf(-1.5f * dt);
                break;
            default:
                break;
            }
            q.p.x += q.v.x * dt; q.p.y += q.v.y * dt; q.p.z += q.v.z * dt;
            q.rot += q.spin * dt;
            i++;
        }
    }

    void PartsBuild(int tex, bool additive, const View& view)
    {
        for (int i = 0; i < g_PartCount; i++)
        {
            const Part& q = g_Parts[i];
            if (q.tex != tex || Additive(q.kind) != additive)
                continue;
            const XMFLOAT4 col = PartColor(q);
            if (col.w <= 0.004f)
                continue;
            if (q.kind == KSpark)
            {
                // a coloured glow around a core that starts white-hot and cools to the colour
                const float age = Age(q);
                const XMFLOAT4 glow(col.x, col.y, col.z, col.w * 0.35f);
                Streak(q.p, q.v, q.size0 * 3.5f, q.len * 1.1f, view.fwd, glow);
                const float hot = std::max(0.0f, 1.0f - age * 2.2f);
                const float white = (col.x + col.y + col.z) * 0.45f;
                const XMFLOAT4 core(col.x + (white - col.x) * hot, col.y + (white - col.y) * hot,
                                    col.z + (white - col.z) * hot, col.w);
                Streak(q.p, q.v, q.size0, q.len, view.fwd, core);
            }
            else if (q.kind == KDrop && (q.v.x * q.v.x + q.v.y * q.v.y + q.v.z * q.v.z) > 0.25f)
                Streak(q.p, q.v, q.size0, q.len, view.fwd, col);
            else
                Billboard(q.p, PartSize(q), q.rot, view, col);
        }
    }

    void HitBurst(float x, float y, float z, bool crit, int look, float outX, float outZ, float slashDir,
                  float scale, bool flash)
    {
        const VFX::HitSettings& hs = g_Settings.hit;
        const XMFLOAT3 at(x, y, z);
        const float big = crit ? 1.4f : 1.0f;
        const float amount = hs.amount * scale * big;
        XMFLOAT3 c = SparkColor(look);
        const float* base = hs.color[std::max(0, std::min(look, (int)VFX::LookCount - 1))];
        if (crit && hs.critTint)
            c = Mix3(c, XMFLOAT3(hs.critColor[0] * hs.glow, hs.critColor[1] * hs.glow, hs.critColor[2] * hs.glow), 0.5f);
        const bool extras = hs.elementExtras;

        // which way the sparks fly: along the blade's travel, a little outward and up
        const float tx = -outZ * slashDir, tz = outX * slashDir;
        XMFLOAT3 dir(outX * 0.6f + tx * 0.8f, 0.5f, outZ * 0.6f + tz * 0.8f);
        XMStoreFloat3(&dir, XMVector3Normalize(XMLoadFloat3(&dir)));
        auto count = [&](float n) { return (int)(n * amount + 0.5f); };

        switch (look)
        {
        case VFX::LookFire:
            for (int i = 0; i < count(30); i++)
                Spark(at, dir, 1.0f, 4.0f, 1.5f, c, 0.35f, 0.7f, 0.18f, 0.4f, 1.0f);
            if (extras)
            {
                for (int i = 0; i < count(12); i++)
                {
                    const float a = Rand(0.0f, 6.283f), s = Rand(0.8f, 2.4f);
                    Part& q = NewPart(KFlame, i & 1 ? VFX::TexLick1 : VFX::TexLick2, at, Rand(0.3f, 0.5f), Rand(0.14f, 0.2f), Rand(0.3f, 0.45f));
                    q.v = XMFLOAT3(cosf(a) * s, Rand(0.4f, 1.5f), sinf(a) * s);
                    q.rot = Rand(-0.4f, 0.4f);
                    q.spin = Rand(-2.0f, 2.0f);
                }
                for (int i = 0; i < count(14); i++)
                {
                    Part& q = NewPart(KEmber, VFX::TexDot, at, Rand(0.7f, 1.4f), Rand(0.025f, 0.045f), 0.0f);
                    q.v = XMFLOAT3(Rand(-2.0f, 2.0f), Rand(0.8f, 2.6f), Rand(-2.0f, 2.0f));
                    q.r = 3.0f; q.g = 1.4f; q.b = 0.4f;
                }
            }
            if (hs.smoke)
                for (int i = 0; i < 4; i++)
                {
                    Part& q = NewPart(KSmoke, VFX::TexSmoke2, XMFLOAT3(x + Rand(-0.15f, 0.15f), y + Rand(0.0f, 0.15f), z + Rand(-0.15f, 0.15f)),
                                      Rand(0.8f, 1.2f), Rand(0.25f, 0.35f), Rand(0.7f, 1.0f));
                    q.v = XMFLOAT3(Rand(-0.3f, 0.3f), Rand(0.3f, 0.6f), Rand(-0.3f, 0.3f));
                    q.rot = Rand(0.0f, 6.283f);
                    q.spin = Rand(-0.6f, 0.6f);
                    q.r = 0.12f; q.g = 0.1f; q.b = 0.09f;
                }
            break;

        case VFX::LookFrost:
            for (int i = 0; i < count(16); i++)
                Spark(at, dir, 0.8f, 2.5f, 1.0f, c, 0.45f, 0.8f, 0.12f, 0.25f, 0.35f);
            if (extras)
            {
                for (int i = 0; i < count(10); i++)
                {
                    Part& q = NewPart(KShard, i & 1 ? VFX::TexGlint : VFX::TexCrystal, at, Rand(0.5f, 0.9f), Rand(0.12f, 0.22f), 0.0f);
                    q.v = XMFLOAT3(dir.x * Rand(0.5f, 2.0f) + Rand(-1.2f, 1.2f), Rand(0.5f, 1.8f), dir.z * Rand(0.5f, 2.0f) + Rand(-1.2f, 1.2f));
                    q.gravity = 0.2f;
                    q.rot = Rand(0.0f, 6.283f);
                    q.spin = Rand(-6.0f, 6.0f);
                    q.r = c.x * 1.1f; q.g = c.y * 1.1f; q.b = c.z * 1.1f;
                }
            }
            if (hs.smoke)
                for (int i = 0; i < 3; i++)
                {
                    Part& q = NewPart(KMist, VFX::TexSmoke3, XMFLOAT3(x + Rand(-0.1f, 0.1f), y, z + Rand(-0.1f, 0.1f)),
                                      Rand(0.6f, 0.9f), 0.3f, Rand(0.7f, 0.9f));
                    q.v = XMFLOAT3(Rand(-0.3f, 0.3f), Rand(0.1f, 0.3f), Rand(-0.3f, 0.3f));
                    q.rot = Rand(0.0f, 6.283f);
                    q.spin = Rand(-0.8f, 0.8f);
                    q.r = base[0] * 0.5f; q.g = base[1] * 0.5f; q.b = base[2] * 0.5f;
                }
            break;

        case VFX::LookShock:
            for (int i = 0; i < count(30); i++)
            {
                Part& q = Spark(at, dir, 3.0f, 7.0f, 3.0f, c, 0.1f, 0.22f, 0.15f, 0.3f, 0.0f);
                q.jitter = true;
            }
            if (extras && g_TexLoaded[VFX::TexBolt1])
                for (int i = 0; i < 3; i++)
                {
                    Part& q = NewPart(KArc, i & 1 ? VFX::TexBolt1 : VFX::TexBolt2,
                                      XMFLOAT3(x + Rand(-0.1f, 0.1f), y + Rand(-0.05f, 0.1f), z + Rand(-0.1f, 0.1f)),
                                      Rand(0.1f, 0.16f), Rand(0.5f, 0.8f) * big, 0.0f);
                    q.rot = Rand(0.0f, 6.283f);
                    q.r = c.x; q.g = c.y; q.b = c.z;
                }
            break;

        case VFX::LookVenom:
            for (int i = 0; i < count(10); i++)
                Spark(at, dir, 1.0f, 3.0f, 1.2f, c, 0.3f, 0.55f, 0.12f, 0.25f, 1.0f);
            if (extras)
                for (int i = 0; i < count(16); i++)
                {
                    Part& q = NewPart(KDrop, VFX::TexDot, at, Rand(0.6f, 1.0f), Rand(0.05f, 0.08f), 0.0f);
                    const float s = Rand(1.0f, 3.0f);
                    q.v = XMFLOAT3(dir.x * s + Rand(-1.2f, 1.2f), Rand(1.0f, 2.5f), dir.z * s + Rand(-1.2f, 1.2f));
                    q.gravity = 1.6f;
                    q.len = Rand(0.08f, 0.14f);
                    q.r = c.x * 0.8f; q.g = c.y * 0.8f; q.b = c.z * 0.8f;
                }
            if (hs.smoke)
                for (int i = 0; i < 3; i++)
                {
                    Part& q = NewPart(KSmoke, VFX::TexSmoke3, XMFLOAT3(x + Rand(-0.12f, 0.12f), y, z + Rand(-0.12f, 0.12f)),
                                      Rand(0.8f, 1.1f), 0.3f, Rand(0.8f, 1.0f));
                    q.v = XMFLOAT3(Rand(-0.2f, 0.2f), Rand(0.2f, 0.4f), Rand(-0.2f, 0.2f));
                    q.rot = Rand(0.0f, 6.283f);
                    q.spin = Rand(-0.8f, 0.8f);
                    q.r = base[0] * 0.35f; q.g = base[1] * 0.35f; q.b = base[2] * 0.35f;
                }
            break;

        case VFX::LookEarth:
            for (int i = 0; i < count(10); i++)
                Spark(at, dir, 1.0f, 3.0f, 1.2f, Scale3(c, 0.6f), 0.25f, 0.5f, 0.12f, 0.25f, 1.0f);
            if (extras)
                for (int i = 0; i < count(14); i++)
                {
                    Part& q = NewPart(KChip, VFX::TexDot, at, Rand(0.7f, 1.1f), Rand(0.05f, 0.09f), 0.0f);
                    const float s = Rand(1.0f, 3.5f);
                    q.v = XMFLOAT3(dir.x * s + Rand(-1.5f, 1.5f), Rand(1.5f, 3.0f), dir.z * s + Rand(-1.5f, 1.5f));
                    q.gravity = 1.4f;
                    q.spin = Rand(-8.0f, 8.0f);
                    const float shade = Rand(0.3f, 0.5f);
                    q.r = base[0] * shade; q.g = base[1] * shade; q.b = base[2] * shade;
                }
            if (hs.smoke)
                for (int i = 0; i < 3; i++)
                {
                    Part& q = NewPart(KSmoke, VFX::TexSmoke3, XMFLOAT3(x + Rand(-0.15f, 0.15f), y * 0.7f, z + Rand(-0.15f, 0.15f)),
                                      Rand(0.8f, 1.2f), 0.3f, Rand(0.8f, 1.1f));
                    q.v = XMFLOAT3(Rand(-0.4f, 0.4f), Rand(0.15f, 0.35f), Rand(-0.4f, 0.4f));
                    q.rot = Rand(0.0f, 6.283f);
                    q.spin = Rand(-0.6f, 0.6f);
                    q.r = base[0] * 0.55f; q.g = base[1] * 0.5f; q.b = base[2] * 0.45f;
                }
            break;

        default:    // steel
            for (int i = 0; i < count(26); i++)
                Spark(at, dir, 1.0f, 4.0f, 1.5f, c, 0.35f, 0.7f, 0.18f, 0.4f, 1.0f);
            break;
        }

        if (hs.flash && flash)
        {
            const float fs = hs.flashSize * big;
            Part& star = NewPart(KFlash, VFX::TexStar1 + (int)Rand(0.0f, 3.99f), at, 0.12f, 0.25f * fs, 0.95f * fs);
            star.rot = Rand(0.0f, 6.283f);
            star.r = c.x * 1.15f; star.g = c.y * 1.15f; star.b = c.z * 1.15f;
            Part& burst = NewPart(KFlash, VFX::TexLight, at, 0.18f, 0.3f * fs, 1.25f * fs);
            burst.r = c.x; burst.g = c.y; burst.b = c.z;
            Part& glow = NewPart(KFlash, VFX::TexGlow, at, 0.24f, 0.6f * fs, 1.1f * fs);
            glow.r = c.x * 0.5f; glow.g = c.y * 0.5f; glow.b = c.z * 0.5f;
            if (crit && g_TexLoaded[VFX::TexHitRing])
            {
                Part& ring = NewPart(KFlash, VFX::TexHitRing, at, 0.22f, 0.3f * fs, 1.4f * fs);
                ring.r = c.x * 0.8f; ring.g = c.y * 0.8f; ring.b = c.z * 0.8f;
            }
        }
        if (hs.light && flash)
            Lighting::Flash(x, 0.8f, z, 2.8f, PackRgb(base[0], base[1], base[2]), crit ? 2.4f : 1.6f);
    }

    void HitDebugUI()
    {
        VFX::HitSettings& hs = g_Settings.hit;
        ImGui::Checkbox("Hit sparks on", &hs.enabled);
        ImGui::SameLine();
        ImGui::Checkbox("Melee", &hs.melee);
        ImGui::SameLine();
        ImGui::Checkbox("Bolts / waves", &hs.bolts);
        ImGui::Checkbox("Element extras", &hs.elementExtras);
        ImGui::SameLine();
        ImGui::Checkbox("Smoke / mist", &hs.smoke);
        ImGui::SameLine();
        ImGui::Checkbox("Light", &hs.light);
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderFloat("##hitAmount", &hs.amount, 0.0f, 3.0f, "Amount %.2f");
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderFloat("##hitGlow", &hs.glow, 0.5f, 6.0f, "Glow (HDR) %.2f");
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderFloat("##hitGravity", &hs.gravity, 0.0f, 20.0f, "Gravity %.1f");
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderFloat("##hitBounce", &hs.bounce, 0.0f, 1.0f, "Bounce %.2f");
        ImGui::Checkbox("Flash", &hs.flash);
        ImGui::SameLine(170.0f);
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderFloat("##flashSize", &hs.flashSize, 0.3f, 2.5f, "size %.2f");
        ImGui::Checkbox("Crit tint", &hs.critTint);
        ImGui::SameLine();
        ImGui::ColorEdit3("##critColor", hs.critColor, ImGuiColorEditFlags_NoInputs);
        ImGui::SameLine();
        ImGui::Checkbox("Replace old hit spark", &hs.replaceOld);
        ImGui::Checkbox("Smaller bursts in crowds", &hs.crowdScale);
        if (hs.crowdScale)
        {
            ImGui::SameLine();
            ImGui::SetNextItemWidth(90.0f);
            ImGui::SliderInt("flashes", &hs.crowdLights, 1, 12);
        }
        ImGui::TextDisabled("Spark colour per element (click a name to test it):");
        for (int look = 0; look < VFX::LookCount; look++)
        {
            ImGui::PushID(100 + look);
            ImGui::ColorEdit3("##sparkColor", hs.color[look], ImGuiColorEditFlags_NoInputs);
            ImGui::SameLine();
            if (ImGui::Button(VFX::LookName(look), ImVec2(60.0f, 0.0f)))
                VFX::TestHit(look, false);
            ImGui::SameLine();
            if (ImGui::SmallButton("crit"))
                VFX::TestHit(look, true);
            ImGui::PopID();
            if (look % 2 == 0)
                ImGui::SameLine(200.0f);
        }
    }
}

// ---- static API (VFX.h) ---------------------------------------------------------------------

bool VFX::Hit(float x, float y, float z, bool crit, Elem elem)
{
    const HitSettings& hs = g_Settings.hit;
    if (!On() || !hs.enabled)
        return false;
    Player* player = Manager::GetGameObj<Player>();
    if (!player)
        return false;
    const bool melee = !player->GetWeaponDef().bolt;
    if (melee ? !hs.melee : !hs.bolts)
        return false;
    const Vector3& pp = player->GetPosition();
    float ox = x - pp.x, oz = z - pp.z;
    const float l = sqrtf(ox * ox + oz * oz);
    if (l > 1e-3f) { ox /= l; oz /= l; }
    else { ox = cosf(player->GetAttackAngle()); oz = sinf(player->GetAttackAngle()); }

    // Crowds: an area attack can hit a dozen monsters in the same update. Full bursts on all
    // of them would fill the 768-particle pool and wash the screen out, so from the third hit
    // on each burst shrinks (1/sqrt of the count, down to 30%) and only the first few flash.
    static float s_Clock = -1.0f;
    static int s_Hits = 0;
    if (s_Clock != g_Clock)
    {
        s_Clock = g_Clock;
        s_Hits = 0;
    }
    s_Hits++;
    float scale = melee ? 1.0f : 0.7f;
    bool flash = true;
    if (hs.crowdScale)
    {
        if (s_Hits > 2)
            scale *= std::max(0.3f, 1.0f / sqrtf((float)s_Hits - 1.0f));
        flash = s_Hits <= hs.crowdLights;
    }
    HitBurst(x, y, z, crit, LookFor(elem), ox, oz, melee ? player->GetSlashDir() : 0.0f, scale, flash);
    return hs.replaceOld;
}

void VFX::TestHit(int look, bool crit)
{
    Player* player = Manager::GetGameObj<Player>();
    if (!On() || !player)
        return;
    const Vector3& pp = player->GetPosition();
    const float a = player->GetAttackAngle();
    HitBurst(pp.x + cosf(a) * 1.0f, 0.5f, pp.z + sinf(a) * 1.0f, crit, look, cosf(a), sinf(a), player->GetSlashDir(), 1.0f, true);
}
