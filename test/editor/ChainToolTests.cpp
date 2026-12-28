// Chains and ropes as a designer makes them: a link prefab in hand, a click or a drag in a side
// view, and then the entities it left, edited like anything placed by hand.

#include "LinkPrefabs.h"
#include "ViewGestureFixture.h"

#include "document/JointAuthoring.h"
#include "document/commands/DeleteEntityCommand.h"
#include "document/EntityChangeSet.h"
#include "document/commands/DuplicateEntitiesCommand.h"
#include "document/placement/ChainBuild.h"
#include "document/placement/PlacementCommand.h"
#include "interaction/InteractionHost.h"
#include "overlay/EditorOverlayState.h"
#include "overlay/PlacementMarks.h"
#include "tools/ToolContext.h"
#include "workspace/BrushManipulationSink.h"

#include <math/Angle.h>
#include <physics/components/PhysicsJoint.h>
#include <world/transform/DerivedTransform.h>
#include <zone/WorldConnectionComponents.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace
{
const CollisionShape kRope = CollisionShape::MakeCapsule(0.03f, 0.1f); // 0.26 m, 0.2 m from end to end of its middle
constexpr float kNear = 1e-3f;

void ExpectNear(const Vec3d& actual, const Vec3d& expected, float within = kNear)
{
    EXPECT_NEAR(actual.X, expected.X, within);
    EXPECT_NEAR(actual.Y, expected.Y, within);
    EXPECT_NEAR(actual.Z, expected.Z, within);
}

// What a document holds of the one chain in a branch, in the order it runs.
struct MadeChain
{
    std::vector<EntityId> Links;  // the bodies
    std::vector<EntityId> Joints; // without the tie
    EntityId Tie{};
};

class ChainToolTest : public ViewGestureTest
{
protected:
    ChainToolTest()
        : ViewGestureTest(ViewportOrientation::Front)
    {
    }

    void SetUp() override
    {
        ViewGestureTest::SetUp();
        Workspace.ActiveDocument().SetContentRoots({ Prefabs.Root });
        Hold(Prefabs.Write("rope", kRope));
        ASSERT_TRUE(Workspace.Interaction.Tools->Activate("chain"));
    }

    ::World& Entities() { return Scene().GetRegistry().Components; }
    EditorDocument& Document() { return Workspace.ActiveDocument(); }
    PersistentEntityId IdOf(EntityId entity) { return Scene().PersistentIdOf(entity); }
    const PhysicsJoint& JointOf(EntityId entity) { return *std::as_const(Entities()).TryGet<PhysicsJoint>(entity); }
    Transform3f PoseOf(EntityId entity) { return ComposeWorldTransform(Entities(), entity); }

    EntityId Solid(const Vec3d& position, std::optional<RigidBody> body)
    {
        const EntityId entity = LinkPrefabs::AddBody(Document(), CollisionShape::MakeBox(Vec3d(0.5f, 0.5f, 0.5f)), body,
                                                     Transform3f::Translation(position));
        Scene().RefreshDerivedTransforms();
        return entity;
    }

    PropertyEditResult Set(std::string_view key, std::string_view value)
    {
        return Workspace.Interaction.Tools->GetActiveTool()->SetParameter(*Workspace.Interaction.Context, key, value);
    }
    std::string Hint() { return Workspace.Interaction.Tools->GetActiveTool()->Hint(*Workspace.Interaction.Context); }

    // A second click within a moment and a few pixels is a double click, so no test clicks one spot twice.
    void Click(const Vec3d& at)
    {
        Move(at);
        Press(at);
        Release(at);
    }
    void Drag(const Vec3d& from, const Vec3d& to)
    {
        Move(from);
        Press(from);
        Move(to);
        Release(to);
    }

    EntityId Selected() { return Workspace.Selection.GetPrimarySelection().Entity; }

    MadeChain ChainUnder(EntityId group)
    {
        MadeChain chain;
        std::vector<EntityId> branch;
        Scene().CollectSubtree(group, branch);
        for (const EntityId entity : branch)
        {
            if (Entities().HasComponent<RigidBody>(entity))
                chain.Links.push_back(entity);
            if (!Entities().HasComponent<PhysicsJoint>(entity))
                continue;
            if (JointOf(entity).Kind == JointKind::Distance)
                chain.Tie = entity;
            else
                chain.Joints.push_back(entity);
        }
        return chain;
    }

    // Joint after joint from `anchor`: each names the link before it and the one after.
    void ExpectJoined(const MadeChain& chain, PersistentEntityId anchor, std::optional<PersistentEntityId> end)
    {
        ASSERT_EQ(chain.Joints.size(), chain.Links.size() + (end ? 1 : 0));
        for (std::size_t index = 0; index < chain.Joints.size(); ++index)
        {
            const PhysicsJoint& joint = JointOf(chain.Joints[index]);
            EXPECT_EQ(joint.A.Target, index == 0 ? anchor : IdOf(chain.Links[index - 1])) << index;
            EXPECT_EQ(joint.B.Target, index < chain.Links.size() ? IdOf(chain.Links[index]) : *end) << index;
            EXPECT_FALSE(joint.EndsCollide) << "neighbours overlap";
        }
    }

    std::size_t CountOf(std::string_view rule)
    {
        Workspace.World.Revalidate();
        return static_cast<std::size_t>(std::ranges::count(Workspace.World.ValidationRecords(), rule, &ContentRiskRecord::RuleId));
    }

    LinkPrefabs Prefabs;
    const Vec3d Hook{ 2.0f, 6.0f, 0.0f };
};
} // namespace

