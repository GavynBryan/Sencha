#include <attributes/AttributeDeclarations.h>
#include <attributes/AttributeQueries.h>
#include <attributes/AttributeRegistry.h>
#include <attributes/AttributeResolve.h>
#include <attributes/AttributeSet.h>
#include <authored/AuthoredApi.h>
#include <authored/AuthoredEventDispatcher.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <effects/ActiveEffect.h>
#include <effects/AttributeSettle.h>
#include <effects/EffectCost.h>
#include <effects/EffectRegistry.h>
#include <effects/EffectSystem.h>
#include <logic/AttributeCrossed.h>
#include <world/SimulationAuthority.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace
{
FixedSimTime At(std::uint64_t tick)
{
    return FixedSimTime{ .DeltaSeconds = 1.0, .TickIndex = tick };
}

// Health within MaxHealth, watched at 0.
class AttributeLimits : public ::testing::Test
{
protected:
    void SetUp() override
    {
        world.RegisterComponent<AttributeSet>();
        world.RegisterComponent<ActiveEffect>();
        attrs = &world.AddResource<AttributeRegistry>();
        fx = &world.AddResource<EffectRegistry>();
        health = attrs->RegisterAttribute("Health", 0.0f, 2000.0f, 100.0f);
        maximum = attrs->RegisterAttribute("MaxHealth", 0.0f, 2000.0f, 100.0f);
        ASSERT_TRUE(attrs->SetBounds(health, { .Lower = {}, .Upper = maximum }));
        const float zero[] = { 0.0f };
        ASSERT_TRUE(attrs->SetThresholds(health, zero));
        active.Add(StoragePartitionId::Default());
    }

    EntityId Actor(float hp, float max = 100.0f)
    {
        const EntityId e = world.CreateEntity();
        AttributeSet set;
        set.Add(health, hp);
        set.Add(maximum, max);
        world.AddComponent<AttributeSet>(e, set);
        return e;
    }

    EffectId Instant(const std::string& name, std::vector<EffectModifier> modifiers)
    {
        EffectDefinition d{};
        d.Duration = EffectDuration::Instant;
        d.Modifiers = std::move(modifiers);
        return fx->Register(name, d);
    }

    EffectId Lasting(const std::string& name, std::vector<EffectModifier> modifiers, float seconds = 0.0f)
    {
        EffectDefinition d{};
        d.Duration = seconds > 0.0f ? EffectDuration::Duration : EffectDuration::Infinite;
        d.DurationSeconds = seconds;
        d.Modifiers = std::move(modifiers);
        return fx->Register(name, d);
    }

    void Hit(EntityId target, EffectId effect, EntityId instigator = {})
    {
        (void)ApplyEffect(world, target, effect, At(0), {}, 1.0f, EffectSource{ .Instigator = instigator });
    }

    // One authority tick: the resolve, the lifetime pass, then the settle.
    std::vector<AttributeCrossing> Tick()
    {
        ResolveAttributesWithEffects(world, active);
        TickEffects(world, active);
        return Settle();
    }

    std::vector<AttributeCrossing> Settle()
    {
        const std::span<const AttributeCrossing> crossings = SettleAttributes(world, active);
        return { crossings.begin(), crossings.end() };
    }

    AttributeSet& Set(EntityId e) { return *world.TryGet<AttributeSet>(e); }

    World world;
    AttributeRegistry* attrs = nullptr;
    EffectRegistry* fx = nullptr;
    AttributeId health;
    AttributeId maximum;
    StoragePartitionSet active;
};
} // namespace

TEST(AttributeBounds, ABoundCannotNameItselfAnUnknownAttributeOrMakeACycle)
{
    AttributeRegistry attrs;
    const AttributeId a = attrs.RegisterAttribute("A");
    const AttributeId b = attrs.RegisterAttribute("B");
    const AttributeId c = attrs.RegisterAttribute("C");
    EXPECT_FALSE(attrs.SetBounds(a, { .Lower = {}, .Upper = a }));
    EXPECT_FALSE(attrs.SetBounds(a, { .Lower = AttributeId{ 99 }, .Upper = {} }));
    EXPECT_TRUE(attrs.SetBounds(a, { .Lower = {}, .Upper = b }));
    EXPECT_TRUE(attrs.SetBounds(b, { .Lower = c, .Upper = {} }));
    EXPECT_FALSE(attrs.SetBounds(c, { .Lower = {}, .Upper = a })) << "c bounds b, which bounds a";
    EXPECT_EQ(attrs.Bounds(c), AttributeBounds{});
}

