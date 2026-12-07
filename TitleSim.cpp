// TitleSim.cpp - the title screen's physics (see TitleSim.h)
#include "TitleSim.h"
#include <algorithm>

// ============================================================================================
// Elastic band
// ============================================================================================

void ElasticBand::Build(const F3& top, int count, float length, float mass, float endMass)
{
    springLength = length;
    m_Carry = 0.0f;
    spring.assign(count, Spring());
    for (int i = 0; i < count; i++)
    {
        Spring& s = spring[i];
        s.position = top + F3(0.0f, -springLength * i, 0.0f);
        s.velocity = F3();
        s.acceleration = F3();
        s.tension_up = F3();
        s.tension_down = F3();
        s.resultant = F3();
        s.mass = i == count - 1 ? endMass : mass;
        s.gravity = F3(0.0f, s.mass * -9.8f, 0.0f);
        s.onLock = i == 0;                              // the top is locked
        s.onDrag = false;
    }
}

// One step. Steps 1-5 run for every point first, then 6-8 move them all: the sample moves each
// point as soon as its force is known, so the point below sees a stretch the point above did not
// (the two tensions stop being equal and opposite) and a stiff, lightly damped chain blows up.
void ElasticBand::Integrate(const F3& push)
{
    const int total = (int)spring.size();
    for (int i = 0; i < total; i++)
    {
        Spring& s = spring[i];

        // 1: pulled toward the point above
        s.tension_up = F3();
        if (i > 0)
        {
            F3 vec_up = spring[i - 1].position - s.position;
            const float length = Length(vec_up);
            if (length > 0.0f)
            {
                const float now_tension = springCoefficient * (length - springLength);    // Hooke's law
                vec_up *= 1.0f / length;                                                  // unit vector
                s.tension_up = vec_up * now_tension;
            }
        }

        // 2: pulled toward the point below
        s.tension_down = F3();
        if (i < total - 1)
        {
            F3 vec_down = spring[i + 1].position - s.position;
            const float length = Length(vec_down);
            if (length > 0.0f)
            {
                const float now_tension = springCoefficient * (length - springLength);
                vec_down *= 1.0f / length;
                s.tension_down = vec_down * now_tension;
            }
        }

        // 3: gravity
        s.gravity = F3(0.0f, -s.mass * 9.8f, 0.0f);

        // 4: resistance, against the velocity
        const F3 resistance = s.velocity * -attCoefficient;

        // 5: add 1 to 4 together (and the push on the lantern)
        s.resultant = s.tension_up + s.tension_down + s.gravity + resistance;
        if (i == total - 1)
            s.resultant += push;
    }

    for (Spring& s : spring)
    {
        if (!s.onLock && !s.onDrag)
        {
            // 6: F = ma  ->  a = F / m
            s.acceleration = s.resultant * (1.0f / s.mass);
            // 7: acceleration -> velocity
            s.velocity += s.acceleration * deltaTime;
            // 8: velocity -> position
            s.position += s.velocity * deltaTime;
        }
        else
        {
            // locked: keep no speed
            s.velocity = F3();
            s.acceleration = F3();
        }
    }
}

// The frame's dt is split into fixed steps (stiff springs on light points need a small dt);
// what does not fit is carried to the next frame
void ElasticBand::Step(float dt, const F3& push)
{
    m_Carry += dt;
    int steps = 0;
    while (m_Carry >= deltaTime && steps < 80)
    {
        Integrate(push);
        m_Carry -= deltaTime;
        steps++;
    }
    if (steps == 80)
        m_Carry = 0.0f;
}

// ============================================================================================
// Spring motion
// ============================================================================================

void SpringMotion::Build(const F3& endPoint, float length, float mass)
{
    springLength = length;
    m_Carry = 0.0f;

    spring.position = endPoint;
    spring.tension = F3();
    spring.length = springLength;

    ball.position = endPoint + F3(0.0f, -springLength, 0.0f);
    ball.velocity = F3();
    ball.acceleration = F3();
    ball.resultant = F3();
    ball.mass = mass;
    ball.onDrag = false;
    ball.gravity = F3(0.0f, ball.mass * -9.8f, 0.0f);
    ExecSpring();
}

