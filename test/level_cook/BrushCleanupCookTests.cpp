// Brush cleanup through the cook's collection: the switches, what each removes
// or shares, and that with every switch off the cook is exactly what the
// author made. (docs/plans/brush-subtract-and-cook-cleanup.md, section 7)

#include "brush/BrushOps.h"
#include "document/BrushCookInput.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"

#include <core/logging/LoggingProvider.h>

#include <gtest/gtest.h>

#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <vector>

namespace
{
    BrushModifier Subtract()
    {
        BrushModifier m;
        m.Params = SubtractModifier{};
        return m;
    }

    constexpr const char* kGlass = "asset://materials/glass.smat";

    double Area(const CookBrushGeometry& brush)
    {
        double area = 0.0;
        for (const CookFace& face : brush.Faces)
            for (std::size_t i = 0; i + 2 < face.Triangles.size(); i += 3)
            {
                const Vec3d a = face.Triangles[i].Position;
                area += (face.Triangles[i + 1].Position - a).Cross(face.Triangles[i + 2].Position - a).Magnitude() * 0.5;
            }
        return area;
    }

    double Area(const std::vector<CookBrushGeometry>& brushes)
    {
        double area = 0.0;
        for (const CookBrushGeometry& brush : brushes)
            area += Area(brush);
        return area;
    }

    bool SameBits(const Vec3d& a, const Vec3d& b)
    {
        return std::bit_cast<std::uint32_t>(a.X) == std::bit_cast<std::uint32_t>(b.X)
            && std::bit_cast<std::uint32_t>(a.Y) == std::bit_cast<std::uint32_t>(b.Y)
            && std::bit_cast<std::uint32_t>(a.Z) == std::bit_cast<std::uint32_t>(b.Z);
    }

    std::vector<Vec3d> Positions(const CookBrushGeometry& brush)
    {
        std::vector<Vec3d> out;
        for (const CookFace& face : brush.Faces)
            for (const StaticMeshVertex& v : face.Triangles)
                out.push_back(v.Position);
        return out;
    }

    ::testing::AssertionResult ByteIdentical(const std::vector<CookBrushGeometry>& a,
                                             const std::vector<CookBrushGeometry>& b)
    {
        if (a.size() != b.size())
            return ::testing::AssertionFailure() << a.size() << " brushes against " << b.size();
        for (std::size_t i = 0; i < a.size(); ++i)
        {
            if (a[i].Faces.size() != b[i].Faces.size())
                return ::testing::AssertionFailure() << "brush " << i << " face count";
            for (std::size_t f = 0; f < a[i].Faces.size(); ++f)
            {
                const CookFace& x = a[i].Faces[f];
                const CookFace& y = b[i].Faces[f];
                if (x.Material.Path != y.Material.Path || x.Chart != y.Chart
                    || x.Triangles.size() != y.Triangles.size() || x.ChartUv.size() != y.ChartUv.size()
                    || std::memcmp(x.Triangles.data(), y.Triangles.data(),
                                   x.Triangles.size() * sizeof(StaticMeshVertex)) != 0
                    || std::memcmp(x.ChartUv.data(), y.ChartUv.data(), x.ChartUv.size() * sizeof(Vec2d)) != 0)
                    return ::testing::AssertionFailure() << "brush " << i << " face " << f << " differs";
            }
        }
        return ::testing::AssertionSuccess();
    }

    class BrushCleanupCookTest : public ::testing::Test
    {
    protected:
        static void SetUpTestSuite() { RegisterDocumentSerializers(); }

        void SetUp() override
        {
            Document.SetDefaultMaterial(AssetRef{ AssetType::Material, "asset://materials/dev/gray.smat" });
        }

        EntityId Box(Vec3d center, Vec3d half = { 1, 1, 1 }, const char* material = nullptr)
        {
            BrushMesh mesh = BrushOps::MakeBox(half);
            if (material != nullptr)
                for (BrushFace& face : mesh.Faces)
                    face.Material.Material = AssetRef{ AssetType::Material, material };
            return Scene.CreateBrushFromMesh(Transform3f::Translation(center), std::move(mesh));
        }

