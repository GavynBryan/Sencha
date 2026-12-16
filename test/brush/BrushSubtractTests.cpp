#include "brush/BrushOps.h"
#include "brush/BrushSubtract.h"
#include "brush/BrushTessellation.h"

#include "BrushMeshChecks.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace
{
    BrushMesh BoxBetween(Vec3d min, Vec3d max)
    {
        const Vec3d half = (max - min) * 0.5f;
        return BrushOps::Translate(BrushOps::MakeBox(half), min + half);
    }

    void Paint(BrushMesh& mesh, const char* path)
    {
        for (BrushFace& face : mesh.Faces)
            face.Material.Material = AssetRef{ AssetType::Material, path };
    }

    std::set<std::tuple<float, float, float>> PositionSet(const BrushMesh& mesh)
    {
        std::set<std::tuple<float, float, float>> set;
        for (const BrushVertex& v : mesh.Vertices)
            set.insert({ v.Position.X + 0.0f, v.Position.Y + 0.0f, v.Position.Z + 0.0f });
        return set;
    }

    std::size_t RevealCount(const BrushSubtractResult& r)
    {
        return static_cast<std::size_t>(
            std::count(r.ToSource.FaceTable.begin(), r.ToSource.FaceTable.end(), kBrushNoElement));
    }

    double Area(const BrushMesh& mesh)
    {
        double area = 0.0;
        for (const BrushFace& face : mesh.Faces)
            area += BrushFaceNewellVector(mesh, face).Magnitude() * 0.5;
        return area;
    }

    // Every vertex lying inside another face's edge: a crack where the edge
    // and the vertex do not meet.
    std::size_t TJunctions(const BrushMesh& mesh)
    {
        std::size_t count = 0;
        for (std::uint32_t v = 0; v < mesh.Vertices.size(); ++v)
            for (const BrushFace& face : mesh.Faces)
                for (std::size_t i = 0; i < face.Loop.size(); ++i)
                {
                    const std::uint32_t a = face.Loop[i], b = face.Loop[(i + 1) % face.Loop.size()];
                    if (a == v || b == v)
                        continue;
                    const Vec3dd p = mesh.Vertices[v].Position.As<double>();
                    const Vec3dd pa = mesh.Vertices[a].Position.As<double>();
                    const Vec3dd ab = mesh.Vertices[b].Position.As<double>() - pa;
                    const double t = (p - pa).Dot(ab) / ab.SqrMagnitude();
                    if (t > 1e-6 && t < 1.0 - 1e-6 && (p - (pa + ab * t)).SqrMagnitude() < 1e-12)
                        ++count;
                }
        return count;
    }

    // An Inner brush: a room of air between `min` and `max`, faces inward.
    BrushMesh RoomBetween(Vec3d min, Vec3d max)
    {
        return BrushOps::FlipAllFaces(BoxBetween(min, max));
    }

    // A wall 4 long (X), 0.25 thick (Y), 3 high (Z), with its corner at the origin.
    const BrushMesh kWall = BoxBetween({ 0, 0, 0 }, { 4, 0.25f, 3 });

    BrushSubtractResult Cut(const BrushMesh& target, std::vector<BrushMesh> cutters,
                            std::vector<Transform3f> placements = {})
    {
        std::vector<SubtractCutter> list;
        for (std::size_t i = 0; i < cutters.size(); ++i)
            list.push_back(SubtractCutter{ &cutters[i], i < placements.size() ? placements[i] : Transform3f::Identity() });
        return SubtractFromBrush(target, Transform3f::Identity(), list, BrushEvaluationPolicy::kHardCutTriangleLimit);
    }
}

TEST(BrushSubtract, BoxThroughAWallLeavesADoorwayWithThreeReveals)
{
    // Bottom flush with the wall's bottom: a notch, so no reveal underfoot.
    const BrushSubtractResult r = Cut(kWall, { BoxBetween({ 1, -0.5f, 0 }, { 2, 0.75f, 2 }) });
    ASSERT_EQ(r.Status, SolidBooleanStatus::Ok);
    EXPECT_TRUE(IsConsistentlyWound(r.Mesh));
    EXPECT_NEAR(BrushSignedVolume(r.Mesh), 4.0 * 0.25 * 3.0 - 1.0 * 0.25 * 2.0, 1e-5);
    EXPECT_EQ(RevealCount(r), 3u);
}

TEST(BrushSubtract, VerticesAwayFromTheCutKeepTheirExactBits)
{
    const BrushSubtractResult r = Cut(kWall, { BoxBetween({ 1, -0.5f, 0.5f }, { 2, 0.75f, 2 }) });
    ASSERT_EQ(r.Status, SolidBooleanStatus::Ok);
    for (const BrushVertex& v : kWall.Vertices)
        EXPECT_TRUE(PositionSet(r.Mesh).contains({ v.Position.X, v.Position.Y, v.Position.Z }));
    std::size_t mapped = 0;
    for (std::uint32_t v = 0; v < r.Mesh.Vertices.size(); ++v)
        if (r.ToSource.VertexTable[v] != kBrushNoElement)
        {
            ++mapped;
            EXPECT_EQ(r.Mesh.Vertices[v].Position, kWall.Vertices[r.ToSource.VertexTable[v]].Position);
        }
    EXPECT_EQ(mapped, kWall.Vertices.size());
    // Every vertex the cut made lies on the grid the inputs share.
    const std::set<float> xs{ 0, 1, 2, 4 }, ys{ 0, 0.25f }, zs{ 0, 0.5f, 2, 3 };
    for (const BrushVertex& v : r.Mesh.Vertices)
    {
        EXPECT_TRUE(xs.contains(v.Position.X)) << v.Position.X;
        EXPECT_TRUE(ys.contains(v.Position.Y)) << v.Position.Y;
        EXPECT_TRUE(zs.contains(v.Position.Z)) << v.Position.Z;
    }
}

TEST(BrushSubtract, ACutterFlushWithBothWallFacesCutsACleanThroughHole)
{
    const BrushSubtractResult r = Cut(kWall, { BoxBetween({ 1, 0, 1 }, { 2, 0.25f, 2 }) });
    ASSERT_EQ(r.Status, SolidBooleanStatus::Ok);
    EXPECT_TRUE(IsConsistentlyWound(r.Mesh));
    EXPECT_NEAR(BrushSignedVolume(r.Mesh), 3.0 - 0.25, 1e-5);
    EXPECT_EQ(RevealCount(r), 4u);
    for (const BrushVertex& v : r.Mesh.Vertices)
        EXPECT_TRUE(v.Position.Y == 0.0f || v.Position.Y == 0.25f) << "a sliver at y " << v.Position.Y;
}

TEST(BrushSubtract, ACutterWhollyInsideLeavesAnInwardFacingCavity)
{
    const BrushMesh block = BoxBetween({ 0, 0, 0 }, { 4, 4, 4 });
    const BrushSubtractResult r = Cut(block, { BoxBetween({ 1, 1, 1 }, { 2, 2, 2 }) });
    ASSERT_EQ(r.Status, SolidBooleanStatus::Ok);
    EXPECT_TRUE(IsConsistentlyWound(r.Mesh));
    EXPECT_NEAR(BrushSignedVolume(r.Mesh), 64.0 - 1.0, 1e-4);
    ASSERT_EQ(RevealCount(r), 6u);
    const Vec3d centre{ 1.5f, 1.5f, 1.5f };
    for (std::uint32_t f = 0; f < r.Mesh.Faces.size(); ++f)
        if (r.ToSource.FaceTable[f] == kBrushNoElement)
        {
            const BrushFace& face = r.Mesh.Faces[f];
            EXPECT_GT((centre - BrushFaceCentroid(r.Mesh, face)).Dot(face.Normal), 0.0f) << "reveal faces the cavity";
        }
}

