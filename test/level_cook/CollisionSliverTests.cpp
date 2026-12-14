// How thin the triangles are that the cook hands the collision bake. Static
// collision is the cooked render triangles, and nothing between the brush and
// the bake filters by size, so each level here is one a level designer could
// leave by accident and that could mint slivers. Brushes a hair off flush keep
// their hair-thin lip, which plays as the flush seam does; what they may never
// do is collapse a triangle or open a crack.

#include "brush/BrushOps.h"
#include "document/BrushCookInput.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"

#include <assets/cook/BrushClustering.h>
#include <assets/cook/CollisionShapeCook.h>
#include <assets/cook/StaticCollisionGeometry.h>
#include <core/logging/LoggingProvider.h>

#include <physics/CollisionShapeCache.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsWorld.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace
{
    // The thinnest collision triangle a level may cook to: its smallest height,
    // in metres. Authored geometry here is never thinner than 5 cm.
    constexpr double kThinnest = 1e-3;
    struct Thinness
    {
        std::size_t Triangles = 0;
        std::size_t Collapsed = 0; // no area at all
        std::size_t Slivers = 0; // thinner than kThinnest
        double      Altitude = std::numeric_limits<double>::max();
    };

    class CollisionSliverTest : public ::testing::Test
    {
    protected:
        static void SetUpTestSuite() { RegisterDocumentSerializers(); }

        void SetUp() override
        {
            Document.SetDefaultMaterial(AssetRef{ AssetType::Material, "asset://materials/dev/gray.smat" });
        }

        EntityId Box(Vec3d center, Vec3d half = { 1, 1, 1 }, BrushModifierStack stack = {})
        {
            return Scene.CreateBrushFromMesh(Transform3f::Translation(center), BrushOps::MakeBox(half), std::move(stack));
        }
        EntityId Turned(Vec3d center, Vec3d half, Quatf rotation, BrushModifierStack stack = {})
        {
            Transform3f transform = Transform3f::Translation(center);
            transform.Rotation = rotation;
            return Scene.CreateBrushFromMesh(transform, BrushOps::MakeBox(half), std::move(stack));
        }
        EntityId Room(Vec3d center, Vec3d half)
        {
            return Scene.CreateBrushFromMesh(Transform3f::Translation(center), BrushOps::FlipAllFaces(BrushOps::MakeBox(half)));
        }
        static BrushModifierStack Cutter()
        {
            BrushModifier m;
            m.Params = SubtractModifier{};
            return { m };
        }

        // The level as the collision bake receives it: every cleanup step on,
        // clustered into cells, cell-local.
        std::vector<BrushCell> Cells()
        {
            Scene.RefreshDerivedTransforms();
            const CookBrushCleanupInput cleanup{ {}, [](const AssetRef&) { return FaceSight{ true, false }; } };
            const std::vector<CookBrushGeometry> cooked =
                CollectCookBrushes(Scene, Document.GetDefaultMaterial(), nullptr, 45.0f, 0.25f,
                                   BrushEvaluationPolicy::Cook(), nullptr, &cleanup, nullptr);
            return ClusterBrushesIntoCells(cooked, 16.0);
        }

        Thinness Measure()
        {
            Thinness result;
            for (const BrushCell& cell : Cells())
            {
                std::vector<Vec3d> positions;
                std::vector<std::uint32_t> indices;
                AppendCellCollisionTriangles(cell, CollisionTriangleSpace::CellLocal, positions, indices);
                EXPECT_FALSE(BakeCollisionBlob(positions, indices).empty());
                for (std::size_t i = 0; i + 2 < indices.size(); i += 3)
                {
                    const Vec3d a = positions[indices[i]], b = positions[indices[i + 1]], c = positions[indices[i + 2]];
                    EXPECT_TRUE(std::isfinite(a.X + a.Y + a.Z + b.X + b.Y + b.Z + c.X + c.Y + c.Z));
                    const double cross = static_cast<double>((b - a).Cross(c - a).Magnitude());
                    const double longest = std::max({ static_cast<double>((b - a).Magnitude()),
                                                      static_cast<double>((c - b).Magnitude()),
                                                      static_cast<double>((a - c).Magnitude()) });
                    const double altitude = longest > 0.0 ? cross / longest : 0.0;
                    ++result.Triangles;
                    result.Collapsed += cross <= 0.0 ? 1 : 0;
                    result.Slivers += altitude < kThinnest ? 1 : 0;
                    result.Altitude = std::min(result.Altitude, altitude);
                }
            }
            return result;
        }

        void ExpectNoneCollapsed(const Thinness& t)
        {
            EXPECT_GT(t.Triangles, 0u);
            EXPECT_EQ(t.Collapsed, 0u);
        }

        void ExpectNoSlivers()
        {
            const Thinness t = Measure();
            ExpectNoneCollapsed(t);
            EXPECT_EQ(t.Slivers, 0u) << "thinnest is " << t.Altitude << " m";
        }

        LoggingProvider Logging;
        EditorDocument  Document{ Logging };
        EditorScene&    Scene = Document.GetScene();
    };
}

