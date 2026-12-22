// The decision.* queries read an agent's decision, what it sees this tick and
// what it remembers of its target.

#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <logic/decision/DecisionAgent.h>
#include <logic/decision/DecisionVocabulary.h>
#include <math/Quat.h>
#include <perception/ObservationMemory.h>
#include <perception/PerceptionFrame.h>
#include <perception/PerceptionVocabulary.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

namespace
{
    struct AgentWorld
    {
        AgentWorld()
        {
            Entities.RegisterComponent<DecisionAgent>();
            Entities.RegisterComponent<ObservationMemory>();
            Entities.RegisterComponent<WorldTransform>();
            Senses = EnsurePerceptionSenses(Entities);
            Entities.AddResource<PerceptionFrame>();
            Agent = Entities.CreateEntity();
            Target = Entities.CreateEntity();
            DecisionAgent decision;
            decision.Target = Target;
            Entities.AddComponent<DecisionAgent>(Agent, decision);
            Entities.AddComponent<WorldTransform>(Agent, WorldTransform{});
        }

        void Remember(const Vec3d& position)
        {
            ObservationMemory memory;
            memory.Entries[0].Subject = Target;
            memory.Entries[0].Position = position;
            memory.Entries[0].Confidence = 1.0f;
            memory.Count = 1;
            Entities.AddComponent<ObservationMemory>(Agent, memory);
        }

        void Sight(bool seen)
        {
            PerceptionFrame& frame = Entities.GetResource<PerceptionFrame>();
            frame.Begin(1);
            frame.BeginScan(Agent, Senses.Sight);
            if (seen)
                frame.Add(Target, Vec3d(1.0f, 0.0f, 0.0f), 1.0f);
            frame.EndScan(ScanCoverage::Complete);
            frame.Publish();
        }

        World Entities;
        PerceptionSenses Senses;
        EntityId Agent;
        EntityId Target;
        DecisionQueries Queries{ Entities };
    };
}

TEST(DecisionQueries, AnEntityWithNoDecisionIsUnavailable)
{
    AgentWorld world;
    const EntityId bystander = world.Entities.CreateEntity();
    EXPECT_FALSE(world.Queries.Target(bystander).has_value());
    EXPECT_FALSE(world.Queries.Destination(bystander).has_value());
    EXPECT_FALSE(world.Queries.SeesTarget(bystander).has_value());
    EXPECT_FALSE(world.Queries.TargetWithin(bystander, 10.0).has_value());
    EXPECT_FALSE(world.Queries.TargetOnLeft(bystander).has_value());
}

TEST(DecisionQueries, TheTargetAndDestinationComeFromTheDecision)
{
    AgentWorld world;
    EXPECT_EQ(world.Queries.Target(world.Agent), world.Target);
    EXPECT_FALSE(world.Queries.Destination(world.Agent).has_value()) << "no option has sent it anywhere";

    DecisionAgent& decision = *world.Entities.TryGet<DecisionAgent>(world.Agent);
    decision.HasDestination = true;
    decision.Destination = Vec3d(3.0f, 0.0f, -2.0f);
    ASSERT_TRUE(world.Queries.Destination(world.Agent).has_value());
    EXPECT_FLOAT_EQ(world.Queries.Destination(world.Agent)->X, 3.0f);

    world.Entities.DestroyEntity(world.Target);
    EXPECT_FALSE(world.Queries.Target(world.Agent).has_value()) << "a dead target is no target";
}

TEST(DecisionQueries, SeeingTheTargetIsThisTicksSight)
{
    AgentWorld world;
    world.Sight(true);
    EXPECT_EQ(world.Queries.SeesTarget(world.Agent), true);
    world.Sight(false);
    EXPECT_EQ(world.Queries.SeesTarget(world.Agent), false);
}

TEST(DecisionQueries, DistanceAndSideAreReadFromWhereTheTargetIsRemembered)
{
    AgentWorld world;
    EXPECT_EQ(world.Queries.TargetWithin(world.Agent, 100.0), false) << "nothing remembered";

    world.Remember(Vec3d(-4.0f, 0.0f, 0.0f));
    EXPECT_EQ(world.Queries.TargetWithin(world.Agent, 5.0), true);
    EXPECT_EQ(world.Queries.TargetWithin(world.Agent, 3.0), false);
    EXPECT_EQ(world.Queries.TargetOnLeft(world.Agent), true);

    // Turned half a circle, the same place is on its right.
    world.Entities.TryGet<WorldTransform>(world.Agent)->Value.Rotation =
        Quatf::FromAxisAngle(Vec3d::Up(), 3.14159265f);
    EXPECT_EQ(world.Queries.TargetOnLeft(world.Agent), false);
}
