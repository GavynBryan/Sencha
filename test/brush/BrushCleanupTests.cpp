#include "brush/BrushCleanup.h"
#include "brush/BrushOps.h"
#include "brush/BrushSubtract.h"

#include <gtest/gtest.h>

#include <bit>
#include <cmath>
#include <cstdint>
#include <set>
#include <vector>

// The cook's brush cleanup, a piece set at a time: (a) hidden faces, (c) merge
// within one brush, (b) T-junctions.
// (docs/plans/brush-subtract-and-cook-cleanup.md, section 7)
namespace
{
    BrushMesh Box(Vec3d center, Vec3d half = { 1.0f, 1.0f, 1.0f })
    {
        return BrushOps::Translate(BrushOps::MakeBox(half), center);
    }

    AssetRef Material(const char* path)
    {
        return AssetRef{ AssetType::Material, path, {} };
    }

    void Paint(BrushMesh& mesh, const char* path)
    {
        for (BrushFace& face : mesh.Faces)
            face.Material.Material = Material(path);
    }

    double Area(const BrushMesh& mesh)
    {
        double area = 0.0;
        for (const BrushFace& face : mesh.Faces)
            area += BrushFaceNewellVector(mesh, face).Magnitude() * 0.5;
        return area;
    }

    double Area(std::span<const BrushMesh> pieces)
    {
        double area = 0.0;
        for (const BrushMesh& mesh : pieces)
            area += Area(mesh);
        return area;
    }

    bool SameBits(const Vec3d& a, const Vec3d& b)
    {
        return std::bit_cast<std::uint32_t>(a.X) == std::bit_cast<std::uint32_t>(b.X)
            && std::bit_cast<std::uint32_t>(a.Y) == std::bit_cast<std::uint32_t>(b.Y)
            && std::bit_cast<std::uint32_t>(a.Z) == std::bit_cast<std::uint32_t>(b.Z);
    }

    constexpr std::uint64_t kBudget = 1u << 20;

    BrushMesh Room(Vec3d lo, Vec3d hi)
    {
        return BrushOps::FlipAllFaces(Box((lo + hi) * 0.5f, (hi - lo) * 0.5f));
    }

    // A block [3.5, 6.5] x [-4, -3.5] x [-4, 0] whose low end slopes to the floor.
    BrushMesh Ramp()
    {
        BrushMesh ramp = Box({ 5.0f, -3.75f, -2.0f }, { 1.5f, 0.25f, 2.0f });
        for (BrushVertex& v : ramp.Vertices)
            if (v.Position.X < 4.0f && v.Position.Y > -3.75f)
                v.Position.X = 4.5f;
        for (BrushFace& face : ramp.Faces)
            face.Normal = BrushComputeFaceNormal(ramp, face);
        return ramp;
    }
    const double kRampSeen = 4.0 * std::sqrt(1.25) + 2.0 * 4.0;      // slope and top
    constexpr double kRampCovers = 3.0 * 4.0 + 2.0 * 1.25 + 0.5 * 4.0; // floor, two sides, end

    // Pieces and the rooms' air, all at `toWorld`; every piece opaque unless said.
    HiddenFacesResult InRooms(std::vector<BrushMesh>& pieces, const std::vector<std::uint8_t>& isRoom,
                              const std::vector<BrushMesh>& rooms, const Transform3f& toWorld = Transform3f::Identity(),
                              std::vector<std::uint8_t> opaque = {})
    {
        const std::vector<BrushMesh> sources = pieces;
        std::vector<PlacedBrush> placed, air;
        for (std::size_t p = 0; p < sources.size(); ++p)
        {
            placed.push_back(PlacedBrush{ &sources[p], toWorld });
            pieces[p] = {};
            BrushOps::AppendRebased(pieces[p], Transform3f::Identity(), sources[p], toWorld);
        }
        for (const BrushMesh& room : rooms)
            air.push_back(PlacedBrush{ &room, toWorld });
        if (opaque.empty())
            opaque.assign(pieces.size(), 1);
        return RemoveHiddenFaces(pieces, opaque, kBudget, RoomsOfPieces{ isRoom, placed, air });
    }
}

