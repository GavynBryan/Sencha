// Character traversal through world links, judged one sweep at a time: commit,
// hold, straddle, back out, refusals, zone ownership, and the system's answer to
// a link that goes away. docs/zone/links.md, "Character traversal".

#include "AimThroughLink.h"
#include "CapturedLog.h"

#include <app/LinkTraversalSystem.h>
#include <attach/Attachment.h>
#include <participant/LocalControl.h>
#include <zone/WorldPartitionManifest.h>
#include <zone/WorldPartitionRuntime.h>
#include <controller/LookOrientation.h>
#include <inventory/Inventory.h>
#include <inventory/InventoryComponents.h>
#include <inventory/InventoryKit.h>
#include <core/json/JsonStringify.h>
#include <core/logging/LoggingProvider.h>
#include <core/metadata/ComponentPersistence.h>
#include <ecs/WorldComponentSchema.h>
#include <math/Angle.h>
#include <math/geometry/3d/RigidMapping.h>
#include <movement/CharacterTickStep.h>
#include <movement/LinkCrossingLog.h>
#include <movement/LinkTraversal.h>
#include <movement/LocomotionMode.h>
#include <movement/MovementIntent.h>
#include <movement/MovementRegistration.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/CharacterMovement.h>
#include <movement/components/LinkCrossing.h>
#include <navigation/NavAgent.h>
#include <physics/LocalCollisionSets.h>
#include <physics/components/CharacterController.h>
#include <runtime/spawn/SceneSpawnOverlay.h>
#include <time/ActorTime.h>
#include <world/ComponentRegistrar.h>
#include <world/RuntimeComponentSchema.h>
#include <world/RuntimeWorld.h>
#include <world/SimulationAuthority.h>
#include <world/WorldGravity.h>
#include <world/held/HeldRecords.h>
#include <world/build/EntityBuildPackage.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/relocation/Relocation.h>
#include <world/relocation/RelocationSerial.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/serialization/SceneSerializationContext.h>
#include <world/transform/TransformComponents.h>
#include <world/held/Held.h>
#include <zone/CrossesZones.h>
#include <zone/CrossingAdmission.h>
#include <zone/KeptWithZone.h>
#include <zone/ResolvedLinks.h>
#include <zone/WorldConnectionComponents.h>
#include <zone/ZonePackageImporter.h>
#include <zone/ZoneRules.h>
#include <zone/ZoneStateStore.h>
#include <zone_rules/EngineZoneRules.h>

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <initializer_list>
#include <optional>
#include <tuple>
#include <string>
#include <vector>

using namespace aim_through_link;

namespace
{
    constexpr ZoneParticipation kPlayed{ .Visible = true, .Physics = true, .Logic = true, .Audio = true };
    constexpr ZoneParticipation kNeighbour{ .Visible = true, .Physics = true };
    constexpr ZoneParticipation kSeenOnly{ .Visible = true };
    constexpr ZoneId kRoom{ 0x81 };
    constexpr ZoneId kHall{ 0x82 };
    constexpr ZoneId kAnnex{ 0x83 };
    constexpr LinkId kDoor{ 0xe1 };
    constexpr LinkId kWindow{ 0xe2 };
    constexpr PersistentEntityId kRoomAperture{ 0x10 };
    constexpr PersistentEntityId kHallAperture{ 0x20 };
    constexpr PersistentEntityId kRoomSecond{ 0x11 };
    constexpr PersistentEntityId kAnnexAperture{ 0x30 };
    constexpr PersistentEntityId kAuthoredGuard{ 0x40 };
    const LevelReference kLevel{ .Kind = LevelKind::World, .Name = "manor" };
    constexpr float kRadius = 0.3f;

    WorldComponentSchema EngineSchema()
    {
        WorldComponentSchema schema;
        ComponentSerializerRegistry serializers;
        ComponentRegistrar registrar(&schema, &serializers, nullptr);
        RegisterEngineComponents(registrar);
        schema.Seal();
        return schema;
    }

    Transform3f At(Vec3d position, float yawDegrees = 0.0f, float rollDegrees = 0.0f)
    {
        const Quatf yaw = Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(yawDegrees));
        const Quatf roll = Quatf::FromAxisAngle(Vec3d::Forward(), ToRadians(rollDegrees));
        return Transform3f{ position, yaw * roll, Vec3d::One() };
    }

    struct AuthoredAperture
    {
        PersistentEntityId Id;
        Transform3f Pose;
    };

    EntityBuildPackage Zone(std::initializer_list<AuthoredAperture> apertures)
    {
        EntityBuildPackage package;
        for (const AuthoredAperture& aperture : apertures)
        {
            const PackageEntityId entity = package.CreateEntity();
            EXPECT_TRUE(package.AddComponent<PersistentIdComponent>(entity, { aperture.Id }));
            EXPECT_TRUE(package.SetPersistentId(entity, aperture.Id));
            EXPECT_TRUE(package.AddComponent<LocalTransform>(entity, LocalTransform{ aperture.Pose }));
            EXPECT_TRUE(package.AddComponent<LinkAperture>(entity, LinkAperture{ Vec2d{ 1.0f, 2.0f } }));
        }
        return package;
    }

    WorldLink Link(LinkId id, ZoneId zoneA, PersistentEntityId a, ZoneId zoneB, PersistentEntityId b,
                   std::uint32_t directions = DockDirectionBoth)
    {
        WorldLink link;
        link.Id = id;
        link.ZoneA = zoneA;
        link.ZoneB = zoneB;
        link.EndpointA.Target = a;
        link.EndpointB.Target = b;
        link.Directions = directions;
        return link;
    }

    // The room's door faces -Z at the origin; the hall's faces -X at x = 40.
    // Walking +Z through the room's door comes out walking -X from the hall's.
    struct TraversalWorld
    {
        TraversalWorld()
            : Schema(EngineSchema())
            , Runtime(Schema)
            , Traversal(Runtime, LinkTraversalSystem::Services{})
        {
            InstallMovementVocabulary(Entities());
            RegisterEngineZoneRules(Entities());
            Entities().AddResource<ResolvedLinks>();
        }

        World& Entities() { return Runtime.Entities(); }
        const World& Reader() { return Runtime.Entities(); }
        ResolvedLinks& Links() { return Entities().GetResource<ResolvedLinks>(); }
        LinkCrossings& Crossings() { return EnsureLinkCrossings(Entities()); }

        void FinishResidency()
        {
            Runtime.FlushLifecycleRequests();
            (void)Runtime.BeginResidencyProcessing();
            Runtime.FinalizeResidencyProcessing();
        }

        void Import(ZoneId zone, const EntityBuildPackage& package, ZoneParticipation participation = kPlayed,
                    ZoneStateScope scope = {})
        {
            ZoneImportError error;
            ASSERT_TRUE(ImportZonePackage(Runtime, Schema, zone, package, participation, &error, scope))
                << error.Message;
            FinishResidency();
        }

        ZoneStateStore& Store() { return Entities().GetResource<ZoneStateStore>(); }
        ZoneStateScope Scope(ZoneId zone) { return Store().Scope(kLevel, zone); }

        EntityId Resolve(PersistentEntityId id)
        {
            EntityId found{};
            Entities().ForEachComponent<PersistentIdComponent>([&](EntityId entity, const PersistentIdComponent& at) {
                if (at.Id == id)
                    found = entity;
            });
            return found;
        }

        void Leave(ZoneId zone)
        {
            ASSERT_TRUE(Runtime.RequestDetach(zone));
            FinishResidency();
        }

        std::vector<EntityId> Author(std::initializer_list<WorldLink> links)
        {
            EntityBuildPackage package;
            for (const WorldLink& link : links)
                EXPECT_TRUE(package.AddComponent<WorldLink>(package.CreateEntity(), link));
            ZoneImportError error;
            EXPECT_TRUE(ImportPackageIntoPartition(Entities(), Schema, package, PersistentStoragePartition,
                                                   ZoneStateScope{}, &error))
                << error.Message;
            std::vector<EntityId> authored;
            Entities().ForEachComponent<WorldLink>([&](EntityId entity, const WorldLink&) { authored.push_back(entity); });
            return authored;
        }

        void Update()
        {
            Links().Update(Runtime);
            Entities().AdvanceFrame();
        }

        void RoomAndHall(std::uint32_t directions = DockDirectionBoth, ZoneParticipation hall = kPlayed)
        {
            Import(kRoom, Zone({ { kRoomAperture, At(Vec3d{ 0, 1, 0 }) } }));
            Import(kHall, Zone({ { kHallAperture, At(Vec3d{ 40, 1, 0 }, 90.0f) } }), hall);
            Author({ Link(kDoor, kRoom, kRoomAperture, kHall, kHallAperture, directions) });
            Update();
        }

        StoragePartitionId PartitionOf(ZoneId zone) { return Runtime.FindZone(zone)->Partition; }

        EntityId Character(const Vec3d& centre, StoragePartitionId partition = PersistentStoragePartition)
        {
            const EntityId character = Entities().CreateEntity(partition);
            Embody(character, centre);
            return character;
        }

        void Embody(EntityId character, const Vec3d& centre)
        {
            World& world = Entities();
            const Transform3f pose{ centre, Quatf::Identity(), Vec3d::One() };
            world.AddComponent<LocalTransform>(character, LocalTransform{ pose });
            world.AddComponent<WorldTransform>(character, WorldTransform{ pose });
            world.AddComponent<CharacterController>(character, CharacterController{ .Radius = kRadius });
            world.AddComponent<LookOrientation>(character, LookOrientation{});
            world.AddComponent<CharacterMovement>(
                character, CharacterMovement{ .Mode = world.GetResource<LocomotionModeRegistry>().FreeMode() });
            world.TryGet<SupportState>(character)->Kind = SupportKind::Stable;
        }

        // What a sweep from `from` to `to` leaves behind, then the crossing judged on it.
        void Sweep(EntityId character, const Vec3d& from, const Vec3d& to)
        {
            Entities().TryGet<LocalTransform>(character)->Value.Position = to;
            Entities().TryGet<WorldTransform>(character)->Value.Position = to;
            AdvanceLinkCrossing(Entities(), nullptr, character, from, to);
            Traversal.MoveCrossed();
        }

        // Successive sweeps through the given centres.
        void Walk(EntityId character, std::initializer_list<Vec3d> centres)
        {
            Vec3d from = Centre(character);
            for (const Vec3d& to : centres)
            {
                Sweep(character, from, to);
                from = Centre(character);
            }
        }

        Vec3d Centre(EntityId character) { return Reader().TryGet<LocalTransform>(character)->Value.Position; }
        const LinkCrossing& Crossing(EntityId character) { return *Reader().TryGet<LinkCrossing>(character); }
        std::uint32_t Serial(EntityId character) { return RelocationSerialOf(Reader(), character); }
        std::uint64_t Refusals(CrossingRefusal reason)
        {
            return Crossings().Stats.Refusals[static_cast<std::size_t>(reason)];
        }

        WorldComponentSchema Schema;
        RuntimeWorld Runtime;
        LinkTraversalSystem Traversal;
    };

    bool Near(const Vec3d& a, const Vec3d& b, float tolerance = 1e-4f) { return (a - b).Magnitude() < tolerance; }
}

TEST(LinkTraversal, NoLinkResolvedDoesNothing)
{
    TraversalWorld fx;
    const EntityId walker = fx.Character(Vec3d{ 0, 1, -1 });
    fx.Sweep(walker, Vec3d{ 0, 1, -1 }, Vec3d{ 0, 1, 1 });
    EXPECT_TRUE(Near(fx.Centre(walker), Vec3d{ 0, 1, 1 }));
    EXPECT_EQ(fx.Crossing(walker).Phase, CrossingPhase::Clear);
    EXPECT_TRUE(fx.Crossings().Events.empty());
}

