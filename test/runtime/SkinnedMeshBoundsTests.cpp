// A posed mesh's bounds are the boxes of what each joint moves, placed by the posed
// joints: they hold every blended vertex, and follow a limb wherever its pose puts it.

#include "LinkedViewTestScene.h"
#include "PosedCharacterScene.h"

#include <anim/AnimationClipSampling.h>
#include <render/outline/OutlineFrame.h>

#include <gtest/gtest.h>

#include <cmath>
#include <random>

namespace
{
constexpr float kRounding = 1e-4f;

MeshSkinInfluence On(std::uint16_t joint) { return { .Joints = { joint }, .Weights = { 255 } }; }

// A torso, and an arm that hangs beside it at bind.
SkinnedBody TorsoWithArm()
{
    SkinnedBody body;
    body.AddJoint(-1, Vec3d(0.0f, 1.0f, 0.0f));
    body.AddJoint(0, Vec3d(0.0f, 0.4f, 0.0f));
    for (const float side : { -0.2f, 0.2f })
    {
        body.AddVertex(Vec3d(side, side + 1.0f, side), On(0));
        body.AddVertex(Vec3d(side * 0.5f, side + 1.2f, 0.0f), On(1));
    }
    return body;
}

// The arm thrown 3 m to +X of the torso.
std::vector<Transform3f> ArmThrown()
{
    std::vector<Transform3f> pose = TorsoWithArm().BindPose();
    pose[1].Position = Vec3d(3.0f, 0.4f, 0.0f);
    return pose;
}

CameraRenderData Eye() { return LinkedViewTestScene::Eye(Vec3d(0.0f, 1.0f, 0.0f), 0.0f); }

// Ten metres ahead and half a metre past the view's left edge.
constexpr Vec3d kPastTheLeftEdge(-13.5f, 0.0f, -10.0f);

// A chain of joints that turn, stretch and scale, each vertex blended between two or three.
SkinnedBody BlendedChain(std::mt19937& random, std::uint32_t joints)
{
    std::uniform_real_distribution<float> offset(-0.4f, 0.4f);
    SkinnedBody body;
    for (std::uint32_t j = 0; j < joints; ++j)
        body.AddJoint(static_cast<int>(j) - 1, Vec3d(offset(random), 0.3f, offset(random)));
    std::vector<Mat4> bind;
    BuildBindModelTransforms(body.Skeleton, bind);
    for (std::uint32_t j = 0; j < joints; ++j)
        for (int v = 0; v < 6; ++v)
        {
            const auto joint = static_cast<std::uint16_t>(j);
            const auto next = static_cast<std::uint16_t>((j + 1) % joints);
            const auto after = static_cast<std::uint16_t>((j + 2) % joints);
            const Vec3d at = bind[j].TransformPoint(Vec3d(offset(random), offset(random), offset(random)));
            body.AddVertex(at, { .Joints = { joint, next, after }, .Weights = { 130, 85, 40 } });
        }
    return body;
}

std::vector<Transform3f> RandomPose(std::mt19937& random, const SkinnedBody& body)
{
    std::uniform_real_distribution<float> angle(-3.0f, 3.0f);
    std::uniform_real_distribution<float> scale(0.5f, 1.6f);
    std::vector<Transform3f> pose = body.BindPose();
    for (Transform3f& joint : pose)
    {
        joint.Rotation = Quatf::FromPitchYawRoll(angle(random), angle(random), angle(random));
        joint.Position = joint.Position * scale(random);
        joint.Scale = Vec3d(scale(random), scale(random), scale(random));
    }
    return pose;
}
}

TEST(SkinnedMeshBounds, TheTightBoxAndTheReachHoldEveryBlendedVertexBetweenTwoTicks)
{
    std::mt19937 random(7);
    const SkinnedBody body = BlendedChain(random, 9);
    const std::vector<SkinnedJointBox> boxes = body.JointBoxes();
    for (int trial = 0; trial < 24; ++trial)
    {
        AnimPosePool::Slot slot;
        slot.Shape(9, 1);
        slot.Simulated.Advance(RandomPose(random, body), 0);
        slot.Simulated.Advance(RandomPose(random, body), 1);
        const float reach = PosedMeshReach(boxes, body.Skeleton, slot.Drawn());
        for (const float alpha : { 0.0f, 0.3f, 0.5f, 0.8f, 1.0f })
        {
            const std::span<const Mat4> model = slot.PresentedModel(body.Skeleton, alpha);
            const Aabb3d bounds = PosedMeshBounds(boxes, model);
            for (std::size_t v = 0; v < body.Vertices.size(); ++v)
            {
                const Vec3d at = body.Skinned(v, model);
                for (int axis = 0; axis < 3; ++axis)
                {
                    ASSERT_GE(at[axis], bounds.Min[axis] - kRounding) << "trial " << trial << " vertex " << v;
                    ASSERT_LE(at[axis], bounds.Max[axis] + kRounding) << "trial " << trial << " vertex " << v;
                }
                ASSERT_LE(at.Magnitude(), reach + kRounding) << "trial " << trial << " vertex " << v;
            }
        }
    }
}