TEST(AttributeBounds, EachBoundedAttributeComesAfterWhatBoundsIt)
{
    AttributeRegistry attrs;
    const AttributeId top = attrs.RegisterAttribute("Top");
    const AttributeId middle = attrs.RegisterAttribute("Middle");
    const AttributeId bottom = attrs.RegisterAttribute("Bottom");
    ASSERT_TRUE(attrs.SetBounds(top, { .Lower = {}, .Upper = middle }));
    ASSERT_TRUE(attrs.SetBounds(middle, { .Lower = {}, .Upper = bottom }));
    EXPECT_EQ(std::vector(attrs.BoundOrder().begin(), attrs.BoundOrder().end()), (std::vector{ middle, top }));

    AttributeSet set;
    set.Add(top, 50.0f);
    set.Add(middle, 30.0f);
    set.Add(bottom, 10.0f);
    ClampAttributeSet(attrs, set);
    EXPECT_FLOAT_EQ(set.GetBase(middle), 10.0f);
    EXPECT_FLOAT_EQ(set.GetBase(top), 10.0f) << "through middle, already held to bottom";
}

TEST(AttributeBounds, TheUpperBoundWinsWhereBoundsDisagree)
{
    AttributeRegistry attrs;
    const AttributeId value = attrs.RegisterAttribute("Value", -100.0f, 100.0f);
    const AttributeId floor = attrs.RegisterAttribute("Floor");
    const AttributeId ceiling = attrs.RegisterAttribute("Ceiling");
    ASSERT_TRUE(attrs.SetBounds(value, { .Lower = floor, .Upper = ceiling }));
    AttributeSet set;
    set.Add(value, 0.0f);
    set.Add(floor, 20.0f);
    set.Add(ceiling, 50.0f);
    ClampAttributeSet(attrs, set);
    EXPECT_FLOAT_EQ(set.GetBase(value), 20.0f) << "the lower bound holds it up";
    *set.BasePtr(floor) = 80.0f;
    *set.CurrentPtr(floor) = 80.0f;
    ClampAttributeSet(attrs, set);
    EXPECT_FLOAT_EQ(set.GetBase(value), 50.0f);
    *set.BasePtr(floor) = 500.0f;
    *set.CurrentPtr(floor) = 500.0f;
    *set.BasePtr(ceiling) = 500.0f;
    *set.CurrentPtr(ceiling) = 500.0f;
    ClampAttributeSet(attrs, set);
    EXPECT_FLOAT_EQ(set.GetBase(value), 100.0f) << "the constant maximum still holds";
}

TEST(AttributeBounds, ABoundOutsideTheRangeCountsAsTheRangesEdge)
{
    AttributeRegistry attrs;
    const AttributeId value = attrs.RegisterAttribute("Value", 0.0f, 100.0f);
    const AttributeId floor = attrs.RegisterAttribute("Floor", -1000.0f, 1000.0f);
    const AttributeId ceiling = attrs.RegisterAttribute("Ceiling", -1000.0f, 1000.0f);
    ASSERT_TRUE(attrs.SetBounds(value, { .Lower = floor, .Upper = ceiling }));
    AttributeSet set;
    set.Add(value, 30.0f);
    set.Add(floor, -500.0f);
    set.Add(ceiling, -10.0f);
    ClampAttributeSet(attrs, set);
    EXPECT_FLOAT_EQ(set.GetBase(value), 0.0f) << "a negative maximum takes it to its own minimum, not below";
    EXPECT_FLOAT_EQ(set.GetCurrent(value), 0.0f);
    *set.BasePtr(floor) = 500.0f;
    *set.CurrentPtr(floor) = 500.0f;
    *set.BasePtr(ceiling) = 900.0f;
    *set.CurrentPtr(ceiling) = 900.0f;
    ClampAttributeSet(attrs, set);
    EXPECT_FLOAT_EQ(set.GetBase(value), 100.0f) << "a minimum above the range holds it at its own maximum";
}

TEST(AttributeBounds, AnAttributeKnowsWhenItBoundsAnother)
{
    AttributeRegistry attrs;
    const AttributeId health = attrs.RegisterAttribute("Health");
    const AttributeId maximum = attrs.RegisterAttribute("MaxHealth");
    EXPECT_FALSE(attrs.BoundsAnother(maximum));
    ASSERT_TRUE(attrs.SetBounds(health, { .Lower = {}, .Upper = maximum }));
    EXPECT_TRUE(attrs.BoundsAnother(maximum));
    EXPECT_FALSE(attrs.BoundsAnother(health));
    EXPECT_FALSE(attrs.BoundsAnother(attrs.RegisterAttribute("Later")));
}