TEST(BrushCleanupHiddenFaces, TwoOverlappingSolidsKeepOnlyTheSurfaceOfTheirUnion)
{
    std::vector<BrushMesh> pieces{ Box({ 0.0f, 0.0f, 0.0f }), Box({ 1.0f, 0.0f, 0.0f }) };
    const std::vector<std::uint8_t> opaque{ 1, 1 };
    const HiddenFacesResult result = RemoveHiddenFaces(pieces, opaque, kBudget);

    EXPECT_EQ(result.Changed, (std::vector<std::uint8_t>{ 1, 1 }));
    EXPECT_TRUE(result.Unsolved.empty());
    EXPECT_TRUE(result.Conflicts.empty());
    // The union is the box [-1, 2] x [-1, 1] x [-1, 1].
    EXPECT_NEAR(Area(pieces), 2.0 * (3.0 * 2.0 + 3.0 * 2.0 + 2.0 * 2.0), 1e-4);
    for (const BrushMesh& mesh : pieces)
        for (const BrushVertex& v : mesh.Vertices)
            EXPECT_TRUE(v.Position.X <= -1.0f + 1e-5f || v.Position.X >= 2.0f - 1e-5f
                        || std::abs(std::abs(v.Position.Y) - 1.0f) < 1e-5f
                        || std::abs(std::abs(v.Position.Z) - 1.0f) < 1e-5f)
                << "a vertex inside the union";
}

TEST(BrushCleanupHiddenFaces, SolidsPressedFlushLoseTheFacesBetweenThem)
{
    std::vector<BrushMesh> pieces{ Box({ 0.0f, 0.0f, 0.0f }), Box({ 2.0f, 0.0f, 0.0f }) };
    const HiddenFacesResult result = RemoveHiddenFaces(pieces, std::vector<std::uint8_t>{ 1, 1 }, kBudget);

    EXPECT_EQ(result.Changed, (std::vector<std::uint8_t>{ 1, 1 }));
    EXPECT_EQ(pieces[0].Faces.size(), 5u);
    EXPECT_EQ(pieces[1].Faces.size(), 5u);
    EXPECT_NEAR(Area(pieces), 2.0 * (4.0 * 2.0 + 4.0 * 2.0 + 2.0 * 2.0), 1e-4);
    // The four faces either side kept their loops and vertices as they were.
    EXPECT_EQ(pieces[0].Vertices.size(), 8u);
}

TEST(BrushCleanupHiddenFaces, AFaceBehindANonOpaqueSolidSurvives)
{
    std::vector<BrushMesh> pieces{ Box({ 0.0f, 0.0f, 0.0f }), Box({ 1.0f, 0.0f, 0.0f }) };
    const std::vector<BrushMesh> before = pieces;
    const HiddenFacesResult result = RemoveHiddenFaces(pieces, std::vector<std::uint8_t>{ 1, 0 }, kBudget);

    EXPECT_EQ(result.Changed, (std::vector<std::uint8_t>{ 0, 0 }));
    EXPECT_DOUBLE_EQ(Area(pieces), Area(before));
}

TEST(BrushCleanupHiddenFaces, FlushRoomsAndOpenSurfacesHideNothingAndKeepEveryFace)
{
    BrushMesh room = BrushOps::FlipAllFaces(Box({ 0.0f, 0.0f, 0.0f }));
    BrushMesh nextRoom = BrushOps::FlipAllFaces(Box({ 2.0f, 0.0f, 0.0f }));
    BrushMesh floor = BrushOps::Translate(BrushOps::MakePlane({ 3.0f, 0.0f, 3.0f }, 1), { 0.0f, 0.0f, 0.0f });
    BrushMesh solid = Box({ 0.0f, 0.25f, 0.0f }, { 0.5f, 0.25f, 0.5f });
    std::vector<BrushMesh> pieces{ room, nextRoom, floor, solid };
    const std::vector<BrushMesh> before = pieces;
    const HiddenFacesResult result = InRooms(pieces, { 1, 1, 0, 0 }, { room, nextRoom });

    EXPECT_EQ(result.Changed, (std::vector<std::uint8_t>{ 0, 0, 0, 0 }));
    for (std::size_t p = 0; p < pieces.size(); ++p)
        EXPECT_EQ(pieces[p].Faces.size(), before[p].Faces.size()) << p;
}

