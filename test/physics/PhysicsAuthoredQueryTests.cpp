// physics.trace, physics.overlap and physics.clear_path through the authored query dispatcher, so every
// answer is checked against the declared result.

#include "StruckFigure.h"

#include <authored/AuthoredApi.h>
#include <authored/AuthoredQueryDispatcher.h>
#include <ecs/World.h>
#include <logic/PhysicsAuthoredQueries.h>
#include <movement/components/CharacterFacts.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>
#include <physics/components/PhysicsBodyLink.h>
#include <world/SimulationAuthority.h>

#include <gtest/gtest.h>

#include <optional>
#include <utility>

namespace
{
const EntityId kBox{ 7, 1 };
const EntityId kNear{ 8, 1 };
constexpr GameplayTagId kMetal{ 7 };

AuthoredValue Vector(double x, double y, double z)
{
    AuthoredVectorValue vector;
    vector.Length = 3;
    vector.Components[0] = x;
    vector.Components[1] = y;
    vector.Components[2] = z;
    return AuthoredValue::Vector(vector);
}

class PhysicsAuthoredQueryTest : public ::testing::Test
{
protected:
    PhysicsAuthoredQueryTest()
    {
        Box(kBox, Vec3d::Zero());
        Box(kNear, Vec3d(0.0f, 0.0f, 3.0f));
        AuthoredQueryRegistrationScope scope(Registry, "engine");
        DeclareAuthoredApi<PhysicsQueryOperations>(nullptr, &scope);
        EXPECT_TRUE(scope.Commit());
        Bound = BindAuthoredApi(nullptr, &Dispatcher, Queries);
    }

    void Box(EntityId entity, Vec3d at)
    {
        BodyDesc box;
        box.Shape = CollisionShape::MakeBox(Vec3d(1.0f, 1.0f, 1.0f));
        box.Position = at;
        box.Motion = BodyMotion::Static;
        box.Layer = CollisionLayer::Static;
        box.UserData = PackEntity(entity);
        box.SurfaceKind = kMetal;
        (void)Physics.AddBody(box);
    }

    AuthoredQueryStatus Ask(std::string_view query, std::span<const AuthoredValue> arguments)
    {
        return Dispatcher.Evaluate(Registry.Resolve(query), arguments, Result);
    }

    PhysicsWorld Physics;
    World Entities;
    PhysicsQueryOperations Queries{ Physics, Entities };
    AuthoredQueryRegistry Registry;
    AuthoredQueryDispatcher Dispatcher{ Registry };
    AuthoredApiBindings Bound;
    AuthoredValue Result;
};
}

TEST_F(PhysicsAuthoredQueryTest, ATraceAnswersWhatItStruckAndWhere)
{
    const AuthoredValue arguments[] = { Vector(0, 5, 0), Vector(0, -1, 0), AuthoredValue::Float(10.0), {}, {},
                                        AuthoredValue::Enum("all") };
    ASSERT_EQ(Ask(AuthoredApiDefinition<PhysicsQueryOperations>::Name_Trace, arguments), AuthoredQueryStatus::Value);
    ASSERT_EQ(Result.Children().size(), 8u);
    bool hit = false;
    EntityId entity;
    AuthoredVectorValue point;
    ASSERT_TRUE(Result.Children()[0].TryGetBool(hit));
    ASSERT_TRUE(Result.Children()[1].TryGetEntity(entity));
    ASSERT_TRUE(Result.Children()[2].TryGetVector(point));
    EXPECT_TRUE(hit);
    EXPECT_EQ(entity, kBox);
    EXPECT_NEAR(point.Components[1], 1.0, 0.05);
    EntityId link{ 9, 9 };
    ASSERT_TRUE(Result.Children()[4].TryGetEntity(link));
    EXPECT_FALSE(link.IsValid()) << "it reached what it struck through no link";
    GameplayTagId surface;
    ASSERT_TRUE(Result.Children()[5].TryGetTag(surface));
    EXPECT_EQ(surface, kMetal);
    GameplayTagId region{ 9 };
    ASSERT_TRUE(Result.Children()[6].TryGetTag(region));
    EXPECT_FALSE(region.IsValid()) << "a box has no regions";
    AuthoredVectorValue up;
    ASSERT_TRUE(Result.Children()[7].TryGetVector(up));
    EXPECT_EQ(up.Components[1], 0.0) << "nobody holds the origin, so nobody falls there";
}

TEST_F(PhysicsAuthoredQueryTest, AMissIsAnAnswerNotAnAbsence)
{
    const AuthoredValue arguments[] = { Vector(20, 5, 0), Vector(0, -1, 0), AuthoredValue::Float(10.0), {}, {},
                                        AuthoredValue::Enum("all") };
    ASSERT_EQ(Ask(AuthoredApiDefinition<PhysicsQueryOperations>::Name_Trace, arguments), AuthoredQueryStatus::Value);
    bool hit = true;
    ASSERT_TRUE(Result.Children()[0].TryGetBool(hit));
    EXPECT_FALSE(hit);
    AuthoredVectorValue point;
    ASSERT_TRUE(Result.Children()[2].TryGetVector(point));
    EXPECT_NEAR(point.Components[1], -5.0, 1e-4) << "where the ray ended";
}