TEST(AttributeBounds, NaNTakesTheDefaultAndCurrentFollowsBase)
{
    AttributeRegistry attrs;
    const AttributeId value = attrs.RegisterAttribute("Value", 0.0f, 10.0f, 4.0f);
    AttributeSet set;
    set.Add(value, std::numeric_limits<float>::quiet_NaN());
    ClampAttributeSet(attrs, set);
    EXPECT_FLOAT_EQ(set.GetBase(value), 4.0f);
    EXPECT_FLOAT_EQ(set.GetCurrent(value), 4.0f);
    *set.BasePtr(value) = std::numeric_limits<float>::infinity();
    ClampAttributeSet(attrs, set);
    EXPECT_FLOAT_EQ(set.GetBase(value), 10.0f) << "infinity is held to its bound";
}

TEST(AttributeThresholds, AreSortedWithoutRepeatsAndRefuseWhatIsNotFinite)
{
    AttributeRegistry attrs;
    const AttributeId a = attrs.RegisterAttribute("A");
    EXPECT_FALSE(attrs.WatchesThresholds());
    const std::array<float, 4> thresholds{ 25.0f, 0.0f, 25.0f, -5.0f };
    ASSERT_TRUE(attrs.SetThresholds(a, thresholds));
    EXPECT_EQ(std::vector(attrs.Thresholds(a).begin(), attrs.Thresholds(a).end()), (std::vector{ -5.0f, 0.0f, 25.0f }));
    EXPECT_TRUE(attrs.WatchesThresholds());
    const float bad[] = { std::numeric_limits<float>::infinity() };
    EXPECT_FALSE(attrs.SetThresholds(a, bad));
    ASSERT_TRUE(attrs.SetThresholds(a, {}));
    EXPECT_FALSE(attrs.WatchesThresholds());
}

TEST(AttributeDeclarations, ABoundMayNameAnAttributeDeclaredLaterOrInAnotherFile)
{
    AttributeRegistry attrs;
    AttributeDeclarations first;
    first.Attributes.push_back({ .Name = "Health", .Min = 0.0f, .Max = 2000.0f, .Default = 100.0f,
                                 .MinAttribute = {}, .MaxAttribute = "MaxHealth", .Thresholds = { 25.0f, 0.0f } });
    AttributeDeclarations second;
    second.Attributes.push_back({ .Name = "MaxHealth", .Min = 0.0f, .Max = 2000.0f, .Default = 100.0f,
                                  .MinAttribute = {}, .MaxAttribute = {}, .Thresholds = {} });
    std::vector<std::string> errors;
    DeclareAttributes(first, attrs, errors);
    DeclareAttributes(second, attrs, errors);
    DeclareAttributeLimits(first, attrs, errors);
    DeclareAttributeLimits(second, attrs, errors);
    EXPECT_TRUE(errors.empty()) << errors.front();
    EXPECT_EQ(attrs.Bounds(attrs.FindAttribute("Health")).Upper, attrs.FindAttribute("MaxHealth"));
    EXPECT_EQ(attrs.Thresholds(attrs.FindAttribute("Health")).size(), 2u);

    DeclareAttributeLimits(first, attrs, errors);
    EXPECT_TRUE(errors.empty()) << "the same limits declared again are fine";
}

TEST(AttributeDeclarations, AnUnknownBoundACycleOrADifferentSecondDeclarationIsAnError)
{
    AttributeRegistry attrs;
    AttributeDeclarations declared;
    declared.Attributes.push_back({ .Name = "A", .Min = -1.0f, .Max = 1.0f, .Default = 0.0f, .MinAttribute = {},
                                    .MaxAttribute = "Nothing", .Thresholds = {} });
    declared.Attributes.push_back({ .Name = "B", .Min = -1.0f, .Max = 1.0f, .Default = 0.0f, .MinAttribute = "C",
                                    .MaxAttribute = {}, .Thresholds = { 0.0f } });
    declared.Attributes.push_back({ .Name = "C", .Min = -1.0f, .Max = 1.0f, .Default = 0.0f, .MinAttribute = "B",
                                    .MaxAttribute = {}, .Thresholds = {} });
    std::vector<std::string> errors;
    DeclareAttributes(declared, attrs, errors);
    DeclareAttributeLimits(declared, attrs, errors);
    ASSERT_EQ(errors.size(), 2u);
    EXPECT_NE(errors[0].find("Nothing"), std::string::npos);
    EXPECT_NE(errors[1].find("'C'"), std::string::npos) << "B took C first; C bounded by B would be a cycle";

    errors.clear();
    declared.Attributes[1].Thresholds = { 1.0f };
    DeclareAttributeLimits(declared, attrs, errors);
    EXPECT_TRUE(std::ranges::any_of(errors, [](const std::string& error)
                                    { return error.find("'B' already has other thresholds") != std::string::npos; }));
}

