#include "AttachmentFixture.h"

#include <ecs/StoragePartitionSet.h>
#include <particles/ParticleEmitterComponent.h>
#include <projectile/Projectile.h>
#include <projectile/ProjectileMuzzle.h>
#include <projectile/ProjectileRegistration.h>
#include <projectile/ProjectileState.h>
#include <world/relocation/Relocation.h>
#include <world/WorldComponentRegistration.h>
#include <world/transform/PresentationOffset.h>
#include <world/transform/PresentationPose.h>
#include <world/transform/TransformHistory.h>

#include <gtest/gtest.h>

#include <utility>

using namespace attach_test;

namespace
{
constexpr float kJoinsWithin = 8.0f;

struct ShotFromAHand : AttachFixture
{
    ProjectileMuzzleSystem System;
    StoragePartitionSet Visible;

    ShotFromAHand() { Visible.Add(kZone); }

    // A shot flying along -Z from `at`, and the child it is seen by.
    std::pair<EntityId, EntityId> Shoot(std::string_view socket, Vec3d at = Vec3d::Zero(), bool posed = true)
    {
        const EntityId shot = Entities.CreateEntity(kZone);
        (void)ComponentStorageTraits<LocalTransform>::Add(Entities, shot, LocalTransform{});
        Entities.TryGet<LocalTransform>(shot)->Value.Position = at;
        Projectile authored;
        authored.MuzzleSocket = socket;
        authored.JoinsPathWithin = kJoinsWithin;
        Entities.AddComponent<Projectile>(shot, authored);
        Entities.AddComponent<ProjectileFlight>(shot, { .Instigator = Body, .LaunchTick = 1 });
        if (posed)
            PoseByTick(shot);
        const EntityId seen = Entities.CreateEntity(kZone);
        (void)ComponentStorageTraits<LocalTransform>::Add(Entities, seen, LocalTransform{});
        Entities.AddComponent<Parent>(seen, { shot });
        Entities.AddComponent<InheritsPresentationOffset>(seen, {});
        return { shot, seen };
    }

    Vec3d SeenAt(EntityId entity, double alpha = 1.0)
    {
        System.Place(Entities, Visible, alpha);
        return PresentationPoseOf(Entities, entity, alpha).Position;
    }

    void Fly(EntityId shot, float metres)
    {
        Entities.TryGet<LocalTransform>(shot)->Value.Position += Vec3d(0.0f, 0.0f, -metres);
        PoseByTick(shot);
    }

    void PoseByTick(EntityId shot)
    {
        if (!Entities.HasComponent<WorldTransformHistory>(shot))
            Entities.AddComponent<WorldTransformHistory>(shot, {});
        Entities.TryGet<WorldTransform>(shot)->Value = Entities.TryGet<LocalTransform>(shot)->Value;
        CaptureWorldTransformHistory(Entities, Visible, false);
    }
};

void ExpectAt(const Vec3d& at, const Vec3d& expected)
{
    EXPECT_NEAR((at - expected).Magnitude(), 0.0f, 1e-4f) << at.X << ", " << at.Y << ", " << at.Z;
}

// The arm's hand_r at bind: two joints up and half a metre out.
const Vec3d kHand(0.0f, 2.0f, 0.5f);
} // namespace

TEST(ProjectileMuzzle, AShotIsSeenToLeaveTheSocketAndJoinsItsPath)
{
    ShotFromAHand fx;
    const auto [shot, seen] = fx.Shoot("hand_r");
    ExpectAt(fx.SeenAt(seen), kHand);

    fx.Fly(shot, kJoinsWithin * 0.5f);
    ExpectAt(fx.SeenAt(seen), Vec3d(0.0f, 0.0f, -kJoinsWithin * 0.5f) + kHand * 0.5f);
    fx.Fly(shot, kJoinsWithin * 0.5f);
    ExpectAt(fx.SeenAt(seen), Vec3d(0.0f, 0.0f, -kJoinsWithin));
    fx.Fly(shot, 20.0f);
    ExpectAt(fx.SeenAt(seen), Vec3d(0.0f, 0.0f, -kJoinsWithin - 20.0f));
}

TEST(ProjectileMuzzle, AShotThatGrowsIsAsFarFromItsPathAsOneThatDoesNot)
{
    ShotFromAHand fx;
    const auto [shot, seen] = fx.Shoot("hand_r");
    fx.Entities.TryGet<LocalTransform>(shot)->Value.Scale = Vec3d::One() * 0.1f;
    fx.PoseByTick(shot);
    ExpectAt(fx.SeenAt(seen), kHand);
    fx.Entities.TryGet<LocalTransform>(shot)->Value.Scale = Vec3d::One() * 0.5f;
    fx.Fly(shot, kJoinsWithin * 0.5f);
    ExpectAt(fx.SeenAt(seen), Vec3d(0.0f, 0.0f, -kJoinsWithin * 0.5f) + kHand * 0.5f);
}

