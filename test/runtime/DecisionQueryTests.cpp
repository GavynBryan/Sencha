// The decision.* queries read an agent's decision, what it sees this tick and
// what it remembers of its target.

#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <logic/decision/DecisionAgent.h>
#include <logic/decision/DecisionVocabulary.h>
#include <math/Angle.h>
#include <math/Quat.h>
#include <perception/ObservationMemory.h>
#include <perception/PerceptionFrame.h>
#include <perception/PerceptionVocabulary.h>
#include <physics/PhysicsWorld.h>
#include <world/GravityFrame.h>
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
            Entities.RegisterComponent<GravityFrame>();
            Senses = EnsurePerceptionSenses(Entities);
            Entities.AddResource<PerceptionFrame>();
            Agent = Entities.CreateEntity();
            Target = Entities.CreateEntity();
            DecisionAgent decision;
            decision.Target = Target;
            Entities.AddComponent<DecisionAgent>(Agent, decision);
            Entities.AddComponent<WorldTransform>(Agent, WorldTransform{});
        }

        void Remember(const Vec3d& position, const Vec3d& velocity = Vec3d::Zero())
        {
            ObservationMemory memory;
            memory.Entries[0].Subject = Target;
            memory.Entries[0].Position = position;
            memory.Entries[0].Velocity = velocity;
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

        DecisionAgent& Decision() { return *Entities.TryGet<DecisionAgent>(Agent); }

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

TEST(DecisionQueries, WhatIsRememberedOfTheTargetIsUnavailableWithoutOne)
{
    AgentWorld world;
    EXPECT_EQ(world.Queries.HasTarget(world.Agent), false);
    EXPECT_FALSE(world.Queries.TargetDistance(world.Agent).has_value());
    EXPECT_FALSE(world.Queries.TargetHeight(world.Agent).has_value());
    EXPECT_FALSE(world.Queries.TargetSpeed(world.Agent).has_value());
    EXPECT_FALSE(world.Queries.TargetClosingSpeed(world.Agent).has_value());

    world.Remember(Vec3d(0.0f, 3.0f, -4.0f), Vec3d(0.0f, 0.0f, 5.0f));
    EXPECT_EQ(world.Queries.HasTarget(world.Agent), true);
    EXPECT_FLOAT_EQ(world.Queries.TargetDistance(world.Agent).value_or(0.0f), 5.0f);
    EXPECT_FLOAT_EQ(world.Queries.TargetHeight(world.Agent).value_or(0.0f), 3.0f);
    EXPECT_FLOAT_EQ(world.Queries.TargetSpeed(world.Agent).value_or(0.0f), 5.0f);
    EXPECT_FLOAT_EQ(world.Queries.TargetClosingSpeed(world.Agent).value_or(0.0f), 4.0f) << "coming at it is positive";
}

TEST(DecisionQueries, WhereALostTargetWasIsAnsweredFromItsLastContact)
{
    AgentWorld world;
    EXPECT_EQ(world.Queries.Engaged(world.Agent), false);
    EXPECT_FALSE(world.Queries.SecondsSinceContact(world.Agent).has_value());
    EXPECT_FALSE(world.Queries.KnownPosition(world.Agent).has_value());
    EXPECT_FALSE(world.Queries.TargetPoint(world.Agent).has_value());
    EXPECT_FALSE(world.Queries.ContactAhead(world.Agent, 2.0).has_value());
    EXPECT_FALSE(world.Queries.PredictedPosition(world.Agent, 1.2).has_value());

    DecisionAgent& decision = world.Decision();
    decision.Engaged = true;
    decision.ContactPosition = Vec3d(10.0f, 0.0f, 0.0f);
    decision.ContactVelocity = Vec3d(3.0f, 0.0f, 0.0f);
    decision.ContactFacing = Vec3d(0.0f, 0.0f, 1.0f);
    decision.SecondsSinceContact = 1.0f;
    EXPECT_FLOAT_EQ(world.Queries.KnownPosition(world.Agent)->X, 10.0f);
    EXPECT_FLOAT_EQ(world.Queries.ContactAhead(world.Agent, 2.0)->Position.X, 13.0f);
    EXPECT_FLOAT_EQ(world.Queries.ContactAhead(world.Agent, 0.5)->Position.X, 11.5f) << "followed for no longer than asked";
    EXPECT_FLOAT_EQ(world.Queries.ContactAhead(world.Agent, 2.0)->Forward.X, 1.0f);
    EXPECT_FLOAT_EQ(world.Queries.PredictedPosition(world.Agent, 2.0)->X, 16.0f);
}

TEST(DecisionQueries, ATargetOnAWallIsPredictedAlongThatWall)
{
    AgentWorld world;
    PhysicsWorld physics;
    BodyDesc wall;
    wall.Shape = CollisionShape::MakeBox(Vec3d(0.5f, 20.0f, 20.0f));
    wall.Position = Vec3d(-1.5f, 0.0f, 0.0f);
    wall.Motion = BodyMotion::Static;
    wall.Layer = CollisionLayer::Static;
    (void)physics.AddBody(wall);
    world.Queries.PredictThrough(physics);
    world.Entities.AddComponent(world.Target,
                                GravityFrame{ .Rotation = Quatf::FromAxisAngle(Vec3d(0.0f, 0.0f, 1.0f), ToRadians(-90.0f)) });
    world.Decision().Engaged = true;
    world.Decision().ContactVelocity = Vec3d(0.0f, 3.0f, 0.0f);
    EXPECT_NEAR(world.Queries.PredictedPosition(world.Agent, 2.0)->Y, 6.0f, 1.0e-3f);
}

TEST(DecisionQueries, TheTargetPointIsTheTargetItselfOnlyWhileItIsSeen)
{
    AgentWorld world;
    world.Decision().Engaged = true;
    world.Decision().ContactPosition = Vec3d(10.0f, 0.0f, 0.0f);
    world.Sight(true);
    EXPECT_EQ(world.Queries.TargetPoint(world.Agent)->Entity, world.Target);
    world.Sight(false);
    EXPECT_FALSE(world.Queries.TargetPoint(world.Agent)->Entity.IsValid()) << "it read where an unseen target is now";
    EXPECT_FLOAT_EQ(world.Queries.TargetPoint(world.Agent)->Position.X, 10.0f);
}

TEST(DecisionQueries, AStalePlaceIsWorthNothing)
{
    AgentWorld world;
    world.Decision().PositionQuality = 0.8f;
    EXPECT_EQ(world.Queries.PositionQuality(world.Agent), 0.0f) << "it goes nowhere";
    world.Decision().HasDestination = true;
    EXPECT_FLOAT_EQ(world.Queries.PositionQuality(world.Agent).value_or(0.0f), 0.8f);
}
