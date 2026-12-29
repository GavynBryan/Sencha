// The lifetime and visibility policy of anchored particle instances on a real
// partitioned World (docs/particles/runtime.md, "Instance kinds"); world-space
// particles once spawned keep no tie to the entity or zone they came from.

#include "ParticleTestContent.h"

#include <ecs/WorldComponentSchema.h>
#include <particles/ParticleAnchoring.h>
#include <particles/ParticleEmitterComponent.h>
#include <world/RuntimeComponentSchema.h>
#include <world/RuntimeWorld.h>
#include <world/relocation/Relocation.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>

#include <render/extract/ParticleExtraction.h>

#include <gtest/gtest.h>

#include <limits>
#include <optional>

namespace
{
constexpr const char* kSteady = R"({ "emitters": [ { "max_particles": 1024, "rate": 20, "lifetime": [0.5, 0.5] } ] })";
constexpr const char* kTrail = R"({ "emitters": [ { "max_particles": 4096, "per_metre": 4, "lifetime": [2, 2] } ] })";
constexpr const char* kFinite = R"({ "emitters": [ { "rate": 10, "duration": 2, "lifetime": [0.3, 0.3] } ] })";

WorldComponentSchema EngineSchema()
{
    WorldComponentSchema schema;
    RegisterEngineRuntimeComponents(schema);
    schema.Seal();
    return schema;
}

ZoneParticipation Participation(bool visible)
{
    ZoneParticipation participation;
    participation.Visible = visible;
    participation.Logic = visible;
    return participation;
}

struct AnchoredWorld
{
    explicit AnchoredWorld(const ParticleLimits& limits = {})
        : Content(limits)
    {
    }

    World& Entities() { return Zones.Entities(); }
    ParticleRuntime& Runtime() { return Content.Runtime; }

    StoragePartitionId Attach(ZoneId zone, bool visible = true)
    {
        return Zones.AttachZone(zone, Participation(visible)).Partition;
    }

    EntityId Spawn(StoragePartitionId partition, Vec3d at)
    {
        const EntityId entity = Entities().CreateEntity(partition);
        Entities().AddComponent<LocalTransform>(entity, LocalTransform{ Transform3f(at, Quatf::Identity(), Vec3d::One()) });
        return entity;
    }

    EntityId Emitter(StoragePartitionId partition, Vec3d at, DataAssetHandle effect,
                     ParticleSimulationSpace space = ParticleSimulationSpace::World,
                     ParticleEndPolicy whenDestroyed = ParticleEndPolicy::Expire)
    {
        const EntityId entity = Spawn(partition, at);
        Entities().AddComponent<ParticleEmitterComponent>(
            entity, ParticleEmitterComponent{ .Effect = effect, .Space = space, .WhenDestroyed = whenDestroyed, .Seed = 5 });
        return entity;
    }

    ParticleEffectHandle HoldOn(EntityId target, EntityId holder, DataAssetHandle effect,
                                ParticleEndPolicy onRelease = ParticleEndPolicy::Expire,
                                ParticleEndPolicy onLost = ParticleEndPolicy::Expire)
    {
        EXPECT_TRUE(Runtime().Enqueue({ .Effect = effect, .Seed = 9, .Kind = ParticleInstanceKind::Held,
                                        .OnRelease = onRelease, .OnLost = onLost,
                                        .Holder = { .Entity = holder, .Key = 1 }, .Anchor = { .Entity = target } }));
        Frame(0.0);
        return Runtime().Started().empty() ? ParticleEffectHandle{} : Runtime().Started().front();
    }

    void MoveTo(EntityId entity, Vec3d at) { Entities().TryGet<LocalTransform>(entity)->Value.Position = at; }

    void Frame(double seconds, double alpha = 1.0)
    {
        Zones.FlushLifecycleRequests();
        (void)Zones.BeginResidencyProcessing();
        Zones.FinalizeResidencyProcessing();
        const FrameZoneView& view = Zones.BuildFrameView();
        Runtime().Admit(Content.Effects);
        Anchoring.Place(Entities(), view.Visible, alpha, Runtime(), Content.Effects);
        Runtime().Advance(Content.Effects, seconds);
        Zones.EndFrameView();
    }

    void Frames(int count, double seconds = 0.1)
    {
        for (int frame = 0; frame < count; ++frame)
            Frame(seconds);
    }

    // The particles extraction would draw this frame.
    std::uint32_t Drawn() const
    {
        std::uint32_t drawn = 0;
        Content.Runtime.ForEachEmitter([&](const ParticleEmitterView& view) { drawn += view.State.Count; });
        return drawn;
    }

    std::uint32_t Spawned() const { return Content.Runtime.LastUpdate().Spawned; }

    WorldComponentSchema Schema = EngineSchema();
    RuntimeWorld Zones{ Schema };
    ParticleTestContent Content;
    ParticleAnchoring Anchoring;
};
} // namespace

