#pragma once

#include <assets/data/DataAssetCache.h>
#include <controller/LookOrientation.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <ecs/WorldComponentSchema.h>
#include <input/InputActionSource.h>
#include <input/InputActionState.h>
#include <movement/JumpExecutionSystem.h>
#include <movement/JumpState.h>
#include <movement/LocomotionMode.h>
#include <movement/LocomotionSystem.h>
#include <movement/MotionComposition.h>
#include <movement/MovementIntent.h>
#include <movement/MovementProfileData.h>
#include <movement/MovementRegistration.h>
#include <movement/MovementTuningResolutionSystem.h>
#include <movement/components/CharacterMovement.h>
#include <movement/components/MovementTuning.h>
#include <net/ClientPrediction.h>
#include <net/LoopbackTransport.h>
#include <net/NetClientClock.h>
#include <net/NetPlayerCommand.h>
#include <net/NetProtocol.h>
#include <net/NetReplicationComponents.h>
#include <net/NetSession.h>
#include <net/PeerCommandRuntime.h>
#include <net/ReplicationRuntime.h>
#include <net/SimulatedTransport.h>
#include <physics/CharacterMoverPool.h>
#include <net/ReplicationInterpolation.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>
#include <physics/components/CharacterController.h>
#include <physics/components/Collider.h>
#include <physics/components/RigidBody.h>
#include <prediction/GroundHistory.h>
#include <prediction/PawnStateReplay.h>
#include <world/ComponentRegistrar.h>
#include <world/RuntimeComponentSchema.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>
#include <world/transform/TransformPropagation.h>

#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

// Two complete machines joined by a real session over an impaired link: each has a world, physics, movement and
// movers of its own, and the client predicts its pawn.
namespace convergence
{
inline constexpr double kTickSeconds = 1.0 / 60.0;
inline constexpr float kDt = 1.0f / 60.0f;

// Far from any tick a client counts to on its own, so a stamp built on the
// shared clock and one built on the local counter can never coincide.
inline constexpr std::uint64_t kAuthorityEpoch = 4'000'000;

inline constexpr InputActionId kMove{ 1 };
inline constexpr InputActionId kJump{ 2 };
inline constexpr std::size_t kActionCount = 2;

inline NetIdentity ConvergenceIdentity()
{
    NetIdentity identity;
    identity.ModuleFingerprint = 0xF00D;
    identity.WorldIdentity = 0xCAFE;
    identity.FixedTickRateMilliHz = 60000;
    return identity;
}

inline const StoragePartitionSet& ActivePartitions()
{
    static const StoragePartitionSet partitions = [] {
        StoragePartitionSet value;
        value.Add(StoragePartitionId::Default());
        return value;
    }();
    return partitions;
}

// One tick of raw player input, exactly what the wire carries.
struct ScriptTick
{
    float Forward = 0.0f;
    float Strafe = 0.0f;
    float Yaw = 0.0f;
    bool Jump = false;
};

// The game's input derivation, shared verbatim by both ends the way the
// template's input system is shared by being the same compiled code.
inline MovementIntent DeriveIntent(const ScriptTick& input)
{
    const Quatf frame = Quatf::FromAxisAngle(Vec3d::Up(), input.Yaw);
    Vec3d wish = frame.RotateVector(Vec3d::Forward()) * input.Forward
               + frame.RotateVector(Vec3d::Right()) * input.Strafe;
    wish.Y = 0.0f;
    const float squared = wish.SqrMagnitude();
    if (squared > 1.0f)
        wish = wish * (1.0f / std::sqrt(squared));

    MovementIntent intent;
    intent.WishDir = wish;
    intent.Jump = input.Jump;
    return intent;
}

inline MovementIntent DeriveIntentFromActions(const InputActionView& actions,
                                       float yaw)
{
    ScriptTick input;
    const Vec2d move = actions.Axis2(kMove);
    input.Strafe = static_cast<float>(move.X);
    input.Forward = static_cast<float>(move.Y);
    input.Yaw = yaw;
    input.Jump = actions.Fired(kJump);
    return DeriveIntent(input);
}

// Authored tuning, differing from every engine default so that resolving it
// and failing to resolve it cannot be mistaken for each other. Friction and
// acceleration rather than top speed: the speed term has an attribute
// fallback behind it, so a profile that failed to bind could still produce
// the authored number by accident.
inline constexpr float kAuthoredFriction = 2.0f;
inline constexpr float kAuthoredAcceleration = 40.0f;

inline std::shared_ptr<CompiledMovementProfile> AuthoredProfile()
{
    auto profile = std::make_shared<CompiledMovementProfile>();
    profile->Name = "convergence_profile";
    MovementProfileLayer layer;
    layer.Name = "base";
    layer.Set.Friction = kAuthoredFriction;
    layer.Set.Acceleration = kAuthoredAcceleration;
    profile->Layers.push_back(std::move(layer));
    return profile;
}

// What stands in a machine's world before anyone joins.
using LevelBuilder = std::function<void(PhysicsWorld&)>;

// One complete simulating machine.
struct SimWorld
{
    WorldComponentSchema Schema;
    ReplicationLayout Layout;
    PhysicsWorld Physics;