TEST(SkinnedMeshBounds, AtBindTheTightBoxIsTheRestBox)
{
    const SkinnedBody body = TorsoWithArm();
    std::vector<Mat4> bind;
    BuildBindModelTransforms(body.Skeleton, bind);
    Aabb3d rest = Aabb3d::Empty();
    for (const StaticMeshVertex& vertex : body.Vertices)
        rest.ExpandToInclude(vertex.Position);
    const Aabb3d posed = PosedMeshBounds(body.JointBoxes(), bind);
    for (int axis = 0; axis < 3; ++axis)
    {
        EXPECT_NEAR(posed.Min[axis], rest.Min[axis], kRounding);
        EXPECT_NEAR(posed.Max[axis], rest.Max[axis], kRounding);
    }
}

TEST(SkinnedMeshBounds, OnlyAJointThatMovesAVertexHasABox)
{
    SkinnedBody body = TorsoWithArm();
    body.AddJoint(1, Vec3d(0.0f, 0.5f, 0.0f));
    body.AddVertex(Vec3d(0.0f, 1.0f, 0.0f), { .Joints = { 0, 2 }, .Weights = { 255, 0 } });
    const std::vector<SkinnedJointBox> boxes = body.JointBoxes();
    ASSERT_EQ(boxes.size(), 2u) << "a joint named with no weight moves nothing";
    EXPECT_EQ(boxes[0].Joint, 0u);
    EXPECT_EQ(boxes[1].Joint, 1u);
}

// The largest skeleton a mesh may have: one box a joint, and the last joint still counts.
TEST(SkinnedMeshBounds, TheLargestSkeletonIsBoundedToItsLastJoint)
{
    SkinnedBody body;
    for (std::uint32_t j = 0; j < kMaxSkeletonJoints; ++j)
    {
        body.AddJoint(static_cast<int>(j) - 1, Vec3d(0.0f, 0.01f, 0.0f));
        body.AddVertex(Vec3d(0.0f, 0.01f * static_cast<float>(j + 1), 0.0f), On(static_cast<std::uint16_t>(j)));
    }
    ASSERT_TRUE(ValidateSkeletonData(body.Skeleton));
    const std::vector<SkinnedJointBox> boxes = body.JointBoxes();
    EXPECT_EQ(boxes.size(), kMaxSkeletonJoints);

    std::vector<Transform3f> pose = body.BindPose();
    pose.back().Position = Vec3d(5.0f, 0.0f, 0.0f);
    AnimPosePool::Slot slot;
    slot.Shape(kMaxSkeletonJoints, 1);
    slot.Simulated.Advance(pose, 0);
    EXPECT_NEAR(PosedMeshBounds(boxes, slot.PresentedModel(body.Skeleton, 1.0f)).Max.X, 5.0f, kRounding);
    EXPECT_GE(PosedMeshReach(boxes, body.Skeleton, slot.Drawn()), 5.0f);

    body.AddJoint(static_cast<int>(kMaxSkeletonJoints) - 1, Vec3d::Zero());
    EXPECT_FALSE(ValidateSkeletonData(body.Skeleton)) << "one more never loads, so nothing here meets it";
}

TEST(SkinnedMeshCulling, ALimbPosedOutsideTheRestBoxKeepsTheMeshAtTheEdgeOfTheView)
{
    PosedCharacterScene scene(TorsoWithArm());
    (void)scene.Character(kPastTheLeftEdge, TorsoWithArm().BindPose(), TorsoWithArm().BindPose());
    ASSERT_TRUE(scene.Drawn(Eye()).Opaque().empty()) << "its arm down, all of it is out of view";

    PosedCharacterScene reaching(TorsoWithArm());
    (void)reaching.Character(kPastTheLeftEdge, ArmThrown(), ArmThrown());
    const RenderQueue queue = reaching.Drawn(Eye());
    ASSERT_EQ(queue.Opaque().size(), 1u) << "its arm reaches into view";
    EXPECT_NEAR(queue.Opaque()[0].WorldBounds.Max.X, kPastTheLeftEdge.X + 3.1f, kRounding);
}

