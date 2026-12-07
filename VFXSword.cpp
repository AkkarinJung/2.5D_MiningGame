// VFXSword.cpp: the sword part of VFX (started from the Fire Sword VFX Playground).
//   trail      a two-edged ribbon (VFXRibbon.cpp) that follows the real blade: Player::GetBlade
//              gives the hilt-side and tip points from the hand bone + weapon mesh every drawn
//              frame. It starts above a minimum tip speed, so the wind-up leaves no smear.
//   aura       the blade shows its element: fire licks flames and sheds embers, frost breathes
//              mist and ice glints, shock crackles with arcs, venom drips, earth sheds grit;
//              plus a glow along the blade and a point light (steel only twinkles at the tip)
//   crescent   a bright crescent on the swing plane when a swing lands (ribbon shader)
// Hits are in VFXParticles.cpp (VFX::Hit), so bolts get the same sparks.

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
    VFX::SwordSettings& S() { return g_Settings.sword; }
    bool SwordOn() { return On() && g_Settings.sword.enabled; }

    int LookOf(Elem elem)
    {
        return S().mode > 0 ? std::min(S().mode - 1, (int)VFX::LookCount - 1) : VFX::LookFor(elem);
    }

    // ---- trails: 0 right hand, 1 left hand (dual daggers), 2 F1 test swing
    struct TrailState
    {
        int h = 0;                      // ribbon handle
        bool active = false;            // emitting now
        bool hasLast = false;
        XMFLOAT3 lastBase{}, lastTip{};
        float lastTime = 0.0f;
    };
    TrailState g_Trail[3];

    // where the blades were at the last draw (the aura and the glow start from here)
    bool g_BladeOk[2] = {};
    XMFLOAT3 g_BladeBase[2], g_BladeTip[2], g_BladeVel[2];
    int  g_WeaponLook = VFX::LookSteel;
    bool g_Swinging = false;

    // F1 test swing: a fake blade sweeping around the player
    float g_TestStart = -10.0f;
    float g_TestAngle = 0.0f, g_TestDir = 1.0f;
    int   g_TestLook = 0;
    const float kTestSweep = 0.16f;

    // ---- crescents (swing flashes)
    struct Crescent
    {
        float x, z, angle, reach, arc, dir, t, life;
        bool big;
        bool thrust;                    // an arrow-like streak shooting forward instead of an arc
        int look;
    };
    const int kMaxCrescents = 16;           // a finisher uses 3 (main, echo, outer)
    Crescent g_Crescents[kMaxCrescents];
    int g_CrescentCount = 0;

    float Dist(const XMFLOAT3& a, const XMFLOAT3& b)
    {
        const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
        return sqrtf(x * x + y * y + z * z);
    }

    int Ribbon(TrailState& t, int look)
    {
        if (!RibbonAlive(t.h))
        {
            t.h = RibbonNew(look, S().trailLife, 1.0f);
            t.active = false;
        }
        return t.h;
    }

    void Emit(TrailState& t, const XMFLOAT3& base, const XMFLOAT3& tip, float now, int look)
    {
        const int h = Ribbon(t, look);
        if (!h)
            return;
        RibbonSetLife(h, S().trailLife);
        if (!t.active)
        {
            RibbonCut(h);               // a fresh strip, in this swing's look
            RibbonSetLook(h, look);
            t.active = true;
            if (t.hasLast)              // start where the blade was a moment ago
                RibbonEdge(h, t.lastBase, t.lastTip, t.lastTime);
        }
        RibbonEdge(h, base, tip, now);
    }

    void SampleTrail(TrailState& t, bool have, const XMFLOAT3& base, const XMFLOAT3& tip, bool want, float now, int look)
    {
        bool emit = false;
        if (have && want)
        {
            if (t.hasLast && now > t.lastTime + 1e-5f)
            {
                const float speed = Dist(tip, t.lastTip) / (now - t.lastTime);
                emit = speed >= S().trailMinSpeed * (t.active ? 0.5f : 1.0f);      // hysteresis
            }
            else
                emit = t.active;                // frozen (hit-stop): hold the state
        }
        if (emit)
            Emit(t, base, tip, now, look);
        else
            t.active = false;
        t.hasLast = have;
        if (have)
        {
            t.lastBase = base;
            t.lastTip = tip;
            t.lastTime = now;
        }
    }

    // ---- aura -------------------------------------------------------------------------

    // Particles per second, between swings and while swinging
    float Rate(float idle, float swinging)
    {
        if (!S().aura || (!g_Swinging && !S().idleAura))
            return 0.0f;
        return (g_Swinging ? swinging : idle) * S().auraRate;
    }

    template<typename F>
    void Spawn(float& acc, float rate, float dt, F f)
    {
        acc += rate * dt;
        while (acc >= 1.0f)
        {
            acc -= 1.0f;
            f();
        }
    }

    void SpawnAura(int hand, float dt)
    {
        static float acc[2][2] = {};
        const XMFLOAT3& b = g_BladeBase[hand];
        const XMFLOAT3& t = g_BladeTip[hand];
        const XMFLOAT3& bv = g_BladeVel[hand];
        const XMFLOAT3 rc = RibbonColor(g_WeaponLook);
        const XMFLOAT3 sc = SparkColor(g_WeaponLook);
        auto along = [&](float k0) { return Lerp3(b, t, Rand(k0, 1.0f)); };

        switch (g_WeaponLook)
        {
        case VFX::LookFire:
            Spawn(acc[hand][0], Rate(34.0f, 90.0f), dt, [&]()
                {
                    const float k = Rand(0.1f, 1.0f);
                    Part& q = NewPart(KFlame, Rand(0.0f, 1.0f) < 0.5f ? VFX::TexLick1 : VFX::TexLick2, Lerp3(b, t, k),
                                      Rand(0.28f, 0.5f), Rand(0.08f, 0.13f), Rand(0.16f, 0.26f));
                    q.v = XMFLOAT3(bv.x * 0.15f * k + Rand(-0.2f, 0.2f), Rand(0.5f, 1.1f), bv.z * 0.15f * k + Rand(-0.2f, 0.2f));
                    q.rot = Rand(-0.3f, 0.3f);
                    q.spin = Rand(-1.0f, 1.0f);
                });
            Spawn(acc[hand][1], Rate(9.0f, 30.0f), dt, [&]()
                {
                    Part& q = NewPart(KEmber, VFX::TexDot, along(0.2f), Rand(0.6f, 1.2f), Rand(0.02f, 0.04f), 0.0f);
                    q.v = XMFLOAT3(bv.x * 0.2f + Rand(-0.4f, 0.4f), Rand(0.3f, 1.0f), bv.z * 0.2f + Rand(-0.4f, 0.4f));
                    q.r = 3.0f; q.g = 1.4f; q.b = 0.4f;
                });
            break;
        case VFX::LookFrost:
            Spawn(acc[hand][0], Rate(10.0f, 24.0f), dt, [&]()
                {
                    Part& q = NewPart(KMist, VFX::TexSmoke3, along(0.15f), Rand(0.5f, 0.8f), 0.12f, Rand(0.25f, 0.35f));
                    q.v = XMFLOAT3(bv.x * 0.1f + Rand(-0.15f, 0.15f), Rand(-0.1f, 0.15f), bv.z * 0.1f + Rand(-0.15f, 0.15f));
                    q.rot = Rand(0.0f, 6.283f);
                    q.spin = Rand(-1.0f, 1.0f);
                    q.r = rc.x * 0.6f; q.g = rc.y * 0.6f; q.b = rc.z * 0.6f;
                });
            Spawn(acc[hand][1], Rate(3.0f, 10.0f), dt, [&]()
                {
                    Part& q = NewPart(KShard, VFX::TexGlint, along(0.2f), Rand(0.5f, 0.8f), Rand(0.08f, 0.14f), 0.0f);
                    q.v = XMFLOAT3(Rand(-0.2f, 0.2f), Rand(-0.2f, 0.1f), Rand(-0.2f, 0.2f));
                    q.gravity = 0.15f;
                    q.spin = Rand(-4.0f, 4.0f);
                    q.r = sc.x; q.g = sc.y; q.b = sc.z;
                });
            break;
        case VFX::LookShock:
            if (g_TexLoaded[VFX::TexBolt1])
                Spawn(acc[hand][0], Rate(5.0f, 16.0f), dt, [&]()
                    {
                        Part& q = NewPart(KArc, Rand(0.0f, 1.0f) < 0.5f ? VFX::TexBolt1 : VFX::TexBolt2, along(0.1f),
                                          Rand(0.06f, 0.1f), Rand(0.18f, 0.3f), 0.0f);
                        q.rot = Rand(0.0f, 6.283f);
                        q.r = sc.x; q.g = sc.y; q.b = sc.z;
                    });
            Spawn(acc[hand][1], Rate(6.0f, 20.0f), dt, [&]()
                {
                    Part& q = NewPart(KSpark, VFX::TexStreak, along(0.2f), Rand(0.1f, 0.2f), Rand(0.02f, 0.03f), 0.0f);
                    q.v = XMFLOAT3(Rand(-1.5f, 1.5f), Rand(-0.5f, 1.5f), Rand(-1.5f, 1.5f));
                    q.len = Rand(0.06f, 0.12f);
                    q.jitter = true;
                    q.r = sc.x; q.g = sc.y; q.b = sc.z;
                });
            break;
        case VFX::LookVenom:
            Spawn(acc[hand][0], Rate(4.0f, 12.0f), dt, [&]()
                {
                    Part& q = NewPart(KDrop, VFX::TexDot, along(0.2f), Rand(0.6f, 1.0f), Rand(0.04f, 0.06f), 0.0f);
                    q.v = XMFLOAT3(bv.x * 0.1f, -0.1f, bv.z * 0.1f);
                    q.gravity = 1.6f;
                    q.len = 0.08f;
                    q.r = sc.x * 0.8f; q.g = sc.y * 0.8f; q.b = sc.z * 0.8f;
                });
            Spawn(acc[hand][1], Rate(4.0f, 10.0f), dt, [&]()
                {
                    Part& q = NewPart(KMist, VFX::TexSmoke3, along(0.15f), Rand(0.5f, 0.8f), 0.1f, Rand(0.22f, 0.3f));
                    q.v = XMFLOAT3(Rand(-0.1f, 0.1f), Rand(0.1f, 0.3f), Rand(-0.1f, 0.1f));
                    q.rot = Rand(0.0f, 6.283f);
                    q.r = rc.x * 0.45f; q.g = rc.y * 0.45f; q.b = rc.z * 0.45f;
                });
            break;
        case VFX::LookEarth:
            Spawn(acc[hand][0], Rate(6.0f, 16.0f), dt, [&]()
                {
                    Part& q = NewPart(KChip, VFX::TexDot, along(0.2f), Rand(0.5f, 0.8f), Rand(0.02f, 0.035f), 0.0f);
                    q.v = XMFLOAT3(bv.x * 0.1f + Rand(-0.2f, 0.2f), Rand(0.0f, 0.3f), bv.z * 0.1f + Rand(-0.2f, 0.2f));
                    q.gravity = 1.0f;
                    const float shade = Rand(0.3f, 0.5f);
                    q.r = rc.x * shade; q.g = rc.y * shade; q.b = rc.z * shade;
                });
            Spawn(acc[hand][1], Rate(1.5f, 5.0f), dt, [&]()
                {
                    Part& q = NewPart(KSmoke, VFX::TexSmoke3, along(0.2f), Rand(0.7f, 1.0f), 0.15f, Rand(0.35f, 0.45f));
                    q.v = XMFLOAT3(Rand(-0.15f, 0.15f), Rand(0.05f, 0.2f), Rand(-0.15f, 0.15f));
                    q.rot = Rand(0.0f, 6.283f);
                    q.r = rc.x * 0.55f; q.g = rc.y * 0.5f; q.b = rc.z * 0.45f;
                });
            break;
        default:    // steel: an occasional twinkle on the tip
            Spawn(acc[hand][0], Rate(1.0f, 3.0f), dt, [&]()
                {
                    Part& q = NewPart(KShard, VFX::TexGlint, t, 0.25f, Rand(0.1f, 0.16f), 0.0f);
                    q.spin = Rand(-3.0f, 3.0f);
                    q.r = sc.x; q.g = sc.y; q.b = sc.z;
                });
            break;
        }
    }

    Crescent& AddCrescent(float x, float z, float angle, float reach, float arc, float dir, bool big, int look, float delay)
    {
        const int slot = g_CrescentCount < kMaxCrescents ? g_CrescentCount++ : 0;
        Crescent& c = g_Crescents[slot];
        c.x = x; c.z = z; c.angle = angle; c.reach = reach; c.arc = arc; c.dir = dir;
        c.t = -delay;
        c.life = big ? 0.2f : 0.16f;
        c.big = big;
        c.thrust = false;
        c.look = look;
        return c;
    }

    // Thrust: a spear of light that shoots out along the stab (a glowing shaft with an arrowhead,
    // two speed lines beside it), plus a flash and a few sparks flying on from the tip
    void AddThrust(float x, float z, float angle, float reach, bool big, int look)
    {
        Crescent& c = AddCrescent(x, z, angle, reach, 0.0f, 1.0f, big, look, 0.0f);
        c.thrust = true;
        c.life = big ? 0.24f : 0.2f;

        const float dx = cosf(angle), dz = sinf(angle);
        const float size = S().crescentSize * (big ? 1.15f : 1.0f);
        const XMFLOAT3 tip(x + dx * reach * size, 0.55f, z + dz * reach * size);
        const XMFLOAT3 sc = SparkColor(look);
        Part& flash = NewPart(KFlash, VFX::TexLight, tip, 0.14f, 0.15f * size, 0.6f * size);
        flash.r = sc.x; flash.g = sc.y; flash.b = sc.z;
        for (int i = 0; i < (big ? 7 : 5); i++)
        {
            Part& q = NewPart(KSpark, VFX::TexStreak, tip, Rand(0.12f, 0.22f), Rand(0.02f, 0.03f), 0.0f);
            const float spd = Rand(3.5f, 6.0f), side = Rand(-0.35f, 0.35f);
            q.v = XMFLOAT3((dx - dz * side) * spd, Rand(0.0f, 0.6f), (dz + dx * side) * spd);
            q.len = Rand(0.12f, 0.22f);
            q.r = sc.x; q.g = sc.y; q.b = sc.z;
        }
    }

    void BuildThrust(const Crescent& c)
    {
        const float f = c.t / c.life;                       // 0 .. 1 over its life
        const float ease = 1.0f - (1.0f - f) * (1.0f - f) * (1.0f - f);
        const float size = S().crescentSize * (c.big ? 1.15f : 1.0f);
        const float reach = c.reach * size;
        const float dx = cosf(c.angle), dz = sinf(c.angle);
        const XMFLOAT3 side(-dz, 0.0f, dx);
        const float y = 0.55f;
        const XMFLOAT4 white(1, 1, 1, 1);
        // the head flies out past the reach; the tail follows, so the shaft stretches then thins
        const float head = reach * (0.35f + 0.75f * ease);
        const float tail = std::max(0.15f, head - reach * (0.45f + 0.4f * f));
        const float shaftW = reach * 0.07f * (c.big ? 1.3f : 1.0f);

        auto at = [&](float d, float w) { return XMFLOAT3(c.x + dx * d + side.x * w, y, c.z + dz * d + side.z * w); };
        // one streak from d0 to d1: centre line bright (v 1), edges dark (v 0); width(k) per point
        auto streak = [&](float off, float d0, float d1, float uAdd, auto width)
        {
            const int kSegs = 18;
            XMFLOAT3 pl{}, pc{}, pr{};
            float uPrev = 0.0f;
            for (int s = 0; s <= kSegs; s++)
            {
                const float k = (float)s / kSegs;           // 0 tail .. 1 head
                const float d = d0 + (d1 - d0) * k;
                const float w = width(k);
                const XMFLOAT3 l = at(d, off + w), m = at(d, off), r = at(d, off - w);
                const float u = std::min(1.0f, f * 0.8f + (1.0f - k) * 0.55f + uAdd);   // the head burns longest
                if (s > 0)
                {
                    Quad(m, pc, l, pl, XMFLOAT2(u, 1.0f), XMFLOAT2(uPrev, 1.0f), XMFLOAT2(u, 0.0f), XMFLOAT2(uPrev, 0.0f),
                         white, white, white, white);
                    Quad(m, pc, r, pr, XMFLOAT2(u, 1.0f), XMFLOAT2(uPrev, 1.0f), XMFLOAT2(u, 0.0f), XMFLOAT2(uPrev, 0.0f),
                         white, white, white, white);
                }
                pl = l; pc = m; pr = r; uPrev = u;
            }
        };
        // the shaft, widening toward the arrowhead (barbs at 78%, point at the head)
        streak(0.0f, tail, head, 0.0f, [&](float k)
            {
                if (k < 0.78f)
                    return shaftW * (0.25f + 0.75f * k / 0.78f);
                return shaftW * 2.4f * (1.0f - k) / 0.22f + 0.002f;
            });
        // two thin speed lines either side, shorter and a little behind
        const float len = head - tail;
        for (int sgn = -1; sgn <= 1; sgn += 2)
            streak(sgn * shaftW * 2.6f, tail + len * 0.1f, head - len * 0.3f, 0.2f,
                   [&](float k) { return shaftW * 0.3f * sinf(3.14159f * k) + 0.002f; });
    }

    void BuildCrescent(const Crescent& c)
    {
        const int kSegs = 24;
        const float f = c.t / c.life;                       // 0 .. 1 over its life
        const float size = S().crescentSize * (c.big ? 1.15f : 1.0f);
        const float outer = c.reach * 0.92f * size * (1.0f + 0.06f * f);      // opens out a little
        const float a0 = c.angle - c.dir * c.arc * 0.5f;
        const float y = 0.55f;
        const XMFLOAT4 white(1, 1, 1, 1);
        XMFLOAT3 po{}, pi{};
        float uPrev = 0.0f;
        for (int s = 0; s <= kSegs; s++)
        {
            const float k = (float)s / kSegs;               // 0 start of the swing .. 1 its end
            const float a = a0 + c.dir * c.arc * k;
            const float width = c.reach * 0.34f * size * powf(sinf(3.14159f * k), 0.7f) + 0.01f;
            const XMFLOAT3 o(c.x + cosf(a) * outer, y, c.z + sinf(a) * outer);
            const XMFLOAT3 in(c.x + cosf(a) * (outer - width), y, c.z + sinf(a) * (outer - width));
            const float u = std::min(1.0f, f * 0.95f + (1.0f - k) * 0.45f);    // the head burns longest
            if (s > 0)
                Quad(o, po, in, pi, XMFLOAT2(u, 1.0f), XMFLOAT2(uPrev, 1.0f), XMFLOAT2(u, 0.0f), XMFLOAT2(uPrev, 0.0f),
                     white, white, white, white);
            po = o; pi = in; uPrev = u;
        }
    }
    // Swing flair (toon): speed lines flung off the arc along the swing, an echo crescent inside the
    // main one, a gust of dust swept along the floor, glints where the blade stops. A finisher adds
    // a wider third crescent, a flash and a starburst of streaks at the end of the arc.
    void SwingFlair(float x, float z, float angle, float reach, float arc, float dir, bool big, int look)
    {
        const XMFLOAT3 sc = SparkColor(look);
        const float size = S().crescentSize * (big ? 1.15f : 1.0f);
        const float outer = reach * 0.92f * size;
        const float a0 = angle - dir * arc * 0.5f;
        // echo crescent: smaller, a beat later, so the swing reads as two blades of light
        AddCrescent(x, z, angle, reach * 0.72f, arc * 0.85f, dir, false, look, 0.035f);
        if (big)
            AddCrescent(x, z, angle, reach * 1.2f, arc * 1.05f, dir, true, look, 0.06f);
        // speed lines: thin streaks leaving the arc's outer edge, flying on along the swing
        const int lines = big ? 9 : 6;
        for (int i = 0; i < lines; i++)
        {
            const float k = (i + Rand(0.2f, 0.8f)) / lines;
            const float a = a0 + dir * arc * k;
            const float r = outer * Rand(0.85f, 1.05f);
            const XMFLOAT3 p(x + cosf(a) * r, Rand(0.4f, 0.7f), z + sinf(a) * r);
            Part& q = NewPart(KSpark, VFX::TexStreak, p, Rand(0.14f, 0.22f), Rand(0.015f, 0.025f), 0.0f);
            const float tx = -sinf(a) * dir, tz = cosf(a) * dir;           // along the swing
            const float spd = Rand(4.0f, 7.0f);
            q.v = XMFLOAT3((tx * 0.85f + cosf(a) * 0.35f) * spd, 0.0f, (tz * 0.85f + sinf(a) * 0.35f) * spd);
            q.len = Rand(0.25f, 0.45f) * size;
            q.r = sc.x; q.g = sc.y; q.b = sc.z;
        }
        // a gust of dust swept along the floor under the arc
        for (int i = 0; i < (big ? 6 : 4); i++)
        {
            const float k = (i + 0.5f) / (big ? 6 : 4);
            const float a = a0 + dir * arc * k;
            const float r = outer * Rand(0.55f, 0.9f);
            Part& q = NewPart(KSmoke, VFX::TexSmoke1 + i % 4, XMFLOAT3(x + cosf(a) * r, 0.12f, z + sinf(a) * r),
                              Rand(0.35f, 0.5f), 0.12f * size, 0.42f * size);
            const float tx = -sinf(a) * dir, tz = cosf(a) * dir;
            q.v = XMFLOAT3(tx * 2.0f + cosf(a) * 0.6f, 0.1f, tz * 2.0f + sinf(a) * 0.6f);
            q.rot = Rand(0.0f, 6.283f);
            q.spin = Rand(-2.0f, 2.0f);
            q.r = 0.82f; q.g = 0.8f; q.b = 0.74f;
        }
        // glints where the blade stops
        const float aEnd = a0 + dir * arc;
        const XMFLOAT3 end(x + cosf(aEnd) * outer, 0.55f, z + sinf(aEnd) * outer);
        for (int i = 0; i < (big ? 4 : 2); i++)
        {
            Part& q = NewPart(KShard, VFX::TexGlint, XMFLOAT3(end.x + Rand(-0.1f, 0.1f), end.y + Rand(-0.1f, 0.1f),
                              end.z + Rand(-0.1f, 0.1f)), Rand(0.25f, 0.4f), Rand(0.14f, 0.22f) * size, 0.0f);
            q.spin = Rand(-4.0f, 4.0f);
            q.r = sc.x; q.g = sc.y; q.b = sc.z;
        }
        if (!big)
            return;
        // finisher: a flash and a starburst of streaks at the end of the arc
        Part& flash = NewPart(KFlash, VFX::TexLight, end, 0.16f, 0.2f * size, 0.9f * size);
        flash.r = sc.x; flash.g = sc.y; flash.b = sc.z;
        for (int i = 0; i < 8; i++)
        {
            const float a = i * 6.283f / 8 + Rand(-0.2f, 0.2f);
            Part& q = NewPart(KSpark, VFX::TexStreak, end, Rand(0.12f, 0.18f), 0.025f, 0.0f);
            const float spd = Rand(4.0f, 6.0f);
            q.v = XMFLOAT3(cosf(a) * spd, Rand(-0.5f, 1.5f), sinf(a) * spd);
            q.len = 0.3f * size;
            q.r = sc.x; q.g = sc.y; q.b = sc.z;
        }
    }

    // Thrust flair: speed lines rushing past along the stab and a puff of dust kicked up at the feet
    void ThrustFlair(float x, float z, float angle, float reach, bool big, int look)
    {
        const XMFLOAT3 sc = SparkColor(look);
        const float size = S().crescentSize * (big ? 1.15f : 1.0f);
        const float dx = cosf(angle), dz = sinf(angle);
        for (int i = 0; i < (big ? 6 : 4); i++)
        {
            const float side = Rand(-0.35f, 0.35f) * reach * size, d = Rand(0.2f, 0.6f) * reach * size;
            const XMFLOAT3 p(x + dx * d - dz * side, Rand(0.35f, 0.75f), z + dz * d + dx * side);
            Part& q = NewPart(KSpark, VFX::TexStreak, p, Rand(0.12f, 0.18f), 0.018f, 0.0f);
            const float spd = Rand(6.0f, 9.0f);
            q.v = XMFLOAT3(dx * spd, 0.0f, dz * spd);
            q.len = Rand(0.3f, 0.5f) * size;
            q.r = sc.x; q.g = sc.y; q.b = sc.z;
        }
        for (int i = 0; i < 2; i++)
        {
            Part& q = NewPart(KSmoke, VFX::TexSmoke1 + i, XMFLOAT3(x - dx * 0.1f, 0.1f, z - dz * 0.1f),
                              0.4f, 0.12f * size, 0.38f * size);
            q.v = XMFLOAT3(-dx * 0.8f + Rand(-0.4f, 0.4f), 0.1f, -dz * 0.8f + Rand(-0.4f, 0.4f));
            q.rot = Rand(0.0f, 6.283f);
            q.r = 0.82f; q.g = 0.8f; q.b = 0.74f;
        }
    }
    // Dagger flair: quick and sharp. Two cut lines crossing in an X out at the reach, a wisp of shadow
    // along the blade's path, a few glints. A finisher cuts a big X with a flash and a ring of shadow.
    void DaggerFlair(float x, float z, float angle, float reach, float arc, float dir, bool big, int look)
    {
        if (!g_Settings.daggerFx)
            return;
        const XMFLOAT3 sc = SparkColor(look);
        const float size = S().crescentSize * (big ? 1.2f : 1.0f);
        const float r = reach * 0.75f * size;
        const XMFLOAT3 c(x + cosf(angle) * r, 0.55f, z + sinf(angle) * r);
        auto cut = [&](float a, float len, float width)
            {
                // a cut line through c along a: a streak sliding slowly along itself
                Part& q = NewPart(KSpark, VFX::TexStreak, XMFLOAT3(c.x + cosf(a) * len * 0.5f, c.y, c.z + sinf(a) * len * 0.5f),
                                  big ? 0.24f : 0.16f, width, 0.0f);
                q.v = XMFLOAT3(cosf(a) * 0.8f, 0.0f, sinf(a) * 0.8f);
                q.len = len;
                q.r = sc.x; q.g = sc.y; q.b = sc.z;
            };
        const float tangent = angle + dir * XM_PIDIV2;
        if (big)
        {
            cut(tangent + 0.75f, 1.1f * size, 0.05f);
            cut(tangent - 0.75f, 1.1f * size, 0.05f);
            Part& flash = NewPart(KFlash, VFX::TexLight, c, 0.16f, 0.2f * size, 0.9f * size);
            flash.r = sc.x; flash.g = sc.y; flash.b = sc.z;
        }
        else
        {
            cut(tangent + 0.6f, 0.55f * size, 0.03f);
            cut(tangent - 0.6f, 0.45f * size, 0.025f);
        }
        // shadow wisp along the arc
        const float a0 = angle - dir * arc * 0.5f;
        for (int i = 0; i < (big ? 6 : 2); i++)
        {
            const float k = big ? i / 6.0f : (i + 0.5f) / 2.0f;
            const float a = big ? k * 6.283f : a0 + dir * arc * k;
            const float rr = big ? r * 0.4f : r * 0.9f;
            Part& q = NewPart(KSmoke, VFX::TexSmoke1 + i % 4, XMFLOAT3(x + cosf(a) * rr, 0.4f, z + sinf(a) * rr),
                              Rand(0.3f, 0.45f), 0.1f * size, 0.35f * size);
            if (big)
            {
                q.p = XMFLOAT3(c.x, 0.4f, c.z);             // a ring of shadow bursting from the X
                q.v = XMFLOAT3(cosf(a) * 1.8f, 0.1f, sinf(a) * 1.8f);
            }
            else
                q.v = XMFLOAT3(-sinf(a) * dir * 1.2f, 0.15f, cosf(a) * dir * 1.2f);
            q.rot = Rand(0.0f, 6.283f);
            q.spin = Rand(-2.0f, 2.0f);
            q.r = 0.22f; q.g = 0.16f; q.b = 0.3f;           // a dusky violet shadow
        }
        for (int i = 0; i < (big ? 4 : 2); i++)
        {
            Part& q = NewPart(KShard, VFX::TexGlint, XMFLOAT3(c.x + Rand(-0.2f, 0.2f), c.y + Rand(-0.1f, 0.1f), c.z + Rand(-0.2f, 0.2f)),
                              Rand(0.2f, 0.3f), Rand(0.1f, 0.16f) * size, 0.0f);
            q.spin = Rand(-5.0f, 5.0f);
            q.r = sc.x; q.g = sc.y; q.b = sc.z;
        }
    }
}