TEST(LinkTraversal, WalkingThroughCommitsOnceAndCarriesPoseVelocityAndFacing)
{
    TraversalWorld fx;
    fx.RoomAndHall();
    const ResolvedLink& door = *fx.Links().Find(kDoor);
    const EntityId walker = fx.Character(Vec3d{ 0, 1, -1 });
    fx.Entities().TryGet<KinematicState>(walker)->Velocity = Vec3d{ 0, 0, 5 };

    fx.Walk(walker, { Vec3d{ 0, 1, -0.2f } });
    EXPECT_EQ(fx.Crossing(walker).Phase, CrossingPhase::Overlapping) << "the capsule reaches the plane first";
    EXPECT_EQ(fx.Serial(walker), 0u);

    const Vec3d behind{ 0.1f, 1, 0.25f };
    fx.Walk(walker, { behind });
    EXPECT_EQ(fx.Crossing(walker).Phase, CrossingPhase::Committed);
    EXPECT_EQ(fx.Crossing(walker).Link, kDoor);
    EXPECT_EQ(fx.Crossing(walker).Entered, DockSide::A);
    EXPECT_EQ(fx.Serial(walker), 1u);
    EXPECT_TRUE(Near(fx.Centre(walker), door.AToB.TransformPoint(behind))) << "the rest of the sweep carried through";
    EXPECT_GE(ApertureSignedDistance(door.FrameB, fx.Centre(walker)), ApertureTolerance::ExitSeparation - 1e-5f);
    EXPECT_TRUE(Near(fx.Reader().TryGet<KinematicState>(walker)->Velocity,
                     door.AToB.Rotation.RotateVector(Vec3d{ 0, 0, 5 })));
    EXPECT_NEAR(fx.Reader().TryGet<LookOrientation>(walker)->Yaw, YawAboutWorldUp(door.AToB.Rotation), 1e-5f);
    EXPECT_EQ(fx.Crossings().Stats.Commits, 1u);

    // Walking on away from the exit clears the crossing, and never crosses again.
    const Vec3d onward = fx.Centre(walker) + door.FrameB.Normal * 1.0f;
    fx.Walk(walker, { onward });
    EXPECT_EQ(fx.Crossing(walker).Phase, CrossingPhase::Clear);
    EXPECT_EQ(fx.Serial(walker), 1u);
    EXPECT_EQ(fx.Crossings().Stats.Cleared, 1u);
}

TEST(LinkTraversal, ACentreExactlyOnThePlaneHasNotCrossed)
{
    TraversalWorld fx;
    fx.RoomAndHall();
    const EntityId walker = fx.Character(Vec3d{ 0, 1, -1 });
    fx.Walk(walker, { Vec3d{ 0, 1, 0 } });
    EXPECT_EQ(fx.Crossing(walker).Phase, CrossingPhase::Overlapping);
    EXPECT_EQ(fx.Serial(walker), 0u);

    fx.Walk(walker, { Vec3d{ 0, 1, 0.05f } });
    EXPECT_EQ(fx.Crossing(walker).Phase, CrossingPhase::Committed) << "leaving the plane behind crosses at once";
    EXPECT_EQ(fx.Serial(walker), 1u);
}

TEST(LinkTraversal, StoppingHalfwayAndBackingOutRelocatesNothing)
{
    TraversalWorld fx;
    fx.RoomAndHall();
    const EntityId walker = fx.Character(Vec3d{ 0, 1, -1 });
    fx.Walk(walker, { Vec3d{ 0, 1, -0.1f }, Vec3d{ 0, 1, -0.05f }, Vec3d{ 0, 1, -0.05f }, Vec3d{ 0, 1, -0.1f } });
    EXPECT_EQ(fx.Crossing(walker).Phase, CrossingPhase::Overlapping);
    fx.Walk(walker, { Vec3d{ 0, 1, -0.32f } });
    EXPECT_EQ(fx.Crossing(walker).Phase, CrossingPhase::Overlapping) << "inside the clear hysteresis";
    fx.Walk(walker, { Vec3d{ 0, 1, -1 } });
    EXPECT_EQ(fx.Crossing(walker).Phase, CrossingPhase::Clear);
    EXPECT_EQ(fx.Serial(walker), 0u);
    EXPECT_TRUE(Near(fx.Centre(walker), Vec3d{ 0, 1, -1 }));
    EXPECT_EQ(fx.Crossings().Stats.BackOuts, 1u);
    EXPECT_EQ(fx.Crossings().Stats.OverlapStarts, 1u);
}

TEST(LinkTraversal, SlidingAlongTheRimOrPassingACornerDoesNotCommit)
{
    TraversalWorld fx;
    fx.RoomAndHall();
    const float rim = 1.0f - kRadius - ApertureTolerance::CapsuleFit;
    const EntityId slider = fx.Character(Vec3d{ rim + 0.01f, 1, -0.5f });
    fx.Walk(slider, { Vec3d{ rim + 0.01f, 1, 0.2f } });
    EXPECT_EQ(fx.Serial(slider), 0u) << "the capsule would clip the rim";

    const EntityId fitting = fx.Character(Vec3d{ rim - 0.01f, 1, -0.5f });
    fx.Walk(fitting, { Vec3d{ rim - 0.01f, 1, 0.2f } });
    EXPECT_EQ(fx.Serial(fitting), 1u);

    const EntityId diagonal = fx.Character(Vec3d{ -0.5f, 1, -1.5f });
    fx.Walk(diagonal, { Vec3d{ 1.5f, 1, 0.5f } });
    EXPECT_EQ(fx.Serial(diagonal), 0u) << "where the centre passes the plane is outside what the capsule fits";
}

TEST(LinkTraversal, ACrossingFasterThanTheRecessIsDeepStillCommitsOnce)
{
    TraversalWorld fx;
    fx.RoomAndHall();
    const ResolvedLink& door = *fx.Links().Find(kDoor);
    const EntityId runner = fx.Character(Vec3d{ 0, 1, -6 });
    fx.Walk(runner, { Vec3d{ 0, 1, 0.5f } });
    EXPECT_EQ(fx.Serial(runner), 1u);
    EXPECT_TRUE(Near(fx.Centre(runner), door.AToB.TransformPoint(Vec3d{ 0, 1, 0.5f })));
    ASSERT_FALSE(fx.Crossings().Events.empty());
    EXPECT_EQ(fx.Crossings().Events.back().Kind, LinkCrossingEventKind::Committed);
    EXPECT_EQ(fx.Crossings().Events.back().Destination, kHall);
}

TEST(LinkTraversal, FacingAndVelocityTurnWithAQuarterAndAHalfTurn)
{
    TraversalWorld fx;
    fx.Import(kRoom, Zone({ { kRoomAperture, At(Vec3d{ 0, 1, 0 }) }, { kRoomSecond, At(Vec3d{ 10, 1, 0 }) } }));
    fx.Import(kHall, Zone({ { kHallAperture, At(Vec3d{ 40, 1, 0 }, 90.0f) } }));
    fx.Import(kAnnex, Zone({ { kAnnexAperture, At(Vec3d{ 80, 1, 0 }) } }));
    fx.Author({ Link(kDoor, kRoom, kRoomAperture, kHall, kHallAperture),
                Link(kWindow, kRoom, kRoomSecond, kAnnex, kAnnexAperture) });
    fx.Update();

    for (const auto& [link, x, quarter] : { std::tuple{ kDoor, 0.0f, true }, std::tuple{ kWindow, 10.0f, false } })
    {
        const ResolvedLink& resolved = *fx.Links().Find(link);
        const EntityId walker = fx.Character(Vec3d{ x, 1, -1 });
        fx.Entities().TryGet<KinematicState>(walker)->Velocity = Vec3d{ 0, 0, 4 };
        fx.Walk(walker, { Vec3d{ x, 1, 0.2f } });
        ASSERT_EQ(fx.Serial(walker), 1u);
        const Vec3d velocity = fx.Reader().TryGet<KinematicState>(walker)->Velocity;
        const float yaw = fx.Reader().TryGet<LookOrientation>(walker)->Yaw;
        // Whatever goes in at a door's front comes out of the other's front.
        EXPECT_TRUE(Near(velocity.Normalized(), resolved.FrameB.Normal, 1e-4f));
        EXPECT_NEAR(std::abs(yaw), quarter ? ToRadians(90.0f) : ToRadians(180.0f), 1e-4f);
    }
}

// Each exit leans or turns over a different way; the way through is the same for all of them.
TEST(LinkTraversal, AtEveryTiltTheVelocityGoesThroughWholeTheAimKeepsItsPitchAndTheBodyStaysUpright)
{
    for (const float pitch : { -90.0f, -45.0f, 30.0f, 90.0f })
        for (const float yaw : { 0.0f, 70.0f, 180.0f })
            for (const float roll : { 0.0f, 90.0f })
            {
                TraversalWorld fx;
                const Quatf turned = At(Vec3d::Zero(), yaw).Rotation * Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(pitch))
                    * At(Vec3d::Zero(), 0.0f, roll).Rotation;
                fx.Import(kRoom, Zone({ { kRoomAperture, At(Vec3d{ 0, 1, 0 }) } }));
                fx.Import(kHall, Zone({ { kHallAperture, Transform3f{ Vec3d{ 40, 1, 0 }, turned, Vec3d::One() } } }));
                fx.Author({ Link(kDoor, kRoom, kRoomAperture, kHall, kHallAperture) });
                fx.Update();
                const ResolvedLink& door = *fx.Links().Find(kDoor);
                ASSERT_FALSE(door.Upright);

                const EntityId walker = fx.Character(Vec3d{ 0.2f, 1, -1 });
                const Quatf facing = Quatf::FromAxisAngle(Vec3d::Up(), 2.6f);
                fx.Entities().TryGet<LocalTransform>(walker)->Value.Rotation = facing;
                fx.Entities().TryGet<WorldTransform>(walker)->Value.Rotation = facing;
                *fx.Entities().TryGet<LookOrientation>(walker) = LookOrientation{ .Yaw = 2.6f, .Pitch = -0.4f };
                const Vec3d velocity{ 1, 2, 25 };
                fx.Entities().TryGet<KinematicState>(walker)->Velocity = velocity;
                const Quatf aimRotation = AimRotationOf(door, DockSide::A);
                const AimAngles expected = TurnedLook(LookOrientation{ .Yaw = 2.6f, .Pitch = -0.4f }, aimRotation).Aim;

                const Vec3d behind{ 0.3f, 1.2f, 0.3f };
                fx.Walk(walker, { behind });

                const std::string what = std::format("pitch {} yaw {} roll {}", pitch, yaw, roll);
                ASSERT_EQ(fx.Serial(walker), 1u) << what;
                EXPECT_TRUE(Near(fx.Centre(walker), door.AToB.TransformPoint(behind))) << what;
                const Vec3d after = fx.Reader().TryGet<KinematicState>(walker)->Velocity;
                EXPECT_TRUE(Near(after, door.AToB.Rotation.RotateVector(velocity))) << what;
                EXPECT_NEAR(after.Magnitude(), velocity.Magnitude(), 1e-5f * velocity.Magnitude()) << what;
                const LookOrientation& look = *fx.Reader().TryGet<LookOrientation>(walker);
                EXPECT_EQ(look.Yaw, expected.Yaw) << what;
                EXPECT_EQ(look.Pitch, expected.Pitch) << what;
                EXPECT_NEAR(look.Pitch, -0.4f, 1e-5f) << what;
                const Quatf body = fx.Reader().TryGet<LocalTransform>(walker)->Value.Rotation;
                EXPECT_TRUE(Near(body.RotateVector(Vec3d::Up()), Vec3d::Up())) << what;
                EXPECT_TRUE(Near(body.RotateVector(Vec3d::Forward()),
                                 Quatf::FromAxisAngle(Vec3d::Up(), look.Yaw).RotateVector(Vec3d::Forward())))
                    << what << ": the body turned as its look did";
            }
}

