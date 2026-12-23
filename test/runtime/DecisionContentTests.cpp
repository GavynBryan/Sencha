// Content that does not fit together is reported by name, and an option it breaks is ruled out rather than
// chosen again and again.

#include "DecisionAgentWorld.h"

#include <gameplay_tags/GameplayTagContainer.h>
#include <logic/Claims.h>

#include <gtest/gtest.h>

#include <format>
#include <string>
#include <vector>

TEST(DecisionContent, WellFormedContentReportsNothing)
{
    DecisionAgentWorld world;
    world.Profile.Hostile = "test.hostile";
    world.ActWherePlaced();
    (void)world.Agent();
    world.Step(30);
    EXPECT_TRUE(world.Log.Warnings().empty()) << world.Log.Warnings().front();
    EXPECT_TRUE(world.Log.Errors().empty()) << world.Log.Errors().front();
}

TEST(DecisionContent, AnOptionWhoseAbilityItsAgentIsNotGrantedIsRuledOutAndReportedOnce)
{
    DecisionAgentWorld world;
    world.Granted = { world.Idle };
    const EntityId agent = world.Agent();
    (void)world.Agent();
    world.Step(60);
    EXPECT_EQ(world.StateOf(agent).Running, world.Idle) << world.Agents->Describe(agent);
    EXPECT_EQ(world.Log.Count(LogLevel::Warning, kActAbility), 1u);
    EXPECT_EQ(world.Log.Count(LogLevel::Warning, "'act'"), 1u) << "the warning does not name the option";
}

TEST(DecisionContent, AnOptionWhoseAbilityIsNotDefinedIsReportedAsThat)
{
    DecisionAgentWorld world;
    world.Profile.Options[0].Ability = "asset://abilities/test/atc.sdata";
    const EntityId agent = world.Agent();
    world.Step(60);
    EXPECT_EQ(world.StateOf(agent).Running, world.Idle) << world.Agents->Describe(agent);
    EXPECT_EQ(world.Log.Count(LogLevel::Warning, "atc.sdata', which is not a defined ability"), 1u);
}

TEST(DecisionContent, AnOptionIsTakenOnceItsAbilityIsGranted)
{
    DecisionAgentWorld world;
    world.Granted = { world.Idle };
    const EntityId agent = world.Agent();
    world.Step(30);
    (void)GrantAbility(world.Entities, agent, world.Act, AbilityGrantKind::Request, kAbilityNoGrantEntry);
    world.Step(30);
    EXPECT_EQ(world.StateOf(agent).Running, world.Act) << world.Agents->Describe(agent);
}

namespace
{
    // "act" keeps a definition with no phases, which the ability system refuses to start.
    void LetIdleStart(DecisionAgentWorld& world)
    {
        AbilityDefinition waits;
        waits.Phases.emplace_back();
        (void)world.Entities.GetResource<AbilityRegistry>().Define(kIdleAbility, waits);
    }
}

TEST(DecisionContent, AStartTheAbilitySystemRefusesRulesTheOptionOutForAWhile)
{
    DecisionAgentWorld world;
    LetIdleStart(world);
    world.Profile.UnavailableSeconds = 0.5f;
    const EntityId agent = world.Agent();
    int idling = 0;
    for (int tick = 0; tick < 120; ++tick)
    {
        world.StepWithAbilities(1);
        idling += world.StateOf(agent).Running == world.Idle ? 1 : 0;
    }
    EXPECT_GT(idling, 90) << "it kept asking for what it is refused: " << world.Agents->Describe(agent);
    EXPECT_NE(world.Agents->Describe(agent).find("act could not start: undefined"), std::string::npos)
        << world.Agents->Describe(agent);
}

TEST(DecisionContent, ARefusedStartIsNotAnOptionThatRanAndEnded)
{
    DecisionAgentWorld world;
    LetIdleStart(world);
    (void)world.Agent();
    world.StepWithAbilities(30);
    EXPECT_EQ(std::ranges::count(world.Ended, "act"), 0);
}

