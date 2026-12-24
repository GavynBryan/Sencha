// What a query struck is the level where it never moves and nothing can hurt it, asked of the hit.

#include "StruckFigure.h"

#include <attributes/AttributeSet.h>
#include <ecs/World.h>
#include <physics/CharacterMover.h>
#include <physics/LevelGeometry.h>

#include <gtest/gtest.h>

using namespace ContactScene;

namespace
{
const Vec3d kHere(0.0f, 1.0f, 0.0f);

struct Range
{
    Range()
    {
        Entities.RegisterComponent<AttributeSet>();
        Owner = Entities.CreateEntity();
    }

    PhysicsBodyId Box(BodyMotion motion, EntityId entity)
    {
        return Physics.AddBody(Solid(entity, motion, CollisionShape::MakeBox(Vec3d(0.5f, 0.5f, 0.5f)), kHere));
    }

    bool IsLevel() const
    {
        const RaycastHit hit = StruckFigure::RayAt(Physics, kHere);
        EXPECT_TRUE(hit.Hit);
        return StruckLevel(Entities, hit);
    }

    World Entities;
    PhysicsWorld Physics;
    EntityId Owner;
};
} // namespace

TEST(LevelGeometry, ABodyThatNeverMovesIsTheLevel)
{
    Range range;
    (void)range.Box(BodyMotion::Static, range.Owner);
    EXPECT_TRUE(range.IsLevel());
    range.Entities.AddComponent<AttributeSet>(range.Owner);
    EXPECT_FALSE(range.IsLevel()) << "what can be hurt is not, however still";
}

// Asked of the body, not of what its entity says: neither of these entities has a RigidBody.
TEST(LevelGeometry, ABodyThatMovesIsNotTheLevelWhateverItsEntitySays)
{
    for (const BodyMotion motion : { BodyMotion::Kinematic, BodyMotion::Dynamic })
    {
        Range range;
        (void)range.Box(motion, range.Owner);
        EXPECT_FALSE(range.IsLevel());
    }
}

TEST(LevelGeometry, ACharactersCapsuleAndABodyOfPartsAreNotTheLevel)
{
    {
        Range range;
        const CharacterMover mover(range.Physics, { .Owner = range.Owner }, kHere);
        EXPECT_FALSE(range.IsLevel());
    }
    {
        Range range;
        const std::vector<BodyPart> parts = StruckFigure::Parts();
        (void)range.Physics.AddBodyOfParts({ .Parts = parts, .UserData = PackEntity(range.Owner) });
        EXPECT_FALSE(range.IsLevel());
    }
}

TEST(LevelGeometry, WhatNoEntityOwnsIsTheLevel)
{
    Range range;
    const PhysicsBodyId unowned = range.Box(BodyMotion::Static, EntityId{});
    EXPECT_TRUE(range.IsLevel());
    range.Physics.RemoveBody(unowned);
    (void)range.Box(BodyMotion::Kinematic, range.Owner);
    range.Entities.DestroyEntity(range.Owner);
    EXPECT_TRUE(range.IsLevel()) << "nor does one that has gone, whatever its body did";
}

TEST(LevelGeometry, WhatMissedStruckNothing)
{
    const Range range;
    EXPECT_FALSE(StruckLevel(range.Entities, RaycastHit{}));
}

TEST(LevelGeometry, AWallBehindATargetBacksAShotAndSomethingThatMovesDoesNot)
{
    for (const BodyMotion motion : { BodyMotion::Static, BodyMotion::Kinematic })
    {
        Range range;
        (void)range.Box(motion, range.Owner);
        const PhysicsQueries queries(range.Physics);
        const Vec3d from = kHere - StruckFigure::kAhead * 5.0f;
        const bool still = motion == BodyMotion::Static;
        EXPECT_EQ(LevelBacksShot(range.Entities, queries, {}, from, StruckFigure::kAhead, 3.0f, 10.0f), still);
        EXPECT_FALSE(LevelBacksShot(range.Entities, queries, {}, from, StruckFigure::kAhead, 8.0f, 10.0f))
            << "it is short of the target";
        EXPECT_FALSE(LevelBacksShot(range.Entities, queries, {}, from, StruckFigure::kAhead, 3.0f, 4.0f))
            << "nothing is in reach";
    }
}