// ---- driven by VFX (VFXInternal.h) ------------------------------------------------------------

namespace vfx
{
    void SwordClear()
    {
        g_CrescentCount = 0;
        for (TrailState& t : g_Trail)
            t = TrailState();
        g_BladeOk[0] = g_BladeOk[1] = false;
    }

    void SwordInit()
    {
        SwordClear();
    }

    void SwordUpdate()
    {
        const float dt = 1.0f / 60.0f;
        Player* player = Manager::GetGameObj<Player>();
        g_Swinging = player && !player->IsDead() &&
                     (player->IsSwinging() || (S().miningTrail && player->IsMiningSwing()));
        g_WeaponLook = player ? LookOf(player->GetWeaponDef().elem) : VFX::LookSteel;

        if (SwordOn() && player && !player->GetWeaponDef().bolt)
        {
            for (int hand = 0; hand < 2; hand++)
            {
                if (!g_BladeOk[hand])
                    continue;
                SpawnAura(hand, dt);
                if (S().bladeGlow && g_WeaponLook != VFX::LookSteel)
                {
                    const XMFLOAT3 mid = Lerp3(g_BladeBase[hand], g_BladeTip[hand], 0.6f);
                    const XMFLOAT3 c = RibbonColor(g_WeaponLook);
                    const float flicker = 0.85f + 0.15f * sinf(g_Clock * 23.0f) * sinf(g_Clock * 7.3f + hand);
                    Lighting::AddLight(mid.x, mid.y, mid.z, 2.6f, PackRgb(c.x, c.y, c.z),
                                       (g_Swinging ? 1.5f : 1.0f) * flicker * g_Settings.intensity);
                }
            }
        }

        for (int i = 0; i < g_CrescentCount; )
        {
            g_Crescents[i].t += dt;
            if (g_Crescents[i].t >= g_Crescents[i].life)
                g_Crescents[i] = g_Crescents[--g_CrescentCount];
            else
                i++;
        }
    }

