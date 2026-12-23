#include <gtest/gtest.h>

#include <abilities/AbilityKit.h>
#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <attributes/AttributeRegistry.h>
#include <attributes/AttributeSet.h>
#include <core/config/EngineConfig.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/World.h>
#include <ecs/WorldComponentSchema.h>
#include <effects/AppliedEffects.h>
#include <effects/AttributeSettle.h>
#include <effects/EffectRegistry.h>
#include <runtime/RuntimeFrameLoop.h>
#include <world/RuntimeComponentSchema.h>
#include <world/RuntimeWorld.h>
#include <world/SimulationAuthority.h>

// A client's attributes are what the authority last sent: it holds none of the
// effects that made them, so its fixed tick must not resolve them again. On the
// authority, a loaded entity's kept effects are back before its first resolve.

namespace
{
struct KitHarness
{
    EngineConfig Config;
    RuntimeFrameLoop Loop;
    LoggingProvider Logging;
    WorldComponentSchema Schema = MakeSchema();
    RuntimeWorld Runtime{ Schema };
    EngineSchedule Schedule;
    AttributeId Health;
    AttributeId MaxHealth;

    explicit KitHarness(bool authoritative)
    {
        World& world = Runtime.Entities();
        RegisterAbilityKit(world);
        RegisterAbilityKitSystems(Schedule);
        Schedule.Init();
        AttributeRegistry& attributes = world.GetResource<AttributeRegistry>();
        Health = attributes.RegisterAttribute("Health", 0.0f, 2000.0f, 100.0f);
        MaxHealth = attributes.RegisterAttribute("MaxHealth", 0.0f, 2000.0f, 100.0f);
        EXPECT_TRUE(attributes.SetBounds(Health, { .Lower = {}, .Upper = MaxHealth }));
        const float zero[] = { 0.0f };
        EXPECT_TRUE(attributes.SetThresholds(Health, zero));
        world.SetResource(SimulationAuthority{ .Authoritative = authoritative });
    }

    ~KitHarness() { Schedule.Shutdown(); }

    static WorldComponentSchema MakeSchema()
    {
        WorldComponentSchema schema;
        RegisterEngineRuntimeComponents(schema);
        schema.Seal();
        return schema;
    }

    void Step()
    {
        World& world = Runtime.Entities();
        const FrameZoneView& zones = Runtime.BuildFrameView();
        const FixedSimTime time = Loop.GetSimulationClock().BeginFixedTick();
        FixedLogicContext logic{ .Config = Config, .Runtime = Loop, .Time = time, .Entities = world,
                                 .Partitions = zones.Logic };
        Schedule.RunFixedLogic(logic);
        (void)SettleAttributes(world, zones.Logic);
        Runtime.EndFrameView();
        Loop.GetSimulationClock().EndFixedTick();
    }
};
} // namespace

TEST(AttributeAuthority, AClientKeepsABuffedMaximumBetweenSnapshots)
{
    KitHarness client(false);
    World& world = client.Runtime.Entities();
    const EntityId pawn = world.CreateEntity();
    AttributeSet received;
    received.Add(client.MaxHealth, 100.0f);
    *received.CurrentPtr(client.MaxHealth) = 150.0f;
    received.Add(client.Health, 140.0f);
    world.AddComponent<AttributeSet>(pawn, received);

    for (int tick = 0; tick < 3; ++tick)
        client.Step();

    const AttributeSet& held = *world.TryGet<AttributeSet>(pawn);
    EXPECT_FLOAT_EQ(held.GetCurrent(client.MaxHealth), 150.0f) << "the buff the authority folded in was undone";
    EXPECT_FLOAT_EQ(held.GetCurrent(client.Health), 140.0f) << "health was clamped to the unbuffed maximum";
    EXPECT_FLOAT_EQ(held.GetBase(client.Health), 140.0f);
}

TEST(AttributeAuthority, ALoadedBodyKeepsTheHealthItsKeptMaximumHeld)
{
    KitHarness authority(true);
    World& world = authority.Runtime.Entities();
    EffectDefinition vessel{};
    vessel.Duration = EffectDuration::Infinite;
    vessel.Modifiers = { { authority.MaxHealth, ModifierOp::Add, 100.0f } };
    const EffectId kept = world.GetResource<EffectRegistry>().Register("vessel", vessel);

    // As a load leaves it: Base as saved, the kept effect waiting in its row.
    const EntityId pawn = world.CreateEntity();
    AttributeSet saved;
    saved.Add(authority.MaxHealth, 100.0f);
    saved.Add(authority.Health, 175.0f);
    world.AddComponent<AttributeSet>(pawn, saved);
    AppliedEffects row;
    row.Count = 1;
    row.Entries[0].Effect = kept;
    world.AddComponent<AppliedEffects>(pawn, row);

    authority.Step();
    authority.Step();

    const AttributeSet& held = *world.TryGet<AttributeSet>(pawn);
    EXPECT_FLOAT_EQ(held.GetCurrent(authority.MaxHealth), 200.0f);
    EXPECT_FLOAT_EQ(held.GetBase(authority.Health), 175.0f) << "the first resolve ran before the vessel was back";
}
