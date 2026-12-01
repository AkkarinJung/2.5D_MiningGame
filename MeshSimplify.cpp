// MeshSimplify: edge collapse with quadric error metrics, no library. See MeshSimplify.h.
#include "MeshSimplify.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <queue>
#include <unordered_map>

namespace MeshSimplify
{
    namespace
    {
        // How hard the outline of an open border or a UV seam holds its shape
        const double kBorderWeight = 10.0;
        // Extra cost for merging vertices that follow different bones
        const double kSkinWeight = 1.0;

        struct V3
        {
            double x, y, z;
        };
        V3 operator-(const V3& a, const V3& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
        double Dot(const V3& a, const V3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
        V3 Cross(const V3& a, const V3& b)
        {
            return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
        }

        // Sum of squared distances to a set of planes, as a symmetric 4x4 matrix
        struct Quadric
        {
            double a2 = 0, ab = 0, ac = 0, ad = 0, b2 = 0, bc = 0, bd = 0, c2 = 0, cd = 0, d2 = 0;

            void AddPlane(double a, double b, double c, double d, double w)
            {
                a2 += w * a * a; ab += w * a * b; ac += w * a * c; ad += w * a * d;
                b2 += w * b * b; bc += w * b * c; bd += w * b * d;
                c2 += w * c * c; cd += w * c * d;
                d2 += w * d * d;
            }
            void Add(const Quadric& q)
            {
                a2 += q.a2; ab += q.ab; ac += q.ac; ad += q.ad; b2 += q.b2;
                bc += q.bc; bd += q.bd; c2 += q.c2; cd += q.cd; d2 += q.d2;
            }
            double Error(const V3& p) const
            {
                return a2 * p.x * p.x + 2 * ab * p.x * p.y + 2 * ac * p.x * p.z + 2 * ad * p.x
                     + b2 * p.y * p.y + 2 * bc * p.y * p.z + 2 * bd * p.y
                     + c2 * p.z * p.z + 2 * cd * p.z
                     + d2;
            }
        };

        struct Collapse
        {
            double   cost;
            uint32_t from, to, version;
            bool operator<(const Collapse& o) const { return cost > o.cost; }   // min-heap
        };

    }   // namespace

    // (Not in the anonymous namespace: Progressive names it as a friend.)
        class Simplifier
        {
        public:
            Simplifier(const Vec3* positions, const Skin* skin, size_t vertexCount,
                       const std::vector<uint32_t>& indices)
                : m_Skin(skin), m_Tri(indices)
            {
                // Weld: vertices at the same position (split only by UV / normal) are one
                // point of the surface. The surface is simplified on these points; the
                // original vertices are what the triangles keep pointing at.
                struct Key
                {
                    uint32_t x, y, z;
                    bool operator==(const Key& o) const { return x == o.x && y == o.y && z == o.z; }
                };
                struct KeyHash
                {
                    size_t operator()(const Key& k) const
                    {
                        return (size_t)k.x * 73856093u ^ (size_t)k.y * 19349663u ^ (size_t)k.z * 83492791u;
                    }
                };
                std::unordered_map<Key, uint32_t, KeyHash> weld;
                weld.reserve(vertexCount);
                m_Point.resize(vertexCount);
                for (size_t v = 0; v < vertexCount; v++)
                {
                    Key key;
                    memcpy(&key.x, &positions[v].x, 4);
                    memcpy(&key.y, &positions[v].y, 4);
                    memcpy(&key.z, &positions[v].z, 4);
                    auto it = weld.find(key);
                    if (it == weld.end())
                    {
                        it = weld.emplace(key, (uint32_t)m_Pos.size()).first;
                        m_Pos.push_back({ positions[v].x, positions[v].y, positions[v].z });
                        m_Rep.push_back((uint32_t)v);
                    }
                    m_Point[v] = it->second;
                }

                const size_t points = m_Pos.size();
                m_PointTris.resize(points);
                m_Q.resize(points);
                m_Dead.assign(points, 0);
                m_Version.assign(points, 0);

                const size_t triCount = m_Tri.size() / 3;
                m_Alive.assign(triCount, 1);
                m_Live = 0;
                for (size_t t = 0; t < triCount; t++)
                {
                    const uint32_t a = P(t, 0), b = P(t, 1), c = P(t, 2);
                    if (a == b || b == c || a == c)
                    {
                        m_Alive[t] = 0;     // already degenerate
                        continue;
                    }
                    m_Live++;
                    for (int k = 0; k < 3; k++)
                        m_PointTris[P(t, k)].push_back((uint32_t)t);

                    // Plane of the triangle, weighted by its area
                    const V3 n = Cross(m_Pos[b] - m_Pos[a], m_Pos[c] - m_Pos[a]);
                    const double len = std::sqrt(Dot(n, n));
                    if (len <= 0.0)
                        continue;
                    const V3 u = { n.x / len, n.y / len, n.z / len };
                    const double d = -Dot(u, m_Pos[a]);
                    for (int k = 0; k < 3; k++)
                        m_Q[P(t, k)].AddPlane(u.x, u.y, u.z, d, len * 0.5);
                }

                // Borders and seams: a plane standing on the edge, at right angles to the
                // triangle, so sliding along the edge is free but moving off it is not
                for (size_t t = 0; t < triCount; t++)
                {
                    if (!m_Alive[t])
                        continue;
                    const V3 n = TriNormal((uint32_t)t);
                    const double nlen = std::sqrt(Dot(n, n));
                    if (nlen <= 0.0)
                        continue;
                    for (int k = 0; k < 3; k++)
                    {
                        const uint32_t a = P(t, k), b = P(t, (k + 1) % 3);
                        if (!IsBorderOrSeamEdge((uint32_t)t, k))
                            continue;
                        const V3 e = m_Pos[b] - m_Pos[a];
                        V3 m = Cross(e, n);
                        const double mlen = std::sqrt(Dot(m, m));
                        if (mlen <= 0.0)
                            continue;
                        m = { m.x / mlen, m.y / mlen, m.z / mlen };
                        const double d = -Dot(m, m_Pos[a]);
                        const double w = kBorderWeight * Dot(e, e);
                        m_Q[a].AddPlane(m.x, m.y, m.z, d, w);
                        m_Q[b].AddPlane(m.x, m.y, m.z, d, w);
                    }
                }
            }

            // Collapse until 'target' triangles are left (0 = as far as possible). Every
            // change is recorded in 'out' so any level of detail can be replayed later.
            void Run(size_t target, Progressive& out)
            {
                out.m_Original = m_Tri;
                out.m_StartAlive = m_Alive;
                out.m_StartLive = m_Live;
                out.m_Edits.clear();
                out.m_Kills.clear();
                out.m_Steps.clear();
                m_Out = &out;

                for (uint32_t p = 0; p < (uint32_t)m_Pos.size(); p++)
                    PushBest(p);

                while (m_Live > target && !m_Heap.empty())
                {
                    const Collapse c = m_Heap.top();
                    m_Heap.pop();
                    if (m_Dead[c.from] || c.version != m_Version[c.from])
                        continue;                                   // out of date

                    // Check again: the neighbourhood may have changed since it was queued
                    const double cost = m_Dead[c.to] ? -1.0 : Evaluate(c.from, c.to);
                    if (cost < 0.0 || cost > c.cost * 1.000001 + 1e-30)
                    {
                        m_Version[c.from]++;
                        PushBest(c.from);
                        continue;
                    }
                    Execute(c.from, c.to);
                    out.m_Steps.push_back({ (uint32_t)out.m_Edits.size(), (uint32_t)out.m_Kills.size(), m_Live });
                }
                m_Out = nullptr;
            }

        private:
            const Skin*                         m_Skin;
            std::vector<uint32_t>               m_Tri;          // vertex index per corner
            std::vector<char>                   m_Alive;        // per triangle
            size_t                              m_Live;
            std::vector<uint32_t>               m_Point;        // vertex -> welded point
            std::vector<V3>                     m_Pos;          // per point
            std::vector<uint32_t>               m_Rep;          // per point: one of its vertices (for skin)
            std::vector<std::vector<uint32_t>>  m_PointTris;    // per point: triangles using it
            std::vector<Quadric>                m_Q;
            std::vector<char>                   m_Dead;
            std::vector<uint32_t>               m_Version;
            std::priority_queue<Collapse>       m_Heap;
            Progressive*                        m_Out = nullptr;    // history being recorded

            // scratch, reused
            std::vector<std::pair<uint32_t, uint32_t>> m_Remap;   // vertex of 'from' -> vertex of 'to'
            std::vector<uint32_t> m_NbB;

            uint32_t P(size_t t, int k) const { return m_Point[m_Tri[t * 3 + k]]; }
            bool Has(uint32_t t, uint32_t p) const { return P(t, 0) == p || P(t, 1) == p || P(t, 2) == p; }

            V3 TriNormal(uint32_t t) const
            {
                const V3& a = m_Pos[P(t, 0)];
                return Cross(m_Pos[P(t, 1)] - a, m_Pos[P(t, 2)] - a);
            }

            void Prune(uint32_t p)
            {
                std::vector<uint32_t>& list = m_PointTris[p];
                list.erase(std::remove_if(list.begin(), list.end(),
                    [&](uint32_t t) { return !m_Alive[t]; }), list.end());
            }

            void Neighbours(uint32_t p, std::vector<uint32_t>& out)
            {
                out.clear();
                for (uint32_t t : m_PointTris[p])
                {
                    if (!m_Alive[t])
                        continue;
                    for (int k = 0; k < 3; k++)
                    {
                        const uint32_t q = P(t, k);
                        if (q != p && std::find(out.begin(), out.end(), q) == out.end())
                            out.push_back(q);
                    }
                }
            }

            int EdgeTris(uint32_t a, uint32_t b) const
            {
                int n = 0;
                for (uint32_t t : m_PointTris[a])
                    if (m_Alive[t] && Has(t, b))
                        n++;
                return n;
            }

            // Edge k of triangle t: open border (one triangle), or a seam (the triangle on
            // the other side uses different vertices at either end, e.g. other UVs)
            bool IsBorderOrSeamEdge(uint32_t t, int k)
            {
                const uint32_t va = m_Tri[t * 3 + k], vb = m_Tri[t * 3 + (k + 1) % 3];
                const uint32_t a = m_Point[va], b = m_Point[vb];
                int others = 0;
                for (uint32_t o : m_PointTris[a])
                {
                    if (o == t || !m_Alive[o] || !Has(o, b))
                        continue;
                    others++;
                    for (int j = 0; j < 3; j++)
                    {
                        const uint32_t v = m_Tri[o * 3 + j];
                        if ((m_Point[v] == a && v != va) || (m_Point[v] == b && v != vb))
                            return true;    // seam
                    }
                }
                return others == 0;         // border
            }

            // What Evaluate needs to know about 'from', worked out once for all its candidates
            struct FromInfo
            {
                std::vector<uint32_t> nb;       // neighbour points
                std::vector<int>      shared;   // triangles on the edge to each neighbour
                bool locked = false;            // non-manifold: leave it alone
                bool border = false;
                double area = 0.0;
            };
            FromInfo m_Info;    // scratch for PushBest

            void Describe(uint32_t from, FromInfo& info)
            {
                Prune(from);
                Neighbours(from, info.nb);
                info.shared.assign(info.nb.size(), 0);
                info.locked = info.border = false;
                info.area = 0.0;
                for (uint32_t t : m_PointTris[from])
                {
                    for (int k = 0; k < 3; k++)
                    {
                        const uint32_t q = P(t, k);
                        if (q == from)
                            continue;
                        for (size_t i = 0; i < info.nb.size(); i++)
                            if (info.nb[i] == q)
                                info.shared[i]++;
                    }
                    const V3 n = TriNormal(t);
                    info.area += 0.5 * std::sqrt(Dot(n, n));
                }
                for (int s : info.shared)
                {
                    if (s > 2) info.locked = true;
                    if (s == 1) info.border = true;
                }
            }

            double Evaluate(uint32_t from, uint32_t to)
            {
                FromInfo info;
                Describe(from, info);
                return Evaluate(from, to, info);
            }

            // Cost of moving point 'from' onto point 'to', or -1 if not allowed.
            // Leaves the vertex remap in m_Remap.
            double Evaluate(uint32_t from, uint32_t to, const FromInfo& info)
            {
                if (info.locked)
                    return -1.0;
                int shared = 0;
                for (size_t i = 0; i < info.nb.size(); i++)
                    if (info.nb[i] == to)
                        shared = info.shared[i];
                if (shared == 0)
                    return -1.0;

                // A border point may only slide along its border
                if (info.border && shared != 1)
                    return -1.0;

                // Link condition: the two points must share exactly the neighbours of the
                // triangles on the edge, or the surface gets pinched
                Neighbours(to, m_NbB);
                int common = 0;
                for (uint32_t q : info.nb)
                    if (std::find(m_NbB.begin(), m_NbB.end(), q) != m_NbB.end())
                        common++;
                if (common != shared)
                    return -1.0;

                // Which vertex of 'to' each vertex of 'from' becomes, read from the triangles
                // on the edge. A vertex with no answer, or two answers, would tear a UV seam.
                m_Remap.clear();
                for (uint32_t t : m_PointTris[from])
                {
                    if (!m_Alive[t] || !Has(t, to))
                        continue;
                    uint32_t vf = 0, vt = 0;
                    for (int k = 0; k < 3; k++)
                    {
                        const uint32_t v = m_Tri[t * 3 + k];
                        if (m_Point[v] == from) vf = v;
                        if (m_Point[v] == to) vt = v;
                    }
                    bool found = false;
                    for (auto& r : m_Remap)
                        if (r.first == vf)
                        {
                            if (r.second != vt)
                                return -1.0;
                            found = true;
                        }
                    if (!found)
                        m_Remap.push_back({ vf, vt });
                }
                for (uint32_t t : m_PointTris[from])
                {
                    if (!m_Alive[t])
                        continue;
                    for (int k = 0; k < 3; k++)
                    {
                        const uint32_t v = m_Tri[t * 3 + k];
                        if (m_Point[v] != from)
                            continue;
                        bool mapped = false;
                        for (auto& r : m_Remap)
                            if (r.first == v)
                                mapped = true;
                        if (!mapped)
                            return -1.0;
                    }

                    // No triangle may flip over or collapse to nothing
                    if (Has(t, to))
                        continue;
                    const V3 before = TriNormal(t);
                    V3 c[3];
                    for (int k = 0; k < 3; k++)
                        c[k] = m_Pos[P(t, k) == from ? to : P(t, k)];
                    const V3 after = Cross(c[1] - c[0], c[2] - c[0]);
                    const double bb = Dot(before, before), aa = Dot(after, after);
                    if (aa <= bb * 1e-8 || Dot(before, after) <= 0.0)
                        return -1.0;
                }

                double cost = std::max(0.0, m_Q[from].Error(m_Pos[to]));

                // Skinning: moving a vertex onto one that follows other bones stretches the
                // mesh when it animates, so it costs as much as moving it that far off the surface
                if (m_Skin)
                {
                    const Skin& a = m_Skin[m_Rep[from]];
                    const Skin& b = m_Skin[m_Rep[to]];
                    double diff = 0.0;
                    for (int i = 0; i < 4; i++)
                    {
                        if (a.weight[i] <= 0.0f)
                            continue;
                        float other = 0.0f;
                        for (int j = 0; j < 4; j++)
                            if (b.weight[j] > 0.0f && b.bone[j] == a.bone[i])
                                other = b.weight[j];
                        diff += std::fabs(a.weight[i] - other);
                    }
                    for (int j = 0; j < 4; j++)
                    {
                        if (b.weight[j] <= 0.0f)
                            continue;
                        bool inA = false;
                        for (int i = 0; i < 4; i++)
                            if (a.weight[i] > 0.0f && a.bone[i] == b.bone[j])
                                inA = true;
                        if (!inA)
                            diff += b.weight[j];
                    }
                    const V3 e = m_Pos[to] - m_Pos[from];
                    cost += kSkinWeight * diff * Dot(e, e) * info.area;
                }
                return cost;
            }

            void PushBest(uint32_t p)
            {
                if (m_Dead[p])
                    return;
                Describe(p, m_Info);
                if (m_Info.locked)
                    return;
                double best = -1.0;
                uint32_t bestTo = 0;
                for (uint32_t q : m_Info.nb)
                {
                    const double cost = Evaluate(p, q, m_Info);
                    if (cost >= 0.0 && (best < 0.0 || cost < best))
                    {
                        best = cost;
                        bestTo = q;
                    }
                }
                if (best >= 0.0)
                    m_Heap.push({ best, p, bestTo, m_Version[p] });
            }

            void Execute(uint32_t from, uint32_t to)   // m_Remap was filled by Evaluate(from, to)
            {
                for (uint32_t t : m_PointTris[from])
                {
                    if (!m_Alive[t])
                        continue;
                    if (Has(t, to))
                    {
                        m_Alive[t] = 0;     // the triangles on the edge disappear
                        m_Live--;
                        m_Out->m_Kills.push_back(t);
                        continue;
                    }
                    for (int k = 0; k < 3; k++)
                    {
                        uint32_t& v = m_Tri[t * 3 + k];
                        if (m_Point[v] != from)
                            continue;
                        for (auto& r : m_Remap)
                            if (r.first == v)
                            {
                                v = r.second;
                                m_Out->m_Edits.push_back({ (uint32_t)(t * 3 + k), v });
                                break;
                            }
                    }
                    m_PointTris[to].push_back(t);
                }
                m_Q[to].Add(m_Q[from]);
                m_Dead[from] = 1;
                m_PointTris[from].clear();
                m_Version[from]++;

                // Everything around 'to' has a new neighbourhood: queue it again
                Prune(to);
                m_Version[to]++;
                PushBest(to);
                std::vector<uint32_t> nb;
                Neighbours(to, nb);
                for (uint32_t q : nb)
                {
                    m_Version[q]++;
                    PushBest(q);
                }
            }
        };

    void Progressive::Build(const Vec3* positions, const Skin* skin, size_t vertexCount,
                            const std::vector<uint32_t>& indices)
    {
        Simplifier simplifier(positions, skin, vertexCount, indices);
        simplifier.Run(0, *this);
    }

    std::vector<uint32_t> Progressive::Indices(size_t targetTriangles) const
    {
        std::vector<uint32_t> tri = m_Original;
        std::vector<char> alive = m_StartAlive;
        size_t edit = 0, kill = 0;
        for (const Step& step : m_Steps)
        {
            if (step.liveAfter < targetTriangles)
                break;                              // this step would go below the target
            for (; edit < step.editEnd; edit++)
                tri[m_Edits[edit].corner] = m_Edits[edit].vertex;
            for (; kill < step.killEnd; kill++)
                alive[m_Kills[kill]] = 0;
        }
        std::vector<uint32_t> out;
        for (size_t t = 0; t < alive.size(); t++)
            if (alive[t])
                for (int k = 0; k < 3; k++)
                    out.push_back(tri[t * 3 + k]);
        return out;
    }

    size_t Progressive::MinTriangles() const
    {
        return m_Steps.empty() ? m_StartLive : m_Steps.back().liveAfter;
    }

    std::vector<uint32_t> Simplify(const Vec3* positions, const Skin* skin, size_t vertexCount,
                                   const std::vector<uint32_t>& indices, size_t targetTriangles)
    {
        if (indices.size() < 3 || targetTriangles * 3 >= indices.size())
            return indices;
        Progressive progressive;
        progressive.Build(positions, skin, vertexCount, indices);
        return progressive.Indices(targetTriangles);
    }
}
