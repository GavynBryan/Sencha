// Subtract through the document layer: which brushes a cutter reaches, that
// the authored record never changes, and that the cook takes the cut the
// viewport shows or refuses one it cannot honour.

#include "brush/BrushOps.h"
#include "document/BrushCookInput.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/commands/ApplySubtractCommand.h"
#include "document/commands/DuplicateEntitiesCommand.h"
#include "document/commands/SeparateFacesCommand.h"
#include "selection/SelectionContext.h"
#include "selection/SelectionService.h"

#include <core/logging/LoggingProvider.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

namespace
{
    BrushModifier Subtract()
    {
        BrushModifier m;
        m.Params = SubtractModifier{};
        return m;
    }

    std::vector<Vec3d> SortedVertices(const std::vector<CookBrushGeometry>& brushes)
    {
        std::vector<Vec3d> out;
        for (const CookBrushGeometry& brush : brushes)
            for (const CookFace& face : brush.Faces)
                for (const StaticMeshVertex& v : face.Triangles)
                    out.push_back(v.Position);
        std::sort(out.begin(), out.end(), [](Vec3d a, Vec3d b) {
            if (a.X != b.X) return a.X < b.X;
            if (a.Y != b.Y) return a.Y < b.Y;
            return a.Z < b.Z;
        });
        return out;
    }

    class BrushCutDocumentTest : public ::testing::Test
    {
    protected:
        static void SetUpTestSuite() { RegisterDocumentSerializers(); }

        // A wall 4 wide, 0.25 thick and 3 tall, and a doorway cutter through it.
        EntityId MakeWall() { return Scene.CreateBrush({ 0, 0, 0 }, { 2, 0.125f, 1.5f }); }
        EntityId MakeCutter(Vec3d position)
        {
            return Scene.CreateBrushFromMesh(Transform3f::Translation(position), BrushOps::MakeBox({ 0.5f, 0.5f, 1 }), { Subtract() });
        }

        // An Inner brush, faces inward: a room of air `size` across.
        EntityId MakeRoom(Vec3d position, Vec3d size, BrushModifierStack modifiers = {})
        {
            return Scene.CreateBrushFromMesh(Transform3f::Translation(position), BrushOps::FlipAllFaces(BrushOps::MakeBox(size * 0.5f)),
                                             std::move(modifiers));
        }

        double Area(EntityId brush) const
        {
            double area = 0.0;
            for (const BrushPiece& piece : Scene.TryGetBrushPieces(brush)->Pieces)
                for (const BrushFace& face : piece.Mesh->Faces)
                    area += BrushFaceNewellVector(*piece.Mesh, face).Magnitude() * 0.5;
            return area;
        }

        // Its floors and ceilings alone.
        double LevelArea(EntityId brush) const
        {
            double area = 0.0;
            for (const BrushPiece& piece : Scene.TryGetBrushPieces(brush)->Pieces)
                for (const BrushFace& face : piece.Mesh->Faces)
                    if (std::abs(face.Normal.Z) > 0.999f)
                        area += BrushFaceNewellVector(*piece.Mesh, face).Magnitude() * 0.5;
            return area;
        }

        // A box brush shows six faces until something cuts it.
        bool IsCut(EntityId brush) const
        {
            const BrushEvaluated* pieces = Scene.TryGetBrushPieces(brush);
            return pieces != nullptr && pieces->Pieces.size() == 1 && pieces->Pieces[0].Mesh->Faces.size() > 6;
        }

        // Whether the element facts name the record's own edges, in its edge order.
        ::testing::AssertionResult ElementsAreAuthored(EntityId brush) const
        {
            const SourceWorldElements* elements = Scene.PlacementFacts().GetSourceWorldElements(brush);
            if (elements == nullptr)
                return ::testing::AssertionFailure() << "no element facts";
            const BrushMesh& authored = Scene.TryGetBrushRecord(brush)->Mesh;
            const std::vector<std::array<std::uint32_t, 2>> pairs = BrushEdgePairs(authored);
            if (elements->Edges.size() != pairs.size() || elements->Vertices.size() != authored.Vertices.size()
                || elements->Faces.size() != authored.Faces.size())
                return ::testing::AssertionFailure() << elements->Edges.size() << " edges for " << pairs.size();
            for (std::size_t i = 0; i < pairs.size(); ++i)
                if (elements->Edges[i].VertexA != pairs[i][0] || elements->Edges[i].VertexB != pairs[i][1])
                    return ::testing::AssertionFailure() << "edge " << i << " names other vertices";
            return ::testing::AssertionSuccess();
        }

        void Move(EntityId entity, Vec3d position)
        {
            Scene.SetTransform(entity, Transform3f::Translation(position));
            Scene.RefreshDerivedTransforms();
        }

        std::vector<CookBrushGeometry> Cook(std::vector<CookBrushFailure>* failures = nullptr)
        {
            return CollectCookBrushes(Document, nullptr, 45.0f, 0.25f, BrushEvaluationPolicy::Cook(), failures)
                .Render;
        }

        std::size_t CutterCount() const
        {
            return static_cast<std::size_t>(
                std::ranges::count_if(Scene.GetAllEntities(), [&](EntityId e) { return Scene.IsCutter(e); }));
        }

        LoggingProvider  Logging;
        EditorDocument   Document{ Logging };
        EditorScene&     Scene = Document.GetScene();
        SelectionContext Context;
        SelectionService Selection{ Context };
    };
}

