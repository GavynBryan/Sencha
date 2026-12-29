// What a body that moves into a character does to it, and it to the body, by the mass of each
// (docs/physics/rigid-bodies.md, "Blows on a character").

#include <math/Angle.h>
#include <physics/CharacterMover.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

namespace
{
constexpr float kDt = 1.0f / 60.0f;
constexpr float kHalf = 0.4f;     // of a crate
constexpr float kMiddle = 0.9f;   // of a character, over the floor
constexpr float kSlowing = 8.0f;  // m/s each second, by a character's feet
constexpr float kMass = 70.0f;
constexpr float kThrown = 10.0f;
const Vec3d kGravity(0.0f, -9.81f, 0.0f);
const EntityId kCharacter{ 1, 1 };
const EntityId kCrate{ 2, 1 };

// A character on a floor who wants to stand still.
struct Yard
{
    explicit Yard(const Vec3d& gravity = kGravity)
        : Mover(World, { .Mass = kMass, .Owner = kCharacter }, Vec3d(0.0f, kMiddle, 0.0f))
    {
        World.SetGravity(gravity);
        AddFixed(Vec3d(0.0f, -0.5f, 0.0f), Vec3d(60.0f, 0.5f, 60.0f));
        for (int tick = 0; tick < 5; ++tick)
            Step();
    }

    void AddFixed(const Vec3d& at, const Vec3d& half, const Quatf& turned = Quatf::Identity())
    {
        BodyDesc fixed;
        fixed.Shape = CollisionShape::MakeBox(half);
        fixed.Position = at;
        fixed.Rotation = turned;
        fixed.Layer = CollisionLayer::Static;
        (void)World.AddBody(fixed);
    }

    PhysicsBodyId AddCrate(const Vec3d& at, float mass, const Vec3d& velocity = Vec3d::Zero(),
                           const Vec3d& up = Vec3d::Up())
    {
        BodyDesc crate;
        crate.Shape = CollisionShape::MakeBox(Vec3d(kHalf, kHalf, kHalf));
        crate.Position = at;
        crate.Motion = BodyMotion::Dynamic;
        crate.Mass = mass;
        crate.LinearDamping = 0.0f;
        crate.UserData = PackEntity(kCrate);
        crate.Up = up;
        const PhysicsBodyId body = World.AddBody(crate);
        World.SetLinearVelocity(body, velocity);
        return body;
    }

    // On ground that moves at `ground`.
    void Step(const Vec3d& ground = Vec3d::Zero())
    {
        World.Step(kDt);
        const float speed = Vec3d(Velocity.X, 0.0f, Velocity.Z).Magnitude();
        const float kept = speed > kSlowing * kDt ? 1.0f - kSlowing * kDt / speed : 0.0f;
        CharacterMoveRequest request(kGravity, Vec3d::Up());
        request.Velocity = Vec3d(Velocity.X * kept, Stands ? ground.Y : Velocity.Y, Velocity.Z * kept) + kGravity * kDt;
        request.DeltaSeconds = kDt;
        const CharacterMoveResult moved = Mover.Move(request);
        Velocity = moved.Velocity;
        Stands = moved.Support.Kind == CharacterSupportKind::Stable;
    }

    // Whether the character's capsule, less a centimetre, is in the crate.
    bool IsInACrate() const
    {
        std::vector<EntityId> met;
        PhysicsQueries(World).OverlapShape(CollisionShape::MakeCapsule(0.29f, 0.6f), Mover.GetPosition(),
                                           Quatf::Identity(), met);
        return std::ranges::find(met, kCrate) != met.end();
    }

    PhysicsWorld World;
    CharacterMover Mover;
    Vec3d Velocity = Vec3d::Zero();
    bool Stands = false;
};

struct Blow
{
    float CharacterSpeed = 0.0f; // along the throw, when it struck
    float CrateSpeed = 0.0f;
    bool Struck = false;
    bool EverInTheCrate = false;
};

// A crate thrown along `way` from two metres off, at a height where it strikes flat.
Blow Throw(Yard& yard, PhysicsBodyId crate, const Vec3d& way, int ticks)
{
    Blow blow;
    for (int tick = 0; tick < ticks; ++tick)
    {
        yard.Step();
        blow.EverInTheCrate |= yard.IsInACrate();
        if (yard.World.CharacterBlows().empty() || std::exchange(blow.Struck, true))
            continue;
        blow.CharacterSpeed = yard.Velocity.Dot(way);
        blow.CrateSpeed = yard.World.GetLinearVelocity(crate).Dot(way);
    }
    return blow;
}
} // namespace