TEST_F(AttributeLimits, LoweringTheMaximumTakesHealthDownForGood)
{
    const EntityId pawn = Actor(100.0f);
    Set(pawn).SetBase(maximum, 60.0f);
    ResolveAttributesWithEffects(world);
    EXPECT_FLOAT_EQ(Set(pawn).GetBase(health), 60.0f);
    EXPECT_FLOAT_EQ(Set(pawn).GetCurrent(health), 60.0f);
    Set(pawn).SetBase(maximum, 100.0f);
    ResolveAttributesWithEffects(world);
    EXPECT_FLOAT_EQ(Set(pawn).GetBase(health), 60.0f);
}

TEST_F(AttributeLimits, ASetWithoutItsBoundKeepsItsConstantRange)
{
    const EntityId enemy = world.CreateEntity();
    AttributeSet set;
    set.Add(health, 450.0f);
    world.AddComponent<AttributeSet>(enemy, set);
    ResolveAttributesWithEffects(world);
    EXPECT_FLOAT_EQ(Set(enemy).GetBase(health), 450.0f);
}

TEST_F(AttributeLimits, AnApplicationRaisingTheMaximumAndHealthTogetherKeepsItsHeal)
{
    const EntityId pawn = Actor(75.0f);
    Hit(pawn, Instant("Upgrade", { { maximum, ModifierOp::Add, 100.0f }, { health, ModifierOp::Add, 100.0f } }));
    EXPECT_FLOAT_EQ(Set(pawn).GetBase(health), 175.0f);
}

TEST_F(AttributeLimits, LoweringTheMaximumCountsForAHitLaterInTheSameTick)
{
    const EntityId pawn = Actor(100.0f);
    Hit(pawn, Instant("Drain", { { maximum, ModifierOp::Add, -50.0f } }));
    Hit(pawn, Instant("Damage", { { health, ModifierOp::Add, -20.0f } }));
    EXPECT_FLOAT_EQ(Set(pawn).GetBase(health), 30.0f);
}

TEST_F(AttributeLimits, OverhealNeverBanksAgainstAHitInTheSameTick)
{
    const EntityId pawn = Actor(100.0f);
    Hit(pawn, Instant("Heal", { { health, ModifierOp::Add, 50.0f } }));
    Hit(pawn, Instant("Damage", { { health, ModifierOp::Add, -25.0f } }));
    EXPECT_FLOAT_EQ(Set(pawn).GetBase(health), 75.0f);
}

TEST_F(AttributeLimits, ALastingMaximumHoldsHealthAboveItsBaseUntilItEnds)
{
    const EntityId pawn = Actor(100.0f);
    const EntityId vessel = ApplyEffect(world, pawn, Lasting("Vessel", { { maximum, ModifierOp::Add, 100.0f } }), At(0));
    Hit(pawn, Instant("Heal", { { health, ModifierOp::Add, 75.0f } }));
    EXPECT_FLOAT_EQ(Set(pawn).GetBase(health), 175.0f) << "the vessel counts at once";
    ASSERT_TRUE(RemoveEffect(world, vessel));
    (void)Settle();
    EXPECT_FLOAT_EQ(Set(pawn).GetBase(health), 100.0f) << "the settle takes back what the vessel held";
    EXPECT_FLOAT_EQ(Set(pawn).GetCurrent(health), 100.0f);
}

TEST_F(AttributeLimits, AWriteThatWouldBeNaNLeavesBaseAndIsCounted)
{
    const EntityId pawn = Actor(80.0f);
    Hit(pawn, Instant("Poisoned", { { health, ModifierOp::Multiply, std::numeric_limits<float>::quiet_NaN() } }));
    EXPECT_FLOAT_EQ(Set(pawn).GetBase(health), 80.0f);
    EXPECT_EQ(RefusedNanAttributeWrites(world), 1u);
}