TEST_F(ChainToolTest, AClickHangsAChainStraightDownFromTheWorld)
{
    Click(Hook);
    const EntityId group = Selected();
    ASSERT_TRUE(group.IsValid());
    ExpectNear(PoseOf(group).Position, Hook);
    EXPECT_FALSE(Entities().HasComponent<RigidBody>(group));

    const MadeChain chain = ChainUnder(group);
    // Two metres of 0.26 m links 0.2 m apart: ten, drawn together to fit.
    ASSERT_EQ(chain.Links.size(), 10u);
    ExpectJoined(chain, {}, std::nullopt);
    const float step = (2.0f - 0.26f) / 9.0f;
    for (std::size_t index = 0; index < chain.Links.size(); ++index)
        ExpectNear(PoseOf(chain.Links[index]).Position, Hook - Vec3d::Up() * (0.13f + step * static_cast<float>(index)));
    ExpectNear(PoseOf(chain.Joints.front()).Position, Hook);
    ExpectNear(PoseOf(chain.Joints[1]).Position, Hook - Vec3d::Up() * (0.13f + 0.5f * step));
    EXPECT_EQ(JointOf(chain.Joints[1]).Kind, JointKind::Ball);

    ASSERT_TRUE(chain.Tie.IsValid());
    const PhysicsJoint& tie = JointOf(chain.Tie);
    EXPECT_FALSE(tie.A.Target.IsValid());
    EXPECT_EQ(tie.B.Target, IdOf(chain.Links.back()));
    EXPECT_TRUE(tie.EndsCollide);
    ExpectNear(PoseOf(chain.Tie).Position, Hook);
    ExpectNear(PoseOf(chain.Links.back()).TransformPoint(tie.OffsetB), Hook - Vec3d::Up() * 2.0f);

    EXPECT_EQ(CountOf("physics.joint.not_made"), 0u);
    EXPECT_EQ(CountOf("physics.joint.end_missing"), 0u);
}

TEST_F(ChainToolTest, AChainHangsFromTheBodyItWasPressedOn)
{
    const std::pair<float, std::optional<RigidBody>> beams[] = { { 2.0f, std::nullopt },
                                                                 { -3.0f, RigidBody{ .Motion = BodyMotion::Dynamic } } };
    for (const auto& [x, body] : beams)
    {
        const EntityId beam = Solid(Vec3d(x, 8.0f, 0.0f), body);
        const Vec3d on(x, 8.2f, 0.0f);
        Click(on);
        const MadeChain chain = ChainUnder(Selected());
        ASSERT_FALSE(chain.Links.empty());
        ExpectJoined(chain, IdOf(beam), std::nullopt);
        ASSERT_TRUE(chain.Tie.IsValid());
        const PhysicsJoint& tie = JointOf(chain.Tie);
        EXPECT_EQ(tie.A.Target, IdOf(beam));
        // On the face the view looks at, where the pointer met it: exactly on a body that can move, and
        // on the grid on one that cannot, as on level geometry.
        const Vec3d anchor = PoseOf(Selected()).Position;
        EXPECT_NEAR(anchor.X, on.X, 0.05f);
        EXPECT_NEAR(anchor.Y, body ? on.Y : 8.0f, 0.05f);
        EXPECT_NEAR(std::abs(anchor.Z), 0.5f, kNear);
        ExpectNear(PoseOf(beam).TransformPoint(tie.OffsetA), anchor);
        EXPECT_EQ(CountOf("physics.joint.not_made"), 0u);
        Commands.Undo();
        Scene().DestroyEntity(beam);
    }
}

TEST_F(ChainToolTest, ADragEndingOnAHeavyBodyJoinsItAndTiesItToTheAnchor)
{
    const EntityId weight = Solid(Vec3d(2.0f, 2.0f, 0.0f), RigidBody{ .Mass = 200.0f });
    Drag(Hook, Vec3d(2.0f, 2.3f, 0.0f));
    const EntityId group = Selected();
    const MadeChain chain = ChainUnder(group);
    ASSERT_FALSE(chain.Links.empty());
    ExpectJoined(chain, {}, IdOf(weight));
    ASSERT_TRUE(chain.Tie.IsValid());
    const PhysicsJoint& tie = JointOf(chain.Tie);
    EXPECT_FALSE(tie.A.Target.IsValid());
    EXPECT_EQ(tie.B.Target, IdOf(weight));
    const Vec3d end = PoseOf(chain.Joints.back()).Position;
    EXPECT_NEAR(end.Y, 2.3f, 0.05f);
    ExpectNear(PoseOf(weight).TransformPoint(tie.OffsetB), end);
    // The last link reaches it, and the first starts at the hook.
    const Vec3d along = (end - Hook).Normalized();
    ExpectNear(PoseOf(chain.Links.back()).Position, end - along * 0.13f);
    ExpectNear(PoseOf(chain.Links.front()).Position, Hook + along * 0.13f);
}