TEST(ProjectileMuzzle, TheShotItselfNeverLeavesItsPath)
{
    ShotFromAHand fx;
    const auto [shot, seen] = fx.Shoot("hand_r");
    (void)fx.SeenAt(seen);
    ExpectAt(PresentationPoseOf(fx.Entities, shot, 1.0).Position, Vec3d::Zero());
    ExpectAt(fx.Local(shot).Position, Vec3d::Zero());
}

TEST(ProjectileMuzzle, AShotWithNoSuchSocketNearItIsSeenOnItsPath)
{
    ShotFromAHand fx;
    ExpectAt(fx.SeenAt(fx.Shoot("no_such_socket").second), Vec3d::Zero());
    ExpectAt(fx.SeenAt(fx.Shoot("").second), Vec3d::Zero());
    const Vec3d farOff(50.0f, 0.0f, 0.0f);
    ExpectAt(fx.SeenAt(fx.Shoot("hand_r", farOff).second), farOff);
}

TEST(ProjectileMuzzle, AShotNotYetDrawnTakesItsMuzzleWhenItIs)
{
    ShotFromAHand fx;
    const auto [shot, seen] = fx.Shoot("hand_r");
    fx.Entities.TryGet<ProjectileFlight>(shot)->Shown = false;
    ExpectAt(fx.SeenAt(seen), Vec3d::Zero());
    fx.Entities.TryGet<ProjectileFlight>(shot)->Shown = true;
    ExpectAt(fx.SeenAt(seen), kHand);
}

TEST(ProjectileMuzzle, AMirroredShotTakesItsMuzzleOnlyOnceATickHasPosedIt)
{
    ShotFromAHand fx;
    const Vec3d whereItsPrefabWasBuilt(50.0f, 0.0f, 0.0f);
    const auto [shot, seen] = fx.Shoot("hand_r", whereItsPrefabWasBuilt, false);
    (void)fx.SeenAt(seen);
    EXPECT_FALSE(fx.Entities.HasComponent<ProjectileMuzzle>(shot));

    fx.Entities.TryGet<LocalTransform>(shot)->Value.Position = Vec3d::Zero();
    fx.PoseByTick(shot);
    ExpectAt(fx.SeenAt(seen), kHand);
}

TEST(ProjectileMuzzle, AShotIsSeenToFlyStraightFromTheSocketToItsPath)
{
    ShotFromAHand fx;
    const auto [shot, seen] = fx.Shoot("hand_r");
    const Vec3d along = (Vec3d(0.0f, 0.0f, -kJoinsWithin) - fx.SeenAt(seen)).Normalized();
    for (int metre = 1; metre < static_cast<int>(kJoinsWithin); ++metre)
    {
        fx.Fly(shot, 1.0f);
        EXPECT_NEAR((fx.SeenAt(seen) - kHand).Normalized().Dot(along), 1.0f, 1e-5f) << metre;
    }
}

TEST(ProjectileMuzzle, AShotCarriedElsewhereGoesOnJoiningItsPath)
{
    ShotFromAHand fx;
    RegisterWorldRelocation(fx.Entities);
    RegisterProjectileRelocation(fx.Entities);
    const auto [shot, seen] = fx.Shoot("hand_r");
    ExpectAt(fx.SeenAt(seen), kHand);

    const Vec3d away(100.0f, 0.0f, 0.0f);
    const RigidRelocation carried{ .Mapping = Transform3f(away, Quatf::Identity(), Vec3d::One()),
                                   .TickFraction = 0.5f };
    ASSERT_EQ(RelocateEntity(fx.Entities, shot, carried).Outcome, RelocationOutcome::Relocated);
    fx.PoseByTick(shot);
    ExpectAt(fx.SeenAt(seen, 0.25), kHand);
    ExpectAt(fx.SeenAt(seen, 1.0), away + kHand);

    fx.Fly(shot, kJoinsWithin * 0.5f);
    ExpectAt(fx.SeenAt(seen), away + Vec3d(0.0f, 0.0f, -kJoinsWithin * 0.5f) + kHand * 0.5f);
}

TEST(ProjectileMuzzle, TheOffsetIsAllThereAtFirstAndGoneOnceJoined)
{
    EXPECT_FLOAT_EQ(MuzzleOffsetLeft(0.0f, 8.0f), 1.0f);
    EXPECT_FLOAT_EQ(MuzzleOffsetLeft(8.0f, 8.0f), 0.0f);
    EXPECT_FLOAT_EQ(MuzzleOffsetLeft(80.0f, 8.0f), 0.0f);
    EXPECT_FLOAT_EQ(MuzzleOffsetLeft(0.0f, 0.0f), 0.0f);
}