TEST(DecisionContent, AnOptionRefusedAStartInANewPlaceEndsOnce)
{
    DecisionAgentWorld world;
    LetIdleStart(world);
    const GameplayTagId tired = *world.Entities.GetResource<GameplayTagRegistry>().RegisterTag("test.tired");
    AbilityCondition rested;
    rested.HasTags = true;
    rested.Tags.AddNone(tired);
    AbilityDefinition act;
    act.Phases.emplace_back();
    act.Conditions = { rested };
    act.Activation = { 0 };
    (void)world.Entities.GetResource<AbilityRegistry>().Define(kActAbility, act);
    world.ActWherePlaced();
    const EntityId agent = world.Agent();
    world.StepWithAbilities(60);
    ASSERT_EQ(world.StateOf(agent).Running, world.Act) << world.Agents->Describe(agent);
    ASSERT_EQ(std::ranges::count(world.Ended, "act"), 0);

    world.Entities.TryGet<GameplayTagContainer>(agent)->Grant(tired);
    world.StepWithAbilities(30);
    EXPECT_EQ(std::ranges::count(world.Ended, "act"), 1) << world.Agents->Describe(agent);
}

TEST(DecisionContent, AnOptionThatReadsAnInputNothingSuppliesIsRuledOutAndReported)
{
    DecisionAgentWorld world(R"({
        "name": "choose", "inputs": ["eager", "egaer"],
        "options": [
            { "name": "act", "considerations": [ { "input": "egaer", "require": { "max": 0 } } ] },
            { "name": "idle" } ] })");
    const EntityId agent = world.Agent();
    world.Step(30);
    EXPECT_EQ(world.StateOf(agent).Running, world.Idle)
        << "a misspelled input read as 0 and passed: " << world.Agents->Describe(agent);
    EXPECT_EQ(world.Log.Count(LogLevel::Error, "'egaer'"), 1u);
}

TEST(DecisionContent, AnOptionWhoseClaimIsNoTagIsRuledOutAndReported)
{
    DecisionAgentWorld world;
    world.Entities.AddResource<ClaimBoard>();
    world.Profile.Options[0].Claim = { .Tag = "test.claim.atc", .Count = 1 };
    const EntityId agent = world.Agent();
    world.Step(30);
    EXPECT_EQ(world.StateOf(agent).Running, world.Idle)
        << "an option with a claim nobody can count was taken without limit: " << world.Agents->Describe(agent);
    EXPECT_EQ(world.Log.Count(LogLevel::Error, "'test.claim.atc'"), 1u);
}

TEST(DecisionContent, AHostileThatIsNoTagIsReported)
{
    DecisionAgentWorld world;
    world.Profile.Hostile = "test.hostlie";
    (void)world.Agent();
    world.Step(30);
    EXPECT_EQ(world.Log.Count(LogLevel::Error, "'test.hostlie'"), 1u);
}

TEST(DecisionContent, APlanForNoOptionOfTheTableIsReported)
{
    DecisionAgentWorld world;
    world.Profile.Options.push_back(DecisionOptionPlan{ .Option = "atc", .Ability = std::string(kActAbility) });
    (void)world.Agent();
    world.Step(30);
    EXPECT_EQ(world.Log.Count(LogLevel::Error, "'atc'"), 1u);
}

TEST(DecisionContent, ATableEntityNoAgentBindsIsReported)
{
    DecisionAgentWorld world(R"({ "name": "choose", "entities": ["tagret"], "options": [ { "name": "act" }, { "name": "idle" } ] })");
    (void)world.Agent();
    world.Step(30);
    EXPECT_EQ(world.Log.Count(LogLevel::Error, "'tagret'"), 1u);
}

TEST(DecisionContent, APlaceSlotNothingFillsIsReportedOnce)
{
    DecisionAgentWorld world;
    world.ActWherePlaced(R"({
        "slots": [{ "name": "self" }, { "name": "alleis", "required": false }],
        "generators": [{ "generator": "candidates.generator.points", "arguments": { "slot": "self" } }],
        "selection": { "mode": "best" } })");
    (void)world.Agent();
    world.Step(120);
    EXPECT_EQ(world.Log.Count(LogLevel::Error, "'alleis'"), 1u);
    EXPECT_EQ(world.Log.Count(LogLevel::Error, kDecisionPlacePath), 1u) << "the message does not name the file";
}

