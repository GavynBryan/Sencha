// The side of a link a camera is drawn on, decided from the presented eye: an eye
// moved through an aperture its camera has not crossed is drawn from where the link
// carries it.

#include "../support/LinkedZonesFixture.h"

#include <camera/CameraBob.h>
#include <camera/CameraBobState.h>
#include <camera/CameraSubject.h>
#include <camera/PresentedFrame.h>
#include <camera/PresentedView.h>
#include <components/CameraComponent.h>
#include <components/StrideCycle.h>
#include <ecs/World.h>
#include <render/LinkedViewSelection.h>
#include <render/extract/Camera.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/PresentationPose.h>

#include <gtest/gtest.h>

using namespace linked_zones;

namespace
{
constexpr ZoneId kRoom{ 0x81 };
constexpr ZoneId kHall{ 0x82 };
constexpr PersistentEntityId kRoomAperture{ 0x10 };
constexpr PersistentEntityId kHallAperture{ 0x20 };
constexpr LinkId kDoor{ 0xd1 };
constexpr double kTick = 1.0 / 60.0;

// Stride positions at which the bob sways the view fully to the camera's right and left.
constexpr float kSwayRight = 0.25f;
constexpr float kSwayLeft = 0.75f;

bool Near(const Vec3d& a, const Vec3d& b, float tolerance = 1e-4f)
{
    return (a - b).Magnitude() < tolerance;
}

// The room's aperture at the origin faces -Z; the hall's faces -X forty metres east.
// A camera bobbing at full strength, whose subject strides.
struct BobbingEye
{
    explicit BobbingEye(std::uint32_t directions = DockDirectionBoth, bool linked = true)
    {
        Zones.Import(kRoom, ZoneWith({ { kRoomAperture, At(Vec3d(0.0f, 1.0f, 0.0f)) } }));
        Zones.Import(kHall, ZoneWith({ { kHallAperture, At(Vec3d(40.0f, 1.0f, 0.0f), 90.0f) } }));
        if (linked)
            Zones.Author({ Link(kDoor, kRoom, kRoomAperture, kHall, kHallAperture, directions) });
        Zones.Resolve();

        World& world = Zones.Entities();
        Pawn = world.CreateEntity();
        world.AddComponent(Pawn, StrideCycle{});
        Camera = world.CreateEntity();
        world.AddComponent(Camera, CameraComponent{});
        world.AddComponent(Camera, CameraBob{});
        world.AddComponent(Camera, LocalTransform{});
        world.AddComponent(Camera, WorldTransform{});
        SetCameraSubject(world, Camera, Pawn);
        if (!world.HasResource<CameraBobState>())
            world.AddResource<CameraBobState>();
    }

    void Sway(float stridePosition)
    {
        const float speed = CameraBob{}.FullSpeed;
        *Zones.Entities().TryGet<StrideCycle>(Pawn) = { .Position = stridePosition,
                                                        .PreviousPosition = stridePosition,
                                                        .GroundSpeed = speed,
                                                        .PreviousGroundSpeed = speed };
        Zones.Entities().GetResource<CameraBobState>().Update(Zones.Entities(), Camera,
                                                              { .Tick = 1, .Alpha = 0.0, .TickSeconds = kTick });
    }

    CameraViewOffset Offset() { return Zones.Entities().GetResource<CameraBobState>().OffsetFor(Camera); }

    PresentedView ViewFrom(const Transform3f& placed)
    {
        return PresentCameraView(Zones.Entities(), Camera, *Zones.Entities().TryGet<CameraComponent>(Camera), 1.0f, placed,
                                 PresentationRootOf(Zones.Entities(), Camera), placed.Position);
    }

    const ResolvedLink& Door() { return Zones.Links().Active()[0]; }

    LinkedZones Zones;
    EntityId Pawn;
    EntityId Camera;
};

// Facing +X along the room aperture's plane, so the camera's right is +Z, behind it.
Transform3f AlongThePlane(float x, float z)
{
    return At(Vec3d(x, 1.5f, z), -90.0f);
}
} // namespace