TEST(ParticleAnchoring, APlacedEmitterPlaysWhileItsZoneIsDrawnAndItsParticlesOutliveTheZoneLeaving)
{
    AnchoredWorld world;
    const ZoneId zone{ 1 };
    const EntityId vent = world.Emitter(world.Attach(zone), Vec3d::Zero(), world.Content.Add("asset://fx/s.sdata", kSteady));
    world.Frames(5);
    const ParticleEffectHandle first = world.Runtime().PlacedBy(vent);
    ASSERT_TRUE(world.Runtime().Contains(first));
    EXPECT_GT(world.Drawn(), 0u);

    world.Zones.RequestParticipation(zone, Participation(false));
    world.Frame(0.1);
    EXPECT_EQ(world.Spawned(), 0u) << "an emitter whose zone is not drawn spawns nothing";
    EXPECT_GT(world.Drawn(), 0u) << "world-space particles already spawned are drawn until they expire";
    world.Frames(5);
    EXPECT_EQ(world.Runtime().LiveParticles(), 0u);
    EXPECT_FALSE(world.Runtime().Contains(first)) << "a hidden placed instance goes with its last particle";

    world.Zones.RequestParticipation(zone, Participation(true));
    world.Frame(0.1);
    const ParticleEffectHandle second = world.Runtime().PlacedBy(vent);
    EXPECT_TRUE(world.Runtime().Contains(second)) << "it starts again when the zone returns";
    EXPECT_NE(second, first);
    world.Frame(0.1);
    EXPECT_GT(world.Spawned(), 0u);
}

TEST(ParticleAnchoring, LocalSpaceParticlesHideWithTheirZoneAndGoIfItUnloadsWhileHidden)
{
    AnchoredWorld world;
    const ZoneId zone{ 1 };
    const EntityId vent = world.Emitter(world.Attach(zone), Vec3d::Zero(), world.Content.Add("asset://fx/s.sdata", kSteady),
                                        ParticleSimulationSpace::Local);
    world.Frames(3);
    const ParticleEffectHandle playing = world.Runtime().PlacedBy(vent);
    ASSERT_GT(world.Drawn(), 0u);
    world.Zones.RequestParticipation(zone, Participation(false));
    world.Frame(0.01);
    EXPECT_EQ(world.Drawn(), 0u) << "particles that live in the emitter's space hide with it";
    EXPECT_GT(world.Runtime().LiveParticles(), 0u);
    world.Zones.RequestDetach(zone);
    world.Frame(0.01);
    EXPECT_FALSE(world.Runtime().Contains(playing)) << "lost while hidden, they are not shown again where it was";
    EXPECT_EQ(world.Runtime().LiveParticles(), 0u);
}

TEST(ParticleAnchoring, APlacedEmitterWhoseEntityIsDestroyedEndsByItsAuthoredPolicy)
{
    struct Case
    {
        ParticleEndPolicy Policy;
        bool ParticlesRemain;
        bool KeepsEmitting;
    };
    for (const Case test : { Case{ ParticleEndPolicy::Expire, true, false }, Case{ ParticleEndPolicy::Destroy, false, false },
                             Case{ ParticleEndPolicy::Continue, true, true } })
    {
        AnchoredWorld world;
        const ZoneId zone{ 1 };
        const EntityId vent = world.Emitter(world.Attach(zone), Vec3d(3.0f, 0.0f, 0.0f),
                                            world.Content.Add("asset://fx/f.sdata", kFinite),
                                            ParticleSimulationSpace::World, test.Policy);
        world.Frames(3);
        const ParticleEffectHandle playing = world.Runtime().PlacedBy(vent);
        world.Entities().DestroyEntity(vent);
        world.Frame(0.1);
        EXPECT_EQ(world.Runtime().Contains(playing), test.ParticlesRemain) << static_cast<int>(test.Policy);
        EXPECT_EQ(world.Runtime().LiveParticles() > 0, test.ParticlesRemain) << static_cast<int>(test.Policy);
        world.Frame(0.1);
        EXPECT_EQ(world.Spawned() > 0, test.KeepsEmitting) << static_cast<int>(test.Policy);
        if (test.KeepsEmitting)
        {
            EXPECT_FLOAT_EQ(world.Runtime().Find(playing)->Frame.Origin.X, 3.0f) << "where it was last drawn";
        }
    }
}

TEST(ParticleAnchoring, AZoneUnloadedWhileDrawnEndsItsEmittersByTheirPolicyAndKeepsTheirParticles)
{
    AnchoredWorld world;
    const ZoneId zone{ 1 };
    const DataAssetHandle effect = world.Content.Add("asset://fx/s.sdata", kSteady);
    const StoragePartitionId partition = world.Attach(zone);
    for (int i = 0; i < 20; ++i)
        (void)world.Emitter(partition, Vec3d(static_cast<float>(i), 0.0f, 0.0f), effect);
    world.Frames(3);
    EXPECT_EQ(world.Runtime().ActiveEffects(), 20u);
    world.Zones.RequestDetach(zone);
    world.Frame(0.1);
    EXPECT_EQ(world.Runtime().LastUpdate().EffectsEnded, 20u) << "every emitter of the zone, in one frame";
    EXPECT_EQ(world.Spawned(), 0u);
    EXPECT_GT(world.Drawn(), 0u) << "their particles are no longer the zone's";
    world.Frames(6);
    EXPECT_EQ(world.Runtime().ActiveEffects(), 0u);
    EXPECT_EQ(world.Runtime().Blocks().HeldBlocks(), 0u);
}