void SpringMotion::ExecBall(const F3& push)
{
    // 1: gravity
    ball.gravity = F3(0.0f, ball.mass * -9.8f, 0.0f);
    // 2: resistance
    const F3 resistance = ball.velocity * -attCoefficient;
    // 3: resultant = gravity + tension + resistance (+ the draft)
    ball.resultant = ball.gravity + spring.tension + resistance + push;
    // 4: dragged: clear the velocity and acceleration (the mouse moves it)
    if (ball.onDrag)
    {
        ball.velocity = F3();
        ball.acceleration = F3();
        return;
    }
    // 5: acceleration from the resultant and the mass
    ball.acceleration = ball.resultant * (1.0f / ball.mass);
    // 6: velocity += acceleration
    ball.velocity += ball.acceleration * deltaTime;
    // 7: position += velocity
    ball.position += ball.velocity * deltaTime;
}

void SpringMotion::ExecSpring()
{
    F3 sp_length = ball.position - spring.position;
    spring.length = Length(sp_length);
    if (spring.length < 1e-6f)
    {
        spring.tension = F3();
        return;
    }
    const float now_tension = springCoefficient * (spring.length - springLength);
    sp_length *= 1.0f / spring.length;              // normalize the direction
    spring.tension = sp_length * -now_tension;      // Hooke's law: back toward the natural length
}

// The frame's dt is split into fixed steps; what does not fit is carried to the next frame
void SpringMotion::Step(float dt, const F3& push)
{
    m_Carry += dt;
    int steps = 0;
    while (m_Carry >= deltaTime && steps < 40)
    {
        ExecBall(push);         // same order as the sample: the ball, then the spring
        ExecSpring();
        m_Carry -= deltaTime;
        steps++;
    }
    if (steps == 40)
        m_Carry = 0.0f;
}

// ============================================================================================
// Cloth
// ============================================================================================

void Cloth::Build(const F3& topLeft, const F3& right, const F3& down, int width, int height, float spacing, float mass)
{
    w = width;
    h = height;
    springMass = mass;
    m_Time = 0.0f;
    m_Carry = 0.0f;

    // particles: on a flat grid, at rest; column 0 locked
    particle.assign(w * h, Particle());
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
        {
            Particle& p = At(i, j);
            p.position = topLeft + right * (spacing * i) + down * (spacing * j);
            p.velocity = F3();
            p.acceleration = F3();
            p.resultant = F3();
            p.gravity = F3(0.0f, springMass * -9.8f, 0.0f);
            p.onLock = i == 0;
            p.onDrag = false;
        }

    // springs: right, down, and the two diagonals; natural length = the distance at build time
    spring.clear();
    auto add = [this](int i1, int j1, int i2, int j2)
    {
        Spring s;
        s.p1 = { i1, j1 };
        s.p2 = { i2, j2 };
        s.length = Length(At(i1, j1).position - At(i2, j2).position);
        spring.push_back(s);
    };
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
        {
            if (i + 1 < w) add(i, j, i + 1, j);
            if (j + 1 < h) add(i, j, i, j + 1);
            if (i + 1 < w && j + 1 < h) add(i, j, i + 1, j + 1);
            if (i > 0 && j + 1 < h) add(i, j, i - 1, j + 1);
        }
}

// One DELTA_TIME step, written the same way as the cloth sample
void Cloth::Integrate(const F3& windForce)
{
    // 1. every free particle: resultant = gravity + resistance + wind
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
        {
            Particle& p = At(i, j);
            p.resultant = F3();
            if (p.onLock || p.onDrag)
                continue;
            p.gravity = F3(0.0f, -9.8f * springMass, 0.0f);
            const F3 resistance = p.velocity * -attCoefficient;
            // the wind, with a random part (and a ripple travelling down the cloth) so it flaps
            m_Random ^= m_Random << 13; m_Random ^= m_Random >> 17; m_Random ^= m_Random << 5;
            const float random = (m_Random & 0xFFFF) / 65535.0f - 0.5f;
            const float ripple = sinf(m_Time * 6.0f - i * 0.7f + j * 0.4f);
            const F3 wind = windForce * (1.0f + gust * (0.6f * ripple + 0.8f * random));
            p.resultant = p.gravity + resistance + wind;
        }

    // 2. every spring: f1 = -k (length - natural length) along the unit vector, f2 = -f1
    for (const Spring& s : spring)
    {
        Particle& a = At(s.p1.horz, s.p1.vert);
        Particle& b = At(s.p2.horz, s.p2.vert);
        F3 vec = a.position - b.position;
        const float length = Length(vec);
        if (length < 1e-6f)
            continue;
        const float f1 = -springCoefficient * (length - s.length);
        const float f2 = -f1;
        vec *= 1.0f / length;
        a.resultant += vec * f1;
        b.resultant += vec * f2;
    }

    // 3. acceleration = force / mass, then velocity, then position
    for (Particle& p : particle)
    {
        if (p.onLock || p.onDrag)
        {
            p.velocity = F3();          // fixed or dragged: keep no speed
            continue;
        }
        p.acceleration = p.resultant * (1.0f / springMass);
        p.velocity += p.acceleration * deltaTime;
        p.position += p.velocity * deltaTime;
    }
}