TEST_F(ChainToolTest, AChainFromAWeightToTheLevelIsTiedToo)
{
    const EntityId weight = Solid(Vec3d(2.0f, 2.0f, 0.0f), RigidBody{ .Mass = 200.0f });
    (void)AddBrush(Vec3d(2.0f, 7.0f, 0.0f));
    Drag(Vec3d(2.0f, 2.3f, 0.0f), Vec3d(2.0f, 7.0f, 0.0f));
    const MadeChain chain = ChainUnder(Selected());
    ASSERT_FALSE(chain.Links.empty());
    ExpectJoined(chain, IdOf(weight), PersistentEntityId{});
    ASSERT_TRUE(chain.Tie.IsValid());
    const PhysicsJoint& tie = JointOf(chain.Tie);
    EXPECT_EQ(tie.A.Target, IdOf(weight));
    EXPECT_FALSE(tie.B.Target.IsValid());
    ExpectNear(PoseOf(chain.Tie).TransformPoint(tie.OffsetB), PoseOf(chain.Joints.back()).Position);
}

TEST_F(ChainToolTest, WithoutATieThereIsNone)
{
    ASSERT_EQ(Set("tie", "false"), PropertyEditResult::Applied);
    Click(Hook);
    const MadeChain chain = ChainUnder(Selected());
    ASSERT_EQ(chain.Links.size(), 10u);
    EXPECT_FALSE(chain.Tie.IsValid());
    ExpectJoined(chain, {}, std::nullopt);
}

TEST_F(ChainToolTest, BetweenTwoThingsThatCannotMoveItIsTautAndHasNoTie)
{
    const EntityId post = Solid(Vec3d(-4.0f, 6.0f, 0.0f), RigidBody{ .Motion = BodyMotion::Static });
    (void)AddBrush(Vec3d(4.0f, 6.0f, 0.0f));
    Move(Vec3d(-4.0f, 6.0f, 0.0f));
    Press(Vec3d(-4.0f, 6.0f, 0.0f));
    Move(Vec3d(4.0f, 6.0f, 0.0f));
    EXPECT_NE(Hint().find("no tie"), std::string::npos) << Hint();
    Release(Vec3d(4.0f, 6.0f, 0.0f));
    const MadeChain chain = ChainUnder(Selected());
    ASSERT_FALSE(chain.Links.empty());
    ExpectJoined(chain, IdOf(post), PersistentEntityId{}); // a brush is the world
    EXPECT_FALSE(chain.Tie.IsValid());
}

TEST_F(ChainToolTest, AChainEndSnappedAcrossATurnedFaceStaysOnTheFace)
{
    const EntityId post = Solid(Vec3d(-4.0f, 6.0f, 0.0f), RigidBody{ .Motion = BodyMotion::Static });
    Transform3f turned = Transform3f::Translation(Vec3d(-4.0f, 6.0f, 0.0f));
    turned.Rotation = Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(30.0f));
    Scene().SetTransform(post, turned);
    Scene().RefreshDerivedTransforms();
    Drag(Vec3d(-3.85f, 6.1f, 0.0f), Vec3d(2.0f, 3.0f, 0.0f));

    const MadeChain chain = ChainUnder(Selected());
    ASSERT_FALSE(chain.Joints.empty());
    const Vec3d fromMiddle = PoseOf(chain.Joints[0]).Position - turned.Position;
    const float halfThePost = 0.5f;
    EXPECT_NEAR(std::abs(fromMiddle.Dot(turned.Rotation.RotateVector(Vec3d::Backward()))), halfThePost, kNear)
        << "snapping took its end off the face";
}

TEST_F(ChainToolTest, ADragIntoTheOpenLeavesTheEndLoose)
{
    Drag(Hook, Hook + Vec3d(3.0f, 0.0f, 0.0f));
    const MadeChain chain = ChainUnder(Selected());
    ASSERT_EQ(chain.Links.size(), 15u);
    ExpectJoined(chain, {}, std::nullopt);
    for (const EntityId link : chain.Links)
        ExpectNear(PoseOf(link).Rotation.RotateVector(Vec3d::Up()), Vec3d(-1.0f, 0.0f, 0.0f));
    EXPECT_TRUE(chain.Tie.IsValid());
}

TEST_F(ChainToolTest, TheLongestSideOfTheLinkRunsAlongTheChain)
{
    // Turned, moved off its origin and scaled, as an imported mesh may be.
    Transform3f pose(Vec3d(0.3f, 0.1f, 0.0f), Quatf::FromAxisAngle(Vec3d::Up(), 0.5f), Vec3d(2.0f, 2.0f, 2.0f));
    CollisionShape box = CollisionShape::MakeBox(Vec3d(0.1f, 0.02f, 0.03f)); // 0.4 m long once scaled
    box.Center = Vec3d(0.05f, 0.0f, 0.0f);
    Hold(Prefabs.Write("bar", box, RigidBody{}, pose));
    ASSERT_EQ(Set("length", "1.6"), PropertyEditResult::Applied);
    Click(Hook);
    const MadeChain chain = ChainUnder(Selected());
    ASSERT_EQ(chain.Links.size(), 4u) << "flat ends touch";
    ExpectJoined(chain, {}, std::nullopt);
    for (std::size_t index = 0; index < 4; ++index)
    {
        const Transform3f at = PoseOf(chain.Links[index]);
        ExpectNear(at.Rotation.RotateVector(Vec3d::Right()), Vec3d::Up());
        ExpectNear(at.TransformPoint(box.Center), Hook - Vec3d::Up() * (0.2f + 0.4f * static_cast<float>(index)));
    }
    const PhysicsJoint& tie = JointOf(chain.Tie);
    ExpectNear(PoseOf(chain.Links.back()).TransformPoint(tie.OffsetB), Hook - Vec3d::Up() * 1.6f);
}