TEST(ParticleAnchoring, AnEmitterKeepsPlayingAsItsEntityMovesBetweenPartitions)
{
    AnchoredWorld world;
    const ZoneId a{ 1 }, b{ 2 }, hidden{ 3 };
    const EntityId vent = world.Emitter(world.Attach(a), Vec3d::Zero(), world.Content.Add("asset://fx/s.sdata", kSteady));
    (void)world.Attach(b);
    (void)world.Attach(hidden, false);
    world.Frames(2);
    const ParticleEffectHandle playing = world.Runtime().PlacedBy(vent);

    ASSERT_TRUE(world.Zones.MoveEntityToZone(vent, b));
    world.Frame(0.1);
    EXPECT_EQ(world.Runtime().PlacedBy(vent), playing) << "the same instance: it is keyed by the entity, not its partition";
    EXPECT_GT(world.Spawned(), 0u);
    ASSERT_TRUE(world.Zones.MoveEntityToPersistent(vent));
    world.Frame(0.1);
    EXPECT_EQ(world.Runtime().PlacedBy(vent), playing);
    EXPECT_GT(world.Spawned(), 0u);
    ASSERT_TRUE(world.Zones.MoveEntityToZone(vent, hidden));
    world.Frame(0.1);
    EXPECT_EQ(world.Spawned(), 0u) << "in a zone that is not drawn it holds";
}

TEST(ParticleAnchoring, TheActiveFlagSuspendsAndResumesTheSameInstance)
{
    AnchoredWorld world;
    const EntityId vent = world.Emitter(world.Attach(ZoneId{ 1 }), Vec3d::Zero(),
                                        world.Content.Add("asset://fx/s.sdata", kSteady));
    world.Frames(2);
    const ParticleEffectHandle playing = world.Runtime().PlacedBy(vent);
    world.Entities().TryGet<ParticleEmitterComponent>(vent)->Active = false;
    world.Frames(10);
    EXPECT_EQ(world.Spawned(), 0u);
    EXPECT_EQ(world.Runtime().LiveParticles(), 0u);
    EXPECT_EQ(world.Runtime().PlacedBy(vent), playing) << "kept while its entity is drawn";
    world.Entities().TryGet<ParticleEmitterComponent>(vent)->Active = true;
    world.Frame(0.1);
    EXPECT_EQ(world.Runtime().PlacedBy(vent), playing);
    EXPECT_GT(world.Spawned(), 0u);

    const EntityId dormant = world.Emitter(world.Attach(ZoneId{ 2 }), Vec3d::Zero(),
                                           world.Content.Add("asset://fx/s.sdata", kSteady));
    world.Entities().TryGet<ParticleEmitterComponent>(dormant)->Active = false;
    world.Frame(0.1);
    EXPECT_FALSE(world.Runtime().PlacedBy(dormant).IsValid()) << "an inactive emitter that never played holds nothing";
}

TEST(ParticleAnchoring, EditingWhatAnEmitterPlaysStartsItAgain)
{
    AnchoredWorld world;
    const EntityId vent = world.Emitter(world.Attach(ZoneId{ 1 }), Vec3d::Zero(),
                                        world.Content.Add("asset://fx/s.sdata", kSteady));
    world.Frames(2);
    const ParticleEffectHandle before = world.Runtime().PlacedBy(vent);
    world.Entities().TryGet<ParticleEmitterComponent>(vent)->Effect = world.Content.Add("asset://fx/f.sdata", kFinite);
    world.Frame(0.1);
    const ParticleEffectHandle after = world.Runtime().PlacedBy(vent);
    EXPECT_NE(after, before);
    EXPECT_EQ(world.Runtime().EffectOf(*world.Runtime().Find(after)), world.Content.Effects.Find("asset://fx/f.sdata"));
}

TEST(ParticleAnchoring, APlacedEmittersColorIsTheOneItHoldsNowWithoutStartingAgain)
{
    constexpr Vec3d kFirst(0.0f, 0.5f, 1.0f);
    constexpr Vec3d kThen(1.0f, 0.0f, 0.0f);
    AnchoredWorld world;
    const EntityId vent = world.Emitter(world.Attach(ZoneId{ 1 }), Vec3d::Zero(),
                                        world.Content.Add("asset://fx/s.sdata", kSteady));
    world.Entities().TryGet<ParticleEmitterComponent>(vent)->Color = kFirst;
    world.Frames(3);
    const ParticleEffectHandle playing = world.Runtime().PlacedBy(vent);
    ASSERT_TRUE(world.Runtime().Contains(playing));
    EXPECT_EQ(world.Runtime().Find(playing)->Color, kFirst);

    world.Entities().TryGet<ParticleEmitterComponent>(vent)->Color = kThen;
    world.Frame(0.1);
    EXPECT_EQ(world.Runtime().PlacedBy(vent), playing);
    EXPECT_EQ(world.Runtime().Find(playing)->Color, kThen);
}

