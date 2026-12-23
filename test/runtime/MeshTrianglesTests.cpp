// What a mesh keeps in main memory answers for the mesh it was copied from: the triangles in a box, cut to
// a decal as the whole mesh would be, and the nearest point that faces a direction.

#include "../support/RandomTriangles.h"

#include <assets/static_mesh/MeshGeometry.h>
#include <assets/static_mesh/MeshTriangles.h>
#include <assets/static_mesh/StaticMeshPrimitives.h>
#include <render/DecalClip.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>
#include <vector>

namespace
{
constexpr std::uint32_t kEverySection = 0xFFFFFFFFu;
constexpr float kWithin = ToRadians(60.0f); // of a direction

// Zero for a triangle with no area.
Vec3d UnitNormalOf(const Triangle3d& triangle)
{
    const Vec3d areaNormal = AreaNormalOf(triangle);
    return areaNormal.Magnitude() > 0.0f ? areaNormal.Normalized() : Vec3d::Zero();
}

// Three sections, none of whose triangles share a vertex.
MeshGeometry MeshOf(const std::vector<Triangle3d>& triangles)
{
    MeshGeometry mesh;
    for (const Triangle3d& triangle : triangles)
        for (const Vec3d& corner : { triangle.V0, triangle.V1, triangle.V2 })
        {
            const auto number = static_cast<std::uint16_t>(mesh.Vertices.size());
            mesh.Indices.push_back(number);
            mesh.Vertices.push_back({ .Position = corner, .Normal = UnitNormalOf(triangle),
                                      .LightmapU = number, .LightmapV = static_cast<std::uint16_t>(number * 3) });
        }
    const auto total = static_cast<std::uint32_t>(mesh.Indices.size());
    const std::uint32_t third = total / 9 * 3;
    for (const std::uint32_t first : { 0u, third, third * 2 })
        mesh.Sections.push_back({ .IndexOffset = first, .IndexCount = first == third * 2 ? total - first : third,
                                  .VertexCount = total });
    return mesh;
}

std::vector<std::uint32_t> IndicesOfSections(const MeshGeometry& mesh, std::uint32_t sectionMask)
{
    std::vector<std::uint32_t> indices;
    for (std::size_t section = 0; section < mesh.Sections.size(); ++section)
        if ((sectionMask >> section & 1u) != 0)
        {
            const auto first = mesh.Indices.begin() + mesh.Sections[section].IndexOffset;
            indices.insert(indices.end(), first, first + mesh.Sections[section].IndexCount);
        }
    return indices;
}

std::vector<Transform3f> Placements()
{
    const Quatf turned = Quatf::FromAxisAngle(Vec3d(1.0f, 2.0f, -0.5f).Normalized(), 0.8f);
    return { Transform3f::Identity(),
             { Vec3d(3.0f, -2.0f, 7.0f), turned, Vec3d(1.0f, 1.0f, 1.0f) },
             { Vec3d(3.0f, -2.0f, 7.0f), turned, Vec3d(0.4f, 3.0f, 1.5f) },
             { Vec3d(-9.0f, 1.0f, 0.0f), turned, Vec3d(-1.0f, 1.0f, 2.0f) } };
}

bool SameBytes(const std::vector<StaticMeshVertex>& a, const std::vector<StaticMeshVertex>& b)
{
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(StaticMeshVertex)) == 0;
}

std::optional<float> NearestFacingOfAll(const MeshGeometry& mesh, const FacingPointQuery& query,
                                        const Transform3f& toWorld, std::uint32_t sectionMask)
{
    const std::vector<std::uint32_t> indices = IndicesOfSections(mesh, sectionMask);
    const float windingSign = toWorld.Scale.X * toWorld.Scale.Y * toWorld.Scale.Z < 0.0f ? -1.0f : 1.0f;
    std::optional<float> nearest;
    for (std::size_t first = 0; first < indices.size(); first += 3)
    {
        const auto corner = [&](std::size_t i)
        { return toWorld.TransformPoint(mesh.Vertices[indices[first + i]].Position); };
        const Triangle3d placed{ corner(0), corner(1), corner(2) };
        const Vec3d normal = UnitNormalOf(placed) * windingSign;
        const float cosine = normal.Dot(query.WantedNormal);
        if (cosine <= 0.0f || cosine < std::cos(query.LargestFacingAngle))
            continue;
        const float distance = Vec3d::Distance(query.From, NearestPointOnTriangle(query.From, placed));
        if (distance < nearest.value_or(query.Reach))
            nearest = distance;
    }
    return nearest;
}
}

