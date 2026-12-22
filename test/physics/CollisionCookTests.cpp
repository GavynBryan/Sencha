// End-to-end collision cook: triangles -> pre-baked Jolt blob -> runtime load
// -> static collision -> dynamic body rests on it. The whole brush->collision
// path minus the brush tessellation (covered by the level-cook tests).
//
// Cook-only: BakeCollisionBlob is compiled under SENCHA_ENABLE_COOK.

#include <gtest/gtest.h>

#ifdef SENCHA_ENABLE_COOK

#include <cstddef>
#include <cstdint>
#include <vector>

#include <assets/cook/CollisionShapeCook.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <physics/CollisionShapeCache.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsRegistration.h>
#include <physics/RigidBodyBinding.h>
#include <physics/PhysicsWorld.h>
#include <physics/components/Collider.h>
#include <physics/components/RigidBody.h>
#include <world/transform/TransformComponents.h>

namespace
{
constexpr float kFixedDt = 1.0f / 60.0f;

// A flat floor quad at y = 0, wound so its normal faces up (+Y).
std::vector<std::byte> BakeFloorBlob()
{
    const std::vector<Vec3d> positions = {
        Vec3d(-50.0f, 0.0f, -50.0f),
        Vec3d(50.0f, 0.0f, -50.0f),
        Vec3d(50.0f, 0.0f, 50.0f),
        Vec3d(-50.0f, 0.0f, 50.0f),
    };
    const std::vector<uint32_t> indices = { 0, 2, 1, 0, 3, 2 };
    return BakeCollisionBlob(positions, indices);
}
} // namespace

TEST(CollisionCook, ATriangleKeepsItsSurfaceThroughTheBlobAndGripsAsItsBody)
{
    // Two triangles meeting along x = z.
    const std::vector<Vec3d> positions = { Vec3d(-50, 0, -50), Vec3d(50, 0, -50), Vec3d(50, 0, 50), Vec3d(-50, 0, 50) };
    const std::vector<uint32_t> indices = { 0, 2, 1, 0, 3, 2 };
    const std::vector<std::uint8_t> surfaces = { 1, 2 };
    const std::vector<std::byte> blob = BakeCollisionBlob(positions, indices, surfaces);
    ASSERT_FALSE(blob.empty());
    constexpr GameplayTagId kMetal{ 7 };
    constexpr GameplayTagId kOfBody{ 9 };

    // The second index means nothing here, as in a blob that does not match its scene.
    const std::vector<GameplayTagId> kinds = { GameplayTagId{}, kMetal };
    PhysicsWorld world;
    CollisionShapeCache cache;
    world.SetShapeCache(&cache);
    BodyDesc desc;
    desc.MeshShape = cache.LoadBlob(blob, kinds);
    ASSERT_TRUE(desc.MeshShape.IsValid());
    desc.Layer = CollisionLayer::Static;
    desc.Friction = 0.7f;
    desc.SurfaceKind = kOfBody;
    ASSERT_TRUE(world.AddBody(desc).IsValid());

    const PhysicsQueries queries(world);
    EXPECT_EQ(queries.Raycast({ 10, 5, -10 }, { 0, -1, 0 }, 10.0f).SurfaceKind, kMetal);
    EXPECT_EQ(queries.Raycast({ -10, 5, 10 }, { 0, -1, 0 }, 10.0f).SurfaceKind, kOfBody);
    SourcedTriangles found;
    world.CollectStaticTriangles(Aabb3d(Vec3d(9, -1, -11), Vec3d(11, 1, -9)), Vec3d::Zero(), found);
    ASSERT_FALSE(found.Sources.empty());
    EXPECT_FLOAT_EQ(found.Sources.front().Surface.Friction, 0.7f);
    EXPECT_FALSE(cache.LoadBlob(blob, std::vector<GameplayTagId>(kMaxSurfacesOfMesh + 1)).IsValid());
}

TEST(CollisionCook, AFaceLaidTwiceInTwoSurfacesIsKeptOnceAsTheFirst)
{
    const std::vector<Vec3d> positions = { Vec3d(-5, 0, -5), Vec3d(5, 0, 5), Vec3d(5, 0, -5) };
    const std::vector<uint32_t> once = { 0, 1, 2 };
    const std::vector<uint32_t> twice = { 0, 1, 2, 1, 2, 0 };
    EXPECT_EQ(BakeCollisionBlob(positions, twice, std::vector<std::uint8_t>{ 1, 2 }),
              BakeCollisionBlob(positions, once, std::vector<std::uint8_t>{ 1 }));
}