    // Each machine's own cache, which is the whole reason a profile handle
    // cannot travel: the same asset gets whatever slot this process happens
    // to hand out, and the two need not agree.
    //
    // Declared before the world on purpose. The tuning system keeps its
    // binding cache as a world resource, and that cache holds asset leases
    // -- so the cache they release into has to outlive the world holding
    // them.
    DataAssetCache DataAssets;

    World Entities;
    CharacterMoverPool Movers{ Physics };
    RigidBodyBinding Bodies{ Physics };
    MovementTuningResolutionSystem Tuning{ DataAssets };

    LocomotionSystem Locomotion;
    JumpExecutionSystem Jump;
    MotionCompositionSystem Composition;

    // Installs the authored profile in this machine's cache and returns its
    // local handle.
    MovementProfileHandle InstallProfile()
    {
        return MovementProfileHandle{ DataAssets.Register(
            "test/convergence_profile", "movement.profile", AuthoredProfile()) };
    }

    explicit SimWorld(const LevelBuilder& buildLevel)
    {
        ComponentRegistrar components(&Schema, nullptr, &Layout);
        RegisterEngineComponents(components);
        Schema.Seal();
        Schema.Apply(Entities);
        RegisterMovement(Entities);
        Layout.Seal();
        buildLevel(Physics);

        Entities.AddResource<InputActionState>().Configure(kActionCount);
    }

    void AddBody(EntityId pawn)
    {
        const auto ensure = [&]<typename T>(T value) {
            if (!Entities.HasComponent<T>(pawn))
                Entities.AddComponent<T>(pawn, value);
        };
        ensure(CharacterController{});
        ensure(MovementIntent{});
        ensure(JumpState{});
        ensure(KinematicState{});
        ensure(SupportState{});
        ensure(ResolvedMovementTuning{});
        ensure(LocomotionOutput{});
        ensure(MotionAxisOverride{});
        ensure(MotionImpulse{});
        ensure(MotionRequest{});
        ensure(LookOrientation{});
        ensure(CharacterMovement{
            .Mode = Entities.GetResource<LocomotionModeRegistry>().FreeMode(),
        });
        Movers.Reconcile(Entities, ActivePartitions());
    }

    // Ground that moves: a slab its level has, put where it is said to be each tick.
    void AddGround(EntityId ground)
    {
        if (!Entities.HasComponent<WorldTransform>(ground)) // what a snapshot spawns has one
            Entities.AddComponent<WorldTransform>(ground, WorldTransform{ Entities.TryGet<LocalTransform>(ground)->Value });
        Entities.AddComponent<Collider>(ground, Collider{ .Shape = CollisionShape::MakeBox(Vec3d(3.0f, 0.25f, 3.0f)) });
        Entities.AddComponent<RigidBody>(ground, RigidBody{ .Motion = BodyMotion::Kinematic });
    }

    void TickBodies()
    {
        PropagateTransforms(Entities, ActivePartitions(), TransformPropagationDomain::Simulation);
        Bodies.SyncToPhysics(Entities, ActivePartitions(), kDt);
        Physics.Step(kDt);
        CaptureWorldTransformHistory(Entities, ActivePartitions(), false);
    }

