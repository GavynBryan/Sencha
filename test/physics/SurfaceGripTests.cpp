// How a character moves over ground of low friction (docs/gameplay/movement.md, "Slippery ground").

#include "../support/SwimScene.h"

#include <gtest/gtest.h>

namespace
{
constexpr float kSlippery = 0.02f;

CompiledMovementProfile Slips()
{
    CompiledMovementProfile profile;
    MovementProfileLayer walking;
    walking.Set.MaxSpeed = 4.0f;
    walking.Set.Acceleration = 14.0f;
    walking.Set.Friction = 8.0f;
    MovementProfileLayer slippery;
    slippery.When.SurfaceFrictionAtMost = 0.03f;
    slippery.Scale.Acceleration = 0.1f;
    slippery.Scale.Friction = 0.05f;
    profile.Layers = { walking, slippery };
    return profile;
}

struct Walk
{
    explicit Walk(float friction)
    {
        const EntityId floor = Scene.Solid(Vec3d(0.0f, -0.5f, 0.0f), Vec3d(60.0f, 0.5f, 60.0f));
        Scene.Entities.TryGet<Collider>(floor)->Friction = friction;
        Scene.Character(Vec3d(0.0f, 0.05f, 0.0f), Slips());
        Scene.Tick({}, 30);
    }

    float SpeedAfter(const Vec3d& wish, int ticks)
    {
        MovementIntent intent;
        intent.WishDir = wish;
        Scene.Tick(intent, ticks);
        return Scene.Velocity().Z;
    }

    SwimScene Scene;
};
} // namespace

TEST(SurfaceGrip, ACharacterIsSlowToStartAndSlowToStopOnSlipperyGround)
{
    const Vec3d forward(0.0f, 0.0f, 1.0f);
    Walk rough(kDefaultBodyFriction);
    Walk slick(kSlippery);
    EXPECT_GT(rough.SpeedAfter(forward, 15), 3.0f);
    EXPECT_LT(slick.SpeedAfter(forward, 15), 2.0f);

    (void)rough.SpeedAfter(forward, 240);
    const float sliding = slick.SpeedAfter(forward, 240);
    EXPECT_GT(sliding, 3.0f) << "it still gets going";
    EXPECT_NEAR(rough.SpeedAfter(Vec3d::Zero(), 60), 0.0f, 0.01f);
    EXPECT_GT(slick.SpeedAfter(Vec3d::Zero(), 60), 0.5f * sliding);
}