TEST(LinkTraversal, OutOfAnExitThatLeansAndIsRolledFarOverAWalkerFacesAndGoesAwayFromIt)
{
    for (const float elevation : { 10.0f, 45.0f, -45.0f })
        for (const float roll : { 60.0f, 170.0f, 180.0f, 190.0f })
        {
            TraversalWorld fx;
            const Quatf turned = At(Vec3d::Zero(), 70.0f).Rotation
                * Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(elevation)) * At(Vec3d::Zero(), 0.0f, roll).Rotation;
            fx.Import(kRoom, Zone({ { kRoomAperture, At(Vec3d{ 0, 1, 0 }) } }));
            fx.Import(kHall, Zone({ { kHallAperture, Transform3f{ Vec3d{ 40, 1, 0 }, turned, Vec3d::One() } } }));
            fx.Author({ Link(kDoor, kRoom, kRoomAperture, kHall, kHallAperture) });
            fx.Update();
            const Vec3d out = fx.Links().Find(kDoor)->FrameB.Normal;

            const EntityId walker = fx.Character(Vec3d{ 0, 1, -1 });
            const Quatf facing = Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(180.0f));
            const Vec3d ahead = facing.RotateVector(Vec3d::Forward());
            fx.Entities().TryGet<LocalTransform>(walker)->Value.Rotation = facing;
            fx.Entities().TryGet<LookOrientation>(walker)->Yaw = ToRadians(180.0f);
            fx.Entities().TryGet<MovementIntent>(walker)->WishDir = ahead;
            fx.Walk(walker, { Vec3d{ 0, 1, 0.2f } });

            const std::string what = std::format("facing {} up, rolled {}", elevation, roll);
            ASSERT_EQ(fx.Serial(walker), 1u) << what;
            const Vec3d body = fx.Reader().TryGet<LocalTransform>(walker)->Value.Rotation.RotateVector(Vec3d::Forward());
            const Vec3d wished = fx.Reader().TryGet<MovementIntent>(walker)->WishDir;
            const float straightOut = std::cos(ToRadians(elevation));
            EXPECT_GT(body.Dot(out), 0.95f * straightOut) << what;
            EXPECT_TRUE(Near(wished, body, 1e-4f)) << what << ": the held key pushes the way the body faces";
            EXPECT_NEAR(fx.Reader().TryGet<LookOrientation>(walker)->Pitch, 0.0f, 1e-5f) << what;
        }
}

// What an upright link did before tilted ones were crossed, operation for operation.
TEST(LinkTraversal, ThroughAnUprightLinkEveryValueIsTheMappingsOwnToTheLastBit)
{
    for (const float yaw : { 0.0f, 37.0f, 90.0f, 180.0f, -123.0f })
    {
        TraversalWorld fx;
        fx.Import(kRoom, Zone({ { kRoomAperture, At(Vec3d{ 0, 1, 0 }) } }));
        fx.Import(kHall, Zone({ { kHallAperture, At(Vec3d{ 40, 3, 7 }, yaw) } }));
        fx.Author({ Link(kDoor, kRoom, kRoomAperture, kHall, kHallAperture) });
        fx.Update();
        const Transform3f mapping = fx.Links().Find(kDoor)->AToB;

        World& world = fx.Entities();
        const EntityId walker = fx.Character(Vec3d{ 0, 1, -1 });
        const Quatf facing = Quatf::FromAxisAngle(Vec3d::Up(), 0.7f);
        const Vec3d velocity{ 0.3f, -2.0f, 11.0f };
        const Vec3d behind{ 0.1f, 1, 0.25f };
        world.TryGet<LocalTransform>(walker)->Value.Rotation = facing;
        *world.TryGet<LookOrientation>(walker) = LookOrientation{ .Yaw = 0.7f, .Pitch = -0.9f };
        world.TryGet<KinematicState>(walker)->Velocity = velocity;
        world.TryGet<WorldTransformHistory>(walker)->State = HistoryState::Steady;
        fx.Walk(walker, { behind });

        ASSERT_EQ(fx.Serial(walker), 1u);
        const Transform3f pose = mapping * Transform3f{ behind, facing, Vec3d::One() };
        EXPECT_EQ(fx.Reader().TryGet<LocalTransform>(walker)->Value, pose) << yaw;
        EXPECT_EQ(fx.Reader().TryGet<KinematicState>(walker)->Velocity, mapping.Rotation.RotateVector(velocity)) << yaw;
        EXPECT_EQ(fx.Reader().TryGet<LookOrientation>(walker)->Yaw, 0.7f + YawAboutWorldUp(mapping.Rotation)) << yaw;
        EXPECT_EQ(fx.Reader().TryGet<LookOrientation>(walker)->Pitch, -0.9f) << yaw;
        const WorldTransformHistory& history = *fx.Reader().TryGet<WorldTransformHistory>(walker);
        EXPECT_EQ(history.CrossingRotation, mapping.Rotation) << yaw;
        EXPECT_EQ(history.CrossingTranslation, mapping.Position) << yaw;
        EXPECT_EQ(history.CrossingTurn, mapping.Rotation) << yaw;
        EXPECT_EQ(history.CrossingShift, Vec3d::Zero()) << yaw;
    }
}

// Backing in looking down once came out turned round (docs/gameplay/relocation.md, "Aim").
TEST(LinkTraversal, ThroughAWallEveryAimTurnsItsHeadingAlikeAndKeepsItsPitch)
{
    for (const float exitPitch : { 90.0f, -90.0f })
        for (const float exitYaw : { 0.0f, 70.0f })
        {
            TraversalWorld fx;
            const Quatf turned =
                At(Vec3d::Zero(), exitYaw).Rotation * Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(exitPitch));
            fx.Import(kRoom, Zone({ { kRoomAperture, At(Vec3d{ 0, 1, 0 }) } }));
            fx.Import(kHall, Zone({ { kHallAperture, Transform3f{ Vec3d{ 40, 1, 0 }, turned, Vec3d::One() } } }));
            fx.Author({ Link(kDoor, kRoom, kRoomAperture, kHall, kHallAperture) });
            fx.Update();
            World& world = fx.Entities();

            std::optional<float> headingChange;
            for (const AimAngles& aim : AimsAround({ 0.0f, 180.0f }))
            {
                const std::string what = std::format("out of pitch {} yaw {}, looking {} {}", exitPitch, exitYaw,
                                                     ToDegrees(aim.Yaw), ToDegrees(aim.Pitch));
                const EntityId walker = fx.Character(Vec3d{ 0, 1, -1 });
                const Quatf body = Quatf::FromAxisAngle(Vec3d::Up(), aim.Yaw);
                const Vec3d wish = Vec3d{ 0, 0, 1 };
                world.TryGet<LocalTransform>(walker)->Value.Rotation = body;
                *world.TryGet<LookOrientation>(walker) = LookOrientation{ .Yaw = aim.Yaw, .Pitch = aim.Pitch };
                world.TryGet<MovementIntent>(walker)->WishDir = wish;
                fx.Walk(walker, { Vec3d{ 0, 1, 0.2f } });
                ASSERT_EQ(fx.Serial(walker), 1u) << what;

                const LookOrientation& look = *fx.Reader().TryGet<LookOrientation>(walker);
                const float change = look.Yaw - aim.Yaw;
                if (!headingChange)
                    headingChange = change;
                EXPECT_NEAR(YawBetween(change, *headingChange), 0.0f, 1e-4f) << what;
                EXPECT_NEAR(look.Pitch, aim.Pitch, 1e-5f) << what;

                const Quatf heading = Quatf::FromAxisAngle(Vec3d::Up(), change);
                const Quatf stood = fx.Reader().TryGet<LocalTransform>(walker)->Value.Rotation;
                EXPECT_TRUE(Near(stood.RotateVector(Vec3d::Forward()),
                                 (heading * body).RotateVector(Vec3d::Forward()), 1e-4f))
                    << what << ": the body";
                EXPECT_TRUE(Near(fx.Reader().TryGet<MovementIntent>(walker)->WishDir, heading.RotateVector(wish),
                                 1e-4f))
                    << what << ": the wished heading";
                world.DestroyEntity(walker);
            }
        }
}

// The values are the ones these links gave when every aim went through the whole rotation.
TEST(LinkTraversal, IntoAFloorAndBetweenWallsTheAimGoesThroughWhole)
{
    struct Through
    {
        const char* Name;
        Quatf Entry;
        Quatf Exit;
        std::array<AimAngles, 3> Out;
    };
    const auto facing = [](float elevation, float yaw) {
        return At(Vec3d::Zero(), yaw).Rotation * Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(elevation));
    };
    const Through links[] = {
        { "floor to wall", facing(90.0f, 0.0f), facing(0.0f, 90.0f),
          { { { 1.4205395f, -0.3402827f }, { -2.8136816f, 0.4088564f }, { 0.6869128f, 0.9095814f } } } },
        { "floor to floor", facing(90.0f, 0.0f), facing(90.0f, 50.0f),
          { { { 0.4726650f, 1.2000003f }, { -3.4105210f, -0.3000002f }, { 4.5558505f, 0.3999999f } } } },
        { "floor to ceiling", facing(90.0f, 0.0f), facing(-90.0f, 30.0f),
          { { { -2.2179937f, -1.2f }, { -4.6179938f, 0.3f }, { -0.0179939f, -0.4f } } } },
        { "wall to wall", facing(0.0f, 0.0f), facing(0.0f, 70.0f),
          { { { -1.5198622f, -1.2f }, { -3.9198623f, 0.3f }, { 0.6801378f, -0.4f } } } },
    };
    const std::array aims{ AimAngles{ 0.4f, -1.2f }, AimAngles{ -2.0f, 0.3f }, AimAngles{ 2.6f, -0.4f } };
    for (const Through& link : links)
    {
        TraversalWorld fx;
        fx.Import(kRoom, Zone({ { kRoomAperture, Transform3f{ Vec3d{ 0, 1, 0 }, link.Entry, Vec3d::One() } } }));
        fx.Import(kHall, Zone({ { kHallAperture, Transform3f{ Vec3d{ 40, 1, 0 }, link.Exit, Vec3d::One() } } }));
        fx.Author({ Link(kDoor, kRoom, kRoomAperture, kHall, kHallAperture) });
        fx.Update();
        const ResolvedLink& door = *fx.Links().Find(kDoor);
        const Vec3d front = Vec3d{ 0, 1, 0 } + door.FrameA.Normal;
        const Vec3d behind = Vec3d{ 0, 1, 0 } - door.FrameA.Normal * 0.2f;
        for (std::size_t index = 0; index < aims.size(); ++index)
        {
            const EntityId walker = fx.Character(front);
            LookOrientation& look = *fx.Entities().TryGet<LookOrientation>(walker);
            look.Yaw = aims[index].Yaw;
            look.Pitch = aims[index].Pitch;
            const AimAngles whole = TurnedLook(look, door.AToB.Rotation).Aim;
            fx.Walk(walker, { behind });
            ASSERT_EQ(fx.Serial(walker), 1u) << link.Name;
            const LookOrientation& out = *fx.Reader().TryGet<LookOrientation>(walker);
            EXPECT_EQ(out.Yaw, whole.Yaw) << link.Name;
            EXPECT_EQ(out.Pitch, whole.Pitch) << link.Name;
            EXPECT_NEAR(out.Yaw, link.Out[index].Yaw, 1e-5f) << link.Name;
            EXPECT_NEAR(out.Pitch, link.Out[index].Pitch, 1e-5f) << link.Name;
        }
    }
}

TEST(LinkTraversal, ABodyWithNoLookTurnsByTheChangeInItsOwnYaw)
{
    TraversalWorld fx;
    fx.Import(kRoom, Zone({ { kRoomAperture, At(Vec3d{ 0, 1, 0 }) } }));
    fx.Import(kHall, Zone({ { kHallAperture, Transform3f{ Vec3d{ 40, 1, 0 }, Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(60.0f)),
                                                          Vec3d::One() } } }));
    fx.Author({ Link(kDoor, kRoom, kRoomAperture, kHall, kHallAperture) });
    fx.Update();
    World& world = fx.Entities();
    const EntityId walker = fx.Character(Vec3d{ 0, 1, -1 });
    world.RemoveComponent<LookOrientation>(walker);
    const Quatf facing = Quatf::FromAxisAngle(Vec3d::Up(), 2.0f);
    world.TryGet<LocalTransform>(walker)->Value.Rotation = facing;
    fx.Walk(walker, { Vec3d{ 0, 1, 0.2f } });
    ASSERT_EQ(fx.Serial(walker), 1u);

    const Quatf turned = fx.Reader().TryGet<LocalTransform>(walker)->Value.Rotation;
    const ResolvedLink& door = *fx.Links().Find(kDoor);
    const Quatf aimRotation = AimRotationOf(door, DockSide::A);
    EXPECT_TRUE(Near(turned.RotateVector(Vec3d::Forward()), (aimRotation * facing).RotateVector(Vec3d::Forward())));
    EXPECT_TRUE(Near(turned.RotateVector(Vec3d::Up()), Vec3d::Up()));
}

