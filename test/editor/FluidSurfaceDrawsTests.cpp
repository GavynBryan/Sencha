// What a solid viewport shows of a fluid volume: the surface the cook will give it, baked
// again only when something the faces follow from changes.

#include "WorkspaceFixture.h"

#include "document/BrushComponents.h"
#include "render/FluidSurfaceDraws.h"

#include <assets/static_mesh/MeshGeometry.h>
#include <physics/components/FluidVolume.h>

#include <gtest/gtest.h>

#include <numbers>

namespace
{
class FluidSurfaceDrawsTest : public WorkspaceTest
{
protected:
    FluidSurfaceDrawsTest()
        : Bakes(BrushBakeCache::Gpu{
              .Bake =
                  [this](const MeshGeometry& geometry) {
                      LastTriangles = geometry.Indices.size() / 3;
                      return StaticMeshHandle{ NextMesh++, 1 };
                  },
              .Destroy = [](StaticMeshHandle) {},
              .Lease = [](const AssetRef&) { return MaterialHandle{ 1, 1 }; },
              .Release = [](MaterialHandle) {},
          })
        , Draws(Bakes)
    {
    }

    EntityId Pool()
    {
        const EntityId brush = AddBrush({ 0, 0, 0 }, { 2, 1, 3 });
        World& world = Scene().GetRegistry().Components;
        world.AddComponent(brush, BrushVolume{});
        world.AddComponent(brush, VolumeSensor{});
        world.AddComponent(brush, FluidVolume{ .SurfaceCell = 1.0f });
        return brush;
    }

    void Place(EntityId entity, const Transform3f& transform) { Scene().SetTransform(entity, transform); }

    bool Refresh()
    {
        Scene().RefreshDerivedTransforms();
        return Draws.Refresh(Scene(), AssetRef{ AssetType::Material, "asset://materials/dev/gray.smat" });
    }

    std::uint32_t NextMesh = 1;
    std::size_t LastTriangles = 0;
    BrushBakeCache Bakes;
    FluidSurfaceDraws Draws;
};
} // namespace

TEST_F(FluidSurfaceDrawsTest, AMovedVolumeMovesItsSurfaceAndBakesNothing)
{
    const EntityId pool = Pool();
    EXPECT_TRUE(Refresh());
    ASSERT_EQ(Draws.Surfaces().size(), 1u);
    EXPECT_GE(LastTriangles, 48u) << "only the top is drawn, in squares of a metre";
    EXPECT_EQ(Bakes.BakeCount(), 1u);
    EXPECT_FALSE(Refresh()) << "nothing changed";

    Transform3f moved = *Scene().TryGetLocalTransform(pool);
    moved.Position.X += 4.0f;
    Place(pool, moved);
    EXPECT_TRUE(Refresh());
    EXPECT_EQ(Bakes.BakeCount(), 1u);
    EXPECT_NEAR(Draws.Surfaces()[0].World.Data[0][3], 4.0f, 1e-5f);
}

// The squares lie on lines fixed in the world, so pools side by side meet corner to corner.
TEST_F(FluidSurfaceDrawsTest, AVolumeMovedByPartOfASquareIsCutAgain)
{
    const EntityId pool = Pool();
    ASSERT_TRUE(Refresh());
    Transform3f moved = *Scene().TryGetLocalTransform(pool);
    moved.Position.Y += 0.3f;
    Place(pool, moved);
    EXPECT_TRUE(Refresh());
    EXPECT_EQ(Bakes.BakeCount(), 1u) << "up and down is along no line";
    moved.Position.Z += 0.3f;
    Place(pool, moved);
    EXPECT_TRUE(Refresh());
    EXPECT_EQ(Bakes.BakeCount(), 2u);
}

TEST_F(FluidSurfaceDrawsTest, AVolumeTheCookWouldRefuseDrawsNoSurface)
{
    const EntityId pool = Pool();
    Transform3f tilted = Transform3f::Identity();
    tilted.Rotation = Quatf::FromAxisAngle(Vec3d(0, 0, 1), std::numbers::pi_v<float> / 6);
    Place(pool, tilted);
    EXPECT_TRUE(Refresh());
    EXPECT_FALSE(Draws.Surfaces()[0].Baked.Handle.IsValid());
    EXPECT_FALSE(Refresh()) << "it is not tried again until something changes";
}

TEST_F(FluidSurfaceDrawsTest, ASurfaceGoesWithItsFluidAndWithItsVisibilityInGame)
{
    const EntityId pool = Pool();
    World& world = Scene().GetRegistry().Components;
    ASSERT_TRUE(Refresh());

    BrushCookSettings hidden;
    hidden.VisibleInGame = false;
    world.AddComponent(pool, hidden);
    EXPECT_TRUE(Refresh());
    EXPECT_TRUE(Draws.Surfaces().empty());
    EXPECT_EQ(Bakes.DestroyCount(), 1u);

    world.RemoveComponent<BrushCookSettings>(pool);
    EXPECT_TRUE(Refresh());
    EXPECT_EQ(Draws.Surfaces().size(), 1u);
    world.RemoveComponent<FluidVolume>(pool);
    EXPECT_TRUE(Refresh());
    EXPECT_TRUE(Draws.Surfaces().empty());
}
