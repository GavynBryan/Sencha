// A ray with entities to ignore is cast by a collector that can pass over single triangles
// when the world holds a body with triangle sources, and by the backend's single-hit cast
// otherwise. Both must answer the same where they can be told apart by nothing
// (docs/physics/local-collision.md, "Cost"). A body's triangle sources go with the body.

#include <gtest/gtest.h>

#include <physics/CollisionShapeCache.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>

#include <array>
#include <span>
#include <vector>

namespace
{
const EntityId kBox{ 7, 1 };
const EntityId kBall{ 8, 1 };
const EntityId kSheet{ 9, 1 };
const EntityId kUnrelated{ 99, 1 };

// A box at the origin, a ball at x = 10 and, at x = 20, a sheet facing +X whose triangles carry
// sources: with anything ignored, a ray is cast by the collector.
class RayPathTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        Physics.SetShapeCache(&Shapes);
        Add(CollisionShape::MakeBox(Vec3d(1.0f, 1.0f, 1.0f)), Vec3d::Zero(), kBox);
        Add(CollisionShape::MakeSphere(1.0f), Vec3d(10.0f, 0.0f, 0.0f), kBall);

        const std::vector<Vec3d> sheet = { Vec3d(20.0f, -2.0f, -2.0f), Vec3d(20.0f, 2.0f, -2.0f), Vec3d(20.0f, 2.0f, 2.0f),
                                           Vec3d(20.0f, -2.0f, -2.0f), Vec3d(20.0f, 2.0f, 2.0f), Vec3d(20.0f, -2.0f, 2.0f) };
        const std::array<TriangleSource, 2> sources{ TriangleSource{ .Entity = kSheet },
                                                     TriangleSource{ .Entity = kSheet } };
        BodyDesc desc;
        desc.MeshShape = Shapes.BuildMesh(sheet).Shape;
        desc.Motion = BodyMotion::Static;
        desc.Layer = CollisionLayer::Static;
        desc.TriangleSources = sources;
        ASSERT_TRUE(Physics.AddBody(desc).IsValid());
    }

    void Add(const CollisionShape& shape, const Vec3d& centre, EntityId entity)
    {
        BodyDesc body;
        body.Shape = shape;
        body.Position = centre;
        body.Motion = BodyMotion::Static;
        body.Layer = CollisionLayer::Static;
        body.UserData = PackEntity(entity);
        ASSERT_TRUE(Physics.AddBody(body).IsValid());
    }

    // The ray as the single-hit cast answers it, then as the collector does.
    void ExpectBothPathsAgree(const Vec3d& origin, const Vec3d& direction, float length, EntityId expected,
                              const char* what)
    {
        const PhysicsQueries queries(Physics);
        const RaycastHit single = queries.Raycast(origin, direction, length, PhysicsQueryFilter{});
        const std::array<EntityId, 1> unrelated{ kUnrelated };
        const RaycastHit collected =
            queries.Raycast(origin, direction, length, PhysicsQueryFilter{ .IgnoreEntities = unrelated });

        ASSERT_TRUE(single.Hit) << what;
        EXPECT_EQ(single.Entity, expected) << what;
        EXPECT_EQ(collected.Hit, single.Hit) << what;
        EXPECT_EQ(collected.Entity, single.Entity) << what;
        EXPECT_NEAR(collected.Distance, single.Distance, 1e-4f) << what;
        EXPECT_NEAR((collected.Point - single.Point).Magnitude(), 0.0f, 1e-4f) << what;
        EXPECT_NEAR((collected.Normal - single.Normal).Magnitude(), 0.0f, 1e-4f) << what;
        EXPECT_EQ(collected.Carried, single.Carried) << what;
    }

    CollisionShapeCache Shapes;
    PhysicsWorld Physics;
};
}

TEST_F(RayPathTest, ARayAnswersTheSameWhicheverCastTakesIt)
{
    const Vec3d along(1.0f, 0.0f, 0.0f);
    ExpectBothPathsAgree(Vec3d(-5.0f, 0.0f, 0.0f), along, 30.0f, kBox, "a convex box from outside");
    ExpectBothPathsAgree(Vec3d(0.0f, 0.0f, 0.0f), along, 30.0f, kBox, "a ray starting inside a box");
    ExpectBothPathsAgree(Vec3d(5.0f, 0.0f, 0.0f), along, 30.0f, kBall, "a convex ball");
    ExpectBothPathsAgree(Vec3d(15.0f, 0.5f, 0.5f), along, 30.0f, kSheet, "the back of a mesh triangle");
    ExpectBothPathsAgree(Vec3d(25.0f, 0.5f, 0.5f), -along, 30.0f, kSheet, "the front of a mesh triangle");
}

TEST_F(RayPathTest, ARayThatMissesMissesInBoth)
{
    const PhysicsQueries queries(Physics);
    const std::array<EntityId, 1> unrelated{ kUnrelated };
    EXPECT_FALSE(queries.Raycast(Vec3d(-5.0f, 5.0f, 0.0f), Vec3d(1.0f, 0.0f, 0.0f), 30.0f, PhysicsQueryFilter{}).Hit);
    EXPECT_FALSE(queries
                     .Raycast(Vec3d(-5.0f, 5.0f, 0.0f), Vec3d(1.0f, 0.0f, 0.0f), 30.0f,
                              PhysicsQueryFilter{ .IgnoreEntities = unrelated })
                     .Hit);
}

// Jolt gives a body id back with a new sequence number when its slot is reused, and the same id
// once the sequence wraps; sources left behind by a removed body would be read by whatever is
// then made in its place.
TEST_F(RayPathTest, RemovingABodyTakesItsTriangleSourcesAndAReusedIdSeesNone)
{
    const std::vector<Vec3d> floor = { Vec3d(-1.0f, 0.0f, -1.0f), Vec3d(-1.0f, 0.0f, 1.0f), Vec3d(1.0f, 0.0f, -1.0f) };
    const std::array<TriangleSource, 1> source{ TriangleSource{ .Entity = kSheet } };
    const auto addFloor = [&](std::span<const TriangleSource> sources, EntityId owner) {
        BodyDesc desc;
        desc.MeshShape = Shapes.BuildMesh(floor).Shape;
        desc.Position = Vec3d(0.0f, 50.0f, 0.0f);
        desc.Motion = BodyMotion::Static;
        desc.Layer = CollisionLayer::Static;
        desc.UserData = PackEntity(owner);
        desc.TriangleSources = sources;
        return Physics.AddBody(desc);
    };
    const PhysicsQueries queries(Physics);
    const auto strike = [&] {
        return queries.Raycast(Vec3d(-0.5f, 55.0f, -0.5f), Vec3d(0.0f, -1.0f, 0.0f), 10.0f, PhysicsQueryFilter{});
    };

    const PhysicsBodyId first = addFloor(source, kUnrelated);
    ASSERT_TRUE(first.IsValid());
    EXPECT_EQ(strike().Entity, kSheet) << "a triangle reports its source, not its body's entity";
    Physics.RemoveBody(first);
    EXPECT_FALSE(strike().Hit);

    PhysicsBodyId reused;
    for (int made = 0; made < 600 && reused.Value != first.Value; ++made)
    {
        if (reused.IsValid())
            Physics.RemoveBody(reused);
        reused = addFloor({}, kBox);
        ASSERT_TRUE(reused.IsValid());
    }
    ASSERT_EQ(reused.Value, first.Value) << "the first body's id came round again";
    EXPECT_EQ(strike().Entity, kBox) << "a body of the same id has its own entity, not the old sources";
}