TEST(LinkTraversal, ANavigatingAgentIsHeldAtALinkThatTiltsUp)
{
    TraversalWorld fx;
    fx.Import(kRoom, Zone({ { kRoomAperture, At(Vec3d{ 0, 1, 0 }) } }));
    fx.Import(kHall, Zone({ { kHallAperture, At(Vec3d{ 40, 1, 0 }, 0.0f, 90.0f) } }));
    fx.Author({ Link(kDoor, kRoom, kRoomAperture, kHall, kHallAperture) });
    fx.Update();
    ASSERT_FALSE(fx.Links().Find(kDoor)->Upright);

    const EntityId agent = fx.Character(Vec3d{ 0, 1, -1 });
    fx.Entities().AddComponent<NavAgent>(agent, NavAgent{});
    fx.Entities().TryGet<KinematicState>(agent)->Velocity = Vec3d{ 1, 0, 3 };
    fx.Walk(agent, { Vec3d{ 0.2f, 1, 0.3f } });
    EXPECT_EQ(fx.Serial(agent), 0u);
    EXPECT_EQ(fx.Crossing(agent).Phase, CrossingPhase::Overlapping);
    EXPECT_NEAR(fx.Centre(agent).Z, -ApertureTolerance::PlaneSide, 1e-6f) << "held in front, sliding along it";
    EXPECT_NEAR(fx.Centre(agent).X, 0.2f, 1e-6f);
    const Vec3d velocity = fx.Reader().TryGet<KinematicState>(agent)->Velocity;
    EXPECT_NEAR(velocity.Z, 0.0f, 1e-6f) << "nothing left pushing into the plane";
    EXPECT_NEAR(velocity.X, 1.0f, 1e-6f);
    EXPECT_EQ(fx.Refusals(CrossingRefusal::NotUpright), 1u);

    fx.Walk(agent, { Vec3d{ 0.2f, 1, 0.3f } });
    EXPECT_EQ(fx.Serial(agent), 0u) << "held again from the plane";
    EXPECT_EQ(fx.Refusals(CrossingRefusal::NotUpright), 2u);
}

TEST(LinkTraversal, AOneWayLinkRefusesTheReverse)
{
    TraversalWorld fx;
    fx.RoomAndHall(DockDirectionAToB);
    const ResolvedLink& door = *fx.Links().Find(kDoor);
    const Vec3d inFront = door.FrameB.Origin + door.FrameB.Normal * 1.0f;
    const EntityId walker = fx.Character(inFront);
    fx.Walk(walker, { door.FrameB.Origin - door.FrameB.Normal * 0.3f });
    EXPECT_EQ(fx.Serial(walker), 0u);
    EXPECT_EQ(fx.Refusals(CrossingRefusal::Direction), 1u);
    EXPECT_GE(ApertureSignedDistance(door.FrameB, fx.Centre(walker)), 0.0f);
}

TEST(LinkTraversal, ADestinationNotResidentHoldsUntilItArrives)
{
    TraversalWorld fx;
    fx.Import(kRoom, Zone({ { kRoomAperture, At(Vec3d{ 0, 1, 0 }) } }));
    fx.Author({ Link(kDoor, kRoom, kRoomAperture, kHall, kHallAperture) });
    fx.Update();
    ASSERT_NE(fx.Links().FindWaiting(kDoor), nullptr);

    const EntityId walker = fx.Character(Vec3d{ 0, 1, -1 });
    EXPECT_TRUE(ApertureClosedTo(fx.Entities(), walker, { kDoor, DockSide::A }));
    fx.Walk(walker, { Vec3d{ 0, 1, 0.3f } });
    EXPECT_EQ(fx.Serial(walker), 0u);
    EXPECT_EQ(fx.Refusals(CrossingRefusal::DestinationNotResident), 1u);
    EXPECT_LT(fx.Centre(walker).Z, 0.0f);

    fx.Import(kHall, Zone({ { kHallAperture, At(Vec3d{ 40, 1, 0 }, 90.0f) } }));
    fx.Update();
    fx.Walk(walker, { Vec3d{ 0, 1, 0.3f } });
    EXPECT_EQ(fx.Serial(walker), 1u) << "the same push crosses once the far side is ready";
}

TEST(LinkTraversal, ADestinationOutsideThePhysicsSetRefuses)
{
    TraversalWorld fx;
    fx.RoomAndHall(DockDirectionBoth, kSeenOnly);
    const EntityId walker = fx.Character(Vec3d{ 0, 1, -1 });
    fx.Walk(walker, { Vec3d{ 0, 1, 0.3f } });
    EXPECT_EQ(fx.Serial(walker), 0u);
    EXPECT_EQ(fx.Refusals(CrossingRefusal::DestinationNoPhysics), 1u);
}

TEST(LinkTraversal, ALinkThatStopsResolvingWhileOverlappingLeavesTheCharacterWhereItIs)
{
    TraversalWorld fx;
    fx.RoomAndHall();
    const EntityId walker = fx.Character(Vec3d{ 0, 1, -1 });
    fx.Walk(walker, { Vec3d{ 0, 1, -0.1f } });
    ASSERT_EQ(fx.Crossing(walker).Phase, CrossingPhase::Overlapping);

    std::vector<EntityId> links;
    fx.Entities().ForEachComponent<WorldLink>([&](EntityId entity, const WorldLink&) { links.push_back(entity); });
    for (EntityId link : links)
        fx.Entities().DestroyEntity(link);
    fx.Update();

    fx.Walk(walker, { Vec3d{ 0, 1, 0.2f } });
    EXPECT_EQ(fx.Crossing(walker).Phase, CrossingPhase::Clear);
    EXPECT_EQ(fx.Serial(walker), 0u) << "no mapping is applied to a link that no longer resolves";
    EXPECT_EQ(fx.Crossings().Stats.Abandoned, 1u);
}

TEST(LinkTraversal, StraightBackThroughTheExitCrossesBackAtOnce)
{
    TraversalWorld fx;
    fx.RoomAndHall();
    const ResolvedLink& door = *fx.Links().Find(kDoor);
    const EntityId walker = fx.Character(Vec3d{ 0.2f, 1, -1 });
    fx.Walk(walker, { Vec3d{ 0.2f, 1, 0.1f } });
    ASSERT_EQ(fx.Serial(walker), 1u);
    ASSERT_EQ(fx.Crossing(walker).Phase, CrossingPhase::Committed);

    fx.Walk(walker, { door.FrameB.Origin - door.FrameB.Normal * 0.1f + door.FrameB.Right * 0.2f });
    EXPECT_EQ(fx.Serial(walker), 2u) << "turned round before clearing the hall's aperture, back into the room";
    EXPECT_EQ(fx.Crossing(walker).Phase, CrossingPhase::Committed);
    EXPECT_EQ(fx.Crossing(walker).Entered, DockSide::B);
    EXPECT_GE(ApertureSignedDistance(door.FrameA, fx.Centre(walker)), ApertureTolerance::ExitSeparation - 1e-5f);
    EXPECT_EQ(fx.Refusals(CrossingRefusal::ReverseBeforeClear), 0u);
    EXPECT_EQ(fx.Crossings().Stats.Commits, 2u);
}

// A crossing places the centre ExitSeparation in front of the exit, so settling
// back by less than that is not a crossing back.
TEST(LinkTraversal, SettlingBackLessThanTheExitSeparationDoesNotCrossBack)
{
    TraversalWorld fx;
    fx.RoomAndHall();
    const ResolvedLink& door = *fx.Links().Find(kDoor);
    const EntityId walker = fx.Character(Vec3d{ 0, 1, -1 });
    fx.Walk(walker, { Vec3d{ 0, 1, 0.1f } });
    ASSERT_EQ(fx.Serial(walker), 1u);
    const Vec3d arrived = fx.Centre(walker);
    const float ahead = ApertureSignedDistance(door.FrameB, arrived);
    ASSERT_GE(ahead, ApertureTolerance::ExitSeparation - 1e-5f);

    for (int jitter = 0; jitter < 10; ++jitter)
        fx.Walk(walker, { arrived - door.FrameB.Normal * (ahead * 0.9f), arrived });
    EXPECT_EQ(fx.Serial(walker), 1u) << "no crossing back and forth";
    EXPECT_EQ(fx.Crossing(walker).Phase, CrossingPhase::Committed);
}

TEST(LinkTraversal, BehindTheExitOutsideTheRectangleItFitsBeforeClearingIsHeld)
{
    TraversalWorld fx;
    fx.RoomAndHall();
    const ResolvedLink& door = *fx.Links().Find(kDoor);
    const EntityId walker = fx.Character(Vec3d{ 0.6f, 1, -1 });
    fx.Walk(walker, { Vec3d{ 0.6f, 1, 0.1f } });
    ASSERT_EQ(fx.Serial(walker), 1u);

    // Along the hall's aperture, then back into the rim band beyond the rectangle the capsule fits.
    const Vec3d along = door.FrameB.Origin + door.FrameB.Normal * 0.02f + door.FrameB.Right * 0.85f;
    const Vec3d rim = door.FrameB.Origin - door.FrameB.Normal * 0.1f + door.FrameB.Right * 0.85f;
    fx.Walk(walker, { along, rim });
    EXPECT_EQ(fx.Serial(walker), 1u);
    EXPECT_EQ(fx.Crossing(walker).Phase, CrossingPhase::Committed);
    EXPECT_EQ(fx.Refusals(CrossingRefusal::ReverseBeforeClear), 1u);
    EXPECT_GE(ApertureSignedDistance(door.FrameB, fx.Centre(walker)), 0.0f);
}

TEST(LinkTraversal, ARemainderThatReachesASecondApertureStopsInFrontOfItAndCrossesNextTick)
{
    TraversalWorld fx;
    // The window faces the hall's exit from a metre in front of it, so a sweep
    // carried out of the hall door runs on into it.
    fx.Import(kRoom, Zone({ { kRoomAperture, At(Vec3d{ 0, 1, 0 }) } }));
    fx.Import(kHall, Zone({ { kHallAperture, At(Vec3d{ 40, 1, 0 }, 90.0f) },
                            { kRoomSecond, At(Vec3d{ 39, 1, 0 }, -90.0f) } }));
    fx.Import(kAnnex, Zone({ { kAnnexAperture, At(Vec3d{ 80, 1, 0 }) } }));
    fx.Author({ Link(kDoor, kRoom, kRoomAperture, kHall, kHallAperture),
                Link(kWindow, kHall, kRoomSecond, kAnnex, kAnnexAperture) });
    fx.Update();
    const ResolvedLink& window = *fx.Links().Find(kWindow);

    const EntityId runner = fx.Character(Vec3d{ 0, 1, -1 });
    fx.Walk(runner, { Vec3d{ 0, 1, 2.0f } });
    EXPECT_EQ(fx.Serial(runner), 1u) << "one hop a tick";
    EXPECT_EQ(fx.Crossing(runner).Link, kDoor);
    EXPECT_EQ(fx.Crossings().Stats.DeferredSecondCrossings, 1u);
    EXPECT_NEAR(ApertureSignedDistance(window.FrameA, fx.Centre(runner)), ApertureTolerance::PlaneSide, 1e-5f)
        << "stopped in front of the window, not tunnelled behind it";

    fx.Walk(runner, { fx.Centre(runner) + Vec3d{ -0.5f, 0, 0 } });
    EXPECT_EQ(fx.Serial(runner), 2u);
    EXPECT_EQ(fx.Crossing(runner).Link, kWindow);
}

