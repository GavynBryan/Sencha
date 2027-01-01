// A character crossing a link with an authority and a predicting owner, and a
// mirror drawing it: docs/plans/networking.md, section 7.5.

#include "../support/AimThroughLink.h"
#include "../support/TurnedUps.h"

#include <app/LinkTraversalSystem.h>
#include <camera/PresentedView.h>
#include <components/CameraComponent.h>
#include <controller/LookOrientation.h>
#include <core/config/EngineConfig.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/WorldComponentSchema.h>
#include <input/InputActionState.h>
#include <input/InputFrame.h>
#include <math/Angle.h>
#include <math/geometry/3d/AimAngles.h>
#include <math/geometry/3d/FacingRotation.h>
#include <math/geometry/3d/RigidMapping.h>
#include <participant/LocalControl.h>
#include <physics/CollisionShape.h>
#include <physics/CollisionShapeCache.h>
#include <physics/LocalCollisionSets.h>
#include <physics/PhysicsWorld.h>
#include <movement/CharacterTickStep.h>
#include <movement/LinkCrossingLog.h>
#include <movement/LocomotionMode.h>
#include <movement/MovementIntent.h>
#include <movement/MovementRegistration.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/CharacterMovement.h>
#include <movement/components/LinkCrossing.h>
#include <net/ClientPrediction.h>
#include <net/NetPlayerCommand.h>
#include <net/NetReplicationComponents.h>
#include <net/NetClientClock.h>
#include <net/PawnCommandCapture.h>
#include <net/PeerCommandRuntime.h>
#include <net/ReplicationInterpolation.h>
#include <net/ReplicationLayout.h>
#include <physics/components/CharacterController.h>
#include <prediction/PawnStateReplay.h>
#include <runtime/RuntimeFrameLoop.h>
#include <time/ActorTime.h>
#include <time/ActorTimeLeases.h>
#include <time/ActorTimeSystem.h>
#include <time/FrameClock.h>
#include <world/ComponentRegistrar.h>
#include <world/RuntimeComponentSchema.h>
#include <world/RuntimeWorld.h>
#include <world/SimulationAuthority.h>
#include <world/GravityFrame.h>
#include <world/WorldGravity.h>
#include <world/build/EntityBuildPackage.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/relocation/Relocation.h>
#include <world/relocation/RelocationSerial.h>
#include <world/relocation/RelocationTurns.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/PresentationLeans.h>
#include <world/transform/PresentationPose.h>
#include <world/transform/TransformHistory.h>
#include <zone/OwnedRay.h>
#include <zone/RecentLinkExits.h>
#include <zone/ResolvedLinks.h>
#include <zone_rules/EngineZoneRules.h>
#include <zone/WorldConnectionComponents.h>
#include <zone/WorldPartitionManifest.h>
#include <zone/WorldPartitionRuntime.h>
#include <zone/ZonePackageImporter.h>

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <algorithm>
#include <cstring>
#include <functional>
#include <memory>
#include <format>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <tuple>
#include <vector>

namespace
{
    constexpr float kDt = 1.0f / 60.0f;
    constexpr ZoneParticipation kPlayed{ .Visible = true, .Physics = true, .Logic = true, .Audio = true };
    constexpr ZoneParticipation kSeenOnly{ .Visible = true };
    constexpr ZoneId kRoom{ 0x81 };
    constexpr ZoneId kHall{ 0x82 };
    constexpr ZoneId kAnnex{ 0x83 };
    constexpr LinkId kDoor{ 0xe1 };
    constexpr PersistentEntityId kRoomAperture{ 0x10 };
    constexpr PersistentEntityId kHallAperture{ 0x20 };
    constexpr PeerId kOwner{ 1 };
    constexpr float kHallHeight = 1.0f;
    constexpr float kLift = 4.0f;
    // Walking +Z through the room's door comes out walking -X from the hall's.
    constexpr float kDoorTurn = -std::numbers::pi_v<float> / 2.0f;

    struct Tables
    {
        Tables()
        {
            ComponentSerializerRegistry serializers;
            ComponentRegistrar registrar(&Schema, &serializers, &Layout);
            RegisterEngineComponents(registrar);
            Schema.Seal();
            Layout.Seal();
        }

        WorldComponentSchema Schema;
        ReplicationLayout Layout;
    };

    EntityBuildPackage ApertureZone(PersistentEntityId id, const Vec3d& position, const Quatf& facing)
    {
        EntityBuildPackage package;
        const PackageEntityId entity = package.CreateEntity();
        EXPECT_TRUE(package.AddComponent<PersistentIdComponent>(entity, { id }));
        EXPECT_TRUE(package.SetPersistentId(entity, id));
        const Transform3f pose{ position, facing, Vec3d::One() };
        EXPECT_TRUE(package.AddComponent<LocalTransform>(entity, LocalTransform{ pose }));
        EXPECT_TRUE(package.AddComponent<LinkAperture>(entity, LinkAperture{ Vec2d{ 1.0f, 2.0f } }));
        return package;
    }