TEST_F(ChainToolTest, SpacingIsTheLinksOwnUnlessItIsGiven)
{
    Click(Hook);
    const float own = (PoseOf(ChainUnder(Selected()).Links[0]).Position - PoseOf(ChainUnder(Selected()).Links[1]).Position).Magnitude();
    EXPECT_NEAR(own, 0.1933f, kNear);
    Commands.Undo();
    ASSERT_EQ(Set("spacing", "0.15"), PropertyEditResult::Applied);
    Click(Hook - Vec3d::Right() * 4.0f);
    const MadeChain closer = ChainUnder(Selected());
    ASSERT_EQ(closer.Links.size(), 13u);
    EXPECT_NEAR((PoseOf(closer.Links[0]).Position - PoseOf(closer.Links[1]).Position).Magnitude(), 0.145f, kNear);
}

TEST_F(ChainToolTest, LinksTwoApartNeverTouchHoweverTheLengthFallsOut)
{
    ChainLink link{ .Axis = Vec3d::Up(), .Length = 1.0f, .Spacing = 1.0f };
    for (const float spacing : { 0.51f, 0.6f, 0.75f, 1.0f })
        for (float length = 1.0f; length < 8.0f; length += 0.037f)
        {
            const ChainPlan plan = PlanChain(link, { .Spacing = spacing }, {}, { .Point = Vec3d(0.0f, -length, 0.0f) });
            ASSERT_TRUE(plan.Refusal.empty()) << plan.Refusal;
            for (std::size_t index = 0; index + 1 < plan.Links.size(); ++index)
            {
                const float step = (plan.Links[index].Position - plan.Links[index + 1].Position).Magnitude();
                EXPECT_LT(step, 1.0f + kNear) << "a gap, at " << length << " by " << spacing;
                if (plan.Links.size() > 2)
                {
                    EXPECT_GT(2.0f * step, 1.0f) << length << " by " << spacing;
                }
            }
        }
}

TEST_F(ChainToolTest, EveryOtherLinkIsTurnedAQuarterWhenAsked)
{
    ASSERT_EQ(Set("turn_every_other", "true"), PropertyEditResult::Applied);
    Click(Hook);
    const MadeChain chain = ChainUnder(Selected());
    ASSERT_EQ(chain.Links.size(), 10u);
    for (std::size_t index = 0; index < chain.Links.size(); ++index)
    {
        const Vec3d side = PoseOf(chain.Links[index]).Rotation.RotateVector(Vec3d::Right());
        EXPECT_NEAR(std::abs(side.X), index % 2 == 0 ? 1.0f : 0.0f, kNear) << index;
        EXPECT_NEAR(std::abs(side.Z), index % 2 == 0 ? 0.0f : 1.0f, kNear) << index;
    }
}

TEST_F(ChainToolTest, ASwingAndTwistChainLeansAsFarAsItIsTold)
{
    const auto rows = [this] {
        std::set<std::string> keys;
        for (const PropertyNode& row : Workspace.Interaction.Tools->GetActiveTool()->Parameters(*Workspace.Interaction.Context))
            keys.insert(row.Key);
        return keys;
    };
    EXPECT_FALSE(rows().contains("lean"));
    ASSERT_EQ(Set("joint", "Swing and twist"), PropertyEditResult::Applied);
    EXPECT_TRUE(rows().contains("lean"));
    ASSERT_EQ(Set("lean", "20"), PropertyEditResult::Applied);
    Click(Hook);
    const MadeChain chain = ChainUnder(Selected());
    ASSERT_EQ(chain.Joints.size(), 10u);
    for (const EntityId entity : chain.Joints)
    {
        EXPECT_EQ(JointOf(entity).Kind, JointKind::SwingTwist);
        EXPECT_NEAR(JointOf(entity).MaxSwing, ToRadians(20.0f), kNear);
        EXPECT_EQ(JointOf(entity).MaxSwingAcross, JointOf(entity).MaxSwing);
        ExpectNear(PoseOf(entity).Rotation.RotateVector(Vec3d::Up()), Vec3d::Up());
    }
}

TEST_F(ChainToolTest, EveryJointGripsAsHardAsItIsTold)
{
    for (const auto& [kind, at] : { std::pair{ "Ball", Hook }, { "Swing and twist", Hook - Vec3d::Right() * 4.0f } })
    {
        SCOPED_TRACE(kind);
        ASSERT_EQ(Set("joint", kind), PropertyEditResult::Applied);
        ASSERT_EQ(Set("grip", "0.25"), PropertyEditResult::Applied);
        Click(at);
        const MadeChain chain = ChainUnder(Selected());
        ASSERT_EQ(chain.Joints.size(), 10u);
        for (const EntityId entity : chain.Joints)
            EXPECT_FLOAT_EQ(JointOf(entity).Friction, 0.25f);
    }
}

