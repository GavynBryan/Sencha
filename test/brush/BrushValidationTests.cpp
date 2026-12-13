#include "brush/BrushOps.h"
#include "brush/BrushValidation.h"

#include "BrushMeshChecks.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <vector>

namespace
{
    // A concave closed manifold: an L-shaped hexagonal prism. Vertex rings are
    // geometrically valid polygons; per-face winding direction is intentionally
    // left arbitrary so BrushOrientFacesOutward has something to fix.
    BrushMesh MakeLPrism()
    {
        BrushMesh m;
        m.Vertices = {
            BrushVertex{ { 0, 0, 0 } }, BrushVertex{ { 2, 0, 0 } }, BrushVertex{ { 2, 1, 0 } },
            BrushVertex{ { 1, 1, 0 } }, BrushVertex{ { 1, 2, 0 } }, BrushVertex{ { 0, 2, 0 } },
            BrushVertex{ { 0, 0, 1 } }, BrushVertex{ { 2, 0, 1 } }, BrushVertex{ { 2, 1, 1 } },
            BrushVertex{ { 1, 1, 1 } }, BrushVertex{ { 1, 2, 1 } }, BrushVertex{ { 0, 2, 1 } },
        };
        m.Faces = {
            BrushFace{ { 0, 1, 2, 3, 4, 5 }, {} },      // bottom cap
            BrushFace{ { 6, 7, 8, 9, 10, 11 }, {} },    // top cap
            BrushFace{ { 0, 1, 7, 6 }, {} },
            BrushFace{ { 1, 2, 8, 7 }, {} },
            BrushFace{ { 2, 3, 9, 8 }, {} },
            BrushFace{ { 3, 4, 10, 9 }, {} },
            BrushFace{ { 4, 5, 11, 10 }, {} },
            BrushFace{ { 5, 0, 6, 11 }, {} },
        };
        return m;
    }

}

TEST(BrushValidation, WeldMergesCoincidentVertices)
{
    BrushMesh mesh;
    // A quad with a duplicated corner (same position as vertex 0).
    mesh.Vertices = {
        BrushVertex{ { 0, 0, 0 } },
        BrushVertex{ { 1, 0, 0 } },
        BrushVertex{ { 1, 1, 0 } },
        BrushVertex{ { 0, 0, 0 } }, // duplicate of vertex 0
    };
    mesh.Faces = { BrushFace{ { 0, 1, 2, 3 }, {} } };

    BrushWeldVertices(mesh);
    EXPECT_EQ(mesh.Vertices.size(), 3u);
    // Loop collapsed the duplicate (3 → triangle).
    EXPECT_EQ(mesh.Faces[0].Loop.size(), 3u);
}

TEST(BrushValidation, OrientFacesOutwardFixesInwardWinding)
{
    // Box with every face wound the wrong way. Repair no longer reorients, so the
    // explicit orient pass is what fixes it.
    BrushMesh box = BrushOps::MakeBox({ 1, 1, 1 });
    for (BrushFace& face : box.Faces)
        std::reverse(face.Loop.begin(), face.Loop.end());

    BrushOrientFacesOutward(box);
    const Vec3d center = BrushMeshCentroid(box);
    for (const BrushFace& face : box.Faces)
        EXPECT_GT(BrushComputeFaceNormal(box, face).Dot(BrushFaceCentroid(box, face) - center), 0.0f);
}

TEST(BrushValidation, OrientFacesOutwardHandlesConcave)
{
    BrushMesh l = MakeLPrism();
    // Scramble: flip a subset of loops so the winding starts inconsistent.
    std::reverse(l.Faces[0].Loop.begin(), l.Faces[0].Loop.end());
    std::reverse(l.Faces[3].Loop.begin(), l.Faces[3].Loop.end());
    std::reverse(l.Faces[6].Loop.begin(), l.Faces[6].Loop.end());

    BrushOrientFacesOutward(l);

    // The convex centroid heuristic could not guarantee these for a reflex corner.
    EXPECT_TRUE(IsConsistentlyWound(l));
    EXPECT_GT(BrushSignedVolume(l), 0.0); // net outward
    for (const BrushFace& face : l.Faces)
        EXPECT_GT(face.Normal.Dot(BrushComputeFaceNormal(l, face)), 0.99f); // cached matches winding
}

TEST(BrushValidation, RepairLeavesOrientedConcaveWindingAlone)
{
    BrushMesh l = MakeLPrism();
    BrushOrientFacesOutward(l); // now consistent + outward

    const BrushMesh before = l;
    const BrushRepairResult result = BrushValidateAndRepair(l);
    EXPECT_TRUE(result.Ok);
    EXPECT_FALSE(result.Changed); // repair recomputes normals but does not re-wind
    for (std::size_t i = 0; i < l.Faces.size(); ++i)
        EXPECT_EQ(l.Faces[i].Loop, before.Faces[i].Loop);
}