TEST(LinkTraversal, TwoAperturesOnTheSourceSegmentTheEarlierWinsOverTheLowerId)
{
    TraversalWorld fx;
    // The window is passed first, a metre before the door, though its id is higher.
    fx.Import(kRoom, Zone({ { kRoomAperture, At(Vec3d{ 0, 1, 0 }) }, { kRoomSecond, At(Vec3d{ 0, 1, -1 }) } }));
    fx.Import(kHall, Zone({ { kHallAperture, At(Vec3d{ 40, 1, 0 }, 90.0f) } }));
    fx.Import(kAnnex, Zone({ { kAnnexAperture, At(Vec3d{ 80, 1, 0 }) } }));
    fx.Author({ Link(kDoor, kRoom, kRoomAperture, kHall, kHallAperture),
                Link(kWindow, kRoom, kRoomSecond, kAnnex, kAnnexAperture) });
    fx.Update();
    const EntityId runner = fx.Character(Vec3d{ 0, 1, -3 });
    fx.Walk(runner, { Vec3d{ 0, 1, 0.5f } });
    EXPECT_EQ(fx.Serial(runner), 1u);
    EXPECT_EQ(fx.Crossing(runner).Link, kWindow);
}

TEST(LinkTraversal, AnApertureJustInFrontOfTheExitIsCrossedWhileTheExitIsStillClearing)
{
    TraversalWorld fx;
    fx.Import(kRoom, Zone({ { kRoomAperture, At(Vec3d{ 0, 1, 0 }) } }));
    fx.Import(kHall, Zone({ { kHallAperture, At(Vec3d{ 40, 1, 0 }, 90.0f) },
                            { kRoomSecond, At(Vec3d{ 39.7f, 1, 0 }, -90.0f) } }));
    fx.Import(kAnnex, Zone({ { kAnnexAperture, At(Vec3d{ 80, 1, 0 }) } }));
    fx.Author({ Link(kDoor, kRoom, kRoomAperture, kHall, kHallAperture),
                Link(kWindow, kHall, kRoomSecond, kAnnex, kAnnexAperture) });
    fx.Update();
    const EntityId walker = fx.Character(Vec3d{ 0, 1, -1 });
    fx.Walk(walker, { Vec3d{ 0, 1, 0.05f } });
    ASSERT_EQ(fx.Crossing(walker).Phase, CrossingPhase::Committed);
    fx.Walk(walker, { fx.Centre(walker) + Vec3d{ -0.3f, 0, 0 } });
    EXPECT_EQ(fx.Serial(walker), 2u) << "inside the exit's hysteresis, the window is not ignored";
    EXPECT_EQ(fx.Crossing(walker).Link, kWindow);
}

TEST(LinkTraversal, ARimBandEntryIsReportedHeldWhenSolidAndCommittedOnceInsideTheFit)
{
    const float band = 1.0f - kRadius + 0.05f;
    {
        TraversalWorld fx;
        fx.RoomAndHall(DockDirectionBoth, kSeenOnly);
        const EntityId walker = fx.Character(Vec3d{ band, 1, -1 });
        fx.Walk(walker, { Vec3d{ band, 1, 0.2f } });
        EXPECT_EQ(fx.Serial(walker), 0u);
        EXPECT_GE(-fx.Centre(walker).Z, 0.0f) << "a solid door is not entered through its rim";
        EXPECT_EQ(fx.Refusals(CrossingRefusal::DestinationNoPhysics), 1u);
        EXPECT_EQ(fx.Crossings().Stats.CentresBehind, 1u);
    }
    {
        TraversalWorld fx;
        fx.RoomAndHall();
        const EntityId walker = fx.Character(Vec3d{ band, 1, -1 });
        fx.Walk(walker, { Vec3d{ band, 1, 0.2f } });
        EXPECT_EQ(fx.Serial(walker), 0u);
        EXPECT_EQ(fx.Crossing(walker).Phase, CrossingPhase::Overlapping);
        EXPECT_EQ(fx.Crossings().Stats.CentresBehind, 1u);
        fx.Walk(walker, { Vec3d{ 0, 1, 0.2f } });
        EXPECT_EQ(fx.Serial(walker), 1u) << "begun in front, so behind the plane inside the fit commits";
    }
}

TEST(LinkTraversal, ACharacterReachingTheBackOfAnApertureMeetsNothingThere)
{
    for (const bool solid : { false, true })
    {
        TraversalWorld fx;
        fx.RoomAndHall(DockDirectionBoth, solid ? kSeenOnly : kPlayed);
        // Behind the room's door (its front is -Z), walking up to and into its plane from the back.
        const EntityId walker = fx.Character(Vec3d{ 0, 1, 1 });
        fx.Walk(walker, { Vec3d{ 0, 1, 0.1f }, Vec3d{ 0, 1, 0.05f }, Vec3d{ 0, 1, 0.08f } });
        EXPECT_EQ(fx.Serial(walker), 0u) << (solid ? "solid" : "open") << ": the back of a door leads nowhere";
        EXPECT_EQ(fx.Crossing(walker).Phase, CrossingPhase::Clear);
        EXPECT_TRUE(Near(fx.Centre(walker), Vec3d{ 0, 1, 0.08f })) << "never pulled through to the front";
    }
}

TEST(LinkTraversal, ARemainderThroughASecondAperturesRimStillStopsInFrontOfIt)
{
    TraversalWorld fx;
    // The window is offset so the carried remainder passes through its rim band,
    // inside its rectangle but outside what the capsule fits.
    fx.Import(kRoom, Zone({ { kRoomAperture, At(Vec3d{ 0, 1, 0 }) } }));
    fx.Import(kHall, Zone({ { kHallAperture, At(Vec3d{ 40, 1, 0 }, 90.0f) },
                            { kRoomSecond, At(Vec3d{ 39, 1, 0.85f }, -90.0f) } }));
    fx.Import(kAnnex, Zone({ { kAnnexAperture, At(Vec3d{ 80, 1, 0 }) } }));
    fx.Author({ Link(kDoor, kRoom, kRoomAperture, kHall, kHallAperture),
                Link(kWindow, kHall, kRoomSecond, kAnnex, kAnnexAperture) });
    fx.Update();
    const ResolvedLink& window = *fx.Links().Find(kWindow);
    const EntityId runner = fx.Character(Vec3d{ 0, 1, -1 });
    fx.Walk(runner, { Vec3d{ 0, 1, 2.0f } });
    ASSERT_EQ(fx.Serial(runner), 1u);
    EXPECT_GE(ApertureSignedDistance(window.FrameA, fx.Centre(runner)), 0.0f) << "never left behind the window's plane";
}

TEST(LinkTraversal, APersistentPawnCrossesWithoutChangingPartition)
{
    TraversalWorld fx;
    fx.RoomAndHall();
    const EntityId pawn = fx.Character(Vec3d{ 0, 1, -1 });
    fx.Walk(pawn, { Vec3d{ 0, 1, 0.2f } });
    ASSERT_EQ(fx.Serial(pawn), 1u);
    EXPECT_EQ(fx.Reader().GetEntityPartition(pawn), PersistentStoragePartition);
    EXPECT_FALSE(IsKeptWithZone(fx.Reader(), pawn));
}

TEST(LinkTraversal, ARuntimeCharacterThatMayCrossBelongsToTheFarZoneAfterward)
{
    TraversalWorld fx;
    fx.RoomAndHall();
    const EntityId visitor = fx.Character(Vec3d{ 0, 1, -1 }, fx.PartitionOf(kRoom));
    fx.Entities().AddComponent<CrossesZones>(visitor);
    fx.Walk(visitor, { Vec3d{ 0, 1, 0.2f } });
    ASSERT_TRUE(fx.Reader().IsAlive(visitor)) << "the same generational id";
    EXPECT_EQ(fx.Serial(visitor), 1u);
    EXPECT_EQ(fx.Reader().GetEntityPartition(visitor), fx.PartitionOf(kHall));
    EXPECT_EQ(fx.Runtime.ZoneOf(visitor), std::optional<ZoneId>(kHall));
    EXPECT_FALSE(IsKeptWithZone(fx.Reader(), visitor)) << "a crossing moves its storage, not what keeps it";
}

TEST(LinkTraversal, ARuntimeCharacterBoundToItsZoneIsHeldAtALinkIntoAnother)
{
    TraversalWorld fx;
    fx.RoomAndHall();
    const EntityId visitor = fx.Character(Vec3d{ 0, 1, -1 }, fx.PartitionOf(kRoom));
    fx.Walk(visitor, { Vec3d{ 0, 1, 0.2f } });
    EXPECT_EQ(fx.Serial(visitor), 0u);
    EXPECT_EQ(fx.Refusals(CrossingRefusal::BoundToZone), 1u);
    EXPECT_EQ(fx.Crossing(visitor).Refusal, CrossingRefusal::BoundToZone);
    EXPECT_EQ(fx.Reader().GetEntityPartition(visitor), fx.PartitionOf(kRoom));
    EXPECT_LT(fx.Centre(visitor).Z, 0.0f) << "held in front of the plane";
}

TEST(LinkTraversal, ACrossingWhoseTransferWouldBeRefusedNeverRelocates)
{
    TraversalWorld fx;
    fx.RoomAndHall();
    const EntityId record = fx.Character(Vec3d{ 0, 1, -1 }, fx.PartitionOf(kRoom));
    fx.Entities().AddComponent<CrossesZones>(record);
    fx.Entities().AddComponent<Held>(record, Held{});
    fx.Walk(record, { Vec3d{ 0, 1, 0.2f } });
    EXPECT_EQ(fx.Serial(record), 0u);
    EXPECT_EQ(fx.Refusals(CrossingRefusal::TransferRefused), 1u);
    EXPECT_EQ(fx.Reader().GetEntityPartition(record), fx.PartitionOf(kRoom));
    EXPECT_LT(fx.Centre(record).Z, 0.0f);
}

TEST(LinkTraversal, AZoneOwnedCharacterNeedsLogicWhereItIsGoing)
{
    TraversalWorld fx;
    fx.RoomAndHall(DockDirectionBoth, kNeighbour);
    const EntityId visitor = fx.Character(Vec3d{ 0, 1, -1 }, fx.PartitionOf(kRoom));
    fx.Entities().AddComponent<CrossesZones>(visitor);
    fx.Walk(visitor, { Vec3d{ 0, 1, 0.2f } });
    EXPECT_EQ(fx.Serial(visitor), 0u);
    EXPECT_EQ(fx.Refusals(CrossingRefusal::DestinationNoLogic), 1u);

    const EntityId pawn = fx.Character(Vec3d{ 0.2f, 1, -1 });
    fx.Walk(pawn, { Vec3d{ 0.2f, 1, 0.2f } });
    EXPECT_EQ(fx.Serial(pawn), 1u) << "a persistent pawn's logic runs wherever it stands";
}

TEST(LinkTraversal, AnAuthoredCharacterThatMayCrossChangesZoneAndItsOriginPointsAtTheHolder)
{
    TraversalWorld fx;
    EntityBuildPackage room = Zone({ { kRoomAperture, At(Vec3d{ 0, 1, 0 }) } });
    const PackageEntityId authored = room.CreateEntity();
    EXPECT_TRUE(room.AddComponent<PersistentIdComponent>(authored, { kAuthoredGuard }));
    EXPECT_TRUE(room.SetPersistentId(authored, kAuthoredGuard));
    fx.Import(kRoom, room, kPlayed, fx.Scope(kRoom));
    fx.Import(kHall, Zone({ { kHallAperture, At(Vec3d{ 40, 1, 0 }, 90.0f) } }), kPlayed, fx.Scope(kHall));
    fx.Author({ Link(kDoor, kRoom, kRoomAperture, kHall, kHallAperture) });
    fx.Update();
    const EntityId guard = fx.Resolve(kAuthoredGuard);
    ASSERT_TRUE(guard.IsValid());
    fx.Embody(guard, Vec3d{ 0, 1, -1 });
    fx.Entities().AddComponent<CrossesZones>(guard);

    fx.Walk(guard, { Vec3d{ 0, 1, 0.2f } });
    EXPECT_EQ(fx.Serial(guard), 1u);
    EXPECT_EQ(fx.Reader().GetEntityPartition(guard), fx.PartitionOf(kHall));
    EXPECT_EQ(fx.Store().MovedHolderOf(fx.Scope(kRoom), kAuthoredGuard), kHall);
    EXPECT_TRUE(fx.Store().MovedMemberOf(fx.Scope(kHall), kAuthoredGuard).has_value());
}