TEST(MeshTriangles, CopiesEveryTriangleOfTheSectionsWhoseBoundsMeetTheBox)
{
    RandomTriangles random;
    const MeshGeometry mesh = MeshOf(random.Make(1500, 15.0f));
    const MeshTriangles kept(mesh);
    for (std::uint32_t question = 0; question < 300; ++question)
    {
        const Vec3d corner = random.Within(15.0f);
        Aabb3d box(corner, corner);
        box.ExpandToInclude(corner + random.Within(5.0f));
        const std::uint32_t sectionMask = question % 8;

        std::vector<std::uint32_t> expected;
        const std::vector<std::uint32_t> all = IndicesOfSections(mesh, sectionMask);
        for (std::size_t first = 0; first < all.size(); first += 3)
        {
            const auto corners = std::span(all).subspan(first, 3);
            if (BoundsOf(Triangle3d{ mesh.Vertices[corners[0]].Position, mesh.Vertices[corners[1]].Position,
                                     mesh.Vertices[corners[2]].Position })
                    .Intersects(box))
                expected.insert(expected.end(), corners.begin(), corners.end());
        }

        CopiedTriangles copied;
        kept.AppendMeeting(box, sectionMask, copied);
        ASSERT_EQ(copied.Vertices.size(), expected.size());
        ASSERT_EQ(copied.Indices.size(), expected.size());
        for (std::size_t i = 0; i < expected.size(); ++i)
        {
            const StaticMeshVertex& vertex = copied.Vertices[copied.Indices[i]];
            const StaticMeshVertex& original = mesh.Vertices[expected[i]];
            EXPECT_EQ(vertex.Position, original.Position);
            EXPECT_EQ(vertex.Normal, original.Normal);
            EXPECT_EQ(vertex.LightmapU, original.LightmapU);
            EXPECT_EQ(vertex.LightmapV, original.LightmapV);
        }
    }
}

TEST(MeshTriangles, ADecalCutFromWhatItCopiesIsTheOneCutFromTheWholeMesh)
{
    RandomTriangles random;
    const MeshGeometry mesh = MeshOf(random.Make(1500, 15.0f));
    const MeshTriangles kept(mesh);
    std::size_t decals = 0;
    for (const Transform3f& toWorld : Placements())
        for (int question = 0; question < 120; ++question)
        {
            DecalBox box; // near a corner of the mesh, so those that face it have something to cut
            const Vec3d corner = mesh.Vertices[static_cast<std::size_t>(question) * 37].Position;
            box.Center = toWorld.TransformPoint(corner + random.Within(0.5f));
            box.Rotation = Quatf::FromAxisAngle(random.Within(1.0f).Normalized(), random.Between(0.0f, 3.0f));
            box.Size = Vec3d(random.Between(0.1f, 4.0f), random.Between(0.1f, 4.0f), random.Between(0.1f, 2.0f));

            CopiedTriangles near;
            kept.AppendMeeting(BoundsInSurfaceSpace(box, toWorld), kEverySection, near);
            const DecalGeometry fromNear = ClipToDecalBox({ near.Vertices, near.Indices, toWorld }, box);
            const DecalGeometry fromAll = ClipToDecalBox({ mesh.Vertices, mesh.Indices, toWorld }, box);
            EXPECT_TRUE(SameBytes(fromNear.Vertices, fromAll.Vertices));
            EXPECT_EQ(fromNear.Indices, fromAll.Indices);
            EXPECT_LT(near.Indices.size(), mesh.Indices.size() / 2);
            decals += fromAll.Indices.empty() ? 0 : 1;
        }
    EXPECT_GT(decals, 100u);
}