TEST_F(AttributeLimits, ACostIsHeldAboveItsLowerBoundAttribute)
{
    const AttributeId stamina = attrs->RegisterAttribute("Stamina", 0.0f, 100.0f);
    const AttributeId reserve = attrs->RegisterAttribute("Reserve", 0.0f, 100.0f);
    ASSERT_TRUE(attrs->SetBounds(stamina, { .Lower = reserve, .Upper = {} }));
    const EntityId actor = world.CreateEntity();
    AttributeSet set;
    set.Add(stamina, 50.0f);
    set.Add(reserve, 30.0f);
    world.AddComponent<AttributeSet>(actor, set);
    const EffectCostRow sprint{ .Target = actor, .Effect = Instant("Sprint", { { stamina, ModifierOp::Add, -25.0f } }) };
    const EffectCostCheck check = CheckEffectCosts(world, std::span(&sprint, 1));
    EXPECT_EQ(check.Status, EffectCostStatus::Insufficient);
    EXPECT_FLOAT_EQ(check.Available, 20.0f);
}

TEST_F(AttributeLimits, ALethalHitCrossesOnceAndNamesWhoStruckIt)
{
    const EntityId pawn = Actor(30.0f);
    const EntityId shooter = world.CreateEntity();
    EXPECT_TRUE(Tick().empty()) << "first sight is silent";
    const EffectId damage = Instant("Damage", { { health, ModifierOp::Add, -50.0f } });
    Hit(pawn, damage, shooter);
    const std::vector<AttributeCrossing> crossings = Tick();
    ASSERT_EQ(crossings.size(), 1u);
    EXPECT_EQ(crossings[0].Entity, pawn);
    EXPECT_EQ(crossings[0].Attribute, health);
    EXPECT_TRUE(crossings[0].Fell);
    EXPECT_FLOAT_EQ(crossings[0].Threshold, 0.0f);
    EXPECT_FLOAT_EQ(crossings[0].Before, 30.0f);
    EXPECT_FLOAT_EQ(crossings[0].After, 0.0f);
    EXPECT_EQ(crossings[0].Instigator, shooter);

    Hit(pawn, damage, shooter);
    EXPECT_TRUE(Tick().empty()) << "already at zero: nothing crossed";
}

TEST_F(AttributeLimits, APulseAfterTheResolveIsFinalAtTheSettleOfItsTick)
{
    const EntityId pawn = Actor(10.0f);
    (void)Tick();
    EffectDefinition poison{};
    poison.Duration = EffectDuration::Infinite;
    poison.Period = 1.0f;
    poison.Modifiers = { { health, ModifierOp::Add, -10.0f } };
    (void)ApplyEffect(world, pawn, fx->Register("Poison", poison), At(0));
    const std::vector<AttributeCrossing> crossings = Tick();
    EXPECT_FLOAT_EQ(Set(pawn).GetCurrent(health), 0.0f) << "the pulse landed after the resolve";
    ASSERT_EQ(crossings.size(), 1u);
    EXPECT_FALSE(crossings[0].Instigator.IsValid()) << "a pulse names nobody";
}

TEST_F(AttributeLimits, TheMaximumFallingToZeroCrossesWithNobodyToBlame)
{
    const EntityId pawn = Actor(50.0f);
    (void)Tick();
    Set(pawn).SetBase(maximum, 0.0f);
    const std::vector<AttributeCrossing> crossings = Tick();
    ASSERT_EQ(crossings.size(), 1u);
    EXPECT_FALSE(crossings[0].Instigator.IsValid());
}

TEST_F(AttributeLimits, DownAndBackUpWithinATickIsNotACrossing)
{
    const EntityId pawn = Actor(20.0f);
    (void)Tick();
    Hit(pawn, Instant("Damage", { { health, ModifierOp::Add, -50.0f } }));
    Hit(pawn, Instant("Heal", { { health, ModifierOp::Add, 40.0f } }));
    EXPECT_TRUE(Tick().empty());
    EXPECT_FLOAT_EQ(Set(pawn).GetCurrent(health), 40.0f);
}