    const Quatf kHallFacing = Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(90.0f));

    // What a game's action consumer does: the wish is the aim's forward.
    Vec3d WishFromYaw(float yaw) { return Quatf::FromAxisAngle(Vec3d::Up(), yaw).RotateVector(Vec3d{ 0, 0, 1 }); }

    // How the level lies and who walks it: everything in it turned by one frame, and time for the pawn running at one
    // rate.
    struct Setting
    {
        Quatf HallFacing = kHallFacing;
        Quatf Stands = Quatf::Identity();
        std::int64_t ScaleQ16 = kActorTimeOne;
        LinkGravity Gravity = LinkGravity::Preserved;
        std::uint32_t Directions = DockDirectionBoth;
    };

    // One machine with the room and the hall joined by the door, and one pawn
    // the owner peer drives, standing in front of the room's door.
    struct Machine : Tables
    {
        Machine(bool authority, ZoneParticipation hall, const Setting& setting)
            : Runtime(Schema)
            , Frame{ setting.Stands }
        {
            const Quatf& turn = setting.Stands;
            World& world = Entities();
            InstallMovementVocabulary(world);
            RegisterEngineZoneRules(world);
            world.SetResource(WorldGravity{ .Strength = 0.0f });
            world.AddResource<ResolvedLinks>();
            Import(kRoom, ApertureZone(kRoomAperture, turn.RotateVector(Vec3d{ 0, 1, 0 }), turn), kPlayed);
            Import(kHall, ApertureZone(kHallAperture, turn.RotateVector(Vec3d{ 40, kHallHeight, 0 }), turn * setting.HallFacing), hall);
            EntityBuildPackage links;
            WorldLink door;
            door.Id = kDoor;
            door.ZoneA = kRoom;
            door.ZoneB = kHall;
            door.EndpointA.Target = kRoomAperture;
            door.EndpointB.Target = kHallAperture;
            door.Gravity = setting.Gravity;
            door.Directions = setting.Directions;
            EXPECT_TRUE(links.AddComponent<WorldLink>(links.CreateEntity(), door));
            ZoneImportError error;
            EXPECT_TRUE(ImportPackageIntoPartition(world, Schema, links, PersistentStoragePartition, ZoneStateScope{},
                                                   &error));
            world.GetResource<ResolvedLinks>().Update(Runtime);
            world.AdvanceFrame();

            const Transform3f pose{ turn.RotateVector(Vec3d{ 0.1f, 1, -2.0f }), turn, Vec3d::One() };
            Pawn = world.CreateEntity(PersistentStoragePartition);
            world.AddComponent<LocalTransform>(Pawn, LocalTransform{ pose });
            world.AddComponent<WorldTransform>(Pawn, WorldTransform{ pose });
            world.AddComponent<WorldTransformHistory>(Pawn, WorldTransformHistory{});
            world.AddComponent<CharacterController>(Pawn, CharacterController{ .Radius = 0.3f });
            world.AddComponent<LookOrientation>(Pawn, LookOrientation{});
            world.AddComponent<NetOwner>(Pawn, NetOwner{ .Peer = kOwner.Value });
            world.AddComponent<CharacterMovement>(
                Pawn, CharacterMovement{ .Mode = world.GetResource<LocomotionModeRegistry>().FreeMode() });
            world.TryGet<SupportState>(Pawn)->Kind = SupportKind::Stable;
            EXPECT_TRUE(SetGravityFrame(world, Pawn, turn, { "test" }));
            if (setting.ScaleQ16 != kActorTimeOne)
            {
                world.AddComponent<ActorTimeLeases>(Pawn, ActorTimeLeases{});
                EXPECT_TRUE(AcquireActorTimeLease(*world.TryGet<ActorTimeLeases>(Pawn), LeaseOwner{ .Entity = Pawn },
                                                  setting.ScaleQ16, 0));
            }

            if (authority)
                world.AddResource<InputActionState>().Configure(1);
            else
                world.AddResource<SimulationAuthority>(SimulationAuthority{ .Authoritative = false });
        }

        void Import(ZoneId zone, const EntityBuildPackage& package, ZoneParticipation participation)
        {
            ZoneImportError error;
            ASSERT_TRUE(ImportZonePackage(Runtime, Schema, zone, package, participation, &error)) << error.Message;
            Runtime.FlushLifecycleRequests();
            (void)Runtime.BeginResidencyProcessing();
            Runtime.FinalizeResidencyProcessing();
        }

        World& Entities() { return Runtime.Entities(); }
        const World& Reader() { return Runtime.Entities(); }
        // Gravity, and a minimum rise out of a floor that is more than a walk's speed gives.
        void LiftArrivalsUnderGravity() { UnderGravity(WorldGravity{}.Strength, kLift); }
        // The machines otherwise run without gravity.
        void UnderGravity(float strength, float minimumExitRise)
        {
            World& world = Entities();
            world.GetResource<WorldGravity>().Strength = strength;
            world.ForEachComponent<WorldLink>(
                [&](EntityId, WorldLink& link) { link.MinimumExitRise = minimumExitRise; });
            world.GetResource<ResolvedLinks>().Update(Runtime);
            world.AdvanceFrame();
        }
        Vec3d Centre() { return Reader().TryGet<LocalTransform>(Pawn)->Value.Position; }
        AimAngles Aim()
        {
            const LookOrientation& look = *Reader().TryGet<LookOrientation>(Pawn);
            return { look.Yaw, look.Pitch };
        }
        float Yaw() { return Aim().Yaw; }
        void LookAlong(const AimAngles& aim)
        {
            ApplyLook(*Entities().TryGet<LookOrientation>(Pawn), aim.Yaw, aim.Pitch);
        }
        std::uint32_t Serial() { return RelocationSerialOf(Reader(), Pawn); }

        // The game's consumer, then the shared step: the live tick on either machine.
        void Step(std::uint64_t tick)
        {
            World& world = Entities();
            MovementIntent& intent = *world.TryGet<MovementIntent>(Pawn);
            intent.WishDir = WishFromYaw(Yaw());
            const MovementIntent sampled = intent;
            StepScaledCharacterTick(world, nullptr, Pawn, sampled, tick, kDt, ActorScaleOnTick(world, Pawn, tick));
            if (DrawFrame)
                DrawFrame(tick);
            ClearFrameRelocations(world);
        }

        RuntimeWorld Runtime;
        GravityFrame Frame;
        EntityId Pawn;
        // At the end of a live tick, with its relocations still recorded.
        std::function<void(std::uint64_t)> DrawFrame;
    };

    struct Owner : Machine
    {
        explicit Owner(ZoneParticipation hall = kPlayed, const Quatf& hallFacing = kHallFacing)
            : Owner(hall, Setting{ .HallFacing = hallFacing })
        {
        }
        Owner(ZoneParticipation hall, const Setting& setting)
            : Machine(false, hall, setting)
        {
            Prediction.Bind(Layout);
            Prediction.SetPredicted(Pawn);
            // Both machines count the same ticks here.
            Clock.SetWantedLead(0);
            Clock.Join(100, 100, 0, kDt);
            Partitions.Add(PersistentStoragePartition);
        }

        // The look pass, the consumer, the capture, the step: one predicted tick.
        PawnCommandTick Tick(std::uint64_t tick, float turn = 0.0f)
        {
            Entities().TryGet<LookOrientation>(Pawn)->Yaw += turn;
            Entities().TryGet<MovementIntent>(Pawn)->WishDir = WishFromYaw(Yaw());
            FixedLogicContext context{ .Config = Config,
                                       .Runtime = Frames,
                                       .Time = FixedSimTime{ .DeltaSeconds = kDt, .TickIndex = tick },
                                       .Entities = Entities(),
                                       .Partitions = Partitions };
            Capture.FixedLogic(context);
            Step(tick);
            return Prediction.Commands().Recent(0);
        }

        // A snapshot of the authority's pawn landing in the shadow, then the reconcile.
        PawnReplayResult Reconcile(Machine& authority, std::uint64_t ack)
        {
            SeedShadowFrom(authority);
            return Replay(ack);
        }

        // What a snapshot carrying the authority's pawn would put in the shadow.
        void SeedShadowFrom(Machine& authority)
        {
            const World& source = authority.Reader();
            for (const ReplicatedComponent& component : Layout.Components())
            {
                if (!component.Predicted)
                    continue;
                const ComponentId column = source.GetComponentIdByType(component.Type);
                if (!source.HasComponent(authority.Pawn, column))
                    continue;
                const std::span<std::byte> bytes = Prediction.AuthoritativeBytes(component.Type);
                std::memcpy(bytes.data(), source.GetComponentRaw(authority.Pawn, column), component.Size);
                Prediction.MarkSeen(component.Type);
            }
            if (!ToldTheTurn)
                ShadowOf<RelocationSerial>().LeanTurn = Quatf::Identity();
        }

        template <typename T>
        T& ShadowOf()
        {
            return *reinterpret_cast<T*>(Prediction.AuthoritativeBytes(ResolveComponentTypeId<T>()).data());
        }

        PawnReplayResult Replay(std::uint64_t ack)
        {
            PawnReplayRequest request;
            request.Entities = &Entities();
            request.Schema = &Schema;
            request.Prediction = &Prediction;
            request.AckTick = ack;
            request.FixedDeltaSeconds = kDt;
            const PawnReplayResult result = ReplayPawnState(request);
            ClearFrameRelocations(Entities());
            return result;
        }

        EngineConfig Config;
        RuntimeFrameLoop Frames;
        StoragePartitionSet Partitions;
        ClientPrediction Prediction;
        NetClientClock Clock;
        PawnCommandCaptureSystem Capture{ Prediction, Clock };
        // Without it the owner is sent what it was before a serial carried a turn.
        bool ToldTheTurn = true;
    };

    struct Datagram
    {
        std::array<std::byte, 256> Bytes{};
        std::size_t Size = 0;

        explicit Datagram(const NetCommandRecord& record)
        {
            NetPlayerCommand command;
            command.RecordCount = 1;
            command.Records[0] = record;
            Bytes[0] = static_cast<std::byte>(NetPayloadKind::Command);
            NetBitWriter writer(std::span<std::byte>(Bytes).subspan(1));
            Size = NetEncodePlayerCommand(command, writer) == 0 ? 0 : 1 + writer.BytesWritten();
        }
    };

    struct Authority : Machine
    {
        Authority(ZoneParticipation hall, const Setting& setting)
            : Machine(true, hall, setting)
        {
        }
        explicit Authority(ZoneParticipation hall = kPlayed, const Quatf& hallFacing = kHallFacing)
            : Authority(hall, Setting{ .HallFacing = hallFacing })
        {
        }

        // A command arriving over the wire and feeding the tick that consumes it.
        void Tick(std::uint64_t tick, const PawnCommandTick& sampled)
        {
            Feed(tick, sampled);
            Step(tick);
        }

        void Feed(std::uint64_t tick, const PawnCommandTick& sampled)
        {
            const Datagram datagram(WireRecordOf(sampled));
            ASSERT_TRUE(Commands.Receive(kOwner, std::span<const std::byte>(datagram.Bytes).subspan(0, datagram.Size)));
            Commands.Feed(Entities(), tick);
        }

        PeerCommandRuntime Commands;
    };

    Vec3d CarryThroughDoor(Machine& machine, const Vec3d& point, std::uint32_t fromSerial, std::uint32_t toSerial)
    {
        const ResolvedLink& door = *machine.Reader().TryGetResource<ResolvedLinks>()->Find(kDoor);
        if (fromSerial == toSerial)
            return point;
        // The pawn starts in the room, so an odd serial has it out of the hall's door.
        return toSerial % 2 == 1 ? door.AToB.TransformPoint(point) : door.BToA.TransformPoint(point);
    }

    // The authority runs each command `latency` ticks after the owner predicted
    // it, and its pawn reaches the owner before the owner's next tick. `nudge`
    // moves the authority's pawn along its own Z, which the owner cannot predict.
    struct Session
    {
        explicit Session(ZoneParticipation authorityHall = kPlayed, const Quatf& hallFacing = kHallFacing)
            : Session(authorityHall, Setting{ .HallFacing = hallFacing })
        {
        }
        Session(ZoneParticipation authorityHall, const Setting& setting)
            : Client(kPlayed, setting)
            , Host(authorityHall, setting)
        {
        }

        void LiftArrivalsUnderGravity()
        {
            Client.LiftArrivalsUnderGravity();
            Host.LiftArrivalsUnderGravity();
        }

        void LookAlong(const AimAngles& aim)
        {
            Client.LookAlong(aim);
            Host.LookAlong(aim);
        }

        void Run(std::uint64_t ticks, std::uint64_t latency, std::uint64_t nudgeTick = ~0ull, float nudge = 0.0f)
        {
            for (std::uint64_t tick = 0; tick < ticks + latency; ++tick)
            {
                if (tick >= latency)
                {
                    const std::uint64_t served = tick - latency;
                    if (served == nudgeTick)
                        Host.Entities().TryGet<LocalTransform>(Host.Pawn)->Value.Position +=
                            FrameToWorld(Host.Frame, Vec3d(0.0f, 0.0f, nudge));
                    const Vec3d before = Host.Centre();
                    const std::uint32_t serialBefore = Host.Serial();
                    Host.Tick(served, Sampled[served]);
                    HostSteps.push_back(Host.Centre() - CarryThroughDoor(Host, before, serialBefore, Host.Serial()));
                    if (HostCrossed < 0 && Host.Serial() == 1u)
                        HostCrossed = static_cast<int>(served);
                    HostAims.push_back(Host.Aim());
                    if (Host.Serial() == 1u)
                        HostHighest = std::max(HostHighest, Host.Centre().Y);

                    if (tick < ticks)
                    {
                        const Vec3d predicted = Client.Centre();
                        const std::uint32_t predictedSerial = Client.Serial();
                        const PawnReplayResult result = Client.Reconcile(Host, Sampled[served].Tick);
                        EXPECT_FALSE(result.Snapped);
                        const Vec3d corrected =
                            CarryThroughDoor(Client, predicted, predictedSerial, Client.Serial());
                        WorstCorrection = std::max(WorstCorrection, (corrected - Client.Centre()).Magnitude());
                        if (predictedSerial != Client.Serial())
                            ++SideChanges;
                    }
                }
                if (tick < ticks)
                {
                    const std::uint32_t serialBefore = Client.Serial();
                    const bool turnBack = TurnBack && OwnerCrossed >= 0 && tick == static_cast<std::uint64_t>(OwnerCrossed) + 1;
                    Sampled.push_back(Client.Tick(tick, turnBack ? std::numbers::pi_v<float> : 0.0f));
                    if (OwnerCrossed < 0 && serialBefore == 0 && Client.Serial() == 1u)
                        OwnerCrossed = static_cast<int>(tick);
                    if (OwnerReturned < 0 && serialBefore == 1 && Client.Serial() == 2u)
                        OwnerReturned = static_cast<int>(tick);
                }
            }
        }

        Owner Client;
        Authority Host;
        std::vector<PawnCommandTick> Sampled;
        std::vector<Vec3d> HostSteps;
        std::vector<AimAngles> HostAims;
        // The owner turns round the tick after it crosses.
        bool TurnBack = false;
        int HostCrossed = -1;
        // Once across.
        float HostHighest = 0.0f;
        int OwnerCrossed = -1;
        int OwnerReturned = -1;
        float WorstCorrection = 0.0f;
        int SideChanges = 0;
    };

    // The tick the unperturbed walk crosses on, and a nudge two ticks before it
    // worth a tick's travel.
    struct Undisturbed
    {
        int Crossing = -1;
        std::uint64_t NudgeTick = 0;
        float Nudge = 0.0f;
    };

    Undisturbed UndisturbedWalk(const AimAngles& aim = {})
    {
        Session session;
        session.LookAlong(aim);
        session.Run(120, 3);
        Undisturbed walk{ .Crossing = session.HostCrossed };
        if (walk.Crossing >= 2)
        {
            walk.NudgeTick = static_cast<std::uint64_t>(walk.Crossing - 2);
            walk.Nudge = session.HostSteps[walk.NudgeTick].Magnitude();
        }
        return walk;
    }
}

TEST(ReplicatedTraversal, ThePredictedCrossingMatchesTheAuthorityWithNoCorrection)
{
    Session session;
    session.Run(160, 3);

    ASSERT_GE(session.HostCrossed, 0) << "the walk reached the door";
    EXPECT_EQ(session.OwnerCrossed, session.HostCrossed);
    EXPECT_EQ(session.SideChanges, 0);
    EXPECT_LT(session.WorstCorrection, 1e-3f);
    EXPECT_EQ(session.Client.Serial(), 1u);
    EXPECT_EQ(session.Client.Prediction.UncarriedRelocations(), 0u);
    // Turned once, by the door, and never again by the replays that re-ran the crossing.
    EXPECT_NEAR(session.Client.Yaw(), kDoorTurn, 1e-5f);
    EXPECT_NEAR(session.Host.Yaw(), kDoorTurn, 1e-5f);
    EXPECT_LT((session.Client.Centre() - session.Host.Centre()).Magnitude(), 1e-3f);
}

TEST(ReplicatedTraversal, TheAuthorityCrossingATickEarlyIsAgreedOnAfterABoundedCorrection)
{
    const Undisturbed walk = UndisturbedWalk();
    ASSERT_GE(walk.Crossing, 2);
    Session session;
    session.Run(160, 4, walk.NudgeTick, walk.Nudge);

    ASSERT_GE(session.HostCrossed, 0);
    EXPECT_LT(session.HostCrossed, session.OwnerCrossed) << "the nudge was meant to make the authority cross first";
    EXPECT_LT(session.WorstCorrection, 1.5f * walk.Nudge) << "the correction is more than the nudge";
    EXPECT_EQ(session.Client.Serial(), 1u);
    EXPECT_NEAR(session.Client.Yaw(), kDoorTurn, 1e-5f);
    EXPECT_NEAR(session.Host.Yaw(), kDoorTurn, 1e-5f);
    EXPECT_LT((session.Client.Centre() - session.Host.Centre()).Magnitude(), 1e-3f);
    EXPECT_EQ(session.Host.Commands.CommandsRunAsSampled(), 0u);
}

TEST(ReplicatedTraversal, TheAuthorityCrossingATickLateIsAgreedOnAfterABoundedCorrection)
{
    const Undisturbed walk = UndisturbedWalk();
    ASSERT_GE(walk.Crossing, 2);
    Session session;
    session.Run(160, 4, walk.NudgeTick, -walk.Nudge);

    ASSERT_GE(session.HostCrossed, 0);
    EXPECT_GT(session.HostCrossed, session.OwnerCrossed) << "the nudge was meant to make the authority cross last";
    EXPECT_LT(session.WorstCorrection, 1.5f * walk.Nudge) << "the correction is more than the nudge";
    EXPECT_EQ(session.Client.Serial(), 1u);
    EXPECT_NEAR(session.Client.Yaw(), kDoorTurn, 1e-5f);
    EXPECT_NEAR(session.Host.Yaw(), kDoorTurn, 1e-5f);
    EXPECT_LT((session.Client.Centre() - session.Host.Centre()).Magnitude(), 1e-3f);
}