TEST_F(PhysicsAuthoredQueryTest, ARayEndsAtWhatItStrikesOrAtItsRange)
{
    for (const auto& [x, end] : { std::pair{ 0.0, 1.0 }, std::pair{ 20.0, -5.0 } })
    {
        const AuthoredValue arguments[] = { Vector(x, 5, 0), Vector(0, -1, 0), AuthoredValue::Float(10.0), {}, {},
                                        AuthoredValue::Enum("all") };
        ASSERT_EQ(Ask(AuthoredApiDefinition<PhysicsQueryOperations>::Name_RayEnd, arguments), AuthoredQueryStatus::Value);
        AuthoredVectorValue point;
        ASSERT_TRUE(Result.TryGetVector(point));
        EXPECT_NEAR(point.Components[1], end, 0.05);
    }
}

TEST_F(PhysicsAuthoredQueryTest, ATracePassesThroughTheEntityItIgnores)
{
    const AuthoredValue arguments[] = { Vector(0, 0, -5), Vector(0, 0, 1), AuthoredValue::Float(20.0),
                                        AuthoredValue::Entity(kBox), {}, AuthoredValue::Enum("all") };
    ASSERT_EQ(Ask(AuthoredApiDefinition<PhysicsQueryOperations>::Name_Trace, arguments), AuthoredQueryStatus::Value);
    EntityId entity;
    ASSERT_TRUE(Result.Children()[1].TryGetEntity(entity));
    EXPECT_EQ(entity, kNear);
}

TEST_F(PhysicsAuthoredQueryTest, AnOverlapListsEveryEntityButTheIgnoredOne)
{
    const AuthoredValue everyone[] = { Vector(0, 0, 1.5), AuthoredValue::Float(2.0), {}, {} };
    ASSERT_EQ(Ask(AuthoredApiDefinition<PhysicsQueryOperations>::Name_Overlap, everyone), AuthoredQueryStatus::Value);
    EXPECT_EQ(Result.Children().size(), 2u);

    const AuthoredValue others[] = { Vector(0, 0, 1.5), AuthoredValue::Float(2.0), AuthoredValue::Entity(kBox), {} };
    ASSERT_EQ(Ask(AuthoredApiDefinition<PhysicsQueryOperations>::Name_Overlap, others), AuthoredQueryStatus::Value);
    ASSERT_EQ(Result.Children().size(), 1u);
    EntityId entity;
    ASSERT_TRUE(Result.Children()[0].TryGetEntity(entity));
    EXPECT_EQ(entity, kNear);
}

TEST_F(PhysicsAuthoredQueryTest, ANegativeRangeIsRefused)
{
    const AuthoredValue arguments[] = { Vector(0, 5, 0), Vector(0, -1, 0), AuthoredValue::Float(-1.0), {}, {},
                                        AuthoredValue::Enum("all") };
    EXPECT_EQ(Ask(AuthoredApiDefinition<PhysicsQueryOperations>::Name_Trace, arguments), AuthoredQueryStatus::InvalidArguments);
}

namespace
{
using namespace StruckFigure;

// Past both boxes, someone made of parts behind a screen that sight passes and shots do not.
class PhysicsAuthoredQueryChannelTest : public PhysicsAuthoredQueryTest
{
protected:
    using Queried = AuthoredApiDefinition<PhysicsQueryOperations>;

    PhysicsAuthoredQueryChannelTest()
    {
        (void)AddFigure(Physics, kWhere);
        BodyDesc screen = ContactScene::Solid(kScreen, BodyMotion::Static, CollisionShape::MakeBox(Vec3d(1.0f, 3.0f, 0.1f)),
                                              kWhere - kAhead * 2.0f);
        screen.Collision = CollisionFilter{ .Is = CollisionChannels::World, .Meets = CollisionChannels::Shot };
        (void)Physics.AddBody(screen);
    }

    static AuthoredValue Point(const Vec3d& at) { return Vector(at.X, at.Y, at.Z); }

    AuthoredQueryStatus Trace(float from, AuthoredValue profile)
    {
        const AuthoredValue arguments[] = { Point(kWhere + kChest - kAhead * from), Point(kAhead),
                                            AuthoredValue::Float(10.0), {}, std::move(profile),
                                            AuthoredValue::Enum("all") };
        return Ask(Queried::Name_Trace, arguments);
    }

    EntityId TracedFrom(float from, AuthoredValue profile)
    {
        EXPECT_EQ(Trace(from, std::move(profile)), AuthoredQueryStatus::Value);
        EntityId entity;
        EXPECT_TRUE(Result.Children()[1].TryGetEntity(entity));
        return entity;
    }

