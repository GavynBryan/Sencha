// The decision.allies.* queries read who shares a group with an agent, as the last decision pass found them.

#include "DecisionAgentWorld.h"

#include <logic/decision/DecisionAllies.h>
#include <logic/decision/DecisionAllyVocabulary.h>
#include <perception/PerceptionFrame.h>
#include <perception/PerceptionVocabulary.h>

#include <gtest/gtest.h>

#include <initializer_list>
#include <vector>

namespace
{
    constexpr GameplayTagId kPack{ 1 };
    constexpr GameplayTagId kOtherPack{ 2 };
    constexpr GameplayTagId kGathering{ 3 };

    constexpr std::string_view kStand = "asset://data/test/stand.sdata";
    constexpr std::string_view kGather = "asset://data/test/gather.sdata";

    // Agents of two kinds that have known of one target, which stands at the origin.
    struct AllyWorld
    {
        World Entities;
        PerceptionSenses Senses;
        DecisionProfile Soldier;
        DecisionProfile Stalker;
        EntityId Target;
        DecisionAllyQueries Queries{ Entities };

        AllyWorld()
        {
            Entities.RegisterComponent<DecisionAgent>();
            Entities.RegisterComponent<WorldTransform>();
            Senses = EnsurePerceptionSenses(Entities);
            Entities.AddResource<PerceptionFrame>();
            Entities.EnsureResource<DecisionAllies>();
            Target = Entities.CreateEntity();
        }

        DecisionAllies& Allies() { return Entities.GetResource<DecisionAllies>(); }

        EntityId Add(const DecisionProfile& profile, const Vec3d& at, GameplayTagId group = kPack)
        {
            const EntityId entity = Entities.CreateEntity();
            Entities.AddComponent(entity, DecisionAgent{});
            Entities.AddComponent(entity, WorldTransform{ Transform3f(at, Quatf::Identity(), Vec3d::One()) });
            Allies().Add({ .Entity = entity, .Group = group, .Profile = &profile, .AllyRadius = profile.AllyRadius,
                           .At = at });
            AgentOf(entity).Target = Target;
            AgentOf(entity).Engaged = true;
            return entity;
        }

        DecisionAgent& AgentOf(EntityId entity) { return *Entities.TryGet<DecisionAgent>(entity); }

        void Head(EntityId entity, const Vec3d& to)
        {
            AgentOf(entity).HasDestination = true;
            AgentOf(entity).Destination = to;
        }

        void TargetSees(std::initializer_list<EntityId> seen)
        {
            PerceptionFrame& frame = Entities.GetResource<PerceptionFrame>();
            frame.Begin(1);
            frame.BeginScan(Target, Senses.Sight);
            for (const EntityId entity : seen)
                frame.Add(entity, Vec3d::Zero(), 1.0f);
            frame.EndScan(ScanCoverage::Complete);
            frame.Publish();
        }
    };

    void StandAt(DecisionAgentWorld& world, EntityId agent, float x)
    {
        world.Entities.TryGet<WorldTransform>(agent)->Value.Position = Vec3d(x, 0.0f, 0.0f);
    }

    // Agents that know of a target, one a metre along from the last.
    std::vector<EntityId> EngagedSquad(DecisionAgentWorld& world, int count)
    {
        const std::vector<EntityId> squad = SquadAgents(world, count);
        for (std::size_t index = 0; index < squad.size(); ++index)
        {
            world.Entities.TryGet<DecisionAgent>(squad[index])->Engaged = true;
            StandAt(world, squad[index], static_cast<float>(index));
        }
        return squad;
    }
}

TEST(DecisionAllies, AreTheOthersOfItsGroupInTheFightWithinItsRadius)
{
    AllyWorld world;
    world.Soldier.AllyRadius = 10.0f;
    const EntityId self = world.Add(world.Soldier, Vec3d::Zero());
    world.Add(world.Soldier, Vec3d(5.0f, 0.0f, 0.0f));
    world.Add(world.Stalker, Vec3d(0.0f, 0.0f, 10.0f));
    world.Add(world.Soldier, Vec3d(10.5f, 0.0f, 0.0f));
    world.Add(world.Soldier, Vec3d(3.0f, 0.0f, 0.0f), kOtherPack);
    world.AgentOf(world.Add(world.Soldier, Vec3d(4.0f, 0.0f, 0.0f))).Engaged = false;
    EXPECT_EQ(world.Queries.Count(self), 2);
    EXPECT_EQ(world.Queries.Count(self, AllyKind::Own), 1);
    EXPECT_EQ(world.Queries.Count(self, AllyKind::Other), 1);
}