TEST_F(BrushCutDocumentTest, ACutterCutsTheWallItOverlapsAndLeavesTheWallRecordAsAuthored)
{
    const EntityId wall = MakeWall();
    const std::uint64_t revision = Scene.TryGetBrushRecord(wall)->Revision;
    const std::uint64_t signature = BrushMeshSignature(Scene.TryGetBrushRecord(wall)->Mesh);

    const EntityId cutter = MakeCutter({ 0, 0, 0 });
    EXPECT_TRUE(Scene.IsCutter(cutter));
    EXPECT_EQ(Scene.RoleOf(cutter), BrushRole::Volume);
    EXPECT_TRUE(IsCut(wall));
    EXPECT_EQ(Scene.Cuts().TargetsOf(cutter), std::vector<EntityId>{ wall });
    EXPECT_EQ(Scene.TryGetBrushRecord(wall)->Revision, revision);
    EXPECT_EQ(BrushMeshSignature(Scene.TryGetBrushRecord(wall)->Mesh), signature);
}

TEST_F(BrushCutDocumentTest, ACutterFlushAgainstTheWallCutsNothingUntilPushedIn)
{
    // As drawn on the wall's face: the doorway box touches the wall at x = -3.
    const EntityId wall = Scene.CreateBrush({ 0, 3, -2 }, { 3, 3, 5 });
    const EntityId cutter = MakeCutter({ -3.5f, 1, -2 });
    EXPECT_FALSE(IsCut(wall));
    EXPECT_TRUE(Scene.Cuts().TargetsOf(cutter).empty());

    Move(cutter, { -3, 1, -2 }); // half a metre into the wall: an alcove
    EXPECT_TRUE(IsCut(wall));
    EXPECT_EQ(Scene.Cuts().TargetsOf(cutter), std::vector<EntityId>{ wall });
}

TEST_F(BrushCutDocumentTest, ACutterRestingOnTheFloorLeavesTheFloorAsAuthored)
{
    const EntityId floor = Scene.CreateBrush({ 0, 0, -0.25f }, { 5, 5, 0.25f });
    const EntityId wall = MakeWall();
    const EntityId cutter = MakeCutter({ 0, 0, 1 }); // its bottom on the floor's top at z = 0
    EXPECT_TRUE(IsCut(wall));
    EXPECT_FALSE(IsCut(floor));
    EXPECT_EQ(Scene.Cuts().TargetsOf(cutter), std::vector<EntityId>{ wall });
}

TEST_F(BrushCutDocumentTest, MovingResizingAndDeletingTheCutterRecutsOrRestoresTheWall)
{
    const EntityId wall = MakeWall();
    const EntityId cutter = MakeCutter({ 0, 0, 0 });
    ASSERT_TRUE(IsCut(wall));
    const std::size_t doorwayFaces = Scene.TryGetBrushPieces(wall)->Pieces[0].Mesh->Faces.size();

    Move(cutter, { 10, 0, 0 });
    EXPECT_FALSE(IsCut(wall));
    Move(cutter, { 1, 0, 0 });
    EXPECT_TRUE(IsCut(wall));

    // Raised past the wall's top: the doorway becomes a notch, a different shape.
    Scene.SetBrushMesh(cutter, BrushOps::Translate(BrushOps::MakeBox({ 0.5f, 0.5f, 1 }), { 0, 0, 1 }));
    ASSERT_TRUE(IsCut(wall));
    EXPECT_NE(Scene.TryGetBrushPieces(wall)->Pieces[0].Mesh->Faces.size(), doorwayFaces);

    Scene.DestroyEntity(cutter);
    EXPECT_FALSE(IsCut(wall));
}

TEST_F(BrushCutDocumentTest, AHiddenCutterAndTheCuttersOwnChildrenAreNotCut)
{
    const EntityId wall = MakeWall();
    const EntityId cutter = MakeCutter({ 0, 0, 0 });
    ASSERT_TRUE(IsCut(wall));

    Scene.SetEntityVisible(cutter, false);
    EXPECT_FALSE(IsCut(wall));
    Scene.SetEntityVisible(cutter, true);
    EXPECT_TRUE(IsCut(wall));

    // A frame parented to the doorway travels with it and keeps its shape.
    ASSERT_TRUE(Scene.SetParent(wall, cutter));
    Scene.RefreshDerivedTransforms();
    EXPECT_FALSE(IsCut(wall));
}

TEST_F(BrushCutDocumentTest, TheCookTakesTheCutTheViewportShows)
{
    (void)MakeWall();
    (void)MakeCutter({ 0, 0, 0 });
    std::vector<CookBrushFailure> failures;
    const std::vector<Vec3d> cooked = SortedVertices(Cook(&failures));
    EXPECT_TRUE(failures.empty());
    const std::vector<Vec3d> previewed = SortedVertices(CollectCookBrushes(
        Document, nullptr, 45.0f, 0.25f, Scene.InteractiveEvaluationPolicy()).Render);
    EXPECT_GT(cooked.size(), 36u); // more than the uncut box's twelve triangles; the cutter cooks nothing
    EXPECT_EQ(cooked, previewed);
}

TEST_F(BrushCutDocumentTest, TheCookRefusesACutterThatIsNotASolidAndNamesIt)
{
    const EntityId wall = MakeWall();
    const EntityId cutter =
        Scene.CreateBrushFromMesh(Transform3f::Translation({ 0, 0, 0 }), BrushOps::MakePlane({ 0.5f, 0.5f, 0.5f }, 1), { Subtract() });
    EXPECT_FALSE(IsCut(wall));
    std::vector<CookBrushFailure> failures;
    (void)Cook(&failures);
    ASSERT_EQ(failures.size(), 1u);
    EXPECT_EQ(failures[0].Entity, wall);
    ASSERT_TRUE(failures[0].Cut.has_value());
    EXPECT_EQ(failures[0].Cut->Status, SolidBooleanStatus::NotClosed);
    EXPECT_EQ(failures[0].Cut->Cutter, cutter);
    EXPECT_TRUE(BrushCutReportIsError(*failures[0].Cut));
}

