#pragma once

// A character with a camera child walking into a room's link, its crossing judged
// each tick as the traversal system judges it.

#include "../support/LinkedZonesFixture.h"

#include <components/CameraComponent.h>
#include <controller/LookOrientation.h>
#include <ecs/StoragePartitionSet.h>
#include <movement/LinkTraversal.h>
#include <movement/LocomotionMode.h>
#include <movement/MovementRegistration.h>
#include <movement/components/CharacterMovement.h>
#include <physics/components/CharacterController.h>
#include <world/relocation/RelocationSerial.h>
#include <world/transform/TransformHistory.h>

#include <utility>

namespace walked_link
{
inline constexpr ZoneId kRoom{ 0x81 };
inline constexpr ZoneId kHall{ 0x82 };
inline constexpr PersistentEntityId kEntryAperture{ 0x10 };
inline constexpr PersistentEntityId kExitAperture{ 0x20 };
inline constexpr LinkId kDoor{ 0xd1 };
inline constexpr float kTickSeconds = 1.0f / 60.0f;

// Where the link leaves: the zone holding its far end, and that end's pose.
struct LinkExit
{
    ZoneId Zone;
    Transform3f Pose;
};

// The hall's end faces -X forty metres east of the room's.
inline LinkExit IntoTheHall()
{
    return LinkExit{ kHall, linked_zones::At(Vec3d(40.0f, 1.0f, 0.0f), 90.0f) };
}

// The far end stands in the room itself, `behind` metres back from the entry and
// facing it, so the walker sees its own back through the entry.
inline LinkExit BehindTheWalker(float behind)
{
    return LinkExit{ kRoom, linked_zones::At(Vec3d(0.0f, 1.0f, -behind), 180.0f) };
}

// The entry stands at the origin and faces -Z; the walker starts in front of it.
struct WalkedLink
{
    explicit WalkedLink(float startInFront, const LinkExit& exit = IntoTheHall())
    {
        using namespace linked_zones;
        const AuthoredAperture entry{ kEntryAperture, At(Vec3d(0.0f, 1.0f, 0.0f)) };
        const AuthoredAperture far{ kExitAperture, exit.Pose };
        if (exit.Zone == kRoom)
        {
            Zones.Import(kRoom, ZoneWith({ entry, far }));
        }
        else
        {
            Zones.Import(kRoom, ZoneWith({ entry }));
            Zones.Import(exit.Zone, ZoneWith({ far }));
        }
        Zones.Author({ Link(kDoor, kRoom, kEntryAperture, exit.Zone, kExitAperture) });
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

        // Facing +Z, into the entry.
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

    linked_zones::LinkedZones Zones;
    StoragePartitionSet Partitions;
    EntityId Pawn;
    EntityId Camera;
};
} // namespace walked_link