TEST(ParticleAnchoring, NoneOneOrManyPlacedEmittersEachPlayOnce)
{
    AnchoredWorld world;
    const StoragePartitionId partition = world.Attach(ZoneId{ 1 });
    world.Frame(0.1);
    EXPECT_EQ(world.Runtime().ActiveEffects(), 0u);
    const DataAssetHandle effect = world.Content.Add("asset://fx/once.sdata",
                                                     R"({ "emitters": [ { "bursts": [ { "count": 2 } ], "lifetime": [0.2, 0.2] } ] })");
    for (int i = 0; i < 64; ++i)
        (void)world.Emitter(partition, Vec3d(static_cast<float>(i), 0.0f, 0.0f), effect);
    world.Frame(0.1);
    EXPECT_EQ(world.Runtime().ActiveEffects(), 64u);
    EXPECT_EQ(world.Runtime().LastUpdate().Spawned, 128u);
    world.Frames(10);
    EXPECT_EQ(world.Runtime().ActiveEffects(), 64u) << "a finished one-shot stays while drawn rather than playing again";
    EXPECT_EQ(world.Runtime().LiveParticles(), 0u);
    EXPECT_EQ(world.Runtime().LastUpdate().Spawned, 0u);
}

TEST(ParticleAnchoring, AHeldEffectFollowsItsTargetUntilLetGo)
{
    AnchoredWorld world;
    const StoragePartitionId partition = world.Attach(ZoneId{ 1 });
    const EntityId target = world.Spawn(partition, Vec3d::Zero());
    const EntityId holder = world.Spawn(PersistentStoragePartition, Vec3d::Zero());
    const ParticleEffectHandle held = world.HoldOn(target, holder, world.Content.Add("asset://fx/s.sdata", kSteady));
    ASSERT_TRUE(world.Runtime().Contains(held));
    world.MoveTo(target, Vec3d(4.0f, 1.0f, 0.0f));
    world.Frame(0.1);
    EXPECT_FLOAT_EQ(world.Runtime().Find(held)->Frame.Origin.X, 4.0f) << "placed at the target's drawn pose";
    EXPECT_GT(world.Spawned(), 0u);

    EXPECT_EQ(world.Runtime().Release({ .Entity = holder, .Key = 1 }, world.Entities()), 1u);
    world.Frame(0.1);
    EXPECT_EQ(world.Spawned(), 0u);
    ASSERT_TRUE(world.Runtime().Contains(held));
    EXPECT_EQ(world.Runtime().Find(held)->Kind, ParticleInstanceKind::Transient);
    world.Frames(6);
    EXPECT_FALSE(world.Runtime().Contains(held));
}

TEST(ParticleAnchoring, ReleasingAHeldEffectEndsItByItsReleasePolicy)
{
    AnchoredWorld world;
    const EntityId target = world.Spawn(world.Attach(ZoneId{ 1 }), Vec3d::Zero());
    const DataAssetHandle effect = world.Content.Add("asset://fx/s.sdata", kSteady);
    const ParticleEffectHandle fading = world.HoldOn(target, target, effect);
    world.Frames(2);
    EXPECT_EQ(world.Runtime().Release({ .Entity = target, .Key = 1 }, world.Entities()), 1u);
    world.Frame(0.1);
    EXPECT_TRUE(world.Runtime().Contains(fading)) << "expire: its particles live on";
    EXPECT_EQ(world.Spawned(), 0u);
    world.Runtime().Clear();

    const ParticleEffectHandle gone = world.HoldOn(target, target, effect, ParticleEndPolicy::Destroy);
    world.Frames(2);
    (void)world.Runtime().Release({ .Entity = target, .Key = 1 }, world.Entities());
    EXPECT_FALSE(world.Runtime().Contains(gone)) << "destroy: at once";
}

TEST(ParticleAnchoring, AHeldEffectLetGoBecauseItsTargetWasDestroyedEndsAsOneThatLostIt)
{
    AnchoredWorld world;
    const StoragePartitionId partition = world.Attach(ZoneId{ 1 });
    const EntityId holder = world.Spawn(partition, Vec3d::Zero());
    const DataAssetHandle effect = world.Content.Add("asset://fx/s.sdata", kSteady);
    const auto outlivesIts = [&](ParticleEndPolicy onRelease, ParticleEndPolicy onLost) {
        const EntityId target = world.Spawn(partition, Vec3d::Zero());
        const ParticleEffectHandle held = world.HoldOn(target, holder, effect, onRelease, onLost);
        world.Frames(2);
        world.Entities().DestroyEntity(target);
        EXPECT_EQ(world.Runtime().Release({ .Entity = holder, .Key = 1 }, world.Entities()), 1u);
        return world.Runtime().Contains(held);
    };
    EXPECT_FALSE(outlivesIts(ParticleEndPolicy::Expire, ParticleEndPolicy::Destroy));
    EXPECT_TRUE(outlivesIts(ParticleEndPolicy::Destroy, ParticleEndPolicy::Expire));
}