    void SwordSample()
    {
        const float now = DrawClock();
        Player* player = Manager::GetGameObj<Player>();
        const bool weaponFx = SwordOn() && player && !player->GetWeaponDef().bolt;
        const bool trails = S().trail && g_Settings.ribbon.enabled && RibbonShaderReady();
        for (int hand = 0; hand < 2; hand++)
        {
            XMFLOAT3 base{}, tip{};
            const bool have = weaponFx && player->GetBlade(hand, base, tip, S().trailInner, S().trailOuter);
            if (have && g_BladeOk[hand] && !g_Frozen)
            {
                const float rate = 60.0f;   // roughly per update: only steers the aura
                g_BladeVel[hand] = XMFLOAT3((tip.x - g_BladeTip[hand].x) * rate, 0.0f, (tip.z - g_BladeTip[hand].z) * rate);
            }
            else if (!have)
                g_BladeVel[hand] = XMFLOAT3(0, 0, 0);
            g_BladeOk[hand] = have;
            if (have)
            {
                g_BladeBase[hand] = base;
                g_BladeTip[hand] = tip;
            }
            SampleTrail(g_Trail[hand], have, base, tip, g_Swinging && trails, now, g_WeaponLook);
        }
        // F1 test swing: a fake blade around the player, eased in and out
        TrailState& t = g_Trail[2];
        const float k = (now - g_TestStart) / kTestSweep;
        if (player && k >= 0.0f && k <= 1.0f && SwordOn() && trails)
        {
            const float e = k * k * (3.0f - 2.0f * k);
            const float a = g_TestAngle - g_TestDir * 1.1f + g_TestDir * 2.2f * e;
            const Vector3& pp = player->GetPosition();
            const XMFLOAT3 base(pp.x + cosf(a) * 0.3f, 0.5f, pp.z + sinf(a) * 0.3f);
            const XMFLOAT3 tip(pp.x + cosf(a) * 1.15f, 0.6f, pp.z + sinf(a) * 1.15f);
            if (!t.active)
                t.hasLast = false;      // no line from the last test's end
            Emit(t, base, tip, now, g_TestLook);    // slow at its ends: no speed gate
            t.hasLast = true;
            t.lastBase = base; t.lastTip = tip; t.lastTime = now;
        }
        else
            t.active = false;
    }

