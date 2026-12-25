// The primitives of the bodies in a box, as they are this moment.

#include <physics/BodyParts.h>
#include <physics/BodyPrimitives.h>
#include <physics/PhysicsWorld.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <vector>

namespace
{
const Aabb3d kNear(Vec3d(-10.0f, -10.0f, -10.0f), Vec3d(10.0f, 10.0f, 10.0f));

std::vector<BodyPrimitive> Around(const PhysicsWorld& world)
{
    std::vector<BodyPrimitive> found;
    CollectBodyPrimitives(world, kNear, found);
    std::ranges::sort(found, {}, [](const BodyPrimitive& primitive) { return primitive.Shape.Center.X; });
    return found;
}

BodyDesc BoxAt(const Vec3d& at)
{
    BodyDesc box;
    box.Shape = CollisionShape::MakeBox(Vec3d(0.5f, 1.0f, 2.0f));
    box.Position = at;
    box.Layer = CollisionLayer::Static;
    return box;
}
} // namespace

TEST(BodyPrimitives, SayWhereEachIsHowBigAndWhatItsBodyIs)
{
    PhysicsWorld world;
    const PhysicsBodyId wall = world.AddBody(BoxAt(Vec3d(-4.0f, 0.0f, 0.0f)));
    BodyDesc sensor = BoxAt(Vec3d(4.0f, 0.0f, 0.0f));
    sensor.Shape = CollisionShape::MakeSphere(0.75f);
    sensor.IsTrigger = true;
    sensor.Layer = CollisionLayer::Trigger;
    const PhysicsBodyId heard = world.AddBody(sensor);
    (void)world.AddBody(BoxAt(Vec3d(100.0f, 0.0f, 0.0f)));

    const std::vector<BodyPrimitive> found = Around(world);
    ASSERT_EQ(found.size(), 2u) << "and not the one outside";
    EXPECT_EQ(found[0].Body, wall);
    EXPECT_EQ(found[0].Role, BodyPrimitiveRole::Solid);
    EXPECT_EQ(found[0].Motion, BodyMotion::Static);
    EXPECT_NEAR(found[0].Shape.HalfExtents.Y, 1.0f, 1e-4f);
    EXPECT_NEAR(found[0].Shape.Center.X, -4.0f, 1e-4f);
    EXPECT_EQ(found[1].Body, heard);
    EXPECT_EQ(found[1].Role, BodyPrimitiveRole::Sensor);
    EXPECT_EQ(found[1].Shape.Type, CollisionShapeType::Sphere);
    EXPECT_NEAR(found[1].Shape.Radius, 0.75f, 1e-4f);
}

TEST(BodyPrimitives, ABodyOfPartsIsOneForEachAndMovesWithThem)
{
    PhysicsWorld world;
    const std::array parts{
        BodyPart{ .Shape = CollisionShape::MakeCapsule(0.1f, 0.3f), .Place = Transform3f{ Vec3d(-1.0f, 0.0f, 0.0f), Quatf::Identity(), Vec3d::One() } },
        BodyPart{ .Shape = CollisionShape::MakeSphere(0.2f), .Place = Transform3f{ Vec3d(1.0f, 0.0f, 0.0f), Quatf::Identity(), Vec3d::One() } },
    };
    const PhysicsBodyId body = world.AddBodyOfParts({ .Parts = parts });
    ASSERT_EQ(Around(world).size(), 2u);
    const std::array places{ parts[0].Place, Transform3f{ Vec3d(3.0f, 1.0f, 0.0f), Quatf::Identity(), Vec3d(2.0f, 2.0f, 2.0f) } };
    world.PlaceBodyOfParts(body, Vec3d(1.0f, 0.0f, 0.0f), Quatf::Identity(), places);

    const std::vector<BodyPrimitive> found = Around(world);
    ASSERT_EQ(found.size(), 2u);
    EXPECT_EQ(found[0].Shape.Type, CollisionShapeType::Capsule);
    EXPECT_NEAR(found[0].Shape.Center.X, 0.0f, 1e-4f);
    EXPECT_NEAR(found[0].Shape.HalfHeight, 0.3f, 1e-4f);
    EXPECT_NEAR(found[1].Shape.Center.X, 4.0f, 1e-4f);
    EXPECT_NEAR(found[1].Shape.Center.Y, 1.0f, 1e-4f);
    EXPECT_NEAR(found[1].Shape.Radius, 0.4f, 1e-4f);
    EXPECT_EQ(found[1].Role, BodyPrimitiveRole::Character);
    EXPECT_EQ(found[1].Body, body);
}