TEST(BrushSubtract, ACutterContainingTheTargetLeavesNothing)
{
    const BrushSubtractResult r = Cut(kWall, { BoxBetween({ -1, -1, -1 }, { 5, 1, 4 }) });
    ASSERT_EQ(r.Status, SolidBooleanStatus::Ok);
    EXPECT_TRUE(r.Mesh.Faces.empty());
    EXPECT_TRUE(r.Mesh.Vertices.empty());
}

TEST(BrushSubtract, ACutterMissingTheTargetLeavesItWhole)
{
    const BrushSubtractResult r = Cut(kWall, { BoxBetween({ 10, 10, 10 }, { 11, 11, 11 }) });
    ASSERT_EQ(r.Status, SolidBooleanStatus::Ok);
    EXPECT_NEAR(BrushSignedVolume(r.Mesh), 3.0, 1e-6);
    EXPECT_EQ(PositionSet(r.Mesh), PositionSet(kWall));
    EXPECT_EQ(RevealCount(r), 0u);
    EXPECT_EQ(r.Removes, std::vector<std::uint8_t>{ 0 });
}

TEST(BrushSubtract, ACutterFlushAgainstAFaceRemovesNothing)
{
    const BrushSubtractResult r = Cut(kWall, { BoxBetween({ 4, 0, 0 }, { 5, 0.25f, 3 }), BoxBetween({ 1, -0.5f, 0 }, { 2, 0.75f, 2 }) });
    ASSERT_EQ(r.Status, SolidBooleanStatus::Ok);
    EXPECT_EQ(r.Removes, (std::vector<std::uint8_t>{ 0, 1 }));
}

TEST(BrushSubtract, TwoOverlappingCuttersGiveTheSameShapeInEitherOrder)
{
    const BrushMesh a = BoxBetween({ 1, -1, 0.5f }, { 2.5f, 1, 2 });
    const BrushMesh b = BoxBetween({ 2, -1, 1 }, { 3, 1, 2.5f });
    const BrushSubtractResult ab = Cut(kWall, { a, b });
    const BrushSubtractResult ba = Cut(kWall, { b, a });
    ASSERT_EQ(ab.Status, SolidBooleanStatus::Ok);
    ASSERT_EQ(ba.Status, SolidBooleanStatus::Ok);
    EXPECT_TRUE(IsConsistentlyWound(ab.Mesh));
    EXPECT_TRUE(IsConsistentlyWound(ba.Mesh));
    EXPECT_EQ(PositionSet(ab.Mesh), PositionSet(ba.Mesh));
    EXPECT_NEAR(BrushSignedVolume(ab.Mesh), BrushSignedVolume(ba.Mesh), 1e-6);
    EXPECT_EQ(ab.Mesh.Faces.size(), ba.Mesh.Faces.size());
}

TEST(BrushSubtract, TheSameInputsGiveTheSameMeshBitForBit)
{
    const std::vector<BrushMesh> cutters{ BoxBetween({ 1, -1, 0 }, { 2, 1, 2 }), BoxBetween({ 2.5f, 0, 1 }, { 3.5f, 0.25f, 2 }) };
    const BrushSubtractResult first = Cut(kWall, cutters);
    const BrushSubtractResult second = Cut(kWall, cutters);
    ASSERT_EQ(first.Mesh.Vertices.size(), second.Mesh.Vertices.size());
    ASSERT_EQ(first.Mesh.Faces.size(), second.Mesh.Faces.size());
    for (std::size_t v = 0; v < first.Mesh.Vertices.size(); ++v)
        EXPECT_EQ(first.Mesh.Vertices[v].Position, second.Mesh.Vertices[v].Position);
    for (std::size_t f = 0; f < first.Mesh.Faces.size(); ++f)
        EXPECT_EQ(first.Mesh.Faces[f].Loop, second.Mesh.Faces[f].Loop);
    EXPECT_EQ(first.ToSource.FaceTable, second.ToSource.FaceTable);
}

TEST(BrushSubtract, ACutterTurnedAQuarterTurnCutsExactlyAsOneDrawnThatWay)
{
    // Drawn 1 wide (X) and 2 deep (Y), turned 90 degrees about Z: it should
    // cover X 1..3 and Y -0.5..0.5 exactly as a cutter drawn that way does.
    const BrushMesh drawn = BoxBetween({ -0.5f, -1, 0 }, { 0.5f, 1, 2 });
    Transform3f turned = Transform3f::Identity();
    turned.Rotation = Quat<float>::FromAxisAngle({ 0, 0, 1 }, std::numbers::pi_v<float> * 0.5f);
    turned.Position = { 2, 0, 0 };
    const BrushSubtractResult rotated = Cut(kWall, { drawn }, { turned });
    const BrushSubtractResult straight = Cut(kWall, { BoxBetween({ 1, -0.5f, 0 }, { 3, 0.5f, 2 }) });
    ASSERT_EQ(rotated.Status, SolidBooleanStatus::Ok);
    ASSERT_EQ(straight.Status, SolidBooleanStatus::Ok);
    EXPECT_EQ(PositionSet(rotated.Mesh), PositionSet(straight.Mesh));
    EXPECT_TRUE(IsConsistentlyWound(rotated.Mesh));
}

TEST(BrushSubtract, AConcaveCutterCutsItsOwnShape)
{
    // An L in plan: the union of two boxes, built as one closed mesh by cutting
    // a corner out of a box.
    const BrushSubtractResult l = Cut(BoxBetween({ 1, -1, 0 }, { 3, 1, 2 }), { BoxBetween({ 2, -2, 1 }, { 4, 2, 3 }) });
    ASSERT_EQ(l.Status, SolidBooleanStatus::Ok);
    ASSERT_TRUE(IsConsistentlyWound(l.Mesh));
    const BrushSubtractResult r = Cut(kWall, { l.Mesh });
    ASSERT_EQ(r.Status, SolidBooleanStatus::Ok);
    EXPECT_TRUE(IsConsistentlyWound(r.Mesh));
    EXPECT_NEAR(BrushSignedVolume(r.Mesh), 3.0 - (1.0 * 2.0 + 1.0 * 1.0) * 0.25, 1e-5);
}

TEST(BrushSubtract, AnOpenCutterIsRefusedAndNamed)
{
    const BrushMesh plane = BrushOps::Translate(BrushOps::MakePlane({ 0.5f, 0.5f, 0.5f }, 1), { 1.5f, 0.1f, 1.5f });
    const BrushSubtractResult r = Cut(kWall, { BoxBetween({ 3, -1, 0 }, { 3.5f, 1, 1 }), plane });
    EXPECT_EQ(r.Status, SolidBooleanStatus::NotClosed);
    EXPECT_EQ(r.FailedInput, 2u);
}

TEST(BrushSubtract, AnOpenTargetIsTrimmedNotRefused)
{
    const BrushMesh plane = BrushOps::MakePlane({ 2, 2, 2 }, 2);
    const BrushSubtractResult r = Cut(plane, { BoxBetween({ -1, -1, -1 }, { 1, 1, 1 }) });
    EXPECT_EQ(r.Status, SolidBooleanStatus::Ok);
    EXPECT_EQ(r.Removes, std::vector<std::uint8_t>{ 1 });
}

TEST(BrushSubtract, MoreTrianglesThanTheBudgetAreRefusedBeforeSolving)
{
    // The wall and the cutter triangulate to twelve triangles each.
    const BrushMesh doorway = BoxBetween({ 1, -0.5f, 0 }, { 2, 0.75f, 2 });
    const std::vector<SubtractCutter> cutters{ SubtractCutter{ &doorway, Transform3f::Identity() } };
    EXPECT_EQ(SubtractFromBrush(kWall, Transform3f::Identity(), cutters, 23).Status, SolidBooleanStatus::OverBudget);
    EXPECT_EQ(SubtractFromBrush(kWall, Transform3f::Identity(), cutters, 24).Status, SolidBooleanStatus::Ok);
}