TEST_F(ChainToolTest, WhatCannotBeALinkIsRefusedInPlainWords)
{
    EditorDocument two(Prefabs.Logging);
    LinkPrefabs::AddBody(two, kRope, RigidBody{});
    LinkPrefabs::AddBody(two, kRope, RigidBody{});
    EditorDocument brush(Prefabs.Logging);
    brush.GetScene().GetRegistry().Components.AddComponent(brush.GetScene().CreateBrush({}), RigidBody{});
    EditorDocument empty(Prefabs.Logging);
    (void)empty.GetScene().CreateEntity({});

    const std::size_t before = Scene().GetEntityCount();
    const std::pair<std::string, std::string> refused[] = {
        { Prefabs.Write("still", kRope, std::nullopt), "Dynamic" },
        { Prefabs.Write("moved", kRope, RigidBody{ .Motion = BodyMotion::Kinematic }), "Dynamic" },
        { Prefabs.Save(two, "two"), "2 at its top" },
        { Prefabs.Save(brush, "brush"), "brush" },
        { Prefabs.Save(empty, "empty"), "no collider" },
    };
    Vec3d at = Hook;
    for (const auto& [prefab, why] : refused)
    {
        at = at - Vec3d::Right();
        Hold(prefab);
        Move(at);
        ASSERT_NE(Session().Pending(), nullptr) << prefab;
        EXPECT_NE(Hint().find(why), std::string::npos) << prefab << ": " << Hint();
        EXPECT_EQ(MakePlacementCommand(*Session().Pending(), Document(), Workspace.Selection), nullptr) << prefab;
        Press(at);
        Release(at);
        EXPECT_EQ(Scene().GetEntityCount(), before) << prefab;
        EXPECT_FALSE(Commands.CanUndo()) << prefab;
    }
}

TEST_F(ChainToolTest, ALengthOrASpacingThatCannotBeLaidIsRefused)
{
    const std::pair<std::pair<std::string, std::string>, std::string> refused[] = {
        { { "length", "0.2" }, "shorter than one link" },
        { { "length", "50" }, "more than 200 links" },
        { { "spacing", "0.12" }, "two along" },
    };
    Vec3d at = Hook;
    for (const auto& [setting, why] : refused)
    {
        at = at - Vec3d::Right();
        ASSERT_EQ(Set("length", "2"), PropertyEditResult::Applied);
        ASSERT_EQ(Set(setting.first, setting.second), PropertyEditResult::Applied);
        Click(at);
        Move(at);
        EXPECT_NE(Hint().find(why), std::string::npos) << Hint();
        EXPECT_FALSE(Commands.CanUndo());
    }
    const EntityId crate = Solid(Vec3d(2.0f, 2.0f, 0.0f), RigidBody{});
    Set("spacing", "0");
    Drag(Vec3d(1.6f, 2.0f, 0.0f), Vec3d(2.4f, 2.0f, 0.0f));
    EXPECT_FALSE(Commands.CanUndo()) << "a chain from a thing to itself";
    EXPECT_TRUE(Scene().HasEntity(crate));
}

TEST_F(ChainToolTest, AnEndTooFarToCountLinksToIsRefusedAsFarAsAnyOther)
{
    const ChainLinkReading link = ReadChainLink("asset://props/rope.sscene", Document());
    ASSERT_TRUE(link.Refusal.empty()) << link.Refusal;
    const float huge = std::numeric_limits<float>::max();
    const float nan = std::numeric_limits<float>::quiet_NaN();
    for (const Vec3d& far : { Hook - Vec3d::Up() * 1e30f, Hook - Vec3d::Up() * huge, Vec3d(nan, nan, nan) })
    {
        const ChainPlan plan = PlanChain(link.Link, ChainSettings{}, { .Point = Hook, .IsHeld = true }, { .Point = far });
        EXPECT_FALSE(plan.Refusal.empty());
        EXPECT_TRUE(plan.Links.empty());
    }
}

TEST_F(ChainToolTest, AChainWhoseLinkBodyThePlacementNeverRecordedIsRefusedAndLeavesNothing)
{
    const std::string rope = "asset://props/rope.sscene";
    const ChainLinkReading link = ReadChainLink(rope, Document());
    ASSERT_TRUE(link.Refusal.empty()) << link.Refusal;
    ChainPlan plan = PlanChain(link.Link, ChainSettings{}, { .Point = Hook, .IsHeld = true },
                               { .Point = Hook - Vec3d::Up() * 2.0f });
    ASSERT_TRUE(plan.Refusal.empty());
    plan.Link.Body = SceneElementPath{ { 0x5eed5eedull } };

    const std::string before = Document().ToSceneText();
    const std::size_t entities = Scene().GetAllEntities().size();
    EntityChangeRecorder recorder(Document());
    EXPECT_TRUE(BuildChain(rope, plan, Document(), recorder).empty());
    EXPECT_TRUE(recorder.Finish().Empty()) << "nothing for an undo to take away or bring back";
    EXPECT_EQ(Document().ToSceneText(), before);
    EXPECT_EQ(Scene().GetAllEntities().size(), entities);
}