    void SwordDrawCrescents(const MATERIAL& base)
    {
        if (!RibbonShaderReady() || g_CrescentCount == 0)
            return;
        RibbonBegin(base);
        for (int i = 0; i < g_CrescentCount; i++)
        {
            const Crescent& c = g_Crescents[i];
            if (c.t < 0.0f)
                continue;
            RibbonMaterial(base, c.look, c.big ? 1.3f : 1.0f);
            if (c.thrust)
                BuildThrust(c);
            else
                BuildCrescent(c);
            Flush();
        }
    }

    // The blade's glow: soft dots strung along it in the element's colour
    void SwordBuild(int tex, bool additive, const View& view)
    {
        if (!additive || tex != VFX::TexGlow || !SwordOn() || !S().bladeGlow || g_WeaponLook == VFX::LookSteel)
            return;
        const XMFLOAT3 c = RibbonColor(g_WeaponLook);
        const float gain = g_Settings.intensity * Boost(VFX::TexGlow) * 1.6f;
        const float flicker = 0.85f + 0.15f * sinf(DrawClock() * 19.0f);
        const XMFLOAT4 col(c.x * gain, c.y * gain, c.z * gain, (g_Swinging ? 0.5f : 0.32f) * flicker);
        for (int hand = 0; hand < 2; hand++)
        {
            if (!g_BladeOk[hand])
                continue;
            for (int k = 0; k < 5; k++)
                Billboard(Lerp3(g_BladeBase[hand], g_BladeTip[hand], 0.15f + 0.2f * k), 0.32f, 0.0f, view, col);
        }
    }