TEST(BrushSubtract, SurvivingFacesKeepTheirMaterialAndRevealsTakeThePaintedCutterFace)
{
    BrushMesh wall = kWall;
    Paint(wall, "materials/brick.smat");
    BrushMesh cutter = BoxBetween({ 1, -0.5f, 0.5f }, { 2, 0.75f, 2 });
    Paint(cutter, "materials/trim.smat");
    const BrushSubtractResult r = Cut(wall, { cutter });
    ASSERT_EQ(r.Status, SolidBooleanStatus::Ok);
    for (std::uint32_t f = 0; f < r.Mesh.Faces.size(); ++f)
    {
        const char* expected = r.ToSource.FaceTable[f] == kBrushNoElement ? "materials/trim.smat" : "materials/brick.smat";
        EXPECT_EQ(r.Mesh.Faces[f].Material.Material.Path, expected);
        if (r.ToSource.FaceTable[f] != kBrushNoElement)
        {
            const UvProjection& before = wall.Faces[r.ToSource.FaceTable[f]].Material.Uv;
            const UvProjection& after = r.Mesh.Faces[f].Material.Uv;
            EXPECT_EQ(before.AxisU, after.AxisU);
            EXPECT_EQ(before.AxisV, after.AxisV);
            EXPECT_EQ(before.Offset, after.Offset);
        }
    }
}

TEST(BrushSubtract, AnUnpaintedCutterFaceGivesItsRevealTheTargetsLargestFace)
{
    BrushMesh wall = kWall;
    Paint(wall, "materials/plaster.smat");
    for (BrushFace& face : wall.Faces)
        face.Material.Uv.Scale = { 4, 4 };
    const BrushSubtractResult r = Cut(wall, { BoxBetween({ 1, -0.5f, 0.5f }, { 2, 0.75f, 2 }) });
    ASSERT_EQ(r.Status, SolidBooleanStatus::Ok);
    for (std::uint32_t f = 0; f < r.Mesh.Faces.size(); ++f)
        if (r.ToSource.FaceTable[f] == kBrushNoElement)
        {
            EXPECT_EQ(r.Mesh.Faces[f].Material.Material.Path, "materials/plaster.smat");
            EXPECT_EQ(r.Mesh.Faces[f].Material.Uv.Scale, (Vec2d{ 4, 4 }));
        }
}

TEST(BrushSubtract, ARevealReadsUnmirroredFromItsOwnFront)
{
    BrushMesh cutter = BoxBetween({ 1, -0.5f, 0.5f }, { 2, 0.75f, 2 });
    Paint(cutter, "materials/trim.smat");
    const BrushSubtractResult r = Cut(kWall, { cutter });
    ASSERT_EQ(r.Status, SolidBooleanStatus::Ok);
    // Seen from its front, a face's texture is unmirrored when U x V points
    // along its normal the same way the cutter face's did along the cutter's.
    // A reveal lies on the cutter face whose normal is its own, reversed.
    const auto handedness = [](const UvProjection& uv, Vec3d normal) {
        const UvProjection folded = UvProjectionFoldRotation(uv);
        return folded.AxisU.Cross(folded.AxisV).Dot(normal) > 0.0f;
    };
    std::size_t checked = 0;
    for (std::uint32_t f = 0; f < r.Mesh.Faces.size(); ++f)
    {
        if (r.ToSource.FaceTable[f] != kBrushNoElement)
            continue;
        const BrushFace& reveal = r.Mesh.Faces[f];
        for (const BrushFace& source : cutter.Faces)
            if (source.Normal.Dot(reveal.Normal) < -0.99f)
            {
                EXPECT_EQ(handedness(reveal.Material.Uv, reveal.Normal), handedness(source.Material.Uv, source.Normal));
                ++checked;
            }
    }
    EXPECT_EQ(checked, 4u);
}

// A room 4 x 4 x 3, and a passage 1 wide and 2 high leaving its +X wall.
const BrushMesh kRoom = RoomBetween({ 0, 0, 0 }, { 4, 4, 3 });
const BrushMesh kPassage = RoomBetween({ 4, 1, 0 }, { 6, 2, 2 });

TEST(BrushSubtract, AnInnerCutterFlushAgainstARoomOpensItsWall)
{
    const BrushSubtractResult r = Cut(kRoom, { kPassage });
    ASSERT_EQ(r.Status, SolidBooleanStatus::Ok);
    EXPECT_EQ(r.Removes, std::vector<std::uint8_t>{ 1 });
    EXPECT_NEAR(Area(r.Mesh), Area(kRoom) - 1.0 * 2.0, 1e-5);
    EXPECT_EQ(RevealCount(r), 0u) << "the passage draws its own faces";
    for (std::uint32_t f = 0; f < r.Mesh.Faces.size(); ++f)
    {
        const BrushFace& from = kRoom.Faces[r.ToSource.FaceTable[f]];
        EXPECT_GT(r.Mesh.Faces[f].Normal.Dot(from.Normal), 0.999f) << "still faces into the room";
        EXPECT_EQ(r.Mesh.Faces[f].Material.Material.Path, from.Material.Material.Path);
    }
}

TEST(BrushSubtract, ARoomOpensTheInnerCutterThatTouchesIt)
{
    const BrushSubtractResult r = Cut(kPassage, { kRoom });
    ASSERT_EQ(r.Status, SolidBooleanStatus::Ok);
    EXPECT_EQ(r.Removes, std::vector<std::uint8_t>{ 1 });
    EXPECT_EQ(r.Mesh.Faces.size(), kPassage.Faces.size() - 1) << "its end against the room is gone";
    EXPECT_NEAR(Area(r.Mesh), Area(kPassage) - 1.0 * 2.0, 1e-5);
}

TEST(BrushSubtract, AnInnerCutterPushedIntoARoomOpensItTheSame)
{
    const BrushSubtractResult flush = Cut(kRoom, { kPassage });
    const BrushSubtractResult pushed = Cut(kRoom, { RoomBetween({ 3, 1, 0 }, { 6, 2, 2 }) });
    ASSERT_EQ(pushed.Status, SolidBooleanStatus::Ok);
    EXPECT_EQ(PositionSet(pushed.Mesh), PositionSet(flush.Mesh));
    EXPECT_NEAR(Area(pushed.Mesh), Area(flush.Mesh), 1e-5);
}

TEST(BrushSubtract, OnlyTheInnerCuttersThatMeetARoomOpenIt)
{
    const BrushSubtractResult r = Cut(kRoom, { RoomBetween({ 5, 1, 0 }, { 6, 2, 2 }), kPassage });
    ASSERT_EQ(r.Status, SolidBooleanStatus::Ok);
    EXPECT_EQ(r.Removes, (std::vector<std::uint8_t>{ 0, 1 }));
}

TEST(BrushSubtract, AnInnerCutterApartFromARoomLeavesItWhole)
{
    const BrushSubtractResult r = Cut(kRoom, { RoomBetween({ 5, 1, 0 }, { 6, 2, 2 }) });
    ASSERT_EQ(r.Status, SolidBooleanStatus::Ok);
    EXPECT_EQ(r.Removes, std::vector<std::uint8_t>{ 0 });
    EXPECT_EQ(PositionSet(r.Mesh), PositionSet(kRoom));
    EXPECT_EQ(r.Mesh.Faces.size(), kRoom.Faces.size());
}

namespace
{
    // A convex Inner brush placed in the world. Rooms draw what they share with
    // a passage; of two passages, the one with the lower Rank does.
    struct Air
    {
        BrushMesh   Mesh;
        bool        Passage = false;
        int         Rank = 0;
        Transform3f ToWorld = Transform3f::Identity();
    };