TEST_F(AttributeLimits, TheLatestToMoveItThatWayIsTheCause)
{
    const EntityId pawn = Actor(100.0f);
    const EntityId first = world.CreateEntity();
    const EntityId second = world.CreateEntity();
    const EntityId healer = world.CreateEntity();
    (void)Tick();
    const EffectId damage = Instant("Damage", { { health, ModifierOp::Add, -60.0f } });
    Hit(pawn, damage, first);
    Hit(pawn, damage, second);
    Hit(pawn, Instant("Heal", { { health, ModifierOp::Add, 5.0f } }), healer);
    Hit(pawn, damage, first);
    const std::vector<AttributeCrossing> crossings = Tick();
    ASSERT_EQ(crossings.size(), 1u);
    EXPECT_EQ(crossings[0].Instigator, first) << "a heal does not move it toward zero";
}

TEST_F(AttributeLimits, RisingAgainIsReportedAsRose)
{
    const EntityId pawn = Actor(10.0f);
    (void)Tick();
    Hit(pawn, Instant("Damage", { { health, ModifierOp::Add, -10.0f } }));
    ASSERT_EQ(Tick().size(), 1u);
    const EntityId medic = world.CreateEntity();
    Hit(pawn, Instant("Revive", { { health, ModifierOp::Add, 50.0f } }), medic);
    const std::vector<AttributeCrossing> crossings = Tick();
    ASSERT_EQ(crossings.size(), 1u);
    EXPECT_FALSE(crossings[0].Fell);
    EXPECT_EQ(crossings[0].Instigator, medic);
}

TEST_F(AttributeLimits, OneChangePastSeveralThresholdsReportsEachInTheOrderItPassedThem)
{
    const std::array<float, 3> marks{ 0.0f, 25.0f, 50.0f };
    ASSERT_TRUE(attrs->SetThresholds(health, marks));
    const EntityId pawn = Actor(100.0f);
    (void)Tick();
    Hit(pawn, Instant("Damage", { { health, ModifierOp::Add, -80.0f } }));
    std::vector<AttributeCrossing> crossings = Tick();
    ASSERT_EQ(crossings.size(), 2u);
    EXPECT_FLOAT_EQ(crossings[0].Threshold, 50.0f);
    EXPECT_FLOAT_EQ(crossings[1].Threshold, 25.0f);
    Hit(pawn, Instant("Heal", { { health, ModifierOp::Add, 80.0f } }));
    crossings = Tick();
    ASSERT_EQ(crossings.size(), 2u);
    EXPECT_FLOAT_EQ(crossings[0].Threshold, 25.0f);
    EXPECT_FLOAT_EQ(crossings[1].Threshold, 50.0f);
}

TEST_F(AttributeLimits, AnEntityStruckBeforeAnySettleSawItStillCrosses)
{
    const EntityId pawn = Actor(0.0f);
    EXPECT_TRUE(Tick().empty()) << "met at zero: a baseline, not a crossing";
    const EntityId fresh = Actor(40.0f);
    Hit(fresh, Instant("Damage", { { health, ModifierOp::Add, -50.0f } }));
    const std::vector<AttributeCrossing> crossings = Tick();
    ASSERT_EQ(crossings.size(), 1u);
    EXPECT_EQ(crossings[0].Entity, fresh);
    EXPECT_FLOAT_EQ(crossings[0].Before, 40.0f);
    (void)pawn;
}

TEST_F(AttributeLimits, WhatIsDestroyedOrNoLongerWatchedIsForgottenWithoutACrossing)
{
    const EntityId dying = Actor(10.0f);
    const EntityId shedding = Actor(10.0f);
    (void)Tick();
    world.DestroyEntity(dying);
    ASSERT_TRUE(Set(shedding).Remove(health));
    EXPECT_TRUE(Tick().empty());
    ASSERT_TRUE(Set(shedding).Add(health, 0.0f));
    EXPECT_TRUE(Tick().empty()) << "met again, so a baseline";
}

TEST_F(AttributeLimits, ADormantEntityIsComparedWithWhatItLastSettledAtWhenItWakes)
{
    const StoragePartitionId zone{ 2 };
    active.Add(zone);
    const EntityId sleeper = world.CreateEntity(zone);
    AttributeSet set;
    set.Add(health, 30.0f);
    set.Add(maximum, 100.0f);
    world.AddComponent<AttributeSet>(sleeper, set);
    (void)Tick();
    active.Remove(zone);
    Set(sleeper).SetBase(health, 0.0f);
    ResolveAttributesWithEffects(world);
    EXPECT_TRUE(Tick().empty()) << "asleep: not looked at";
    active.Add(zone);
    const std::vector<AttributeCrossing> crossings = Tick();
    ASSERT_EQ(crossings.size(), 1u);
    EXPECT_FLOAT_EQ(crossings[0].Before, 30.0f);
}