TEST_F(BrushCutDocumentTest, AVioletCutterLeavesOpenBrushesAloneAndCutsOnlyClosedSolids)
{
    const EntityId plane = Scene.CreateBrushFromMesh(Transform3f::Translation({ 0, 0, 0 }), BrushOps::MakePlane({ 2, 2, 2 }, 2));
    const EntityId wall = MakeWall();
    const EntityId cutter = MakeCutter({ 0, 0, 0 });
    EXPECT_NEAR(Area(plane), 16.0, 1e-4) << "a loose face is not a solid, so a violet cutter skips it";
    EXPECT_FALSE(IsCut(plane));
    EXPECT_TRUE(IsCut(wall));
    EXPECT_EQ(Scene.Cuts().TargetsOf(cutter), std::vector<EntityId>{ wall });
    std::vector<CookBrushFailure> failures;
    const std::vector<Vec3d> cooked = SortedVertices(Cook(&failures));
    EXPECT_TRUE(failures.empty());
    EXPECT_EQ(cooked, SortedVertices(CollectCookBrushes(Document, nullptr, 45.0f, 0.25f,
                                                        Scene.InteractiveEvaluationPolicy()).Render));
}

// Two rooms 4 x 4 x 3 side by side, sharing the plane x = 2, as cutTest draws them.
TEST_F(BrushCutDocumentTest, RoomsDrawnFlushStaySeparateRooms)
{
    const EntityId west = MakeRoom({ 0, 0, 1.5f }, { 4, 4, 3 });
    const EntityId east = MakeRoom({ 4, 0, 1.5f }, { 4, 4, 3 });
    EXPECT_FALSE(IsCut(west));
    EXPECT_FALSE(IsCut(east));
    EXPECT_NEAR(Area(west), 2 * (16 + 12 + 12), 1e-4);
    EXPECT_EQ(Scene.Cuts().ReportOf(west), nullptr);
}

TEST_F(BrushCutDocumentTest, AnInnerSubtractBrushFlushAgainstARoomOpensItAndDrawsThePassage)
{
    const EntityId room = MakeRoom({ 0, 0, 1.5f }, { 4, 4, 3 });
    // A doorway passage 1 wide and 2 high, its end flush with the room's east wall.
    const EntityId passage = MakeRoom({ 2.5f, 0, 1 }, { 1, 1, 2 }, { Subtract() });
    EXPECT_TRUE(Scene.IsCutter(passage));
    EXPECT_EQ(Scene.RoleOf(passage), BrushRole::Solid) << "it draws the passage";
    EXPECT_NEAR(Area(room), 2 * (16 + 12 + 12) - 2, 1e-4) << "a doorway in the east wall";
    EXPECT_NEAR(Area(passage), 2 * (1 + 2 + 2) - 2, 1e-4) << "its end against the room is open";
    EXPECT_EQ(Scene.Cuts().TargetsOf(passage), std::vector<EntityId>{ room });
    EXPECT_EQ(Scene.TryGetBrushRecord(room)->Mesh.Faces.size(), 6u) << "the room's record stays as authored";

    std::vector<CookBrushFailure> failures;
    const std::vector<Vec3d> cooked = SortedVertices(Cook(&failures));
    EXPECT_TRUE(failures.empty());
    EXPECT_EQ(cooked, SortedVertices(CollectCookBrushes(Document, nullptr, 45.0f, 0.25f,
                                                        Scene.InteractiveEvaluationPolicy()).Render));
}

TEST_F(BrushCutDocumentTest, AnInnerSubtractBrushJoinsTwoRoomsAndLeavesUntouchedRoomsAlone)
{
    const EntityId west = MakeRoom({ 0, 0, 1.5f }, { 4, 4, 3 });
    const EntityId east = MakeRoom({ 6, 0, 1.5f }, { 4, 4, 3 });
    const EntityId far = MakeRoom({ 0, 10, 1.5f }, { 4, 4, 3 });
    const EntityId passage = MakeRoom({ 3, 0, 1 }, { 2, 1, 2 }, { Subtract() });
    // Each room's wall loses the passage's 1 x 2 end; a U-shaped wall is still one face.
    EXPECT_NEAR(Area(west), 2 * (16 + 12 + 12) - 2, 1e-4);
    EXPECT_NEAR(Area(east), 2 * (16 + 12 + 12) - 2, 1e-4);
    EXPECT_NEAR(Area(far), 2 * (16 + 12 + 12), 1e-4);
    std::vector<EntityId> opened = Scene.Cuts().TargetsOf(passage);
    std::ranges::sort(opened);
    std::vector<EntityId> rooms{ west, east };
    std::ranges::sort(rooms);
    EXPECT_EQ(opened, rooms);
    EXPECT_NEAR(Area(passage), 2 * (2 + 4 + 2) - 2 * 2, 1e-4) << "open at both ends";
}

TEST_F(BrushCutDocumentTest, APassagePushedIntoARoomWithLevelFloorsDrawsOneFloor)
{
    const EntityId room = MakeRoom({ 0, 0, 1.5f }, { 4, 4, 3 });
    const EntityId passage = MakeRoom({ 2.5f, 0, 1 }, { 3, 1, 2 }, { Subtract() }); // x from 1 to 4, the wall at 2
    EXPECT_NEAR(Area(room), 2 * (16 + 12 + 12) - 2, 1e-4) << "whole but for the doorway";
    EXPECT_NEAR(Area(passage), 2 * (2 + 4 + 2) - 2, 1e-4) << "nothing of it inside the room";

    std::vector<CookBrushFailure> failures;
    const std::vector<CookBrushGeometry> cooked = Cook(&failures);
    EXPECT_TRUE(failures.empty());
    double floor = 0.0;
    for (const CookBrushGeometry& brush : cooked)
        for (const CookFace& face : brush.Faces)
            for (std::size_t i = 0; i + 2 < face.Triangles.size(); i += 3)
            {
                const Vec3d& a = face.Triangles[i].Position;
                const Vec3d n = (face.Triangles[i + 1].Position - a).Cross(face.Triangles[i + 2].Position - a);
                if (std::abs(a.Z) < 1e-5f && std::abs(n.Z) > 0.999f * n.Magnitude())
                    floor += 0.5 * n.Magnitude();
            }
    EXPECT_NEAR(floor, 16 + 2, 1e-4) << "the cook's floor, once";
}