TEST(DecisionAllies, ARadiusOfZeroCountsTheWholeGroup)
{
    AllyWorld world;
    const EntityId self = world.Add(world.Soldier, Vec3d::Zero());
    world.Add(world.Soldier, Vec3d(5000.0f, 0.0f, 0.0f));
    EXPECT_EQ(world.Queries.Count(self), 1);
}

TEST(DecisionAllies, OneWithoutAGroupHasNoneAndAnEntityThatDoesNotDecideHasNoAnswer)
{
    AllyWorld world;
    const EntityId first = world.Add(world.Soldier, Vec3d::Zero(), GameplayTagId{});
    world.Add(world.Soldier, Vec3d(1.0f, 0.0f, 0.0f), GameplayTagId{});
    EXPECT_EQ(world.Queries.Count(first), 0);
    EXPECT_FALSE(world.Queries.Count(world.Target).has_value());
    EXPECT_FALSE(world.Queries.Places(world.Target).has_value());
    EXPECT_FALSE(world.Queries.SecondsSinceSeen(world.Target).has_value());
    EXPECT_FALSE(world.Queries.ShareArrived(world.Target, kGathering).has_value());
}

TEST(DecisionAllies, OfMoreThanTheMostTheNearestAreCounted)
{
    AllyWorld world;
    const EntityId self = world.Add(world.Soldier, Vec3d::Zero());
    constexpr int kMost = static_cast<int>(kMostDecisionAllies);
    for (int ally = 0; ally < kMost; ++ally)
        world.Add(world.Soldier, Vec3d(100.0f - static_cast<float>(ally), 0.0f, 0.0f));
    EXPECT_EQ(world.Queries.Places(self)->front(), Vec3d(100.0f, 0.0f, 0.0f));

    world.Add(world.Soldier, Vec3d(1.0f, 0.0f, 0.0f));
    const std::vector<Vec3d> places = *world.Queries.Places(self);
    ASSERT_EQ(places.size(), kMostDecisionAllies);
    EXPECT_EQ(places.front(), Vec3d(99.0f, 0.0f, 0.0f)) << "the farthest gave way";
    EXPECT_EQ(places.back(), Vec3d(1.0f, 0.0f, 0.0f));
}

TEST(DecisionAllies, AnAllysPlaceIsWhereItIsHeadedOrWhereItStands)
{
    AllyWorld world;
    const EntityId self = world.Add(world.Soldier, Vec3d::Zero());
    const EntityId ally = world.Add(world.Soldier, Vec3d(5.0f, 0.0f, 0.0f));
    EXPECT_EQ(world.Queries.Places(self), (std::vector<Vec3d>{ Vec3d(5.0f, 0.0f, 0.0f) }));
    world.Head(ally, Vec3d(0.0f, 0.0f, 9.0f));
    EXPECT_EQ(world.Queries.Places(self), (std::vector<Vec3d>{ Vec3d(0.0f, 0.0f, 9.0f) }));
}