TEST(BrushValidation, ExtrudeOnConcaveBrushKeepsNeighboursConsistent)
{
    BrushMesh l = MakeLPrism();
    BrushOrientFacesOutward(l);

    // Extrude the top cap (+Z). The reported bug had the post-edit repair flip
    // unrelated faces inward (backface culling); repair no longer reorients.
    std::uint32_t topCap = 0;
    for (std::uint32_t i = 0; i < l.Faces.size(); ++i)
        if (BrushComputeFaceNormal(l, l.Faces[i]).Z > 0.9f)
            topCap = i;

    const BrushMesh extruded = BrushOps::ExtrudeFace(l, topCap, 1.0f);
    EXPECT_TRUE(IsConsistentlyWound(extruded));
    EXPECT_GT(BrushSignedVolume(extruded), 0.0);
}

TEST(BrushValidation, RepairIsIdempotent)
{
    BrushMesh box = BrushOps::MakeBox({ 1, 1, 1 }); // already repaired by MakeBox
    const BrushRepairResult second = BrushValidateAndRepair(box);
    EXPECT_TRUE(second.Ok);
    EXPECT_TRUE(second.Closed);
    EXPECT_FALSE(second.Changed);
}

TEST(BrushValidation, RepairDropsUnreferencedVertices)
{
    BrushMesh box = BrushOps::MakeBox({ 1, 1, 1 });
    box.Vertices.push_back(BrushVertex{ { 9, 9, 9 } }); // orphan
    BrushValidateAndRepair(box);
    EXPECT_EQ(box.Vertices.size(), 8u);
}

TEST(BrushValidation, RepairReportsOpenMesh)
{
    BrushMesh box = BrushOps::MakeBox({ 1, 1, 1 });
    box.Faces.pop_back();
    const BrushRepairResult result = BrushValidateAndRepair(box);
    EXPECT_TRUE(result.Ok);       // usable
    EXPECT_FALSE(result.Closed);  // but open
}

TEST(BrushValidation, RepairRejectsEmptyMesh)
{
    BrushMesh empty;
    const BrushRepairResult result = BrushValidateAndRepair(empty);
    EXPECT_FALSE(result.Ok);
}

TEST(BrushValidation, SoftEdgesSurviveWeldAndCompaction)
{
    BrushMesh box = BrushOps::MakeBox({ 1.0f, 1.0f, 1.0f });
    const std::uint32_t a = box.Faces[0].Loop[0];
    const std::uint32_t b = box.Faces[0].Loop[1];
    BrushSetEdgeSoft(box, a, b, true);
    const Vec3d pa = box.Vertices[a].Position;
    const Vec3d pb = box.Vertices[b].Position;

    // Append junk vertices before the repair: compaction remaps indices.
    box.Vertices.insert(box.Vertices.begin(), BrushVertex{ { 9.0f, 9.0f, 9.0f } });
    for (BrushFace& face : box.Faces)
        for (std::uint32_t& index : face.Loop)
            ++index;
    for (std::array<std::uint32_t, 2>& edge : box.SoftEdges)
    {
        ++edge[0];
        ++edge[1];
    }

    EXPECT_TRUE(BrushValidateAndRepair(box).Ok);
    ASSERT_EQ(box.SoftEdges.size(), 1u);
    // The pair still names the same geometric edge after the remap.
    const Vec3d qa = box.Vertices[box.SoftEdges[0][0]].Position;
    const Vec3d qb = box.Vertices[box.SoftEdges[0][1]].Position;
    const bool same = ((qa - pa).SqrMagnitude() < 1e-8f && (qb - pb).SqrMagnitude() < 1e-8f)
                   || ((qa - pb).SqrMagnitude() < 1e-8f && (qb - pa).SqrMagnitude() < 1e-8f);
    EXPECT_TRUE(same);
}

TEST(BrushValidation, StaleSoftEdgesArePruned)
{
    BrushMesh box = BrushOps::MakeBox({ 1.0f, 1.0f, 1.0f });
    // A pair that is not a topological edge (a body diagonal) must be pruned.
    const std::uint32_t a = box.Faces[0].Loop[0];
    const std::uint32_t c = box.Faces[0].Loop[2];
    box.SoftEdges.push_back(BrushSoftEdgeKey(a, c));
    EXPECT_TRUE(BrushValidateAndRepair(box).Ok);
    EXPECT_TRUE(box.SoftEdges.empty());
}