TEST(ReplicatedTraversal, ACommandSampledBeforeTheCrossingMovesThePawnTheWayThePlayerMeant)
{
    const Undisturbed walk = UndisturbedWalk();
    Session session;
    session.Run(160, 4, walk.NudgeTick, walk.Nudge);
    ASSERT_LT(session.HostCrossed, session.OwnerCrossed);

    // The tick after the authority crossed ran a command the owner sampled
    // facing the room's door. Out of the hall's door is -X.
    const PawnCommandTick& sampled = session.Sampled[static_cast<std::size_t>(session.HostCrossed + 1)];
    EXPECT_EQ(sampled.Serial, 0u);
    const Vec3d step = session.HostSteps[static_cast<std::size_t>(session.HostCrossed + 1)];
    EXPECT_GT(-step.X, 10.0f * std::abs(step.Z)) << "walked " << step.X << ", " << step.Z;
}

TEST(ReplicatedTraversal, ARefusedCrossingPredictedAsAcceptedIsCorrected)
{
    // The authority's hall has no physics; the owner's does, so it predicts the crossing.
    Session session(kSeenOnly);
    session.Run(200, 3);

    EXPECT_EQ(session.Host.Serial(), 0u);
    EXPECT_GE(session.OwnerCrossed, 0) << "the owner was meant to predict the crossing";
    EXPECT_EQ(session.Client.Serial(), 0u);
    EXPECT_EQ(session.Client.Reader().TryGet<LinkCrossing>(session.Client.Pawn)->Refusal,
              CrossingRefusal::DestinationNoPhysics);
    EXPECT_NEAR(session.Client.Yaw(), 0.0f, 1e-5f) << "the facing the predicted crossing turned is turned back";
    EXPECT_LT((session.Client.Centre() - session.Host.Centre()).Magnitude(), 1e-3f);
    EXPECT_LE(session.SideChanges, 1);
}

namespace
{
    // Which way the pawn walks, in its own axes: these machines walk it backwards from where it aims.
    const Vec3d kTheWayTheyWalk(0.0f, 0.0f, 1.0f);

    // The walls a machine's two doors are set in, and the local collision it has built there.
    struct WallsAtTheDoor
    {
        explicit WallsAtTheDoor(Machine& machine)
        {
            Physics.SetShapeCache(&Shapes);
            const std::span<const ResolvedLink> links = ActiveLinksOf(machine.Reader());
            for (const ApertureFrame& door : { links.front().FrameA, links.front().FrameB })
            {
                const Vec3d half(6.0f, 6.0f, 0.25f);
                BodyDesc wall;
                wall.Shape = CollisionShape::MakeBox(half);
                wall.Position = door.Origin - door.Normal * half.Z;
                wall.Rotation = FacingRotation(door.Normal);
                wall.Layer = CollisionLayer::Static;
                EXPECT_TRUE(Physics.AddBody(wall).IsValid());
            }
            Sets.Reconcile(links);
        }

        void Build() { (void)Sets.BuildPending(); }

        PhysicsWorld Physics;
        CollisionShapeCache Shapes;
        LocalCollisionSets Sets{ Physics, Shapes };
    };

    // From a gun held at `held` in the pawn's own axes.
    RayStart StartOfShot(Machine& machine, const Vec3d& held, const LocalCollisionSets& sets)
    {
        const Transform3f pose = machine.Reader().TryGet<WorldTransform>(machine.Pawn)->Value;
        return RayStartFromOwner(machine.Reader(), machine.Pawn, pose.TransformPoint(held),
                                 pose.Rotation.RotateVector(held.Normalized()), &sets);
    }

    // Where each shot starts that is fired at the end of a live tick of `machine`.
    struct ShotsFired
    {
        ShotsFired(Machine& machine, const Vec3d& held)
            : Walls(machine)
        {
            Walls.Build();
            machine.DrawFrame = [this, &machine, held](std::uint64_t) {
                // As propagation does once the tick has run.
                machine.Entities().TryGet<WorldTransform>(machine.Pawn)->Value =
                    machine.Reader().TryGet<LocalTransform>(machine.Pawn)->Value;
                Starts.push_back(StartOfShot(machine, held, Walls.Sets));
            };
        }

        std::size_t PastTheDoor() const
        {
            return static_cast<std::size_t>(
                std::ranges::count_if(Starts, [](const RayStart& start) { return !start.Past.Hops().empty(); }));
        }

        WallsAtTheDoor Walls;
        std::vector<RayStart> Starts;
    };

    constexpr float kGunLength = 1.2f;

    std::size_t TicksTheyDisagree(const ShotsFired& owner, const ShotsFired& authority)
    {
        std::size_t apart = 0;
        for (std::size_t tick = 0; tick < std::min(owner.Starts.size(), authority.Starts.size()); ++tick)
        {
            const RayStart& guessed = owner.Starts[tick];
            const RayStart& decided = authority.Starts[tick];
            const bool alike = (guessed.Origin - decided.Origin).Magnitude() < 1e-3f
                && (guessed.Direction - decided.Direction).Magnitude() < 1e-3f
                && std::ranges::equal(guessed.Past.Hops(), decided.Past.Hops());
            apart += alike ? 0 : 1;
        }
        return apart;
    }
}

// A gun ahead of them is through the door before they are, and one behind them after. Both machines ask on every tick,
// the owner as it predicts and the authority as it catches up.
TEST(ReplicatedTraversal, TheOwnerGuessesWhereAShotStartsAsTheAuthorityDecidesIt)
{
    for (const std::uint32_t directions : { DockDirectionBoth, DockDirectionAToB })
        for (const Vec3d& held : { kTheWayTheyWalk * kGunLength, kTheWayTheyWalk * -kGunLength })
        {
            SCOPED_TRACE(std::format("directions {}, a gun at {}", directions, held.Z));
            Session session(kPlayed, Setting{ .Directions = directions });
            ShotsFired owner(session.Client, held);
            ShotsFired authority(session.Host, held);
            session.Run(160, 3);
            ASSERT_GE(session.HostCrossed, 0);
            ASSERT_EQ(owner.Starts.size(), authority.Starts.size());
            EXPECT_GT(authority.PastTheDoor(), 0u);
            EXPECT_EQ(TicksTheyDisagree(owner, authority), 0u);
        }
}

namespace
{
    const Vec3d kGunAhead = kTheWayTheyWalk * kGunLength;
    const Vec3d kGunBehind = kTheWayTheyWalk * -kGunLength;
    const Setting kOneWay{ .Directions = DockDirectionAToB };

    void StandWithTheGunThroughTheDoor(Machine& machine)
    {
        const Vec3d muzzle(0.0f, 1.0f, 0.7f);
        const Transform3f pose{ muzzle - kGunAhead, Quatf::Identity(), Vec3d::One() };
        machine.Entities().TryGet<LocalTransform>(machine.Pawn)->Value = pose;
        machine.Entities().TryGet<WorldTransform>(machine.Pawn)->Value = pose;
    }

    std::span<const RecentLinkExit> ExitsOf(Machine& machine)
    {
        const RecentLinkExits* exits = machine.Reader().TryGetResource<RecentLinkExits>();
        return exits != nullptr ? exits->Entries() : std::span<const RecentLinkExit>{};
    }

    // As a frame does before its ticks.
    void PruneExits(Machine& machine)
    {
        if (RecentLinkExits* exits = machine.Entities().TryGetResource<RecentLinkExits>())
            exits->Prune(machine.Reader(), ActiveLinksOf(machine.Reader()));
    }

    // What the pawn is drawn with at the end it came out of: whether its trailing half is cut there, and the view of an
    // eye 0.4 m behind its middle.
    struct DrawnAtTheExit
    {
        explicit DrawnAtTheExit(Machine& machine)
        {
            const World& world = machine.Reader();
            const Transform3f pose = world.TryGet<WorldTransform>(machine.Pawn)->Value;
            HalfIsThrough = IsOpenTo(*world.TryGetResource<ResolvedLinks>()->Find(kDoor), DockSide::B, machine.Pawn,
                                     LinkEntry::Shown, world.TryGetResource<RecentLinkExits>());
            const Transform3f eye{ pose.TransformPoint(kTheWayTheyWalk * -0.4f), pose.Rotation, Vec3d::One() };
            View = PresentCameraView(world, machine.Pawn, CameraComponent{}, 1.0f, eye, machine.Pawn, pose.Position);
        }

        bool HalfIsThrough = false;
        PresentedView View;
    };

    // Both walk, the authority `ahead` metres in front of where the owner has it, until `done`. The last command.
    template <typename Done>
    PawnCommandTick WalkApart(Owner& owner, Authority& authority, float ahead, Done&& done)
    {
        authority.Entities().TryGet<LocalTransform>(authority.Pawn)->Value.Position += kTheWayTheyWalk * ahead;
        PawnCommandTick last;
        for (std::uint64_t tick = 0; tick < 160 && !done(); ++tick)
        {
            last = owner.Tick(tick);
            authority.Tick(tick, last);
        }
        EXPECT_TRUE(done());
        return last;
    }
}

TEST(ReplicatedTraversal, AnOwnerPutOutOfAOneWayEndByACorrectionGuessesWhereAShotStartsAsTheAuthorityDecidesIt)
{
    Owner owner(kPlayed, kOneWay);
    Authority authority(kPlayed, kOneWay);
    ShotsFired guessed(owner, kGunBehind);
    ShotsFired decided(authority, kGunBehind);
    PawnCommandTick last = WalkApart(owner, authority, 0.3f, [&] { return authority.Serial() == 1u; });
    ASSERT_EQ(owner.Serial(), 0u) << "it has not predicted the crossing";
    (void)owner.Reconcile(authority, last.Tick);
    ASSERT_EQ(owner.Serial(), 1u) << "the correction puts it in the hall";
    guessed.Starts.clear();
    decided.Starts.clear();

    int eyesThrough = 0;
    for (int tick = 0; tick < 40; ++tick)
    {
        PruneExits(owner);
        PruneExits(authority);
        last = owner.Tick(last.Tick + 1);
        authority.Tick(last.Tick, last);
        const DrawnAtTheExit drawn(owner);
        const DrawnAtTheExit expected(authority);
        EXPECT_EQ(drawn.HalfIsThrough, expected.HalfIsThrough) << tick;
        EXPECT_EQ(drawn.View.CarriedThrough, expected.View.CarriedThrough) << tick;
        EXPECT_LT((drawn.View.Pose.Position - expected.View.Pose.Position).Magnitude(), 1e-3f) << tick;
        eyesThrough += expected.View.CarriedThrough == kDoor ? 1 : 0;
    }
    EXPECT_GT(decided.PastTheDoor(), 0u);
    EXPECT_GT(eyesThrough, 0);
    EXPECT_EQ(TicksTheyDisagree(guessed, decided), 0u);
    PruneExits(owner);
    EXPECT_TRUE(ExitsOf(owner).empty()) << "it is forgotten once they have walked away";
}

TEST(ReplicatedTraversal, ACorrectionThatTakesACrossingBackForgetsTheExitItRecorded)
{
    Owner owner(kPlayed, kOneWay);
    Authority refuses(kSeenOnly, kOneWay);
    const PawnCommandTick last = WalkApart(owner, refuses, 0.0f, [&] { return owner.Serial() == 1u; });
    ASSERT_EQ(ExitsOf(owner).size(), 1u);
    (void)owner.Reconcile(refuses, last.Tick);
    ASSERT_EQ(owner.Serial(), 0u);
    EXPECT_TRUE(ExitsOf(owner).empty());
}

TEST(ReplicatedTraversal, ReplaysThatMakeACrossingAgainRecordItsExitOnce)
{
    Owner owner(kPlayed, kOneWay);
    owner.SeedShadowFrom(owner);
    std::vector<PawnCommandTick> sampled;
    for (std::uint64_t tick = 1000; tick < 1060 && owner.Serial() == 0u; ++tick)
        sampled.push_back(owner.Tick(tick));
    ASSERT_EQ(owner.Serial(), 1u);
    for (int replay = 0; replay < 3; ++replay)
    {
        ASSERT_EQ(owner.Replay(sampled.front().Tick - 1).TicksReplayed, sampled.size());
        ASSERT_EQ(owner.Serial(), 1u);
        ASSERT_EQ(ExitsOf(owner).size(), 1u) << replay;
        EXPECT_EQ(ExitsOf(owner)[0].Root, owner.Pawn);
        EXPECT_EQ(ExitsOf(owner)[0].Exit, DockSide::B);
    }
}