    // The room between the box's corners, drawn a quarter turn round and turned back.
    Air OnItsSide(std::pair<Vec3d, Vec3d> box, Air air)
    {
        const auto& [min, max] = box;
        air.Mesh = RoomBetween({ min.Y, -max.X, min.Z }, { max.Y, -min.X, max.Z });
        air.ToWorld.Rotation = Quat<float>::FromAxisAngle({ 0, 0, 1 }, std::numbers::pi_v<float> / 2);
        return air;
    }

    // A room from x0 to x1, `height` high, between two slanting walls: the one
    // along y = 0.37 x is every such room's, whatever its ends.
    BrushMesh Sloped(float x0, float x1, float height)
    {
        BrushMesh mesh = BoxBetween({ x0, 0, 0 }, { x1, height, height });
        for (BrushVertex& v : mesh.Vertices)
            v.Position.Y += 0.37f * v.Position.X;
        mesh = BrushOps::FlipAllFaces(mesh);
        for (BrushFace& face : mesh.Faces)
            face.Normal = BrushComputeFaceNormal(mesh, face);
        return mesh;
    }

    // What each brush draws with every brush that meets it opening it, as the
    // scene pairs them: rooms never open rooms.
    std::vector<BrushMesh> SolveAll(const std::vector<Air>& airs)
    {
        std::vector<BrushMesh> drawn;
        for (const Air& target : airs)
        {
            std::vector<SubtractCutter> cutters;
            for (const Air& other : airs)
                if (&other != &target && (target.Passage || other.Passage))
                {
                    const bool otherDraws = target.Passage && (!other.Passage || other.Rank < target.Rank);
                    cutters.push_back(SubtractCutter{ &other.Mesh, other.ToWorld, false, otherDraws });
                }
            const BrushSubtractResult r =
                SubtractFromBrush(target.Mesh, target.ToWorld, cutters, BrushEvaluationPolicy::kHardCutTriangleLimit);
            EXPECT_EQ(r.Status, SolidBooleanStatus::Ok);
            drawn.push_back(r.Mesh);
        }
        return drawn;
    }

    struct WorldTriangle
    {
        std::array<Vec3dd, 3> Corners;
        Vec3dd                Normal;
    };

    std::vector<WorldTriangle> WorldTriangles(const BrushMesh& mesh, const Transform3f& toWorld)
    {
        std::vector<WorldTriangle> out;
        std::vector<std::array<std::uint32_t, 3>> corners;
        for (const BrushFace& face : mesh.Faces)
        {
            BrushTriangulateFace(mesh, face, BrushCollinearVertices::Keep, corners);
            for (const std::array<std::uint32_t, 3>& tri : corners)
            {
                WorldTriangle t;
                for (int k = 0; k < 3; ++k)
                    t.Corners[k] = toWorld.TransformPoint(mesh.Vertices[face.Loop[tri[k]]].Position).As<double>();
                t.Normal = (t.Corners[1] - t.Corners[0]).Cross(t.Corners[2] - t.Corners[0]);
                if (t.Normal.Magnitude() < 1e-9)
                    continue;
                t.Normal = t.Normal.Normalized();
                out.push_back(t);
            }
        }
        return out;
    }

    bool Covers(const WorldTriangle& t, Vec3dd p, Vec3dd normal)
    {
        if (t.Normal.Dot(normal) < 0.999 || std::abs((p - t.Corners[0]).Dot(normal)) > 2.0 * kSubtractSnap)
            return false;
        for (int k = 0; k < 3; ++k)
            if ((t.Corners[(k + 1) % 3] - t.Corners[k]).Cross(p - t.Corners[k]).Dot(normal) < 0.0)
                return false;
        return true;
    }

    // A convex Inner brush's faces look into its air.
    bool InAir(const std::vector<WorldTriangle>& air, Vec3dd p)
    {
        return std::ranges::all_of(air, [&](const WorldTriangle& t) { return (p - t.Corners[0]).Dot(t.Normal) > 0.0; });
    }

    // Samples every authored face of `airs`: where air meets solid the faces
    // drawn are exactly one, and where it does not they are none.
    void ExpectDrawnOnce(const std::vector<Air>& airs)
    {
        const std::vector<BrushMesh> drawn = SolveAll(airs);
        std::vector<std::vector<WorldTriangle>> authored, after;
        for (std::size_t i = 0; i < airs.size(); ++i)
        {
            authored.push_back(WorldTriangles(airs[i].Mesh, airs[i].ToWorld));
            after.push_back(WorldTriangles(drawn[i], airs[i].ToWorld));
        }
        constexpr int kSteps = 23;
        constexpr double kAside = 4e-3;
        std::size_t samples = 0, twice = 0, holes = 0, buried = 0;
        std::string first;
        for (const std::vector<WorldTriangle>& faces : authored)
            for (const WorldTriangle& face : faces)
                for (int i = 0; i < kSteps; ++i)
                    for (int j = 0; i + j < kSteps; ++j)
                    {
                        const double u = (i + 0.317) / (kSteps + 0.05), v = (j + 0.291) / (kSteps + 0.05);
                        const Vec3dd p = face.Corners[0] + (face.Corners[1] - face.Corners[0]) * u
                            + (face.Corners[2] - face.Corners[0]) * v;
                        const auto openAt = [&](double side) {
                            return std::ranges::any_of(authored, [&](const std::vector<WorldTriangle>& air) {
                                return InAir(air, p + face.Normal * side);
                            });
                        };
                        std::size_t faced = 0;
                        for (const std::vector<WorldTriangle>& mesh : after)
                            faced += std::ranges::any_of(mesh, [&](const WorldTriangle& t) { return Covers(t, p, face.Normal); });
                        const std::size_t wanted = openAt(kAside) && !openAt(-kAside) ? 1 : 0;
                        ++samples;
                        twice += wanted == 1 && faced > 1;
                        holes += wanted == 1 && faced == 0;
                        buried += wanted == 0 && faced > 0;
                        if (faced != wanted && first.empty())
                            first = "at (" + std::to_string(p.X) + ", " + std::to_string(p.Y) + ", " + std::to_string(p.Z)
                                + ") facing (" + std::to_string(face.Normal.X) + ", " + std::to_string(face.Normal.Y) + ", "
                                + std::to_string(face.Normal.Z) + ")";
                    }
        EXPECT_GT(samples, 0u);
        EXPECT_EQ(twice, 0u) << "drawn twice, first " << first;
        EXPECT_EQ(holes, 0u) << "not drawn, first " << first;
        EXPECT_EQ(buried, 0u) << "drawn inside the air, first " << first;
    }
}

