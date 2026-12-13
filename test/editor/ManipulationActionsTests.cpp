#include "WorkspaceFixture.h"

#include "actions/ActionCatalog.h"
#include "actions/ActionContext.h"
#include "workspace/ManipulationActions.h"
#include "editmodes/ManipulatorSession.h"

#include <math/Angle.h>
#include <math/Quat.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <vector>

// The Level's manipulation settings are actions that say whether they are in
// effect, so anything listing actions shows the current setting and changes it
// -- and the facts a readout shows follow.
namespace
{
class ManipulationActionsTest : public WorkspaceTest
{
protected:
    void SetUp() override
    {
        WorkspaceTest::SetUp();
        OfferManipulationActions(Catalog, Context, Workspace);
        Layer = Stack.Push(Context, ActionRank::Workspace);
    }

    [[nodiscard]] bool Checked(std::string_view id) const { return Stack.Query(id).Checked; }

    ActionCatalog Catalog;
    ActionContext Context;
    ActionContextStack Stack;
    ActionContextStack::Layer Layer;
};
} // namespace

TEST_F(ManipulationActionsTest, OneOfEachSettingIsCheckedAndChoosingMovesTheCheck)
{
    EXPECT_TRUE(Checked("mode.object"));
    EXPECT_FALSE(Checked("mode.face"));
    ASSERT_TRUE(Stack.Invoke("mode.face"));
    EXPECT_TRUE(Checked("mode.face"));
    EXPECT_FALSE(Checked("mode.object"));

    ASSERT_TRUE(Stack.Invoke("gizmo.space.local"));
    EXPECT_TRUE(Checked("gizmo.space.local"));
    EXPECT_FALSE(Checked("gizmo.space.world"));

    ASSERT_TRUE(Stack.Invoke("grid.size.8"));
    EXPECT_TRUE(Checked("grid.size.8"));
    EXPECT_FALSE(Checked("grid.size.1"));
}

TEST_F(ManipulationActionsTest, TheReadoutFollowsTheSettings)
{
    const bool snapped = Workspace.Grid.SnapEnabled;
    ASSERT_TRUE(Stack.Invoke("snap.toggle"));
    EXPECT_EQ(Checked("snap.toggle"), !snapped);
    ASSERT_TRUE(Stack.Invoke("grid.size.16"));
    ASSERT_TRUE(Stack.Invoke("mode.vertex"));

    const WorkspaceManipulationFacet facet = ManipulationOf(Workspace);
    EXPECT_EQ(facet.Element, "Vertex");
    EXPECT_EQ(facet.Grid, "16");
    EXPECT_EQ(facet.Snap, !snapped);
    EXPECT_FALSE(facet.Mode.empty());
}

TEST_F(ManipulationActionsTest, WhatNeedsASelectionWaitsForOne)
{
    EXPECT_FALSE(Stack.Query("pivot.edit").Enabled);
    EXPECT_FALSE(Stack.Query("origin.center").Enabled);
    SelectEntity(AddBrush(Vec3d{}));
    EXPECT_TRUE(Stack.Query("pivot.edit").Enabled);
    EXPECT_TRUE(Stack.Query("origin.center").Enabled);
}

// "Corner" and "center" mean the brush's own box, so they stay on a brush that
// has been turned, and moving the origin there moves nothing else.
TEST_F(ManipulationActionsTest, OriginToBoundsLandsOnATurnedBrush)
{
    const EntityId brush = AddBrush(Vec3d{ 4, 0, 0 });
    SelectEntity(brush);
    for (const float degrees : { 0.0f, 90.0f, 30.0f })
    {
        Transform3f turned = *Scene().TryGetWorldTransform(brush);
        turned.Rotation = Quatf::FromAxisAngle(Vec3d{ 0, 1, 0 }, ToRadians(degrees));
        Scene().SetWorldTransform(brush, turned);
        const auto corners = [&] {
            std::vector<Vec3d> out;
            for (const BrushVertex& v : Scene().TryGetBrushMesh(brush)->Vertices)
                out.push_back(Scene().TryGetWorldTransform(brush)->TransformPoint(v.Position));
            return out;
        };
        const std::vector<Vec3d> before = corners();
        Vec3d center{};
        for (const Vec3d& c : before)
            center += c * (1.0f / static_cast<float>(before.size()));

        ASSERT_TRUE(Stack.Invoke("origin.corner"));
        const Vec3d corner = Scene().TryGetWorldTransform(brush)->Position;
        EXPECT_TRUE(std::ranges::any_of(before, [&](Vec3d c) { return (c - corner).Magnitude() < 1e-4f; }))
            << degrees << " degrees: the origin is off the brush";

        ASSERT_TRUE(Stack.Invoke("origin.center"));
        EXPECT_LT((Scene().TryGetWorldTransform(brush)->Position - center).Magnitude(), 1e-4f) << degrees;

        const std::vector<Vec3d> after = corners();
        ASSERT_EQ(after.size(), before.size());
        for (std::size_t i = 0; i < before.size(); ++i)
            EXPECT_LT((after[i] - before[i]).Magnitude(), 1e-4f) << degrees << " degrees, corner " << i;
    }
}