// What docs/deferred.md records under "Recent exits on clients".
TEST(ReplicatedTraversal, ACorrectionThatComesOnceItsCrossingHasClearedDoesNotSayWhichExitItWas)
{
    Owner owner(kPlayed, kOneWay);
    Authority authority(kPlayed, kOneWay);
    ShotsFired guessed(owner, kGunBehind);
    ShotsFired decided(authority, kGunBehind);
    const auto hasCleared = [&] {
        return authority.Serial() == 1u
            && authority.Reader().TryGet<LinkCrossing>(authority.Pawn)->Phase == CrossingPhase::Clear;
    };
    PawnCommandTick last = WalkApart(owner, authority, 1.0f, hasCleared);
    ASSERT_EQ(owner.Serial(), 0u);
    (void)owner.Reconcile(authority, last.Tick);
    ASSERT_EQ(owner.Serial(), 1u);
    last = owner.Tick(last.Tick + 1);
    authority.Tick(last.Tick, last);
    EXPECT_EQ(decided.Starts.back().Past.Hops().size(), 1u);
    EXPECT_TRUE(guessed.Starts.back().Past.Hops().empty());
}

// What docs/deferred.md records under "Where a client guesses that a shot starts".
TEST(ReplicatedTraversal, AnOwnerThatDoesNotRunTheFarZoneGuessesThatTheShotStaysOnItsSide)
{
    Owner owner(kSeenOnly);
    Authority authority(kPlayed);
    for (Machine* machine : { static_cast<Machine*>(&owner), static_cast<Machine*>(&authority) })
    {
        WallsAtTheDoor walls(*machine);
        walls.Build();
        StandWithTheGunThroughTheDoor(*machine);
        EXPECT_EQ(StartOfShot(*machine, kGunAhead, walls.Sets).Past.Hops().size(), machine == &authority ? 1u : 0u);
    }
}

// The same.
TEST(ReplicatedTraversal, AnOwnerGuessesThatTheShotStaysOnItsSideUntilItHasBuiltTheLinksCollision)
{
    Owner owner;
    WallsAtTheDoor walls(owner);
    StandWithTheGunThroughTheDoor(owner);
    EXPECT_TRUE(StartOfShot(owner, kGunAhead, walls.Sets).Past.Hops().empty());
    walls.Build();
    EXPECT_EQ(StartOfShot(owner, kGunAhead, walls.Sets).Past.Hops().size(), 1u);
}

TEST(ReplicatedTraversal, ReplayAcrossACrossingReproducesTheLiveTicksAndTurnsNothingAgain)
{
    // The owner's live ticks cross; a replay of the same commands from the same
    // start must reach the same place, and leave the aim the live crossing turned.
    Owner owner;
    owner.SeedShadowFrom(owner);
    std::vector<PawnCommandTick> sampled;
    for (std::uint64_t tick = 1000; tick < 1060; ++tick)
        sampled.push_back(owner.Tick(tick));
    ASSERT_EQ(owner.Serial(), 1u);
    const Vec3d lived = owner.Centre();
    ASSERT_NEAR(owner.Yaw(), kDoorTurn, 1e-6f);

    const PawnReplayResult result = owner.Replay(sampled.front().Tick - 1);

    ASSERT_FALSE(result.Snapped);
    EXPECT_EQ(result.TicksReplayed, sampled.size());
    EXPECT_EQ(owner.Serial(), 1u);
    EXPECT_EQ(owner.Centre().X, lived.X);
    EXPECT_EQ(owner.Centre().Y, lived.Y);
    EXPECT_EQ(owner.Centre().Z, lived.Z);
    EXPECT_NEAR(owner.Yaw(), kDoorTurn, 1e-6f) << "the replayed crossing turned the owner's aim a second time";
    EXPECT_EQ(owner.Reader().TryGetResource<FrameRelocations>()->All().size(), 0u)
        << "a replay's relocations are not this frame's";
}

TEST(ReplicatedTraversal, TurningStraightBackIsPredictedAndAgreedOnForBothCrossings)
{
    Session session;
    session.TurnBack = true;
    session.Run(160, 3);

    ASSERT_GE(session.OwnerCrossed, 0);
    EXPECT_EQ(session.Client.Serial(), 2u) << "the owner went straight back into the room";
    EXPECT_EQ(session.Host.Serial(), 2u);
    EXPECT_EQ(session.SideChanges, 0);
    EXPECT_LT(session.WorstCorrection, 1e-3f);
    EXPECT_LT((session.Client.Centre() - session.Host.Centre()).Magnitude(), 1e-3f);
    EXPECT_NEAR(session.Client.Yaw(), session.Host.Yaw(), 1e-5f);
}

TEST(ReplicatedTraversal, ReplayAcrossACrossingAndStraightBackReproducesTheLiveTicks)
{
    // The command ring keeps fewer ticks than the walk to the door, so the replay
    // starts a few ticks before the crossing a first run of the same walk found.
    std::uint64_t crossed = 0;
    {
        Owner scout;
        for (std::uint64_t tick = 1000; crossed == 0 && tick < 1100; ++tick)
            if (scout.Tick(tick); scout.Serial() == 1u)
                crossed = tick;
    }
    ASSERT_NE(crossed, 0u);

    Owner owner;
    const std::uint64_t ack = crossed - 5;
    bool turned = false;
    for (std::uint64_t tick = 1000; tick < crossed + 40; ++tick)
    {
        const bool turnBack = !turned && owner.Serial() == 1u;
        turned = turned || turnBack;
        (void)owner.Tick(tick, turnBack ? std::numbers::pi_v<float> : 0.0f);
        if (tick == ack)
            owner.SeedShadowFrom(owner);
    }
    ASSERT_EQ(owner.Serial(), 2u);
    const Vec3d lived = owner.Centre();
    const float livedYaw = owner.Yaw();

    const PawnReplayResult result = owner.Replay(ack);

    ASSERT_FALSE(result.Snapped);
    EXPECT_EQ(result.TicksReplayed, 44u);
    EXPECT_EQ(owner.Serial(), 2u);
    EXPECT_EQ(owner.Centre().X, lived.X);
    EXPECT_EQ(owner.Centre().Y, lived.Y);
    EXPECT_EQ(owner.Centre().Z, lived.Z);
    EXPECT_NEAR(owner.Yaw(), livedYaw, 1e-6f) << "a replayed crossing turned the owner's aim again";
}

namespace
{
    struct TiltedExit
    {
        const char* Name;
        Quatf Facing;
    };

    Quatf Pitched(float degrees) { return Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(degrees)); }

    TiltedExit AFloor() { return { "a floor", Pitched(90.0f) }; }

    std::array<TiltedExit, 3> TiltedExits()
    {
        return { AFloor(), TiltedExit{ "a ceiling", Pitched(-90.0f) },
                 TiltedExit{ "a wall that leans", kHallFacing * Pitched(35.0f) } };
    }

    // What the room's door, in a wall, turns an aim by.
    Quatf ThroughTheDoor(Machine& machine)
    {
        return aim_through_link::AimRotationOf(*machine.Reader().TryGetResource<ResolvedLinks>()->Find(kDoor), DockSide::A);
    }

    // The pawn walks where its yaw points it, looking any way up or down.
    constexpr AimAngles kAimsIntoTheDoor[] = { {}, { 0.2f, -0.9f }, { -0.2f, 0.7f } };

    // `aim` turned and held within a look's own limits.
    AimAngles LookedThrough(const AimAngles& aim, const Quatf& rotation)
    {
        const LookOrientation look;
        return TurnAim(aim, rotation, { look.MinPitch, look.MaxPitch }).Aim;
    }

    void ExpectSameAim(const AimAngles& aim, const AimAngles& expected, const std::string& what)
    {
        EXPECT_NEAR(std::remainder(aim.Yaw - expected.Yaw, 2.0f * std::numbers::pi_v<float>), 0.0f, 1e-3f) << what;
        EXPECT_NEAR(aim.Pitch, expected.Pitch, 1e-3f) << what;
    }
}

TEST(ReplicatedTraversal, ATiltedCrossingIsAgreedOnWhicheverMachineCrossesFirst)
{
    for (const AimAngles& aim : kAimsIntoTheDoor)
    {
        const Undisturbed walk = UndisturbedWalk(aim);
        ASSERT_GE(walk.Crossing, 2);
        for (const TiltedExit& exit : TiltedExits())
            for (const float ahead : { 0.0f, 1.0f, -1.0f })
            {
                const std::string what = std::format("{}, looking {}, {}, the authority {} ticks ahead", exit.Name,
                                                     aim.Yaw, aim.Pitch, ahead);
                Session session(kPlayed, exit.Facing);
                session.LookAlong(aim);
                session.Run(160, 4, walk.NudgeTick, ahead * walk.Nudge);

                ASSERT_GE(session.HostCrossed, 0) << what;
                EXPECT_EQ(session.OwnerCrossed - session.HostCrossed, static_cast<int>(ahead)) << what;
                EXPECT_LT(session.WorstCorrection, ahead == 0.0f ? 1e-3f : 1.5f * walk.Nudge) << what;
                EXPECT_EQ(session.Client.Serial(), 1u) << what;
                EXPECT_EQ(session.Host.Commands.CommandsRunAsSampled(), 0u) << what;
                EXPECT_LT((session.Client.Centre() - session.Host.Centre()).Magnitude(), 1e-3f) << what;

                const AimAngles turned = LookedThrough(aim, ThroughTheDoor(session.Host));
                EXPECT_NEAR(turned.Pitch, aim.Pitch, 1e-5f) << what;
                ExpectSameAim(session.Client.Aim(), turned, what + ": the owner");
                // Seen by others, the pawn turns on the tick it crosses and no sooner.
                for (int tick = 0; tick < static_cast<int>(session.HostAims.size()); ++tick)
                    ExpectSameAim(session.HostAims[static_cast<std::size_t>(tick)],
                                  tick < session.HostCrossed ? aim : turned,
                                  std::format("{}: the authority, tick {}", what, tick));
            }
    }
}

// Whichever machine crosses first, through the correction and every replay after it.
TEST(ReplicatedTraversal, ThePredictedPawnLeansOnceAndAsItDidBeforeASerialCarriedATurn)
{
    const Undisturbed walk = UndisturbedWalk();
    ASSERT_GE(walk.Crossing, 2);
    for (const float ahead : { 0.0f, 1.0f, -1.0f })
    {
        SCOPED_TRACE(ahead);
        std::vector<Transform3f> drawn[2];
        int leansStarted[2] = {};
        for (const bool told : { true, false })
        {
            Session session(kPlayed, AFloor().Facing);
            Owner& owner = session.Client;
            owner.ToldTheTurn = told;
            LoggingProvider logging;
            bool leaning = false;
            owner.DrawFrame = [&](std::uint64_t tick) {
                World& world = owner.Entities();
                CaptureWorldTransformHistory(world, owner.Partitions, false);
                SetFrameRelocationsTicksRun(world, tick + 1);
                AdvancePresentationLeans(world,
                                         { .DeltaSeconds = kDt,
                                           .Alpha = 1.0,
                                           .SimulationSeconds = static_cast<double>(tick + 1) * kDt },
                                         0.3, logging.GetLogger<PresentationLeans>());
                drawn[told].push_back(PresentationPoseOf(world, owner.Pawn, 1.0));
                const bool leans = IsDrawnLeaning(world, owner.Pawn);
                leansStarted[told] += leans && !leaning ? 1 : 0;
                leaning = leans;
            };
            session.Run(160, 4, walk.NudgeTick, ahead * walk.Nudge);
            ASSERT_EQ(owner.Serial(), 1u);
        }
        ASSERT_EQ(drawn[0].size(), drawn[1].size());
        for (std::size_t tick = 0; tick < drawn[0].size(); ++tick)
            ASSERT_EQ(std::memcmp(&drawn[0][tick], &drawn[1][tick], sizeof(Transform3f)), 0) << tick;
        EXPECT_EQ(leansStarted[0], leansStarted[1]);
        EXPECT_EQ(leansStarted[1], 1);
    }
}