TEST(ParticleAnchoring, AHeldEffectWhoseTargetIsDestroyedNeverFliesToTheOrigin)
{
    AnchoredWorld world;
    const EntityId target = world.Spawn(world.Attach(ZoneId{ 1 }), Vec3d(7.0f, 0.0f, 0.0f));
    const EntityId holder = world.Spawn(PersistentStoragePartition, Vec3d::Zero());
    const ParticleEffectHandle held = world.HoldOn(target, holder, world.Content.Add("asset://fx/f.sdata", kFinite),
                                                   ParticleEndPolicy::Expire, ParticleEndPolicy::Continue);
    world.Frames(2);
    world.Entities().DestroyEntity(target);
    world.Frames(3);
    ASSERT_TRUE(world.Runtime().Contains(held));
    EXPECT_FLOAT_EQ(world.Runtime().Find(held)->Frame.Origin.X, 7.0f) << "continue: it stays where it was drawn";
    EXPECT_GT(world.Spawned(), 0u);
    const ParticleColumnsView columns = world.Runtime().Blocks().Columns();
    world.Content.ForEachParticle([&](const ParticleEmitterView&, std::size_t i) {
        EXPECT_NEAR(columns.PositionX[i], 7.0f, 1e-4f) << "nothing at the origin a dead entity's pose would read";
    });
}

TEST(ParticleAnchoring, AOneShotOnATargetFollowsItUntilItEndsByItself)
{
    AnchoredWorld world;
    const EntityId target = world.Spawn(world.Attach(ZoneId{ 1 }), Vec3d::Zero());
    ASSERT_TRUE(world.Runtime().Enqueue({ .Effect = world.Content.Add("asset://fx/f.sdata", kFinite), .Seed = 9,
                                          .Anchor = { .Entity = target } }));
    world.Frame(0.0);
    ASSERT_EQ(world.Runtime().Started().size(), 1u);
    const ParticleEffectHandle shot = world.Runtime().Started().front();
    world.MoveTo(target, Vec3d(3.0f, 0.0f, 0.0f));
    world.Frame(0.1);
    EXPECT_FLOAT_EQ(world.Runtime().Find(shot)->Frame.Origin.X, 3.0f) << "placed at the target's drawn pose";
    EXPECT_GT(world.Spawned(), 0u);
    world.Frames(30);
    EXPECT_FALSE(world.Runtime().Contains(shot)) << "its emission done and its particles gone, it retires";
    EXPECT_TRUE(world.Entities().IsAlive(target));
}

TEST(ParticleAnchoring, AOneShotWhoseTargetIsDestroyedOrHiddenStopsWhereItWasDrawn)
{
    AnchoredWorld world;
    const StoragePartitionId shown = world.Attach(ZoneId{ 1 });
    const DataAssetHandle effect = world.Content.Add("asset://fx/f.sdata", kFinite);
    const auto stopsAt = [&](EntityId target, const auto& lose) {
        EXPECT_TRUE(world.Runtime().Enqueue({ .Effect = effect, .Seed = 9, .Anchor = { .Entity = target } }));
        world.Frame(0.0);
        const ParticleEffectHandle shot = world.Runtime().Started().front();
        world.Frames(2);
        lose(target);
        world.Frames(2);
        EXPECT_TRUE(world.Runtime().Contains(shot)) << "its particles live on";
        EXPECT_FALSE(world.Runtime().Find(shot)->Anchor.Entity.IsValid()) << "it follows nothing now";
        EXPECT_EQ(world.Spawned(), 0u) << "and spawns nothing more";
        EXPECT_FLOAT_EQ(world.Runtime().Find(shot)->Frame.Origin.X, 5.0f);
        world.Runtime().Clear();
    };
    stopsAt(world.Spawn(shown, Vec3d(5.0f, 0.0f, 0.0f)), [&](EntityId target) { world.Entities().DestroyEntity(target); });
    const ZoneId hidden{ 2 };
    const EntityId elsewhere = world.Spawn(world.Attach(hidden), Vec3d(5.0f, 0.0f, 0.0f));
    stopsAt(elsewhere, [&](EntityId) { (void)world.Zones.RequestParticipation(hidden, Participation(false)); });
}

TEST(ParticleAnchoring, AnEffectOnASocketItsTargetLacksPlaysWhereItIsToldOrNotAtAll)
{
    AnchoredWorld world;
    const EntityId target = world.Spawn(world.Attach(ZoneId{ 1 }), Vec3d(3.0f, 0.0f, 0.0f));
    const DataAssetHandle effect = world.Content.Add("asset://fx/s.sdata", kSteady);
    const auto heldAt = [&](std::optional<Vec3d> withoutSocket) {
        EXPECT_TRUE(world.Runtime().Enqueue({ .Effect = effect, .Seed = 9, .Kind = ParticleInstanceKind::Held,
                                              .Holder = { .Entity = target, .Key = 1 },
                                              .Anchor = { .Entity = target, .Socket = "muzzle",
                                                          .WithoutSocket = withoutSocket } }));
        world.Frame(0.0);
        return world.Runtime().Started().front();
    };
    const ParticleEffectHandle told = heldAt(Vec3d(0.0f, 1.0f, 0.0f));
    world.Frame(0.1);
    EXPECT_TRUE(world.Runtime().IsPresented(*world.Runtime().Find(told)));
    EXPECT_EQ(world.Runtime().Find(told)->Frame.Origin, Vec3d(3.0f, 1.0f, 0.0f)) << "from the target's origin";
    EXPECT_GT(world.Spawned(), 0u);
    world.Runtime().Clear();

    const ParticleEffectHandle untold = heldAt(std::nullopt);
    world.Frame(0.1);
    ASSERT_TRUE(world.Runtime().Contains(untold)) << "a held effect waits for its socket";
    EXPECT_FALSE(world.Runtime().IsPresented(*world.Runtime().Find(untold)));
    EXPECT_EQ(world.Spawned(), 0u) << "hidden rather than moved to the origin";
}

