#include "LinkedViewTestScene.h"

#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <render/LinkedViewCamera.h>
#include <render/LinkedViewSelection.h>
#include <world/WorldComponentRegistration.h>
#include <world/relocation/Relocation.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>

#include <gtest/gtest.h>

#include <vector>

using namespace LinkedViewTestScene;

// An eye walks +X a metre a tick into an aperture whose plane it crosses a
// quarter of the way through a tick. The view is chosen from the presented eye,
// so the frames either side of the crossing show the same place.
namespace
{
constexpr StoragePartitionId kRoom{ 3 };
constexpr StoragePartitionId kHall{ 4 };
constexpr float kCrossedAt = 0.25f;

// Facing -X at x = 1.25, where the walk crosses; the far end faces -Z a hundred metres off.
const ApertureFrame kEntry = Aperture(Vec3d{ 1.25f, 0.0f, 0.0f }, 90.0f);
const ApertureFrame kExit = Aperture(Vec3d{ 100.0f, 0.0f, 0.0f }, 0.0f);

CameraRenderData EyeAt(const Transform3f& pose)
{
    CameraRenderData eye = Eye(pose.Position, 0.0f);
    eye.View = pose.ToMat4().AffineInverse();
    eye.ViewProjection = eye.Projection * eye.View;
    eye.ViewFrustum = Frustum::FromViewProjection(eye.ViewProjection);
    return eye;
}

Vec3d ForwardOf(const CameraRenderData& eye)
{
    const Mat4 world = eye.View.AffineInverse();
    return Vec3d(-world[0][2], -world[1][2], -world[2][2]).Normalized();
}

struct CrossingWalk
{
    World Entities;
    StoragePartitionSet Partitions;
    EntityId Walker;

    CrossingWalk()
    {
        ComponentStorageTraits<LocalTransform>::Register(Entities);
        Entities.RegisterComponent<WorldTransformHistory>();
        Entities.RegisterComponent<RelocationSerial>();
        RegisterWorldRelocation(Entities);
        Partitions.Add(StoragePartitionId::Default());
        // Facing +X, toward the entry's front.
        const Transform3f pose = Pose(Vec3d::Zero(), -90.0f);
        Walker = Entities.CreateEntity();
        Entities.AddComponent<LocalTransform>(Walker, LocalTransform{ pose });
        Entities.AddComponent<WorldTransform>(Walker, WorldTransform{ pose });
        Entities.AddComponent<WorldTransformHistory>(Walker, WorldTransformHistory{});

        const Transform3f mapping = ApertureMapping(kEntry, kExit);
        Capture();
        Step(Vec3d(1.0f, 0.0f, 0.0f));
        Capture();
        Step(Vec3d(kCrossedAt, 0.0f, 0.0f));
        EXPECT_EQ(RelocateEntity(Entities, Walker, RigidRelocation{ .Mapping = mapping, .TickFraction = kCrossedAt })
                      .Outcome,
                  RelocationOutcome::Relocated);
        Step(mapping.Rotation.RotateVector(Vec3d(1.0f - kCrossedAt, 0.0f, 0.0f)));
        Capture();
    }

    void Step(const Vec3d& by)
    {
        Entities.TryGet<LocalTransform>(Walker)->Value.Position += by;
        Entities.TryGet<WorldTransform>(Walker)->Value.Position += by;
    }

    void Capture() { CaptureWorldTransformHistory(Entities, Partitions, false); }

    CameraRenderData PresentedEye(double alpha) const { return EyeAt(PresentationPoseOf(Entities, Walker, alpha)); }
};
} // namespace

TEST(LinkedViewCrossing, TheFramesEitherSideOfACrossingShowTheSamePlace)
{
    CrossingWalk walk;
    const std::vector<ResolvedLink> links{ Link(1, kEntry, kExit, kRoom, kHall) };
    StoragePartitionSet visible;
    visible.Add(kRoom);
    visible.Add(kHall);

    // Before the crossing fraction the eye is drawn on the entry side and looks into the entry.
    const CameraRenderData before = walk.PresentedEye(kCrossedAt - 0.01);
    LinkedViewSelection selection;
    selection.Select(links, {}, before, visible, LinkedViewSettings{}, {});
    ASSERT_EQ(selection.Chosen().size(), 1u) << "closer than the near plane, the aperture is still seen";
    EXPECT_EQ(selection.Chosen()[0].Key.Near, DockSide::A);
    EXPECT_TRUE(selection.Chosen()[0].NearVolume) << "a step from the plane, the near volume reaches it";
    const CameraRenderData carried =
        CarryCameraThroughLink(before, selection.Chosen()[0].Mapping, selection.Chosen()[0].Far);

    // After it the eye is drawn past the exit, where the linked view stood a frame before.
    const CameraRenderData after = walk.PresentedEye(kCrossedAt + 0.01);
    EXPECT_LT((after.Position - carried.Position).Magnitude(), 0.03f);
    EXPECT_GT(ForwardOf(after).Dot(ForwardOf(carried)), 0.999f);
    EXPECT_GT(ApertureSignedDistance(kExit, after.Position), 0.0f);

    // And from there it asks for no view back through the entry it came out of.
    selection.Select(links, {}, after, visible, LinkedViewSettings{}, {});
    for (const LinkedViewRequest& request : selection.Requests())
        EXPECT_NE(request.Key.Near, DockSide::A);
}
