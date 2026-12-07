// A character walks through a link while frames are drawn at many fractions of
// each tick. No frame may be drawn from behind an aperture's plane inside its
// rectangle: there the aperture is neither seen nor passed through.

#include "../support/LinkedZonesFixture.h"

#include <camera/PresentedFrame.h>
#include <components/CameraComponent.h>
#include <ecs/StoragePartitionSet.h>
#include <movement/LinkTraversal.h>
#include <movement/LocomotionMode.h>
#include <movement/MovementRegistration.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/CharacterMovement.h>
#include <movement/components/LinkCrossing.h>
#include <controller/LookOrientation.h>
#include <physics/components/CharacterController.h>
#include <render/extract/Camera.h>
#include <world/relocation/RelocationSerial.h>
#include <world/transform/TransformHistory.h>

#include <gtest/gtest.h>

using namespace linked_zones;

namespace
{
constexpr ZoneId kRoom{ 0x81 };
constexpr ZoneId kHall{ 0x82 };
constexpr PersistentEntityId kRoomAperture{ 0x10 };
constexpr PersistentEntityId kHallAperture{ 0x20 };
constexpr LinkId kDoor{ 0xd1 };
constexpr float kTickSeconds = 1.0f / 60.0f;
constexpr int kFramesPerTick = 16;

// The room's aperture at the origin faces -Z; the hall's faces -X forty metres east.
struct WalkedLink
{
    explicit WalkedLink(float startInFront)
    {
        Zones.Import(kRoom, ZoneWith({ { kRoomAperture, At(Vec3d(0.0f, 1.0f, 0.0f)) } }));
        Zones.Import(kHall, ZoneWith({ { kHallAperture, At(Vec3d(40.0f, 1.0f, 0.0f), 90.0f) } }));
        Zones.Author({ Link(kDoor, kRoom, kRoomAperture, kHall, kHallAperture) });
        Zones.Resolve();

        World& world = Zones.Entities();
        InstallMovementVocabulary(world);
        const Transform3f pose{ Vec3d(0.0f, 1.0f, -startInFront), Quatf::Identity(), Vec3d::One() };
        Pawn = world.CreateEntity();
        world.AddComponent<LocalTransform>(Pawn, LocalTransform{ pose });
        world.AddComponent<WorldTransform>(Pawn, WorldTransform{ pose });
        world.AddComponent<CharacterController>(Pawn, CharacterController{ .Radius = 0.3f });
        world.AddComponent<LookOrientation>(Pawn, LookOrientation{});
        world.AddComponent<CharacterMovement>(
            Pawn, CharacterMovement{ .Mode = world.GetResource<LocomotionModeRegistry>().FreeMode() });
        if (!world.HasComponent<WorldTransformHistory>(Pawn))
            world.AddComponent<WorldTransformHistory>(Pawn, WorldTransformHistory{});

        // Facing +Z, into the room's aperture.
        const Transform3f eye{ Vec3d(0.0f, 0.5f, 0.0f), Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(180.0f)),
                               Vec3d::One() };
        Camera = world.CreateEntity();
        world.AddComponent<LocalTransform>(Camera, LocalTransform{ eye });
        world.AddComponent<WorldTransform>(Camera, WorldTransform{ pose * eye });
        world.AddComponent<Parent>(Camera, Parent{ Pawn });
        world.AddComponent<CameraComponent>(Camera, CameraComponent{});

        Partitions.Add(PersistentStoragePartition);
        Capture();
    }

    const ResolvedLink& Door() { return Zones.Links().Active()[0]; }
    Vec3d Centre() { return std::as_const(Zones.Entities()).TryGet<LocalTransform>(Pawn)->Value.Position; }
    std::uint32_t Serial() { return RelocationSerialOf(std::as_const(Zones.Entities()), Pawn); }
    void Capture() { CaptureWorldTransformHistory(Zones.Entities(), Partitions, false); }