TEST(ParticleAnchoring, AHeldTrailHoldsWhileItsTargetIsHiddenAndDrawsNothingAcrossTheGap)
{
    AnchoredWorld world;
    const ZoneId zone{ 1 };
    const EntityId target = world.Spawn(world.Attach(zone), Vec3d::Zero());
    const ParticleEffectHandle trail = world.HoldOn(target, target, world.Content.Add("asset://fx/t.sdata", kTrail));
    world.MoveTo(target, Vec3d(1.0f, 0.0f, 0.0f));
    world.Frame(0.1);
    EXPECT_EQ(world.Spawned(), 4u);

    world.Zones.RequestParticipation(zone, Participation(false));
    world.MoveTo(target, Vec3d(10.0f, 0.0f, 0.0f));
    world.Frame(0.1);
    EXPECT_EQ(world.Spawned(), 0u);
    world.Zones.RequestParticipation(zone, Participation(true));
    world.MoveTo(target, Vec3d(20.0f, 0.0f, 0.0f));
    world.Frame(0.1);
    EXPECT_EQ(world.Spawned(), 0u) << "back in view somewhere else: a jump, not a path";
    world.MoveTo(target, Vec3d(21.0f, 0.0f, 0.0f));
    world.Frame(0.1);
    EXPECT_EQ(world.Spawned(), 4u);
    EXPECT_TRUE(world.Runtime().Contains(trail));
    const ParticleColumnsView columns = world.Runtime().Blocks().Columns();
    world.Content.ForEachParticle([&](const ParticleEmitterView&, std::size_t i) {
        EXPECT_TRUE(columns.PositionX[i] <= 1.0f + 1e-4f || columns.PositionX[i] >= 20.0f - 1e-4f) << columns.PositionX[i];
    });
}

TEST(ParticleAnchoring, ATeleportedAnchorDrawsNoTrailThroughTheTransformHistoryContract)
{
    AnchoredWorld world;
    const StoragePartitionId partition = world.Attach(ZoneId{ 1 });
    const EntityId body = world.Spawn(partition, Vec3d::Zero());
    if (!world.Entities().HasComponent<WorldTransform>(body))
        world.Entities().AddComponent<WorldTransform>(body, WorldTransform{});
    world.Entities().AddComponent<WorldTransformHistory>(body, WorldTransformHistory{});
    StoragePartitionSet ticked;
    ticked.Add(partition);
    const auto tickTo = [&](float x) {
        world.Entities().TryGet<WorldTransform>(body)->Value.Position = Vec3d(x, 0.0f, 0.0f);
        CaptureWorldTransformHistory(world.Entities(), ticked, false);
    };
    tickTo(0.0f);
    (void)world.HoldOn(body, body, world.Content.Add("asset://fx/t.sdata", kTrail));
    tickTo(1.0f);
    world.Frame(0.1);
    EXPECT_EQ(world.Spawned(), 4u) << "a metre of motion at alpha one";

    RequestTransformHistorySnap(world.Entities(), body);
    tickTo(100.0f);
    tickTo(101.0f);
    world.Frame(0.1);
    EXPECT_EQ(world.Spawned(), 0u) << "the serial of the drawn pose moved, whatever the ticks in the frame";
    tickTo(102.0f);
    world.Frame(0.1);
    EXPECT_EQ(world.Spawned(), 4u);
}

TEST(ParticleAnchoring, AnEffectOnABodyTurningUprightIsPlacedWhereTheBodyIsDrawn)
{
    AnchoredWorld world;
    const EntityId body = world.Spawn(world.Attach(ZoneId{ 1 }), Vec3d(3.0f, 1.0f, 0.0f));
    WorldTransformHistory history;
    history.Previous.Position = history.Current.Position = Vec3d(3.0f, 1.0f, 0.0f);
    history.State = HistoryState::Steady;
    history.Stance = DrawnStance::Righting;
    history.Lean = { .Offset = Vec3d(0.0f, -0.4f, 0.0f), .Turn = Quatf::FromAxisAngle(Vec3d::Right(), 0.8f) };
    world.Entities().AddComponent(body, history);
    const EntityId hand = world.Spawn(world.Entities().GetEntityPartition(body), Vec3d(0.3f, 0.5f, 0.0f));
    world.Entities().AddComponent(hand, Parent{ body });

    const ParticleEffectHandle effect = world.HoldOn(hand, body, world.Content.Add("asset://fx/s.sdata", kSteady));
    world.Frame(0.1);
    const Transform3f drawn = LeanedPose(history.Current, history.Lean);
    const ParticleEffectInstance* placed = world.Runtime().Find(effect);
    ASSERT_NE(placed, nullptr);
    EXPECT_LT((placed->Frame.Origin - drawn.TransformPoint(Vec3d(0.3f, 0.5f, 0.0f))).Magnitude(), 1e-5f);
    EXPECT_LT((placed->Frame.Axis - drawn.Rotation.RotateVector(Vec3d::Up())).Magnitude(), 1e-5f);
}