TEST_F(BrushCutDocumentTest, OneOfTwoCrossingPassagesDrawsTheirSharedFloorAndDraggingNeverSwapsThem)
{
    const EntityId first = MakeRoom({ 0, 0, 1 }, { 6, 1, 2 }, { Subtract() });
    const EntityId second = MakeRoom({ 0, 2, 1 }, { 1, 5, 2 }, { Subtract() }); // y from -0.5 to 4.5
    const bool firstDraws = Scene.PersistentIdOf(first).Value < Scene.PersistentIdOf(second).Value;
    const EntityId drawer = firstDraws ? first : second;
    const EntityId loser = firstDraws ? second : first;
    const double whole[2] = { 2 * 6.0, 2 * 5.0 };
    for (int step = 0; step < 8; ++step)
    {
        Move(second, { 0.25f * static_cast<float>(step % 5) - 0.5f, 2, 1 });
        Scene.RefreshDerivedTransforms();
        EXPECT_NEAR(LevelArea(drawer), whole[firstDraws ? 0 : 1], 1e-4) << "step " << step;
        EXPECT_NEAR(LevelArea(loser), whole[firstDraws ? 1 : 0] - 2 * 1.0, 1e-4) << "step " << step;
    }
}

TEST_F(BrushCutDocumentTest, APassageMadeARoomTakesBackTheFloorItShares)
{
    const EntityId first = MakeRoom({ 0, 0, 1 }, { 6, 1, 2 }, { Subtract() });
    const EntityId second = MakeRoom({ 0, 2, 1 }, { 1, 5, 2 }, { Subtract() });
    ASSERT_NEAR(LevelArea(first) + LevelArea(second), 2 * (6 + 5 - 1), 1e-4);
    for (const EntityId room : { first, second })
    {
        Scene.SetBrushModifiers(room, {});
        EXPECT_NEAR(LevelArea(room), room == first ? 2 * 6 : 2 * 5, 1e-4);
        EXPECT_NEAR(LevelArea(first) + LevelArea(second), 2 * (6 + 5 - 1), 1e-4);
        Scene.SetBrushModifiers(room, { Subtract() });
    }
}

TEST_F(BrushCutDocumentTest, ARoomOpensAPassageParentedToItAsItDoesAnyOther)
{
    const EntityId room = MakeRoom({ 0, 0, 1.5f }, { 4, 4, 3 });
    const EntityId passage = MakeRoom({ 2.5f, 0, 1 }, { 3, 1, 2 }, { Subtract() });
    const double roomArea = Area(room), passageArea = Area(passage);
    ASSERT_TRUE(Scene.SetParent(passage, room));
    Scene.SetWorldTransform(passage, Transform3f::Translation({ 2.5f, 0, 1 }));
    Scene.RefreshDerivedTransforms();
    EXPECT_NEAR(Area(room), roomArea, 1e-4);
    EXPECT_NEAR(Area(passage), passageArea, 1e-4);
}

TEST_F(BrushCutDocumentTest, AChildPassageDrawsWhatItSharesWithTheOneItHangsFrom)
{
    const EntityId first = MakeRoom({ 0, 0, 1 }, { 6, 1, 2 }, { Subtract() });
    const EntityId second = MakeRoom({ 0, 2, 1 }, { 1, 5, 2 }, { Subtract() });
    ASSERT_NEAR(LevelArea(first) + LevelArea(second), 2 * (6 + 5 - 1), 1e-4);
    const auto hang = [&](EntityId child, EntityId parent) {
        const Transform3f world = *Scene.TryGetWorldTransform(child);
        ASSERT_TRUE(Scene.SetParent(child, parent));
        Scene.SetWorldTransform(child, world);
        Scene.RefreshDerivedTransforms();
    };
    for (const auto& [child, parent] : { std::pair{ first, second }, std::pair{ second, first } })
    {
        hang(child, parent);
        EXPECT_NEAR(LevelArea(child), child == first ? 2 * 6 : 2 * 5, 1e-4);
        EXPECT_NEAR(LevelArea(first) + LevelArea(second), 2 * (6 + 5 - 1), 1e-4);
        hang(child, {});
    }
}

TEST_F(BrushCutDocumentTest, AnOutwardCutterLeavesRoomsAlone)
{
    const EntityId room = MakeRoom({ 0, 0, 1.5f }, { 4, 4, 3 });
    const EntityId cutter = MakeCutter({ 2, 0, 1 });
    EXPECT_FALSE(IsCut(room));
    EXPECT_TRUE(Scene.Cuts().TargetsOf(cutter).empty());
}