TEST_F(CollisionSliverTest, BoxesOverlappingAndFlush)
{
    Box({ 0, 0, 0 });
    Box({ 1, 0, 0 });
    Box({ 3, 0, 0 });
    Box({ 0.37f, 2, 0.21f }, { 0.5f, 1, 0.5f });
    ExpectNoSlivers();
}

TEST_F(CollisionSliverTest, SolidsMisalignedByAHair)
{
    // Meant to be flush, missed by less than anyone can see.
    Box({ 0, 0, 0 }, { 4, 1, 1 });
    Box({ 5.00004f, 0, 0 });
    Box({ 0, 2.00002f, 0 });
    Box({ -4.99985f, 0, 0.00007f });
    ExpectNoneCollapsed(Measure());
}

TEST_F(CollisionSliverTest, SolidsOverlappingByAHair)
{
    Box({ 0, 0, 0 }, { 4, 1, 1 });
    Box({ 4.99996f, 0, 0 });
    Box({ 0, 1.9998f, 0.00003f });
    ExpectNoneCollapsed(Measure());
}

TEST_F(CollisionSliverTest, ARampFlushInARoom)
{
    Room({ 0, 0, 0 }, { 6, 2, 6 });
    const float angle = 0.35f;
    Turned({ 2, -2 + std::sin(angle) * 2, 0 }, { 2, 0.25f, 1 }, Quatf::FromAxisAngle(Vec3d{ 0, 0, 1 }, angle));
    Box({ -5, -1, -5 });
    ExpectNoSlivers();
}

TEST_F(CollisionSliverTest, AnOffGridPillarAndABoxTurnedOnTheFloor)
{
    Room({ 0, 0, 0 }, { 6, 2, 6 });
    Box({ 0.3137f, 0, -1.0711f }, { 0.31f, 2, 0.27f });
    Turned({ 3, -1.5f, 2 }, { 1, 0.5f, 0.7f }, Quatf::FromAxisAngle(Vec3d{ 0, 1, 0 }, 0.4321f));
    ExpectNoSlivers();
}

TEST_F(CollisionSliverTest, CuttersThroughAndGrazingAWall)
{
    Box({ 0, 0, 0 }, { 4, 1.5f, 0.125f });
    Box({ -2, -0.5f, 0 }, { 0.5f, 1, 0.5f }, Cutter());
    // Two holes a hair apart, and one a hair from the wall's top.
    Box({ 0.5f, 0, 0 }, { 0.25f, 0.5f, 0.5f }, Cutter());
    Box({ 1.00015f, 0, 0 }, { 0.25f, 0.5f, 0.5f }, Cutter());
    Box({ 3, 1.2499f, 0 }, { 0.25f, 0.25f, 0.5f }, Cutter());
    ExpectNoneCollapsed(Measure());
}