TEST(ReplicatedTraversal, ASlowArrivalRaisedOutOfAFloorIsAgreedOnWhicheverMachineCrossesFirst)
{
    const Undisturbed walk = UndisturbedWalk();
    ASSERT_GE(walk.Crossing, 2);
    const TiltedExit floor = TiltedExits().front();
    for (const float ahead : { 0.0f, 1.0f, -1.0f })
    {
        const std::string what = std::format("the authority {} ticks ahead", ahead);
        Session session(kPlayed, floor.Facing);
        session.LiftArrivalsUnderGravity();
        session.Run(160, 4, walk.NudgeTick, ahead * walk.Nudge);

        ASSERT_GE(session.HostCrossed, 0) << what;
        EXPECT_EQ(session.OwnerCrossed - session.HostCrossed, static_cast<int>(ahead)) << what;
        EXPECT_EQ(session.Client.Serial(), session.Host.Serial()) << what;
        EXPECT_LT((session.Client.Centre() - session.Host.Centre()).Magnitude(), 1e-3f) << what;
        EXPECT_NEAR(session.HostHighest - kHallHeight, kLift, 0.1f) << what;
    }
}

TEST(ReplicatedTraversal, AReplayThroughARaisedArrivalReproducesTheLiveTicks)
{
    Owner owner(kPlayed, TiltedExits().front().Facing);
    owner.LiftArrivalsUnderGravity();
    owner.SeedShadowFrom(owner);
    std::uint64_t first = 0;
    float highest = 0.0f;
    for (std::uint64_t tick = 1000; tick < 1060; ++tick)
    {
        const PawnCommandTick sampled = owner.Tick(tick);
        first = first == 0 ? sampled.Tick : first;
        if (owner.Serial() == 1u)
            highest = std::max(highest, owner.Centre().Y);
    }
    ASSERT_GT(highest - kHallHeight, 3.0f) << "above the 2.5 m a walk's own speed gives";
    const Vec3d lived = owner.Centre();

    ASSERT_FALSE(owner.Replay(first - 1).Snapped);
    EXPECT_EQ(owner.Centre(), lived);
}

TEST(ReplicatedTraversal, ARefusedTiltedCrossingIsTurnedBack)
{
    for (const AimAngles& aim : kAimsIntoTheDoor)
        for (const TiltedExit& exit : TiltedExits())
        {
            Session session(kSeenOnly, exit.Facing);
            session.LookAlong(aim);
            session.Run(200, 3);
            EXPECT_GE(session.OwnerCrossed, 0) << exit.Name << ": the owner was meant to predict the crossing";
            EXPECT_EQ(session.Client.Serial(), 0u) << exit.Name;
            EXPECT_LE(session.SideChanges, 1) << exit.Name;
            EXPECT_LT((session.Client.Centre() - session.Host.Centre()).Magnitude(), 1e-3f) << exit.Name;
            ExpectSameAim(session.Client.Aim(), aim, exit.Name);
        }
}

// Heavy enough that a walk comes up out of the floor and falls back in before the authority has run the first crossing.
TEST(ReplicatedTraversal, OutOfAFloorAndBackInWithinOneRoundTripIsAgreedOn)
{
    constexpr std::uint64_t kLatency = 20;
    const TiltedExit floor = AFloor();
    for (const AimAngles& aim : { AimAngles{}, AimAngles{ 0.05f, -0.9f }, AimAngles{ -0.05f, 0.7f } })
    {
        const Undisturbed walk = UndisturbedWalk(aim);
        for (const float ahead : { 0.0f, 1.0f, -1.0f })
        {
            const std::string what =
                std::format("looking {}, {}, the authority {} ticks ahead", aim.Yaw, aim.Pitch, ahead);
            Session session(kPlayed, floor.Facing);
            session.LookAlong(aim);
            // It had heard from the authority before it set off.
            session.Client.SeedShadowFrom(session.Host);
            for (Machine* machine : { static_cast<Machine*>(&session.Client), static_cast<Machine*>(&session.Host) })
                machine->UnderGravity(100.0f, 0.0f);
            session.Run(140, kLatency, walk.NudgeTick, ahead * walk.Nudge);

            EXPECT_GE(session.Host.Serial(), 2u) << what;
            EXPECT_EQ(session.Client.Serial(), session.Host.Serial()) << what;
            EXPECT_LT(session.OwnerReturned - session.OwnerCrossed, static_cast<int>(kLatency)) << what;
            EXPECT_GT(session.OwnerReturned, session.OwnerCrossed) << what;
            EXPECT_EQ(session.Host.Commands.CommandsRunAsSampled(), 0u) << what;
            EXPECT_EQ(session.Client.Prediction.UncarriedRelocations(), 0u) << what;
            EXPECT_LT((session.Client.Centre() - session.Host.Centre()).Magnitude(), 1e-3f) << what;
            ExpectSameAim(session.Client.Aim(), session.Host.Aim(), what);
        }
    }
}

TEST(ReplicatedTraversal, AReplayAcrossATiltedCrossingReproducesTheLiveTicks)
{
    for (const TiltedExit& exit : TiltedExits())
    {
        Owner owner(kPlayed, exit.Facing);
        owner.SeedShadowFrom(owner);
        std::uint64_t first = 0;
        for (std::uint64_t tick = 1000; tick < 1060; ++tick)
        {
            const PawnCommandTick sampled = owner.Tick(tick);
            first = first == 0 ? sampled.Tick : first;
        }
        ASSERT_EQ(owner.Serial(), 1u) << exit.Name;
        const Vec3d lived = owner.Centre();
        const AimAngles aimed = owner.Aim();

        const PawnReplayResult result = owner.Replay(first - 1);

        ASSERT_FALSE(result.Snapped) << exit.Name;
        EXPECT_EQ(owner.Serial(), 1u) << exit.Name;
        EXPECT_EQ(owner.Centre(), lived) << exit.Name;
        EXPECT_EQ(owner.Aim().Yaw, aimed.Yaw) << exit.Name << ": turned a second time";
        EXPECT_EQ(owner.Aim().Pitch, aimed.Pitch) << exit.Name;
    }
}

namespace
{
    // Two walls, the ceiling and a frame on no axis, each for the traveller's own turned scene.
    std::vector<TurnedUp> FramesCrossedIn()
    {
        const std::vector<TurnedUp> all = TurnsOntoAnything();
        std::vector<TurnedUp> frames{ all[0], all[3], all[4], all.back() };
        for (TurnedUp& frame : frames)
            frame.Rotation = *CanonicalGravityFrame(frame.Rotation);
        return frames;
    }

    // How the hall's door faces, in the traveller's own axes, when the link turns the World by `worldTurn`.
    Quatf FacingWhenTheWorldTurnsBy(const Quatf& worldTurn, const Quatf& stands)
    {
        const Quatf outOfTheDoor = Quatf::FromAxisAngle(Vec3d::Up(), std::numbers::pi_v<float>);
        return stands.Conjugate() * worldTurn * stands * outOfTheDoor;
    }

    constexpr const char* kOrdinaryDoorway = "an ordinary doorway of the World's";

    // The doors a wall-walker meets: those of the turned scene, and one that is upright in the World and is not to them.
    std::vector<TiltedExit> ExitsOf(const Quatf& stands)
    {
        const std::array<TiltedExit, 3> tilted = TiltedExits();
        std::vector<TiltedExit> exits(tilted.begin(), tilted.end());
        exits.push_back({ kOrdinaryDoorway, FacingWhenTheWorldTurnsBy(Quatf::FromAxisAngle(Vec3d::Up(), 1.1f), stands) });
        exits.push_back({ "a doorway upright to them", kHallFacing });
        return exits;
    }

    void ExpectTheSameWalk(Session& wall, Session& floor, const std::string& what)
    {
        EXPECT_EQ(wall.HostCrossed, floor.HostCrossed) << what;
        EXPECT_EQ(wall.OwnerCrossed, floor.OwnerCrossed) << what;
        EXPECT_EQ(wall.SideChanges, floor.SideChanges) << what;
        EXPECT_EQ(wall.Client.Serial(), floor.Client.Serial()) << what;
        EXPECT_EQ(wall.Host.Commands.CommandsRunAsSampled(), 0u) << what;
        EXPECT_EQ(wall.Client.Prediction.UncarriedRelocations(), 0u) << what;
        ExpectSameAim(wall.Client.Aim(), floor.Client.Aim(), what + ": the owner");
        ASSERT_EQ(wall.HostAims.size(), floor.HostAims.size()) << what;
        for (std::size_t tick = 0; tick < wall.HostAims.size(); ++tick)
            ExpectSameAim(wall.HostAims[tick], floor.HostAims[tick], std::format("{}: the authority, tick {}", what, tick));
        const Vec3d owner = WorldToFrame(wall.Client.Frame, wall.Client.Centre());
        EXPECT_LT((owner - floor.Client.Centre()).Magnitude(), 5e-3f) << what;
        EXPECT_LT((wall.Client.Centre() - wall.Host.Centre()).Magnitude(), 1e-3f) << what;
    }
}

TEST(ReplicatedTraversal, OnAWallACrossingIsAgreedOnAsOnTheFloorWhicheverMachineCrossesFirst)
{
    for (const AimAngles& aim : kAimsIntoTheDoor)
    {
        const Undisturbed walk = UndisturbedWalk(aim);
        ASSERT_GE(walk.Crossing, 2);
        for (const TurnedUp& stands : FramesCrossedIn())
            for (const TiltedExit& exit : ExitsOf(stands.Rotation))
                for (const std::int64_t scale : { kActorTimeOne, kActorTimeOne / 2, 2 * kActorTimeOne })
                    for (const float ahead : { 0.0f, 1.0f, -1.0f })
                    {
                        const std::string what = std::format("{}, {}, looking {}, {}, time at {}, the authority {} ticks ahead",
                                                             stands.Name, exit.Name, aim.Yaw, aim.Pitch, scale, ahead);
                        const auto run = [&](const Quatf& frame) {
                            auto session = std::make_unique<Session>(
                                kPlayed, Setting{ .HallFacing = exit.Facing, .Stands = frame, .ScaleQ16 = scale });
                            session->LookAlong(aim);
                            session->Run(220, 4, walk.NudgeTick, ahead * walk.Nudge);
                            return session;
                        };
                        const std::unique_ptr<Session> floor = run(Quatf::Identity());
                        ASSERT_GE(floor->HostCrossed, 0) << what;
                        ASSERT_EQ(floor->Client.Serial(), 1u) << what;
                        ExpectTheSameWalk(*run(stands.Rotation), *floor, what);
                        if (HasFailure())
                            return;
                    }
    }
}

TEST(ReplicatedTraversal, OnAWallARefusedCrossingIsTurnedBack)
{
    for (const TurnedUp& stands : FramesCrossedIn())
        for (const TiltedExit& exit : ExitsOf(stands.Rotation))
            for (const AimAngles& aim : kAimsIntoTheDoor)
            {
                const std::string what = stands.Name + ", " + exit.Name;
                Session session(kSeenOnly, Setting{ .HallFacing = exit.Facing, .Stands = stands.Rotation });
                session.LookAlong(aim);
                session.Run(200, 3);
                EXPECT_GE(session.OwnerCrossed, 0) << what << ": the owner was meant to predict the crossing";
                EXPECT_EQ(session.Client.Serial(), 0u) << what;
                EXPECT_LT((session.Client.Centre() - session.Host.Centre()).Magnitude(), 1e-3f) << what;
                ExpectSameAim(session.Client.Aim(), aim, what);
                if (exit.Name == kOrdinaryDoorway)
                {
                    const ResolvedLink& door = *session.Host.Reader().TryGetResource<ResolvedLinks>()->Find(kDoor);
                    EXPECT_TRUE(KeepsWorldUp(door.AToB.Rotation)) << what;
                    EXPECT_FALSE(KeepsUp(door.AToB.Rotation, UpOf(session.Host.Frame)) && stands.Name != "onto the ceiling")
                        << what << ": it tilts whoever stands on a wall";
                }
            }
}

