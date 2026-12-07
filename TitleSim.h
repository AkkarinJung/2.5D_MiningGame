#pragma once
// TitleSim: the CPU simulations behind the title screen. No Direct3D in here: TitleStage
// turns these numbers into meshes and draws them.
//
//   ElasticBand   - the lantern's chain: the class's elastic band (tension up + down, gravity, resistance)
//   SpringMotion  - the spider on its thread: the class's spring motion (a ball on one spring)
//   Cloth         - the banners: the class's spring cloth (gravity + resistance + wind, Euler steps)
//   BallWorld     - gems as spheres: collisions between them conserve momentum (impulses along
//                   the contact normal, weighted by 1 / mass), plus ground, rock and water contact
//   WaterSurface  - a height field solving the 2D wave equation: splashes spread as ripples
//   Curves        - Catmull-Rom spline (camera path), cubic Bezier with an arc-length table (rails)

#include <vector>
#include <cmath>
#include <functional>

// ---- A small 3D vector for the simulations
struct F3
{
    float x = 0.0f, y = 0.0f, z = 0.0f;
    F3() {}
    F3(float ax, float ay, float az) : x(ax), y(ay), z(az) {}
    F3 operator+(const F3& o) const { return F3(x + o.x, y + o.y, z + o.z); }
    F3 operator-(const F3& o) const { return F3(x - o.x, y - o.y, z - o.z); }
    F3 operator*(float s) const { return F3(x * s, y * s, z * s); }
    F3 operator-() const { return F3(-x, -y, -z); }
    F3& operator+=(const F3& o) { x += o.x; y += o.y; z += o.z; return *this; }
    F3& operator-=(const F3& o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
    F3& operator*=(float s) { x *= s; y *= s; z *= s; return *this; }
};
inline float Dot(const F3& a, const F3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline F3 Cross(const F3& a, const F3& b) { return F3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
inline float Length(const F3& a) { return sqrtf(Dot(a, a)); }
inline F3 Normalize(const F3& a, const F3& fallback = F3(0.0f, 1.0f, 0.0f))
{
    const float len = Length(a);
    return len > 1e-6f ? a * (1.0f / len) : fallback;
}
inline F3 Lerp(const F3& a, const F3& b, float t) { return a + (b - a) * t; }

// ---- Elastic band (the lantern's chain), the same model as the class's elastic band sample
// (ゴムひも): a column of point masses, each joined to the one above and the one below by a
// spring. For every point, top to bottom:
//   1. tension_up   = k (length - natural length) along the unit vector to the point above
//   2. tension_down = k (length - natural length) along the unit vector to the point below
//   3. gravity      = m * -9.8
//   4. resistance   = -velocity * att
//   5. resultant    = 1 + 2 + 3 + 4 (+ an outside push)
//   6. acceleration = resultant / m;  7. velocity += acceleration * dt;  8. position += velocity * dt
// Point 0 is locked (it hangs from the bracket).
struct ElasticBand
{
    struct Spring
    {
        bool onLock = false;        // fixed (does not move)
        bool onDrag = false;        // held by the mouse (moved by the title, not by the physics)
        float mass = 1.0f;          // SPRING_MASS (here each point can differ: the lantern is heavy)
        F3 position;                // Position
        F3 velocity;                // Velocity
        F3 acceleration;            // Acceleration
        F3 resultant;               // Resultant force
        F3 gravity;                 // Gravity
        F3 tension_up;              // Tension toward the point above
        F3 tension_down;            // Tension toward the point below
    };

    std::vector<Spring> spring;
    float springLength = 0.12f;         // SPRING_DEFAULT_LENGTH: natural length (m)
    float springCoefficient = 2000.0f;  // SPRING_COEFFICIENT: k (N/m)
    float attCoefficient = 0.05f;       // ATT_COEFFICIENT: resistance per unit speed
    float deltaTime = 1.0f / 1200.0f;   // one step (s); Step runs as many as fit in the frame

    // count points straight down from top, length apart; the last one has endMass
    void Build(const F3& top, int count, float length, float mass, float endMass);
    // push: an outside force on the last point (the draft on the lantern)
    void Step(float dt, const F3& push = F3());

private:
    void Integrate(const F3& push);
    float m_Carry = 0.0f;
};

// ---- Spring motion (the spider on its thread), the same model as the class's spring motion sample (ばね運動):
// a ball hanging from a fixed point on one spring (here a spider on a stretchy silk thread).
//   Spring: length = |ball - end point|;  tension = -(unit vector end -> ball) * k (length - natural length)
//   Ball:   1. gravity = m * -9.8;  2. resistance = -att * velocity
//           3. resultant = gravity + tension + resistance (+ an outside push)
//           5. acceleration = resultant / m;  6. velocity += acceleration * dt;  7. position += velocity * dt
// As in the sample, the ball moves first using the spring's tension, then the spring is measured again.
struct SpringMotion
{
    struct Spring
    {
        F3 position;                // end point (Position): the bracket
        F3 tension;                 // Tension on the ball
        float length = 0.0f;        // current length
    };
    struct Ball
    {
        F3 position;                // Position
        F3 velocity;                // Velocity
        F3 acceleration;            // Acceleration
        F3 resultant;               // Resultant force
        F3 gravity;                 // Gravity
        float mass = 1.0f;          // Mass
        bool onDrag = false;        // held by the mouse: no velocity, the title moves it
    };

    Spring spring;
    Ball ball;
    float springLength = 0.72f;         // SPRING_DEFAULT_LENGTH: natural length (m)
    float springCoefficient = 300.0f;   // SPRING_COEFFICIENT: k (N/m)
    float attCoefficient = 0.3f;        // ATT_COEFFICIENT: resistance per unit speed
    float deltaTime = 1.0f / 600.0f;    // one step (s); Step runs as many as fit in the frame

    // the ball starts at rest straight below the end point, at the natural length
    void Build(const F3& endPoint, float length, float mass);
    // push: an outside force on the ball (the draft)
    void Step(float dt, const F3& push = F3());

private:
    void ExecBall(const F3& push);
    void ExecSpring();
    float m_Carry = 0.0f;
};

// Cloth: particles joined by springs, the same model as the class's cloth sample (布).
// Particle (i, j) is index j * w + i; column 0 is locked (the top edge, held by the rod).
// Springs: horizontal, vertical and both diagonals of every grid square. Each step:
//   resultant = gravity (m * -9.8) + resistance (-v * att) + wind
//   every spring:  f1 = -k (length - natural length) along the unit vector p1 - p2,  f2 = -f1
//   acceleration = resultant / m;  velocity += acceleration * dt;  position += velocity * dt
struct Cloth
{
    struct Particle
    {
        bool onLock = false;        // fixed (does not move)
        bool onDrag = false;        // held by the mouse (moved by the title, not by the physics)
        F3 position;                // Position
        F3 velocity;                // Velocity
        F3 acceleration;            // Acceleration
        F3 resultant;               // Resultant force
        F3 gravity;                 // Gravity
    };
    struct PRef { int horz, vert; };
    struct Spring
    {
        PRef p1, p2;                // the two particles it joins
        float length;               // natural length
    };

    std::vector<Particle> particle;
    std::vector<Spring> spring;
    int w = 0, h = 0;               // particles along (horz) and across (vert)
    float springMass = 0.015f;      // SPRING_MASS: mass of one particle (kg)
    float springCoefficient = 500.0f;   // SPRING_COEFFICIENT: k (N/m)
    float attCoefficient = 0.03f;   // ATT_COEFFICIENT: air resistance per unit speed
    float deltaTime = 1.0f / 600.0f;    // DELTA_TIME: one integration step (s); Step runs as many as fit in dt
    float gust = 0.6f;              // how much the wind varies from particle to particle (the random part)

    void Build(const F3& topLeft, const F3& right, const F3& down, int w, int h, float spacing, float mass);
    // windForce: the wind's force on one particle (N)
    void Step(float dt, const F3& windForce);
    Particle& At(int i, int j) { return particle[j * w + i]; }
    const F3& P(int i, int j) const { return particle[j * w + i].position; }

private:
    void Integrate(const F3& windForce);
    float m_Time = 0.0f;
    float m_Carry = 0.0f;
    unsigned m_Random = 0x2545F491u;
};

// ---- Gems: spheres with momentum-conserving collisions
struct Ball
{
    F3 pos, vel;
    float radius = 0.1f;
    float mass = 1.0f;
    int kind = 0;                   // which gem (colour, set by the title)
    float q[4] = { 0.0f, 0.0f, 0.0f, 1.0f };   // orientation quaternion (x, y, z, w): rolls as it moves
    bool wet = false;               // under the water surface
};

struct StaticSphere { F3 c; float r; };             // rocks
struct StaticPillar { float x, z, r, top; };         // posts, pedestal (vertical cylinders)

struct BallEvent
{
    enum Type { Impact, Splash } type;
    F3 pos;
    float strength;                 // closing speed (m/s)
};

class BallWorld
{
public:
    std::vector<Ball> balls;
    std::vector<StaticSphere> rocks;
    std::vector<StaticPillar> pillars;
    std::function<float(float, float)> groundHeight;    // y of the ground at (x, z)
    std::function<bool(float, float)> inWater;          // (x, z) is over the pond
    float waterLevel = 0.0f;
    float boundRadius = 7.0f;       // a round edge: balls bounce back from it (boxBounds false)
    bool  boxBounds = false;        // true: a rectangular room (walls at boxMinX..boxMaxX, boxMinZ..boxMaxZ) instead
    float boxMinX = -5.0f, boxMaxX = 5.0f, boxMinZ = -5.0f, boxMaxZ = 5.0f;
    float restitution = 0.55f;      // ball-ball bounciness (0 = dead, 1 = perfectly elastic)
    float groundBounce = 0.35f;
    float rollFriction = 1.2f;      // speed lost per second while rolling on the ground

    // Advance; events (strong impacts, splashes) are appended to out
    void Step(float dt, std::vector<BallEvent>& out);
    // Total momentum (sum of m v), for the debug readout: unchanged by ball-ball collisions
    F3 Momentum() const;

private:
    void Collide(Ball& a, Ball& b, std::vector<BallEvent>& out);
    void CollideStatic(Ball& b, const F3& normal, float depth);
    void Roll(Ball& b, float dt);
};

// ---- Water: 2D wave equation on a height grid
// h_next = 2 h - h_prev + (c dt / dx)^2 * (sum of 4 neighbours - 4 h), times a little damping.
// Cells outside the pond's circle stay at 0 (the shore reflects the waves).
class WaterSurface
{
public:
    int n = 0;                      // n x n points
    float size = 1.0f;              // world size of the square
    float cx = 0.0f, cz = 0.0f;     // centre
    float radius = 1.0f;            // the pond's circle
    float speed = 1.3f;             // wave speed (m/s)
    float damping = 0.992f;

    void Init(int n, float size, float cx, float cz, float radius);
    void Step(float dt);
    void Disturb(float x, float z, float r, float amount);     // push the surface down (a drop)
    float Height(int i, int j) const { return m_H[j * n + i]; }
    float X(int i) const { return cx - size * 0.5f + size * i / (n - 1); }
    float Z(int j) const { return cz - size * 0.5f + size * j / (n - 1); }
    bool Inside(int i, int j) const { return m_Mask[j * n + i] != 0; }

private:
    std::vector<float> m_H, m_Prev, m_Next;
    std::vector<unsigned char> m_Mask;
};

// ---- Parametric curves
namespace Curves
{
    // Catmull-Rom through p1..p2 (p0, p3 are the neighbours), t in 0..1
    F3 CatmullRom(const F3& p0, const F3& p1, const F3& p2, const F3& p3, float t);
    // A closed loop through all points, u in 0..1 around the whole loop
    F3 CatmullRomLoop(const std::vector<F3>& points, float u);
    // Cubic Bezier and its tangent (derivative), t in 0..1
    F3 Bezier(const F3& p0, const F3& p1, const F3& p2, const F3& p3, float t);
    F3 BezierTangent(const F3& p0, const F3& p1, const F3& p2, const F3& p3, float t);

    // A Bezier with an arc-length table, so things can move along it at a chosen speed
    struct ArcBezier
    {
        F3 p[4];
        std::vector<float> lengths;  // arc length at t = k / (samples - 1)
        void Build(const F3& p0, const F3& p1, const F3& p2, const F3& p3, int samples = 128);
        float Length() const { return lengths.empty() ? 0.0f : lengths.back(); }
        float TAt(float s) const;    // the t that is s along the curve
        F3 At(float s) const { return Bezier(p[0], p[1], p[2], p[3], TAt(s)); }
        F3 Tangent(float s) const { return Normalize(BezierTangent(p[0], p[1], p[2], p[3], TAt(s)), F3(0, 0, 1)); }
    };

    float SmoothStep(float t);       // 0..1 eased (3t^2 - 2t^3), clamped
}