TEST(BrushCleanupHiddenFaces, ARampFlushInARoomLeavesOnlyWhatCanBeSeenOfEither)
{
    // As authored in a test level: the ramp meets the floor, both side walls and the end wall.
    const BrushMesh room = Room({ 2.0f, -4.0f, -4.0f }, { 6.5f, -0.5f, 0.0f });
    std::vector<BrushMesh> pieces{ room, Ramp() };
    const HiddenFacesResult result = InRooms(pieces, { 1, 0 }, { room });

    EXPECT_EQ(result.Changed, (std::vector<std::uint8_t>{ 1, 1 }));
    EXPECT_TRUE(result.Unsolved.empty());
    EXPECT_EQ(pieces[1].Faces.size(), 2u) << "the slope and the top";
    EXPECT_NEAR(Area(pieces[1]), kRampSeen, 1e-4);
    EXPECT_NEAR(Area(pieces[0]), Area(room) - kRampCovers, 1e-4);
    for (const BrushFace& face : pieces[0].Faces)
        EXPECT_GT(face.Normal.Dot(Vec3d{ 4.25f, -2.0f, -2.0f } - pieces[0].Vertices[face.Loop[0]].Position), 0.0f)
            << "the room still faces in";
    for (const BrushFace& face : pieces[1].Faces)
        EXPECT_GT(face.Normal.Y, 0.0f) << "the ramp still faces out";
}

TEST(BrushCleanupHiddenFaces, ARoomAPassageOpenedHidesAndIsHiddenLikeAClosedOne)
{
    const BrushMesh air = Room({ 2.0f, -4.0f, -4.0f }, { 6.5f, -0.5f, 0.0f });
    const BrushMesh passage = Room({ -3.0f, -4.0f, -3.0f }, { 2.0f, -1.0f, -1.0f });
    const std::vector<SubtractCutter> opening{ SubtractCutter{ &passage, Transform3f::Identity() } };
    const BrushMesh room = SubtractFromBrush(air, Transform3f::Identity(), opening, kBudget).Mesh;
    ASSERT_FALSE(BrushIsClosed(room));

    std::vector<BrushMesh> pieces{ room, Ramp() };
    const HiddenFacesResult result = InRooms(pieces, { 1, 0 }, { air, passage });
    EXPECT_TRUE(result.Unsolved.empty());
    EXPECT_NEAR(Area(pieces[1]), kRampSeen, 1e-4);
    EXPECT_NEAR(Area(pieces[0]), Area(room) - kRampCovers, 1e-4);
}

TEST(BrushCleanupHiddenFaces, ASolidFlushInARoomTurnedOffTheGridIsCleanedTheSame)
{
    Transform3f turned = Transform3f::Identity();
    turned.Rotation = Quat<float>::FromAxisAngle({ 0, 1, 0 }, 0.37f) * Quat<float>::FromAxisAngle({ 1, 0, 0 }, 0.21f);
    turned.Position = { 13.1f, -2.7f, 41.3f };
    const BrushMesh room = Room({ 2.0f, -4.0f, -4.0f }, { 6.5f, -0.5f, 0.0f });
    std::vector<BrushMesh> pieces{ room, Ramp() };
    const HiddenFacesResult result = InRooms(pieces, { 1, 0 }, { room }, turned);
    EXPECT_TRUE(result.Unsolved.empty());
    EXPECT_NEAR(Area(pieces[1]), kRampSeen, 1e-2);
    EXPECT_NEAR(Area(pieces[0]), Area(room) - kRampCovers, 1e-2);
}

TEST(BrushCleanupHiddenFaces, SolidsStandingTogetherInARoomHideEachOtherAndTheFloorUnderBoth)
{
    const BrushMesh room = Room({ 0, 0, 0 }, { 8, 4, 4 });
    // Side by side on the floor, the second across two flush rooms' shared plane.
    const BrushMesh next = Room({ 8, 0, 0 }, { 12, 4, 4 });
    std::vector<BrushMesh> pieces{ room, Box({ 5, 1, 2 }), Box({ 8, 1, 2 }, { 2, 1, 1 }), next };
    const HiddenFacesResult result = InRooms(pieces, { 1, 0, 0, 1 }, { room, next });
    EXPECT_TRUE(result.Unsolved.empty());
    EXPECT_NEAR(Area(pieces[1]), 24.0 - 4.0 - 4.0, 1e-4) << "the side pressed to its neighbour, and its underside";
    EXPECT_NEAR(Area(pieces[2]), 40.0 - 4.0 - 8.0, 1e-4);
    EXPECT_NEAR(Area(pieces[0]), Area(room) - 4.0 - 4.0 - 4.0, 1e-4) << "floor under both, and the wall inside the second";
    EXPECT_NEAR(Area(pieces[3]), Area(next) - 4.0 - 4.0, 1e-4);
}

