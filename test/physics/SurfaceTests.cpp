// Surfaces of a mesh's own triangles (docs/physics/rigid-bodies.md, "Surfaces").

#include <physics/CharacterMover.h>
#include <physics/CollisionShapeCache.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>

#include <gtest/gtest.h>

#include <utility>
#include <vector>

namespace
{
constexpr GameplayTagId kMetal{ 7 };
constexpr GameplayTagId kWood{ 8 };

// Lanes along Z, four metres wide, side by side from X = 0.
struct Lanes : ::testing::Test
{
    void Lay(const std::vector<BodySurface>& surfaces, GameplayTagId ofBody = {})
    {
        SourcedTriangles floor;
        for (std::size_t lane = 0; lane < surfaces.size(); ++lane)
        {
            const float left = 4.0f * static_cast<float>(lane);
            const Vec3d a(left, 0.0f, -50.0f), b(left, 0.0f, 50.0f), c(left + 4.0f, 0.0f, 50.0f),
                d(left + 4.0f, 0.0f, -50.0f);
            floor.Corners.insert(floor.Corners.end(), { a, b, c, a, c, d });
            floor.Sources.insert(floor.Sources.end(), 2, TriangleSource{ .Surface = surfaces[lane] });
        }
        Physics.SetShapeCache(&Shapes);
        BodyDesc desc;
        desc.MeshShape = Shapes.BuildMesh(floor).Shape;
        desc.Motion = BodyMotion::Static;
        desc.Layer = CollisionLayer::Static;
        desc.TriangleSources = floor.Sources;
        desc.SurfaceKind = ofBody;
        ASSERT_TRUE(desc.MeshShape.IsValid());
        ASSERT_TRUE(Physics.AddBody(desc).IsValid());
    }
    PhysicsBodyId BoxOn(std::size_t lane, float height)
    {
        BodyDesc desc;
        desc.Shape = CollisionShape::MakeBox(Vec3d(0.25f, 0.25f, 0.25f));
        desc.Position = Vec3d(4.0f * static_cast<float>(lane) + 2.0f, 0.25f + height, 0.0f);
        desc.Motion = BodyMotion::Dynamic;
        desc.LinearDamping = 0.0f;
        desc.Friction = 1.0f;
        return Physics.AddBody(desc);
    }
    void Step(int ticks)
    {
        for (int tick = 0; tick < ticks; ++tick)
            Physics.Step(1.0f / 60.0f);
    }

    PhysicsWorld Physics;
    CollisionShapeCache Shapes;
};
} // namespace

TEST_F(Lanes, ABoxSlidesByTheTrianglesItIsOn)
{
    Lay({ BodySurface{ .Friction = 0.0f }, BodySurface{ .Friction = 1.0f } });
    const PhysicsBodyId slick = BoxOn(0, 0.0f);
    const PhysicsBodyId rough = BoxOn(1, 0.0f);
    Step(5);
    for (const PhysicsBodyId box : { slick, rough })
        Physics.SetLinearVelocity(box, Vec3d(0.0f, 0.0f, 4.0f));
    Step(60);
    EXPECT_NEAR(Physics.GetLinearVelocity(slick).Z, 4.0f, 0.05f);
    EXPECT_NEAR(Physics.GetLinearVelocity(rough).Z, 0.0f, 0.05f);
}

TEST_F(Lanes, ABoxBouncesByTheTrianglesItIsOn)
{
    Lay({ BodySurface{}, BodySurface{ .Restitution = 0.8f } });
    const PhysicsBodyId dead = BoxOn(0, 2.0f);
    const PhysicsBodyId lively = BoxOn(1, 2.0f);
    Step(60);
    EXPECT_LT(Physics.GetBodyTransform(dead).Position.Y, 0.3f);
    EXPECT_GT(Physics.GetBodyTransform(lively).Position.Y, 0.8f);
}

TEST_F(Lanes, PastTheMostAMeshHoldsATriangleTakesTheNearest)
{
    std::vector<BodySurface> surfaces;
    for (int lane = 0; lane < 32; ++lane)
        surfaces.push_back({ .Friction = static_cast<float>(lane) / 31.0f });
    surfaces.push_back({ .Friction = 0.001f });
    Lay(surfaces);
    const PhysicsBodyId slick = BoxOn(32, 0.0f);
    Step(5);
    Physics.SetLinearVelocity(slick, Vec3d(0.0f, 0.0f, 4.0f));
    Step(60);
    EXPECT_NEAR(Physics.GetLinearVelocity(slick).Z, 4.0f, 0.05f);
}

TEST_F(Lanes, AHitSaysWhatItsTriangleIsMadeOf)
{
    Lay({ BodySurface{}, BodySurface{ .Kind = kMetal } });
    const PhysicsQueries queries(Physics);
    EXPECT_EQ(queries.Raycast({ 2, 5, 0 }, { 0, -1, 0 }, 10.0f).SurfaceKind, GameplayTagId{});
    EXPECT_EQ(queries.Raycast({ 6, 5, 0 }, { 0, -1, 0 }, 10.0f).SurfaceKind, kMetal);
    EXPECT_EQ(queries.SweepShape(CollisionShape::MakeSphere(0.25f), { 6, 5, 0 }, Quatf::Identity(), { 0, -1, 0 }, 10.0f)
                  .SurfaceKind,
              kMetal);
}