TEST_F(BrushCutDocumentTest, ACutWallsElementsAreItsAuthoredElementsWhenEverTheyAreAsked)
{
    const EntityId early = MakeWall();
    ASSERT_TRUE(ElementsAreAuthored(early)); // asked before anything cuts it
    const EntityId late = Scene.CreateBrush({ 0, 4, 0 }, { 2, 0.125f, 1.5f });
    const EntityId cutter = Scene.CreateBrushFromMesh(Transform3f::Translation({ 0, 2, 0 }), BrushOps::MakeBox({ 0.5f, 2.5f, 1 }),
                                                      { Subtract() });
    ASSERT_TRUE(IsCut(early));
    ASSERT_TRUE(IsCut(late));
    EXPECT_TRUE(ElementsAreAuthored(early));
    EXPECT_TRUE(ElementsAreAuthored(late)); // first asked while cut

    Move(early, { 0.25f, 0, 0 });
    EXPECT_TRUE(ElementsAreAuthored(early));
    Scene.DestroyEntity(cutter);
    EXPECT_TRUE(ElementsAreAuthored(early));
    EXPECT_TRUE(ElementsAreAuthored(late));
}

TEST_F(BrushCutDocumentTest, AnInnerCutterThatIsCutKeepsItsAuthoredElements)
{
    (void)MakeRoom({ 0, 0, 1.5f }, { 4, 4, 3 });
    const EntityId passage = MakeRoom({ 2.5f, 0, 1 }, { 1, 1, 2 }, { Subtract() });
    ASSERT_NEAR(Area(passage), 2 * (1 + 2 + 2) - 2, 1e-4);
    EXPECT_TRUE(ElementsAreAuthored(passage));
}

TEST_F(BrushCutDocumentTest, AnOutwardCutterKeepsItsAuthoredElements)
{
    (void)MakeWall();
    const EntityId cutter = MakeCutter({ 0, 0, 0 });
    EXPECT_TRUE(ElementsAreAuthored(cutter));
}

TEST_F(BrushCutDocumentTest, AWallsSourceBoundsAreItsAuthoredBoundsWhatEverTheCutTakes)
{
    const EntityId wall = MakeWall();
    // Takes the wall's east metre whole.
    (void)Scene.CreateBrushFromMesh(Transform3f::Translation({ 2, 0, 0 }), BrushOps::MakeBox({ 1, 1, 2 }), { Subtract() });
    ASSERT_NEAR(Scene.EvaluatedWorldBounds(wall)->Max.X, 1.0, 1e-4);
    const std::optional<Aabb3d> source = Scene.SourceWorldBounds(wall);
    ASSERT_TRUE(source.has_value());
    EXPECT_NEAR(source->Max.X, 2.0, 1e-4);
    EXPECT_NEAR(source->Min.X, -2.0, 1e-4);
}

TEST_F(BrushCutDocumentTest, AWallSeparatedFromARoomStillOpensForThePassageFlushAgainstIt)
{
    const EntityId room = MakeRoom({ 0, 0, 1.5f }, { 4, 4, 3 });
    const EntityId passage = MakeRoom({ 2.5f, 0, 1 }, { 1, 1, 2 }, { Subtract() });
    const BrushMesh& mesh = Scene.TryGetBrushRecord(room)->Mesh;
    std::uint32_t east = 0;
    while (!std::ranges::all_of(mesh.Faces[east].Loop, [&](std::uint32_t v) { return mesh.Vertices[v].Position.X == 2; }))
        ++east;
    const std::array<std::uint32_t, 1> faces{ east };
    std::unique_ptr<ICommand> separate = MakeSeparateFacesCommand(room, faces, Scene, Document, Selection);
    ASSERT_NE(separate, nullptr);
    separate->Execute();
    const EntityId wall = Selection.GetPrimarySelection().Entity;
    ASSERT_NE(wall, room);
    ASSERT_FALSE(Scene.TryGetBrushRecord(room)->Closed);

    EXPECT_NEAR(Area(wall), 12.0 - 2.0, 1e-4) << "the doorway, as before the wall was separated";
    EXPECT_NEAR(Area(room), 2 * (16 + 12 + 12) - 12.0, 1e-4) << "the rest of the room is untouched";
    EXPECT_NEAR(Area(passage), 2 * (1 + 2 + 2) - 2, 1e-4) << "its end against the wall is open";
    std::vector<EntityId> opened = Scene.Cuts().TargetsOf(passage);
    EXPECT_EQ(opened, std::vector<EntityId>{ wall });

    std::vector<CookBrushFailure> failures;
    const std::vector<Vec3d> cooked = SortedVertices(Cook(&failures));
    EXPECT_TRUE(failures.empty());
    EXPECT_EQ(cooked, SortedVertices(CollectCookBrushes(Document, nullptr, 45.0f, 0.25f,
                                                        Scene.InteractiveEvaluationPolicy()).Render));
    separate->Undo();
    EXPECT_NEAR(Area(room), 2 * (16 + 12 + 12) - 2, 1e-4) << "undo puts the room back, opened";
}

TEST_F(BrushCutDocumentTest, PlacingAnUnrelatedEntityLeavesEveryCutAsItWas)
{
    const EntityId wall = MakeWall();
    (void)MakeCutter({ 0, 0, 0 });
    Scene.RefreshDerivedTransforms();
    const std::uint64_t before = Scene.Cuts().InputsOf(Scene, wall, Scene.InteractiveEvaluationPolicy());
    ASSERT_NE(before, 0u);
    (void)Scene.CreateBrush({ 50, 50, 50 }, { 1, 1, 1 });
    Scene.RefreshDerivedTransforms();
    EXPECT_EQ(Scene.Cuts().InputsOf(Scene, wall, Scene.InteractiveEvaluationPolicy()), before);
}

TEST_F(BrushCutDocumentTest, ARefreshInWhichNothingMovedReportsNoMovement)
{
    (void)MakeWall();
    (void)MakeCutter({ 0, 0, 0 });
    // The first sweep writes every transform, and a write is seen by the
    // refresh after it too.
    for (int i = 0; i < 3; ++i)
        Scene.RefreshDerivedTransforms();
    const std::uint64_t settled = Scene.TransformVersion();
    for (int i = 0; i < 20; ++i)
        Scene.RefreshDerivedTransforms();
    EXPECT_EQ(Scene.TransformVersion(), settled) << "something reads transforms mutably and marks them written";
}