TEST(CharacterBlow, AThrownCrateAndACharacterShareItsMomentumByMass)
{
    for (const float mass : { 5.0f, 60.0f, 700.0f })
        for (const Vec3d& way : { Vec3d(1.0f, 0.0f, 0.0f), Vec3d(0.0f, 0.0f, -1.0f) })
        {
            SCOPED_TRACE(std::to_string(mass) + " kg");
            Yard yard(Vec3d::Zero());
            const PhysicsBodyId crate =
                yard.AddCrate(Vec3d(0.0f, kMiddle, 0.0f) - way * 2.0f, mass, way * kThrown);
            const Blow blow = Throw(yard, crate, way, 30);
            const float shared = kThrown * mass / (mass + kMass);
            EXPECT_NEAR(blow.CharacterSpeed, shared, 0.05f * shared);
            const float brought = kThrown * mass;
            EXPECT_NEAR(blow.CharacterSpeed * kMass + blow.CrateSpeed * mass, brought, 0.05f * brought);
            // The move that follows may still push a light one a little.
            EXPECT_NEAR(blow.CrateSpeed, shared, 0.1f);
            EXPECT_FALSE(blow.EverInTheCrate);
            const Vec3d moved = yard.Mover.GetPosition() - Vec3d(0.0f, kMiddle, 0.0f);
            EXPECT_LT(Vec3d::Distance(moved, way * moved.Dot(way)), 0.005f);
        }
}

TEST(CharacterBlow, AHeavierCrateMovesACharacterFarther)
{
    const auto movedBy = [](float mass) {
        Yard yard;
        yard.AddCrate(Vec3d(-2.0f, kMiddle, 0.0f), mass, Vec3d(kThrown, 1.5f, 0.0f));
        for (int tick = 0; tick < 120; ++tick)
            yard.Step();
        return yard.Mover.GetPosition().X;
    };
    const float light = movedBy(5.0f);
    const float heavy = movedBy(60.0f);
    EXPECT_GT(light, 0.0f);
    EXPECT_LT(light, 0.25f);
    EXPECT_GT(heavy, 4.0f * light);
    EXPECT_LT(heavy, 3.0f);
    std::cout << "[ measured ] 5 kg moved the character " << light << " m, 60 kg " << heavy << " m\n";
}

TEST(CharacterBlow, OneThatLandsOnAHeadStopsThere)
{
    for (const float mass : { 5.0f, 60.0f, 700.0f })
    {
        SCOPED_TRACE(std::to_string(mass) + " kg");
        Yard yard;
        const Vec3d stood = yard.Mover.GetPosition();
        const PhysicsBodyId crate =
            yard.AddCrate(Vec3d(0.0f, 2.0f * kMiddle + kHalf + 1.0f, 0.0f), mass, Vec3d(0.0f, -5.0f, 0.0f));
        for (int tick = 0; tick < 60; ++tick)
        {
            yard.Step();
            EXPECT_FALSE(yard.IsInACrate());
        }
        EXPECT_LT(Vec3d::Distance(yard.Mover.GetPosition(), stood), 0.01f);
        EXPECT_NEAR(yard.World.GetBodyTransform(crate).Position.Y, 2.0f * kMiddle + kHalf, 0.05f);
    }
}