TEST(LinkTraversal, ACharacterBoundToItsZoneCrossesALinkWithinThatZone)
{
    TraversalWorld fx;
    fx.Import(kRoom, Zone({ { kRoomAperture, At(Vec3d{ 0, 1, 0 }) }, { kRoomSecond, At(Vec3d{ 20, 1, 0 }, 90.0f) } }));
    fx.Author({ Link(kDoor, kRoom, kRoomAperture, kRoom, kRoomSecond) });
    fx.Update();
    const EntityId guard = fx.Character(Vec3d{ 0, 1, -1 }, fx.PartitionOf(kRoom));

    fx.Walk(guard, { Vec3d{ 0, 1, 0.2f } });
    EXPECT_EQ(fx.Serial(guard), 1u) << "it stays in the zone that stores it";
    EXPECT_EQ(fx.Refusals(CrossingRefusal::BoundToZone), 0u);
    EXPECT_EQ(fx.Reader().GetEntityPartition(guard), fx.PartitionOf(kRoom));
    EXPECT_NEAR(fx.Centre(guard).X, 20.0f - 0.2f, 0.05f);
}

TEST(LinkTraversal, ACharacterOfOneZoneIsRefusedALinkWithinAnother)
{
    TraversalWorld fx;
    constexpr PersistentEntityId kHallInner{ 0x22 };
    constexpr PersistentEntityId kHallFar{ 0x23 };
    fx.Import(kRoom, Zone({ { kRoomAperture, At(Vec3d{ 0, 1, 0 }) } }));
    fx.Import(kHall, Zone({ { kHallAperture, At(Vec3d{ 40, 1, 0 }, 90.0f) },
                             { kHallInner, At(Vec3d{ 40, 1, 20 }) },
                             { kHallFar, At(Vec3d{ 60, 1, 20 }, 90.0f) } }));
    fx.Author({ Link(kDoor, kRoom, kRoomAperture, kHall, kHallAperture),
                Link(kWindow, kHall, kHallInner, kHall, kHallFar) });
    fx.Update();
    // Stored in the room, standing in the hall's area.
    const EntityId guard = fx.Character(Vec3d{ 40, 1, 19 }, fx.PartitionOf(kRoom));

    fx.Walk(guard, { Vec3d{ 40, 1, 20.2f } });
    EXPECT_EQ(fx.Serial(guard), 0u);
    EXPECT_EQ(fx.Refusals(CrossingRefusal::BoundToZone), 1u)
        << "the link is within one zone, but not the one that stores the guard";
    EXPECT_EQ(fx.Reader().GetEntityPartition(guard), fx.PartitionOf(kRoom));
}

// A save holds what a body is and where it stands, never a crossing in progress.
TEST(LinkTraversal, ACrossingRelocatesAtOnceAndLeavesTheZoneChangeToTheSystemThatOwnsTheRuntime)
{
    TraversalWorld fx;
    fx.RoomAndHall();
    const EntityId visitor = fx.Character(Vec3d{ 0, 1, -1 }, fx.PartitionOf(kRoom));
    fx.Entities().AddComponent<CrossesZones>(visitor);
    const Vec3d to{ 0, 1, 0.2f };
    fx.Entities().TryGet<LocalTransform>(visitor)->Value.Position = to;
    fx.Entities().TryGet<WorldTransform>(visitor)->Value.Position = to;

    AdvanceLinkCrossing(fx.Entities(), nullptr, visitor, Vec3d{ 0, 1, -1 }, to);

    EXPECT_EQ(fx.Serial(visitor), 1u);
    EXPECT_EQ(fx.Reader().GetEntityPartition(visitor), fx.PartitionOf(kRoom)) << "the movement module only relocates";
    ASSERT_EQ(fx.Crossings().Transfers.size(), 1u);
    EXPECT_EQ(fx.Crossings().Transfers.front().Entity, visitor);
    EXPECT_EQ(fx.Crossings().Transfers.front().Destination, kHall);

    fx.Traversal.MoveCrossed();
    EXPECT_EQ(fx.Reader().GetEntityPartition(visitor), fx.PartitionOf(kHall));
    EXPECT_TRUE(fx.Crossings().Transfers.empty());
}

TEST(LinkTraversal, ACrossingCharactersAttachmentAndHeldItemFollowIntoTheFarZone)
{
    TraversalWorld fx;
    World& world = fx.Entities();
    InstallAttachments(world, nullptr);
    InstallInventoryVocabulary(world);
    fx.RoomAndHall();
    const ItemId arrows = world.GetResource<ItemRegistry>().Define("asset://items/arrow.sdata",
                                                                  ItemDefinition{ .Name = "Arrow", .StackMax = 20 });
    const EntityId visitor = fx.Character(Vec3d{ 0, 1, -1 }, fx.PartitionOf(kRoom));
    world.AddComponent<CrossesZones>(visitor);
    world.AddComponent<ItemContainer>(visitor, ItemContainer{});
    (void)Inventory(world, FixedSimTime{}).Give(visitor, arrows, 3);
    SettleHeldRecords(world);
    const EntityId badge = world.CreateEntity(fx.PartitionOf(kRoom));
    const Transform3f origin = Transform3f::Identity();
    world.AddComponent<LocalTransform>(badge, LocalTransform{ origin });
    world.AddComponent<WorldTransform>(badge, WorldTransform{ origin });
    ASSERT_EQ(AttachToOrigin(world, visitor, badge), AttachResult::Attached);
    const std::vector<EntityId> held = ItemsIn(world, visitor);
    ASSERT_EQ(held.size(), 1u);

    fx.Walk(visitor, { Vec3d{ 0, 1, 0.2f } });

    ASSERT_EQ(fx.Serial(visitor), 1u);
    EXPECT_EQ(fx.Reader().GetEntityPartition(visitor), fx.PartitionOf(kHall));
    EXPECT_EQ(fx.Reader().GetEntityPartition(badge), fx.PartitionOf(kHall));
    EXPECT_EQ(fx.Reader().GetEntityPartition(held[0]), fx.PartitionOf(kHall));
}

TEST(LinkTraversal, ACrossingOnAClientJudgesNeitherTheDestinationsLogicNorTheStorageTheAuthorityDecides)
{
    TraversalWorld fx;
    fx.Entities().AddResource<SimulationAuthority>(SimulationAuthority{ .Authoritative = false });
    fx.RoomAndHall(DockDirectionBoth, kNeighbour);
    const EntityId visitor = fx.Character(Vec3d{ 0, 1, -1 }, fx.PartitionOf(kRoom));
    fx.Entities().AddComponent<CrossesZones>(visitor);

    fx.Walk(visitor, { Vec3d{ 0, 1, 0.2f } });

    EXPECT_EQ(fx.Serial(visitor), 1u) << "the destination's logic is the authority's to judge";
    EXPECT_EQ(fx.Refusals(CrossingRefusal::DestinationNoLogic), 0u);
    EXPECT_EQ(fx.Reader().GetEntityPartition(visitor), fx.PartitionOf(kRoom)) << "a client mirrors the zone it is told";
    EXPECT_TRUE(fx.Crossings().Transfers.empty());

    const EntityId bound = fx.Character(Vec3d{ 0.2f, 1, -1 }, fx.PartitionOf(kRoom));
    fx.Walk(bound, { Vec3d{ 0.2f, 1, 0.2f } });
    EXPECT_EQ(fx.Serial(bound), 0u) << "what the entity's own data says holds on a client as on the authority";
    EXPECT_EQ(fx.Refusals(CrossingRefusal::BoundToZone), 1u);
}

// The answer that keeps a floor closed (ApertureClosedTo) must be one the client reaches too.
TEST(LinkTraversal, WhatRefusesOnEveryMachineIsTheSameOnAClientAsOnTheAuthority)
{
    for (const bool authoritative : { true, false })
        for (const ZoneParticipation hall : { kPlayed, kNeighbour, kSeenOnly })
            for (const std::uint32_t directions : { std::uint32_t{ DockDirectionBoth }, std::uint32_t{ DockDirectionBToA } })
            {
                TraversalWorld fx;
                fx.Entities().AddResource<SimulationAuthority>(SimulationAuthority{ .Authoritative = authoritative });
                fx.RoomAndHall(directions, hall);
                const EntityId visitor = fx.Character(Vec3d{ 0, 1, -1 }, fx.PartitionOf(kRoom));
                fx.Entities().AddComponent<CrossesZones>(visitor);
                const EntityId bound = fx.Character(Vec3d{ 0.2f, 1, -1 }, fx.PartitionOf(kRoom));
                const CrossingEnd entered = CrossingEndOf(EndOf(*fx.Links().Find(kDoor), DockSide::A));
                const bool oneWay = directions == DockDirectionBToA;

                EXPECT_EQ(CrossingRefusalEverywhere(fx.Reader(), visitor, entered),
                          oneWay ? CrossingRefusal::Direction : CrossingRefusal::None);
                EXPECT_EQ(CrossingRefusalEverywhere(fx.Reader(), bound, entered),
                          oneWay ? CrossingRefusal::Direction : CrossingRefusal::BoundToZone);
                if (oneWay)
                    continue;
                const CrossingRefusal nowhereToRun =
                    authoritative && !hall.Logic ? CrossingRefusal::DestinationNoLogic : CrossingRefusal::None;
                EXPECT_EQ(AdmitCrossing(fx.Reader(), visitor, entered).Refusal,
                          hall.Physics ? nowhereToRun : CrossingRefusal::DestinationNoPhysics);
            }
}

#ifndef NDEBUG
TEST(LinkTraversal, ACrossingAskedWithNoZoneRulesInstalledFailsLoudly)
{
    TraversalWorld fx;
    fx.RoomAndHall();
    const EntityId walker = fx.Character(Vec3d{ 0, 1, -1 });
    const ResolvedLink& door = *fx.Links().Find(kDoor);
    const CrossingEnd entered = CrossingEndOf(EndOf(door, DockSide::A));
    World bare;
    EXPECT_DEATH((void)AdmitCrossing(bare, walker, entered), "ZoneRules");
}
#endif

TEST(LinkTraversal, ASaveTakenMidCrossingRestoresTheCharacterClearOnItsSideAndItWalksOnThrough)
{
    TraversalWorld fx;
    fx.RoomAndHall();
    const EntityId walker = fx.Character(Vec3d{ 0, 1, -1 });
    fx.Walk(walker, { Vec3d{ 0, 1, -0.2f } });
    ASSERT_EQ(fx.Crossing(walker).Phase, CrossingPhase::Overlapping);

    ComponentSerializerRegistry serializers;
    ComponentRegistrar registrar(nullptr, &serializers, nullptr);
    RegisterEngineComponents(registrar);
    for (const std::string_view key : { "LinkCrossing", "RelocationSerial" })
    {
        const IComponentSerializer* serializer = serializers.FindByJsonKey(key);
        EXPECT_TRUE(serializer == nullptr || serializer->Persistence() != ComponentPersistence::Saved) << key;
    }
    EntityBuildPackage prefab;
    const PackageEntityId root = prefab.CreateEntity();
    EXPECT_TRUE(prefab.AddComponent<CharacterController>(root, CharacterController{ .Radius = kRadius }));
    LoggingProvider logging;
    SceneSerializationContext context{ logging };
    const SceneSpawnOverlay saved = CaptureSpawnOverlay(fx.Reader(), walker, prefab, serializers, context);
    const std::string patch = JsonStringify(saved.RootPatch);
    EXPECT_EQ(patch.find("LinkCrossing"), std::string::npos) << patch;
    EXPECT_EQ(patch.find("RelocationSerial"), std::string::npos) << patch;
    const Vec3d savedAt = fx.Centre(walker);

    // The body the restore builds: its prefab and patch, standing where it was saved.
    TraversalWorld loaded;
    loaded.RoomAndHall();
    const EntityId restored = loaded.Character(savedAt);
    EXPECT_EQ(loaded.Crossing(restored).Phase, CrossingPhase::Clear);
    EXPECT_EQ(loaded.Serial(restored), 0u);

    loaded.Walk(restored, { savedAt + Vec3d{ 0, 0, 0.05f } });
    EXPECT_EQ(loaded.Crossing(restored).Phase, CrossingPhase::Overlapping) << "the next sweep finds the overlap again";
    loaded.Walk(restored, { Vec3d{ 0, 1, 0.2f } });
    EXPECT_EQ(loaded.Serial(restored), 1u) << "and walks on through";
    EXPECT_EQ(loaded.Crossing(restored).Phase, CrossingPhase::Committed);
    EXPECT_NEAR(loaded.Centre(restored).X, 40.0f - 0.2f, 0.05f) << "out of the hall's aperture";
}