        // Everything is opaque but glass, as the cook reads it from .smat files.
        static CookBrushCleanupInput Steps(CookBrushCleanup steps)
        {
            return CookBrushCleanupInput{ steps, [](const AssetRef& material) { return FaceSight{ material.Path != kGlass, false }; } };
        }

        std::vector<CookBrushGeometry> Cook(const CookBrushCleanupInput* cleanup, CookChartSet* charts = nullptr,
                                            std::vector<CookBrushNote>* notes = nullptr)
        {
            return CollectCookBrushes(Document, charts, 45.0f, 0.25f, BrushEvaluationPolicy::Cook(), nullptr, cleanup,
                                      notes)
                .Render;
        }

        // Overlapping, flush, glass, a cut wall and a loop-cut box: every case
        // cleanup touches, in one level.
        void AuthorMixedLevel()
        {
            Box({ 0, 0, 0 });
            Box({ 1, 0, 0 });
            Box({ 3, 0, 0 });
            Box({ 0, 3, 0 }, { 1, 1, 1 }, kGlass);
            Box({ 0, 3, 1 });
            Scene.CreateBrush({ 0, 0, 6 }, { 2, 1.5f, 0.125f });
            Scene.CreateBrushFromMesh(Transform3f::Translation({ 0, 0, 6 }), BrushOps::MakeBox({ 0.5f, 1, 0.5f }),
                                      { Subtract() });
            const BrushMesh box = BrushOps::MakeBox({ 1, 1, 1 });
            const std::array<std::uint32_t, 2> seed = BrushEdgePairs(box).front();
            Scene.CreateBrushFromMesh(Transform3f::Translation({ 6, 0, 0 }),
                                      BrushOps::InsertEdgeLoop(box, seed[0], seed[1], 0.5f));
            Scene.RefreshDerivedTransforms();
        }

        LoggingProvider Logging;
        EditorDocument  Document{ Logging };
        EditorScene&    Scene = Document.GetScene();
    };
}

TEST_F(BrushCleanupCookTest, WithEveryStepOffTheCookIsByteForByteWhatWasAuthored)
{
    AuthorMixedLevel();
    CookChartSet authoredCharts;
    const std::vector<CookBrushGeometry> authored = Cook(nullptr, &authoredCharts);

    const CookBrushCleanupInput off = Steps({ false, false, false });
    CookChartSet offCharts;
    const std::vector<CookBrushGeometry> cooked = Cook(&off, &offCharts);
    EXPECT_TRUE(ByteIdentical(authored, cooked));
    ASSERT_EQ(authoredCharts.Extents.size(), offCharts.Extents.size());
    EXPECT_EQ(std::memcmp(authoredCharts.Extents.data(), offCharts.Extents.data(),
                          authoredCharts.Extents.size() * sizeof(Vec2d)),
              0);

    const CookBrushCleanupInput on = Steps({});
    EXPECT_FALSE(ByteIdentical(authored, Cook(&on)));
}

TEST_F(BrushCleanupCookTest, OverlappingAndFlushSolidsCookWithNoInteriorFaces)
{
    Box({ 0, 0, 0 });
    Box({ 1, 0, 0 });
    Box({ 3, 0, 0 });
    Scene.RefreshDerivedTransforms();
    EXPECT_NEAR(Area(Cook(nullptr)), 3 * 24.0, 1e-3);

    const CookBrushCleanupInput hidden = Steps({ true, false, false });
    const std::vector<CookBrushGeometry> cooked = Cook(&hidden);
    // What is left is the surface of [-1, 4] x [-1, 1] x [-1, 1].
    EXPECT_NEAR(Area(cooked), 2.0 * (5 * 2 + 5 * 2 + 2 * 2), 1e-3);
    EXPECT_EQ(cooked.size(), 3u) << "every brush keeps its own geometry";
}