TEST(BrushCleanupHiddenFaces, ASolidARoomIsHollowedOutOfHidesNeitherTheRoomNorWhatStandsInIt)
{
    const BrushMesh room = Room({ -2, 0, -2 }, { 2, 3, 2 });
    const BrushMesh shell = Box({ 0, 1.5f, 0 }, { 3, 2.5f, 3 });
    std::vector<BrushMesh> pieces{ shell, room, Box({ 0, 1, 0 }) };
    const HiddenFacesResult result = InRooms(pieces, { 0, 1, 0 }, { room });
    EXPECT_EQ(result.Changed, (std::vector<std::uint8_t>{ 0, 1, 1 }));
    EXPECT_NEAR(Area(pieces[1]), Area(room) - 4.0, 1e-4) << "only the floor under the crate";
    EXPECT_NEAR(Area(pieces[2]), 24.0 - 4.0, 1e-4) << "only the crate's underside";

    // A room poking out through the shell's side is not eaten by it either.
    const BrushMesh poking = Room({ -2, 0, -2 }, { 4, 3, 2 });
    std::vector<BrushMesh> facade{ shell, poking };
    EXPECT_EQ(InRooms(facade, { 0, 1 }, { poking }).Changed, (std::vector<std::uint8_t>{ 0, 0 }));
}

TEST(BrushCleanupHiddenFaces, ARoomWithGlassWallsLeavesTheFacesAgainstThem)
{
    const BrushMesh room = Room({ 2.0f, -4.0f, -4.0f }, { 6.5f, -0.5f, 0.0f });
    std::vector<BrushMesh> pieces{ room, Ramp() };
    const HiddenFacesResult result = InRooms(pieces, { 1, 0 }, { room }, Transform3f::Identity(), { 0, 1 });
    EXPECT_EQ(result.Changed, (std::vector<std::uint8_t>{ 1, 0 }));
    EXPECT_NEAR(Area(pieces[0]), Area(room) - kRampCovers, 1e-4);
}

TEST(BrushCleanupHiddenFaces, AFullyBuriedSolidLosesEverything)
{
    std::vector<BrushMesh> pieces{ Box({ 0.0f, 0.0f, 0.0f }, { 2.0f, 2.0f, 2.0f }), Box({ 0.0f, 0.0f, 0.0f }) };
    const HiddenFacesResult result = RemoveHiddenFaces(pieces, std::vector<std::uint8_t>{ 1, 1 }, kBudget);

    EXPECT_EQ(result.Changed, (std::vector<std::uint8_t>{ 0, 1 }));
    EXPECT_TRUE(pieces[1].Faces.empty());
    EXPECT_EQ(pieces[0].Faces.size(), 6u);
}

TEST(BrushCleanupHiddenFaces, OverlappingCoplanarFacesWithDifferentMaterialsAreReported)
{
    std::vector<BrushMesh> pieces{ Box({ 0.0f, 0.0f, 0.0f }), Box({ 1.0f, 0.0f, 0.0f }) };
    Paint(pieces[0], "asset://materials/a.smat");
    Paint(pieces[1], "asset://materials/b.smat");
    const HiddenFacesResult result = RemoveHiddenFaces(pieces, std::vector<std::uint8_t>{ 1, 1 }, kBudget);
    ASSERT_EQ(result.Conflicts.size(), 1u);
    EXPECT_EQ(result.Conflicts.front().Piece, 0u);
    EXPECT_EQ(result.Conflicts.front().Other, 1u);

    std::vector<BrushMesh> alike{ Box({ 0.0f, 0.0f, 0.0f }), Box({ 1.0f, 0.0f, 0.0f }) };
    Paint(alike[0], "asset://materials/a.smat");
    Paint(alike[1], "asset://materials/a.smat");
    EXPECT_TRUE(RemoveHiddenFaces(alike, std::vector<std::uint8_t>{ 1, 1 }, kBudget).Conflicts.empty());

    // Flush, facing each other: one plane, but nothing is drawn twice.
    std::vector<BrushMesh> flush{ Box({ 0.0f, 0.0f, 0.0f }), Box({ 2.0f, 0.0f, 0.0f }) };
    Paint(flush[0], "asset://materials/a.smat");
    Paint(flush[1], "asset://materials/b.smat");
    EXPECT_TRUE(RemoveHiddenFaces(flush, std::vector<std::uint8_t>{ 1, 1 }, kBudget).Conflicts.empty());
}