TEST(BrushSubtract, InnerBrushesThatShareAPlaneDrawItOnce)
{
    const Air room{ kRoom };
    const auto passage = [](Vec3d min, Vec3d max, int rank = 0) { return Air{ RoomBetween(min, max), true, rank }; };
    const std::vector<std::pair<const char*, std::vector<Air>>> cases{
        { "flush", { room, Air{ kPassage, true } } },
        { "pushed in, floors level", { room, passage({ 3, 1, 0 }, { 6, 2, 2 }) } },
        { "pushed in, floor and side wall level", { room, passage({ 3, 0, 0 }, { 6, 2, 2 }) } },
        { "pushed in, floor and ceiling level", { room, passage({ 3, 1, 0 }, { 6, 2, 3 }) } },
        { "pushed in, every side level", { room, passage({ 3, 0, 0 }, { 6, 4, 3 }) } },
        { "pushed in, nothing level", { room, passage({ 3, 1, 1 }, { 6, 2, 2 }) } },
        { "joining two rooms", { room, Air{ RoomBetween({ 6, 0, 0 }, { 9, 4, 3 }) }, passage({ 3, 1, 0 }, { 7, 2, 2 }) } },
        { "in a T", { passage({ 0, 0, 0 }, { 6, 1, 2 }, 0), passage({ 2, 0.5f, 0 }, { 3, 5, 2 }, 1) } },
        { "in a T, the other way round", { passage({ 2, 0.5f, 0 }, { 3, 5, 2 }, 1), passage({ 0, 0, 0 }, { 6, 1, 2 }, 0) } },
        { "crossing inside a room", { room, passage({ -1, 1, 0 }, { 5, 2, 2 }, 0), passage({ 1, -1, 0 }, { 2, 5, 2 }, 1) } },
        { "one passage drawn twice over", { passage({ 0, 0, 0 }, { 6, 1, 2 }, 0), passage({ 0, 0, 0 }, { 6, 1, 2 }, 1) } },
        { "wholly inside, floors level", { room, passage({ 1, 1, 0 }, { 2, 2, 2 }) } },
        { "wholly inside, beside one pushed in",
          { room, passage({ 1, 1, 0 }, { 2, 2, 2 }, 0), passage({ 3, 1, 0 }, { 6, 2, 2 }, 1) } },
        { "floors a hair apart", { room, passage({ 3, 1, 5e-5f }, { 6, 2, 2 }) } },
        { "room drawn on its side", { OnItsSide({ { 0, 0, 0 }, { 4, 4, 3 } }, Air{}), passage({ 3, 0, 0 }, { 6, 2, 2 }) } },
        { "passage drawn on its side", { room, OnItsSide({ { 3, 0, 0 }, { 6, 2, 2 } }, Air{ {}, true }) } },
        { "sharing a sloped wall", { Air{ Sloped(0, 4, 3) }, Air{ Sloped(1, 6, 2), true } } },
        { "crossing with a sloped wall shared", { Air{ Sloped(0, 4, 3), true, 1 }, Air{ Sloped(1, 6, 2), true, 0 } } },
    };
    Transform3f askew = Transform3f::Identity();
    askew.Rotation = Quat<float>::FromAxisAngle(Vec3d{ 1, 2, 3 }.Normalized(), 0.7f);
    askew.Position = { 1.3f, -2.7f, 0.9f };
    for (const auto& [name, airs] : cases)
    {
        SCOPED_TRACE(name);
        ExpectDrawnOnce(airs);
        std::vector<Air> reversed(airs.rbegin(), airs.rend());
        {
            SCOPED_TRACE("cutters in the other order");
            ExpectDrawnOnce(reversed);
        }
        SCOPED_TRACE("the whole of it turned off the grid");
        for (Air& air : reversed)
            air.ToWorld = askew * air.ToWorld;
        ExpectDrawnOnce(reversed);
    }
}

TEST(BrushSubtract, SolvingInnerBrushesThatShareAPlaneAgainGivesTheSameBits)
{
    const std::vector<Air> airs{ Air{ kRoom }, Air{ RoomBetween({ 3, 0, 0 }, { 6, 2, 2 }), true, 1 },
                                 Air{ RoomBetween({ 5, -1, 0 }, { 5.5f, 3, 2 }), true, 0 } };
    const std::vector<BrushMesh> first = SolveAll(airs);
    for (int run = 0; run < 5; ++run)
    {
        const std::vector<BrushMesh> again = SolveAll(airs);
        for (std::size_t i = 0; i < airs.size(); ++i)
        {
            ASSERT_EQ(again[i].Faces.size(), first[i].Faces.size());
            ASSERT_EQ(again[i].Vertices.size(), first[i].Vertices.size());
            for (std::size_t v = 0; v < first[i].Vertices.size(); ++v)
                EXPECT_EQ(again[i].Vertices[v].Position, first[i].Vertices[v].Position);
            for (std::size_t f = 0; f < first[i].Faces.size(); ++f)
                EXPECT_EQ(again[i].Faces[f].Loop, first[i].Faces[f].Loop);
        }
    }
}

TEST(BrushSubtract, ARoomOpenedAcrossItsFloorLineHasNoCrackAlongIt)
{
    const BrushMesh pushed = RoomBetween({ 3, 1, 0 }, { 6, 2, 2 });
    EXPECT_EQ(TJunctions(Cut(kRoom, { kPassage }).Mesh), 0u) << "flush";
    EXPECT_EQ(TJunctions(Cut(kRoom, { pushed }).Mesh), 0u) << "pushed in";
    const std::vector<SubtractCutter> room{ SubtractCutter{ &kRoom, Transform3f::Identity(), false, true } };
    EXPECT_EQ(TJunctions(SubtractFromBrush(pushed, Transform3f::Identity(), room,
                                           BrushEvaluationPolicy::kHardCutTriangleLimit).Mesh), 0u);
}

TEST(BrushSubtract, APassageInsideARoomOnItsFloorTakesNothingFromIt)
{
    const BrushSubtractResult r = Cut(kRoom, { RoomBetween({ 1, 1, 0 }, { 2, 2, 2 }), RoomBetween({ 3, 1, 0 }, { 6, 2, 2 }) });
    ASSERT_EQ(r.Status, SolidBooleanStatus::Ok);
    EXPECT_EQ(r.Removes, (std::vector<std::uint8_t>{ 0, 1 }));
}

namespace
{
    // An arched passage as loop cuts make one: a box 3 long (X) and 4 wide (Z)
    // with three loops round it and the ceiling raised, so its floor (y = 0)
    // is four strips and each end five-sided in outline but four quads.
    BrushMesh LoopCutArch()
    {
        BrushMesh arch;
        for (const Vec3d& p : std::initializer_list<Vec3d>{
                 { 0, 0, 0 }, { 3, 0, 0 }, { 3, 2, 0 }, { 0, 2, 0 }, { 0, 0, 4 }, { 3, 0, 4 }, { 3, 2, 4 },
                 { 0, 2, 4 }, { 0, 0, 3 }, { 3, 0, 3 }, { 3, 4, 3 }, { 0, 4, 3 }, { 0, 0, 1 }, { 3, 0, 1 },
                 { 3, 4, 1 }, { 0, 4, 1 }, { 0, 0, 2 }, { 3, 0, 2 }, { 3, 4.5f, 2 }, { 0, 4.5f, 2 } })
            arch.Vertices.push_back(BrushVertex{ p });
        for (const std::vector<std::uint32_t>& loop : std::initializer_list<std::vector<std::uint32_t>>{
                 { 0, 1, 2, 3 }, { 7, 6, 5, 4 }, { 13, 1, 0, 12 }, { 16, 8, 9, 17 }, { 17, 13, 12, 16 },
                 { 8, 4, 5, 9 }, { 10, 6, 7, 11 }, { 15, 3, 2, 14 }, { 18, 10, 11, 19 }, { 19, 15, 14, 18 },
                 { 11, 7, 4, 8 }, { 12, 0, 3, 15 }, { 19, 11, 8, 16 }, { 16, 12, 15, 19 }, { 14, 2, 1, 13 },
                 { 17, 9, 10, 18 }, { 18, 14, 13, 17 }, { 9, 5, 6, 10 } })
        {
            BrushFace face;
            face.Loop = loop;
            arch.Faces.push_back(std::move(face));
            arch.Faces.back().Normal = BrushComputeFaceNormal(arch, arch.Faces.back());
        }
        return arch;
    }

    BrushMesh Dissolved(BrushMesh mesh, std::initializer_list<std::pair<std::uint32_t, std::uint32_t>> edges)
    {
        for (const auto& [a, b] : edges)
            mesh = BrushOps::DissolveEdge(mesh, a, b);
        return mesh;
    }
}