TEST(SkinnedMeshCulling, ACharacterWhollyOutOfViewIsCulledHoweverItIsPosed)
{
    PosedCharacterScene scene(TorsoWithArm());
    (void)scene.Character(Vec3d(0.0f, 0.0f, 10.0f), ArmThrown(), ArmThrown());
    (void)scene.Character(kPastTheLeftEdge - Vec3d(4.0f, 0.0f, 0.0f), ArmThrown(), ArmThrown());
    EXPECT_TRUE(scene.Drawn(Eye()).Opaque().empty());
}

// The rest box says where an unposed mesh is; a posed one that has left it is not there.
TEST(SkinnedMeshCulling, AMeshPosedOutOfItsRestBoxIsNotDrawnForWhereThatBoxIs)
{
    std::vector<Transform3f> away = TorsoWithArm().BindPose();
    away[0].Position = Vec3d(-20.0f, 1.0f, 0.0f);
    const Vec3d ahead(0.0f, 0.0f, -10.0f);
    PosedCharacterScene scene(TorsoWithArm());
    (void)scene.Character(ahead, away, away);
    EXPECT_TRUE(scene.Drawn(Eye()).Opaque().empty());
    (void)scene.Character(ahead);
    EXPECT_EQ(scene.Drawn(Eye()).Opaque().size(), 1u) << "one nothing poses stands at bind";
}

TEST(SkinnedMeshCulling, BoundsAreOfThePoseBetweenTheTicksThatIsDrawn)
{
    PosedCharacterScene scene(TorsoWithArm());
    (void)scene.Character(Vec3d(0.0f, 0.0f, -10.0f), TorsoWithArm().BindPose(), ArmThrown());
    const RenderQueue half = scene.Drawn(Eye(), 0.5);
    ASSERT_EQ(half.Opaque().size(), 1u);
    EXPECT_NEAR(half.Opaque()[0].WorldBounds.Max.X, 1.6f, kRounding);
}

TEST(SkinnedMeshCulling, ACharacterScaledUpReachesAsMuchFarther)
{
    PosedCharacterScene scene(TorsoWithArm());
    const Vec3d beyond = kPastTheLeftEdge - Vec3d(4.0f, 0.0f, 0.0f);
    const EntityId giant = scene.Character(beyond, ArmThrown(), ArmThrown());
    ASSERT_TRUE(scene.Drawn(Eye()).Opaque().empty());
    scene.Entities.TryGet<WorldTransform>(giant)->Value.Scale = Vec3d(3.0f, 3.0f, 3.0f);
    EXPECT_EQ(scene.Drawn(Eye()).Opaque().size(), 1u);
}

TEST(SkinnedMeshCulling, ACharacterMirroredAndStretchedOneWayReachesTheOtherWay)
{
    PosedCharacterScene scene(TorsoWithArm());
    const Vec3d beyond(-kPastTheLeftEdge.X + 4.0f, kPastTheLeftEdge.Y, kPastTheLeftEdge.Z);
    const EntityId entity = scene.Character(beyond, ArmThrown(), ArmThrown());
    Transform3f& place = scene.Entities.TryGet<WorldTransform>(entity)->Value;
    place.Scale = Vec3d(3.0f, 1.0f, 1.0f);
    ASSERT_TRUE(scene.Drawn(Eye()).Opaque().empty()) << "the arm points out of the view";
    place.Scale = Vec3d(-3.0f, 1.0f, 1.0f);
    EXPECT_EQ(scene.Drawn(Eye()).Opaque().size(), 1u);
}

// The composite is scissored to the outlined bounds, so they are the culling's own.
TEST(SkinnedMeshCulling, AnOutlineTakesTheBoundsTheMeshIsCulledBy)
{
    PosedCharacterScene scene(TorsoWithArm());
    const EntityId entity = scene.Character(Vec3d(0.0f, 0.0f, -10.0f), ArmThrown(), ArmThrown());
    OutlineFrame outlines;
    outlines.StyleOf[entity] = OutlineStyleId{ 1 };
    const RenderQueue queue = scene.Drawn(Eye(), 1.0, &outlines);
    ASSERT_EQ(queue.Opaque().size(), 1u);
    const std::span<const RenderQueueItem> mask = outlines.QueueFor(entity)->Opaque();
    ASSERT_EQ(mask.size(), 1u);
    EXPECT_EQ(mask[0].WorldBounds, queue.Opaque()[0].WorldBounds);
    EXPECT_NEAR(mask[0].WorldBounds.Max.X, 3.1f, kRounding);
}