TEST(PresentedViewThroughLink, AnEyeSwayedThroughTheRectangleIsDrawnFromWhereTheLinkCarriesIt)
{
    BobbingEye eye;
    ASSERT_EQ(eye.Zones.Links().Active().size(), 1u);
    eye.Sway(kSwayRight);
    ASSERT_NEAR(eye.Offset().Translation.X, CameraBob{}.Sway, 1e-6f);

    // The camera half a centimetre in front of the plane; the sway puts its eye 0.7 cm behind.
    const Transform3f placed = AlongThePlane(0.0f, -0.005f);
    const Transform3f swayed = ApplyCameraViewOffset(placed, eye.Offset());
    ASSERT_EQ(ClassifyApertureSide(eye.Door().FrameA, swayed.Position), ApertureSide::Back);

    const PresentedView view = eye.ViewFrom(placed);
    const Transform3f carried = eye.Door().AToB * swayed;
    EXPECT_TRUE(Near(view.Pose.Position, carried.Position));
    EXPECT_TRUE(view.Pose.Rotation.NearlyEquals(carried.Rotation, 1e-5f));
    EXPECT_GT(ApertureSignedDistance(eye.Door().FrameB, view.Pose.Position), 0.0f) << "in front of the hall's end";
    EXPECT_TRUE(Near((placed * view.Offset).Position, view.Pose.Position, 1e-3f))
        << "what the camera holds is carried with the view";
    EXPECT_EQ(view.CarriedThrough, eye.Door().Id);
    EXPECT_EQ(view.CarriedOutOf, DockSide::B) << "the end it now stands before";
}

TEST(PresentedViewThroughLink, AnEyeBehindThePlaneBesideTheRectangleIsNotCarried)
{
    BobbingEye eye;
    eye.Sway(kSwayRight);
    // Half a metre past the rectangle's right edge.
    const Transform3f placed = AlongThePlane(1.5f, -0.005f);
    const Transform3f swayed = ApplyCameraViewOffset(placed, eye.Offset());
    ASSERT_EQ(ClassifyApertureSide(eye.Door().FrameA, swayed.Position), ApertureSide::Back);
    EXPECT_EQ(eye.ViewFrom(placed).Pose, swayed);
}

TEST(PresentedViewThroughLink, AnEndThatShowsNoWayThroughDoesNotCarryTheEye)
{
    BobbingEye eye(DockDirectionBToA);
    eye.Sway(kSwayRight);
    const Transform3f placed = AlongThePlane(0.0f, -0.005f);
    EXPECT_EQ(eye.ViewFrom(placed).Pose, ApplyCameraViewOffset(placed, eye.Offset()))
        << "drawn flat from in front, so the eye stays inside the flat surface";
}

TEST(PresentedViewThroughLink, TheBobSwayingAcrossThePlaneSwitchesTheSideTheFrameIsDrawnOn)
{
    BobbingEye eye;
    World& world = eye.Zones.Entities();
    const Transform3f placed = AlongThePlane(0.0f, -0.005f);
    world.TryGet<LocalTransform>(eye.Camera)->Value = placed;
    world.TryGet<WorldTransform>(eye.Camera)->Value = placed;
    const PresentationTime presentation{ .Alpha = 0.0, .FrameIndex = 1 };

    eye.Sway(kSwayLeft);
    const PresentedFrame inFront = ResolvePresentedFrame(world, eye.Camera, RenderExtent{ 1280, 720 }, presentation);
    ASSERT_TRUE(inFront.Valid);
    EXPECT_EQ(ClassifyApertureSide(eye.Door().FrameA, inFront.View.Pose.Position), ApertureSide::Front);
    EXPECT_LT(inFront.View.Pose.Position.X, 1.0f) << "swayed to the left, the eye is still on the room's side";

    eye.Sway(kSwayRight);
    const PresentedFrame through = ResolvePresentedFrame(world, eye.Camera, RenderExtent{ 1280, 720 }, presentation);
    ASSERT_TRUE(through.Valid);
    EXPECT_GT(ApertureSignedDistance(eye.Door().FrameB, through.View.Pose.Position), 0.0f);
    EXPECT_GT(through.View.Pose.Position.X, 30.0f) << "swayed to the right, it is drawn in the hall";

    // The camera every reader builds from the frame is the carried one, so the view
    // chosen from it is not the one back into the aperture the eye passed.
    CameraRenderData drawn;
    ASSERT_TRUE(CameraRenderDataSystem::Build(through, world, drawn));
    EXPECT_TRUE(Near(drawn.Position, through.View.Pose.Position));
    LinkedViewSelection selection;
    selection.Select(eye.Zones.Links().Active(), {}, drawn, LinkedViewSettings{}, {});
    for (const LinkedViewRequest& request : selection.Requests())
        EXPECT_NE(request.Key.Near, DockSide::A);
}