TEST_F(ChainToolTest, OneUndoTakesAllOfItAndARedoBringsTheSameBack)
{
    const EntityId weight = Solid(Vec3d(2.0f, 2.0f, 0.0f), RigidBody{ .Mass = 200.0f });
    SelectEntity(weight);
    const std::string before = Document().ToSceneText();
    Drag(Hook, Vec3d(2.0f, 2.3f, 0.0f));
    const PersistentEntityId group = IdOf(Selected());
    const std::string made = Document().ToSceneText();
    ASSERT_NE(made, before);

    Commands.Undo();
    EXPECT_EQ(Document().ToSceneText(), before);
    EXPECT_FALSE(Commands.CanUndo());
    EXPECT_EQ(Selected(), weight);

    Commands.Redo();
    EXPECT_EQ(Document().ToSceneText(), made);
    EXPECT_EQ(IdOf(Selected()), group);
    const MadeChain again = ChainUnder(Selected());
    ASSERT_FALSE(again.Links.empty()) << "a redone link is under its chain";
    ExpectJoined(again, {}, IdOf(weight));
    Commands.Undo();
    EXPECT_EQ(Document().ToSceneText(), before);
}

TEST_F(ChainToolTest, MovingTheChainMovesAllOfItAndItStaysJoined)
{
    Click(Hook);
    const EntityId group = Selected();
    const MadeChain before = ChainUnder(group);
    std::vector<Vec3d> links;
    for (const EntityId link : before.Links)
        links.push_back(PoseOf(link).Position);
    const Vec3d by(3.0f, 1.0f, -2.0f);
    const Vec3d hook = PoseOf(group).Position;
    const TransformEdit move{ group, *Scene().TryGetLocalTransform(group), Transform3f::Translation(hook + by) };
    Workspace.Interaction.Sink->CommitTransforms({ move });

    const MadeChain after = ChainUnder(group);
    ExpectJoined(after, {}, std::nullopt);
    for (std::size_t index = 0; index < links.size(); ++index)
        ExpectNear(PoseOf(after.Links[index]).Position, links[index] + by);
    ExpectNear(PoseOf(after.Joints.front()).Position, hook + by);
    EXPECT_EQ(CountOf("physics.joint.not_made"), 0u);
}

TEST_F(ChainToolTest, ACopyOfTheChainIsJoinedToItselfAndNotToTheFirst)
{
    const EntityId weight = Solid(Vec3d(2.0f, 2.0f, 0.0f), RigidBody{ .Mass = 200.0f });
    Drag(Hook, Vec3d(2.0f, 2.3f, 0.0f));
    const EntityId group = Selected();
    const MadeChain first = ChainUnder(group);
    const Transform3f at = Transform3f::Translation(Vec3d(-4.0f, 6.0f, 0.0f));
    Commands.Execute(std::make_unique<DuplicateEntitiesCommand>(std::span(&group, 1), std::span(&at, 1), Scene(), Document(),
                                                                Workspace.Selection, DuplicateBranchPolicy::Subtree));
    const EntityId copy = Selected();
    ASSERT_NE(copy, group);
    const MadeChain second = ChainUnder(copy);
    ASSERT_EQ(second.Links.size(), first.Links.size());
    for (const EntityId link : second.Links)
        EXPECT_EQ(std::ranges::find(first.Links, link), first.Links.end());
    // The weight was not copied, so the copy holds the same one.
    ExpectJoined(second, {}, IdOf(weight));
    ExpectJoined(ChainUnder(group), {}, IdOf(weight));
    EXPECT_EQ(JointOf(second.Tie).B.Target, IdOf(weight));

    Commands.Undo();
    Commands.Redo();
    ExpectJoined(ChainUnder(Selected()), {}, IdOf(weight));
}

TEST_F(ChainToolTest, AChainCopiedWithItsWeightHoldsTheCopiedWeight)
{
    const EntityId weight = Solid(Vec3d(2.0f, 2.0f, 0.0f), RigidBody{ .Mass = 200.0f });
    Drag(Hook, Vec3d(2.0f, 2.3f, 0.0f));
    const EntityId sources[] = { Selected(), weight };
    const Transform3f at[] = { Transform3f::Translation(Vec3d(-4.0f, 6.0f, 0.0f)),
                               Transform3f::Translation(Vec3d(-4.0f, 2.0f, 0.0f)) };
    Commands.Execute(std::make_unique<DuplicateEntitiesCommand>(sources, at, Scene(), Document(), Workspace.Selection,
                                                                DuplicateBranchPolicy::Subtree));
    EntityId chain{};
    EntityId copied{};
    for (const SelectableRef& ref : Workspace.Selection.GetSelection())
        (Entities().HasComponent<RigidBody>(ref.Entity) ? copied : chain) = ref.Entity;
    ASSERT_TRUE(chain.IsValid() && copied.IsValid());
    ASSERT_NE(copied, weight);
    ExpectJoined(ChainUnder(chain), {}, IdOf(copied));
    EXPECT_EQ(JointOf(ChainUnder(chain).Tie).B.Target, IdOf(copied));
}