TEST(DecisionAllies, TheNearestToTheTargetIsPickedByKindAndByWhetherTheTargetSeesIt)
{
    AllyWorld world;
    const EntityId self = world.Add(world.Soldier, Vec3d(20.0f, 0.0f, 0.0f));
    world.Add(world.Soldier, Vec3d(2.0f, 0.0f, 0.0f));
    const EntityId near = world.Add(world.Stalker, Vec3d(4.0f, 0.0f, 0.0f));
    world.Add(world.Stalker, Vec3d(8.0f, 0.0f, 0.0f));
    EXPECT_FLOAT_EQ(*world.Queries.TargetDistance(self), 2.0f);
    EXPECT_FLOAT_EQ(*world.Queries.TargetDistance(self, AllyKind::Other), 4.0f);
    EXPECT_EQ(world.Queries.Count(self, AllyKind::Any, AllyView::Unseen, 6.0f), 2);

    world.TargetSees({ near });
    EXPECT_FLOAT_EQ(*world.Queries.TargetDistance(self, AllyKind::Other, AllyView::Unseen), 8.0f);
    EXPECT_EQ(world.Queries.NearestTarget(self, AllyKind::Other, AllyView::Unseen), Vec3d(8.0f, 0.0f, 0.0f));
    EXPECT_FALSE(world.Queries.TargetDistance(self, AllyKind::Other, AllyView::Unseen, 6.0f).has_value());
    EXPECT_FALSE(world.Queries.NearestTarget(self, AllyKind::Other, AllyView::Unseen, 6.0f).has_value());
    EXPECT_EQ(world.Queries.Count(self, AllyKind::Any, AllyView::Seen), 1);
}

TEST(DecisionAllies, NoneIsNearATargetTheAskerHasNeverKnown)
{
    AllyWorld world;
    const EntityId self = world.Add(world.Soldier, Vec3d(20.0f, 0.0f, 0.0f));
    world.Add(world.Soldier, Vec3d(1.0f, 0.0f, 0.0f));
    world.AgentOf(self).Engaged = false;
    EXPECT_EQ(world.Queries.Count(self), 1) << "the ally knows of one";
    EXPECT_EQ(world.Queries.Count(self, AllyKind::Any, AllyView::Any, 100.0f), 0);
    EXPECT_FALSE(world.Queries.TargetDistance(self).has_value());
    EXPECT_FALSE(world.Queries.NearestTarget(self).has_value());
}

TEST(DecisionAllies, TheBearingIsTheirMiddleDirectionAndNoneWhenTheySurroundTheTarget)
{
    AllyWorld world;
    const EntityId self = world.Add(world.Soldier, Vec3d(3.0f, 0.0f, 3.0f));
    world.Add(world.Soldier, Vec3d(0.0f, 0.0f, 20.0f));
    EXPECT_EQ(world.Queries.Bearing(self)->Forward, Vec3d(0.0f, 0.0f, 1.0f));
    world.Add(world.Soldier, Vec3d(0.0f, 0.0f, -5.0f));
    EXPECT_FALSE(world.Queries.Bearing(self).has_value());
}

TEST(DecisionAllies, TheGroupSawTheTargetWhenAnyOfItDid)
{
    AllyWorld world;
    const EntityId self = world.Add(world.Soldier, Vec3d::Zero());
    const EntityId ally = world.Add(world.Soldier, Vec3d(5.0f, 0.0f, 0.0f));
    world.AgentOf(self).SecondsSinceSeen = 5.0f;
    world.AgentOf(ally).SecondsSinceSeen = 1.0f;
    EXPECT_FLOAT_EQ(*world.Queries.SecondsSinceSeen(self), 1.0f);
    world.AgentOf(ally).SecondsSinceSeen = 9.0f;
    EXPECT_FLOAT_EQ(*world.Queries.SecondsSinceSeen(self), 5.0f);
}

TEST(DecisionAllies, TheShareArrivedCountsItselfAndOnlyThoseRunningTheTactic)
{
    AllyWorld world;
    const EntityId self = world.Add(world.Soldier, Vec3d(1.5f, 0.0f, 0.0f));
    const EntityId there = world.Add(world.Soldier, Vec3d(0.0f, 5.0f, 1.0f));
    const EntityId far = world.Add(world.Soldier, Vec3d(10.0f, 0.0f, 0.0f));
    const EntityId other = world.Add(world.Soldier, Vec3d::Zero());
    for (const EntityId entity : { self, there, far, other })
        world.Head(entity, Vec3d::Zero());
    for (const EntityId entity : { self, there, far })
        world.AgentOf(entity).SinceTactics.Begin({ &kGathering, 1 });
    EXPECT_FLOAT_EQ(*world.Queries.ShareArrived(self, kGathering), 0.5f) << "height does not keep one away";
    EXPECT_FLOAT_EQ(*world.Queries.ShareArrived(self, kGathering, 1.0f), 0.25f);
    EXPECT_EQ(world.Queries.CountRunning(self, kGathering), 2);
    EXPECT_EQ(world.Queries.CountRunning(self, kGathering, AllyKind::Other), 0);
    world.AgentOf(there).SinceTactics.End();
    EXPECT_FLOAT_EQ(*world.Queries.ShareArrived(self, kGathering), 0.5f) << "its move ended because it is there";
    world.AgentOf(there).SinceTactics.Advance(0.1f);
    EXPECT_FLOAT_EQ(*world.Queries.ShareArrived(self, kGathering), 0.25f) << "it has turned to something else";
}

