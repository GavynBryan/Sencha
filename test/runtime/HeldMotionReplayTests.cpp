// Held motion on a client that predicts its own pawn: what a burst or a tether
// did on each tick has to be what a correction's replay does on that tick, or
// the client's pawn moves at every snapshot (docs/gameplay/movement.md, "Held
// motion"; docs/plans/networking.md, 7.4).

#include <sencha/testing/ReplayMatchesLive.h>

#include <assets/data/DataAssetCache.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <ecs/WorldComponentSchema.h>
#include <movement/CrouchStep.h>
#include <movement/HeldMotionStep.h>
#include <movement/JumpExecutionSystem.h>
#include <movement/LocomotionMode.h>
#include <movement/LocomotionSystem.h>
#include <movement/MotionComposition.h>
#include <movement/MovementIntent.h>
#include <movement/MovementRegistration.h>
#include <movement/MovementTuningResolutionSystem.h>
#include <movement/MovementVerbs.h>
#include <movement/components/CharacterMovement.h>
#include <movement/components/HeldMotion.h>
#include <net/ClientPrediction.h>
#include <net/ReplicationLayout.h>
#include <physics/CharacterMoverPool.h>
#include <physics/PhysicsWorld.h>
#include <physics/components/CharacterController.h>
#include <prediction/PawnStateReplay.h>
#include <world/ComponentRegistrar.h>
#include <world/RuntimeComponentSchema.h>
#include <world/SimulationTimeline.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace
{
constexpr float kDt = 1.0f / 60.0f;
constexpr std::uint64_t kFirstTick = 1000;

const StoragePartitionSet& Partitions()
{
    static const StoragePartitionSet partitions = [] {
        StoragePartitionSet value;
        value.Add(StoragePartitionId::Default());
        return value;
    }();
    return partitions;
}

// One machine: a world on a floor, its pawn, and the movement systems in the
// order the schedule runs them, held motion among them.
struct Machine
{
    WorldComponentSchema Schema;
    ReplicationLayout Layout;
    PhysicsWorld Physics;
    // Outlives the world, whose binding cache holds leases into it.
    DataAssetCache DataAssets;
    World Entities;
    CharacterMoverPool Movers{ Physics };

    MovementTuningResolutionSystem Tuning{ DataAssets };
    LocomotionSystem Locomotion;
    JumpExecutionSystem Jump;
    HeldMotionSystem Held;
    MotionCompositionSystem Composition;
    MovementOperations Operations{ Entities };
    EntityId Pawn;

    Machine()
    {
        ComponentRegistrar registrar(&Schema, nullptr, &Layout);
        RegisterEngineComponents(registrar);
        Schema.Seal();
        Layout.Seal();
        Schema.Apply(Entities);
        RegisterMovement(Entities);

        BodyDesc floor;
        floor.Shape = CollisionShape::MakeBox(Vec3d(50.0f, 0.5f, 50.0f));
        floor.Motion = BodyMotion::Static;
        floor.Layer = CollisionLayer::Static;
        (void)Physics.AddBody(floor);

        Pawn = Entities.CreateEntity();
        Entities.AddComponent<LocalTransform>(
            Pawn, LocalTransform{ Transform3f{ Vec3d(0.0f, 1.5f, 0.0f), Quatf::Identity(), Vec3d::One() } });
        Entities.AddComponent<CharacterController>(Pawn, CharacterController{});
        Entities.AddComponent<CharacterMovement>(
            Pawn, CharacterMovement{ .Mode = Entities.GetResource<LocomotionModeRegistry>().FreeMode() });
        Movers.Reconcile(Entities, Partitions());
    }

    ~Machine() { Movers.EvictAll(Entities); }
    Machine(const Machine&) = delete;
    Machine& operator=(const Machine&) = delete;

    // One fixed tick through the scheduled systems.
    void Tick(std::uint64_t tick, const MovementIntent& intent = {})
    {
        *Entities.TryGet<MovementIntent>(Pawn) = intent;
        Tuning.Step(Entities);
        StepCrouch(Entities, &Movers, Pawn, intent.Crouch, kDt);
        Locomotion.Step(Entities, kDt);
        Jump.Step(Entities, kDt);
        Held.Step(Entities, kDt, tick);
        Composition.Step(Entities);
        Movers.Reconcile(Entities, Partitions());
        Movers.Drive(Entities, Partitions(), kDt);
    }

    // What an ability's op does on `tick`: take a burst for `owner`.
    void TakeBurst(std::uint64_t tick, std::uint64_t owner, Vec3d velocity, float seconds)
    {
        VerbInvocation invocation;
        invocation.Tick = tick;
        invocation.Owner = { .Entity = Pawn, .Key = owner };
        invocation.Step = LeaseStep::Acquire;
        ASSERT_EQ(Operations.Burst(invocation, Pawn, velocity, velocity.Magnitude(), seconds, false),
                  VerbAdmission::Accepted);
    }

    void LetGoOfBurst(std::uint64_t tick, std::uint64_t owner)
    {
        VerbInvocation invocation;
        invocation.Tick = tick;
        invocation.Owner = { .Entity = Pawn, .Key = owner };
        invocation.Step = LeaseStep::Release;
        (void)Operations.EndBurst(invocation);
    }

    [[nodiscard]] Vec3d Position() const { return Entities.TryGet<LocalTransform>(Pawn)->Value.Position; }
    [[nodiscard]] Vec3d Velocity() const { return Entities.TryGet<KinematicState>(Pawn)->Velocity; }
};

// A client: its machine, the pawn it predicts, and the commands it ran.
struct PredictingClient
{
    Machine Live;
    ClientPrediction Prediction;

    PredictingClient()
    {
        Live.Entities.SetResource(PredictedSimulation{ .Entity = Live.Pawn });
        Prediction.Bind(Live.Layout);
        Prediction.SetPredicted(Live.Pawn);
    }

    void Tick(std::uint64_t tick, const MovementIntent& intent = {})
    {
        PawnCommandTick command;
        command.Tick = tick;
        command.Intent = intent;
        Prediction.Commands().Push(command);
        Live.Tick(tick, intent);
    }
};

// Both machines run the same ticks; the client hears the authority `lag` ticks
// late, as a snapshot would arrive, and the two have to agree after every one.
struct Session
{
    Machine Authority;
    PredictingClient Client;
    // The authority's pawn as each tick left it, for the snapshot that arrives later.
    std::vector<std::pair<std::uint64_t, std::vector<std::vector<std::byte>>>> Sent;

    template <typename Ops>
    void Run(std::uint64_t first, std::uint64_t last, std::uint64_t lag, Ops&& ops)
    {
        for (std::uint64_t tick = first; tick <= last; ++tick)
        {
            ops(Authority, tick);
            ops(Client.Live, tick);
            Authority.Tick(tick);
            Client.Tick(tick);
            if (tick >= first + lag)
            {
                // Heard now, of a tick `lag` ago: replay through it from the authority's state then.
                Replay(tick - lag);
                ASSERT_EQ(Client.Live.Position(), Authority.Position())
                    << "the client's pawn moved at the snapshot for tick " << tick - lag << ", heard on " << tick;
            }
            Keep(tick);
        }
    }

    void Keep(std::uint64_t tick)
    {
        std::vector<std::vector<std::byte>> state;
        for (const ReplicatedComponent& component : Authority.Layout.Components())
        {
            const ComponentId column = Authority.Entities.GetComponentIdByType(component.Type);
            if (!component.Predicted || !Authority.Entities.HasComponent(Authority.Pawn, column))
            {
                state.emplace_back();
                continue;
            }
            const auto* bytes = static_cast<const std::byte*>(
                std::as_const(Authority.Entities).GetComponentRaw(Authority.Pawn, column));
            state.emplace_back(bytes, bytes + component.LocalSize);
        }
        Sent.emplace_back(tick, std::move(state));
    }

    // How a run went for a client hearing the authority `lag` ticks late.
    struct Count
    {
        int Corrections = 0;
        float WorstMeters = 0.0f;
        std::uint64_t ClientEnd = 0;
        std::uint64_t AuthorityEnd = 0;
    };

    // As Run, counting the snapshots that moved the client's pawn rather than
    // requiring none, and the tick each machine's burst ended on.
    template <typename Ops>
    Count RunCounting(std::uint64_t first, std::uint64_t last, std::uint64_t lag, Ops&& ops)
    {
        Count count;
        const auto ended = [](const Machine& machine) {
            const MotionBursts* bursts = machine.Entities.TryGet<MotionBursts>(machine.Pawn);
            return std::ranges::none_of(bursts->Slots, [](const MotionBurst& burst) { return burst.Owner.IsSet(); });
        };
        bool begun = false;
        for (std::uint64_t tick = first; tick <= last; ++tick)
        {
            ops(Authority, tick);
            ops(Client.Live, tick);
            Authority.Tick(tick);
            Client.Tick(tick);
            if (tick >= first + lag)
            {
                const float moved = Replay(tick - lag);
                count.Corrections += moved > 1.0e-4f ? 1 : 0;
                count.WorstMeters = std::max(count.WorstMeters, moved);
            }
            begun = begun || !ended(Client.Live) || !ended(Authority);
            if (begun && count.ClientEnd == 0 && ended(Client.Live))
                count.ClientEnd = tick;
            if (begun && count.AuthorityEnd == 0 && ended(Authority))
                count.AuthorityEnd = tick;
            Keep(tick);
        }
        return count;
    }

    // Puts the client back on the authority's word for `ack` and replays since; how far that moved its pawn.
    float Replay(std::uint64_t ack)
    {
        const auto sent =
            std::ranges::find(Sent, ack, &std::pair<std::uint64_t, std::vector<std::vector<std::byte>>>::first);
        EXPECT_NE(sent, Sent.end());
        if (sent == Sent.end())
            return 0.0f;
        std::size_t index = 0;
        for (const ReplicatedComponent& component : Authority.Layout.Components())
        {
            const std::vector<std::byte>& bytes = sent->second[index++];
            if (bytes.empty())
                continue;
            std::memcpy(Client.Prediction.AuthoritativeBytes(component.Type).data(), bytes.data(), bytes.size());
            Client.Prediction.MarkSeen(component.Type);
        }
        PawnReplayRequest request;
        request.Entities = &Client.Live.Entities;
        request.Schema = &Client.Live.Schema;
        request.Prediction = &Client.Prediction;
        request.Movers = &Client.Live.Movers;
        request.AckTick = ack;
        request.FixedDeltaSeconds = kDt;
        const PawnReplayResult result = ReplayPawnState(request);
        EXPECT_TRUE(result.Ran);
        EXPECT_FALSE(result.Snapped);
        return result.ResetMeters;
    }
};

std::vector<PawnCommandTick> StandStill(std::uint64_t first, std::size_t count)
{
    std::vector<PawnCommandTick> commands(count);
    for (std::size_t i = 0; i < count; ++i)
        commands[i].Tick = first + i;
    return commands;
}
} // namespace