TEST_F(Lanes, ATriangleThatDoesNotSayIsMadeOfWhatItsBodyIs)
{
    Lay({ BodySurface{}, BodySurface{ .Kind = kMetal } }, kWood);
    const PhysicsQueries queries(Physics);
    EXPECT_EQ(queries.Raycast({ 2, 5, 0 }, { 0, -1, 0 }, 10.0f).SurfaceKind, kWood);
    EXPECT_EQ(queries.Raycast({ 6, 5, 0 }, { 0, -1, 0 }, 10.0f).SurfaceKind, kMetal);
}

TEST_F(Lanes, ACharacterStandsOnTheFrictionOfItsTriangle)
{
    Lay({ BodySurface{ .Friction = 0.02f }, BodySurface{ .Friction = 0.9f } });
    Step(1);
    for (const auto& [x, friction] : { std::pair(2.0f, 0.02f), std::pair(6.0f, 0.9f) })
    {
        CharacterMover mover(Physics, CharacterMoverConfig{}, Vec3d(x, 1.0f, 0.0f));
        CharacterMoveRequest request(Vec3d(0.0f, -9.81f, 0.0f), Vec3d::Up());
        request.Velocity = Vec3d(0.0f, -1.0f, 0.0f);
        request.DeltaSeconds = 1.0f / 60.0f;
        CharacterMoveResult moved;
        for (int tick = 0; tick < 30; ++tick)
            moved = mover.Move(request);
        ASSERT_EQ(moved.Support.Kind, CharacterSupportKind::Stable);
        EXPECT_FLOAT_EQ(moved.Support.SurfaceFriction, friction);
    }
}

TEST_F(Lanes, PastTheMostAMeshHoldsATriangleKeepsWhatItIsMadeOfBeforeItsFriction)
{
    std::vector<BodySurface> surfaces;
    for (int lane = 0; lane < 31; ++lane)
        surfaces.push_back({ .Friction = static_cast<float>(lane) / 31.0f });
    surfaces.push_back({ .Friction = 1.0f, .Kind = kMetal });
    surfaces.push_back({ .Friction = 0.001f, .Kind = kMetal });
    Lay(surfaces);
    // Read off the mesh: a body with triangle sources answers from those.
    SourcedTriangles found;
    Physics.CollectStaticTriangles(Aabb3d(Vec3d(129, -1, -1), Vec3d(131, 1, 1)), Vec3d::Zero(), found);
    ASSERT_FALSE(found.Sources.empty());
    for (const TriangleSource& source : found.Sources)
        EXPECT_EQ(source.Surface.Kind, kMetal);
}

TEST(BodySurfaces, AHitAndAContactSayWhatEachBodyIsMadeOf)
{
    PhysicsWorld world;
    BodyDesc ground;
    ground.Shape = CollisionShape::MakeBox(Vec3d(5, 1, 5));
    ground.Position = Vec3d(0, -1, 0);
    ground.Layer = CollisionLayer::Static;
    ground.UserData = PackEntity(EntityId{ 1, 1 });
    ground.SurfaceKind = kMetal;
    const PhysicsBodyId groundBody = world.AddBody(ground);
    BodyDesc crate;
    crate.Shape = CollisionShape::MakeBox(Vec3d(0.5f, 0.5f, 0.5f));
    crate.Position = Vec3d(0, 0.6f, 0);
    crate.Motion = BodyMotion::Dynamic;
    crate.UserData = PackEntity(EntityId{ 2, 1 });
    crate.SurfaceKind = kWood;
    crate.ReportsContacts = true;
    ASSERT_TRUE(world.AddBody(crate).IsValid());

    EXPECT_EQ(PhysicsQueries(world).Raycast({ 0, 5, 0 }, { 0, -1, 0 }, 10.0f).SurfaceKind, kWood);
    EXPECT_EQ(PhysicsQueries(world).Raycast({ 3, 5, 0 }, { 0, -1, 0 }, 10.0f).SurfaceKind, kMetal);
    for (int tick = 0; tick < 30 && world.ContactEvents().empty(); ++tick)
        world.Step(1.0f / 60.0f);
    ASSERT_FALSE(world.ContactEvents().empty());
    const BodyContact& contact = world.ContactEvents().front().Contact;
    ASSERT_EQ(contact.FirstBody, groundBody);
    EXPECT_EQ(contact.FirstSurfaceKind, kMetal);
    EXPECT_EQ(contact.SecondSurfaceKind, kWood);

    SourcedTriangles found;
    world.CollectStaticTriangles(Aabb3d(Vec3d(-1, -1, -1), Vec3d(1, 1, 1)), Vec3d::Zero(), found);
    ASSERT_FALSE(found.Sources.empty());
    EXPECT_EQ(found.Sources.front().Surface.Kind, kMetal) << "what a link cuts from it keeps its surface";
}