TEST(DecisionAllies, AreGatheredOnceADecisionAndAfreshOutsideAPass)
{
    AllyWorld world;
    world.Allies().BeginPass();
    const EntityId self = world.Add(world.Soldier, Vec3d::Zero());
    const EntityId ally = world.Add(world.Soldier, Vec3d(5.0f, 0.0f, 0.0f));
    EXPECT_EQ(world.Queries.Count(self), 1);
    world.AgentOf(ally).Engaged = false;
    EXPECT_EQ(world.Queries.Count(self), 1) << "the same decision";
    EXPECT_EQ(AlliesOf(world.Entities, ally).front().Entity, self) << "another asker is not given the first's";
    EXPECT_TRUE(AlliesOf(world.Entities, EntityId{}).empty());
    world.Allies().BeginDecision();
    EXPECT_EQ(world.Queries.Count(self), 0);
    world.AgentOf(ally).Engaged = true;
    world.Allies().EndPass();
    EXPECT_EQ(world.Queries.Count(self), 1);
    world.AgentOf(ally).Engaged = false;
    EXPECT_EQ(world.Queries.Count(self), 0);
}

TEST(DecisionAllies, APassCountsThoseItDecidesForAndTellsKindsApartByTheirProfiles)
{
    DecisionAgentWorld world;
    world.OtherProfile = world.Profile;
    std::vector<EntityId> agents;
    for (int index = 0; index < 5; ++index)
    {
        const EntityId agent = agents.emplace_back(world.Agent());
        world.Entities.AddComponent(agent, ObservationSharing{ .Group = kSquad });
        world.Entities.TryGet<DecisionAgent>(agent)->Engaged = true;
    }
    world.OnOtherProfile = { agents[1] };
    world.LeftAlone = { agents[2] };
    const EntityId frozen = world.Entities.CreateEntity(StoragePartitionId{ 6 });
    world.Entities.AddComponent(frozen, DecisionAgent{});
    world.Entities.TryGet<DecisionAgent>(frozen)->Engaged = true;
    world.Entities.AddComponent(frozen, ObservationMemory{});
    world.Entities.AddComponent(frozen, WorldTransform{ Transform3f::Identity() });
    world.Entities.AddComponent(frozen, ObservationSharing{ .Group = kSquad });

    const DecisionAllyQueries queries(world.Entities);
    EXPECT_EQ(queries.Count(agents[0]), 0) << "nothing has decided yet";
    world.Step();
    EXPECT_EQ(queries.Count(agents[0]), 3) << "one was left alone, and one is where the pass does not think";
    EXPECT_EQ(queries.Count(agents[0], AllyKind::Other), 1);
    world.Entities.DestroyEntity(agents[3]);
    EXPECT_EQ(queries.Count(agents[0]), 2) << "one is gone since the pass";
}