// A crossing through a mapping is a jump of the anchor in the frame its drawn
// pose crosses: nothing spawns along the jump and a world-space ribbon breaks.
TEST(ParticleAnchoring, AnAnchorRelocatedThroughAMappingDrawsNoTrailAcrossTheCrossing)
{
    constexpr const char* kRibbon = R"({ "emitters": [ { "render": "ribbon", "max_particles": 4096, "per_metre": 4,
        "lifetime": [5, 5], "size": [0.2, 0.2] } ] })";
    const Transform3f mapping(Vec3d(100.0f, 0.0f, 0.0f), Quatf::Identity(), Vec3d::One());
    AnchoredWorld world;
    const StoragePartitionId partition = world.Attach(ZoneId{ 1 });
    const EntityId body = world.Spawn(partition, Vec3d::Zero());
    if (!world.Entities().HasComponent<WorldTransform>(body))
        world.Entities().AddComponent<WorldTransform>(body, WorldTransform{});
    world.Entities().AddComponent<WorldTransformHistory>(body, WorldTransformHistory{});
    StoragePartitionSet ticked;
    ticked.Add(partition);
    const auto moveTo = [&](float x) {
        world.Entities().TryGet<WorldTransform>(body)->Value.Position = Vec3d(x, 0.0f, 0.0f);
    };
    const auto tickTo = [&](float x) {
        moveTo(x);
        CaptureWorldTransformHistory(world.Entities(), ticked, false);
    };
    tickTo(0.0f);
    (void)world.HoldOn(body, body, world.Content.Add("asset://fx/r.sdata", kRibbon));
    tickTo(1.0f);
    world.Frame(0.1);
    EXPECT_EQ(world.Spawned(), 4u);

    // Half way through the next tick it crosses into a room 100 m along.
    moveTo(1.5f);
    ASSERT_EQ(RelocateEntity(world.Entities(), body, RigidRelocation{ .Mapping = mapping, .TickFraction = 0.5f }).Outcome,
              RelocationOutcome::Relocated);
    tickTo(102.0f);
    world.Frame(0.1, 0.375);
    EXPECT_EQ(world.Spawned(), 1u) << "still drawn on the side it came from, three eighths of a metre on";
    world.Frame(0.1, 0.75);
    EXPECT_EQ(world.Spawned(), 0u) << "drawn across: a jump, not a path";
    tickTo(103.0f);
    world.Frame(0.1, 0.75);
    EXPECT_EQ(world.Spawned(), 4u) << "and a path again from there";

    const ParticleColumnsView columns = world.Runtime().Blocks().Columns();
    bool crossed = false;
    world.Content.ForEachParticle([&](const ParticleEmitterView&, std::size_t i) {
        EXPECT_TRUE(columns.PositionX[i] < 2.0f || columns.PositionX[i] > 100.0f) << columns.PositionX[i];
        if (!crossed && columns.PositionX[i] > 100.0f)
        {
            crossed = true;
            EXPECT_NE(columns.StartsStrip[i], 0) << "the first particle across starts a new strip";
        }
    });
    EXPECT_TRUE(crossed);
}

TEST(ParticleAnchoring, TransientEffectsIgnoreZonesAndAClearEndsEverything)
{
    AnchoredWorld world;
    const ZoneId zone{ 1 };
    const StoragePartitionId partition = world.Attach(zone);
    const EntityId vent = world.Emitter(partition, Vec3d::Zero(), world.Content.Add("asset://fx/s.sdata", kSteady));
    ASSERT_TRUE(world.Runtime().Enqueue({ .Effect = world.Content.Add("asset://fx/f.sdata", kFinite), .Seed = 3 }));
    world.Frame(0.0);
    const ParticleEffectHandle impact = world.Runtime().Started().front();
    world.Zones.RequestParticipation(zone, Participation(false));
    world.Frame(0.1);
    EXPECT_TRUE(world.Runtime().Contains(impact));
    world.Zones.RequestDetach(zone);
    world.Frame(0.1);
    EXPECT_TRUE(world.Runtime().Contains(impact)) << "a transient effect belongs to no zone";
    EXPECT_GT(world.Spawned(), 0u);

    world.Runtime().Clear();
    EXPECT_EQ(world.Runtime().ActiveEffects(), 0u) << "a level change clears every kind";
    EXPECT_FALSE(world.Runtime().PlacedBy(vent).IsValid());
}