    // The movement chain in schedule order.
    void TickMovement()
    {
        // First, as the real schedule orders it: everything below reads the
        // tuning this resolves. Without a profile it writes the same engine
        // defaults the components already hold, so a rig that installs none
        // is unaffected by its presence.
        Tuning.Step(Entities);
        Locomotion.Step(Entities, kDt);
        Jump.Step(Entities, kDt);
        Composition.Step(Entities);
        Movers.Reconcile(Entities, ActivePartitions());
        Movers.Drive(Entities, ActivePartitions(), kDt);
    }

    [[nodiscard]] Vec3d PositionOf(EntityId pawn) const
    {
        const LocalTransform* pose = Entities.TryGet<LocalTransform>(pawn);
        return pose == nullptr ? Vec3d::Zero() : pose->Value.Position;
    }
};

struct Endpoint
{
    Endpoint(LoopbackNetwork& network, const NetImpairment& impairment)
        : Wire(network), Link(Wire, impairment), Session(Link)
    {
    }

    LoopbackTransport Wire;
    SimulatedTransport Link;
    NetSession Session;
};

//-------------------------------------------------------------------------
// The whole loop: an authority and one client, both simulating, joined by an
// impaired link and stepped a sixtieth of a second at a time in the frame's
// order. The client's ticks go by at the pace its clock asks for.
//-------------------------------------------------------------------------
struct ConvergenceRig
{
    LoopbackNetwork Network;
    Endpoint Host;
    Endpoint Client;

    SimWorld Authority;
    SimWorld Mirror;

    ReplicationRuntime HostReplication;
    ReplicationRuntime ClientReplication;
    PeerCommandRuntime HostCommands;
    PeerCommandRuntime ClientCommands;
    ClientPrediction Prediction;
    NetClientClock Clock;

    EntityId AuthorityPawn;
    EntityId ClientPawn;

    double Now = 0.0;
    std::uint64_t AuthorityTick = kAuthorityEpoch;
    std::uint64_t ClientTick = 0;
    bool ReplayEnabled = true;
    // Whether both machines resolve tuning from an authored profile. Off is
    // the engine-default path the other tests run on.
    bool AuthoredTuning = false;

    // Where the authority has the moving ground, by seconds since the pawn joined. None has no such ground.
    std::function<Transform3f(double)> GroundPath;
    EntityId AuthorityGround;
    EntityId ClientGround;
    ReplicationInterpolation Interpolation;
    GroundHistory Ground;
    bool KeepsGround = true; // whether replays are given where the ground was

    // How a machine falls short: frames of several ticks, a clock that is a
    // little fast or slow, and frames that do not come at all.
    int StepsPerClientFrame = 1;
    double ClientClockRate = 1.0;
    int HostStallSteps = 0;
    int ClientStallSteps = 0;

    ConvergenceRig(const NetImpairment& impairment, const LevelBuilder& buildLevel)
        : Host(Network, impairment), Client(Network, impairment), Authority(buildLevel), Mirror(buildLevel)
    {
        // The client's set comes from its own table, as the engine's does.
        Prediction.Bind(Mirror.Layout);
    }

    [[nodiscard]] bool Join(int maxSteps)
    {
        if (!Host.Session.Host(0, ConvergenceIdentity()))
            return false;
        if (!Client.Session.Connect(Host.Session.LocalAddress(), ConvergenceIdentity()))
            return false;
        for (int step = 0; step < maxSteps && !Client.Session.IsConnected(); ++step)
            Advance(ScriptTick{});
        if (!Client.Session.IsConnected())
            return false;

        // The authority gives the new player a pawn, the way admission does.
        if (GroundPath)
        {
            AuthorityGround = Authority.Entities.CreateEntity();
            Authority.Entities.AddComponent<NetReplicated>(AuthorityGround);
            Authority.Entities.AddComponent<LocalTransform>(AuthorityGround, LocalTransform{ GroundPath(0.0) });
            Authority.AddGround(AuthorityGround);
            GroundSince = AuthorityTick;
        }
        AuthorityPawn = Authority.Entities.CreateEntity();
        Authority.Entities.AddComponent<NetReplicated>(AuthorityPawn);
        Authority.Entities.AddComponent<LocalTransform>(
            AuthorityPawn, LocalTransform{ Transform3f{ Vec3d(0.0f, 2.0f, 0.0f), Quatf::Identity(), Vec3d::One() } });
        const std::uint32_t peer = Client.Session.LocalPeerId().Value;
        Authority.Entities.AddComponent<NetOwner>(AuthorityPawn, NetOwner{ .Peer = peer });
        Authority.Entities.AddComponent<InputActionSourceRef>(AuthorityPawn, InputActionSourceRef{ .Source = peer });
        Authority.AddBody(AuthorityPawn);
        // The authority's own handle, into its own cache. Set here rather
        // than in AddBody so a rig that wants engine defaults still gets
        // them, and so the two machines' handles are visibly separate.
        if (AuthoredTuning)
            Authority.Entities.AddComponent<MovementTuningSource>(
                AuthorityPawn, MovementTuningSource{ .Profile = Authority.InstallProfile() });
        return true;
    }