TEST(DecisionContent, APlaceThatDoesNotLoadIsReportedOnceUntilItsFileChanges)
{
    DecisionAgentWorld world;
    world.ActWherePlaced(R"({
        "slots": [{ "name": "self" }],
        "generators": [{ "generator": "candidates.generator.piontz", "arguments": { "slot": "self" } }],
        "selection": { "mode": "best" } })");
    const EntityId agent = world.Agent();
    world.Step(240);
    EXPECT_EQ(world.Log.Count(LogLevel::Error, "candidates.generator.piontz"), 1u);
    EXPECT_EQ(world.StateOf(agent).Running, world.Idle);

    world.WritePlace(kWhereItStands);
    world.Assets.Registry.NoteContentChanged(kDecisionPlacePath);
    world.Step(240);
    EXPECT_EQ(world.StateOf(agent).Running, world.Act) << world.Agents->Describe(agent);
}

TEST(DecisionContent, APlaceThatIsAnotherTypeOfFileIsReportedOnce)
{
    DecisionAgentWorld world;
    world.ActWherePlaced();
    world.Profile.Options[0].Position = std::string(kDecisionTablePath);
    const EntityId agent = world.Agent();
    world.Step(60);
    EXPECT_EQ(world.StateOf(agent).Running, world.Idle) << world.Agents->Describe(agent);
    EXPECT_EQ(world.Log.Count(LogLevel::Error, "Decision place '" + std::string(kDecisionTablePath)), 1u);
}

TEST(DecisionContent, APlaceWithMoreSlotsThanAnAgentFillsIsReported)
{
    std::string slots = R"({ "name": "self" })";
    for (int i = 0; i < 16; ++i)
        slots += std::format(R"(, {{ "name": "extra_{}" }})", i);
    DecisionAgentWorld world;
    world.ActWherePlaced(R"({ "slots": [)" + slots + R"(],
        "generators": [{ "generator": "candidates.generator.points", "arguments": { "slot": "self" } }],
        "selection": { "mode": "best" } })");
    for (int i = 0; i < 16; ++i)
        world.Agents->RegisterSlot(std::format("extra_{}", i), [](const DecisionSlotQuery&) { return std::nullopt; });
    (void)world.Agent();
    world.Step(30);
    EXPECT_EQ(world.Log.Count(LogLevel::Error, "17 slots to fill"), 1u);
}

TEST(DecisionContent, ATableThatDoesNotLoadIsReportedOnce)
{
    DecisionAgentWorld world(R"({ "name": "choose", "options": [ { "name": "act", "considerations": [ {} ] } ] })");
    (void)world.Agent();
    world.Step(240);
    EXPECT_EQ(world.Log.Count(LogLevel::Error, "choose"), 1u);
}

TEST(DecisionContent, APlaceThatAsksForMoreThanAPlaceRunHoldsIsReportedOnce)
{
    DecisionAgentWorld world;
    world.ActWherePlaced(R"({
        "slots": [{ "name": "self" }],
        "generators": [{ "generator": "candidates.generator.points", "arguments": { "slot": "self" } }],
        "limits": { "candidates": 257 },
        "selection": { "mode": "best" } })");
    const EntityId agent = world.Agent();
    world.Step(120);
    EXPECT_EQ(world.StateOf(agent).Running, world.Idle);
    EXPECT_EQ(world.Log.Count(LogLevel::Error, "256 candidates"), 1u);
}

TEST(DecisionContent, APlaceThatAsksForAllAPlaceRunHoldsRuns)
{
    DecisionAgentWorld world;
    world.ActWherePlaced(R"({
        "slots": [{ "name": "self" }],
        "generators": [{ "generator": "candidates.generator.points", "arguments": { "slot": "self" } }],
        "limits": { "candidates": 256 },
        "selection": { "mode": "best" } })");
    const EntityId agent = world.Agent();
    world.Step(60);
    EXPECT_EQ(world.StateOf(agent).Running, world.Act) << world.Agents->Describe(agent);
    EXPECT_TRUE(world.Log.Errors().empty());
}
