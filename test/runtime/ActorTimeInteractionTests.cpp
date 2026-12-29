// A dilated character against the rigid-body world, which runs at simulation rate:
// it pushes a body with the velocity it crosses the simulation at, and its substeps
// keep each sweep short enough that thin geometry stops it.

#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <movement/CharacterTickStep.h>
#include <movement/FootfallSystem.h>
#include <movement/LocomotionMode.h>
#include <movement/MovementIntent.h>
#include <movement/MovementRegistration.h>
#include <movement/components/CharacterMovement.h>
#include <physics/CharacterMoverPool.h>
#include <physics/PhysicsWorld.h>
#include <physics/components/CharacterController.h>
#include <time/ActorTime.h>
#include <time/ActorTimeLeases.h>
#include <world/ComponentRegistrar.h>
#include <world/RuntimeComponentSchema.h>
#include <world/WorldGravity.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

#include <cmath>
#include <vector>

namespace
{
constexpr float kDt = 1.0f / 60.0f;

const StoragePartitionSet& Partitions()
{
    static const StoragePartitionSet partitions = [] {
        StoragePartitionSet value;
        value.Add(StoragePartitionId::Default());
        return value;
    }();
    return partitions;
}

// One character on a floor, walking +X at its scale; the bodies a test adds run at
// simulation rate.
struct Arena
{
    PhysicsWorld Physics;
    CharacterMoverPool Movers{ Physics };
    World Entities;
    EntityId Character;
    std::uint64_t Now = 0;

    Arena()
    {
        ComponentRegistrar registrar(Entities);
        RegisterEngineComponents(registrar);
        RegisterMovement(Entities);
        BodyDesc floor;
        floor.Shape = CollisionShape::MakeBox(Vec3d(50.0f, 0.5f, 50.0f));
        floor.Motion = BodyMotion::Static;
        floor.Layer = CollisionLayer::Static;
        (void)Physics.AddBody(floor);

        Character = Entities.CreateEntity();
        Entities.AddComponent<LocalTransform>(
            Character, LocalTransform{ Transform3f{ Vec3d(0.0f, 1.5f, 0.0f), Quatf::Identity(), Vec3d::One() } });
        Entities.AddComponent<CharacterController>(Character, CharacterController{});
        Entities.AddComponent<CharacterMovement>(
            Character, CharacterMovement{ .Mode = Entities.GetResource<LocomotionModeRegistry>().FreeMode() });
        Movers.Reconcile(Entities, Partitions());
    }

    PhysicsBodyId Add(BodyDesc desc) { return Physics.AddBody(desc); }

    void Run(int ticks, std::int64_t scaleQ16, bool walking = true)
    {
        MovementIntent intent;
        if (walking)
            intent.WishDir = Vec3d(1.0f, 0.0f, 0.0f);
        for (int i = 0; i < ticks; ++i)
        {
            StepScaledCharacterTick(Entities, &Movers, Character, intent, Now, kDt, scaleQ16);
            Physics.Step(kDt);
            ++Now;
        }
    }

    [[nodiscard]] float X() const
    {
        const World& reader = Entities;
        return reader.TryGet<LocalTransform>(Character)->Value.Position.X;
    }
};

BodyDesc Crate(float x)
{
    BodyDesc crate;
    crate.Shape = CollisionShape::MakeBox(Vec3d(0.25f, 0.25f, 0.25f));
    crate.Motion = BodyMotion::Dynamic;
    crate.Position = Vec3d(x, 0.75f, 0.0f);
    crate.Mass = 2.0f;
    return crate;
}
}

TEST(ActorTimeInteraction, ADilatedCharacterPushesABodyAtTheSpeedItCrossesTheSimulation)
{
    Arena normal;
    Arena slowed;
    const PhysicsBodyId pushedByNormal = normal.Add(Crate(1.5f));
    const PhysicsBodyId pushedBySlowed = slowed.Add(Crate(1.5f));
    normal.Run(90, kActorTimeOne);
    slowed.Run(180, kActorTimeOne / 2);

    const float normalCrate = normal.Physics.GetBodyTransform(pushedByNormal).Position.X;
    const float slowedCrate = slowed.Physics.GetBodyTransform(pushedBySlowed).Position.X;
    EXPECT_NEAR(slowed.X(), normal.X(), 0.15f) << "as far over the same actor time";
    EXPECT_GT(slowedCrate, 2.5f) << "its sweeps push the crate as an undilated character's do";
    EXPECT_LT(slowedCrate, normalCrate) << "kicked at half the speed, the crate runs on less far";
}

