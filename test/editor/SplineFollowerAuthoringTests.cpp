// A follower set up in the editor: its spline picked from those there are, where it starts shown, and what would keep it
// from moving as it is set to said.

#include "ObjectHandlesFixture.h"

#include <physics/components/Collider.h>
#include <physics/components/RigidBody.h>
#include <spline/Spline.h>
#include <spline/SplineFollower.h>

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace
{
class SplineFollowerAuthoringTest : public ObjectHandlesTest
{
protected:
    void SetUp() override
    {
        ObjectHandlesTest::SetUp();
        Track = Scene().CreateEntity(Vec3d(0, 2, 0));
        SetKnots({ {}, { .Position = Vec3d(0, 0, -10) } });
        Platform = Scene().CreateEntity(Vec3d(5, 0, 0));
        Entities().AddComponent(Platform, Collider{ CollisionShape::MakeBox(Vec3d::One()) });
        Entities().AddComponent(Platform, RigidBody{ .Motion = BodyMotion::Kinematic });
        Entities().AddComponent(Platform, SplineFollower{ .Spline = { {}, IdOf(Track) }, .Distance = 4.0 });
        SelectEntity(Platform);
    }

    ::World& Entities() { return Scene().GetRegistry().Components; }
    PersistentEntityId IdOf(EntityId entity) { return Scene().PersistentIdOf(entity); }
    void SetKnots(const std::vector<SplineKnot>& knots) { SetSpline(Entities(), Track, knots, false); }
    SplineFollower Made() { return *std::as_const(Entities()).TryGet<SplineFollower>(Platform); }

    std::vector<std::string> Problems()
    {
        Workspace.World.Revalidate();
        std::vector<std::string> rules;
        for (const ContentRiskRecord& record : Workspace.World.ValidationRecords())
            if (record.RuleId.starts_with("spline_follower.") && record.SourceId == IdOf(Platform).Value)
                rules.push_back(record.RuleId.substr(std::string_view("spline_follower.").size()));
        return rules;
    }

    EntityId Track;
    EntityId Platform;
};
using Rules = std::vector<std::string>;
} // namespace

TEST_F(SplineFollowerAuthoringTest, OnlyASplineIsOfferedToFollow)
{
    const EntityId other = Scene().CreateEntity(Vec3d::Zero());
    SetSpline(Entities(), other, {}, false);
    const std::string key = "SplineFollower/spline";
    EXPECT_EQ(Inspector.ReferenceChoices(key).size(), 2u);
    EXPECT_EQ(Inspector.CommitEdit(key, PersistentEntityIdToString(IdOf(Platform))), PropertyEditResult::Refused);
    EXPECT_EQ(Made().Spline.Target, IdOf(Track));
    EXPECT_EQ(Inspector.CommitEdit(key, PersistentEntityIdToString(IdOf(other))), PropertyEditResult::Applied);
    EXPECT_EQ(Made().Spline.Target, IdOf(other));
}

TEST_F(SplineFollowerAuthoringTest, WhereItStartsIsShownWhileItIsSelected)
{
    const auto isShown = [&] {
        ViewportAffordanceOutput output;
        Workspace.Affordances->Build(output);
        return std::ranges::any_of(output.Lines, [](const EditorLineSegment& line) {
            return (line.A - Vec3d(5, 0, 0)).Magnitude() < 1e-3f && (line.B - Vec3d(0, 2, -4)).Magnitude() < 1e-3f;
        });
    };
    EXPECT_TRUE(isShown());
    SelectEntity(Track);
    EXPECT_FALSE(isShown());
}

TEST_F(SplineFollowerAuthoringTest, WhatKeepsItFromMovingIsSaid)
{
    EXPECT_EQ(Problems(), Rules{});

    SplineFollower unset = Made();
    unset.Spline = {};
    const SplineFollower set = Made();
    Scene().SetComponent(Platform, unset);
    EXPECT_EQ(Problems(), Rules{ "no_spline" });
    unset.Spline.Target = IdOf(Platform);
    Scene().SetComponent(Platform, unset);
    EXPECT_EQ(Problems(), Rules{ "no_spline" });
    Scene().SetComponent(Platform, set);

    Scene().SetComponent(Platform, RigidBody{ .Motion = BodyMotion::Dynamic });
    EXPECT_EQ(Problems(), Rules{ "not_kinematic" });
    Entities().RemoveComponent<RigidBody>(Platform);
    EXPECT_EQ(Problems(), Rules{ "not_kinematic" });
    Entities().RemoveComponent<Collider>(Platform);
    EXPECT_EQ(Problems(), Rules{}) << "what is not solid carries nothing";

    Scene().SetParent(Track, Platform);
    EXPECT_EQ(Problems(), Rules{ "carries_its_spline" });
}

TEST_F(SplineFollowerAuthoringTest, ASharpCornerMattersOnlyToOneThatFacesAlong)
{
    SetKnots({ {}, { .Position = Vec3d(0, 0, -10) }, { .Position = Vec3d(10, 0, -10) } });
    EXPECT_EQ(Problems(), Rules{});
    SplineFollower along = Made();
    along.Facing = SplineFacing::Along;
    Scene().SetComponent(Platform, along);
    EXPECT_EQ(Problems(), Rules{ "sharp_corner" });
    SetKnots({ {}, { .Position = Vec3d(0, 0, -10) }, { .Position = Vec3d(0, 0, -10), .RollDegrees = 20.0f }, { .Position = Vec3d(10, 0, -10) } });
    EXPECT_EQ(Problems(), Rules{ "sharp_corner" }) << "two points in one place";
    SetKnots({ {},
               { .Position = Vec3d(0, 0, -10), .Arrive = Vec3d(-2, 0, 2), .Leave = Vec3d(2, 0, -2) },
               { .Position = Vec3d(10, 0, -10) } });
    EXPECT_EQ(Problems(), Rules{});
}