    // One step of real time.
    void Advance(const ScriptTick& input)
    {
        Now += kTickSeconds;
        ++Steps;
        HasJumpPress = HasJumpPress || input.Jump;
        if (HostStallSteps > 0)
            --HostStallSteps;
        else
            HostFrame();
        if (ClientStallSteps > 0)
            --ClientStallSteps;
        else if (Steps % StepsPerClientFrame == 0)
            ClientFrame(input);
    }

    [[nodiscard]] float Disagreement() const
    {
        if (!AuthorityPawn.IsValid() || !ClientPawn.IsValid())
            return 0.0f;
        return (Authority.PositionOf(AuthorityPawn) - Mirror.PositionOf(ClientPawn)).Magnitude();
    }

    // What the authority has of this client's input.
    [[nodiscard]] const NetPeerCommandBuffer& Input() const
    {
        return *HostCommands.Peer(Client.Session.LocalPeerId());
    }

private:
    int Steps = 0;
    double TicksOwed = 0.0;
    std::uint64_t GroundSince = 0;
    // Until a tick takes it, as the frame keeps an edge.
    bool HasJumpPress = false;

    void HostFrame()
    {
        ++AuthorityTick;
        Host.Session.SetLocalTick(AuthorityTick);
        for (const NetSession::Delivery& delivery : Host.Session.Pump(Now))
            if (IsOfKind(delivery, NetPayloadKind::Command))
                (void)HostCommands.Receive(delivery.From, delivery.Payload);

        // Peer input into its source, then the game derives intent from that
        // source, then movement runs.
        HostCommands.Feed(Authority.Entities, AuthorityTick);
        if (AuthorityPawn.IsValid())
        {
            const InputActionSources sources(Authority.Entities);
            const LookOrientation* look = Authority.Entities.TryGet<LookOrientation>(AuthorityPawn);
            *Authority.Entities.TryGet<MovementIntent>(AuthorityPawn) =
                DeriveIntentFromActions(sources.TickFor(AuthorityPawn), look == nullptr ? 0.0f : look->Yaw);
        }
        if (AuthorityGround.IsValid())
        {
            Authority.Entities.TryGet<LocalTransform>(AuthorityGround)->Value =
                GroundPath(static_cast<double>(AuthorityTick - GroundSince) * kTickSeconds);
            Authority.TickBodies();
        }
        Authority.TickMovement();

        // The snapshot leaves in the frame that produced it.
        (void)HostReplication.Publish(Host.Session, Authority.Entities, Authority.Layout, AuthorityTick,
                                      &HostCommands);
        Host.Session.Flush(Now);
    }

    void ClientFrame(const ScriptTick& input)
    {
        for (const NetSession::Delivery& delivery : Client.Session.Pump(Now))
            if (IsOfKind(delivery, NetPayloadKind::Snapshot))
                ApplySnapshot(delivery.Payload);
        if (Client.Session.IsConnected() && !Clock.HasJoined())
            Clock.Join(Client.Session.AuthorityTick(), ClientTick, Client.Session.RoundTripMicroseconds(),
                       kTickSeconds);

        TicksOwed += StepsPerClientFrame * ClientClockRate * Clock.Pace();
        for (; TicksOwed >= 1.0; TicksOwed -= 1.0)
        {
            ScriptTick tick = input;
            tick.Jump = std::exchange(HasJumpPress, false);
            RunClientTick(tick);
        }
        Client.Session.SetLocalTick(ClientTick);
        (void)ClientCommands.SendLocal(Client.Session, Prediction.Commands(), ClientReplication.AppliedAck());
        Client.Session.Flush(Now);
    }