TEST_F(BrushCutDocumentTest, ApplyBakesTheCutIntoTheWallDeletesTheCutterAndKeepsItsChildWhereItStands)
{
    const EntityId wall = MakeWall();
    const EntityId cutter = MakeCutter({ 0, 0, 0 });
    const EntityId frame = Scene.CreateBrush({ 0, 2, 0 }, { 0.1f, 0.1f, 0.1f });
    ASSERT_TRUE(Scene.SetParent(frame, cutter));
    Scene.RefreshDerivedTransforms();
    const Transform3f frameWorld = *Scene.TryGetWorldTransform(frame);
    const double cutArea = Area(wall);
    const BrushRecord authored = *Scene.TryGetBrushRecord(wall);
    const std::vector<Vec3d> shown = SortedVertices(Cook());

    std::unique_ptr<ICommand> apply = MakeApplySubtractCommand(cutter, Scene, Document, Selection);
    ASSERT_NE(apply, nullptr);
    apply->Execute();
    Scene.RefreshDerivedTransforms();
    EXPECT_EQ(CutterCount(), 0u);
    EXPECT_GT(Scene.TryGetBrushRecord(wall)->Mesh.Faces.size(), 6u) << "the doorway is in the record now";
    EXPECT_TRUE(Scene.TryGetBrushRecord(wall)->Modifiers.empty());
    EXPECT_NEAR(Area(wall), cutArea, 1e-4);
    EXPECT_EQ(Scene.GetParent(frame), EntityId{});
    EXPECT_TRUE(Scene.TryGetWorldTransform(frame)->NearlyEquals(frameWorld));
    EXPECT_EQ(SortedVertices(Cook()), shown) << "the level cooks as it showed";

    apply->Undo();
    Scene.RefreshDerivedTransforms();
    EXPECT_EQ(CutterCount(), 1u);
    EXPECT_EQ(Scene.TryGetBrushRecord(wall)->Mesh.Faces.size(), authored.Mesh.Faces.size());
    EXPECT_TRUE(IsCut(wall)) << "the restored cutter cuts again";
    EXPECT_EQ(SortedVertices(Cook()), shown);

    apply->Execute();
    Scene.RefreshDerivedTransforms();
    EXPECT_EQ(CutterCount(), 0u);
    EXPECT_EQ(SortedVertices(Cook()), shown);
}

TEST_F(BrushCutDocumentTest, ApplyDetachesASharedWallAndLeavesItsOtherInstanceWhole)
{
    const EntityId wall = MakeWall();
    const std::array<EntityId, 1> sources{ wall };
    const std::array<Transform3f, 1> placed{ Transform3f::Translation({ 0, 10, 0 }) };
    DuplicateEntitiesCommand duplicate(sources, placed, Scene, Document, Selection, DuplicateBranchPolicy::Subtree,
                                       /*asInstance*/ true);
    duplicate.Execute();
    Scene.RefreshDerivedTransforms();
    const EntityId copy = Selection.GetPrimarySelection().Entity;
    ASSERT_TRUE(Scene.IsBrushInstanced(wall));
    const EntityId cutter = MakeCutter({ 0, 0, 0 });
    ASSERT_TRUE(IsCut(wall));
    ASSERT_FALSE(IsCut(copy));

    std::unique_ptr<ICommand> apply = MakeApplySubtractCommand(cutter, Scene, Document, Selection);
    ASSERT_NE(apply, nullptr);
    apply->Execute();
    EXPECT_FALSE(Scene.IsBrushInstanced(wall));
    EXPECT_GT(Scene.TryGetBrushRecord(wall)->Mesh.Faces.size(), 6u);
    EXPECT_EQ(Scene.TryGetBrushRecord(copy)->Mesh.Faces.size(), 6u) << "the other instance keeps its own wall";

    apply->Undo();
    EXPECT_TRUE(Scene.IsBrushInstanced(wall));
    EXPECT_EQ(Scene.TryGetBrush(wall)->Id, Scene.TryGetBrush(copy)->Id);
}

TEST_F(BrushCutDocumentTest, ApplyingOneCutterLeavesAnotherCuttingTheBakedWall)
{
    const EntityId wall = MakeWall();
    const EntityId left = MakeCutter({ -1.2f, 0, 0 });
    (void)MakeCutter({ 1.2f, 0, 0 });
    const double bothCut = Area(wall);

    // Cutting the baked wall triangulates it another way, so only its shape
    // is compared.
    std::unique_ptr<ICommand> apply = MakeApplySubtractCommand(left, Scene, Document, Selection);
    ASSERT_NE(apply, nullptr);
    apply->Execute();
    Scene.RefreshDerivedTransforms();
    EXPECT_EQ(CutterCount(), 1u);
    EXPECT_NEAR(Area(wall), bothCut, 1e-4) << "the other doorway is still cut, live";
    EXPECT_GT(Scene.TryGetBrushRecord(wall)->Mesh.Faces.size(), 6u) << "one doorway baked";
}