    // One tick: the mover's sweep, the crossing judged on it, then the capture.
    void Tick(float speed)
    {
        World& world = Zones.Entities();
        const Vec3d heading = Serial() == 0 ? Vec3d(0.0f, 0.0f, 1.0f)
                                            : Door().AToB.Rotation.RotateVector(Vec3d(0.0f, 0.0f, 1.0f));
        const Vec3d from = Centre();
        const Vec3d to = from + heading * (speed * kTickSeconds);
        world.TryGet<LocalTransform>(Pawn)->Value.Position = to;
        world.TryGet<WorldTransform>(Pawn)->Value.Position = to;
        AdvanceLinkCrossing(world, nullptr, Pawn, from, to);
        Capture();
    }

    LinkedZones Zones;
    StoragePartitionSet Partitions;
    EntityId Pawn;
    EntityId Camera;
};

struct WalkOutcome
{
    int Frames = 0;
    int FramesBehindAnAperture = 0;
    float DeepestBehind = 0.0f;
    bool Crossed = false;
};

// Metres behind `frame`'s plane the eye stands, inside its rectangle; zero in front or beside it.
float BehindInsideRectangle(const ApertureFrame& frame, const Vec3d& eye)
{
    const float behind = -ApertureSignedDistance(frame, eye);
    if (behind <= 0.0f || behind > 1.0f)
        return 0.0f;
    return InsideApertureRectangle(frame, ApertureCoordinates(frame, eye), 0.0f) ? behind : 0.0f;
}

WalkOutcome WalkThrough(float speed, float startInFront)
{
    WalkedLink walk(startInFront);
    World& world = walk.Zones.Entities();
    WalkOutcome outcome;
    const int ticks = static_cast<int>((startInFront + 0.2f) / (speed * kTickSeconds)) + 2;
    for (int tick = 0; tick < ticks; ++tick)
    {
        walk.Tick(speed);
        for (int frame = 0; frame < kFramesPerTick; ++frame)
        {
            const double alpha = (frame + 0.5) / kFramesPerTick;
            const PresentedFrame presented =
                ResolvePresentedFrame(world, walk.Camera, RenderExtent{ 1280, 720 },
                                      PresentationTime{ .Alpha = alpha, .FrameIndex = 1 });
            CameraRenderData drawn;
            if (!presented.Valid || !CameraRenderDataSystem::Build(presented, world, drawn))
            {
                ADD_FAILURE() << "no presented frame";
                return outcome;
            }
            const float behindEntry = BehindInsideRectangle(walk.Door().FrameA, drawn.Position);
            const float behindExit = BehindInsideRectangle(walk.Door().FrameB, drawn.Position);
            const float behind = std::max(behindEntry, behindExit);
            ++outcome.Frames;
            if (behind > 0.0f)
            {
                ++outcome.FramesBehindAnAperture;
                outcome.DeepestBehind = std::max(outcome.DeepestBehind, behind);
            }
        }
    }
    outcome.Crossed = walk.Serial() == 1;
    return outcome;
}
} // namespace

TEST(LinkCrossingPresentedSide, NoFrameOfAWalkThroughIsDrawnFromBehindAnAperture)
{
    struct Row
    {
        float Speed;
        float StartInFront;
    };
    // Metres a second; the start decides how far past the plane the crossing tick ends.
    const Row rows[] = {
        { 0.3f, 0.1010f }, { 0.6f, 0.1010f }, { 0.6f, 0.1050f }, { 1.0f, 0.1010f }, { 1.0f, 0.1100f },
        { 1.19f, 0.1010f }, { 3.0f, 0.2010f }, { 3.0f, 0.2400f }, { 6.0f, 0.3010f }, { 6.0f, 0.3900f },
    };
    for (const Row& row : rows)
    {
        const WalkOutcome outcome = WalkThrough(row.Speed, row.StartInFront);
        EXPECT_TRUE(outcome.Crossed) << row.Speed;
        EXPECT_EQ(outcome.FramesBehindAnAperture, 0)
            << "speed " << row.Speed << " start " << row.StartInFront << " deepest " << outcome.DeepestBehind;
    }
}