TEST(ReplicatedTraversal, OnAWallAReplayAcrossACrossingReproducesTheLiveTicks)
{
    for (const TurnedUp& stands : FramesCrossedIn())
        for (const TiltedExit& exit : ExitsOf(stands.Rotation))
            for (const std::int64_t scale : { kActorTimeOne, kActorTimeOne / 2, 2 * kActorTimeOne })
            {
                const std::string what = std::format("{}, {}, time at {}", stands.Name, exit.Name, scale);
                Owner owner(kPlayed, Setting{ .HallFacing = exit.Facing, .Stands = stands.Rotation, .ScaleQ16 = scale });
                // Two metres at half speed takes longer than the commands kept, so it starts nearer.
                owner.Entities().TryGet<LocalTransform>(owner.Pawn)->Value.Position +=
                    FrameToWorld(owner.Frame, Vec3d(0.0f, 0.0f, 1.2f));
                owner.SeedShadowFrom(owner);
                std::uint64_t first = 0;
                for (std::uint64_t tick = 1000; tick < 1060; ++tick)
                {
                    const PawnCommandTick sampled = owner.Tick(tick);
                    first = first == 0 ? sampled.Tick : first;
                }
                ASSERT_EQ(owner.Serial(), 1u) << what;
                const Vec3d lived = owner.Centre();
                const AimAngles aimed = owner.Aim();
                ASSERT_FALSE(owner.Replay(first - 1).Snapped) << what;
                EXPECT_EQ(owner.Serial(), 1u) << what;
                EXPECT_EQ(owner.Centre(), lived) << what;
                EXPECT_EQ(owner.Aim().Yaw, aimed.Yaw) << what;
                EXPECT_EQ(owner.Aim().Pitch, aimed.Pitch) << what;
            }
}

//=============================================================================
// A link that carries gravity
//=============================================================================

namespace
{
    // The link turns this pawn's gravity as the exit is turned to the door it walks in by.
    Setting CarryingTo(const TiltedExit& exit, const Quatf& stands = Quatf::Identity(), std::int64_t scale = kActorTimeOne)
    {
        return { .HallFacing = exit.Facing, .Stands = stands, .ScaleQ16 = scale, .Gravity = LinkGravity::Carried };
    }

    std::vector<TiltedExit> ExitsCarriedTo()
    {
        const std::array<TiltedExit, 3> tilted = TiltedExits();
        std::vector<TiltedExit> exits(tilted.begin(), tilted.end());
        exits.push_back({ "a doorway on its side", kHallFacing * Quatf::FromAxisAngle(Vec3d::Forward(), ToRadians(90.0f)) });
        return exits;
    }

    GravityFrame FrameOf(Machine& machine) { return GravityFrameOf(machine.Reader(), machine.Pawn); }
    GravityFrame FramePastTheDoor(Machine& machine)
    {
        const ResolvedLink& door = *machine.Reader().TryGetResource<ResolvedLinks>()->Find(kDoor);
        return CarriedGravityFrame(machine.Frame, door.AToB.Rotation);
    }
}

// Nothing they measure turns, so a command needs no turning however far apart the two machines cross.
TEST(ReplicatedTraversal, ACrossingThatCarriesGravityIsAgreedOnWhicheverMachineCrossesFirst)
{
    for (const AimAngles& aim : kAimsIntoTheDoor)
    {
        const Undisturbed walk = UndisturbedWalk(aim);
        ASSERT_GE(walk.Crossing, 2);
        for (const TiltedExit& exit : ExitsCarriedTo())
            for (const Quatf& stands : { Quatf::Identity(), FramesCrossedIn().back().Rotation })
                for (const std::int64_t scale : { kActorTimeOne, kActorTimeOne / 2, 2 * kActorTimeOne })
                    for (const float ahead : { 0.0f, 1.0f, -1.0f })
                    {
                        const std::string what = std::format("{}, looking {}, {}, time at {}, the authority {} ticks ahead",
                                                             exit.Name, aim.Yaw, aim.Pitch, scale, ahead);
                        Session session(kPlayed, CarryingTo(exit, stands, scale));
                        session.LookAlong(aim);
                        session.Run(220, 4, walk.NudgeTick, ahead * walk.Nudge);

                        ASSERT_GE(session.HostCrossed, 0) << what;
                        EXPECT_EQ(session.Client.Serial(), 1u) << what;
                        const GravityFrame past = FramePastTheDoor(session.Host);
                        EXPECT_TRUE(SameFrameBytes(FrameOf(session.Host), past)) << what;
                        EXPECT_TRUE(SameFrameBytes(FrameOf(session.Client), past)) << what;
                        EXPECT_LT(session.WorstCorrection, ahead == 0.0f ? 1e-3f : 1.5f * walk.Nudge) << what;
                        EXPECT_LT((session.Client.Centre() - session.Host.Centre()).Magnitude(), 1e-3f) << what;
                        EXPECT_EQ(session.Host.Commands.CommandsRunAsSampled(), 0u) << what;
                        EXPECT_EQ(session.Client.Prediction.UncarriedRelocations(), 0u) << what;
                        ExpectSameAim(session.Client.Aim(), aim, what);
                        for (const AimAngles& aimed : session.HostAims)
                            ExpectSameAim(aimed, aim, what + ": the authority");
                        // It walks on the way it wishes, along whatever is now its floor.
                        const Vec3d onwards = WorldToFrame(past, session.HostSteps.back()).Normalized();
                        EXPECT_LT((onwards - WishFromYaw(aim.Yaw)).Magnitude(), 0.02f) << what;
                        if (HasFailure())
                            return;
                    }
    }
}

TEST(ReplicatedTraversal, ARefusedCrossingThatWouldCarryGravityGivesItBack)
{
    for (const TiltedExit& exit : ExitsCarriedTo())
    {
        Session session(kSeenOnly, CarryingTo(exit));
        session.Run(200, 3);
        EXPECT_GE(session.OwnerCrossed, 0) << exit.Name << ": the owner was meant to predict the crossing";
        EXPECT_EQ(session.Client.Serial(), 0u) << exit.Name;
        EXPECT_TRUE(SameFrameBytes(FrameOf(session.Client), GravityFrame{})) << exit.Name;
        EXPECT_LE(session.SideChanges, 1) << exit.Name;
        EXPECT_LT((session.Client.Centre() - session.Host.Centre()).Magnitude(), 1e-3f) << exit.Name;
        ExpectSameAim(session.Client.Aim(), {}, exit.Name);
    }
}

TEST(ReplicatedTraversal, ThereAndStraightBackThroughOneThatCarriesGravityIsAgreedOn)
{
    for (const TiltedExit& exit : ExitsCarriedTo())
    {
        Session session(kPlayed, CarryingTo(exit));
        session.TurnBack = true;
        session.Run(160, 3);
        EXPECT_EQ(session.Client.Serial(), 2u) << exit.Name;
        EXPECT_EQ(session.Host.Serial(), 2u) << exit.Name;
        EXPECT_TRUE(SameFrameBytes(FrameOf(session.Client), GravityFrame{})) << exit.Name;
        EXPECT_TRUE(SameFrameBytes(FrameOf(session.Host), GravityFrame{})) << exit.Name;
        EXPECT_LT(session.WorstCorrection, 1e-3f) << exit.Name;
        ExpectSameAim(session.Client.Aim(), session.Host.Aim(), exit.Name);
    }
}

TEST(ReplicatedTraversal, AReplayAcrossACrossingThatCarriesGravityReproducesTheLiveTicks)
{
    for (const TiltedExit& exit : ExitsCarriedTo())
        for (const std::int64_t scale : { kActorTimeOne, 2 * kActorTimeOne })
        {
            Owner owner(kPlayed, CarryingTo(exit, Quatf::Identity(), scale));
            owner.SeedShadowFrom(owner);
            std::uint64_t first = 0;
            for (std::uint64_t tick = 1000; tick < 1060; ++tick)
            {
                const PawnCommandTick sampled = owner.Tick(tick);
                first = first == 0 ? sampled.Tick : first;
            }
            ASSERT_EQ(owner.Serial(), 1u) << exit.Name;
            const Vec3d lived = owner.Centre();
            const AimAngles aimed = owner.Aim();
            const GravityFrame frame = FrameOf(owner);

            const PawnReplayResult result = owner.Replay(first - 1);

            ASSERT_FALSE(result.Snapped) << exit.Name;
            EXPECT_EQ(result.TicksReplayed, 60u) << exit.Name;
            EXPECT_EQ(owner.Serial(), 1u) << exit.Name;
            EXPECT_EQ(owner.Centre(), lived) << exit.Name;
            EXPECT_TRUE(SameFrameBytes(FrameOf(owner), frame)) << exit.Name;
            EXPECT_EQ(owner.Aim().Yaw, aimed.Yaw) << exit.Name;
            EXPECT_EQ(owner.Aim().Pitch, aimed.Pitch) << exit.Name;
        }
}

// A correction leaves nothing coming upright either: neither machine's crossing tilted anyone against themselves.
TEST(ReplicatedTraversal, ThePredictedPawnNeverLeansFromACrossingThatCarriesGravity)
{
    const Undisturbed walk = UndisturbedWalk();
    ASSERT_GE(walk.Crossing, 2);
    for (const TiltedExit& exit : ExitsCarriedTo())
        for (const float ahead : { 0.0f, 1.0f, -1.0f })
        {
            const std::string what = std::format("{}, the authority {} ticks ahead", exit.Name, ahead);
            Session session(kPlayed, CarryingTo(exit));
            Owner& owner = session.Client;
            LoggingProvider logging;
            owner.DrawFrame = [&](std::uint64_t tick) {
                World& world = owner.Entities();
                CaptureWorldTransformHistory(world, owner.Partitions, false);
                SetFrameRelocationsTicksRun(world, tick + 1);
                for (const double alpha : { 0.0, 0.3, 0.6, 1.0 })
                {
                    AdvancePresentationLeans(world,
                                             { .DeltaSeconds = kDt,
                                               .Alpha = alpha,
                                               .SimulationSeconds = (static_cast<double>(tick) + alpha) * kDt },
                                             0.3, logging.GetLogger<PresentationLeans>());
                    EXPECT_FALSE(IsDrawnLeaning(world, owner.Pawn)) << what << ", tick " << tick;
                    EXPECT_FALSE(IsDrawnBeforeTiltingCrossing(world, owner.Pawn, alpha)) << what << ", tick " << tick;
                }
            };
            session.Run(160, 4, walk.NudgeTick, ahead * walk.Nudge);
            ASSERT_EQ(owner.Serial(), 1u) << what;
        }
}

namespace
{
    // `overlapping` stretches the room's bounds over the hall's.
    WorldPartitionManifest RoomAndHallManifest(bool overlapping = false)
    {
        WorldPartitionManifest manifest;
        manifest.Name = "replicated traversal";
        manifest.StartZone = kRoom;
        constexpr GraphId kGraph{ 0x91 };
        manifest.Graphs.push_back(GraphRecord{ .Id = kGraph, .Name = "graph" });
        for (const auto& [zone, name, low, high] :
             { std::tuple{ kRoom, "room", Vec3d{ -4, 0, -8 }, Vec3d{ overlapping ? 44.0f : 4.0f, 4, 4 } },
               std::tuple{ kHall, "hall", Vec3d{ 20, 0, -4 }, Vec3d{ 44, 4, 4 } },
               std::tuple{ kAnnex, "annex", Vec3d{ -60, 0, -4 }, Vec3d{ -50, 4, 4 } } })
        {
            ZoneHeader header;
            header.Id = zone;
            header.Name = name;
            header.Graph = kGraph;
            header.SceneRef = std::string("levels/") + name + ".sscene";
            header.CookedSceneRef = { AssetType::Scene, std::string("asset://levels/") + name + ".smap" };
            header.Bounds = Aabb3d{ low, high };
            manifest.Zones.push_back(header);
        }
        return manifest;
    }