// A projectile is built in its instigator's partition and flies out of it; its
// world-space trail survives it crossing a boundary, changing partition, and its
// source zone going dormant and unloading.
TEST(ParticleAnchoring, AProjectileTrailCrossesAZoneBoundaryAndOutlivesItsSourceZone)
{
    AnchoredWorld world;
    const ZoneId source{ 1 }, other{ 2 };
    const StoragePartitionId built = world.Attach(source);
    (void)world.Attach(other);
    const EntityId bolt = world.Emitter(built, Vec3d(-4.0f, 0.0f, 0.0f), world.Content.Add("asset://fx/t.sdata", kTrail));
    world.Frame(0.0);
    for (int frame = 1; frame <= 8; ++frame)
    {
        world.MoveTo(bolt, Vec3d(-4.0f + static_cast<float>(frame), 0.0f, 0.0f));
        world.Frame(0.05);
    }
    const ParticleEffectHandle trail = world.Runtime().PlacedBy(bolt);
    EXPECT_EQ(world.Runtime().LiveParticles(), 32u) << "eight metres, four a metre, on both sides of the boundary at 0";

    ASSERT_TRUE(world.Zones.MoveEntityToZone(bolt, other));
    world.MoveTo(bolt, Vec3d(5.0f, 0.0f, 0.0f));
    world.Frame(0.05);
    EXPECT_EQ(world.Runtime().PlacedBy(bolt), trail) << "a change of partition is not a new trail";
    EXPECT_EQ(world.Spawned(), 4u);
    ASSERT_TRUE(world.Zones.MoveEntityToZone(bolt, source));

    world.Zones.RequestParticipation(source, Participation(false));
    world.MoveTo(bolt, Vec3d(6.0f, 0.0f, 0.0f));
    world.Frame(0.05);
    EXPECT_EQ(world.Spawned(), 0u) << "its source zone dormant, the projectile is not drawn and does not emit";
    EXPECT_EQ(world.Drawn(), 36u) << "but every particle it left is still drawn";

    world.Zones.RequestDetach(source);
    world.Frame(0.05);
    EXPECT_FALSE(world.Entities().IsAlive(bolt));
    EXPECT_EQ(world.Drawn(), 36u) << "the source zone unloaded with the projectile; its trail stays until it fades";
    world.Frames(40, 0.05);
    EXPECT_EQ(world.Runtime().ActiveEffects(), 0u);
}

// The trail a projectile laid across a zone boundary, its source zone since
// unloaded, is culled by where its particles are: a view of only its far end,
// beyond the boundary and away from where it started, draws all of it.
TEST(ParticleAnchoring, AZoneCrossingTrailIsCulledByWhereItsParticlesAreNotWhereItStarted)
{
    AnchoredWorld world;
    const ZoneId source{ 1 }, other{ 2 };
    const StoragePartitionId built = world.Attach(source);
    (void)world.Attach(other);
    const EntityId bolt = world.Emitter(built, Vec3d(-4.0f, 0.0f, 0.0f), world.Content.Add("asset://fx/t.sdata", kTrail));
    world.Frame(0.0);
    for (int frame = 1; frame <= 12; ++frame)
    {
        if (frame == 4)
        {
            ASSERT_TRUE(world.Zones.MoveEntityToZone(bolt, other));
        }
        world.MoveTo(bolt, Vec3d(-4.0f + static_cast<float>(frame), 0.0f, 0.0f));
        world.Frame(0.05);
    }
    world.Entities().DestroyEntity(bolt);
    world.Zones.RequestDetach(source);
    world.Frame(0.05);
    ASSERT_EQ(world.Drawn(), 48u) << "twelve metres of trail, its projectile and source zone gone";

    ParticleExtractor extractor;
    ParticleRenderFrame frame;
    const auto view = [&](Vec3d eye) {
        extractor.Extract(world.Runtime(), ParticleTestContent::CameraLooking(eye, eye - Vec3d(0.0f, 0.0f, 1.0f)), nullptr,
                          std::numeric_limits<std::uint32_t>::max(), frame);
    };
    view(Vec3d(8.0f, 0.0f, 3.0f));
    EXPECT_EQ(frame.EmittersCulled, 0u) << "seeing only the end past the boundary";
    EXPECT_EQ(frame.ParticlesVisible, 48u);
    view(Vec3d(-30.0f, 0.0f, 3.0f));
    EXPECT_EQ(frame.EmittersCulled, 1u) << "and culled where none of it is";
}

TEST(ParticleAnchoring, PlacedEmittersPastTheInstanceLimitAreRefusedEachFrameAndStartWhenItFrees)
{
    AnchoredWorld world(ParticleLimits{ .Effects = 4 });
    const DataAssetHandle effect = world.Content.Add("asset://fx/s.sdata", kSteady);
    const StoragePartitionId partition = world.Attach(ZoneId{ 1 });
    std::vector<EntityId> vents;
    for (int i = 0; i < 6; ++i)
        vents.push_back(world.Emitter(partition, Vec3d(static_cast<float>(i), 0.0f, 0.0f), effect,
                                      ParticleSimulationSpace::World, ParticleEndPolicy::Destroy));
    world.Frame(0.1);
    EXPECT_EQ(world.Runtime().ActiveEffects(), 4u);
    EXPECT_EQ(world.Runtime().LastUpdate().RefusedEffects, 2u) << "refused and counted, never evicting what plays";
    world.Frame(0.1);
    EXPECT_EQ(world.Runtime().LastUpdate().RefusedEffects, 2u) << "and asked again each frame they are drawn";

    std::size_t playing = 0;
    for (const EntityId vent : vents)
        playing += world.Runtime().PlacedBy(vent).IsValid() ? 1u : 0u;
    EXPECT_EQ(playing, 4u);
    for (const EntityId vent : vents)
        if (world.Runtime().PlacedBy(vent).IsValid() && playing-- > 2)
            world.Entities().DestroyEntity(vent);
    world.Frame(0.1);
    world.Frame(0.1);
    EXPECT_EQ(world.Runtime().ActiveEffects(), 4u) << "the two refused start once two slots free";
    EXPECT_EQ(world.Runtime().LastUpdate().RefusedEffects, 0u);
}
