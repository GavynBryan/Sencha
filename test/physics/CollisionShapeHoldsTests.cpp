#include <physics/CollisionShape.h>

#include <gtest/gtest.h>

#include <numbers>

namespace
{
struct Point
{
    const char* What;
    CollisionShape Shape;
    Vec3d At;
    bool IsHeld;
};

CollisionShape Turned(CollisionShape shape, const Vec3d& center, float turn)
{
    shape.Center = center;
    shape.Orientation = Quatf::FromAxisAngle(Vec3d::Up(), turn);
    return shape;
}
} // namespace

TEST(CollisionShapeHolds, PointsInEachShapeAndJustOutsideIt)
{
    const CollisionShape box = CollisionShape::MakeBox({ 1.0f, 2.0f, 3.0f });
    const CollisionShape sphere = CollisionShape::MakeSphere(2.0f);
    const CollisionShape capsule = CollisionShape::MakeCapsule(0.5f, 1.0f);
    const CollisionShape turned = Turned(box, { 10.0f, 0.0f, 0.0f }, std::numbers::pi_v<float> * 0.5f);
    for (const Point& point : {
             Point{ "a box's corner", box, { 1.0f, 2.0f, 3.0f }, true },
             Point{ "past its side", box, { 1.01f, 0.0f, 0.0f }, false },
             Point{ "past its top", box, { 0.0f, -2.01f, 0.0f }, false },
             Point{ "past its end", box, { 0.0f, 0.0f, 3.01f }, false },
             Point{ "in a sphere", sphere, { 1.1f, 1.1f, 1.1f }, true },
             Point{ "in the box round it only", sphere, { 1.5f, 1.5f, 0.0f }, false },
             Point{ "in a capsule's end", capsule, { 0.0f, -1.49f, 0.0f }, true },
             Point{ "beside that end", capsule, { 0.4f, 1.4f, 0.0f }, false },
             Point{ "in its middle", capsule, { 0.35f, 0.9f, 0.35f }, true },
             Point{ "along what was turned", turned, { 12.9f, 0.0f, 0.0f }, true },
             Point{ "across what was turned", turned, { 10.0f, 0.0f, 1.1f }, false },
         })
        EXPECT_EQ(CollisionShapeHolds(point.Shape, point.At), point.IsHeld) << point.What;
}

TEST(CollisionShapeDistance, IsToTheNearestOfTheShapeAndNothingInsideIt)
{
    const CollisionShape box = Turned(CollisionShape::MakeBox({ 1.0f, 2.0f, 3.0f }), { 10.0f, 0.0f, 0.0f },
                                      std::numbers::pi_v<float> * 0.5f);
    EXPECT_NEAR(CollisionShapeDistance(box, { 15.0f, 0.0f, 0.0f }), 2.0f, 1e-5f) << "its long side was turned that way";
    EXPECT_NEAR(CollisionShapeDistance(box, { 16.0f, 6.0f, 0.0f }), 5.0f, 1e-5f) << "to an edge";
    EXPECT_EQ(CollisionShapeDistance(box, { 12.5f, 1.0f, 0.5f }), 0.0f);

    const CollisionShape capsule = CollisionShape::MakeCapsule(0.5f, 1.0f);
    EXPECT_NEAR(CollisionShapeDistance(capsule, { 0.0f, 3.0f, 0.0f }), 1.5f, 1e-5f);
    EXPECT_NEAR(CollisionShapeDistance(capsule, { 2.0f, 0.7f, 0.0f }), 1.5f, 1e-5f);
    EXPECT_NEAR(CollisionShapeDistance(CollisionShape::MakeSphere(2.0f), { 0.0f, 3.0f, 0.0f }), 1.0f, 1e-5f);
}

TEST(CollisionShapeVolume, IsInCubicMetres)
{
    constexpr float kPi = std::numbers::pi_v<float>;
    EXPECT_FLOAT_EQ(CollisionShapeVolume(CollisionShape::MakeBox({ 1.0f, 2.0f, 3.0f })), 48.0f);
    EXPECT_FLOAT_EQ(CollisionShapeVolume(CollisionShape::MakeSphere(3.0f)), 36.0f * kPi);
    EXPECT_FLOAT_EQ(CollisionShapeVolume(CollisionShape::MakeCapsule(3.0f, 2.0f)), 72.0f * kPi);
}