TEST_F(BrushCleanupCookTest, AFaceBehindANonOpaqueBrushSurvives)
{
    Box({ 0, 0, 0 });
    Box({ 1, 0, 0 }, { 1, 1, 1 }, kGlass);
    Scene.RefreshDerivedTransforms();

    const CookBrushCleanupInput hidden = Steps({ true, false, false });
    const std::vector<CookBrushGeometry> cooked = Cook(&hidden);
    EXPECT_NEAR(Area(cooked), 2 * 24.0, 1e-3);
    // The solid's face inside the glass, at x = 1, is still drawn.
    const std::vector<Vec3d> solid = Positions(cooked.front());
    EXPECT_GE(std::ranges::count_if(solid, [](const Vec3d& p) { return p.X == 1.0f; }), 3);
}

TEST_F(BrushCleanupCookTest, ABlockFlushInARoomAPassageOpensCooksWithoutTheFacesWhereTheyMeet)
{
    const auto room = [&](Vec3d center, Vec3d half, BrushModifierStack stack = {}) {
        return Scene.CreateBrushFromMesh(Transform3f::Translation(center),
                                         BrushOps::FlipAllFaces(BrushOps::MakeBox(half)), std::move(stack));
    };
    room({ 0, 0, 0 }, { 4, 2, 4 });
    room({ 6, -1, 0 }, { 2, 1, 1 }, { Subtract() });
    Box({ -3, -1, -3 }); // in the room's corner: on the floor and against two walls
    Scene.RefreshDerivedTransforms();

    const double authored = Area(Cook(nullptr));
    const CookBrushCleanupInput hidden = Steps({ true, false, false });
    std::vector<CookBrushNote> notes;
    // Three faces of the block, and as much of the room behind each.
    EXPECT_NEAR(Area(Cook(&hidden, nullptr, &notes)), authored - 2 * 3 * 4.0, 1e-3);
    EXPECT_TRUE(notes.empty());
}

TEST_F(BrushCleanupCookTest, ADetailPillarLeavesTheFloorUnderItInOnePiece)
{
    Scene.CreateBrushFromMesh(Transform3f::Identity(), BrushOps::FlipAllFaces(BrushOps::MakeBox({ 4, 2, 4 })));
    const EntityId pillar = Box({ 0, 0, 0 }, { 0.5f, 2, 0.5f });
    Scene.RefreshDerivedTransforms();
    const CookBrushCleanupInput all = Steps({});
    EXPECT_GT(Cook(&all).front().Faces.size(), 6u);

    BrushCookSettings detail;
    detail.Cleanup = BrushCleanup::Detail;
    Scene.GetRegistry().Components.AddComponent(pillar, detail);
    const std::vector<CookBrushGeometry> cooked = Cook(&all);
    ASSERT_EQ(cooked.size(), 2u);
    EXPECT_EQ(cooked.front().Faces.size(), 6u);
    EXPECT_EQ(Positions(cooked.front()).size(), 6u * 6u) << "two triangles a face";
    EXPECT_EQ(cooked.back().Faces.size(), 4u) << "its ends lie on the floor and ceiling";
}

TEST_F(BrushCleanupCookTest, ARoomLeftInsideASolidCooksWholeAndIsReported)
{
    Box({ 0, 0, 0 }, { 4, 4, 4 });
    const EntityId room =
        Scene.CreateBrushFromMesh(Transform3f::Identity(), BrushOps::FlipAllFaces(BrushOps::MakeBox({ 2, 2, 2 })));
    Scene.RefreshDerivedTransforms();
    const CookBrushCleanupInput all = Steps({});
    std::vector<CookBrushNote> notes;
    EXPECT_EQ(Cook(&all, nullptr, &notes).size(), 2u);
    ASSERT_EQ(notes.size(), 1u);
    EXPECT_EQ(notes.front().What, CookBrushNote::Kind::Buried);
    EXPECT_EQ(notes.front().Entity, room);
}

