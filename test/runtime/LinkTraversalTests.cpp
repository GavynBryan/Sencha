// Character traversal through world links, judged one sweep at a time: commit,
// hold, straddle, back out, refusals, zone ownership, and the system's answer to
// a link that goes away. docs/zone/links.md, "Character traversal".

#include <app/LinkTraversalSystem.h>
#include <participant/LocalControl.h>
#include <zone/WorldPartitionManifest.h>
#include <zone/WorldPartitionRuntime.h>
#include <controller/LookOrientation.h>
#include <ecs/WorldComponentSchema.h>
#include <math/Angle.h>
#include <math/geometry/3d/RigidMapping.h>
#include <movement/CharacterTickStep.h>
#include <movement/LinkTraversal.h>
#include <movement/LocomotionMode.h>
#include <movement/MovementIntent.h>
#include <movement/MovementRegistration.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/CharacterMovement.h>
#include <movement/components/LinkCrossing.h>
#include <physics/components/CharacterController.h>
#include <time/ActorTime.h>
#include <world/ComponentRegistrar.h>
#include <world/RuntimeComponentSchema.h>
#include <world/RuntimeWorld.h>
#include <world/build/EntityBuildPackage.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/relocation/Relocation.h>
#include <world/relocation/RelocationSerial.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/transform/TransformComponents.h>
#include <zone/KeptWithZone.h>
#include <zone/ResolvedLinks.h>
#include <zone/WorldConnectionComponents.h>
#include <zone/ZonePackageImporter.h>

#include <gtest/gtest.h>

#include <cmath>
#include <initializer_list>
#include <tuple>
#include <vector>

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
        {
            InstallMovementVocabulary(Entities());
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

        void Import(ZoneId zone, const EntityBuildPackage& package, ZoneParticipation participation = kPlayed)
        {
            ZoneImportError error;
            ASSERT_TRUE(ImportZonePackage(Runtime, Schema, zone, package, participation, &error)) << error.Message;
            FinishResidency();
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
            World& world = Entities();
            const Transform3f pose{ centre, Quatf::Identity(), Vec3d::One() };
            const EntityId character = world.CreateEntity(partition);
            world.AddComponent<LocalTransform>(character, LocalTransform{ pose });
            world.AddComponent<WorldTransform>(character, WorldTransform{ pose });
            world.AddComponent<CharacterController>(character, CharacterController{ .Radius = kRadius });
            world.AddComponent<LookOrientation>(character, LookOrientation{});
            world.AddComponent<CharacterMovement>(
                character, CharacterMovement{ .Mode = world.GetResource<LocomotionModeRegistry>().FreeMode() });
            world.TryGet<SupportState>(character)->Kind = SupportKind::Stable;
            return character;
        }

        // What a sweep from `from` to `to` leaves behind, then the crossing judged on it.
        void Sweep(EntityId character, const Vec3d& from, const Vec3d& to)
        {
            Entities().TryGet<LocalTransform>(character)->Value.Position = to;
            Entities().TryGet<WorldTransform>(character)->Value.Position = to;
            AdvanceLinkCrossing(Entities(), nullptr, character, from, to);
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
        std::uint64_t Refusals(LinkCrossingRefusal reason)
        {
            return Crossings().Stats.Refusals[static_cast<std::size_t>(reason)];
        }

        WorldComponentSchema Schema;
        RuntimeWorld Runtime;
    };

    bool Near(const Vec3d& a, const Vec3d& b, float tolerance = 1e-4f) { return (a - b).Magnitude() < tolerance; }
}