TEST(LinkTraversal, ATimeDilatedCharacterCrossesOnTheSameTickAsAnUndilatedOne)
{
    TraversalWorld fx;
    fx.RoomAndHall();
    fx.Entities().SetResource(WorldGravity{ .Strength = 0.0f });
    constexpr float kDt = 1.0f / 60.0f;
    const EntityId undilated = fx.Character(Vec3d{ 0, 1, -1.5f });
    const EntityId dilated = fx.Character(Vec3d{ 0.3f, 1, -1.5f });
    MovementIntent intent;
    intent.WishDir = Vec3d{ 0, 0, 1 };
    int undilatedTick = -1;
    int dilatedTick = -1;
    for (int tick = 0; tick < 600 && (undilatedTick < 0 || dilatedTick < 0); ++tick)
    {
        // Half speed for half the step: the same scaled input.
        StepScaledCharacterTick(fx.Entities(), nullptr, undilated, intent, tick, kDt * 0.5f, kActorTimeOne);
        StepScaledCharacterTick(fx.Entities(), nullptr, dilated, intent, tick, kDt, kActorTimeOne / 2);
        if (undilatedTick < 0 && fx.Serial(undilated) == 1u)
            undilatedTick = tick;
        if (dilatedTick < 0 && fx.Serial(dilated) == 1u)
            dilatedTick = tick;
    }
    ASSERT_GE(undilatedTick, 0) << "the tick runs the crossing after its sweep";
    EXPECT_EQ(undilatedTick, dilatedTick);
    // Side by side through the door, so equally far out of the hall's, which faces -X.
    EXPECT_NEAR(fx.Centre(undilated).X, fx.Centre(dilated).X, 1e-5f);
}

TEST(LinkTraversal, TheSameInputCrossesOnTheSameTickEveryRun)
{
    std::vector<Vec3d> first;
    for (int run = 0; run < 2; ++run)
    {
        TraversalWorld fx;
        fx.RoomAndHall();
        fx.Entities().SetResource(WorldGravity{ .Strength = 0.0f });
        const EntityId walker = fx.Character(Vec3d{ 0.1f, 1, -2 });
        MovementIntent intent;
        intent.WishDir = Vec3d{ 0, 0, 1 };
        std::vector<Vec3d> path;
        for (int tick = 0; tick < 240; ++tick)
        {
            StepCharacterTick(fx.Entities(), nullptr, walker, intent, tick, 1.0f / 60.0f);
            path.push_back(fx.Centre(walker));
        }
        ASSERT_EQ(fx.Serial(walker), 1u);
        if (run == 0)
            first = path;
        else
            for (std::size_t tick = 0; tick < path.size(); ++tick)
                ASSERT_EQ(path[tick], first[tick]) << tick;
    }
}

TEST(LinkTraversalSystemTest, ALinkLostUnderACrossingCharacterPutsItInFrontOfThePlane)
{
    TraversalWorld fx;
    fx.RoomAndHall();
    LinkTraversalSystem system(fx.Runtime, LinkTraversalSystem::Services{});
    const ResolvedLink door = *fx.Links().Find(kDoor);
    const EntityId walker = fx.Character(Vec3d{ 0, 1, -1 });
    fx.Walk(walker, { Vec3d{ 0, 1, 0.1f } });
    system.Drain();
    ASSERT_EQ(system.Straddlers().size(), 1u);
    EXPECT_EQ(system.Straddlers()[0].On, DockSide::B);

    // Pressed a little behind the exit, then the hall goes away under it.
    const Vec3d pressed = door.FrameB.Origin - door.FrameB.Normal * 0.01f;
    fx.Entities().TryGet<LocalTransform>(walker)->Value.Position = pressed;
    fx.Leave(kHall);
    fx.Update();
    system.ResolveVanishedLinks();

    EXPECT_TRUE(system.Straddlers().empty());
    EXPECT_EQ(fx.Crossing(walker).Phase, CrossingPhase::Clear);
    EXPECT_GE(ApertureSignedDistance(door.FrameB, fx.Centre(walker)), 0.0f);
    EXPECT_EQ(fx.Crossings().Stats.ForcedTeardownResolutions, 1u);
}

TEST(LinkTraversalSystemTest, AStraddlerIsForgottenWhenItBacksOutOrIsMovedElsewhere)
{
    TraversalWorld fx;
    fx.RoomAndHall();
    LinkTraversalSystem system(fx.Runtime, LinkTraversalSystem::Services{});
    const EntityId walker = fx.Character(Vec3d{ 0, 1, -1 });
    fx.Walk(walker, { Vec3d{ 0, 1, -0.1f } });
    system.Drain();
    ASSERT_EQ(system.Straddlers().size(), 1u);
    fx.Walk(walker, { Vec3d{ 0, 1, -1 } });
    system.Drain();
    EXPECT_TRUE(system.Straddlers().empty());

    fx.Walk(walker, { Vec3d{ 0, 1, -0.1f } });
    system.Drain();
    ASSERT_EQ(system.Straddlers().size(), 1u);
    ASSERT_EQ(RelocateEntity(fx.Entities(), walker, RigidRelocation{ .Mapping = Transform3f{
                                                                         Vec3d{ 100, 0, 0 }, Quatf::Identity(),
                                                                         Vec3d::One() } })
                  .Outcome,
              RelocationOutcome::Relocated);
    EXPECT_EQ(fx.Crossing(walker).Phase, CrossingPhase::Clear) << "a move from elsewhere ends a crossing";
    system.Drain();
    EXPECT_TRUE(system.Straddlers().empty());
}

namespace
{
}

TEST(LinkTraversalSystemTest, GoingBackBehindTheExitOutsideItsRectangleIsLoggedOncePerAperture)
{
    TraversalWorld fx;
    fx.RoomAndHall();
    LoggingProvider logging;
    CapturedLog& warnings = logging.AddSink<CapturedLog>();
    LinkTraversalSystem::Services services;
    services.Log = &logging.GetLogger<LinkTraversalSystem>();
    LinkTraversalSystem system(fx.Runtime, services);
    const ResolvedLink door = *fx.Links().Find(kDoor);
    const EntityId walker = fx.Character(Vec3d{ 0, 1, -1 });
    fx.Walk(walker, { Vec3d{ 0, 1, 0.1f } });
    system.Drain();
    ASSERT_EQ(fx.Serial(walker), 1u);

    for (int push = 0; push < 3; ++push)
    {
        fx.Walk(walker, { door.FrameB.Origin + door.FrameB.Normal * 0.02f + door.FrameB.Right * 0.85f,
                          door.FrameB.Origin - door.FrameB.Normal * 0.1f + door.FrameB.Right * 0.85f });
        system.Drain();
    }
    EXPECT_EQ(fx.Refusals(CrossingRefusal::ReverseBeforeClear), 3u);
    ASSERT_EQ(warnings.Warnings().size(), 1u);
    EXPECT_NE(warnings.Warnings()[0].find("aperture B"), std::string::npos) << warnings.Warnings()[0];
    EXPECT_NE(warnings.Warnings()[0].find("went back behind it outside the rectangle it fits"), std::string::npos)
        << warnings.Warnings()[0];
}

namespace
{
    WorldPartitionManifest RoomAndHallManifest()
    {
        WorldPartitionManifest manifest;
        manifest.Name = "traversal";
        manifest.StartZone = kRoom;
        constexpr GraphId kGraph{ 0x91 };
        manifest.Graphs.push_back(GraphRecord{ .Id = kGraph, .Name = "graph" });
        for (const auto& [zone, name, x] : { std::tuple{ kRoom, "room", 0.0f }, std::tuple{ kHall, "hall", 40.0f } })
        {
            ZoneHeader header;
            header.Id = zone;
            header.Name = name;
            header.Graph = kGraph;
            header.SceneRef = std::string("levels/") + name + ".sscene";
            header.CookedSceneRef = { AssetType::Scene, std::string("asset://levels/") + name + ".smap" };
            header.Bounds = Aabb3d{ Vec3d{ x - 4, 0, -4 }, Vec3d{ x + 4, 4, 4 } };
            manifest.Zones.push_back(header);
        }
        return manifest;
    }

    LinkTraversalSystem::Services StreamingFrom(WorldPartitionRuntime& partition)
    {
        LinkTraversalSystem::Services services;
        services.Streaming = [&partition] { return &partition; };
        return services;
    }
}

TEST(LinkTraversalSystemTest, AStraddlerLeasesBothZonesUntilItsCrossingEnds)
{
    TraversalWorld fx;
    fx.RoomAndHall();
    WorldPartitionRuntime partition([](const ZoneHeader&) { return ZoneLoadRecipe{}; }, WorldPartitionStreamingConfig{});
    std::string error;
    ASSERT_TRUE(partition.LoadManifest(RoomAndHallManifest(), &error)) << error;
    LinkTraversalSystem system(fx.Runtime, StreamingFrom(partition));

    const EntityId walker = fx.Character(Vec3d{ 0, 1, -1 });
    fx.Walk(walker, { Vec3d{ 0, 1, -0.1f } });
    system.Drain();
    ASSERT_EQ(system.Straddlers().size(), 1u);
    EXPECT_EQ(partition.ParticipationLeaseCount(), 2u);
    EXPECT_EQ(fx.Crossings().Stats.LeaseAcquisitions, 2u);

    fx.Walk(walker, { Vec3d{ 0, 1, -1 } });
    system.Drain();
    EXPECT_EQ(partition.ParticipationLeaseCount(), 0u);
    EXPECT_EQ(fx.Crossings().Stats.LeaseReleases, 2u);

    // A forced teardown takes the leases away; the holder learns it rather than releasing a stale token.
    fx.Walk(walker, { Vec3d{ 0, 1, -0.1f } });
    system.Drain();
    ASSERT_EQ(partition.ParticipationLeaseCount(), 2u);
    EXPECT_EQ(partition.InvalidateParticipationLeases(kHall), 1u);
    system.PollLeases();
    EXPECT_EQ(fx.Crossings().Stats.LeasesLost, 1u);
    fx.Walk(walker, { Vec3d{ 0, 1, -1 } });
    system.Drain();
    EXPECT_EQ(partition.ParticipationLeaseCount(), 0u);
    EXPECT_EQ(fx.Crossings().Stats.LeaseReleases, 3u);
}

TEST(LinkTraversalSystemTest, TheLocalSubjectsCrossingCarriesTheFocusToTheLinksZone)
{
    TraversalWorld fx;
    fx.RoomAndHall();
    WorldPartitionRuntime partition([](const ZoneHeader&) { return ZoneLoadRecipe{}; }, WorldPartitionStreamingConfig{});
    std::string error;
    ASSERT_TRUE(partition.LoadManifest(RoomAndHallManifest(), &error)) << error;
    LinkTraversalSystem system(fx.Runtime, StreamingFrom(partition));

    const EntityId pawn = fx.Character(Vec3d{ 0, 1, -1 });
    (void)SetLocalControlSubject(fx.Entities(), pawn);
    partition.SetFocus(Vec3d{ 0, 1, -1 });
    ASSERT_EQ(partition.FocusZone(), kRoom);

    fx.Walk(pawn, { Vec3d{ 0, 1, 0.2f } });
    system.Drain();
    EXPECT_EQ(partition.FocusZone(), kHall);

    const EntityId stranger = fx.Character(Vec3d{ 0.3f, 1, -1 });
    partition.SetFocus(kRoom);
    fx.Walk(stranger, { Vec3d{ 0.3f, 1, 0.2f } });
    system.Drain();
    EXPECT_EQ(partition.FocusZone(), kRoom) << "a character no focus follows moves no focus";
}