// A hair off the World's, so that all that could differ is how it is pulled.
TEST(CharacterBlow, OneWithAnUpOfItsOwnRestsOnAHeadAsAnyDoes)
{
    const auto leftWith = [](const Vec3d& up) {
        Yard yard;
        const PhysicsBodyId crate =
            yard.AddCrate(Vec3d(0.0f, 2.0f * kMiddle + kHalf + 0.05f, 0.0f), 60.0f, Vec3d::Zero(), up);
        float lowest = 10.0f;
        for (int tick = 0; tick < 60; ++tick)
        {
            yard.Step();
            lowest = std::min(lowest, yard.World.GetBodyTransform(crate).Position.Y);
        }
        return lowest;
    };
    constexpr float kHair = 1.0e-3f;
    EXPECT_NEAR(leftWith(Vec3d(std::sin(kHair), std::cos(kHair), 0.0f)), leftWith(Vec3d::Up()), 1.0e-3f);
}

// Its ground is a wall of the level, and what comes from over its head comes level.
TEST(CharacterBlow, OneWhoStandsOnAWallIsHeldByItAndKnockedAlongIt)
{
    const Vec3d up(1.0f, 0.0f, 0.0f);
    for (const bool ontoTheHead : { true, false })
    {
        Yard yard(Vec3d::Zero());
        yard.AddFixed(Vec3d(9.5f, 5.0f, 0.0f), Vec3d(0.5f, 5.0f, 5.0f));
        const Vec3d stood(10.0f + kMiddle, 5.0f, 0.0f);
        CharacterMover onTheWall(yard.World, { .Mass = kMass, .Up = up }, stood);
        CharacterMoveRequest request(up * -9.81f, up);
        request.DeltaSeconds = kDt;
        const Vec3d way = ontoTheHead ? -up : Vec3d(0.0f, -1.0f, 0.0f);
        const PhysicsBodyId crate = yard.AddCrate(stood - way * 2.5f, 60.0f, way * kThrown);
        for (int tick = 0; tick < 30 && yard.World.CharacterBlows().empty(); ++tick)
        {
            yard.World.Step(kDt);
            request.Velocity = onTheWall.Move(request).Velocity;
        }
        ASSERT_EQ(yard.World.CharacterBlows().size(), 1u);
        const float shared = ontoTheHead ? 0.0f : kThrown * 60.0f / (60.0f + kMass);
        EXPECT_NEAR(yard.World.GetLinearVelocity(crate).Dot(way), shared, 0.1f);
        EXPECT_NEAR(onTheWall.GetVelocity().Dot(way), shared, 0.1f);
    }
}

TEST(CharacterBlow, OneWithAWallBehindItDoesNotGiveWay)
{
    Yard yard;
    yard.AddFixed(Vec3d(0.3f + 0.02f + 0.5f, 1.5f, 0.0f), Vec3d(0.5f, 1.5f, 5.0f));
    for (int tick = 0; tick < 5; ++tick)
        yard.Step();
    const PhysicsBodyId crate = yard.AddCrate(Vec3d(-2.0f, kMiddle, 0.0f), 60.0f, Vec3d(kThrown, 0.0f, 0.0f));
    const Blow blow = Throw(yard, crate, Vec3d(1.0f, 0.0f, 0.0f), 40);
    EXPECT_NEAR(blow.CrateSpeed, 0.0f, 0.1f) << "the first blow stops it";
    EXPECT_FALSE(blow.EverInTheCrate);
    EXPECT_NEAR(yard.Mover.GetPosition().X, 0.0f, 0.03f);
}

// Two walls that meet at 120 degrees, so what turns from one runs into the other.
TEST(CharacterBlow, OneInAWideCornerDoesNotGiveWay)
{
    for (const float mass : { 60.0f, 560.0f, 700.0f })
    {
        SCOPED_TRACE(std::to_string(mass) + " kg");
        Yard yard;
        for (const float degrees : { 30.0f, -30.0f })
        {
            const Quatf turned = Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(degrees));
            yard.AddFixed(turned.RotateVector(Vec3d(0.3f + 0.02f + 0.5f, 1.5f, 0.0f)), Vec3d(0.5f, 1.5f, 2.0f), turned);
        }
        for (int tick = 0; tick < 5; ++tick)
            yard.Step();
        const PhysicsBodyId crate = yard.AddCrate(Vec3d(-2.0f, kMiddle, 0.0f), mass, Vec3d(kThrown, 0.0f, 0.0f));
        for (int tick = 0; tick < 30 && yard.World.CharacterBlows().empty(); ++tick)
            yard.Step();
        ASSERT_EQ(yard.World.CharacterBlows().size(), 1u);
        EXPECT_NEAR(yard.World.CharacterBlows()[0].Impulse.X, kThrown * mass, 0.05f * kThrown * mass);
        EXPECT_NEAR(yard.World.GetLinearVelocity(crate).X, 0.0f, 0.2f);
        for (int tick = 0; tick < 30; ++tick)
            yard.Step();
        EXPECT_LT(Vec3d::Distance(yard.Mover.GetPosition(), Vec3d(0.0f, kMiddle, 0.0f)), 0.03f);
    }
}