TEST_F(BrushCutDocumentTest, ApplyOnAPassageBakesTheRoomsItOpensAndItselfAndKeepsIt)
{
    const EntityId west = MakeRoom({ 0, 0, 1.5f }, { 4, 4, 3 });
    const EntityId east = MakeRoom({ 6, 0, 1.5f }, { 4, 4, 3 });
    const EntityId passage = MakeRoom({ 3, 0, 1 }, { 2, 1, 2 }, { Subtract() });
    const double westArea = Area(west);
    const double passageArea = Area(passage);
    const std::vector<Vec3d> shown = SortedVertices(Cook());

    std::unique_ptr<ICommand> apply = MakeApplySubtractCommand(passage, Scene, Document, Selection);
    ASSERT_NE(apply, nullptr);
    apply->Execute();
    Scene.RefreshDerivedTransforms();
    EXPECT_FALSE(Scene.IsCutter(passage)) << "an ordinary brush now";
    EXPECT_TRUE(Scene.TryGetBrushRecord(passage)->Modifiers.empty());
    EXPECT_FALSE(Scene.TryGetBrushRecord(west)->Closed) << "the doorway is in the room's record";
    EXPECT_NEAR(Area(west), westArea, 1e-4);
    EXPECT_NEAR(Area(east), westArea, 1e-4);
    EXPECT_NEAR(Area(passage), passageArea, 1e-4);
    EXPECT_EQ(SortedVertices(Cook()), shown) << "the level cooks as it showed";

    apply->Undo();
    Scene.RefreshDerivedTransforms();
    EXPECT_TRUE(Scene.IsCutter(passage));
    EXPECT_TRUE(Scene.TryGetBrushRecord(west)->Closed);
    EXPECT_EQ(SortedVertices(Cook()), shown);
}

TEST_F(BrushCutDocumentTest, ApplyIsRefusedForABrushThatIsNotACutterOrCutsNothing)
{
    const EntityId wall = MakeWall();
    EXPECT_EQ(MakeApplySubtractCommand(wall, Scene, Document, Selection), nullptr);
    const EntityId far = MakeCutter({ 20, 0, 0 });
    EXPECT_EQ(MakeApplySubtractCommand(far, Scene, Document, Selection), nullptr);
}

TEST_F(BrushCutDocumentTest, ACutterUnderAnArrayCutsARowOfHolesAndUnderAMirrorAPair)
{
    // A wall 12 wide; each window 1 x 2.
    const EntityId wall = Scene.CreateBrush({ 0, 0, 0 }, { 6, 0.125f, 1.5f });
    const double whole = Area(wall);

    BrushModifier array;
    ArrayModifier row;
    row.Placement = ArrayPlacement::ConstantOffset;
    row.Count = 3;
    row.Offset = { 3, 0, 0 };
    array.Params = row;
    const EntityId windows = Scene.CreateBrushFromMesh(Transform3f::Translation({ -3, 0, 0 }),
                                                       BrushOps::MakeBox({ 0.5f, 0.5f, 1 }), { array, Subtract() });
    // Each window takes 1 x 2 out of both faces and adds four reveals around it.
    const double window = -2 * 2.0 + 2 * (1 + 2) * 0.25;
    EXPECT_NEAR(Area(wall), whole + 3 * window, 1e-4);
    EXPECT_EQ(Scene.Cuts().TargetsOf(windows), std::vector<EntityId>{ wall });

    BrushModifier mirror;
    MirrorModifier pair;
    pair.Source = MirrorPlaneSource::Custom;
    // Mirrored across x = 1.5 in the cutter's frame: its image stands at world x = 0.
    pair.CustomPlane = Plane::FromNormalAndDistance({ 1, 0, 0 }, -1.5f);
    mirror.Params = pair;
    Scene.SetBrushModifiers(windows, { mirror, Subtract() });
    Scene.RefreshDerivedTransforms();
    EXPECT_NEAR(Area(wall), whole + 2 * window, 1e-4) << "the window and its mirror image";

    std::vector<CookBrushFailure> failures;
    const std::vector<Vec3d> cooked = SortedVertices(Cook(&failures));
    EXPECT_TRUE(failures.empty());
    EXPECT_EQ(cooked, SortedVertices(CollectCookBrushes(Document, nullptr, 45.0f, 0.25f,
                                                        Scene.InteractiveEvaluationPolicy()).Render));
}

TEST_F(BrushCutDocumentTest, UndoingApplyPutsTheCuttersChildBackUnderIt)
{
    (void)MakeWall();
    const EntityId cutter = MakeCutter({ 0, 0, 0.5f });
    const EntityId frame = Scene.CreateBrush({ 0, 2, 0 }, { 0.1f, 0.1f, 0.1f });
    ASSERT_TRUE(Scene.SetParent(frame, cutter));
    Scene.RefreshDerivedTransforms();
    const Transform3f local = *Scene.TryGetLocalTransform(frame);
    const Transform3f world = *Scene.TryGetWorldTransform(frame);

    std::unique_ptr<ICommand> apply = MakeApplySubtractCommand(cutter, Scene, Document, Selection);
    ASSERT_NE(apply, nullptr);
    for (int round = 0; round < 2; ++round)
    {
        apply->Execute();
        Scene.RefreshDerivedTransforms();
        EXPECT_EQ(Scene.GetParent(frame), EntityId{});
        EXPECT_TRUE(Scene.TryGetWorldTransform(frame)->NearlyEquals(world));

        // The cutter comes back under a new id; the child has to find it.
        apply->Undo();
        Scene.RefreshDerivedTransforms();
        EXPECT_TRUE(Scene.IsCutter(Scene.GetParent(frame))) << "round " << round;
        EXPECT_EQ(*Scene.TryGetLocalTransform(frame), local);
        EXPECT_TRUE(Scene.TryGetWorldTransform(frame)->NearlyEquals(world));
    }
}