TEST_F(CollisionSliverTest, ATurnedCutterGrazingAFace)
{
    Box({ 0, 0, 0 }, { 2, 2, 2 });
    Turned({ 2.4f, 0, 0 }, { 0.5f, 1, 1 }, Quatf::FromAxisAngle(Vec3d{ 0, 1, 0 }, 0.01f), Cutter());
    Turned({ 0, 2.3f, 0 }, { 1, 0.5f, 1 }, Quatf::FromAxisAngle(Vec3d{ 1, 0, 0 }, 0.6f), Cutter());
    ExpectNoSlivers();
}

TEST_F(CollisionSliverTest, ARoomSplitByAClipWithABlockAcrossTheCut)
{
    const BrushMesh room = BrushOps::FlipAllFaces(BrushOps::MakeBox({ 4, 2, 4 }));
    const Plane cut = Plane::FromNormalAndPoint(Vec3d{ 1, 0, 0.3f }.Normalized(), { 0.1f, 0, 0 });
    for (const bool keep : { true, false })
        Scene.CreateBrushFromMesh(Transform3f::Identity(), BrushOps::Clip(room, cut, keep));
    Box({ 0, -1, 0 });
    ExpectNoSlivers();
}

TEST_F(CollisionSliverTest, TheSameLevelFarFromTheOrigin)
{
    const Vec3d far{ 1000.37f, 0, -2000.21f };
    Room(far, { 6, 2, 6 });
    Box(far + Vec3d{ 0.3137f, 0, -1.0711f }, { 0.31f, 2, 0.27f });
    Box(far + Vec3d{ -5, -1, -5 });
    Box(far + Vec3d{ -3.5f, -1, -5 }, { 0.5f, 1, 1 });
    Turned(far + Vec3d{ 3, -1.5f, 2 }, { 1, 0.5f, 0.7f }, Quatf::FromAxisAngle(Vec3d{ 0, 1, 0 }, 0.4321f));
    ExpectNoSlivers();
}

TEST_F(CollisionSliverTest, BrushesAHairOffFlushLeaveNoCrackBetweenThem)
{
    // A floor and the wall on it, each in two brushes, the right pair sunk a
    // hair into the left and off on the other axes too.
    const Vec3d off{ -5e-5f, 7e-5f, -7e-5f };
    Box({ -4, -1, 0 }, { 4, 1, 4 });
    Box(Vec3d{ 4, -1, 0 } + off, { 4, 1, 4 });
    Box({ -4, 1, -3 }, { 4, 1, 1 });
    Box(Vec3d{ 4, 1, -3 } + off, { 4, 1, 1 });

    PhysicsWorld world;
    CollisionShapeCache shapes;
    world.SetShapeCache(&shapes);
    for (const BrushCell& cell : Cells())
    {
        std::vector<Vec3d> positions;
        std::vector<std::uint32_t> indices;
        AppendCellCollisionTriangles(cell, CollisionTriangleSpace::CellLocal, positions, indices);
        BodyDesc desc;
        desc.MeshShape = shapes.LoadBlob(BakeCollisionBlob(positions, indices));
        desc.Position = cell.Origin;
        desc.Motion = BodyMotion::Static;
        desc.Layer = CollisionLayer::Static;
        ASSERT_TRUE(world.AddBody(desc).IsValid());
    }
    const PhysicsQueries queries(world);
    int through = 0, cast = 0;
    for (float x = off.X; x <= 0.0f; x += 5e-6f)
        for (float z = -1.8f; z < 3.9f; z += 0.01f, ++cast)
        {
            const RaycastHit hit = queries.Raycast({ x, 1, z }, { 0, -1, 0 }, 3.0f);
            through += !hit.Hit || hit.Point.Y < -0.01f ? 1 : 0;
        }
    // A ray down a shared edge may miss both its triangles; a crack lets most through.
    EXPECT_LT(through, cast / 20) << "of " << cast;
}