TEST(ActorTimeInteraction, BodyStrikingADilatedCharacterUsesSimulationRate)
{
    // A crate of its own weight that strikes at 10 m/s leaves both at half that, as the simulation sees it.
    for (const std::int64_t scale : { kActorTimeOne, 2 * kActorTimeOne, kActorTimeOne / 2, kActorTimeOne / 4 })
    {
        Arena arena;
        arena.Run(60, kActorTimeOne, false);
        BodyDesc thrown = Crate(-1.5f);
        thrown.Mass = CharacterController{}.Mass;
        thrown.Position.Y = arena.Entities.TryGet<LocalTransform>(arena.Character)->Value.Position.Y;
        const PhysicsBodyId crate = arena.Add(thrown);
        arena.Physics.SetBodyGravity(crate, 0.0f, Vec3d::Up());
        arena.Physics.SetLinearVelocity(crate, Vec3d(10.0f, 0.0f, 0.0f));
        for (int tick = 0; tick < 30 && arena.Physics.CharacterBlows().empty(); ++tick)
        {
            arena.Physics.Step(kDt);
            StepScaledCharacterTick(arena.Entities, &arena.Movers, arena.Character, {}, arena.Now++, kDt, scale);
        }
        ASSERT_FALSE(arena.Physics.CharacterBlows().empty());
        const World& reader = arena.Entities;
        const float ownSpeed = reader.TryGet<KinematicState>(arena.Character)->Velocity.X;
        // Its feet may have slowed it for a step since.
        EXPECT_NEAR(ownSpeed, 5.0f / static_cast<float>(ActorScaleValue(scale)), 0.4f) << "scale " << scale;
        EXPECT_NEAR(arena.Physics.GetLinearVelocity(crate).X, 5.0f, 0.3f) << "scale " << scale;
    }
}

TEST(ActorTimeInteraction, FastActorDoesNotTunnelThroughThinWall)
{
    Arena hastened;
    BodyDesc wall;
    wall.Shape = CollisionShape::MakeBox(Vec3d(0.01f, 2.0f, 5.0f));
    wall.Motion = BodyMotion::Static;
    wall.Layer = CollisionLayer::Static;
    wall.Position = Vec3d(2.0f, 2.0f, 0.0f);
    (void)hastened.Add(wall);
    hastened.Run(120, kActorScaleHardMaximumQ16);
    EXPECT_LT(hastened.X(), 2.0f - 0.25f) << "stopped on the near side of a two-centimetre wall";
    EXPECT_GT(hastened.X(), 1.0f) << "having walked up to it";
}

TEST(ActorTimeInteraction, ACharacterLandsOnceAtTheSpeedItFellInItsOwnTime)
{
    for (const std::int64_t scale : { kActorTimeOne, 2 * kActorTimeOne, kActorTimeOne * 3 / 2, kActorTimeOne / 2 })
        // A shift of the start moves which substep of a tick meets the ground.
        for (const float height : { 6.0f, 6.05f, 6.1f, 6.15f })
        {
            Arena arena;
            arena.Entities.AddComponent(arena.Character, Footfalls{});
            ASSERT_TRUE(arena.Movers.RestorePosition(arena.Entities, arena.Character, Vec3d(0.0f, height, 0.0f)));
            FootfallSystem footfalls;
            std::vector<Footfall> landed;
            for (int tick = 0; tick < 300; ++tick)
            {
                arena.Run(1, scale, false);
                footfalls.Step(arena.Entities, kDt);
                const std::vector<Footfall>& rows = arena.Entities.GetResource<FootfallLog>().Rows;
                landed.insert(landed.end(), rows.begin(), rows.end());
            }
            ASSERT_EQ(landed.size(), 1u) << "scale " << scale << ", from " << height;
            EXPECT_EQ(landed[0].Cause, FootfallCause::Landing);
            const float fell = height - arena.Entities.TryGet<LocalTransform>(arena.Character)->Value.Position.Y;
            const auto gravity = static_cast<float>(WorldGravityOf(arena.Entities).Acceleration().Magnitude());
            EXPECT_NEAR(landed[0].Speed, std::sqrt(2.0f * gravity * fell), 0.5f) << "scale " << scale << ", from " << height;
        }
}