// A plank along the floor meets the rounded bottom at less than the slope limit.
TEST(CharacterBlow, ALightPlankThatSlidesIntoTheFeetDoesNotCarryOneOff)
{
    Yard yard;
    BodyDesc plank;
    plank.Shape = CollisionShape::MakeBox(Vec3d(0.3f, 0.05f, 0.3f));
    plank.Position = Vec3d(-2.0f, 0.06f, 0.0f);
    plank.Motion = BodyMotion::Dynamic;
    plank.Mass = 1.0f;
    plank.Friction = 0.0f;
    const PhysicsBodyId slid = yard.World.AddBody(plank);
    yard.World.SetLinearVelocity(slid, Vec3d(kThrown, 0.0f, 0.0f));
    for (int tick = 0; tick < 60; ++tick)
    {
        yard.Step();
        ASSERT_GT(yard.World.GetBodyTransform(slid).Position.Y, 0.03f) << "it is not put into the floor";
    }
    EXPECT_LT(Vec3d::Distance(yard.Mover.GetPosition(), Vec3d(0.0f, kMiddle, 0.0f)), 0.15f);
}

TEST(CharacterBlow, OneBetweenTwoCratesIsMovedByNeither)
{
    Yard yard(Vec3d::Zero());
    yard.AddCrate(Vec3d(-2.0f, kMiddle, 0.0f), 60.0f, Vec3d(kThrown, 0.0f, 0.0f));
    yard.AddCrate(Vec3d(2.0f, kMiddle, 0.0f), 60.0f, Vec3d(-kThrown, 0.0f, 0.0f));
    int ticksInACrate = 0;
    float farthest = 0.0f;
    for (int tick = 0; tick < 60; ++tick)
    {
        yard.Step();
        ticksInACrate += yard.IsInACrate() ? 1 : 0;
        farthest = std::max(farthest, std::abs(yard.Mover.GetPosition().X));
    }
    EXPECT_EQ(ticksInACrate, 0);
    EXPECT_LT(farthest, 0.1f);
    std::cout << "[ measured ] moved " << farthest << " m, in a crate for " << ticksInACrate << " ticks\n";
}

TEST(CharacterBlow, ACrateAtRestStrikesNobodyWhoWalksIntoIt)
{
    Yard yard;
    const PhysicsBodyId crate = yard.AddCrate(Vec3d(1.0f, kHalf, 0.0f), 20.0f);
    int blows = 0;
    for (int tick = 0; tick < 60; ++tick)
    {
        yard.Velocity.X = 4.0f;
        yard.Step();
        blows += static_cast<int>(yard.World.CharacterBlows().size());
    }
    EXPECT_EQ(blows, 0);
    EXPECT_GT(yard.World.GetBodyTransform(crate).Position.X, 1.5f);
}

TEST(CharacterBlow, WhatACharacterStandsOnCarriesIt)
{
    Yard yard;
    const PhysicsBodyId crate = yard.AddCrate(Vec3d(10.0f, kHalf, 0.0f), 60.0f);
    yard.Mover.SetPosition(Vec3d(10.0f, 2.0f * kHalf + kMiddle, 0.0f));
    for (int tick = 0; tick < 30; ++tick)
        yard.Step();
    ASSERT_TRUE(yard.Stands);
    int blows = 0;
    for (int tick = 0; tick < 30; ++tick)
    {
        yard.World.SetLinearVelocity(crate, Vec3d(0.0f, 1.0f, 0.0f));
        yard.Step();
        blows += static_cast<int>(yard.World.CharacterBlows().size());
    }
    EXPECT_EQ(blows, 0);
    EXPECT_NEAR(yard.Mover.GetPosition().Y - yard.World.GetBodyTransform(crate).Position.Y, kHalf + kMiddle, 0.06f);
}