    void SwordDebugUI()
    {
        VFX::SwordSettings& sv = S();
        ImGui::Checkbox("Sword VFX", &sv.enabled);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::Combo("##swordMode", &sv.mode, "Look: weapon's element\0Steel\0Fire\0Frost\0Shock\0Venom\0Earth\0");

        ImGui::Checkbox("Trail", &sv.trail);
        ImGui::SameLine(170.0f);
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderFloat("##trailLife", &sv.trailLife, 0.05f, 0.6f, "life %.2f");
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderFloat("##inner", &sv.trailInner, 0.0f, 1.0f, "Starts along blade %.2f");
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderFloat("##outer", &sv.trailOuter, 0.5f, 1.6f, "Ends along blade %.2f");
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderFloat("##minspeed", &sv.trailMinSpeed, 0.0f, 10.0f, "Min tip speed %.1f");
        ImGui::Checkbox("Mining swing trail", &sv.miningTrail);
        ImGui::SameLine();
        ImGui::Checkbox("Replace old slash band", &sv.replaceOldSlash);

        ImGui::Checkbox("Element aura", &sv.aura);
        ImGui::SameLine(170.0f);
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderFloat("##auraRate", &sv.auraRate, 0.0f, 3.0f, "amount %.2f");
        ImGui::Checkbox("Between swings too", &sv.idleAura);
        ImGui::SameLine();
        ImGui::Checkbox("Blade glow + light", &sv.bladeGlow);
        ImGui::Checkbox("Crescent flash", &sv.crescent);
        ImGui::SameLine(170.0f);
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderFloat("##crescentSize", &sv.crescentSize, 0.3f, 2.0f, "size %.2f");
        ImGui::Checkbox("Swing flair", &sv.flair);
        ImGui::SetItemTooltip("Echo crescent, speed lines off the arc, a gust of dust along the floor, glints where the\nblade stops; finishers add a third crescent and a starburst. Stabs get speed lines and dust.");

        ImGui::TextDisabled("Test swing:");
        for (int look = 0; look < VFX::LookCount; look++)
        {
            ImGui::SameLine();
            ImGui::PushID(200 + look);
            if (ImGui::SmallButton(VFX::LookName(look)))
                VFX::TestSwing(look);
            ImGui::PopID();
        }
        ImGui::TextDisabled("The aura shows on the held weapon: pick a look above or equip an element weapon.");
    }
}