TEST_F(ChainToolTest, DeletingTheChainTakesAllOfItAndAnUndoBringsItBackJoined)
{
    const EntityId weight = Solid(Vec3d(2.0f, 2.0f, 0.0f), RigidBody{ .Mass = 200.0f });
    const std::size_t before = Scene().GetEntityCount();
    Drag(Hook, Vec3d(2.0f, 2.3f, 0.0f));
    const EntityId group = Selected();
    const PersistentEntityId id = IdOf(group);
    const std::size_t links = ChainUnder(group).Links.size();
    Commands.Execute(MakeDeleteEntitiesCommand(std::span(&group, 1), Scene(), Document(), Workspace.Selection));
    EXPECT_EQ(Scene().GetEntityCount(), before);
    Commands.Undo();
    const MadeChain back = ChainUnder(Scene().EntityWithPersistentId(id));
    ASSERT_EQ(back.Links.size(), links);
    ExpectJoined(back, {}, IdOf(weight));
    EXPECT_EQ(CountOf("physics.joint.end_missing"), 0u);
}

TEST_F(ChainToolTest, ASavedChainOpensTheSame)
{
    Click(Hook);
    const PersistentEntityId group = IdOf(Selected());
    const std::string path = (Prefabs.Root / "level.sscene").generic_string();
    ASSERT_TRUE(Document().SaveAs(path));

    EditorDocument opened(Logging);
    opened.SetContentRoots({ Prefabs.Root });
    std::string error;
    ASSERT_TRUE(opened.Load(path, &error)) << error;
    EXPECT_EQ(opened.ToSceneText(), Document().ToSceneText());
    const EditorScene& scene = opened.GetScene();
    std::vector<EntityId> branch;
    scene.CollectSubtree(scene.EntityWithPersistentId(group), branch);
    const ::World& world = opened.GetRegistry().Components;
    std::size_t links = 0;
    std::size_t named = 0;
    for (const EntityId entity : branch)
    {
        links += world.HasComponent<RigidBody>(entity) ? 1 : 0;
        if (const PhysicsJoint* joint = world.TryGet<PhysicsJoint>(entity); joint != nullptr && joint->B.Target.IsValid())
            named += world.HasComponent<RigidBody>(scene.EntityWithPersistentId(joint->B.Target)) ? 1 : 0;
    }
    EXPECT_EQ(links, 10u);
    EXPECT_EQ(named, 11u);
}

TEST_F(ChainToolTest, TheLinksFollowTheirPrefab)
{
    Click(Hook);
    const EntityId group = Selected();
    const PersistentEntityId id = IdOf(group);
    EditorDocument prefab(Prefabs.Logging);
    ASSERT_TRUE(prefab.Load((Prefabs.Root / "props/rope.sscene").generic_string()));
    prefab.GetScene().SetComponent(prefab.GetScene().GetAllEntities().front(), RigidBody{ .Mass = 7.0f });
    const std::string changed[] = { Prefabs.Save(prefab, "rope") };
    ASSERT_TRUE(Document().ReloadDependentSources(changed));
    const MadeChain chain = ChainUnder(Scene().EntityWithPersistentId(id));
    ASSERT_EQ(chain.Links.size(), 10u);
    for (const EntityId link : chain.Links)
        EXPECT_EQ(std::as_const(Entities()).TryGet<RigidBody>(link)->Mass, 7.0f);
    ExpectJoined(chain, {}, std::nullopt);
}

TEST_F(ChainToolTest, APortalAcrossTheChainIsSaid)
{
    Click(Hook);
    EXPECT_EQ(CountOf("physics.joint.through_portal"), 0u);
    const EntityId portal = Scene().CreateEntity(Transform3f(Hook - Vec3d::Up() * 1.0f,
                                                             Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(90.0f)),
                                                             Vec3d::One()),
                                                 "Portal");
    Entities().AddComponent(portal, LinkAperture{});
    Scene().RefreshDerivedTransforms();
    EXPECT_EQ(CountOf("physics.joint.through_portal"), 2u) << "the joint or link it cuts, and the tie";
    Move(Vec3d(-9.0f, 6.0f, 0.0f));
    Workspace.Interaction.Tools->GetActiveTool()->OnHoverEnd(*Workspace.Interaction.Context);
    EXPECT_NE(Hint().find("portal"), std::string::npos);
}

TEST_F(ChainToolTest, TheViewsShowTheLineEachJointAndTheNumberOfLinks)
{
    Move(Hook);
    ASSERT_NE(Session().Pending(), nullptr);
    EditorOverlayState& overlay = Workspace.Interaction.Overlay;
    overlay.Labels.clear();
    AppendPlacementMarks(Session(), 1.0f, overlay);
    const std::vector<WorldSegmentRequest>& strokes = overlay.Placement.Strokes;
    ASSERT_EQ(strokes.size(), 1u + 2u * 10u);
    ExpectNear(strokes.front().From, Hook);
    ExpectNear(strokes.front().To, Hook - Vec3d::Up() * 2.0f);
    for (std::size_t joint = 0; joint < 10; ++joint)
        ExpectNear((strokes[1 + 2 * joint].From + strokes[1 + 2 * joint].To) * 0.5f, Session().Pending()->Chain->Joints[joint]);
    ASSERT_EQ(overlay.Labels.size(), 1u);
    EXPECT_EQ(overlay.Labels.front().Text, "10 links");
    EXPECT_NE(Hint().find("10 links, 2.00 m"), std::string::npos) << Hint();
    // The ghost stands where the first link will.
    ExpectNear(Session().Pending()->Placement.Position, Hook - Vec3d::Up() * 0.13f);
}