TEST_F(AttributeLimits, AClientKeepsWhatItIsSentAndReportsEachCrossingOnce)
{
    world.AddResource<SimulationAuthority>(SimulationAuthority{ .Authoritative = false });
    const EntityId pawn = Actor(100.0f);
    // As a snapshot leaves it: a lasting MaxHealth the client does not hold.
    *Set(pawn).CurrentPtr(maximum) = 150.0f;
    *Set(pawn).CurrentPtr(health) = 140.0f;
    EXPECT_TRUE(Settle().empty());
    EXPECT_FLOAT_EQ(Set(pawn).GetCurrent(health), 140.0f) << "a client neither resolves nor limits";

    Set(pawn).SetBase(health, 0.0f);
    *Set(pawn).CurrentPtr(health) = 0.0f;
    ASSERT_EQ(Settle().size(), 1u);
    EXPECT_TRUE(Settle().empty()) << "the same value sent again";
    *Set(pawn).CurrentPtr(health) = 20.0f;
    const std::vector<AttributeCrossing> crossings = Settle();
    ASSERT_EQ(crossings.size(), 1u);
    EXPECT_FALSE(crossings[0].Fell);
}

TEST_F(AttributeLimits, AFreshEntityWhoseMaximumFallsToZeroInItsFirstTickStillCrosses)
{
    const EntityId pawn = Actor(100.0f);
    Hit(pawn, Instant("Unmade", { { maximum, ModifierOp::Add, -100.0f } }));
    const std::vector<AttributeCrossing> crossings = Settle();
    ASSERT_EQ(crossings.size(), 1u) << "health was seeded when the effect touched the entity";
    EXPECT_EQ(crossings[0].Attribute, health);
    EXPECT_FLOAT_EQ(crossings[0].Before, 100.0f);
}

TEST_F(AttributeLimits, AHealThatOnlyExposesAPendingBoundIsNotBlamedForTheFall)
{
    const float levels[] = { 0.0f, 120.0f };
    ASSERT_TRUE(attrs->SetThresholds(health, levels));
    const EntityId medic = world.CreateEntity();
    const EntityId pawn = Actor(150.0f, 200.0f);
    (void)Tick();
    Set(pawn).SetBase(maximum, 100.0f);
    Hit(pawn, Instant("Heal", { { health, ModifierOp::Add, 10.0f } }), medic);
    const std::vector<AttributeCrossing> crossings = Settle();
    ASSERT_EQ(crossings.size(), 1u);
    EXPECT_TRUE(crossings[0].Fell);
    EXPECT_FALSE(crossings[0].Instigator.IsValid()) << "the heal raised health; the lowered maximum took it down";
}

TEST_F(AttributeLimits, AValueThatIsNotANumberIsNoReading)
{
    world.AddResource<SimulationAuthority>(SimulationAuthority{ .Authoritative = false });
    const EntityId pawn = Actor(50.0f);
    EXPECT_TRUE(Settle().empty());
    *Set(pawn).CurrentPtr(health) = std::numeric_limits<float>::quiet_NaN();
    EXPECT_TRUE(Settle().empty());
    *Set(pawn).CurrentPtr(health) = 0.0f;
    const std::vector<AttributeCrossing> crossings = Settle();
    ASSERT_EQ(crossings.size(), 1u);
    EXPECT_FLOAT_EQ(crossings[0].Before, 50.0f) << "the last real reading stands";
}

TEST_F(AttributeLimits, AWriteOverABaseThatWasAlreadyNaNIsNotCountedAsRefused)
{
    const EntityId pawn = Actor(80.0f);
    *Set(pawn).BasePtr(maximum) = std::numeric_limits<float>::quiet_NaN();
    Hit(pawn, Instant("Damage", { { health, ModifierOp::Add, -10.0f } }));
    EXPECT_EQ(RefusedNanAttributeWrites(world), 0u);
}

TEST_F(AttributeLimits, NoThresholdsMeansNoCrossings)
{
    ASSERT_TRUE(attrs->SetThresholds(health, {}));
    const EntityId pawn = Actor(10.0f);
    (void)Tick();
    Hit(pawn, Instant("Damage", { { health, ModifierOp::Add, -50.0f } }));
    EXPECT_TRUE(Tick().empty());
}

namespace
{
struct Heard
{
    std::vector<AttributeCrossed> Crossings;