// The frame's dt is split into fixed DELTA_TIME steps (k / m is large for a light banner, so one
// step a frame would blow up); what does not fit is carried to the next frame.
void Cloth::Step(float dt, const F3& windForce)
{
    m_Carry += dt;
    int steps = 0;
    while (m_Carry >= deltaTime && steps < 40)
    {
        Integrate(windForce);
        m_Carry -= deltaTime;
        m_Time += deltaTime;
        steps++;
    }
    if (steps == 40)
        m_Carry = 0.0f;
}

// ============================================================================================
// Balls
// ============================================================================================

namespace
{
    // a = b * a (Hamilton product): turn by b after a
    void QuatPremultiply(float a[4], const float b[4])
    {
        const float x = b[3] * a[0] + b[0] * a[3] + b[1] * a[2] - b[2] * a[1];
        const float y = b[3] * a[1] - b[0] * a[2] + b[1] * a[3] + b[2] * a[0];
        const float z = b[3] * a[2] + b[0] * a[1] - b[1] * a[0] + b[2] * a[3];
        const float w = b[3] * a[3] - b[0] * a[0] - b[1] * a[1] - b[2] * a[2];
        const float len = sqrtf(x * x + y * y + z * z + w * w);
        a[0] = x / len; a[1] = y / len; a[2] = z / len; a[3] = w / len;
    }
}

// Two balls touching: push them apart (the lighter one moves more), then exchange an impulse
// j along the contact normal n. Ball a gets -j n, ball b gets +j n, so m_a v_a + m_b v_b is
// the same before and after: momentum is conserved. j comes from the restitution e:
//   closing speed after = -e x closing speed before   ->   j = (1 + e) v_close / (1/m_a + 1/m_b)
void BallWorld::Collide(Ball& a, Ball& b, std::vector<BallEvent>& out)
{
    const F3 d = b.pos - a.pos;
    const float dist = Length(d);
    const float minDist = a.radius + b.radius;
    if (dist >= minDist || dist < 1e-6f)
        return;
    const F3 n = d * (1.0f / dist);
    const float ia = 1.0f / a.mass, ib = 1.0f / b.mass;

    const float overlap = minDist - dist;
    a.pos -= n * (overlap * ia / (ia + ib));
    b.pos += n * (overlap * ib / (ia + ib));

    const float closing = Dot(a.vel - b.vel, n);        // > 0: moving into each other
    if (closing <= 0.0f)
        return;
    const float j = (1.0f + restitution) * closing / (ia + ib);
    a.vel -= n * (j * ia);
    b.vel += n * (j * ib);

    if (closing > 1.0f)
    {
        BallEvent e;
        e.type = BallEvent::Impact;
        e.pos = a.pos + n * a.radius;
        e.strength = closing;
        out.push_back(e);
    }
}

// Against something that does not move (infinite mass): bounce off along the normal
void BallWorld::CollideStatic(Ball& b, const F3& normal, float depth)
{
    b.pos += normal * depth;
    const float vn = Dot(b.vel, normal);
    if (vn < 0.0f)
        b.vel -= normal * (vn * (1.0f + restitution));
}

// Rolling without slipping: the spin axis is up x velocity, the angle is distance / radius
void BallWorld::Roll(Ball& b, float dt)
{
    const F3 flat(b.vel.x, 0.0f, b.vel.z);
    const float speed = Length(flat);
    if (speed < 1e-4f)
        return;
    const F3 axis = Normalize(Cross(F3(0.0f, 1.0f, 0.0f), flat));
    const float angle = speed * dt / b.radius;
    const float s = sinf(angle * 0.5f);
    const float dq[4] = { axis.x * s, axis.y * s, axis.z * s, cosf(angle * 0.5f) };
    QuatPremultiply(b.q, dq);
}

