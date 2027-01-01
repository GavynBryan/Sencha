// A spline's points, edited by hand in its rows.

#include "WorkspaceFixture.h"

#include "authoring/ComponentPropertySource.h"
#include "authoring/EditorComponentAdapter.h"
#include "document/commands/DeleteEntityCommand.h"
#include "document/commands/DuplicateEntitiesCommand.h"
#include "properties/PropertyMoveVerbs.h"
#include "properties/PropertyTree.h"

#include <spline/Spline.h>

#include <vector>

namespace
{
class SplineEditorTest : public WorkspaceTest
{
protected:
    void SetUp() override
    {
        WorkspaceTest::SetUp();
        Track = Scene().CreateEntity(Vec3d::Zero());
        Entities().AddComponent<Spline>(Track, {});
        SelectEntity(Track);
    }

    ::World& Entities() { return Scene().GetRegistry().Components; }
    std::span<const SplineKnot> Knots() { return SplineKnotsOf(Entities(), Track); }
    void AddPoints(int count)
    {
        for (int i = 0; i < count; ++i)
            ASSERT_EQ(Rows.Act("Spline:points", "add", {}), PropertyEditResult::Applied);
    }

    ComponentPropertySource Rows{ Workspace.World, Workspace.Selection, Commands, Workspace.Affordances->Registry() };
    EntityId Track;
};
} // namespace

TEST_F(SplineEditorTest, APointAddedGoesOnFromTheLastTwo)
{
    AddPoints(2);
    ASSERT_EQ(Rows.CommitEdit("Spline:points.1.position", "3, 1, 0"), PropertyEditResult::Applied);
    AddPoints(1);
    ASSERT_EQ(Knots().size(), 3u);
    EXPECT_EQ(Knots()[2].Position, Vec3d(6.0f, 2.0f, 0.0f));
    Commands.Undo();
    EXPECT_EQ(Knots().size(), 2u);
}

TEST_F(SplineEditorTest, APointsPlaceHandlesAndRollAreSetAndUndone)
{
    AddPoints(2);
    ASSERT_EQ(Rows.CommitEdit("Spline:points.1.arrive", "-1, 0, 0"), PropertyEditResult::Applied);
    ASSERT_EQ(Rows.CommitEdit("Spline:points.1.leave", "1, 0, 0"), PropertyEditResult::Applied);
    ASSERT_EQ(Rows.CommitEdit("Spline:points.1.roll", "-450"), PropertyEditResult::Applied);
    EXPECT_EQ(Knots()[1].Arrive, Vec3d(-1.0f, 0.0f, 0.0f));
    EXPECT_EQ(Knots()[1].Leave, Vec3d(1.0f, 0.0f, 0.0f));
    EXPECT_EQ(Knots()[1].RollDegrees, -450.0f) << "more than a turn is that many turns";
    EXPECT_EQ(Rows.CommitEdit("Spline:points.1.roll", "-450"), PropertyEditResult::Unchanged);
    Commands.Undo();
    EXPECT_EQ(Knots()[1].RollDegrees, 0.0f);
}

TEST_F(SplineEditorTest, WhatIsNoPlaceIsRefusedAndLeavesTheSplineAlone)
{
    AddPoints(1);
    for (const std::string_view text : { "1, 2", "here", "inf, 0, 0", "0, nan, 0", "1e39, 0, 0", "3e38, 0, 0", "" })
        EXPECT_EQ(Rows.CommitEdit("Spline:points.0.position", text), PropertyEditResult::Refused) << text;
    EXPECT_EQ(Rows.CommitEdit("Spline:points.0.roll", "1e39"), PropertyEditResult::Refused);
    EXPECT_EQ(Rows.CommitEdit("Spline:closed", "perhaps"), PropertyEditResult::Refused);
    EXPECT_EQ(Knots()[0], SplineKnot{});
}

TEST_F(SplineEditorTest, PointsMoveAndGo)
{
    AddPoints(3);
    const std::vector<SplineKnot> before(Knots().begin(), Knots().end());
    ASSERT_EQ(Rows.Act("Spline:points.2", kMoveEarlierVerb, {}), PropertyEditResult::Applied);
    EXPECT_EQ(Knots()[1], before[2]);
    EXPECT_EQ(Rows.Act("Spline:points.0", kMoveEarlierVerb, {}), PropertyEditResult::Refused);
    ASSERT_EQ(Rows.Act("Spline:points.0", "remove", {}), PropertyEditResult::Applied);
    ASSERT_EQ(Knots().size(), 2u);
    EXPECT_EQ(Knots()[0], before[2]);
    EXPECT_EQ(Rows.Act("Spline:points.2", "remove", {}), PropertyEditResult::Gone);
}

TEST_F(SplineEditorTest, ClosingItKeepsItsPointsAndItsCurveFollows)
{
    AddPoints(2);
    const double open = SplineCurveOf(Entities(), Track)->Length();
    ASSERT_EQ(Rows.CommitEdit("Spline:closed", "true"), PropertyEditResult::Applied);
    EXPECT_EQ(Knots().size(), 2u);
    EXPECT_NEAR(SplineCurveOf(Entities(), Track)->Length(), 2.0 * open, 1e-4);
    Commands.Undo();
    EXPECT_NEAR(SplineCurveOf(Entities(), Track)->Length(), open, 1e-6);
}

TEST_F(SplineEditorTest, ACopyAndADeletedOneBroughtBackHaveTheSamePoints)
{
    AddPoints(2);
    ASSERT_EQ(Rows.CommitEdit("Spline:points.1.roll", "30"), PropertyEditResult::Applied);
    const std::vector<SplineKnot> drawn(Knots().begin(), Knots().end());
    const PersistentEntityId identity = Scene().PersistentIdOf(Track);
    const auto pointsOf = [&](EntityId entity) {
        const std::span<const SplineKnot> knots = SplineKnotsOf(Entities(), entity);
        return std::vector<SplineKnot>(knots.begin(), knots.end());
    };

    const Transform3f at = Transform3f::Translation(Vec3d(5.0f, 0.0f, 0.0f));
    Commands.Execute(std::make_unique<DuplicateEntitiesCommand>(std::span(&Track, 1), std::span(&at, 1), Scene(),
                                                                Workspace.ActiveDocument(), Workspace.Selection,
                                                                DuplicateBranchPolicy::Subtree));
    const EntityId copy = Workspace.Selection.GetPrimarySelection().Entity;
    ASSERT_NE(copy, Track);
    EXPECT_EQ(pointsOf(copy), drawn);

    Commands.Execute(std::make_unique<DeleteEntityCommand>(Track, Scene(), Workspace.ActiveDocument()));
    EXPECT_EQ(pointsOf(copy), drawn);
    Commands.Undo();
    EXPECT_EQ(pointsOf(Scene().EntityWithPersistentId(identity)), drawn);
    Commands.Undo();
    Commands.Undo();
    EXPECT_EQ(pointsOf(Scene().EntityWithPersistentId(identity))[1].RollDegrees, 0.0f);
    Commands.Redo();
    EXPECT_EQ(pointsOf(Scene().EntityWithPersistentId(identity)), drawn);
}
