// What an agent lacks for its profile to work on it, asked before it decides, and what its first decision logs of it.

#include "DecisionAgentWorld.h"

#include <logic/Claims.h>
#include <logic/decision/DecisionAgentLacks.h>
#include <perception/HearingSensor.h>
#include <spatial/sight/SightComponents.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace
{
    using Kind = DecisionAgentLackKind;

    struct SensingAgentWorld : DecisionAgentWorld
    {
        SensingAgentWorld()
        {
            Entities.RegisterComponent<SightSensor>();
            Entities.RegisterComponent<HearingSensor>();
            Profile.Hostile = "test.hostile";
        }

        EntityId Seeing()
        {
            const EntityId agent = Agent();
            Entities.AddComponent<SightSensor>(agent, SightSensor{});
            return agent;
        }

        std::vector<DecisionAgentLack> LacksOf(EntityId agent)
        {
            TacticTable table(Profile);
            std::vector<std::string> errors;
            (void)table.Update(Assets, &Queries, &Entities.GetResource<GameplayTagRegistry>(), errors);
            EXPECT_NE(table.Table(), nullptr) << (errors.empty() ? "" : errors.front());
            return FindDecisionAgentLacks(Entities, agent, Profile, table);
        }

        std::vector<Kind> KindsOf(EntityId agent)
        {
            std::vector<Kind> kinds;
            for (const DecisionAgentLack& lack : LacksOf(agent))
                kinds.push_back(lack.Kind);
            return kinds;
        }

        GameplayTagId Tag(std::string_view name) { return *Entities.GetResource<GameplayTagRegistry>().RegisterTag(name); }
    };
}

TEST(DecisionAgentLacks, AnAgentWithWhatItsProfileUsesLacksNothing)
{
    SensingAgentWorld world;
    EXPECT_TRUE(world.LacksOf(world.Seeing()).empty());
}

TEST(DecisionAgentLacks, AnAgentWithNoSensorNeedsAGroupThatSharesWhatItsMembersSense)
{
    SensingAgentWorld world;
    const EntityId agent = world.Agent();
    EXPECT_EQ(world.KindsOf(agent), std::vector<Kind>{ Kind::Senses });

    world.Entities.AddComponent<ObservationSharing>(agent, ObservationSharing{ .Group = kSquad });
    EXPECT_TRUE(world.LacksOf(agent).empty());

    const EntityId listening = world.Agent();
    world.Entities.AddComponent<HearingSensor>(listening, HearingSensor{});
    EXPECT_TRUE(world.LacksOf(listening).empty());

    world.Profile.Hostile.clear();
    EXPECT_TRUE(world.LacksOf(world.Agent()).empty()) << "a profile that hunts nothing was asked for eyes";
}

TEST(DecisionAgentLacks, ASightSensorMustLookForTheHostileTagOrOneAboveOrBeneathIt)
{
    SensingAgentWorld world;
    const auto lookingFor = [&](std::string_view tag) {
        const EntityId agent = world.Agent();
        world.Entities.AddComponent<SightSensor>(agent, SightSensor{ .LooksFor = world.Tag(tag) });
        return world.KindsOf(agent);
    };
    EXPECT_EQ(lookingFor("test.decoy"), std::vector<Kind>{ Kind::SightOfHostile });
    EXPECT_TRUE(lookingFor("test").empty());
    EXPECT_TRUE(lookingFor("test.hostile.big").empty());
}

TEST(DecisionAgentLacks, EachAbilityNotGrantedIsNamedOnceHoweverManyTacticsRunIt)
{
    SensingAgentWorld world;
    world.Profile.Tactics.push_back(DecisionTacticUse{ .Name = "act_again", .Tactic = std::string(kActTactic) });
    world.Granted = { world.Idle };
    const std::vector<DecisionAgentLack> lacks = world.LacksOf(world.Seeing());
    ASSERT_EQ(lacks.size(), 1u);
    EXPECT_EQ(lacks.front().Kind, Kind::Ability);
    EXPECT_EQ(lacks.front().Subject, kActAbility);
    EXPECT_NE(lacks.front().Text.find("'act'"), std::string::npos) << lacks.front().Text;
}

TEST(DecisionAgentLacks, AnAgentThatCanHoldNoAbilityLacksThatRatherThanEachAbility)
{
    SensingAgentWorld world;
    const EntityId agent = world.Seeing();
    world.Entities.RemoveComponent<AbilityGrants>(agent);
    const std::vector<DecisionAgentLack> lacks = world.LacksOf(agent);
    ASSERT_EQ(lacks.size(), 1u);
    EXPECT_EQ(lacks.front().Kind, Kind::Component);
    EXPECT_EQ(lacks.front().Subject, "sencha.ability_grants");
}