TEST(BrushCleanupMerge, ALoopCutBoxMergesBackToSixFacesAndEightVertices)
{
    const BrushMesh box = BrushOps::MakeBox({ 1.0f, 1.0f, 1.0f });
    const std::array<std::uint32_t, 2> seed = BrushEdgePairs(box).front();
    BrushMesh cut = BrushOps::InsertEdgeLoop(box, seed[0], seed[1], 0.25f);
    const std::array<std::uint32_t, 2> again = BrushEdgePairs(cut).front();
    cut = BrushOps::InsertEdgeLoop(cut, again[0], again[1], 0.5f);
    ASSERT_GT(cut.Faces.size(), 6u);
    const double area = Area(cut);

    EXPECT_TRUE(MergeRedundantFaces(cut));
    EXPECT_EQ(cut.Faces.size(), 6u);
    EXPECT_EQ(cut.Vertices.size() - [&] {
        std::vector<std::uint8_t> used(cut.Vertices.size(), 0);
        for (const BrushFace& face : cut.Faces)
            for (std::uint32_t v : face.Loop)
                used[v] = 1;
        return static_cast<std::size_t>(std::ranges::count(used, std::uint8_t{ 0 }));
    }(), 8u) << "every cut vertex passes straight through every face using it";
    EXPECT_NEAR(Area(cut), area, 1e-5);
    EXPECT_FALSE(MergeRedundantFaces(cut)) << "nothing left to merge";
}

TEST(BrushCleanupMerge, FacesThatDrawDifferentlyStaySeparate)
{
    const BrushMesh box = BrushOps::MakeBox({ 1.0f, 1.0f, 1.0f });
    const std::array<std::uint32_t, 2> seed = BrushEdgePairs(box).front();
    const BrushMesh cut = BrushOps::InsertEdgeLoop(box, seed[0], seed[1], 0.5f);

    // A face the loop split: it names a vertex the cut made.
    const auto split = std::ranges::find_if(cut.Faces, [](const BrushFace& face) {
        return std::ranges::any_of(face.Loop, [](std::uint32_t v) { return v >= 8u; });
    });
    ASSERT_NE(split, cut.Faces.end());
    const auto odd = static_cast<std::size_t>(split - cut.Faces.begin());
    BrushMesh painted = cut;
    painted.Faces[odd].Material.Material = Material("asset://materials/b.smat");
    BrushMesh shifted = cut;
    shifted.Faces[odd].Material.Uv.Offset.X += 1e-6f;
    for (BrushMesh* mesh : { &painted, &shifted })
    {
        (void)MergeRedundantFaces(*mesh);
        EXPECT_EQ(mesh->Faces.size(), 7u) << "the odd face keeps its edge; the other three ring faces merge";
    }
}

TEST(BrushCleanupTJunctions, ABoxOnALongerOneSplitsItsEdgeWithBitCopiesOfItsCorners)
{
    // A unit box resting on a 4-wide slab, flush along x = 1: its corners lie
    // on the slab's top edges, which never had a vertex there.
    std::vector<BrushMesh> pieces{ Box({ 0.0f, 0.0f, 0.0f }, { 4.0f, 1.0f, 1.0f }),
                                   Box({ 0.0f, 2.0f, 0.0f }) };
    const std::vector<std::uint8_t> changed = ResolveTJunctions(pieces);
    EXPECT_EQ(changed, (std::vector<std::uint8_t>{ 1, 0 }));

    // Every corner of the small box at the slab's top edges is now a vertex of
    // the slab, bit for bit.
    for (const BrushVertex& corner : pieces[1].Vertices)
    {
        if (corner.Position.Y != 1.0f || std::abs(corner.Position.Z) != 1.0f)
            continue;
        const bool found = std::ranges::any_of(pieces[0].Vertices,
                                               [&](const BrushVertex& v) { return SameBits(v.Position, corner.Position); });
        EXPECT_TRUE(found) << corner.Position.X << " " << corner.Position.Z;
    }
    // The slab is still one closed solid: both faces on each split edge took
    // the new vertex.
    EXPECT_TRUE(BrushIsClosed(pieces[0]));
}