// A Lunge's burst runs a quarter of a second. Snapshots cross it four ticks late,
// so each replays ticks the client already stepped the burst through: they must
// not take its time twice, or the client's Lunge ends early and every snapshot
// after pulls it on.
TEST(HeldMotionReplay, ATimedBurstACorrectionCrossesEndsOnTheAuthoritysTick)
{
    Session session;
    session.Run(kFirstTick, kFirstTick + 50, 4, [](Machine& machine, std::uint64_t tick) {
        if (tick == kFirstTick + 10)
            machine.TakeBurst(tick, 7, Vec3d(0.0f, 0.0f, -12.0f), 0.25f);
    });
}

// Until the authority runs a command on the tick its client named it for
// (docs/plans/networking.md, 7.3), an ability it runs for that command takes its
// burst under another tick, so the two machines name the burst differently and
// the authority's progress is of a burst the client does not hold. The client
// then keeps its own: its burst ends where it predicted, and no snapshot moves it.
TEST(HeldMotionReplay, ABurstTheAuthorityTookOnAnotherTickRunsOnTheClientsOwnProgress)
{
    for (const std::uint64_t late : { 0u, 1u, 2u })
    {
        Session session;
        const Session::Count count =
            session.RunCounting(kFirstTick, kFirstTick + 50, 4, [&](Machine& machine, std::uint64_t tick) {
                if (tick == kFirstTick + 10)
                    machine.TakeBurst(&machine == &session.Authority ? tick + late : tick, 7, Vec3d(0.0f, 0.0f, -12.0f),
                                      0.25f);
            });
        std::printf("authority %llu tick(s) late: %d corrections, worst %.4f m, client's burst ended on %llu, "
                    "the authority's on %llu\n",
                    static_cast<unsigned long long>(late), count.Corrections, count.WorstMeters,
                    static_cast<unsigned long long>(count.ClientEnd - kFirstTick),
                    static_cast<unsigned long long>(count.AuthorityEnd - kFirstTick));
        EXPECT_EQ(count.Corrections, 0) << "taken " << late << " tick(s) late";
        EXPECT_EQ(count.ClientEnd, count.AuthorityEnd) << "taken " << late << " tick(s) late";
    }
}