TEST_F(BrushCleanupCookTest, EverySeamVertexPairIsBitIdenticalAndNothingWelds)
{
    // A slab, a box on it whose corners land mid-edge, and a box whose face
    // misses the slab's end by less than the weld tolerance.
    Box({ 0, 0, 0 }, { 4, 1, 1 });
    Box({ 0, 2, 0 });
    Box({ 5.00004f, 0, 0 });
    Scene.RefreshDerivedTransforms();

    const CookBrushCleanupInput seams = Steps({ false, false, true });
    const std::vector<CookBrushGeometry> cooked = Cook(&seams);
    ASSERT_EQ(cooked.size(), 3u) << "no brush merged into another";
    std::size_t pairs = 0;
    for (std::size_t a = 0; a < cooked.size(); ++a)
        for (std::size_t b = a + 1; b < cooked.size(); ++b)
            for (const Vec3d& p : Positions(cooked[a]))
                for (const Vec3d& q : Positions(cooked[b]))
                    if (Vec3d::SqrDistance(p, q) <= 1e-8f)
                    {
                        ++pairs;
                        EXPECT_TRUE(SameBits(p, q)) << p.X << " " << p.Y << " " << p.Z;
                    }
    EXPECT_GT(pairs, 0u);
    // The box's corners on the slab's top edges are corners of slab triangles.
    const std::vector<Vec3d> slab = Positions(cooked[0]);
    for (const float x : { -1.0f, 1.0f })
        for (const float z : { -1.0f, 1.0f })
            EXPECT_NE(std::ranges::find_if(slab, [&](const Vec3d& p) { return SameBits(p, Vec3d{ x, 1, z }); }),
                      slab.end())
                << x << " " << z;
}

TEST_F(BrushCleanupCookTest, EachStepAloneAndEveryStepTogetherCookValidChartedGeometry)
{
    AuthorMixedLevel();
    for (int mask = 0; mask < 8; ++mask)
    {
        const CookBrushCleanupInput cleanup =
            Steps({ (mask & 1) != 0, (mask & 2) != 0, (mask & 4) != 0 });
        CookChartSet charts;
        const std::vector<CookBrushGeometry> cooked = Cook(&cleanup, &charts);
        ASSERT_FALSE(cooked.empty()) << mask;
        EXPECT_FALSE(charts.Extents.empty()) << mask;
        for (const CookBrushGeometry& brush : cooked)
            for (const CookFace& face : brush.Faces)
            {
                EXPECT_EQ(face.Triangles.size() % 3, 0u) << mask;
                EXPECT_EQ(face.ChartUv.size(), face.Triangles.size()) << mask;
                EXPECT_LT(face.Chart, charts.Extents.size()) << mask;
                for (const StaticMeshVertex& v : face.Triangles)
                    EXPECT_TRUE(std::isfinite(v.Position.X) && std::isfinite(v.Position.Y)
                                && std::isfinite(v.Position.Z) && std::isfinite(v.Uv0.X) && std::isfinite(v.Uv0.Y))
                        << mask;
            }
    }
}

TEST_F(BrushCleanupCookTest, TwoBrushesDrawnOverEachOtherInDifferentMaterialsAreNamed)
{
    const EntityId a = Box({ 0, 0, 0 }, { 1, 1, 1 }, "asset://materials/a.smat");
    const EntityId b = Box({ 1, 0, 0 }, { 1, 1, 1 }, "asset://materials/b.smat");
    Scene.RefreshDerivedTransforms();

    const CookBrushCleanupInput cleanup = Steps({});
    std::vector<CookBrushNote> notes;
    (void)Cook(&cleanup, nullptr, &notes);
    ASSERT_EQ(notes.size(), 1u);
    EXPECT_EQ(notes.front().What, CookBrushNote::Kind::DrawnTwice);
    EXPECT_EQ(notes.front().Entity, a);
    EXPECT_EQ(notes.front().Other, b);
}