TEST(DecisionAllies, APassReadsTheRadiusOffTheProfileAndCountsThoseItLeftOut)
{
    DecisionAgentWorld world;
    ASSERT_EQ(ReadProfile(R"({ "name": "chooser", "hostile": "test.hostile", "ally_radius": 40, "decision_seconds": 0,
                               "tactics": [ { "name": "act", "tactic": "asset://data/test/act.sdata" } ] })", world.Profile), "");
    const int most = static_cast<int>(kMostDecisionAllies);
    const std::vector<EntityId> squad = EngagedSquad(world, most + 2);
    world.Step();
    EXPECT_EQ(world.Allies.Count(squad.front()), most);
    EXPECT_EQ(world.Agents->Stats().AlliesLeftOut, 0u) << "nothing asked during the pass";

    world.EditTactic(kActTactic, R"({ "ability": "asset://abilities/test/act.sdata",
        "needs": [ { "query": "decision.allies.count", "require": { "min": 1 } } ] })");
    world.Step();
    EXPECT_EQ(world.Agents->Stats().AlliesLeftOut, squad.size()) << "each has one more than it counts";

    world.Profile.AllyRadius = 3.0f;
    world.Step();
    EXPECT_EQ(world.Allies.Count(squad.front()), 3);
}

TEST(DecisionAllies, ADecisionReadsWhatThoseBeforeItInThePassHaveChanged)
{
    DecisionAgentWorld world;
    world.Profile.DecisionSeconds = 0.0f;
    world.AddDataFile(kStand, "decision.tactic", R"({ "ability": "asset://abilities/test/act.sdata",
        "needs": [ { "query": "decision.allies.count", "require": { "max": 0 } } ] })");
    world.Profile.Tactics.front().Tactic = std::string(kStand);
    const std::vector<EntityId> squad = EngagedSquad(world, 2);
    world.WhenChosen = [&](EntityId agent) {
        if (agent != squad[0])
            return;
        EXPECT_EQ(world.Allies.Count(squad[1]), 1);
        world.Entities.TryGet<DecisionAgent>(squad[0])->Engaged = false;
    };
    world.Step();
    EXPECT_EQ(world.StateOf(squad[0]).Option, 1u) << "it had an ally";
    EXPECT_EQ(world.StateOf(squad[1]).Option, 0u) << "it has none by the time it decides";
}

TEST(DecisionAllies, AGroupGathersUntilHalfOfItIsThere)
{
    DecisionAgentWorld world;
    (void)world.Entities.GetResource<GameplayTagRegistry>().RegisterTag("test.gathering");
    world.RunPlaces(kWhereItStands);
    world.PlaceRuns = 100;
    world.LetAbilitiesLast();
    world.AddDataFile(kGather, "decision.tactic", R"({ "ability": "asset://abilities/test/idle.sdata",
        "tags": [ "test.gathering" ], "position": "asset://data/test/here.sdata" })");
    world.AddDataFile(kStand, "decision.tactic", R"({ "ability": "asset://abilities/test/act.sdata" })");
    ASSERT_EQ(ReadProfile(R"({ "name": "chooser", "hostile": "test.hostile", "decision_seconds": 0, "states": [
        { "name": "gather", "tactics": [ { "name": "gather", "tactic": "asset://data/test/gather.sdata" } ],
          "exits": [ { "to": "fight", "when": [
              { "query": "decision.state_seconds", "require": { "min": 0.5 } },
              { "query": "decision.allies.share_arrived", "arguments": { "tag": { "tag": "test.gathering" } }, "require": { "min": 0.5 } } ] } ] },
        { "name": "fight", "tactics": [ { "name": "stand", "tactic": "asset://data/test/stand.sdata" } ] } ] })", world.Profile), "");
    const std::vector<EntityId> squad = EngagedSquad(world, 4);
    const auto stepAsMovesEndOnArrival = [&](int ticks) {
        for (int tick = 0; tick < ticks; ++tick)
        {
            for (const EntityId agent : squad)
                if (world.Decisions.Arrived(agent) == true)
                    world.EndAbility(agent);
            world.StepWithAbilities(1);
        }
    };
    world.StepWithAbilities(2);
    for (const EntityId agent : squad)
        StandAt(world, agent, 50.0f);
    stepAsMovesEndOnArrival(60);
    StandAt(world, squad[0], 0.0f);
    stepAsMovesEndOnArrival(60);
    for (const EntityId agent : squad)
        EXPECT_EQ(world.StateOf(agent).State, 0u) << "one of four is there";

    StandAt(world, squad[1], 1.0f);
    stepAsMovesEndOnArrival(2);
    EXPECT_EQ(world.StateOf(squad[0]).State, 1u) << world.Agents->Describe(squad[0]);
}