TEST(MeshTriangles, TheNearestFacingPointIsTheOneLookingAtEveryTriangleFinds)
{
    RandomTriangles random;
    const MeshGeometry mesh = MeshOf(random.Make(1500, 15.0f));
    const MeshTriangles kept(mesh);
    std::size_t found = 0;
    for (const Transform3f& toWorld : Placements())
        for (std::uint32_t question = 0; question < 200; ++question)
        {
            const FacingPointQuery query{ .From = toWorld.TransformPoint(random.Within(16.0f)),
                                          .WantedNormal = random.Within(1.0f).Normalized(),
                                          .Reach = random.Between(0.2f, 8.0f),
                                          .LargestFacingAngle = random.Between(0.2f, 1.7f) };
            const std::uint32_t sectionMask = question % 8;
            const std::optional<float> expected = NearestFacingOfAll(mesh, query, toWorld, sectionMask);
            const std::optional<FacingPoint> nearest = kept.NearestFacing(query, toWorld, sectionMask);
            ASSERT_EQ(nearest.has_value(), expected.has_value());
            if (!nearest.has_value())
                continue;
            ++found;
            EXPECT_NEAR(Vec3d::Distance(query.From, nearest->Position), *expected, 2e-5f);
            EXPECT_GE(nearest->Normal.Dot(query.WantedNormal), std::cos(query.LargestFacingAngle) - 1e-5f);
            EXPECT_NEAR(nearest->Normal.Magnitude(), 1.0f, 1e-5f);
        }
    EXPECT_GT(found, 200u);
}

TEST(MeshTriangles, AFartherSideThatFacesTheDirectionBeatsANearerOneThatDoesNot)
{
    // A crate a metre across, two kilometres out, struck from its right a hand's breadth inside its top.
    const MeshTriangles crate(StaticMeshPrimitives::BuildCube(1.0f));
    Transform3f toWorld = Transform3f::Translation(Vec3d(2000.0f, 50.0f, -2000.0f));
    const FacingPointQuery fromTheRight{ .From = toWorld.Position + Vec3d(0.25f, 0.4f, 0.125f),
                                         .WantedNormal = Vec3d(1.0f, 0.0f, 0.0f), .Reach = 1.0f,
                                         .LargestFacingAngle = kWithin };
    const std::optional<FacingPoint> right = crate.NearestFacing(fromTheRight, toWorld, kEverySection);
    ASSERT_TRUE(right.has_value());
    EXPECT_LT(Vec3d::Distance(right->Position, toWorld.Position + Vec3d(0.5f, 0.4f, 0.125f)), 2e-4f);
    EXPECT_LT(Vec3d::Distance(right->Normal, Vec3d(1.0f, 0.0f, 0.0f)), 1e-5f);

    // Seen in a mirror its sides still face outward.
    toWorld.Scale.X = -1.0f;
    const std::optional<FacingPoint> mirrored = crate.NearestFacing(fromTheRight, toWorld, kEverySection);
    ASSERT_TRUE(mirrored.has_value());
    EXPECT_LT(Vec3d::Distance(mirrored->Position, right->Position), 2e-4f);
    EXPECT_LT(Vec3d::Distance(mirrored->Normal, Vec3d(1.0f, 0.0f, 0.0f)), 1e-5f);
}