    void ApplySnapshot(const std::vector<std::byte>& payload)
    {
        const SnapshotApplyResult applied = ClientReplication.Apply(
            payload, Mirror.Entities, Mirror.Schema, Mirror.Layout, nullptr, &Prediction,
            GroundPath ? &Interpolation : nullptr);
        if (!applied.Ok())
            return;
        if (Clock.HasJoined())
        {
            Clock.Heard(applied.Tick, ClientTick);
            if (applied.LeastLead)
                Clock.Steer(*applied.LeastLead, applied.Tick, ClientTick);
        }
        AdoptPawn();
        if (!applied.ReconcilePredicted || !ClientPawn.IsValid())
            return;
        PawnReplayRequest replay;
        replay.Entities = &Mirror.Entities;
        replay.Schema = &Mirror.Schema;
        replay.Prediction = &Prediction;
        replay.Movers = &Mirror.Movers;
        if (GroundPath && KeepsGround)
            replay.Ground = { .Physics = &Mirror.Physics, .History = &Ground, .AuthorityPoses = &Interpolation };
        replay.AckTick = applied.CommandAck;
        replay.FixedDeltaSeconds = kDt;
        replay.Replay = ReplayEnabled;
        (void)ReplayPawnState(replay);
    }

    // The client simulates its own pawn from its own input at once, which is
    // the point of prediction, and keeps the tick where everything after reads it.
    void RunClientTick(const ScriptTick& input)
    {
        ++ClientTick;
        if (ClientPawn.IsValid())
        {
            Mirror.Entities.TryGet<LookOrientation>(ClientPawn)->Yaw = input.Yaw;
            *Mirror.Entities.TryGet<MovementIntent>(ClientPawn) = DeriveIntent(input);
        }
        if (ClientGround.IsValid())
        {
            ShowGround();
            Mirror.TickBodies();
        }
        Mirror.TickMovement();
        if (!ClientPawn.IsValid() || !Clock.HasJoined())
            return;
        if (GroundPath)
            Ground.Record(Mirror.Entities, Mirror.Physics, ClientPawn, Clock.CommandTickAt(ClientTick));

        PawnCommandTick record;
        record.Tick = Clock.CommandTickAt(ClientTick);
        record.Yaw = input.Yaw;
        record.Intent = DeriveIntent(input);
        record.ActionCount = kActionCount;
        InputActionValue& move = record.Actions[InputActionRegistry::IndexOf(kMove)];
        move.X = input.Strafe;
        move.Y = input.Forward;
        if (input.Jump)
            record.Actions[InputActionRegistry::IndexOf(kJump)].Flags =
                InputActionFlags::Pressed | InputActionFlags::Fired;
        Prediction.Commands().Push(record);
    }

    void ShowGround()
    {
        if (!Clock.HasJoined())
            return;
        if (const auto shown = Interpolation.Present(ClientGround, Interpolation.PresentedAuthorityTick(Clock, ClientTick)))
            *Mirror.Entities.TryGet<LocalTransform>(ClientGround) = shown->Pose;
    }

    void AdoptPawn()
    {
        if (ClientPawn.IsValid())
            return;
        for (const auto& [netId, entity] : ClientReplication.ClientEntities().All())
        {
            if (!Mirror.Entities.HasComponent<KinematicState>(entity))
            {
                if (!ClientGround.IsValid())
                    Mirror.AddGround(entity);
                ClientGround = entity;
                continue;
            }
            ClientPawn = entity;
            Mirror.AddBody(ClientPawn);
            // What the spawn recipe does in a real game: the receiving
            // machine names the content itself, because the handle the
            // authority holds means nothing here. Before possession, so the
            // prediction shadow seeds from a complete component.
            if (AuthoredTuning)
                Mirror.Entities.AddComponent<MovementTuningSource>(
                    ClientPawn, MovementTuningSource{ .Profile = Mirror.InstallProfile() });
            Prediction.SetPredicted(ClientPawn);
            break;
        }
    }

    static bool IsOfKind(const NetSession::Delivery& delivery, NetPayloadKind kind)
    {
        return !delivery.Payload.empty() && static_cast<NetPayloadKind>(delivery.Payload[0]) == kind;
    }
};
} // namespace convergence