TEST_F(BrushCutDocumentTest, ApplyDeletesABrushTheCutterRemovesAllOfAndKeepsItsChildren)
{
    // A block inside the cutter, holding a lamp and the cutter itself.
    const EntityId block = Scene.CreateBrush({ 0, 0, 0 }, { 0.2f, 0.2f, 0.2f });
    const EntityId lamp = Scene.CreateBrush({ 0, 3, 0 }, { 0.1f, 0.1f, 0.1f });
    const EntityId cutter = MakeCutter({ 0, 0, 0 });
    const EntityId frame = Scene.CreateBrush({ 0, 2, 0 }, { 0.1f, 0.1f, 0.1f });
    const EntityId group = Scene.CreateBrush({ 5, 5, 5 }, { 0.1f, 0.1f, 0.1f });
    const auto place = [&](EntityId child, EntityId parent) {
        const Transform3f world = *Scene.TryGetWorldTransform(child);
        ASSERT_TRUE(Scene.SetParent(child, parent));
        Scene.SetWorldTransform(child, world);
        Scene.RefreshDerivedTransforms();
    };
    Scene.RefreshDerivedTransforms();
    place(block, group);
    place(lamp, block);
    place(cutter, block);
    place(frame, cutter);
    const std::size_t count = Scene.GetAllEntities().size();
    const Transform3f lampWorld = *Scene.TryGetWorldTransform(lamp);
    const Transform3f frameWorld = *Scene.TryGetWorldTransform(frame);
    const PersistentEntityId blockId = Scene.PersistentIdOf(block);

    std::unique_ptr<ICommand> apply = MakeApplySubtractCommand(cutter, Scene, Document, Selection);
    ASSERT_NE(apply, nullptr);
    for (int round = 0; round < 2; ++round)
    {
        apply->Execute();
        Scene.RefreshDerivedTransforms();
        EXPECT_EQ(Scene.GetAllEntities().size(), count - 2) << "the block and the cutter are gone";
        EXPECT_FALSE(Scene.EntityWithPersistentId(blockId).IsValid());
        EXPECT_EQ(Scene.GetParent(lamp), group);
        EXPECT_EQ(Scene.GetParent(frame), group);
        EXPECT_TRUE(Scene.TryGetWorldTransform(lamp)->NearlyEquals(lampWorld));
        EXPECT_TRUE(Scene.TryGetWorldTransform(frame)->NearlyEquals(frameWorld));

        apply->Undo();
        Scene.RefreshDerivedTransforms();
        EXPECT_EQ(Scene.GetAllEntities().size(), count);
        const EntityId back = Scene.EntityWithPersistentId(blockId);
        ASSERT_TRUE(back.IsValid());
        EXPECT_EQ(Scene.TryGetBrushRecord(back)->Mesh.Faces.size(), 6u);
        EXPECT_EQ(Scene.GetParent(back), group);
        EXPECT_EQ(Scene.GetParent(lamp), back);
        const EntityId cutterBack = Scene.GetParent(frame);
        EXPECT_TRUE(Scene.IsCutter(cutterBack));
        EXPECT_EQ(Scene.GetParent(cutterBack), back);
        EXPECT_TRUE(Scene.TryGetWorldTransform(lamp)->NearlyEquals(lampWorld));
        EXPECT_TRUE(Scene.TryGetWorldTransform(frame)->NearlyEquals(frameWorld));
    }
}

// A passage whose end stops a hair short of the room's wall still lies flush
// against it: the kernel closes the gap, so reaching it must too.
TEST_F(BrushCutDocumentTest, APassageAHairFromARoomOpensItAndCanLeaveAgain)
{
    const EntityId room = MakeRoom({ 0, 0, 0 }, { 4, 4, 4 });
    const auto passageAt = [](float gap) { return Vec3d{ 3.0f + gap, 0, 0 }; }; // the room's wall is at x = 2
    const EntityId passage = MakeRoom(passageAt(5e-5f), { 2, 1, 1 }, { Subtract() });
    Scene.RefreshDerivedTransforms();
    EXPECT_TRUE(IsCut(room)) << "a gap below the snap";
    Move(passage, passageAt(1.0f));
    EXPECT_FALSE(IsCut(room));
    Move(passage, passageAt(5e-5f));
    EXPECT_TRUE(IsCut(room)) << "and back";
}

TEST_F(BrushCutDocumentTest, ACutterMovedBeforeTheFirstRefreshIsCutWhereItIs)
{
    const EntityId wall = MakeWall();
    const EntityId cutter = MakeCutter({ 0, 0, 0 });
    ASSERT_TRUE(IsCut(wall));
    Scene.SetTransform(cutter, Transform3f::Translation({ 50, 0, 0 }));
    ASSERT_EQ(Scene.TryGetWorldTransform(cutter)->Position, (Vec3d{ 50, 0, 0 })) << "the scene reads it as moved";
    EXPECT_FALSE(IsCut(wall));
}

// The cook refuses a brush it cannot cut, so it never says the brush shows
// uncut, nor points at the viewport's own budget.
TEST(BrushCutReport, OnlyThePreviewSpeaksOfThePreview)
{
    for (const SolidBooleanStatus status : { SolidBooleanStatus::NotClosed, SolidBooleanStatus::NoVolume,
                                             SolidBooleanStatus::Rejected, SolidBooleanStatus::OverBudget })
    {
        const BrushCutReport report{ .Status = status, .Cutter = {}, .Cutters = {} };
        EXPECT_EQ(BrushCutReportText(report).find("uncut"), std::string_view::npos);
        EXPECT_EQ(BrushCutReportText(report).find("preview"), std::string_view::npos);
        EXPECT_TRUE(BrushCutPreviewText(report).ends_with("; it shows uncut"));
    }
    EXPECT_NE(BrushCutPreviewText({ .Status = SolidBooleanStatus::OverBudget, .Cutter = {}, .Cutters = {} }).find("editor.brush.preview_cut_budget"),
              std::string::npos);
}