TEST(BrushCleanupTJunctions, NearCoincidentCornersTakeTheFirstPiecesBitsAndNothingWelds)
{
    std::vector<BrushMesh> pieces{ Box({ 0.0f, 0.0f, 0.0f }), Box({ 2.00004f, 0.0f, 0.0f }) };
    const std::vector<std::uint8_t> changed = ResolveTJunctions(pieces);
    EXPECT_EQ(changed, (std::vector<std::uint8_t>{ 0, 1 }));
    EXPECT_EQ(pieces[0].Vertices.size(), 8u);
    EXPECT_EQ(pieces[1].Vertices.size(), 8u) << "positions are shared, vertices are not merged";
    std::size_t shared = 0;
    for (const BrushVertex& a : pieces[0].Vertices)
        for (const BrushVertex& b : pieces[1].Vertices)
            shared += SameBits(a.Position, b.Position) ? 1u : 0u;
    EXPECT_EQ(shared, 4u);
}

TEST(BrushCleanupTJunctions, ASoftEdgeStaysSoftAlongBothHalves)
{
    std::vector<BrushMesh> pieces{ Box({ 0.0f, 0.0f, 0.0f }, { 4.0f, 1.0f, 1.0f }),
                                   Box({ 0.0f, 2.0f, 0.0f }) };
    // The slab's top edge along x at z = +1.
    std::uint32_t a = 0, b = 0;
    for (const std::array<std::uint32_t, 2>& edge : BrushEdgePairs(pieces[0]))
    {
        const Vec3d p = pieces[0].Vertices[edge[0]].Position, q = pieces[0].Vertices[edge[1]].Position;
        if (p.Y == 1.0f && q.Y == 1.0f && p.Z == 1.0f && q.Z == 1.0f)
        {
            a = edge[0];
            b = edge[1];
        }
    }
    ASSERT_NE(a, b);
    BrushSetEdgeSoft(pieces[0], a, b, true);
    (void)ResolveTJunctions(pieces);

    EXPECT_FALSE(BrushEdgeIsSoft(pieces[0], a, b));
    std::size_t soft = 0;
    for (const std::array<std::uint32_t, 2>& edge : BrushEdgePairs(pieces[0]))
        soft += BrushEdgeIsSoft(pieces[0], edge[0], edge[1]) ? 1u : 0u;
    EXPECT_EQ(soft, 3u) << "two corners of the small box split the edge in three";
}

TEST(BrushCleanupTJunctions, AVertexNoFaceUsesSplitsNothing)
{
    // A loop-cut box merged back still lists the cut's vertices; they are on
    // its edges, and must stay out of them.
    const BrushMesh box = BrushOps::MakeBox({ 1.0f, 1.0f, 1.0f });
    const std::array<std::uint32_t, 2> seed = BrushEdgePairs(box).front();
    std::vector<BrushMesh> pieces{ BrushOps::InsertEdgeLoop(box, seed[0], seed[1], 0.5f) };
    ASSERT_TRUE(MergeRedundantFaces(pieces[0]));
    ASSERT_GT(pieces[0].Vertices.size(), 8u);

    EXPECT_EQ(ResolveTJunctions(pieces), (std::vector<std::uint8_t>{ 0 }));
    for (const BrushFace& face : pieces[0].Faces)
        EXPECT_EQ(face.Loop.size(), 4u);
}

// A pillar on a floor leaves a hole in the floor's top, wherever they stand.
TEST(BrushCleanupHiddenFaces, AFaceLeftWithAHoleIsRebuiltFarFromTheOrigin)
{
    for (const float far : { 0.0f, 500.0f, 2000.0f, 4000.0f })
    {
        const Vec3d at{ far, far, far };
        std::vector<BrushMesh> pieces{ Box(at, { 4.0f, 1.0f, 4.0f }), Box(at + Vec3d{ 0.5f, 2.0f, 0.5f }) };
        const HiddenFacesResult result = RemoveHiddenFaces(pieces, std::vector<std::uint8_t>{ 1, 1 }, kBudget);
        EXPECT_TRUE(result.Unsolved.empty()) << far;
        EXPECT_NEAR(Area(pieces), 2 * 64.0 + 4 * 16.0 + 4 * 4.0, 1e-2) << far;
    }
}