    // The owner's streaming, a wall close behind the room's door, and the system
    // answering crossings for the owner's pawn as its local subject.
    struct OwnerStreaming
    {
        explicit OwnerStreaming(Owner& owner, bool overlapping = false)
        {
            std::string error;
            EXPECT_TRUE(Partition.LoadManifest(RoomAndHallManifest(overlapping), &error)) << error;
            BodyDesc wall;
            wall.Shape = CollisionShape::MakeBox(Vec3d(2.0f, 2.0f, 0.1f));
            wall.Position = Vec3d(0.0f, 1.0f, 0.3f);
            wall.Motion = BodyMotion::Static;
            wall.Layer = CollisionLayer::Static;
            (void)Physics.AddBody(wall);
            LinkTraversalSystem::Services services;
            services.Physics = &Physics;
            services.Streaming = [this] { return &Partition; };
            Traversal.emplace(owner.Runtime, services);
            (void)SetLocalControlSubject(owner.Entities(), owner.Pawn);
            Partition.SetFocus(owner.Centre());
        }

        WorldPartitionRuntime Partition{ [](const ZoneHeader&) { return ZoneLoadRecipe{}; },
                                         WorldPartitionStreamingConfig{} };
        PhysicsWorld Physics;
        std::optional<LinkTraversalSystem> Traversal;
    };
}

TEST(ReplicatedTraversal, AReplayStoppingInsideAnOverlapTakesNoLease)
{
    // The commands that bring the owner's capsule into the aperture, and no further.
    Owner live;
    std::vector<PawnCommandTick> sampled;
    for (std::uint64_t tick = 1000; tick < 1100; ++tick)
    {
        sampled.push_back(live.Tick(tick));
        if (live.Reader().TryGet<LinkCrossing>(live.Pawn)->Phase == CrossingPhase::Overlapping)
            break;
    }
    ASSERT_EQ(live.Reader().TryGet<LinkCrossing>(live.Pawn)->Phase, CrossingPhase::Overlapping);

    Owner replayed;
    OwnerStreaming streaming(replayed);
    replayed.SeedShadowFrom(replayed);
    for (const PawnCommandTick& command : sampled)
        replayed.Prediction.Commands().Push(command);
    (void)replayed.Replay(sampled.front().Tick - 1);
    ASSERT_EQ(replayed.Reader().TryGet<LinkCrossing>(replayed.Pawn)->Phase, CrossingPhase::Overlapping);

    const LinkCrossings& log = EnsureLinkCrossings(replayed.Entities());
    ASSERT_FALSE(log.Events.empty());
    for (const LinkCrossingEvent& event : log.Events)
        EXPECT_EQ(event.Origin, LinkCrossingOrigin::Replayed);
    EXPECT_EQ(log.Stats.OverlapStarts, 0u);
    EXPECT_GT(log.Stats.ReplayedEvents, 0u);

    streaming.Traversal->Drain();
    EXPECT_TRUE(streaming.Traversal->Straddlers().empty());
    EXPECT_EQ(streaming.Partition.ParticipationLeaseCount(), 0u) << "a replayed overlap took a lease";
}

TEST(ReplicatedTraversal, AReplayedCommitTheLiveTicksAlreadyMadeMovesNoFocus)
{
    Owner owner;
    OwnerStreaming streaming(owner);
    owner.SeedShadowFrom(owner);
    std::vector<PawnCommandTick> sampled;
    for (std::uint64_t tick = 1000; tick < 1060; ++tick)
    {
        sampled.push_back(owner.Tick(tick));
        streaming.Traversal->Drain();
    }
    ASSERT_EQ(owner.Serial(), 1u);
    ASSERT_EQ(streaming.Partition.FocusZone(), kHall) << "the live commit carries the focus";

    // Put somewhere a replayed commit would visibly move it from.
    streaming.Partition.SetFocus(kRoom);
    (void)owner.Replay(sampled.front().Tick - 1);
    ASSERT_EQ(owner.Serial(), 1u) << "the replay agrees with the live ticks, so nothing reconciled";
    streaming.Traversal->Drain();
    EXPECT_EQ(streaming.Partition.FocusZone(), kRoom) << "a replayed commit relocated the focus";
}

TEST(ReplicatedTraversal, AReconcileAcrossALinkCarriesTheFocusEvenOnceTheCrossingHasCleared)
{
    // The authority crossed and cleared the exit before the snapshot that says so.
    Authority host;
    for (std::uint64_t tick = 0; tick < 60; ++tick)
        host.Step(tick);
    ASSERT_EQ(host.Serial(), 1u);
    ASSERT_EQ(host.Reader().TryGet<LinkCrossing>(host.Pawn)->Phase, CrossingPhase::Clear);

    Owner client;
    OwnerStreaming streaming(client);
    ASSERT_EQ(streaming.Partition.FocusZone(), kRoom);
    (void)client.Reconcile(host, 1000);
    ASSERT_EQ(client.Serial(), 1u);
    streaming.Traversal->Drain();
    EXPECT_EQ(streaming.Partition.FocusZone(), kHall);
}

TEST(ReplicatedTraversal, AReconcileWhoseReplayCrossesCarriesTheFocusToWhereTheReplayArrived)
{
    Owner live;
    std::vector<PawnCommandTick> sampled;
    for (std::uint64_t tick = 1000; tick < 1060; ++tick)
        sampled.push_back(live.Tick(tick));
    ASSERT_EQ(live.Reader().TryGet<LinkCrossing>(live.Pawn)->Phase, CrossingPhase::Clear);

    // Where it ends up, both zones' bounds hold it: only the replay's commit says which.
    Owner client;
    OwnerStreaming streaming(client, true);
    client.SeedShadowFrom(client);
    for (const PawnCommandTick& command : sampled)
        client.Prediction.Commands().Push(command);
    (void)client.Replay(sampled.front().Tick - 1);
    ASSERT_EQ(client.Serial(), 1u);
    streaming.Traversal->Drain();
    EXPECT_EQ(streaming.Partition.FocusZone(), kHall);
}

TEST(ReplicatedTraversal, AReconcileThatCannotTellTheZoneLeavesTheFocusAndCountsIt)
{
    Authority host;
    for (std::uint64_t tick = 0; tick < 60; ++tick)
        host.Step(tick);
    ASSERT_EQ(host.Reader().TryGet<LinkCrossing>(host.Pawn)->Phase, CrossingPhase::Clear);

    // A focus already in one of the zones holding the position stays; one in
    // neither is not moved to a guess, and that is counted.
    for (const ZoneId focus : { kRoom, kAnnex })
    {
        Owner client;
        OwnerStreaming streaming(client, true);
        streaming.Partition.SetFocus(focus);
        (void)client.Reconcile(host, 1000);
        streaming.Traversal->Drain();
        EXPECT_EQ(streaming.Partition.FocusZone(), focus) << "an ambiguous position chose a zone for the focus";
        EXPECT_EQ(EnsureLinkCrossings(client.Entities()).Stats.AmbiguousFocusAfterReplay, focus == kAnnex ? 1u : 0u);
    }
}

TEST(ReplicatedTraversal, AReplayPastTheTurnsKeptRunsAsSampledAndLeavesTheFacingCounted)
{
    for (const std::size_t relocations : { kRelocationTurnDepth, kRelocationTurnDepth + 2 })
    {
        Authority host;
        const RigidRelocation turn{ .Mapping = Transform3f{ Vec3d::Zero(), Quatf::FromAxisAngle(Vec3d::Up(), 0.1f),
                                                            Vec3d::One() } };
        for (std::size_t index = 0; index < relocations; ++index)
            ASSERT_EQ(RelocateEntity(host.Entities(), host.Pawn, turn).Outcome, RelocationOutcome::Relocated);

        // Commands sampled before any of them, by an owner that predicted none.
        Owner client;
        for (std::uint64_t tick = 1001; tick <= 1003; ++tick)
        {
            PawnCommandTick command;
            command.Tick = tick;
            command.Intent.WishDir = Vec3d{ 0, 0, 1 };
            client.Prediction.Commands().Push(command);
        }
        client.SeedShadowFrom(host);
        const PawnReplayResult result = client.Replay(1000);

        const bool beyond = relocations > kRelocationTurnDepth;
        EXPECT_EQ(result.CommandsRunAsSampled, beyond ? 3u : 0u) << relocations;
        EXPECT_EQ(result.FacingsUncorrected, beyond ? 1u : 0u) << relocations;
        EXPECT_EQ(client.Prediction.UncarriedRelocations(), beyond ? 4u : 0u) << relocations;
        EXPECT_NEAR(client.Yaw(), beyond ? 0.0f : 0.1f * static_cast<float>(relocations), 1e-5f) << relocations;
    }
}

//=============================================================================
// Commands across a relocation
//=============================================================================

TEST(RelocationTurns, KeepsTheLatestTurnsAndSaysWhenACommandIsOlder)
{
    RelocationTurns turns;
    for (std::uint32_t serial = 1; serial <= kRelocationTurnDepth + 1; ++serial)
        RecordRelocationTurn(turns, serial,
                             { .Rotation = Quatf::FromAxisAngle(Vec3d::Right(), 0.1f * static_cast<float>(serial)),
                               .AimTurnInFrame = Quatf::FromAxisAngle(Vec3d::Up(), 0.1f * static_cast<float>(serial)) });
    const std::uint32_t newest = kRelocationTurnDepth + 1;
    EXPECT_EQ(turns.Floor, 1u);

    // The oldest serial still accounted for, and the one before it.
    const std::optional<Quatf> oldest = AimTurnBetween(turns, 1, newest);
    ASSERT_TRUE(oldest.has_value());
    float expected = 0.0f;
    for (std::uint32_t serial = 2; serial <= newest; ++serial)
        expected += 0.1f * static_cast<float>(serial);
    EXPECT_NEAR(std::remainder(YawOfRotation(*oldest) - expected, 2.0f * std::numbers::pi_v<float>), 0.0f, 1e-5f);
    EXPECT_FALSE(AimTurnBetween(turns, 0, newest).has_value());
    EXPECT_EQ(TurnRecordAt(turns, 2)->Rotation, Quatf::FromAxisAngle(Vec3d::Right(), 0.2f)) << "the link's own, kept beside it";
    EXPECT_FALSE(TurnRecordAt(turns, 1).has_value());

    EXPECT_EQ(*AimTurnBetween(turns, newest, newest), Quatf::Identity());
    EXPECT_FALSE(AimTurnBetween(turns, newest, newest - 1).has_value()) << "a serial the entity never reached";
}

TEST(RelocationTurns, WhetherEachNeedsRightingStaysWithItAsTheOldestDropOut)
{
    RelocationTurns turns;
    const auto needsRightingAt = [](std::uint32_t serial) { return serial % 3 == 0; };
    for (std::uint32_t serial = 1; serial <= 3 * kRelocationTurnDepth; ++serial)
    {
        RecordRelocationTurn(turns, serial, { .NeedsRighting = needsRightingAt(serial) });
        for (std::uint32_t held = turns.Serials.Values[0]; held <= serial; ++held)
            ASSERT_EQ(TurnRecordAt(turns, held)->NeedsRighting, needsRightingAt(held)) << held << " of " << serial;
    }
}

TEST(RelocationTurns, ARelocationRecordsItsTurnUnderTheSerialItAdvancedTo)
{
    Authority host;
    World& world = host.Entities();
    const RigidRelocation turn{ .Mapping = Transform3f{ Vec3d::Zero(), Quatf::FromAxisAngle(Vec3d::Up(), 0.5f),
                                                        Vec3d::One() } };
    ASSERT_EQ(RelocateEntity(world, host.Pawn, turn).Outcome, RelocationOutcome::Relocated);
    const RelocationTurns& turns = *host.Reader().TryGet<RelocationTurns>(host.Pawn);
    ASSERT_EQ(turns.Count, 1u);
    EXPECT_EQ(turns.Serials.Values[0], host.Serial());
    EXPECT_EQ(turns.Rotations.Values[0], turn.Mapping.Rotation);
    EXPECT_EQ(turns.AimTurnsInFrame.Values[0], turn.Mapping.Rotation) << "unless it is told of another";

    RigidRelocation tilting = turn;
    tilting.Mapping.Rotation = Quatf::FromAxisAngle(Vec3d::Right(), 1.0f);
    tilting.AimRotation = turn.Mapping.Rotation;
    const float yaw = host.Yaw();
    ASSERT_EQ(RelocateEntity(world, host.Pawn, tilting).Outcome, RelocationOutcome::Relocated);
    EXPECT_EQ(turns.Rotations.Values[1], tilting.Mapping.Rotation);
    EXPECT_EQ(turns.AimTurnsInFrame.Values[1], *tilting.AimRotation);
    EXPECT_NEAR(host.Yaw(), yaw + 0.5f, 1e-6f) << "the look turns by its own";
    EXPECT_EQ(host.Reader().TryGetResource<FrameRelocations>()->All().back().AimTurnInFrame, *tilting.AimRotation);
}

