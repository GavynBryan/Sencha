// A lift on a slider whose motor runs at a speed, and what stands on it.

#include "CarryScene.h"

#include <algorithm>

namespace
{
// A lift that goes up three metres, with a character and crates on it.
struct LiftScene : CarryScene
{
    static constexpr float kHalf = 0.1f; // of the lift's own height
    static constexpr float kTop = 3.0f;

    explicit LiftScene(float speed, float acceleration = PhysicsJoint{}.MotorAcceleration)
        : Lift(Solid(At(Vec3d(0.0f, 1.0f, 0.0f)), Vec3d(1.5f, kHalf, 1.5f), BodyMotion::Dynamic))
        , Rider(Character(Vec3d(0.0f, 1.0f + kHalf, 0.0f)))
        , Light(Box(Vec3d(0.9f, 1.0f + kHalf + 0.25f, 0.0f), 5.0f))
        , Heavy(Box(Vec3d(-0.9f, 1.0f + kHalf + 0.25f, 0.0f), 80.0f))
    {
        Entities().TryGet<RigidBody>(Lift)->Mass = 200.0f;
        PhysicsJoint slider{ .Kind = JointKind::Slider };
        slider.B = Named(Lift);
        slider.MinPosition = 0.0f;
        slider.MaxPosition = kTop;
        slider.MotorMode = JointMotorMode::Velocity;
        slider.MotorMaxForce = 8000.0f;
        slider.MotorAcceleration = acceleration;
        Slider = Join(slider, At(Vec3d(0.0f, 1.0f, 0.0f)));
        Tick(60);
        Run(speed);
    }

    void Run(float speed) { Edit(Slider).MotorTarget = speed; }

    // The most that anything on the lift has come off it through `ticks`.
    float Highest(int ticks)
    {
        float highest = 0.0f;
        AlwaysStood = true;
        for (int tick = 0; tick < ticks; ++tick)
        {
            Tick();
            AlwaysStood = AlwaysStood && Reader().TryGet<SupportState>(Rider)->Surface == Lift;
            const float top = PoseOf(Lift).Position.Y + kHalf;
            highest = std::max({ highest, Feet(Rider).Y - top, PoseOf(Light).Position.Y - 0.25f - top,
                                 PoseOf(Heavy).Position.Y - 0.25f - top });
        }
        return highest;
    }

    bool AlwaysStood = true; // the character, through the last Highest
    EntityId Lift;
    EntityId Rider;
    EntityId Light;
    EntityId Heavy;
    EntityId Slider;
};
// A character goes by its ground's speed a tick after it, so it stands that much higher.
constexpr float kStanding = 0.04f;
} // namespace

TEST(MotorLift, SlowsForItsStopAndNothingOnItLeavesIt)
{
    for (const float speed : { 0.5f, 1.2f, 3.0f })
    {
        SCOPED_TRACE(speed);
        LiftScene scene(speed);
        EXPECT_LT(scene.Highest(480), kStanding);
        EXPECT_TRUE(scene.AlwaysStood);
        EXPECT_TRUE(scene.AlwaysStood);
        EXPECT_NEAR(scene.PositionOf(scene.Slider), LiftScene::kTop, 0.01f);
    }
}

TEST(MotorLift, TurnedRoundOrStoppedHalfWayItKeepsWhatStandsOnIt)
{
    for (const float after : { -1.2f, 0.0f })
    {
        SCOPED_TRACE(after);
        LiftScene scene(1.2f);
        scene.Tick(60);
        scene.Run(after);
        EXPECT_LT(scene.Highest(240), kStanding);
        EXPECT_TRUE(scene.AlwaysStood);
        EXPECT_NEAR(scene.PositionOf(scene.Slider), after < 0.0f ? 0.0f : 1.2f, 0.2f);
    }
}

// The control: what the two above are spared.
TEST(MotorLift, OneThatStopsAtOnceThrowsWhatStandsOnIt)
{
    LiftScene scene(3.0f, 0.0f);
    EXPECT_GT(scene.Highest(240), 0.2f);
}