// The tip of a thin triangle, a neighbour's vertex within tolerance of both
// its long edges.
TEST(BrushCleanupTJunctions, AVertexNearTwoEdgesOfAFaceEntersItOnce)
{
    BrushMesh needle;
    needle.Vertices = { BrushVertex{ { 0, 0, 0 } }, BrushVertex{ { 1, 0, 0.05f } }, BrushVertex{ { 1, 0, -0.05f } } };
    needle.Faces.push_back(BrushFace{ .Loop = { 0, 1, 2 } });
    BrushMesh other;
    other.Vertices = { BrushVertex{ { 1.5e-4f, 0, 0 } }, BrushVertex{ { 0, 1, 0 } }, BrushVertex{ { 0, 1, 1 } } };
    other.Faces.push_back(BrushFace{ .Loop = { 0, 1, 2 } });
    std::vector<BrushMesh> pieces{ needle, other };
    (void)ResolveTJunctions(pieces);
    const std::vector<std::uint32_t>& loop = pieces[0].Faces[0].Loop;
    EXPECT_EQ(std::set<std::uint32_t>(loop.begin(), loop.end()).size(), loop.size());
}

TEST(BrushCleanupMerge, ASubdividedSheetBecomesOneFaceWithFourCorners)
{
    BrushMesh sheet = BrushOps::MakePlane({ 16.0f, 0.0f, 16.0f }, 1, 8);
    const double area = Area(sheet);
    EXPECT_TRUE(MergeRedundantFaces(sheet));
    ASSERT_EQ(sheet.Faces.size(), 1u);
    EXPECT_EQ(sheet.Faces[0].Loop.size(), 4u);
    EXPECT_NEAR(Area(sheet), area, 1e-3);
}

// The faces around a window can never be one face: its outline would be a ring.
TEST(BrushCleanupMerge, FacesAroundAHoleStopShortOfClosingTheRing)
{
    BrushMesh sheet = BrushOps::MakePlane({ 1.5f, 0.0f, 1.5f }, 1, 3);
    const auto middle = std::ranges::find_if(sheet.Faces, [&](const BrushFace& face) {
        return std::ranges::all_of(face.Loop, [&](std::uint32_t v) {
            const Vec3d p = sheet.Vertices[v].Position;
            return std::abs(p.X) < 1.0f && std::abs(p.Z) < 1.0f;
        });
    });
    ASSERT_NE(middle, sheet.Faces.end());
    sheet.Faces.erase(middle);
    const double area = Area(sheet);
    EXPECT_TRUE(MergeRedundantFaces(sheet));
    EXPECT_EQ(sheet.Faces.size(), 2u);
    EXPECT_NEAR(Area(sheet), area, 1e-4);
    for (const BrushFace& face : sheet.Faces)
        EXPECT_EQ(std::set<std::uint32_t>(face.Loop.begin(), face.Loop.end()).size(), face.Loop.size());
}

TEST(BrushCleanupMerge, ASoftEdgeStaysSoftWhereItsHalvesBecomeOne)
{
    BrushMesh box = BrushOps::MakeBox({ 1.0f, 1.0f, 1.0f });
    const std::array<std::uint32_t, 2> seed = BrushEdgePairs(box).front();
    BrushMesh cut = BrushOps::InsertEdgeLoop(box, seed[0], seed[1], 0.5f);
    const Vec3d middle = (box.Vertices[seed[0]].Position + box.Vertices[seed[1]].Position) * 0.5f;
    const auto split = static_cast<std::uint32_t>(
        std::ranges::find_if(cut.Vertices, [&](const BrushVertex& v) { return v.Position == middle; }) - cut.Vertices.begin());
    ASSERT_LT(split, cut.Vertices.size());
    BrushSetEdgeSoft(cut, seed[0], split, true);
    BrushSetEdgeSoft(cut, split, seed[1], true);
    EXPECT_TRUE(MergeRedundantFaces(cut));
    EXPECT_EQ(cut.Faces.size(), 6u);
    EXPECT_EQ(cut.SoftEdges.size(), 1u);
    EXPECT_TRUE(BrushEdgeIsSoft(cut, seed[0], seed[1]));
}