TEST(CommandsAcrossARelocation, TheAuthorityCarriesAnAimThroughTheRelocationsItMissed)
{
    Authority host;
    World& world = host.Entities();
    const float turn = 0.75f;
    (void)RelocateEntity(world, host.Pawn,
                         RigidRelocation{ .Mapping = Transform3f{ Vec3d::Zero(), Quatf::FromAxisAngle(Vec3d::Up(), turn),
                                                                  Vec3d::One() } });
    PawnCommandTick sampled;
    sampled.Tick = 10;
    sampled.Yaw = 0.2f;
    host.Tick(10, sampled);
    EXPECT_NEAR(host.Yaw(), 0.2f + turn, 1e-6f);
    EXPECT_EQ(host.Commands.CommandsRunAsSampled(), 0u);
}

TEST(CommandsAcrossARelocation, ACommandOlderThanTheTurnsKeptRunsAsSampledAndIsCounted)
{
    Authority host;
    World& world = host.Entities();
    const RigidRelocation turn{ .Mapping = Transform3f{ Vec3d::Zero(), Quatf::FromAxisAngle(Vec3d::Up(), 0.1f),
                                                        Vec3d::One() } };
    for (std::size_t index = 0; index < kRelocationTurnDepth + 1; ++index)
        (void)RelocateEntity(world, host.Pawn, turn);
    const std::uint32_t floor = host.Reader().TryGet<RelocationTurns>(host.Pawn)->Floor;
    ASSERT_EQ(floor, 1u);

    // At the floor: carried through every turn kept.
    PawnCommandTick atFloor;
    atFloor.Tick = 10;
    atFloor.ConfirmedSerial = floor;
    host.Tick(10, atFloor);
    EXPECT_NEAR(host.Yaw(), 0.1f * static_cast<float>(kRelocationTurnDepth), 1e-5f);
    EXPECT_EQ(host.Commands.CommandsRunAsSampled(), 0u);

    // One older: its turn is gone, so it runs as sampled.
    PawnCommandTick older;
    older.Tick = 11;
    older.ConfirmedSerial = floor - 1;
    host.Tick(11, older);
    EXPECT_NEAR(host.Yaw(), 0.0f, 1e-6f);
    EXPECT_EQ(host.Commands.CommandsRunAsSampled(), 1u);
}

TEST(CommandsAcrossARelocation, TheSerialSurvivesTheWire)
{
    NetCommandRecord record;
    record.Tick = 77;
    record.Serial = 0xdeadbeefu;
    record.Yaw = 1.25f;
    const Datagram datagram(record);
    ASSERT_GT(datagram.Size, 0u);
    NetBitReader reader(std::span<const std::byte>(datagram.Bytes).subspan(1, datagram.Size - 1));
    NetPlayerCommand decoded;
    ASSERT_TRUE(NetDecodePlayerCommand(reader, decoded));
    ASSERT_EQ(decoded.RecordCount, 1u);
    EXPECT_EQ(decoded.Records[0].Serial, 0xdeadbeefu);
    EXPECT_EQ(decoded.Records[0].Yaw, 1.25f);
}

TEST(CommandsAcrossARelocation, TheWireNamesTheConfirmedFrame)
{
    PawnCommandTick sampled;
    sampled.Serial = 4;
    sampled.Yaw = 1.0f;
    sampled.ConfirmedSerial = 3;
    sampled.AimTurnSinceConfirmed = Quatf::FromAxisAngle(Vec3d::Up(), 0.25f);
    const NetCommandRecord record = WireRecordOf(sampled);
    EXPECT_EQ(record.Serial, 3u);
    EXPECT_FLOAT_EQ(record.Yaw, 0.75f);
}

// Sampled after the owner had made some of four tilted crossings and framed in any the
// authority had confirmed, fed to an authority that has made any number of them.
TEST(CommandsAcrossARelocation, AnAimFramedAcrossTiltedCrossingsPointsWhereThePlayerMeant)
{
    const std::array turns{ Quatf::FromPitchYawRoll(-1.5707964f, 0.4f, 0.0f),
                            Quatf::FromPitchYawRoll(0.6f, -2.1f, 0.3f),
                            Quatf::FromPitchYawRoll(1.5707964f, 1.0f, 0.0f),
                            Quatf::FromPitchYawRoll(0.2f, 3.0f, -1.2f) };
    const auto most = static_cast<std::uint32_t>(turns.size());
    for (std::uint32_t hostAt = 0; hostAt <= most; ++hostAt)
    {
        Authority host;
        RelocationTurns all;
        for (std::uint32_t serial = 1; serial <= most; ++serial)
        {
            const Quatf& turn = turns[serial - 1];
            RecordRelocationTurn(all, serial, { .Rotation = turn, .AimTurnInFrame = turn });
            if (serial <= hostAt)
                (void)RelocateEntity(host.Entities(), host.Pawn,
                                     RigidRelocation{ .Mapping = Transform3f{ Vec3d::Zero(), turn, Vec3d::One() } });
        }
        std::uint64_t tick = 10;
        for (std::uint32_t ownerAt = 0; ownerAt <= most; ++ownerAt)
            for (std::uint32_t confirmed = 0; confirmed <= std::min(ownerAt, hostAt); ++confirmed)
                for (float yaw = -3.0f; yaw < 3.1f; yaw += 0.75f)
                    for (float pitch = -1.4f; pitch < 1.45f; pitch += 0.35f)
                    {
                        PawnCommandTick sampled;
                        sampled.Tick = ++tick;
                        sampled.Yaw = yaw;
                        sampled.Pitch = pitch;
                        sampled.Serial = ownerAt;
                        sampled.ConfirmedSerial = confirmed;
                        sampled.AimTurnSinceConfirmed = *AimTurnBetween(all, confirmed, ownerAt);
                        host.Feed(tick, sampled);

                        const Quatf between = ownerAt <= hostAt ? *AimTurnBetween(all, ownerAt, hostAt)
                                                                : AimTurnBetween(all, hostAt, ownerAt)->Conjugate();
                        const AimAngles free = TurnAim({ yaw, pitch }, between).Aim;
                        const LookOrientation limits;
                        const AimAngles got = host.Aim();
                        ASSERT_NEAR(got.Pitch, std::clamp(free.Pitch, limits.MinPitch, limits.MaxPitch), 1e-3f)
                            << ownerAt << " framed in " << confirmed << " at " << hostAt;
                        const bool clamped = std::abs(free.Pitch) > limits.MaxPitch;
                        const float yawError =
                            std::remainder(got.Yaw - free.Yaw, 2.0f * std::numbers::pi_v<float>);
                        ASSERT_TRUE(clamped || std::abs(yawError) < 1e-3f)
                            << ownerAt << " framed in " << confirmed << " at " << hostAt << ", off by " << yawError;
                    }
    }
}

//=============================================================================
// A mirror drawing a relocated entity
//=============================================================================

namespace
{
    LocalTransform PoseAt(const Vec3d& position, const Quatf& rotation = Quatf::Identity())
    {
        return LocalTransform{ Transform3f{ position, rotation, Vec3d::One() } };
    }
}

TEST(MirroredRelocation, AnEntityIsNeverPresentedBetweenTheTwoApertures)
{
    const EntityId entity{ 7, 1 };
    const Vec3d room{ 0, 1, -0.1f };
    const Vec3d hall{ 39.9f, 1, 0 };
    const Quatf turned = Quatf::FromAxisAngle(Vec3d::Up(), 2.0f);
    ReplicationInterpolation interpolation;
    interpolation.CommitCompanions(entity, { .Serial = { .Value = 0 } });
    interpolation.Commit(entity, 10, PoseAt(room - Vec3d{ 0, 0, 0.3f }));
    interpolation.Commit(entity, 13, PoseAt(room));
    interpolation.CommitCompanions(entity, { .Serial = { .Value = 1 } });
    interpolation.Commit(entity, 16, PoseAt(hall, turned));
    interpolation.Commit(entity, 19, PoseAt(hall - Vec3d{ 0.3f, 0, 0 }, turned));

    for (std::uint64_t tick = 8; tick <= 21; ++tick)
    {
        const std::optional<ReplicationInterpolation::PresentedPose> presented = interpolation.Present(entity, tick);
        ASSERT_TRUE(presented.has_value());
        const Vec3d at = presented->Pose.Value.Position;
        if (presented->With.Serial.Value == 0)
            EXPECT_LT(at.X, 1.0f) << "tick " << tick << " drew the room's side past it";
        else
            EXPECT_GT(at.X, 39.0f) << "tick " << tick << " drew the hall's side before it";
        EXPECT_EQ(presented->With.Serial.Value, tick < 16 ? 0u : 1u) << tick;
        const float yaw = YawOfRotation(presented->Pose.Value.Rotation);
        EXPECT_NEAR(yaw, presented->With.Serial.Value == 0 ? 0.0f : 2.0f, 1e-5f) << "turned before it crossed, tick " << tick;
    }
    EXPECT_GT(interpolation.HeldAcrossRelocation(), 0u);
}

TEST(MirroredRelocation, ThePresentedSerialAndPoseChangeTogetherAndTheHistorySnaps)
{
    Tables tables;
    World world;
    tables.Schema.Apply(world);
    world.AddResource<SimulationAuthority>(SimulationAuthority{ .Authoritative = false });
    const EntityId entity = world.CreateEntity();
    world.AddComponent<LocalTransform>(entity, PoseAt(Vec3d{ 0, 1, -0.1f }));
    WorldTransformHistory steady;
    steady.State = HistoryState::Steady;
    world.AddComponent<WorldTransformHistory>(entity, steady);

    ReplicationInterpolation interpolation;
    interpolation.SetDelayTicks(0);
    interpolation.CommitCompanions(entity, { .Serial = { .Value = 0 } });
    interpolation.Commit(entity, 100, PoseAt(Vec3d{ 0, 1, -0.1f }));
    interpolation.CommitCompanions(entity, { .Serial = { .Value = 1 } });
    interpolation.Commit(entity, 104, PoseAt(Vec3d{ 39.9f, 1, 0 }));

    ClientPrediction prediction;
    NetClientClock clock;
    clock.Join(100, 100, 0, kDt);
    ReplicationInterpolationSystem system(interpolation, prediction, clock);
    EngineConfig config;
    RuntimeFrameLoop frames;
    StoragePartitionSet partitions;
    bool changed = false;
    for (std::uint64_t local = 98; local < 112; ++local)
    {
        world.TryGet<WorldTransformHistory>(entity)->State = HistoryState::Steady;
        FixedLogicContext context{ .Config = config,
                                   .Runtime = frames,
                                   .Time = FixedSimTime{ .DeltaSeconds = kDt, .TickIndex = local },
                                   .Entities = world,
                                   .Partitions = partitions };
        system.FixedLogic(context);
        const float x = world.TryGet<LocalTransform>(entity)->Value.Position.X;
        const std::uint32_t serial = RelocationSerialOf(world, entity);
        EXPECT_TRUE((serial == 0 && x < 1.0f) || (serial == 1 && x > 39.0f)) << local;
        const bool snapped = SnapsAtNextCapture(*world.TryGet<WorldTransformHistory>(entity));
        EXPECT_EQ(snapped, serial == 1 && !changed) << local;
        if (snapped)
        {
            EXPECT_EQ(PresentationSampleOf(world, entity, 1.0).Serial, 0u) << "drawn from before until the capture";
        }
        changed = changed || serial == 1;
    }
    EXPECT_TRUE(changed) << "the presented tick never reached the relocated sample";
}