TEST_F(BrushCleanupCookTest, ALoopCutBoxCooksAsTheSixQuadsItDraws)
{
    const BrushMesh box = BrushOps::MakeBox({ 1, 1, 1 });
    const std::array<std::uint32_t, 2> seed = BrushEdgePairs(box).front();
    const EntityId brush =
        Scene.CreateBrushFromMesh(Transform3f{}, BrushOps::InsertEdgeLoop(box, seed[0], seed[1], 0.5f));
    Scene.RefreshDerivedTransforms();

    const auto triangles = [](const std::vector<CookBrushGeometry>& cooked) {
        std::size_t count = 0;
        for (const CookFace& face : cooked.front().Faces)
            count += face.Triangles.size() / 3;
        return count;
    };
    EXPECT_EQ(triangles(Cook(nullptr)), 20u);
    const CookBrushCleanupInput cleanup = Steps({});
    EXPECT_EQ(triangles(Cook(&cleanup)), 12u);
    EXPECT_EQ(Scene.TryGetBrushRecord(brush)->Mesh.Faces.size(), 10u) << "the authored brush is untouched";
}

namespace
{
    // Triangles whose stored vertex normals disagree with their own winding.
    std::size_t FacesLitTheWrongWay(const std::vector<CookBrushGeometry>& brushes)
    {
        std::size_t wrong = 0;
        for (const CookBrushGeometry& brush : brushes)
            for (const CookFace& face : brush.Faces)
                for (std::size_t i = 0; i + 2 < face.Triangles.size(); i += 3)
                {
                    const auto& t = face.Triangles;
                    const Vec3d n = (t[i + 1].Position - t[i].Position).Cross(t[i + 2].Position - t[i].Position).Normalized();
                    for (std::size_t k = 0; k < 3; ++k)
                        if (n.Dot(t[i + k].Normal) < 0.99f) { ++wrong; break; }
                }
        return wrong;
    }

    BrushMesh LPrism()
    {
        const std::array<Vec2dd, 6> l{ Vec2dd{ -1, -1 }, { 1, -1 }, { 1, 0 }, { 0, 0 }, { 0, 1 }, { -1, 1 } };
        return *BrushOps::MakePrism({ 1, 1, 1 }, 1, l);
    }
}

TEST_F(BrushCleanupCookTest, ATurnedBrushKeepsItsNormalsOnItsFaces)
{
    const Transform3f turned({ 0, 0, 0 }, Quatf::FromAxisAngle(Vec3d{ 0, 1, 0 }, 1.5707963f), Vec3d{ 1, 1, 1 });
    Scene.CreateBrushFromMesh(turned, BrushOps::MakeBox({ 1, 1, 1 }));
    Scene.RefreshDerivedTransforms();
    EXPECT_EQ(FacesLitTheWrongWay(Cook(nullptr)), 0u) << "authored";
    const CookBrushCleanupInput on = Steps({});
    EXPECT_EQ(FacesLitTheWrongWay(Cook(&on)), 0u) << "cleaned";
}

TEST_F(BrushCleanupCookTest, ATurnedConcaveBrushKeepsItsWholeFaces)
{
    const Transform3f turned({ 0, 0, 0 }, Quatf::FromAxisAngle(Vec3d{ 1, 0, 0 }, 1.5707963f), Vec3d{ 1, 1, 1 });
    Scene.CreateBrushFromMesh(turned, LPrism());
    Scene.RefreshDerivedTransforms();
    const double before = Area(Cook(nullptr));
    const CookBrushCleanupInput on = Steps({});
    EXPECT_NEAR(Area(Cook(&on)), before, 1e-3);
    EXPECT_EQ(FacesLitTheWrongWay(Cook(&on)), 0u);
}