// ---- static API (VFX.h) ---------------------------------------------------------------------

bool VFX::ReplacesSlash()
{
    return SwordOn() && S().replaceOldSlash && ((S().trail && g_Settings.ribbon.enabled) || S().crescent) && RibbonShaderReady();
}

void VFX::Swing(float x, float z, float angle, float reach, float arc, float dir, bool finisher, Elem elem, bool quick,
                bool heavy, bool hammer)
{
    const bool heavyFx = heavy && (hammer ? g_Settings.hammerFx : g_Settings.axeFx);
    if (heavyFx)
    {
        // the blow lands in the floor in front (works without the crescent shader too)
        const float r = reach * 0.8f;
        if (hammer)
            HammerSmash(x + cosf(angle) * r, z + sinf(angle) * r, finisher, elem);
        else
            AxeChop(x + cosf(angle) * r, z + sinf(angle) * r, angle, finisher, elem);
    }
    if (!SwordOn() || !S().crescent || !RibbonShaderReady())
        return;
    AddCrescent(x, z, angle, reach, arc, dir, finisher, LookOf(elem), 0.0f);
    if (heavyFx)
    {
        // a thicker band: a second crescent just inside the first, and a few heavy speed lines
        AddCrescent(x, z, angle, reach * 0.82f, arc * 0.95f, dir, finisher, LookOf(elem), 0.015f);
        const XMFLOAT3 sc = SparkColor(LookOf(elem));
        const float a0 = angle - dir * arc * 0.5f;
        for (int i = 0; i < (finisher ? 5 : 3); i++)
        {
            const float k = (i + Rand(0.3f, 0.7f)) / (finisher ? 5 : 3);
            const float a = a0 + dir * arc * k, rr = reach * 0.9f * S().crescentSize;
            Part& q = NewPart(KSpark, VFX::TexStreak, XMFLOAT3(x + cosf(a) * rr, Rand(0.35f, 0.65f), z + sinf(a) * rr),
                              Rand(0.16f, 0.24f), 0.04f, 0.0f);
            const float tx = -sinf(a) * dir, tz = cosf(a) * dir, spd = Rand(3.0f, 5.0f);
            q.v = XMFLOAT3(tx * spd, -0.8f, tz * spd);      // heavy: they sink as they fly
            q.len = Rand(0.4f, 0.6f);
            q.r = sc.x; q.g = sc.y; q.b = sc.z;
        }
        return;
    }
    if (quick)
        DaggerFlair(x, z, angle, reach, arc, dir, finisher, LookOf(elem));
    else if (S().flair)
        SwingFlair(x, z, angle, reach, arc, dir, finisher, LookOf(elem));
}