TEST(LinkCrossingPhase, EveryTransitionIsDecidedInOnePlace)
{
    using enum CrossingPhase;
    using enum CrossingContact;
    struct Row
    {
        CrossingPhase From;
        CrossingContact Contact;
        bool Traversable;
        CrossingPhase To;
        CrossingAction Action;
    };
    const Row rows[] = {
        { Clear, Apart, true, Clear, CrossingAction::None },
        { Clear, Touching, true, Overlapping, CrossingAction::None },
        { Clear, CentrePassed, true, Committed, CrossingAction::Commit },
        { Clear, CentrePassed, false, Overlapping, CrossingAction::Hold },
        { Overlapping, Apart, true, Clear, CrossingAction::None },
        { Overlapping, Touching, false, Overlapping, CrossingAction::None },
        { Overlapping, CentrePassed, true, Committed, CrossingAction::Commit },
        { Overlapping, CentrePassed, false, Overlapping, CrossingAction::Hold },
        { Committed, Apart, true, Clear, CrossingAction::None },
        { Committed, Touching, true, Committed, CrossingAction::None },
        { Committed, CentrePassed, true, Committed, CrossingAction::Hold },
    };
    for (const Row& row : rows)
    {
        const CrossingStep step = StepCrossingPhase(row.From, row.Contact, row.Traversable);
        EXPECT_EQ(step.Next, row.To) << static_cast<int>(row.From) << " " << static_cast<int>(row.Contact);
        EXPECT_EQ(step.Action, row.Action) << static_cast<int>(row.From) << " " << static_cast<int>(row.Contact);
    }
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

TEST(LinkTraversal, ALinkThatTiltsUpHoldsACharacterAtThePlane)
{
    TraversalWorld fx;
    fx.Import(kRoom, Zone({ { kRoomAperture, At(Vec3d{ 0, 1, 0 }) } }));
    fx.Import(kHall, Zone({ { kHallAperture, At(Vec3d{ 40, 1, 0 }, 0.0f, 90.0f) } }));
    fx.Author({ Link(kDoor, kRoom, kRoomAperture, kHall, kHallAperture) });
    fx.Update();
    ASSERT_FALSE(fx.Links().Find(kDoor)->Upright);

    const EntityId walker = fx.Character(Vec3d{ 0, 1, -1 });
    fx.Entities().TryGet<KinematicState>(walker)->Velocity = Vec3d{ 1, 0, 3 };
    fx.Walk(walker, { Vec3d{ 0.2f, 1, 0.3f } });
    EXPECT_EQ(fx.Serial(walker), 0u);
    EXPECT_EQ(fx.Crossing(walker).Phase, CrossingPhase::Overlapping);
    EXPECT_NEAR(fx.Centre(walker).Z, -ApertureTolerance::PlaneSide, 1e-6f) << "held in front, sliding along it";
    EXPECT_NEAR(fx.Centre(walker).X, 0.2f, 1e-6f);
    const Vec3d velocity = fx.Reader().TryGet<KinematicState>(walker)->Velocity;
    EXPECT_NEAR(velocity.Z, 0.0f, 1e-6f) << "nothing left pushing into the plane";
    EXPECT_NEAR(velocity.X, 1.0f, 1e-6f);
    EXPECT_EQ(fx.Refusals(LinkCrossingRefusal::NotUpright), 1u);

    fx.Walk(walker, { Vec3d{ 0.2f, 1, 0.3f } });
    EXPECT_EQ(fx.Serial(walker), 0u) << "held again from the plane";
    EXPECT_EQ(fx.Refusals(LinkCrossingRefusal::NotUpright), 2u);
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
    EXPECT_EQ(fx.Refusals(LinkCrossingRefusal::Direction), 1u);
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
    fx.Walk(walker, { Vec3d{ 0, 1, 0.3f } });
    EXPECT_EQ(fx.Serial(walker), 0u);
    EXPECT_EQ(fx.Refusals(LinkCrossingRefusal::DestinationNotResident), 1u);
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
    EXPECT_EQ(fx.Refusals(LinkCrossingRefusal::DestinationNoPhysics), 1u);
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

TEST(LinkTraversal, ReverseBeforeClearingTheExitIsHeldAndAfterwardsCrosses)
{
    TraversalWorld fx;
    fx.RoomAndHall();
    const ResolvedLink& door = *fx.Links().Find(kDoor);
    const EntityId walker = fx.Character(Vec3d{ 0, 1, -1 });
    fx.Walk(walker, { Vec3d{ 0, 1, 0.1f } });
    ASSERT_EQ(fx.Serial(walker), 1u);

    const Vec3d back = door.FrameB.Origin - door.FrameB.Normal * 0.2f;
    fx.Walk(walker, { back });
    EXPECT_EQ(fx.Serial(walker), 1u) << "no double crossing";
    EXPECT_EQ(fx.Crossing(walker).Phase, CrossingPhase::Committed);
    EXPECT_EQ(fx.Refusals(LinkCrossingRefusal::ReverseBeforeClear), 1u);

    fx.Walk(walker, { door.FrameB.Origin + door.FrameB.Normal * 1.0f });
    ASSERT_EQ(fx.Crossing(walker).Phase, CrossingPhase::Clear);
    fx.Walk(walker, { door.FrameB.Origin - door.FrameB.Normal * 0.2f });
    EXPECT_EQ(fx.Serial(walker), 2u) << "the way back, once clear";
    EXPECT_EQ(fx.Crossing(walker).Entered, DockSide::B);
}

TEST(LinkTraversal, TwoAperturesOnOneSegmentCrossOnlyTheEarlier)
{
    TraversalWorld fx;
    // The annex aperture faces the hall's exit from just in front of it, so a
    // sweep carried out of the hall door runs on into it.
    fx.Import(kRoom, Zone({ { kRoomAperture, At(Vec3d{ 0, 1, 0 }) } }));
    fx.Import(kHall, Zone({ { kHallAperture, At(Vec3d{ 40, 1, 0 }, 90.0f) },
                            { kRoomSecond, At(Vec3d{ 39, 1, 0 }, -90.0f) } }));
    fx.Import(kAnnex, Zone({ { kAnnexAperture, At(Vec3d{ 80, 1, 0 }) } }));
    fx.Author({ Link(kDoor, kRoom, kRoomAperture, kHall, kHallAperture),
                Link(kWindow, kHall, kRoomSecond, kAnnex, kAnnexAperture) });
    fx.Update();

    const EntityId runner = fx.Character(Vec3d{ 0, 1, -1 });
    fx.Walk(runner, { Vec3d{ 0, 1, 2.0f } });
    EXPECT_EQ(fx.Serial(runner), 1u) << "one hop a tick";
    EXPECT_EQ(fx.Crossing(runner).Link, kDoor);
    EXPECT_EQ(fx.Crossings().Stats.DeferredSecondCrossings, 1u);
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

TEST(LinkTraversal, ARuntimeZoneOwnedCharacterBelongsToTheFarZoneAfterward)
{
    TraversalWorld fx;
    fx.RoomAndHall();
    const EntityId visitor = fx.Character(Vec3d{ 0, 1, -1 }, fx.PartitionOf(kRoom));
    fx.Walk(visitor, { Vec3d{ 0, 1, 0.2f } });
    ASSERT_TRUE(fx.Reader().IsAlive(visitor)) << "the same generational id";
    EXPECT_EQ(fx.Serial(visitor), 1u);
    EXPECT_EQ(fx.Reader().GetEntityPartition(visitor), fx.PartitionOf(kHall));
    EXPECT_EQ(fx.Runtime.ZoneOf(visitor), std::optional<ZoneId>(kHall));
    EXPECT_TRUE(IsKeptWithZone(fx.Reader(), visitor));
}

TEST(LinkTraversal, AZoneOwnedCharacterNeedsLogicWhereItIsGoing)
{
    TraversalWorld fx;
    fx.RoomAndHall(DockDirectionBoth, kNeighbour);
    const EntityId visitor = fx.Character(Vec3d{ 0, 1, -1 }, fx.PartitionOf(kRoom));
    fx.Walk(visitor, { Vec3d{ 0, 1, 0.2f } });
    EXPECT_EQ(fx.Serial(visitor), 0u);
    EXPECT_EQ(fx.Refusals(LinkCrossingRefusal::DestinationNoLogic), 1u);

    const EntityId pawn = fx.Character(Vec3d{ 0.2f, 1, -1 });
    fx.Walk(pawn, { Vec3d{ 0.2f, 1, 0.2f } });
    EXPECT_EQ(fx.Serial(pawn), 1u) << "a persistent pawn's logic runs wherever it stands";
}

TEST(LinkTraversal, AnAuthoredZoneOwnedCharacterIsRefusedWithItsOwnReason)
{
    TraversalWorld fx;
    fx.RoomAndHall();
    EntityBuildPackage guards;
    const PackageEntityId authored = guards.CreateEntity();
    EXPECT_TRUE(guards.AddComponent<PersistentIdComponent>(authored, { kAuthoredGuard }));
    EXPECT_TRUE(guards.SetPersistentId(authored, kAuthoredGuard));
    ZoneImportError error;
    ASSERT_TRUE(ImportPackageIntoPartition(fx.Entities(), fx.Schema, guards, fx.PartitionOf(kRoom), ZoneStateScope{},
                                           &error))
        << error.Message;
    EntityId guard{};
    fx.Entities().ForEachComponent<PersistentIdComponent>([&](EntityId entity, const PersistentIdComponent& id) {
        if (id.Id == kAuthoredGuard)
            guard = entity;
    });
    ASSERT_TRUE(guard.IsValid());
    World& world = fx.Entities();
    const Transform3f pose{ Vec3d{ 0, 1, -1 }, Quatf::Identity(), Vec3d::One() };
    world.AddComponent<LocalTransform>(guard, LocalTransform{ pose });
    world.AddComponent<WorldTransform>(guard, WorldTransform{ pose });
    world.AddComponent<CharacterController>(guard, CharacterController{ .Radius = kRadius });
    world.AddComponent<CharacterMovement>(
        guard, CharacterMovement{ .Mode = world.GetResource<LocomotionModeRegistry>().FreeMode() });

    fx.Walk(guard, { Vec3d{ 0, 1, 0.2f } });
    EXPECT_EQ(fx.Serial(guard), 0u);
    EXPECT_EQ(fx.Refusals(LinkCrossingRefusal::AuthoredZoneOwned), 1u);
    EXPECT_EQ(world.GetEntityPartition(guard), fx.PartitionOf(kRoom));
}

TEST(LinkTraversal, ATimeDilatedCharacterCrossesOnTheSameTickAsAnUndilatedOne)
{
    TraversalWorld fx;
    fx.RoomAndHall();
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
        StepScaledCharacterTick(fx.Entities(), nullptr, undilated, intent, tick, kDt * 0.5f, kActorTimeOne,
                                Vec3d::Zero(), Vec3d::Up());
        StepScaledCharacterTick(fx.Entities(), nullptr, dilated, intent, tick, kDt, kActorTimeOne / 2, Vec3d::Zero(),
                                Vec3d::Up());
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
        const EntityId walker = fx.Character(Vec3d{ 0.1f, 1, -2 });
        MovementIntent intent;
        intent.WishDir = Vec3d{ 0, 0, 1 };
        std::vector<Vec3d> path;
        for (int tick = 0; tick < 240; ++tick)
        {
            StepCharacterTick(fx.Entities(), nullptr, walker, intent, tick, 1.0f / 60.0f, Vec3d::Zero(), Vec3d::Up());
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
    LinkTraversalSystem system(fx.Entities(), LinkTraversalSystem::Services{});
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
    LinkTraversalSystem system(fx.Entities(), LinkTraversalSystem::Services{});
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
            header.CookedSceneRef = std::string("levels/") + name + ".smap";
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
    LinkTraversalSystem system(fx.Entities(), StreamingFrom(partition));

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
    LinkTraversalSystem system(fx.Entities(), StreamingFrom(partition));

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