TEST(LinkTraversalSystemTest, AStraddlerWhoseCrossingAlreadyEndedIsNotPushedWhenItsLinkGoes)
{
    TraversalWorld fx;
    fx.RoomAndHall();
    LinkTraversalSystem system(fx.Runtime, LinkTraversalSystem::Services{});
    const EntityId walker = fx.Character(Vec3d{ 0, 1, -1 });
    fx.Walk(walker, { Vec3d{ 0, 1, 0.1f } });
    system.Drain();
    ASSERT_EQ(system.Straddlers().size(), 1u);

    // Carried far off by something else before its table entry was drained, then the hall goes.
    ASSERT_EQ(RelocateEntity(fx.Entities(), walker,
                             RigidRelocation{ .Mapping = Transform3f{ Vec3d{ 100, 0, 0 }, Quatf::Identity(),
                                                                      Vec3d::One() } })
                  .Outcome,
              RelocationOutcome::Relocated);
    const Vec3d away = fx.Centre(walker);
    fx.Leave(kHall);
    fx.Update();
    system.ResolveVanishedLinks();

    EXPECT_TRUE(system.Straddlers().empty());
    EXPECT_TRUE(Near(fx.Centre(walker), away)) << "never pushed along the old link's normal";
    EXPECT_EQ(fx.Crossings().Stats.ForcedTeardownResolutions, 0u);
}

TEST(LinkTraversalSystemTest, ADestroyedStraddlerReleasesItsLeases)
{
    TraversalWorld fx;
    fx.RoomAndHall();
    WorldPartitionRuntime partition([](const ZoneHeader&) { return ZoneLoadRecipe{}; }, WorldPartitionStreamingConfig{});
    std::string error;
    ASSERT_TRUE(partition.LoadManifest(RoomAndHallManifest(), &error)) << error;
    LinkTraversalSystem system(fx.Runtime, StreamingFrom(partition));
    const EntityId walker = fx.Character(Vec3d{ 0, 1, -1 });
    fx.Walk(walker, { Vec3d{ 0, 1, -0.1f } });
    system.Drain();
    ASSERT_EQ(partition.ParticipationLeaseCount(), 2u);

    fx.Entities().DestroyEntity(walker);
    system.Drain();
    EXPECT_TRUE(system.Straddlers().empty());
    EXPECT_EQ(partition.ParticipationLeaseCount(), 0u);
}

TEST(LinkTraversalSystemTest, LeasesFromARuntimeThatWasReplacedAreDroppedNotReleased)
{
    TraversalWorld fx;
    fx.RoomAndHall();
    WorldPartitionRuntime first([](const ZoneHeader&) { return ZoneLoadRecipe{}; }, WorldPartitionStreamingConfig{});
    WorldPartitionRuntime second([](const ZoneHeader&) { return ZoneLoadRecipe{}; }, WorldPartitionStreamingConfig{});
    std::string error;
    ASSERT_TRUE(first.LoadManifest(RoomAndHallManifest(), &error)) << error;
    ASSERT_TRUE(second.LoadManifest(RoomAndHallManifest(), &error)) << error;
    WorldPartitionRuntime* current = &first;
    LinkTraversalSystem::Services services;
    services.Streaming = [&current] { return current; };
    LinkTraversalSystem system(fx.Runtime, services);

    const EntityId walker = fx.Character(Vec3d{ 0, 1, -1 });
    fx.Walk(walker, { Vec3d{ 0, 1, -0.1f } });
    system.Drain();
    ASSERT_EQ(first.ParticipationLeaseCount(), 2u);

    // The second runtime's first leases would reuse the same slots and generations.
    const ParticipationLeaseId held = second.AcquireParticipationLease(kRoom, ZoneParticipation{ .Physics = true });
    current = &second;
    system.PollLeases();
    fx.Walk(walker, { Vec3d{ 0, 1, -1 } });
    system.Drain();
    EXPECT_TRUE(second.IsParticipationLeaseValid(held)) << "a stale id released someone else's lease";
    EXPECT_EQ(second.ParticipationLeaseCount(), 1u);
}

// What judging crossings costs a tick with links resolved: printed and written,
// not asserted. A Debug build's numbers describe the shape, not a budget.
TEST(LinkTraversalBench, Generate)
{
    const char* out = std::getenv("SENCHA_LINK_TRAVERSAL_BENCH_OUT");
    if (out == nullptr)
        GTEST_SKIP() << "set SENCHA_LINK_TRAVERSAL_BENCH_OUT to record the link traversal bench";
    const std::filesystem::path csv(out);
    if (csv.has_parent_path())
        std::filesystem::create_directories(csv.parent_path());
    std::ofstream file(csv);
    file << "links,characters,placement,ticks,ns_per_tick,ns_per_character\n";

    constexpr int kTicks = 200;
    for (const int linkCount : { 0, 4, 16, 64 })
        for (const int characterCount : { 100, 1000 })
            for (const bool straddling : { false, true })
            {
                if (straddling && linkCount == 0)
                    continue;
                TraversalWorld fx;
                EntityBuildPackage room;
                EntityBuildPackage hall;
                std::vector<WorldLink> links;
                for (int link = 0; link < linkCount; ++link)
                {
                    const PersistentEntityId a{ 0x1000u + static_cast<std::uint64_t>(link) };
                    const PersistentEntityId b{ 0x2000u + static_cast<std::uint64_t>(link) };
                    const auto add = [](EntityBuildPackage& package, PersistentEntityId id, const Transform3f& pose) {
                        const PackageEntityId entity = package.CreateEntity();
                        EXPECT_TRUE(package.AddComponent<PersistentIdComponent>(entity, { id }));
                        EXPECT_TRUE(package.SetPersistentId(entity, id));
                        EXPECT_TRUE(package.AddComponent<LocalTransform>(entity, LocalTransform{ pose }));
                        EXPECT_TRUE(package.AddComponent<LinkAperture>(entity, LinkAperture{ Vec2d{ 1.0f, 2.0f } }));
                    };
                    add(room, a, At(Vec3d{ static_cast<float>(link) * 4.0f, 1, 0 }));
                    add(hall, b, At(Vec3d{ 1000.0f + static_cast<float>(link) * 4.0f, 1, 0 }, 90.0f));
                    links.push_back(Link(LinkId{ 0x5000u + static_cast<std::uint64_t>(link) }, kRoom, a, kHall, b));
                }
                fx.Import(kRoom, room);
                fx.Import(kHall, hall);
                EntityBuildPackage authored;
                for (const WorldLink& link : links)
                    EXPECT_TRUE(authored.AddComponent<WorldLink>(authored.CreateEntity(), link));
                ZoneImportError error;
                ASSERT_TRUE(ImportPackageIntoPartition(fx.Entities(), fx.Schema, authored, PersistentStoragePartition,
                                                       ZoneStateScope{}, &error));
                fx.Update();
                ASSERT_EQ(fx.Links().Active().size(), static_cast<std::size_t>(linkCount));

                // Away from every aperture, or each touching one (judged at its own aperture only).
                std::vector<EntityId> characters;
                std::vector<Vec3d> at;
                for (int index = 0; index < characterCount; ++index)
                {
                    const float x = straddling ? static_cast<float>(index % linkCount) * 4.0f
                                               : static_cast<float>(index % 50) * 2.0f;
                    const Vec3d centre{ x, 1, straddling ? -0.1f : -20.0f - static_cast<float>(index / 50) };
                    characters.push_back(fx.Character(centre));
                    at.push_back(centre);
                }
                for (std::size_t index = 0; index < characters.size(); ++index)
                    AdvanceLinkCrossing(fx.Entities(), nullptr, characters[index], at[index], at[index]);
                fx.Crossings().Events.clear();

                const auto start = std::chrono::steady_clock::now();
                for (int tick = 0; tick < kTicks; ++tick)
                    for (std::size_t index = 0; index < characters.size(); ++index)
                        AdvanceLinkCrossing(fx.Entities(), nullptr, characters[index], at[index], at[index]);
                const double ns = static_cast<double>(
                    std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start)
                        .count());
                ASSERT_EQ(fx.Crossings().Stats.Commits, 0u) << "standing still commits nothing";
                const double perTick = ns / kTicks;
                file << linkCount << "," << characterCount << "," << (straddling ? "straddling" : "away") << ","
                     << kTicks << "," << perTick << "," << perTick / characterCount << "\n";
                std::printf("links %d characters %d %s: %.0f ns/tick, %.0f ns/character\n", linkCount, characterCount,
                            straddling ? "straddling" : "away", perTick, perTick / characterCount);
            }
}

TEST(LinkTraversalSystemTest, ANewRuntimeAtTheOldAddressIsStillANewRuntime)
{
    TraversalWorld fx;
    fx.RoomAndHall();
    std::optional<WorldPartitionRuntime> runtime;
    runtime.emplace([](const ZoneHeader&) { return ZoneLoadRecipe{}; }, WorldPartitionStreamingConfig{});
    std::string error;
    ASSERT_TRUE(runtime->LoadManifest(RoomAndHallManifest(), &error)) << error;
    LinkTraversalSystem::Services services;
    services.Streaming = [&runtime] { return runtime.has_value() ? &*runtime : nullptr; };
    LinkTraversalSystem system(fx.Runtime, services);

    const EntityId walker = fx.Character(Vec3d{ 0, 1, -1 });
    fx.Walk(walker, { Vec3d{ 0, 1, -0.1f } });
    system.Drain();
    const WorldPartitionRuntime* before = &*runtime;

    runtime.reset();
    runtime.emplace([](const ZoneHeader&) { return ZoneLoadRecipe{}; }, WorldPartitionStreamingConfig{});
    ASSERT_TRUE(runtime->LoadManifest(RoomAndHallManifest(), &error)) << error;
    ASSERT_EQ(&*runtime, before) << "the replacement lives where the old runtime did";
    const ParticipationLeaseId held = runtime->AcquireParticipationLease(kRoom, ZoneParticipation{ .Physics = true });

    fx.Walk(walker, { Vec3d{ 0, 1, -1 } });
    system.Drain();
    EXPECT_TRUE(runtime->IsParticipationLeaseValid(held)) << "a lease id from the old runtime released a new one's";
    EXPECT_EQ(runtime->ParticipationLeaseCount(), 1u);
}

// Two openings meet at a corner: one still touches the first as its centre goes through the second.
TEST(LinkTraversal, OneThatStillTouchesAnApertureGoesThroughAnotherAllTheSame)
{
    TraversalWorld fx;
    fx.Import(kRoom, Zone({ { kRoomAperture, At(Vec3d{ 0, 1, 0 }) }, { kRoomSecond, At(Vec3d{ 1, 1, -0.9f }, 90.0f) } }));
    fx.Import(kHall, Zone({ { kHallAperture, At(Vec3d{ 40, 1, 0 }, 90.0f) } }));
    fx.Import(kAnnex, Zone({ { kAnnexAperture, At(Vec3d{ 80, 1, 0 }) } }));
    fx.Author({ Link(kDoor, kRoom, kRoomAperture, kHall, kHallAperture),
                Link(kWindow, kRoom, kRoomSecond, kAnnex, kAnnexAperture) });
    fx.Update();
    const EntityId walker = fx.Character(Vec3d{ 0, 1, -0.6f });
    fx.Walk(walker, { Vec3d{ 0.5f, 1, -0.25f } });
    ASSERT_EQ(fx.Crossing(walker).Link, kDoor);
    ASSERT_EQ(fx.Crossing(walker).Phase, CrossingPhase::Overlapping);
    fx.Walk(walker, { Vec3d{ 0.95f, 1, -0.25f }, Vec3d{ 1.1f, 1, -0.25f } });
    EXPECT_EQ(fx.Serial(walker), 1u) << "through the window";
    EXPECT_EQ(fx.Crossing(walker).Link, kWindow);
}
