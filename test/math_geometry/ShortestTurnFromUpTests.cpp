#include <math/Angle.h>
#include <math/geometry/3d/ShortestTurnFromUp.h>

#include <gtest/gtest.h>

#include <cmath>

// As close for a lean nobody sees as for one onto a wall or nearly upside down.
TEST(ShortestTurnFromUp, TakesUpOntoADirectionAtAnyAngleFromIt)
{
    for (const float degrees : { 0.02f, 0.1f, 1.0f, 30.0f, 90.0f, 150.0f, 179.0f, 179.9f })
        for (const float heading : { 0.0f, 37.0f, 200.0f })
        {
            const float lean = ToRadians(degrees);
            const Vec3d level(std::cos(ToRadians(heading)), 0.0f, std::sin(ToRadians(heading)));
            const Vec3d direction = (Vec3d::Up() * std::cos(lean) + level * std::sin(lean)).Normalized();
            const Vec3d turned = ShortestTurnFromUp(direction).RotateVector(Vec3d::Up());
            EXPECT_LT((turned - direction).Magnitude(), 1.0e-6f) << degrees << " toward " << heading;
        }
    EXPECT_EQ(ShortestTurnFromUp(Vec3d::Up()), Quatf::Identity());
    EXPECT_LT((ShortestTurnFromUp(Vec3d::Down()).RotateVector(Vec3d::Up()) - Vec3d::Down()).Magnitude(), 1.0e-6f);
}