TEST(BrushSubtract, AnArchWithItsFloorLoopsDissolvedStaysClosedAndStillOpensARoom)
{
    const BrushMesh arch = LoopCutArch();
    ASSERT_LT(BrushSignedVolume(arch), 0.0) << "an Inner brush";
    const BrushMesh room = RoomBetween({ -4, 0, -1 }, { 0, 5, 5 });

    // The floor alone: its strips' corners stay, since the ends still use them.
    const BrushMesh oneFloor = Dissolved(arch, { { 12, 13 }, { 16, 17 }, { 8, 9 } });
    EXPECT_EQ(oneFloor.Faces.size(), arch.Faces.size() - 3);
    EXPECT_TRUE(IsConsistentlyWound(oneFloor));
    EXPECT_EQ(Cut(room, { oneFloor }).Status, SolidBooleanStatus::Ok);

    // The ends too: seven-sided faces, and the corners leave floor and end alike.
    const BrushMesh ngon = Dissolved(oneFloor, { { 12, 15 }, { 16, 19 }, { 8, 11 }, { 13, 14 }, { 17, 18 }, { 9, 10 } });
    EXPECT_EQ(ngon.Faces.size(), 9u);
    EXPECT_TRUE(IsConsistentlyWound(ngon));
    std::size_t quads = 0, heptagons = 0;
    for (const BrushFace& face : ngon.Faces)
    {
        quads += face.Loop.size() == 4;
        heptagons += face.Loop.size() == 7;
    }
    EXPECT_EQ(quads, 7u) << "the floor is one quad";
    EXPECT_EQ(heptagons, 2u);

    const BrushSubtractResult opened = Cut(room, { ngon });
    ASSERT_EQ(opened.Status, SolidBooleanStatus::Ok);
    EXPECT_EQ(opened.Removes, std::vector<std::uint8_t>{ 1 });
    EXPECT_NEAR(Area(opened.Mesh), Area(room) - 14.5, 1e-4) << "the arch's outline, cut from the wall";
    const BrushSubtractResult passage = Cut(ngon, { room });
    ASSERT_EQ(passage.Status, SolidBooleanStatus::Ok);
    EXPECT_EQ(passage.Mesh.Faces.size(), 8u) << "its end against the room is open";
}

// A lone face 4 x 4 in the plane z = 0, facing +Z, as Separate leaves one.
const BrushMesh kLoneFace = BrushOps::MakePlane({ 2, 2, 2 }, 2);

TEST(BrushSubtract, ALoneFaceLosesTheOutlineOfACutterPassingThroughIt)
{
    const BrushSubtractResult r = Cut(kLoneFace, { BoxBetween({ -0.5f, -0.5f, -1 }, { 0.5f, 0.5f, 1 }) });
    ASSERT_EQ(r.Status, SolidBooleanStatus::Ok);
    EXPECT_EQ(r.Removes, std::vector<std::uint8_t>{ 1 });
    EXPECT_NEAR(Area(r.Mesh), 16.0 - 1.0, 1e-5);
    EXPECT_EQ(RevealCount(r), 0u) << "a face has no inside to reveal";
    for (const BrushFace& face : r.Mesh.Faces)
        EXPECT_GT(face.Normal.Z, 0.999f);
    for (const BrushVertex& v : kLoneFace.Vertices)
        EXPECT_TRUE(PositionSet(r.Mesh).contains({ v.Position.X, v.Position.Y, v.Position.Z }));
}

TEST(BrushSubtract, ALoneFaceLosesWhatACutterCoversFlushBehindItAndKeepsWhatOneCoversInFront)
{
    const BrushSubtractResult behind = Cut(kLoneFace, { BoxBetween({ -0.5f, -0.5f, -1 }, { 0.5f, 0.5f, 0 }) });
    ASSERT_EQ(behind.Status, SolidBooleanStatus::Ok);
    EXPECT_EQ(behind.Removes, std::vector<std::uint8_t>{ 1 });
    EXPECT_NEAR(Area(behind.Mesh), 16.0 - 1.0, 1e-5);

    const BrushSubtractResult front = Cut(kLoneFace, { BoxBetween({ -0.5f, -0.5f, 0 }, { 0.5f, 0.5f, 1 }) });
    ASSERT_EQ(front.Status, SolidBooleanStatus::Ok);
    EXPECT_EQ(front.Removes, std::vector<std::uint8_t>{ 0 });
    EXPECT_EQ(PositionSet(front.Mesh), PositionSet(kLoneFace));
}

TEST(BrushSubtract, ACutterBehindALoneFaceWithoutTouchingItLeavesItWholeAtAnyDistance)
{
    // The face is cut as the front of a block reaching behind it; nothing in
    // that block but the face itself can change it.
    for (const float gap : { 0.01f, 1.0f, 3.0f, 50.0f })
    {
        const BrushSubtractResult r = Cut(kLoneFace, { BoxBetween({ -0.5f, -0.5f, -gap - 1 }, { 0.5f, 0.5f, -gap }) });
        ASSERT_EQ(r.Status, SolidBooleanStatus::Ok) << gap;
        EXPECT_EQ(r.Removes, std::vector<std::uint8_t>{ 0 }) << gap;
        EXPECT_EQ(PositionSet(r.Mesh), PositionSet(kLoneFace)) << gap;
    }
}

TEST(BrushSubtract, OnlyTheCuttersThatMeetAnOpenBrushTrimIt)
{
    const BrushSubtractResult r = Cut(kLoneFace, { BoxBetween({ -0.5f, -0.5f, 0.5f }, { 0.5f, 0.5f, 1 }),
                                                   BoxBetween({ -0.5f, -0.5f, -1 }, { 0.5f, 0.5f, 1 }) });
    ASSERT_EQ(r.Status, SolidBooleanStatus::Ok);
    EXPECT_EQ(r.Removes, (std::vector<std::uint8_t>{ 0, 1 }));
}

TEST(BrushSubtract, FacesOfAnOpenBrushCutAcrossTheirSharedEdgeShareTheVerticesTheCutMakes)
{
    // Four faces meeting at the origin, and a cutter turned so its edges cross
    // their shared edges at points no grid holds.
    const BrushMesh grid = BrushOps::MakePlane({ 2, 2, 2 }, 2, 2);
    Transform3f turned = Transform3f::Identity();
    turned.Rotation = Quat<float>::FromAxisAngle({ 0, 0, 1 }, 0.3f);
    turned.Position = { 0.2f, 0.1f, 0 };
    const BrushSubtractResult r = Cut(grid, { BoxBetween({ -0.7f, -0.6f, -1 }, { 0.7f, 0.6f, 1 }) }, { turned });
    ASSERT_EQ(r.Status, SolidBooleanStatus::Ok);
    EXPECT_NEAR(Area(r.Mesh), 16.0 - 1.4 * 1.2, 1e-4);
    EXPECT_EQ(TJunctions(r.Mesh), 0u);
}

namespace
{
    // The room above with its east wall (x = 4) separated off as a lone face,
    // facing into the room (-X), and the room left open without it.
    BrushMesh EastWall()
    {
        return BrushOps::Translate(BrushOps::FlipAllFaces(BrushOps::MakePlane({ 0, 2, 1.5f }, 0)), { 4, 2, 1.5f });
    }

    BrushMesh RoomWithoutEastWall()
    {
        for (std::uint32_t f = 0; f < kRoom.Faces.size(); ++f)
            if (std::ranges::all_of(kRoom.Faces[f].Loop, [](std::uint32_t v) { return kRoom.Vertices[v].Position.X == 4; }))
                return BrushOps::DeleteFace(kRoom, f);
        return {};
    }

    BrushSubtractResult OpenedBy(const BrushMesh& target, const BrushMesh& open)
    {
        const std::vector<SubtractCutter> flush{ SubtractCutter{ &open, Transform3f::Identity(), true } };
        return SubtractFromBrush(target, Transform3f::Identity(), flush, BrushEvaluationPolicy::kHardCutTriangleLimit);
    }

    // Every vertex `cut` made, other than `original`'s own, is a vertex of `other` to the bit.
    void ExpectSeamSharedBitForBit(const BrushMesh& cut, const BrushMesh& original, const BrushMesh& other)
    {
        const auto has = [](const BrushMesh& mesh, Vec3d p) {
            return std::ranges::any_of(mesh.Vertices, [&](const BrushVertex& v) {
                return v.Position.X == p.X && v.Position.Y == p.Y && v.Position.Z == p.Z;
            });
        };
        std::size_t made = 0;
        for (const BrushVertex& v : cut.Vertices)
            if (!has(original, v.Position))
            {
                ++made;
                EXPECT_TRUE(has(other, v.Position))
                    << "no partner for (" << v.Position.X << ", " << v.Position.Y << ", " << v.Position.Z << ")";
            }
        EXPECT_GT(made, 0u);
    }
}