// The rig decides the side: an eye the rig holds ahead of itself is through the
// aperture before the body that crosses it, with no presented effect at all.
TEST(PresentedViewThroughLink, AnEyeHeldAheadOfItsBodyThroughTheRectangleIsCarried)
{
    BobbingEye eye;
    World& world = eye.Zones.Entities();
    // The body ten centimetres in front of the room's aperture, facing into it (+Z).
    const Transform3f body = At(Vec3d(0.0f, 1.0f, -0.1f), 180.0f);
    const EntityId pawn = world.CreateEntity();
    world.AddComponent(pawn, LocalTransform{ body });
    world.AddComponent(pawn, WorldTransform{ body });
    // Its eye half a metre up and thirty centimetres ahead: twenty behind the plane.
    const Transform3f held{ Vec3d(0.0f, 0.5f, -0.3f), Quatf::Identity(), Vec3d::One() };
    const EntityId camera = world.CreateEntity();
    world.AddComponent(camera, CameraComponent{});
    world.AddComponent(camera, LocalTransform{ held });
    world.AddComponent(camera, WorldTransform{ body * held });
    world.AddComponent(camera, Parent{ pawn });
    ASSERT_EQ(ClassifyApertureSide(eye.Door().FrameA, (body * held).Position), ApertureSide::Back);

    const PresentedFrame frame = ResolvePresentedFrame(world, camera, RenderExtent{ 1280, 720 },
                                                       PresentationTime{ .Alpha = 0.0, .FrameIndex = 1 });
    ASSERT_TRUE(frame.Valid);
    EXPECT_TRUE(Near(frame.View.Pose.Position, (eye.Door().AToB * body * held).Position));
    EXPECT_GT(ApertureSignedDistance(eye.Door().FrameB, frame.View.Pose.Position), 0.0f) << "drawn in the hall";
    EXPECT_EQ(frame.View.CarriedThrough, eye.Door().Id);
    CameraRenderData drawn;
    ASSERT_TRUE(CameraRenderDataSystem::Build(frame, world, drawn));
    EXPECT_EQ(drawn.ExcludedImage, EntityImage::CarriedOutOf(eye.Door().Id, DockSide::B));

    // A camera with no rig above it is its own anchor: where it stands is its side.
    const EntityId alone = world.CreateEntity();
    world.AddComponent(alone, CameraComponent{});
    world.AddComponent(alone, LocalTransform{ body * held });
    world.AddComponent(alone, WorldTransform{ body * held });
    const PresentedFrame standing = ResolvePresentedFrame(world, alone, RenderExtent{ 1280, 720 },
                                                          PresentationTime{ .Alpha = 0.0, .FrameIndex = 1 });
    ASSERT_TRUE(standing.Valid);
    EXPECT_FALSE(standing.View.CarriedThrough.IsValid());
    ASSERT_TRUE(CameraRenderDataSystem::Build(standing, world, drawn));
    EXPECT_EQ(drawn.ExcludedImage, EntityImage::WhereItStands());
    EXPECT_TRUE(Near(standing.View.Pose.Position, (body * held).Position));
}

TEST(PresentedViewThroughLink, AnEyeSwayedBackThroughTheExitIsCarriedBack)
{
    BobbingEye eye;
    eye.Sway(kSwayRight);
    // Just out of the hall's end, which faces -X: facing -Z, the camera's right is +X, behind it.
    const Transform3f placed = At(Vec3d(39.995f, 1.5f, 0.0f));
    const Transform3f swayed = ApplyCameraViewOffset(placed, eye.Offset());
    ASSERT_EQ(ClassifyApertureSide(eye.Door().FrameB, swayed.Position), ApertureSide::Back);
    const PresentedView view = eye.ViewFrom(placed);
    EXPECT_TRUE(Near(view.Pose.Position, (eye.Door().BToA * swayed).Position));
    EXPECT_GT(ApertureSignedDistance(eye.Door().FrameA, view.Pose.Position), 0.0f);
    EXPECT_EQ(view.CarriedThrough, eye.Door().Id);
    EXPECT_EQ(view.CarriedOutOf, DockSide::A);
}

TEST(PresentedViewThroughLink, WithNoLinkTheViewIsTheCamerasOwn)
{
    BobbingEye eye(DockDirectionBoth, false);
    ASSERT_TRUE(eye.Zones.Links().Active().empty());
    eye.Sway(kSwayRight);
    const Transform3f placed = AlongThePlane(0.0f, -0.005f);
    const PresentedView view = eye.ViewFrom(placed);
    EXPECT_EQ(view.Pose, ApplyCameraViewOffset(placed, eye.Offset()));
    EXPECT_FALSE(view.CarriedThrough.IsValid());
    EXPECT_EQ(view.Offset, CameraViewOffsetTransform(eye.Offset()));
}