void BallWorld::Step(float dt, std::vector<BallEvent>& out)
{
    const int subSteps = 4;
    const float h = dt / subSteps;
    const F3 gravity(0.0f, -9.8f, 0.0f);

    for (int step = 0; step < subSteps; step++)
    {
        for (Ball& b : balls)
        {
            // Water: buoyancy takes some of the weight, and the water slows everything down
            const bool overPond = inWater && inWater(b.pos.x, b.pos.z);
            const bool under = overPond && b.pos.y < waterLevel;
            if (under && !b.wet && b.vel.y < -0.3f)
            {
                BallEvent e;
                e.type = BallEvent::Splash;
                e.pos = F3(b.pos.x, waterLevel, b.pos.z);
                e.strength = -b.vel.y;
                out.push_back(e);
            }
            b.wet = under;

            b.vel += gravity * (h * (under ? 0.45f : 1.0f));
            if (under)
                b.vel *= expf(-2.5f * h);
            b.pos += b.vel * h;
        }

        // Ball against ball (every pair once)
        for (size_t i = 0; i < balls.size(); i++)
            for (size_t k = i + 1; k < balls.size(); k++)
                Collide(balls[i], balls[k], out);

        for (Ball& b : balls)
        {
            // Rocks and posts
            for (const StaticSphere& r : rocks)
            {
                const F3 d = b.pos - r.c;
                const float dist = Length(d);
                if (dist < r.r + b.radius && dist > 1e-6f)
                    CollideStatic(b, d * (1.0f / dist), r.r + b.radius - dist);
            }
            for (const StaticPillar& p : pillars)
            {
                if (b.pos.y - b.radius > p.top)
                    continue;
                const F3 d(b.pos.x - p.x, 0.0f, b.pos.z - p.z);
                const float dist = Length(d);
                if (dist < p.r + b.radius && dist > 1e-6f)
                    CollideStatic(b, d * (1.0f / dist), p.r + b.radius - dist);
            }

            // The edge: the room's walls, or a round edge
            if (boxBounds)
            {
                if (b.pos.x < boxMinX + b.radius) CollideStatic(b, F3(1.0f, 0.0f, 0.0f), boxMinX + b.radius - b.pos.x);
                if (b.pos.x > boxMaxX - b.radius) CollideStatic(b, F3(-1.0f, 0.0f, 0.0f), b.pos.x - (boxMaxX - b.radius));
                if (b.pos.z < boxMinZ + b.radius) CollideStatic(b, F3(0.0f, 0.0f, 1.0f), boxMinZ + b.radius - b.pos.z);
                if (b.pos.z > boxMaxZ - b.radius) CollideStatic(b, F3(0.0f, 0.0f, -1.0f), b.pos.z - (boxMaxZ - b.radius));
            }
            else
            {
                const F3 flat(b.pos.x, 0.0f, b.pos.z);
                const float r = Length(flat);
                if (r > boundRadius - b.radius)
                    CollideStatic(b, flat * (-1.0f / r), r - (boundRadius - b.radius));
            }

            // The ground: its normal from the height's slope (finite differences)
            if (groundHeight)
            {
                const float g = groundHeight(b.pos.x, b.pos.z);
                if (b.pos.y - b.radius < g)
                {
                    const float e = 0.02f;
                    const float dx = (groundHeight(b.pos.x + e, b.pos.z) - groundHeight(b.pos.x - e, b.pos.z)) / (2.0f * e);
                    const float dz = (groundHeight(b.pos.x, b.pos.z + e) - groundHeight(b.pos.x, b.pos.z - e)) / (2.0f * e);
                    const F3 n = Normalize(F3(-dx, 1.0f, -dz));
                    b.pos.y = g + b.radius;
                    const float vn = Dot(b.vel, n);
                    if (vn < 0.0f)
                    {
                        // a hard landing bounces; a slow one just settles (no endless jitter)
                        const float bounce = vn < -0.6f ? groundBounce : 0.0f;
                        b.vel -= n * (vn * (1.0f + bounce));
                        if (vn < -1.5f)
                        {
                            BallEvent ev;
                            ev.type = BallEvent::Impact;
                            ev.pos = b.pos - n * b.radius;
                            ev.strength = -vn * 0.6f;
                            out.push_back(ev);
                        }
                    }
                    // rolling friction: the speed along the ground drops by a fixed amount per second
                    F3 tangent = b.vel - n * Dot(b.vel, n);
                    const float ts = Length(tangent);
                    const float drop = rollFriction * h * (b.wet ? 2.0f : 1.0f);
                    if (ts > drop)
                        b.vel -= tangent * (drop / ts);
                    else
                        b.vel -= tangent;
                }
            }
            Roll(b, h);
        }
    }
}

F3 BallWorld::Momentum() const
{
    F3 p;
    for (const Ball& b : balls)
        p += b.vel * b.mass;
    return p;
}

// ============================================================================================
// Water
// ============================================================================================

void WaterSurface::Init(int count, float worldSize, float centreX, float centreZ, float circle)
{
    n = count;
    size = worldSize;
    cx = centreX;
    cz = centreZ;
    radius = circle;
    m_H.assign(n * n, 0.0f);
    m_Prev.assign(n * n, 0.0f);
    m_Next.assign(n * n, 0.0f);
    m_Mask.assign(n * n, 0);
    for (int j = 1; j < n - 1; j++)
        for (int i = 1; i < n - 1; i++)
        {
            const float dx = X(i) - cx, dz = Z(j) - cz;
            m_Mask[j * n + i] = dx * dx + dz * dz < radius * radius ? 1 : 0;
        }
}