TEST(BrushSubtract, AWallSeparatedFromARoomOpensForAPassageFlushBehindItAndThePassageOpensForIt)
{
    const BrushMesh wall = EastWall();
    ASSERT_EQ(wall.Faces.size(), 1u);
    ASSERT_LT(wall.Faces[0].Normal.X, -0.999f) << "faces into the room";

    const BrushSubtractResult trimmed = Cut(wall, { kPassage });
    ASSERT_EQ(trimmed.Status, SolidBooleanStatus::Ok);
    EXPECT_EQ(trimmed.Removes, std::vector<std::uint8_t>{ 1 });
    EXPECT_NEAR(Area(trimmed.Mesh), 12.0 - 2.0, 1e-5);

    const BrushSubtractResult passage = OpenedBy(kPassage, wall);
    ASSERT_EQ(passage.Status, SolidBooleanStatus::Ok);
    EXPECT_EQ(passage.Removes, std::vector<std::uint8_t>{ 1 });
    EXPECT_EQ(passage.Mesh.Faces.size(), kPassage.Faces.size() - 1) << "its end against the wall is open";

    // The rest of the room never touches the passage, so it opens nothing.
    const BrushSubtractResult rest = Cut(RoomWithoutEastWall(), { kPassage });
    ASSERT_EQ(rest.Status, SolidBooleanStatus::Ok);
    EXPECT_EQ(rest.Removes, std::vector<std::uint8_t>{ 0 });
    EXPECT_EQ(OpenedBy(kPassage, RoomWithoutEastWall()).Removes, std::vector<std::uint8_t>{ 0 });
}

TEST(BrushSubtract, AnOpenBrushFlushBesideAPassageButFacingTheSameWayLeavesItClosed)
{
    // The wall turned to face the passage: what is behind it is the room, not the passage.
    const BrushSubtractResult r = OpenedBy(kPassage, BrushOps::FlipAllFaces(EastWall()));
    ASSERT_EQ(r.Status, SolidBooleanStatus::Ok);
    EXPECT_EQ(r.Removes, std::vector<std::uint8_t>{ 0 });
}

TEST(BrushSubtract, APassageCrossingTheEdgeOfASeparatedWallMeetsItAtTheSameVerticesBitForBit)
{
    // A passage turned about X, flush with the wall's plane (x = 4), running
    // past the wall's top edge (z = 3) so each cut makes points on the other's edges.
    const Quat<float> turn = Quat<float>::FromAxisAngle({ 1, 0, 0 }, 0.4f);
    BrushMesh slanted = RoomBetween({ 4, -0.6f, -0.9f }, { 6, 0.6f, 0.9f });
    for (BrushVertex& v : slanted.Vertices)
        v.Position = turn.RotateVector(v.Position) + Vec3d{ 0, 2.3f, 2.7f };
    for (BrushFace& face : slanted.Faces)
        face.Normal = BrushComputeFaceNormal(slanted, face);

    const BrushMesh wall = EastWall();
    const BrushSubtractResult trimmed = Cut(wall, { slanted });
    const BrushSubtractResult passage = OpenedBy(slanted, wall);
    ASSERT_EQ(trimmed.Status, SolidBooleanStatus::Ok);
    ASSERT_EQ(passage.Status, SolidBooleanStatus::Ok);
    ASSERT_EQ(trimmed.Removes, std::vector<std::uint8_t>{ 1 });
    ASSERT_EQ(passage.Removes, std::vector<std::uint8_t>{ 1 });
    ExpectSeamSharedBitForBit(trimmed.Mesh, wall, passage.Mesh);
    ExpectSeamSharedBitForBit(passage.Mesh, slanted, trimmed.Mesh);
}

TEST(BrushSubtract, FacesOfDifferentSizesCutAcrossTheirSharedEdgeShareTheVerticesTheCutMakes)
{
    // A 1 x 4 face beside a 3 x 4 one, so each is cut as a slab of a different depth.
    BrushMesh strip;
    for (const Vec3d& p : std::initializer_list<Vec3d>{ { 0, 0, 0 }, { 1, 0, 0 }, { 4, 0, 0 }, { 0, 4, 0 }, { 1, 4, 0 }, { 4, 4, 0 } })
        strip.Vertices.push_back(BrushVertex{ p });
    strip.Faces = { BrushFace{ .Loop = { 0, 1, 4, 3 } }, BrushFace{ .Loop = { 1, 2, 5, 4 } } };
    for (BrushFace& face : strip.Faces)
        face.Normal = BrushComputeFaceNormal(strip, face);
    Transform3f turned = Transform3f::Identity();
    turned.Rotation = Quat<float>::FromAxisAngle({ 0, 0, 1 }, 0.37f);
    turned.Position = { 1.1f, 2.05f, 0 };
    const BrushSubtractResult r = Cut(strip, { BoxBetween({ -0.6f, -0.7f, -1 }, { 0.6f, 0.7f, 1 }) }, { turned });
    ASSERT_EQ(r.Status, SolidBooleanStatus::Ok);
    ASSERT_EQ(r.Removes, std::vector<std::uint8_t>{ 1 });
    EXPECT_NEAR(Area(r.Mesh), 16.0 - 1.2 * 1.4, 1e-4);
    EXPECT_EQ(TJunctions(r.Mesh), 0u);
}

TEST(BrushSubtract, AWallOpensOnlyThePassageFaceItLiesAgainstNotAnArmBeyondIt)
{
    // A U-shaped passage seen from above: its right arm lies flush behind the
    // east wall (x = 4), and its left arm, far across the room's side of the
    // wall (x -10..-8), sits inside the wall's outline.
    const BrushSubtractResult u = Cut(BoxBetween({ -10, 1, 0 }, { 6, 6, 2 }), { BoxBetween({ -8, -1, -1 }, { 4, 5, 3 }) });
    ASSERT_EQ(u.Status, SolidBooleanStatus::Ok);
    const BrushMesh passage = BrushOps::FlipAllFaces(u.Mesh);
    ASSERT_LT(BrushSignedVolume(passage), 0.0);

    const BrushMesh wall = EastWall();
    const BrushSubtractResult opened = OpenedBy(passage, wall);
    ASSERT_EQ(opened.Status, SolidBooleanStatus::Ok);
    EXPECT_EQ(opened.Removes, std::vector<std::uint8_t>{ 1 });
    EXPECT_NEAR(Area(opened.Mesh), Area(passage) - 3.0 * 2.0, 1e-4) << "only where the wall covers the arm's side";

    const BrushSubtractResult trimmed = Cut(wall, { passage });
    ASSERT_EQ(trimmed.Status, SolidBooleanStatus::Ok);
    EXPECT_NEAR(Area(trimmed.Mesh), 12.0 - 3.0 * 2.0, 1e-4) << "the far arm is in front of the wall, so it leaves it";
}

namespace
{
    // What a mesh draws: the area of its triangles, not of its loops.
    double DrawnArea(const BrushMesh& mesh)
    {
        double area = 0.0;
        std::vector<std::array<std::uint32_t, 3>> corners;
        for (const BrushFace& face : mesh.Faces)
        {
            corners.clear();
            BrushTriangulateFace(mesh, face, BrushCollinearVertices::Keep, corners);
            for (const std::array<std::uint32_t, 3>& t : corners)
            {
                const Vec3d a = mesh.Vertices[face.Loop[t[0]]].Position;
                area += (mesh.Vertices[face.Loop[t[1]]].Position - a).Cross(mesh.Vertices[face.Loop[t[2]]].Position - a).Magnitude() * 0.5;
            }
        }
        return area;
    }