namespace
{
constexpr float kRise = 1.0f;

// A character on a lift with a crate just over its head.
struct LiftYard : Yard
{
    LiftYard()
    {
        BodyDesc lift;
        lift.Shape = CollisionShape::MakeBox(Vec3d(1.0f, 0.1f, 1.0f));
        lift.Position = Vec3d(10.0f, 0.2f, 0.0f);
        lift.Motion = BodyMotion::Kinematic;
        Lift = World.AddBody(lift);
        Mover.SetPosition(Vec3d(10.0f, 0.3f + kMiddle, 0.0f));
        for (int tick = 0; tick < 5; ++tick)
            Step();
        Crate = AddCrate(Vec3d(10.0f, 0.3f + 2.0f * kMiddle + kHalf + 0.2f, 0.0f), 60.0f);
    }

    void Rise(int ticks)
    {
        World.SetLinearVelocity(Lift, Vec3d(0.0f, kRise, 0.0f));
        for (int tick = 0; tick < ticks; ++tick)
        {
            Step(Vec3d(0.0f, kRise, 0.0f));
            EverInTheCrate |= IsInACrate();
        }
    }

    float CrateY() const { return World.GetBodyTransform(Crate).Position.Y; }

    PhysicsBodyId Lift{};
    PhysicsBodyId Crate{};
    bool EverInTheCrate = false;
};
} // namespace

TEST(CharacterBlow, ALiftTakesACharacterAndTheCrateOverItUp)
{
    LiftYard yard;
    yard.Rise(120);
    EXPECT_FALSE(yard.EverInTheCrate);
    EXPECT_NEAR(yard.Mover.GetPosition().Y, 0.3f + kMiddle + 2.0f * kRise, 0.05f);
    EXPECT_NEAR(yard.CrateY() - yard.Mover.GetPosition().Y, kMiddle + kHalf, 0.05f);

    // Stopped, it throws nothing up.
    yard.World.SetLinearVelocity(yard.Lift, Vec3d::Zero());
    const float stopped = yard.CrateY();
    for (int tick = 0; tick < 30; ++tick)
    {
        yard.Step();
        EXPECT_NEAR(yard.CrateY(), stopped, 0.06f);
    }
}

TEST(CharacterBlow, ALiftThatPressesTheCrateToACeilingDoesNotPutItThrough)
{
    LiftYard yard;
    constexpr float kUnderside = 3.5f;
    yard.AddFixed(Vec3d(10.0f, kUnderside + 0.05f, 0.0f), Vec3d(3.0f, 0.05f, 3.0f));
    yard.Rise(120);
    EXPECT_LT(yard.CrateY() + kHalf, kUnderside + 0.05f);
}

TEST(CharacterBlow, ItIsReportedWithWhoByWhatAndHowHard)
{
    Yard yard(Vec3d::Zero());
    yard.AddCrate(Vec3d(-2.0f, kMiddle, 0.0f), 60.0f, Vec3d(kThrown, 0.0f, 0.0f));
    for (int tick = 0; tick < 30 && yard.World.CharacterBlows().empty(); ++tick)
        yard.Step();
    ASSERT_EQ(yard.World.CharacterBlows().size(), 1u);
    const CharacterBlow blow = yard.World.CharacterBlows()[0];
    EXPECT_EQ(blow.Character, kCharacter);
    EXPECT_EQ(blow.Body, kCrate);
    const float expected = kThrown / (1.0f / 60.0f + 1.0f / kMass);
    EXPECT_NEAR(blow.Impulse.X, expected, 0.05f * expected);
    yard.World.Step(kDt);
    EXPECT_TRUE(yard.World.CharacterBlows().empty());
}