TEST(CollisionCook, BlobRoundTripsAndIsRaycastable)
{
    const std::vector<std::byte> blob = BakeFloorBlob();
    ASSERT_FALSE(blob.empty());

    PhysicsWorld world;
    CollisionShapeCache cache;
    world.SetShapeCache(&cache);

    const CollisionShapeHandle floor = cache.LoadBlob(blob);
    ASSERT_TRUE(floor.IsValid());
    EXPECT_TRUE(cache.Has(floor));

    BodyDesc desc;
    desc.MeshShape = floor;
    desc.Motion = BodyMotion::Static;
    desc.Layer = CollisionLayer::Static;
    ASSERT_TRUE(world.AddBody(desc).IsValid());

    PhysicsQueries queries(world);
    const RaycastHit hit = queries.Raycast(Vec3d(0.0f, 5.0f, 0.0f), Vec3d(0.0f, -1.0f, 0.0f), 10.0f);
    ASSERT_TRUE(hit.Hit);
    EXPECT_NEAR(hit.Point.Y, 0.0f, 0.05f);
    EXPECT_NEAR(hit.Normal.Y, 1.0f, 0.05f);
}

// The cook hands the bake three corners a triangle, none shared. Flat edges are
// only known for flat once the triangles either side share their corners.
TEST(CollisionCook, TrianglesMeetingAtTheSameCornersShareThem)
{
    std::vector<Vec3d> shared, apart;
    std::vector<uint32_t> sharedIndices, apartIndices;
    constexpr uint32_t side = 4;
    for (uint32_t z = 0; z <= side; ++z)
        for (uint32_t x = 0; x <= side; ++x)
            shared.push_back(Vec3d(static_cast<float>(x), 0.0f, static_cast<float>(z)));
    for (uint32_t z = 0; z < side; ++z)
        for (uint32_t x = 0; x < side; ++x)
        {
            const uint32_t a = z * (side + 1) + x, b = a + 1, c = a + side + 1, d = c + 1;
            for (const uint32_t i : { a, c, d, a, d, b })
            {
                sharedIndices.push_back(i);
                apartIndices.push_back(static_cast<uint32_t>(apart.size()));
                apart.push_back(shared[i]);
            }
        }
    EXPECT_EQ(BakeCollisionBlob(apart, apartIndices), BakeCollisionBlob(shared, sharedIndices));

    // Corners a hair apart are a seam the cook left open: they stay apart.
    std::vector<Vec3d> hair = apart;
    hair.back().Y += 5e-5f;
    EXPECT_GT(BakeCollisionBlob(hair, apartIndices).size(), BakeCollisionBlob(apart, apartIndices).size());
}

TEST(CollisionCook, DynamicBodyRestsOnCookedFloorThroughScene)
{
    const std::vector<std::byte> blob = BakeFloorBlob();
    ASSERT_FALSE(blob.empty());

    PhysicsWorld world;
    CollisionShapeCache cache;
    world.SetShapeCache(&cache);
    const CollisionShapeHandle floorShape = cache.LoadBlob(blob);
    ASSERT_TRUE(floorShape.IsValid());

    World ecs;
    ecs.RegisterComponent<LocalTransform>();
    RegisterPhysicsComponents(ecs);
    RigidBodyBinding scene(world);

    // Static floor entity carrying the cooked mesh shape (as a cooked scene would).
    const EntityId floor = ecs.CreateEntity();
    ecs.AddComponent<LocalTransform>(floor, LocalTransform{});
    Collider floorCollider;
    floorCollider.Mesh = floorShape;
    ecs.AddComponent<Collider>(floor, floorCollider);

    // Dynamic ball dropped above it.
    Transform3f ballStart;
    ballStart.Position = Vec3d(0.0f, 5.0f, 0.0f);
    const EntityId ball = ecs.CreateEntity();
    ecs.AddComponent<LocalTransform>(ball, LocalTransform{ ballStart });
    ecs.AddComponent<Collider>(ball, Collider{ CollisionShape::MakeSphere(0.5f) });
    ecs.AddComponent<RigidBody>(ball, RigidBody{ BodyMotion::Dynamic, 1.0f, Vec3d::Zero(), 1.0f });

    StoragePartitionSet partitions;
    partitions.Add(StoragePartitionId::Default());
    for (int i = 0; i < 240; ++i)
    {
        scene.SyncToPhysics(ecs, partitions, kFixedDt);
        world.Step(kFixedDt);
        scene.SyncFromPhysics(ecs, partitions);
    }

    const LocalTransform* rest = ecs.TryGet<LocalTransform>(ball);
    ASSERT_NE(rest, nullptr);
    EXPECT_NEAR(rest->Value.Position.Y, 0.5f, 0.05f); // floor y 0 + radius 0.5
}

#endif // SENCHA_ENABLE_COOK