// The client took the burst on a tick the authority has not answered yet. A
// correction re-runs ticks from before it, which have to be run without it.
TEST(HeldMotionReplay, ABurstTakenAfterTheAcknowledgedTickIsReplayedFromItsOwnTick)
{
    Session session;
    session.Run(kFirstTick, kFirstTick + 40, 6, [](Machine& machine, std::uint64_t tick) {
        if (tick == kFirstTick + 12)
            machine.TakeBurst(tick, 3, Vec3d(10.0f, 0.0f, 0.0f), 0.0f);
        if (tick == kFirstTick + 20)
            machine.LetGoOfBurst(tick, 3);
    });
}

// The same in one World, through the check a game's own tests use.
TEST(HeldMotionReplay, ABurstTakenAndLetGoOfReplaysAsItRan)
{
    Machine machine;
    for (std::uint64_t tick = 1; tick < 20; ++tick)
        machine.Tick(tick);
    const std::vector<PawnCommandTick> commands = StandStill(20, 30);
    ExpectReplayMatchesLive({ .Entities = machine.Entities,
                              .Schema = machine.Schema,
                              .Layout = machine.Layout,
                              .Movers = &machine.Movers,
                              .Pawn = machine.Pawn,
                              .FixedDeltaSeconds = kDt },
                            commands, [&](const PawnCommandTick& command) {
                                if (command.Tick == 25)
                                    machine.TakeBurst(command.Tick, 5, Vec3d(0.0f, 0.0f, 9.0f), 0.2f);
                                if (command.Tick == 28)
                                    machine.TakeBurst(command.Tick, 6, Vec3d(4.0f, 0.0f, 0.0f), 0.0f);
                                if (command.Tick == 40)
                                    machine.LetGoOfBurst(command.Tick, 6);
                                machine.Tick(command.Tick, command.Intent);
                            });
}