TEST_F(ChainToolTest, OnlyTheHintSpeaksOfAChainPastTheMeasuredLength)
{
    const auto lengthOf = [](int links) { return std::format("{:.3f}", 0.26f + 0.2f * static_cast<float>(links - 1)); };
    Set("length", lengthOf(kMostSteadyLinks));
    Move(Hook);
    EXPECT_EQ(Hint().find("Past"), std::string::npos) << Hint();
    Set("length", lengthOf(kMostSteadyLinks + 1));
    EXPECT_NE(Hint().find("Past"), std::string::npos) << Hint();
    Click(Hook);
    EXPECT_EQ(ChainUnder(Selected()).Links.size(), static_cast<std::size_t>(kMostSteadyLinks + 1));
}

TEST_F(ChainToolTest, ThePrefabIsReadAgainWhenAimingStarts)
{
    Click(Hook);
    Commands.Undo();
    ASSERT_EQ(Session().Phase(), PlacementPhase::Idle);
    (void)Prefabs.Write("rope", CollisionShape::MakeCapsule(0.03f, 0.2f));
    Move(Hook - Vec3d::Right());
    ASSERT_TRUE(Session().Pending()->Chain);
    EXPECT_NEAR(Session().Pending()->Chain->Link.Length, 0.46f, kNear);
}

TEST_F(ChainToolTest, EscapeInADragMakesNothing)
{
    Move(Hook);
    Press(Hook);
    Move(Hook + Vec3d(3.0f, 0.0f, 0.0f));
    ASSERT_TRUE(Workspace.Interaction.Interactions.IsActive());
    Escape();
    Release(Hook);
    EXPECT_FALSE(Commands.CanUndo());
    EXPECT_FALSE(Selected().IsValid());
}

TEST_F(ChainToolTest, EverythingThatIsPlacedLandsOnABodyButNotOnASensor)
{
    ASSERT_TRUE(Workspace.Interaction.Tools->Activate("place"));
    const Vec3d on(-3.7f, 3.2f, 0.0f);
    const EntityId crate = Solid(Vec3d(-4.0f, 3.0f, 0.0f), RigidBody{});
    Move(on);
    ASSERT_NE(Session().Pending(), nullptr);
    const Vec3d landed = Session().Pending()->Site.Point;
    EXPECT_NEAR(landed.X, on.X, 0.05f) << "what can move is on no lattice";
    EXPECT_NEAR(landed.Y, on.Y, 0.05f);
    EXPECT_NEAR(std::abs(landed.Z), 0.5f, kNear);

    for (const auto& pass : { std::pair("sensor", +[](EditorScene& scene, EntityId entity) {
                                  scene.GetRegistry().Components.TryGet<Collider>(entity)->IsTrigger = true; }),
                              std::pair("hidden", +[](EditorScene& scene, EntityId entity) {
                                  scene.GetRegistry().Components.TryGet<Collider>(entity)->IsTrigger = false;
                                  scene.SetEntityVisible(entity, false); }),
                              std::pair("locked", +[](EditorScene& scene, EntityId entity) {
                                  scene.SetEntityVisible(entity, true);
                                  scene.SetEntityLocked(entity, true); }) })
    {
        pass.second(Scene(), crate);
        Move(on);
        EXPECT_NEAR(Session().Pending()->Site.Point.Z, 0.0f, kNear) << pass.first;
    }
}

TEST_F(ChainToolTest, WhatCannotMoveIsLandedOnTheGridAsALevelIsAndWhatCanIsNot)
{
    ASSERT_TRUE(Workspace.Interaction.Tools->Activate("place"));
    const Vec3d on(-3.7f, 3.2f, 0.0f);
    const struct
    {
        const char* Name;
        std::optional<RigidBody> Body;
        bool OnGrid;
    } cases[] = {
        { "no body", std::nullopt, true },
        { "static", RigidBody{ .Motion = BodyMotion::Static }, true },
        { "kinematic", RigidBody{ .Motion = BodyMotion::Kinematic }, true },
        { "dynamic", RigidBody{ .Motion = BodyMotion::Dynamic }, false },
    };
    for (const auto& landing : cases)
    {
        const EntityId crate = Solid(Vec3d(-4.0f, 3.0f, 0.0f), landing.Body);
        Move(on);
        ASSERT_NE(Session().Pending(), nullptr) << landing.Name;
        const Vec3d landed = Session().Pending()->Site.Point;
        EXPECT_NEAR(landed.X, landing.OnGrid ? -4.0f : on.X, 0.05f) << landing.Name;
        EXPECT_NEAR(landed.Y, landing.OnGrid ? 3.0f : on.Y, 0.05f) << landing.Name;
        EXPECT_NEAR(std::abs(landed.Z), 0.5f, kNear) << landing.Name << ": on its face either way";
        Scene().DestroyEntity(crate);
    }
}

TEST_F(ChainToolTest, ABodyBeyondWhatABrushIsSeenAtIsNotLandedOn)
{
    ASSERT_TRUE(Workspace.Interaction.Tools->Activate("place"));
    (void)Solid(Vec3d(-4.0f, 3.0f, -2.0e6f), RigidBody{});
    Move(Vec3d(-4.0f, 3.0f, 0.0f));
    ASSERT_NE(Session().Pending(), nullptr);
    EXPECT_NEAR(Session().Pending()->Site.Point.Z, 0.0f, kNear);
}