TEST(MeshTriangles, APointAtTheReachIsOutOfIt)
{
    const MeshTriangles crate(StaticMeshPrimitives::BuildCube(1.0f));
    // From outside, and from inside, where sides that face elsewhere are nearer.
    for (const FacingPointQuery& atReach :
         { FacingPointQuery{ .From = Vec3d(1.5f, 0.0f, 0.0f), .WantedNormal = Vec3d(1.0f, 0.0f, 0.0f),
                             .Reach = 1.0f, .LargestFacingAngle = kWithin },
           FacingPointQuery{ .From = Vec3d(0.25f, 0.375f, 0.375f), .WantedNormal = Vec3d(1.0f, 0.0f, 0.0f),
                             .Reach = 0.25f, .LargestFacingAngle = kWithin } })
    {
        EXPECT_FALSE(crate.NearestFacing(atReach, Transform3f::Identity(), kEverySection).has_value());
        FacingPointQuery farther = atReach;
        farther.Reach += 0.001f;
        EXPECT_TRUE(crate.NearestFacing(farther, Transform3f::Identity(), kEverySection).has_value());
        EXPECT_FALSE(crate.NearestFacing(farther, Transform3f::Identity(), 0u).has_value());
    }
}

TEST(MeshTriangles, AMeshPressedFlatIsStillFound)
{
    const MeshTriangles crate(StaticMeshPrimitives::BuildCube(1.0f));
    const Transform3f flat{ Vec3d(4.0f, 0.0f, 0.0f), Quatf::Identity(), Vec3d(1.0f, 1.0f, 0.0f) };
    const FacingPointQuery query{ .From = Vec3d(4.2f, 0.1f, 0.9f), .WantedNormal = Vec3d(0.0f, 0.0f, 1.0f),
                                  .Reach = 1.0f, .LargestFacingAngle = kWithin };
    const std::optional<FacingPoint> nearest = crate.NearestFacing(query, flat, kEverySection);
    ASSERT_TRUE(nearest.has_value());
    EXPECT_LT(Vec3d::Distance(nearest->Position, Vec3d(4.2f, 0.1f, 0.0f)), 1e-5f);
}

TEST(MeshTriangles, ADecalOnAMeshPressedFlatIsCutFromAllOfIt)
{
    const MeshGeometry cube = StaticMeshPrimitives::BuildCube(1.0f);
    const Transform3f flat{ Vec3d(4.0f, 0.0f, 0.0f), Quatf::Identity(), Vec3d(1.0f, 1.0f, 0.0f) };
    DecalBox box;
    box.Center = flat.Position;
    box.Size = Vec3d(0.4f, 0.4f, 0.2f);
    CopiedTriangles near;
    MeshTriangles(cube).AppendMeeting(BoundsInSurfaceSpace(box, flat), kEverySection, near);
    const DecalGeometry fromNear = ClipToDecalBox({ near.Vertices, near.Indices, flat }, box);
    const DecalGeometry fromAll = ClipToDecalBox({ cube.Vertices, cube.Indices, flat }, box);
    EXPECT_FALSE(fromAll.Vertices.empty());
    EXPECT_TRUE(SameBytes(fromNear.Vertices, fromAll.Vertices));
}

TEST(MeshTriangles, BytesCountsVerticesIndicesSectionsAndATree)
{
    // For a cube: 24 vertices of 28 bytes, 36 indices, a section for each of 12 triangles, and a tree with
    // an entry of its own for each triangle and at least one node of a box.
    const std::size_t withoutTheTree = 24 * 28 + 36 * 4 + 12;
    EXPECT_GE(MeshTriangles(StaticMeshPrimitives::BuildCube(1.0f)).Bytes(), withoutTheTree + 12 * 4 + sizeof(Aabb3d));
}

TEST(MeshTriangles, AMeshWithNothingAnswersNothing)
{
    const MeshTriangles none;
    EXPECT_TRUE(none.Empty());
    EXPECT_EQ(none.Bytes(), 0u);
    CopiedTriangles copied;
    none.AppendMeeting(Aabb3d(Vec3d(-1.0f, -1.0f, -1.0f), Vec3d(1.0f, 1.0f, 1.0f)), kEverySection, copied);
    EXPECT_TRUE(copied.Indices.empty());
    const FacingPointQuery up{ .From = Vec3d::Zero(), .WantedNormal = Vec3d(0.0f, 1.0f, 0.0f), .Reach = 9.0f,
                               .LargestFacingAngle = kWithin };
    EXPECT_FALSE(none.NearestFacing(up, Transform3f::Identity(), kEverySection).has_value());
}