// A reel to a point that arrives, and a leash that holds after it, inside one
// replayed window: the reel stops the character where it arrived on its live
// tick, and the leash takes over on the tick after.
TEST(HeldMotionReplay, AReelAndALeashReplayAsTheyRan)
{
    Machine machine;
    for (std::uint64_t tick = 1; tick < 20; ++tick)
        machine.Tick(tick);
    const Vec3d point = machine.Position() + Vec3d(6.0f, 0.0f, 0.0f);
    const std::vector<PawnCommandTick> commands = StandStill(20, 40);
    ExpectReplayMatchesLive({ .Entities = machine.Entities,
                              .Schema = machine.Schema,
                              .Layout = machine.Layout,
                              .Movers = &machine.Movers,
                              .Pawn = machine.Pawn,
                              .FixedDeltaSeconds = kDt },
                            commands, [&](const PawnCommandTick& command) {
                                if (command.Tick == 22)
                                {
                                    VerbInvocation invocation;
                                    invocation.Tick = command.Tick;
                                    invocation.Owner = { .Entity = machine.Pawn, .Key = 11 };
                                    invocation.Step = LeaseStep::Acquire;
                                    ASSERT_EQ(machine.Operations.Tether(invocation, machine.Pawn, std::nullopt, point,
                                                                        0.0f, 15.0f, point - Vec3d(2.0f, 0.0f, 0.0f)),
                                              VerbAdmission::Accepted);
                                    ASSERT_TRUE(HoldLeash(machine.Entities, machine.Pawn,
                                                          Tether{ .Owner = { .Entity = machine.Pawn, .Key = 12 },
                                                                  .Point = machine.Position() - Vec3d(0.0f, 0.0f, 3.0f),
                                                                  .Length = 1.0f,
                                                                  .Speed = 5.0f }));
                                }
                                machine.Tick(command.Tick, command.Intent);
                            });
    EXPECT_FALSE(machine.Entities.TryGet<TetherSession>(machine.Pawn)->Active.Owner.IsSet())
        << "the reel arrived and was let go of";
}

// A tether follows its anchor. Replaying it needs where the anchor was on each
// replayed tick, which this merge does not keep: the replay reads the anchor
// where it is now. CarrierPoses (the next merge) gives it the past poses.
TEST(HeldMotionReplay, DISABLED_ATetherReplaysAgainstWhereItsMovingAnchorWas)
{
    Machine machine;
    const EntityId anchor = machine.Entities.CreateEntity();
    machine.Entities.AddComponent<LocalTransform>(
        anchor, LocalTransform{ Transform3f{ Vec3d(0.0f, 2.0f, 0.0f), Quatf::Identity(), Vec3d::One() } });
    for (std::uint64_t tick = 1; tick < 10; ++tick)
        machine.Tick(tick);
    VerbInvocation invocation;
    invocation.Tick = 10;
    invocation.Owner = { .Entity = machine.Pawn, .Key = 9 };
    invocation.Step = LeaseStep::Acquire;
    ASSERT_EQ(machine.Operations.Tether(invocation, machine.Pawn, anchor, std::nullopt, 1.0f, 12.0f, std::nullopt),
              VerbAdmission::Accepted);
    const std::vector<PawnCommandTick> commands = StandStill(10, 40);
    ExpectReplayMatchesLive({ .Entities = machine.Entities,
                              .Schema = machine.Schema,
                              .Layout = machine.Layout,
                              .Movers = &machine.Movers,
                              .Pawn = machine.Pawn,
                              .FixedDeltaSeconds = kDt },
                            commands, [&](const PawnCommandTick& command) {
                                machine.Entities.TryGet<LocalTransform>(anchor)->Value.Position.X =
                                    3.0f * std::sin(0.1f * static_cast<float>(command.Tick));
                                machine.Tick(command.Tick, command.Intent);
                            });
}
