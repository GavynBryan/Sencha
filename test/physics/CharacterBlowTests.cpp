// What a body that moves into a character does to it, and it to the body, by the mass of each
// (docs/physics/rigid-bodies.md, "Blows on a character").

#include <physics/CharacterMover.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>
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

    void AddFixed(const Vec3d& at, const Vec3d& half)
    {
        BodyDesc fixed;
        fixed.Shape = CollisionShape::MakeBox(half);
        fixed.Position = at;
        fixed.Layer = CollisionLayer::Static;
        (void)World.AddBody(fixed);
    }

    PhysicsBodyId AddCrate(const Vec3d& at, float mass, const Vec3d& velocity = Vec3d::Zero())
    {
        BodyDesc crate;
        crate.Shape = CollisionShape::MakeBox(Vec3d(kHalf, kHalf, kHalf));
        crate.Position = at;
        crate.Motion = BodyMotion::Dynamic;
        crate.Mass = mass;
        crate.LinearDamping = 0.0f;
        crate.UserData = PackEntity(kCrate);
        const PhysicsBodyId body = World.AddBody(crate);
        World.SetLinearVelocity(body, velocity);
        return body;
    }

    void Step()
    {
        World.Step(kDt);
        const float speed = Vec3d(Velocity.X, 0.0f, Velocity.Z).Magnitude();
        const float kept = speed > kSlowing * kDt ? 1.0f - kSlowing * kDt / speed : 0.0f;
        CharacterMoveRequest request(kGravity, Vec3d::Up());
        request.Velocity = Vec3d(Velocity.X * kept, Stands ? 0.0f : Velocity.Y, Velocity.Z * kept) + kGravity * kDt;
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
        if (yard.World.CharacterBlows().empty() || blow.CharacterSpeed > 0.0f)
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
            EXPECT_NEAR(moved.Dot(way), moved.Magnitude(), 0.03f);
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
        for (int tick = 0; tick < 30; ++tick)
            yard.Step();
        EXPECT_LT(Vec3d::Distance(yard.Mover.GetPosition(), stood), 0.01f);
        EXPECT_NEAR(yard.World.GetBodyTransform(crate).Position.Y, 2.0f * kMiddle + kHalf, 0.05f);
        EXPECT_FALSE(yard.IsInACrate());
    }
}

TEST(CharacterBlow, OneWithAWallBehindItDoesNotGiveWay)
{
    Yard yard;
    yard.AddFixed(Vec3d(0.3f + 0.02f + 0.5f, 1.5f, 0.0f), Vec3d(0.5f, 1.5f, 5.0f));
    for (int tick = 0; tick < 5; ++tick)
        yard.Step();
    const PhysicsBodyId crate = yard.AddCrate(Vec3d(-2.0f, kMiddle, 0.0f), 60.0f, Vec3d(kThrown, 0.0f, 0.0f));
    bool everInTheCrate = false;
    for (int tick = 0; tick < 40; ++tick)
    {
        yard.Step();
        everInTheCrate |= yard.IsInACrate();
    }
    EXPECT_FALSE(everInTheCrate);
    EXPECT_NEAR(yard.Mover.GetPosition().X, 0.0f, 0.03f);
    EXPECT_LT(yard.World.GetLinearVelocity(crate).X, 0.1f);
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