    bool PassesAPointTwice(const BrushMesh& mesh)
    {
        return std::ranges::any_of(mesh.Faces, [&](const BrushFace& face) {
            std::set<std::array<float, 3>> points;
            for (const std::uint32_t v : face.Loop)
                points.insert({ mesh.Vertices[v].Position.X, mesh.Vertices[v].Position.Y, mesh.Vertices[v].Position.Z });
            return points.size() != face.Loop.size();
        });
    }
}

// A U standing upright, its first corner one a fan of triangles cannot cover it from.
TEST(BrushSubtract, AnUprightConcaveFaceOfAnOpenBrushIsTrimmedWhole)
{
    for (const bool alongX : { true, false })
    {
        BrushMesh sheet;
        BrushFace face;
        const std::array<std::array<float, 2>, 8> u{ { { 6, 4 }, { 4, 4 }, { 4, 2 }, { 2, 2 }, { 2, 4 }, { 0, 4 }, { 0, 0 }, { 6, 0 } } };
        for (std::uint32_t i = 0; i < u.size(); ++i)
        {
            sheet.Vertices.push_back(BrushVertex{ alongX ? Vec3d{ u[i][0], 0, u[i][1] } : Vec3d{ 0, u[i][0], u[i][1] } });
            face.Loop.push_back(i);
        }
        sheet.Faces.push_back(face);
        sheet.Faces[0].Normal = BrushComputeFaceNormal(sheet, sheet.Faces[0]);
        ASSERT_NEAR(Area(sheet), 20.0, 1e-5);
        const BrushMesh hole = alongX ? BoxBetween({ 2.5f, -1, 0.5f }, { 3.5f, 1, 1.5f }) : BoxBetween({ -1, 2.5f, 0.5f }, { 1, 3.5f, 1.5f });
        const BrushSubtractResult r = Cut(sheet, { hole });
        ASSERT_EQ(r.Status, SolidBooleanStatus::Ok) << alongX;
        EXPECT_NEAR(Area(r.Mesh), 19.0, 1e-4) << alongX;
        EXPECT_NEAR(DrawnArea(r.Mesh), 19.0, 1e-4) << alongX;
    }
}

TEST(BrushSubtract, AHoleTouchingAWallsEdgeAtOneCornerDrawsWhole)
{
    const std::vector<Vec2dd> diamond{ { 0, -1 }, { 1, 0 }, { 0, 1 }, { -1, 0 } };
    for (std::size_t turn = 0; turn < diamond.size(); ++turn)
    {
        std::vector<Vec2dd> outline = diamond;
        std::ranges::rotate(outline, outline.begin() + static_cast<std::ptrdiff_t>(turn));
        for (const Vec3d at : { Vec3d{ 2, 0.125f, 0.5f }, Vec3d{ 2, 0.125f, 2.5f }, Vec3d{ 0.5f, 0.125f, 1.5f }, Vec3d{ 3.5f, 0.125f, 1.5f } })
        {
            const BrushMesh shaft = BrushOps::Translate(*BrushOps::MakePrism({ 0.5f, 1, 0.5f }, 1, outline), at);
            const BrushSubtractResult r = Cut(kWall, { shaft });
            ASSERT_EQ(r.Status, SolidBooleanStatus::Ok) << turn;
            const double side = std::sqrt(0.5);
            const double expected = Area(kWall) - 2 * 0.5 + 4 * side * 0.25;
            EXPECT_NEAR(Area(r.Mesh), expected, 1e-4) << turn;
            EXPECT_NEAR(DrawnArea(r.Mesh), expected, 1e-4) << turn;
            EXPECT_FALSE(PassesAPointTwice(r.Mesh)) << turn;
            EXPECT_TRUE(BrushIsClosed(r.Mesh)) << turn;
        }
    }
}

TEST(BrushSubtract, CuttersAHairApartMeetInTheSamePlanesWhateverTheirOrder)
{
    const std::vector<BrushMesh> boxes{ BoxBetween({ 1, -0.5f, 0.5f }, { 2, 0.75f, 2 }),
                                        BoxBetween({ 2.00005f, -0.5f, 0.50005f }, { 3, 0.75f, 2.00005f }),
                                        BoxBetween({ 2.00012f, -0.5f, 0.6f }, { 2.5f, 0.75f, 2.4f }) };
    // The lowest of each run of near values, and none of the rest of it: 2.00005
    // is 2, while 2.00012 is too far from 2 to be.
    const std::set<float> xs{ 0, 1, 2, 2.00012f, 2.5f, 3, 4 }, zs{ 0, 0.5f, 0.6f, 2, 2.4f, 3 };
    std::vector<std::size_t> order{ 0, 1, 2 };
    do
    {
        const BrushSubtractResult r = Cut(kWall, { boxes[order[0]], boxes[order[1]], boxes[order[2]] });
        ASSERT_EQ(r.Status, SolidBooleanStatus::Ok);
        EXPECT_NEAR(DrawnArea(r.Mesh), Area(r.Mesh), 1e-4);
        EXPECT_NEAR(BrushSignedVolume(r.Mesh), (12.0 - 2.0 * 1.5 - 0.49988 * 0.4) * 0.25, 1e-4);
        for (const BrushVertex& v : r.Mesh.Vertices)
        {
            EXPECT_TRUE(std::ranges::any_of(xs, [&](float x) { return std::abs(x - v.Position.X) < 1e-6f; })) << v.Position.X;
            EXPECT_TRUE(std::ranges::any_of(zs, [&](float z) { return std::abs(z - v.Position.Z) < 1e-6f; })) << v.Position.Z;
        }
    } while (std::ranges::next_permutation(order).found);
}

TEST(BrushSubtract, ADiagonalCutterWithOneCornerSnappedStillCutsCleanly)
{
    // Turned 45 degrees, its leftmost corner lands a hair from the wall's end.
    const float reach = std::sqrt(2.0f) * 0.5f;
    for (const float hair : { -5e-5f, 5e-5f, 9e-5f })
    {
        const Transform3f turned({ reach + hair, 0.125f, 1.5f }, Quatf::FromAxisAngle(Vec3d{ 0, 1, 0 }, std::numbers::pi_v<float> / 4.0f),
                                 Vec3d{ 1, 1, 1 });
        const BrushSubtractResult r = Cut(kWall, { BrushOps::MakeBox({ 0.5f, 1, 0.5f }) }, { turned });
        ASSERT_EQ(r.Status, SolidBooleanStatus::Ok) << hair;
        EXPECT_TRUE(IsConsistentlyWound(r.Mesh)) << hair;
        EXPECT_NEAR(BrushSignedVolume(r.Mesh), 3.0 - 0.25, 1e-3) << hair;
        EXPECT_NEAR(DrawnArea(r.Mesh), Area(r.Mesh), 1e-4) << hair;
    }
}

TEST(BrushSubtract, TwoHolesTouchingAtACornerDrawWhole)
{
    for (const Vec3d step : { Vec3d{ 0.5f, 0, 0.5f }, Vec3d{ 0.5f, 0, -0.5f } })
    {
        const BrushMesh a = BrushOps::Translate(BrushOps::MakeBox({ 0.25f, 1, 0.25f }), { 2, 0.125f, 1.5f });
        const BrushSubtractResult r = Cut(kWall, { a, BrushOps::Translate(a, step) });
        ASSERT_EQ(r.Status, SolidBooleanStatus::Ok);
        EXPECT_NEAR(Area(r.Mesh), Area(kWall) - 4 * 0.25 + 8 * 0.5 * 0.25, 1e-4);
        EXPECT_NEAR(DrawnArea(r.Mesh), Area(r.Mesh), 1e-4);
        EXPECT_FALSE(PassesAPointTwice(r.Mesh));
        EXPECT_TRUE(BrushIsClosed(r.Mesh));
    }
}