TEST(DecisionAgentLacks, AComponentItsAbilitiesActOnIsNamedOnce)
{
    SensingAgentWorld world;
    AbilityDefinition walks;
    walks.ActorComponents = { "sencha.navigation.agent" };
    for (const std::string_view ability : { kActAbility, kIdleAbility })
        (void)world.Entities.GetResource<AbilityRegistry>().Define(ability, walks);
    const EntityId agent = world.Seeing();
    const std::vector<DecisionAgentLack> lacks = world.LacksOf(agent);
    ASSERT_EQ(lacks.size(), 1u);
    EXPECT_EQ(lacks.front().Kind, Kind::Component);
    EXPECT_EQ(lacks.front().Subject, "sencha.navigation.agent");

    world.Entities.AddComponent<NavAgent>(agent, NavAgent{});
    EXPECT_EQ(world.KindsOf(agent), std::vector<Kind>{ Kind::BuildProfile }) << "it has one that walks nowhere";
    world.Entities.TryGet<NavAgent>(agent)->Profile = "test.navigation.biped";
    EXPECT_EQ(world.KindsOf(agent), std::vector<Kind>{ Kind::BuildProfile }) << "no such tag";
    (void)world.Tag("test.navigation.biped");
    EXPECT_TRUE(world.LacksOf(agent).empty());
}

TEST(DecisionAgentLacks, AnAbilityThatNothingDefinesIsSaidOnceWhetherGrantedOrNot)
{
    SensingAgentWorld world;
    AbilityRegistry& abilities = world.Entities.GetResource<AbilityRegistry>();
    abilities.Undefine(abilities.Find(kActAbility));
    EXPECT_EQ(world.KindsOf(world.Seeing()), std::vector<Kind>{ Kind::UndefinedAbility });
    world.Granted = { world.Idle };
    EXPECT_EQ(world.KindsOf(world.Seeing()), std::vector<Kind>{ Kind::UndefinedAbility });
}

TEST(DecisionAgentLacks, AClaimNeedsAGroup)
{
    SensingAgentWorld world;
    const EntityId agent = world.Seeing();
    world.ActAlso(R"(, "claim": { "tag": "test.claim.act", "count": 1 })");
    EXPECT_EQ(world.KindsOf(agent), std::vector<Kind>{ Kind::Group });
    world.Entities.AddComponent<ObservationSharing>(agent, ObservationSharing{ .Group = "test.undeclared" });
    EXPECT_EQ(world.KindsOf(agent), std::vector<Kind>{ Kind::Group }) << "a group that is no tag is none";
    world.Entities.TryGet<ObservationSharing>(agent)->Group = kSquad;
    EXPECT_TRUE(world.LacksOf(agent).empty());
}

TEST(DecisionAgentLacks, AQuestionAboutAlliesNeedsAGroup)
{
    SensingAgentWorld world;
    const EntityId agent = world.Seeing();
    world.Step();
    world.EditTactic(kActTactic, R"({ "ability": "asset://abilities/test/act.sdata",
        "needs": [ { "query": "decision.allies.count", "require": { "min": 1 } } ] })");
    EXPECT_EQ(world.KindsOf(agent), std::vector<Kind>{ Kind::Group });
}

TEST(DecisionAgentLacks, WhatTheFirstOfAProfilesAgentsLacksIsLoggedOnceWhenItFirstDecides)
{
    SensingAgentWorld world;
    world.Entities.AddResource<ClaimBoard>();
    (void)world.Tag("test.claim.act");
    world.ActAlso(R"(, "claim": { "tag": "test.claim.act", "count": 1 })");
    for (int i = 0; i < 3; ++i)
        (void)world.Agent();
    world.Step(60);
    EXPECT_EQ(world.Log.Warnings().size(), 2u);
    EXPECT_EQ(world.Log.Count(LogLevel::Warning, "'chooser': its agent has no sensor"), 1u);
    EXPECT_EQ(world.Log.Count(LogLevel::Warning, "'chooser': its agent is in no group"), 1u);
}

TEST(DecisionAgentLacks, AnAgentThatLacksNothingDoesNotHideOneOfItsProfileThatDoes)
{
    SensingAgentWorld world;
    (void)world.Seeing();
    world.Step(60);
    ASSERT_TRUE(world.Log.Warnings().empty());
    (void)world.Agent();
    world.Step(60);
    EXPECT_EQ(world.Log.Count(LogLevel::Warning, "'chooser': its agent has no sensor"), 1u);
}
