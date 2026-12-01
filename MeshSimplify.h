#pragma once
// MeshSimplify: reduce a triangle mesh to fewer triangles, with no library.
//
// Edge collapse with quadric error metrics (Garland & Heckbert): it keeps merging the
// vertex whose removal changes the shape least onto one of its neighbours, until the
// triangle count reaches the target.
//
// Every collapse moves a vertex onto an EXISTING vertex, so the result only uses the
// original vertices: their UVs, normals and bone weights stay valid and the vertex
// buffer does not change. Only the index list gets shorter.
//
// It also protects what makes a model look broken when it is simplified carelessly:
//   - UV seams and other attribute splits (a seam vertex only slides along its seam)
//   - open borders (a border vertex only slides along its border)
//   - triangles flipping over, and edges that would pinch the surface
//   - skinning: merging vertices that follow different bones costs extra, so joints
//     (shoulders, knees, fingers) keep enough triangles to bend.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace MeshSimplify
{
    struct Vec3 { float x, y, z; };

    // Up to 4 bone influences of one vertex (bone = any id that is the same for the same bone)
    struct Skin
    {
        uint64_t bone[4];
        float    weight[4];
    };

    // positions:   one per vertex (vertexCount)
    // skin:        one per vertex, or nullptr for a mesh without bones
    // indices:     3 per triangle, indexing the vertices
    // targetTriangles: stop at this many triangles (or earlier, when nothing more can go
    //                  without breaking the rules above)
    // Returns the new index list (3 per triangle, same vertex indices).
    std::vector<uint32_t> Simplify(const Vec3* positions, const Skin* skin, size_t vertexCount,
                                   const std::vector<uint32_t>& indices, size_t targetTriangles);

    // Simplify once, all the way down, and remember every step ("progressive mesh").
    // Indices() then gives any level of detail by replaying the first steps, which is fast
    // enough to follow a slider while it is dragged.
    class Progressive
    {
    public:
        void Build(const Vec3* positions, const Skin* skin, size_t vertexCount,
                   const std::vector<uint32_t>& indices);
        bool Built() const { return !m_Original.empty(); }

        std::vector<uint32_t> Indices(size_t targetTriangles) const;
        size_t MaxTriangles() const { return m_StartLive; }
        size_t MinTriangles() const;    // as far as it can go without breaking the rules above

    private:
        friend class Simplifier;
        struct Edit { uint32_t corner, vertex; };
        struct Step { uint32_t editEnd, killEnd; size_t liveAfter; };

        std::vector<uint32_t> m_Original;
        std::vector<char>     m_StartAlive;
        size_t                m_StartLive = 0;
        std::vector<Edit>     m_Edits;
        std::vector<uint32_t> m_Kills;
        std::vector<Step>     m_Steps;
    };
}
