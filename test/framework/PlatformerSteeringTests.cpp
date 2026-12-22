#include <gtest/gtest.h>

#include <pawn/OrbitCameraSystem.h>
#include <pawn/OrbitSteeringSystem.h>

#include <movement/SteerAlong.h>

#include <cmath>
#include <numbers>

// The platformer's steering rule, on its own: up on the stick runs away from
// the camera, and the body faces where it runs.
TEST(PlatformerSteering, UpRunsAwayFromTheCameraWhicheverWayItIsTurned)
{
    OrbitCameraState orbit;
    MovementIntent intent;
    SteerAlong(intent, SteeringAimOf(orbit), Vec2d{ 0.0f, 1.0f });
    EXPECT_NEAR(intent.WishDir.Z, -1.0f, 1e-5f) << "forward is -Z";

    orbit.Yaw = std::numbers::pi_v<float> * 0.5f;
    SteerAlong(intent, SteeringAimOf(orbit), Vec2d{ 0.0f, 1.0f });
    EXPECT_NEAR(intent.WishDir.X, -1.0f, 1e-5f);
    EXPECT_NEAR(intent.WishDir.Z, 0.0f, 1e-5f);
}

TEST(PlatformerSteering, ASwimmerSeenFromTheUsualHeightSwimsLevel)
{
    OrbitCameraState orbit;
    MovementIntent intent;
    SteerAlong(intent, SteeringAimOf(orbit), Vec2d{ 0.0f, 1.0f });
    EXPECT_EQ(intent.WishRise, 0.0f);
    orbit.Pitch = orbit.MinPitch;
    SteerAlong(intent, SteeringAimOf(orbit), Vec2d{ 0.0f, 1.0f });
    EXPECT_LT(intent.WishRise, -0.5f) << "a camera from above sends it down";
}

TEST(PlatformerSteering, TheBodyFacesWhereItRuns)
{
    EXPECT_NEAR(FacingYawFor(Vec3d{ 0.0f, 0.0f, -1.0f }, 1.0f), 0.0f, 1e-5f);
    const float quarter = std::numbers::pi_v<float> * 0.5f;
    EXPECT_NEAR(FacingYawFor(Vec3d{ -1.0f, 0.0f, 0.0f }, 0.0f), quarter, 1e-5f);
}

TEST(PlatformerSteering, NoInputKeepsTheCurrentFacing)
{
    EXPECT_FLOAT_EQ(FacingYawFor(Vec3d::Zero(), 0.7f), 0.7f);
}