void WaterSurface::Step(float dt)
{
    const float dx = size / (n - 1);
    float k = speed * dt / dx;
    k = std::min(k * k, 0.45f);     // the scheme is stable while (c dt / dx)^2 <= 0.5
    for (int j = 1; j < n - 1; j++)
        for (int i = 1; i < n - 1; i++)
        {
            const int id = j * n + i;
            if (!m_Mask[id])
            {
                m_Next[id] = 0.0f;
                continue;
            }
            // neighbours outside the pond count as 0: the shore
            const float sum = m_H[id - 1] + m_H[id + 1] + m_H[id - n] + m_H[id + n];
            m_Next[id] = (2.0f * m_H[id] - m_Prev[id] + k * (sum - 4.0f * m_H[id])) * damping;
        }
    m_Prev.swap(m_H);       // prev <- current
    m_H.swap(m_Next);       // current <- next (m_Next now holds the old prev, overwritten next step)
}

void WaterSurface::Disturb(float x, float z, float r, float amount)
{
    for (int j = 1; j < n - 1; j++)
        for (int i = 1; i < n - 1; i++)
        {
            const float dx = X(i) - x, dz = Z(j) - z;
            const float d2 = (dx * dx + dz * dz) / (r * r);
            if (d2 < 1.0f && m_Mask[j * n + i])
                m_H[j * n + i] -= amount * (1.0f - d2) * (1.0f - d2);
        }
}

// ============================================================================================
// Curves
// ============================================================================================

namespace Curves
{
    F3 CatmullRom(const F3& p0, const F3& p1, const F3& p2, const F3& p3, float t)
    {
        const float t2 = t * t, t3 = t2 * t;
        return (p1 * 2.0f + (p2 - p0) * t + (p0 * 2.0f - p1 * 5.0f + p2 * 4.0f - p3) * t2 +
                (p1 * 3.0f - p0 - p2 * 3.0f + p3) * t3) * 0.5f;
    }

    F3 CatmullRomLoop(const std::vector<F3>& points, float u)
    {
        const int count = (int)points.size();
        u -= floorf(u);
        const float f = u * count;
        const int seg = std::min((int)f, count - 1);
        const float t = f - seg;
        auto at = [&](int i) -> const F3& { return points[(i % count + count) % count]; };
        return CatmullRom(at(seg - 1), at(seg), at(seg + 1), at(seg + 2), t);
    }

    F3 Bezier(const F3& p0, const F3& p1, const F3& p2, const F3& p3, float t)
    {
        const float s = 1.0f - t;
        return p0 * (s * s * s) + p1 * (3.0f * s * s * t) + p2 * (3.0f * s * t * t) + p3 * (t * t * t);
    }

    F3 BezierTangent(const F3& p0, const F3& p1, const F3& p2, const F3& p3, float t)
    {
        const float s = 1.0f - t;
        return (p1 - p0) * (3.0f * s * s) + (p2 - p1) * (6.0f * s * t) + (p3 - p2) * (3.0f * t * t);
    }

    void ArcBezier::Build(const F3& p0, const F3& p1, const F3& p2, const F3& p3, int samples)
    {
        p[0] = p0; p[1] = p1; p[2] = p2; p[3] = p3;
        lengths.assign(samples, 0.0f);
        F3 prev = p0;
        for (int k = 1; k < samples; k++)
        {
            const F3 q = Bezier(p0, p1, p2, p3, (float)k / (samples - 1));
            lengths[k] = lengths[k - 1] + ::Length(q - prev);
            prev = q;
        }
    }

    float ArcBezier::TAt(float s) const
    {
        const int samples = (int)lengths.size();
        if (samples < 2 || s <= 0.0f)
            return 0.0f;
        if (s >= lengths.back())
            return 1.0f;
        const int hi = (int)(std::lower_bound(lengths.begin(), lengths.end(), s) - lengths.begin());
        const int lo = std::max(0, hi - 1);
        const float span = lengths[hi] - lengths[lo];
        const float f = span > 1e-6f ? (s - lengths[lo]) / span : 0.0f;
        return (lo + f) / (samples - 1);
    }

    float SmoothStep(float t)
    {
        t = std::max(0.0f, std::min(1.0f, t));
        return t * t * (3.0f - 2.0f * t);
    }
}