    std::size_t OverlappedOn(AuthoredValue profile)
    {
        const AuthoredValue arguments[] = { Point(kWhere + kChest), AuthoredValue::Float(0.5), {}, std::move(profile) };
        EXPECT_EQ(Ask(Queried::Name_Overlap, arguments), AuthoredQueryStatus::Value);
        return Result.Children().size();
    }

    bool ClearPastTheScreen(AuthoredValue profile)
    {
        const AuthoredValue arguments[] = { Point(kWhere + kChest - kAhead * 4.0f), Point(kWhere + kChest - kAhead),
                                            AuthoredValue::Float(0.0), AuthoredValue::Float(0.0), {}, std::move(profile) };
        EXPECT_EQ(Ask(Queried::Name_ClearPath, arguments), AuthoredQueryStatus::Value);
        bool clear = false;
        EXPECT_TRUE(Result.TryGetBool(clear));
        return clear;
    }

    static constexpr EntityId kScreen{ 41, 1 };
    const Vec3d kWhere{ 60.0f, 0.0f, 0.0f };
};
}

TEST_F(PhysicsAuthoredQueryChannelTest, AProfileSaysWhatTheQueryMeets)
{
    const AuthoredValue shot = AuthoredValue::String("Shot");
    const AuthoredValue sight = AuthoredValue::String("Sight");
    EXPECT_EQ(TracedFrom(1.5f, {}), kStruck);
    EXPECT_EQ(TracedFrom(1.5f, shot), kStruck);
    EXPECT_FALSE(TracedFrom(1.5f, sight).IsValid()) << "the parts are there for shots alone";
    EXPECT_EQ(TracedFrom(4.0f, {}), kScreen);
    EXPECT_EQ(TracedFrom(4.0f, shot), kScreen);
    EXPECT_FALSE(TracedFrom(4.0f, sight).IsValid());

    EXPECT_EQ(OverlappedOn({}), 1u);
    EXPECT_EQ(OverlappedOn(shot), 1u);
    EXPECT_EQ(OverlappedOn(sight), 0u);

    EXPECT_FALSE(ClearPastTheScreen({}));
    EXPECT_FALSE(ClearPastTheScreen(shot));
    EXPECT_TRUE(ClearPastTheScreen(sight));
}

TEST_F(PhysicsAuthoredQueryChannelTest, ATraceAnswersTheRegionStruck)
{
    ASSERT_EQ(Trace(1.5f, AuthoredValue::String("Shot")), AuthoredQueryStatus::Value);
    GameplayTagId region;
    ASSERT_TRUE(Result.Children()[6].TryGetTag(region));
    EXPECT_EQ(region, kTorso);
}

TEST_F(PhysicsAuthoredQueryChannelTest, AProfileNobodyDeclaredIsRefused)
{
    EXPECT_EQ(Trace(1.5f, AuthoredValue::String("Bullet")), AuthoredQueryStatus::InvalidArguments);
}

TEST_F(PhysicsAuthoredQueryTest, SpeedIsThatOfACharacterOrABodyAndOfNothingElse)
{
    Entities.RegisterComponent<KinematicState>();
    Entities.RegisterComponent<PhysicsBodyLink>();
    const EntityId runner = Entities.CreateEntity();
    Entities.AddComponent(runner, KinematicState{ .Velocity = Vec3d(3.0f, 4.0f, 0.0f) });
    BodyDesc crate;
    crate.Shape = CollisionShape::MakeBox(Vec3d(1.0f, 1.0f, 1.0f));
    crate.Position = Vec3d(0.0f, 50.0f, 0.0f);
    crate.Motion = BodyMotion::Dynamic;
    const EntityId thrown = Entities.CreateEntity();
    const PhysicsBodyId body = Physics.AddBody(crate);
    Entities.AddComponent(thrown, PhysicsBodyLink{ body });
    Physics.SetLinearVelocity(body, Vec3d(0.0f, 0.0f, -7.0f));

    double speed = 0.0;
    for (const auto& [entity, expected] : { std::pair(runner, 5.0), std::pair(thrown, 7.0) })
    {
        const AuthoredValue target = AuthoredValue::Entity(entity);
        ASSERT_EQ(Ask("physics.speed", std::span(&target, 1)), AuthoredQueryStatus::Value);
        ASSERT_TRUE(Result.TryGetFloat(speed));
        EXPECT_NEAR(speed, expected, 1e-4);
    }
    Entities.AddResource<SimulationAuthority>().Authoritative = false;
    const AuthoredValue another = AuthoredValue::Entity(runner);
    EXPECT_EQ(Ask("physics.speed", std::span(&another, 1)), AuthoredQueryStatus::Unavailable)
        << "a client is not sent how fast another player's character goes";
    const AuthoredValue still = AuthoredValue::Entity(Entities.CreateEntity());
    EXPECT_EQ(Ask("physics.speed", std::span(&still, 1)), AuthoredQueryStatus::Unavailable);
}