void VFX::Thrust(float x, float z, float angle, float reach, bool finisher, Elem elem, bool spear)
{
    if (spear)
        SpearRings(x, z, angle, reach, finisher, elem);     // sprites: shows even without the crescent shader
    if (!SwordOn() || !S().crescent || !RibbonShaderReady())
        return;
    AddThrust(x, z, angle, reach, finisher, LookOf(elem));
    if (S().flair)
        ThrustFlair(x, z, angle, reach, finisher, LookOf(elem));
}

void VFX::TestSwing(int look)
{
    Player* player = Manager::GetGameObj<Player>();
    if (!SwordOn() || !player)
        return;
    g_TestLook = std::max(0, std::min(look, (int)LookCount - 1));
    g_TestAngle = player->GetAttackAngle();
    g_TestDir = -g_TestDir;
    g_TestStart = g_Clock;
    g_Trail[2].active = false;
    const Vector3& pp = player->GetPosition();
    if (S().crescent && RibbonShaderReady())
    {
        AddCrescent(pp.x, pp.z, g_TestAngle, 1.3f, 2.2f, g_TestDir, false, g_TestLook, kTestSweep * 0.6f);
        if (S().flair)
            SwingFlair(pp.x, pp.z, g_TestAngle, 1.3f, 2.2f, g_TestDir, false, g_TestLook);
    }
}