    static void Deliver(Heard& self, const AuthoredEventDelivery& delivery)
    {
        if (const std::optional<AttributeCrossed> crossed = ReadAttributeCrossed(delivery))
            self.Crossings.push_back(*crossed);
    }
};
} // namespace

TEST_F(AttributeLimits, ACrossingTheQueueRefusesIsOfferedAgainAtTheNextSettle)
{
    LoggingProvider logging;
    AuthoredEventRegistry registry;
    {
        AuthoredEventRegistrationScope scope(registry, "engine");
        DeclareAuthoredEvent<AttributeCrossed>(scope);
        ASSERT_TRUE(scope.Commit());
    }
    AuthoredEventDispatcher events(registry, logging.GetLogger<AttributeLimits>());
    events.SetCapacity(1);
    Heard heard;
    AuthoredEventSubscription subscription =
        events.Subscribe<&Heard::Deliver>(registry.Resolve(kAuthoredEventName<AttributeCrossed>), {}, heard);

    const EntityId first = Actor(10.0f);
    const EntityId second = Actor(10.0f);
    (void)Tick();
    const EffectId damage = Instant("Damage", { { health, ModifierOp::Add, -50.0f } });
    const EntityId shooter = world.CreateEntity();
    Hit(first, damage, shooter);
    Hit(second, damage, shooter);
    AnnounceAttributeCrossings(world, Tick(), events);
    EXPECT_EQ(events.RefusedCount(), 1u);
    (void)events.Drain(1);
    ASSERT_EQ(heard.Crossings.size(), 1u);

    AnnounceAttributeCrossings(world, Tick(), events);
    (void)events.Drain(2);
    ASSERT_EQ(heard.Crossings.size(), 2u) << "the refused one, once";
    EXPECT_EQ(heard.Crossings[1].Attribute, "Health");
    EXPECT_EQ(heard.Crossings[1].Direction, ThresholdDirection::Fell);
    EXPECT_FLOAT_EQ(heard.Crossings[1].After, 0.0f);

    AnnounceAttributeCrossings(world, Tick(), events);
    (void)events.Drain(3);
    EXPECT_EQ(heard.Crossings.size(), 2u);
}

TEST_F(AttributeLimits, AnAttributesFractionIsItsShareOfWhatBoundsIt)
{
    const AttributeQueries queries(world);
    const EntityId actor = Actor(30.0f, 120.0f);
    EXPECT_FLOAT_EQ(queries.Fraction(actor, attrs->FindAttribute("Health")).value_or(-1.0f), 0.25f);
    Set(actor).CurrentPtr(maximum)[0] = 0.0f;
    EXPECT_FLOAT_EQ(queries.Fraction(actor, attrs->FindAttribute("Health")).value_or(-1.0f), 0.0f);

    EXPECT_FALSE(queries.Fraction(actor, attrs->FindAttribute("MaxHealth")).has_value()) << "nothing bounds it";
    EXPECT_FALSE(queries.Fraction(actor, attrs->FindAttribute("Helath")).has_value());
    (void)Set(actor).Remove(maximum);
    EXPECT_FALSE(queries.Fraction(actor, attrs->FindAttribute("Health")).has_value()) << "it does not carry its bound";
    EXPECT_FALSE(queries.Fraction(world.CreateEntity(), attrs->FindAttribute("Health")).has_value());
}

TEST_F(AttributeLimits, AnAttributesValueIsItsCurrentWithItsLastingEffects)
{
    const AttributeQueries queries(world);
    const EntityId actor = Actor(30.0f, 120.0f);
    EXPECT_FLOAT_EQ(queries.Value(actor, attrs->FindAttribute("Health")).value_or(-1.0f), 30.0f);
    Hit(actor, Lasting("Boost", { { maximum, ModifierOp::Override, 150.0f } }));
    (void)Tick();
    EXPECT_FLOAT_EQ(queries.Value(actor, attrs->FindAttribute("MaxHealth")).value_or(-1.0f), 150.0f) << "not its base, 120";

    EXPECT_FALSE(queries.Value(actor, attrs->FindAttribute("Helath")).has_value());
    (void)Set(actor).Remove(maximum);
    EXPECT_FALSE(queries.Value(actor, attrs->FindAttribute("MaxHealth")).has_value()) << "it does not carry it";
    EXPECT_FALSE(queries.Value(world.CreateEntity(), attrs->FindAttribute("Health")).has_value());
}
