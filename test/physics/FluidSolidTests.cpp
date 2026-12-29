// Parts of a fluid's surface turned solid, and back: docs/physics/fluid-volumes.md, "Solid patches".

#include "../net/StubPrefabSpawner.h"
#include "AuthoredJointScene.h"

#include <core/json/JsonParser.h>
#include <fluid/FluidSolidSystem.h>
#include <net/NetReplicationComponents.h>
#include <physics/FluidSolidShape.h>
#include <physics/PhysicsQueries.h>
#include <physics/components/FluidVolume.h>
#include <runtime/RuntimeFrameLoop.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace
{
constexpr AssetId kCrust{ 0xC0 };
constexpr AssetId kGel{ 0x6E1 };
constexpr AssetId kRagged{ 0x4A6 };
constexpr float kLevel = 2.0f;
constexpr float kRise = 0.02f;
constexpr float kThickness = 0.18f;
constexpr float kLasts = 3.0f;
constexpr float kUnevenness = 0.4f;

// A pool 40 metres across and 4 deep, whose surface is at kLevel.
class PoolScene : public AuthoredJointScene
{
public:
    PoolScene()
    {
        Pool = Place(At(Vec3d::Zero()));
        Entities().AddComponent<Collider>(
            Pool, Collider{ .Shape = CollisionShape::MakeBox(Vec3d(20.0f, kLevel, 20.0f)), .IsTrigger = true });
        Entities().AddComponent<FluidVolume>(Pool, FluidVolume{});
        AddPrefab(kCrust);
        AddPrefab(kGel);
        AddPrefab(kRagged, kUnevenness);
        Tick();
    }

    VerbAdmission Solidify(const Vec3d& at, float radius, AssetId prefab = kCrust)
    {
        return Solids.Solidify(AssetRef{ .Id = prefab }, at, radius);
    }

    // How far over the pool's level a ray from above stops, if on a solid patch.
    std::optional<float> TopAt(float x, float z)
    {
        const RaycastHit hit =
            PhysicsQueries(Simulation())
                .Raycast(Vec3d(x, kLevel + 1.0f, z), Vec3d(0.0f, -1.0f, 0.0f), 2.0f, PhysicsQueryFilter{});
        return hit.Hit ? std::optional(hit.Point.Y - kLevel) : std::nullopt;
    }

    std::vector<EntityId> Tiles()
    {
        std::vector<EntityId> tiles;
        for (const EntityId entity : Entities().GetAliveEntities())
            if (Entities().HasComponent<FluidSolidTile>(entity))
                tiles.push_back(entity);
        return tiles;
    }

    EntityId Pool;
    StubPrefabSpawner Prefabs;
    FluidSolidSystem Solids{ Entities(), { .Physics = &Simulation(), .Prefabs = &Prefabs, .Logging = &Logging } };

protected:
    void BeforeStep(PhysicsContext& context) override
    {
        FixedLogicContext logic{ .Config = context.Config,
                                 .Runtime = context.Runtime,
                                 .Time = context.Time,
                                 .Entities = context.Entities,
                                 .Partitions = context.Partitions };
        Solids.FixedLogic(logic);
    }

private:
    void AddPrefab(AssetId prefab, float unevenness = 0.0f)
    {
        const FluidSolid solid{
            .Thickness = kThickness, .Rise = kRise, .Lasts = kLasts, .Unevenness = unevenness
        };
        Prefabs.Register(prefab, [solid](World& world, StoragePartitionId partition) {
            const EntityId root = world.CreateEntity(partition);
            world.AddComponent<LocalTransform>(root, LocalTransform{});
            world.AddComponent<WorldTransform>(root, WorldTransform{});
            world.AddComponent<Collider>(root, Collider{});
            world.AddComponent<FluidSolid>(root, solid);
            return std::vector{ root };
        });
        Prefabs.Describe(prefab, ResolveComponentTypeId<Collider>(), JsonValue(JsonValue::Object{}));
        Prefabs.Describe(prefab, ResolveComponentTypeId<FluidSolid>(),
                         JsonValue(JsonValue::Object{ { "thickness", JsonValue(double{ kThickness }) },
                                                      { "rise", JsonValue(double{ kRise }) },
                                                      { "lasts", JsonValue(double{ kLasts }) },
                                                      { "unevenness", JsonValue(double{ unevenness }) } }));
    }
};

FluidSolidSurface SurfaceFor(const FluidSolidTile& tile, const FluidSolid& solid)
{
    return SurfaceOf(FluidSolidSlabOf(tile, solid));
}

float VolumeOf(const FluidSolidSurface& surface)
{
    float volume = 0.0f;
    const auto at = [&](std::size_t i) { return surface.Points[surface.Indices[i]]; };
    for (std::size_t i = 0; i < surface.Indices.size(); i += 3)
        volume += at(i).Dot(at(i + 1).Cross(at(i + 2))) / 6.0f;
    return volume;
}

// Edges that no other face runs back along: none on a closed surface.
std::size_t OpenEdges(const FluidSolidSurface& surface)
{
    std::map<std::pair<std::uint32_t, std::uint32_t>, int> edges;
    for (std::size_t i = 0; i < surface.Indices.size(); i += 3)
        for (std::size_t side = 0; side < 3; ++side)
        {
            const std::uint32_t from = surface.Indices[i + side];
            const std::uint32_t to = surface.Indices[i + (side + 1) % 3];
            edges[std::minmax(from, to)] += from < to ? 1 : -1;
        }
    return static_cast<std::size_t>(std::ranges::count_if(edges, [](const auto& edge) { return edge.second != 0; }));
}
} // namespace

TEST(FluidSolidShape, APatchIsAClosedSlabThatFacesOut)
{
    FluidSolidTile tile;
    tile.Set(5, 5, 255);
    const FluidSolid solid{ .Thickness = 0.4f, .Rise = 0.1f };
    // A diamond about the corner, whose tips lie where the value has fallen to 128.
    const float tip = kFluidSolidCellMetres * 127.0f / 255.0f;
    EXPECT_NEAR(VolumeOf(SurfaceFor(tile, solid)), 2.0f * tip * tip * solid.Thickness, 1.0e-4f);

    tile.Set(6, 6, 255);
    tile.Set(9, 8, 200);
    tile.Set(10, 8, 140);
    tile.Set(7, 6, kFluidSolidFrom);
    EXPECT_GT(VolumeOf(SurfaceFor(tile, solid)), 0.0f);
    EXPECT_EQ(OpenEdges(SurfaceFor(tile, solid)), 0u);
}

// What FluidSolidChanges leaves a tile unmade on.
TEST(FluidSolidShape, TilesOfOneOutlineHaveOneSlab)
{
    FluidSolidTile tile;
    for (int v = 3; v < 9; ++v)
        for (int u = 3; u < 9; ++u)
            tile.Set(u, v, static_cast<std::uint8_t>(130 + 7 * u + 5 * v));
    tile.Set(12, 12, 90);
    FluidSolidTile outline;
    outline.Corners = FluidSolidOutline(tile);
    EXPECT_NE(outline.Corners, tile.Corners);
    const FluidSolidSlab slab = FluidSolidSlabOf(tile, FluidSolid{});
    const FluidSolidSlab same = FluidSolidSlabOf(outline, FluidSolid{});
    EXPECT_EQ(slab.Top, same.Top);
    EXPECT_EQ(slab.TopFaces, same.TopFaces);
    EXPECT_EQ(slab.Walls.size(), same.Walls.size());
}

TEST(FluidSolidShape, AFullTileHasNoWallsWhereTheNextOneGoesOn)
{
    FluidSolidTile tile;
    for (int v = 0; v < kFluidSolidCorners; ++v)
        for (int u = 0; u < kFluidSolidCorners; ++u)
            tile.Set(u, v, 255);
    // Two triangles above and two below for each cell.
    EXPECT_EQ(SurfaceFor(tile, FluidSolid{}).Indices.size(),
              static_cast<std::size_t>(kFluidSolidCells * kFluidSolidCells * 4 * 3));
}

// Around the world's origin, where four tiles meet.
TEST(FluidSolid, IsSolidOutToItsRadiusAcrossTheTilesItLiesOn)
{
    PoolScene scene;
    ASSERT_EQ(scene.Solidify(Vec3d(0.1f, kLevel + 0.2f, 0.1f), 3.0f), VerbAdmission::Accepted);
    scene.Tick();
    EXPECT_EQ(scene.Tiles().size(), 4u);
    for (int turn = 0; turn < 32; ++turn)
    {
        const float angle = static_cast<float>(turn) * 6.2831853f / 32.0f;
        const auto at = [&](float reach) {
            return scene.TopAt(0.1f + reach * std::cos(angle), 0.1f + reach * std::sin(angle));
        };
        for (const float reach : { 0.0f, 1.0f, 2.0f, 2.8f })
        {
            ASSERT_TRUE(at(reach).has_value()) << "turn " << turn << " at " << reach;
            EXPECT_NEAR(*at(reach), kRise, 1.0e-3f);
        }
        EXPECT_FALSE(at(3.15f).has_value()) << "turn " << turn;
    }
}

TEST(FluidSolid, AnUnevenEdgeWandersInsideTheRadius)
{
    PoolScene pool;
    constexpr float radius = 3.0f;
    // Off the grid all the way out: a ray along the very line where two triangles meet can pass between them.
    constexpr float middle = 0.13f;
    ASSERT_EQ(pool.Solidify(Vec3d(middle, kLevel, middle), radius, kRagged), VerbAdmission::Accepted);
    pool.Tick();
    std::vector<float> edge;
    for (int turn = 0; turn < 32; ++turn)
    {
        const float angle = static_cast<float>(turn) * 6.2831853f / 32.0f;
        float out = 0.0f;
        while (out < radius + 1.0f && pool.TopAt(middle + out * std::cos(angle), middle + out * std::sin(angle)))
            out += 0.02f;
        edge.push_back(out);
    }
    const auto [nearest, furthest] = std::ranges::minmax(edge);
    EXPECT_LT(furthest, radius + 0.05f);
    EXPECT_GT(nearest, radius - kUnevenness - 0.15f);
    EXPECT_GT(furthest - nearest, 0.15f) << "it is as good as round";
}

TEST(FluidSolid, SolidifiedAgainAnUnevenEdgeIsWhereItWas)
{
    PoolScene pool;
    const auto solidify = [&] {
        EXPECT_EQ(pool.Solidify(Vec3d(3.0f, kLevel, 3.0f), 2.0f, kRagged), VerbAdmission::Accepted);
        const std::vector<EntityId> tiles = pool.Tiles();
        EXPECT_EQ(tiles.size(), 1u);
        return pool.Entities().TryGet<FluidSolidTile>(tiles.at(0))->Corners;
    };
    const FluidSolidCornerWords first = solidify();
    pool.Tick(60);
    EXPECT_NE(pool.Entities().TryGet<FluidSolidTile>(pool.Tiles().at(0))->Corners, first) << "it has shrunk";
    EXPECT_EQ(solidify(), first);
}

TEST(FluidSolid, IsACeilingToWhatIsUnderIt)
{
    PoolScene scene;
    ASSERT_EQ(scene.Solidify(Vec3d(2.0f, kLevel, 2.0f), 1.5f), VerbAdmission::Accepted);
    scene.Tick();
    const RaycastHit hit =
        PhysicsQueries(scene.Simulation())
            .Raycast(Vec3d(2.0f, 0.0f, 2.0f), Vec3d(0.0f, 1.0f, 0.0f), 4.0f, PhysicsQueryFilter{});
    ASSERT_TRUE(hit.Hit);
    EXPECT_NEAR(hit.Point.Y, kLevel + kRise - kThickness, 1.0e-3f);
}

TEST(FluidSolid, HoldsACrateUntilItsTimeIsUpAndThenLetsItFall)
{
    PoolScene scene;
    ASSERT_EQ(scene.Solidify(Vec3d(0.0f, kLevel, 0.0f), 3.0f), VerbAdmission::Accepted);
    const EntityId crate = scene.Crate(Vec3d(0.0f, kLevel + 0.6f, 0.0f));
    scene.Tick(static_cast<int>((kLasts - 0.2f) * 60.0f));
    EXPECT_NEAR(scene.PoseOf(crate).Position.Y, kLevel + kRise + 0.5f, 0.03f);
    scene.Tick(60);
    EXPECT_TRUE(scene.Tiles().empty());
    EXPECT_LT(scene.PoseOf(crate).Position.Y, kLevel + 0.4f) << "it hangs over the water";
}

TEST(FluidSolid, SolidifiedAgainItsTimeStartsAgain)
{
    PoolScene scene;
    const Vec3d at(0.0f, kLevel, 0.0f);
    ASSERT_EQ(scene.Solidify(at, 2.0f), VerbAdmission::Accepted);
    scene.Tick(120);
    ASSERT_EQ(scene.Solidify(at, 2.0f), VerbAdmission::Accepted);
    scene.Tick(120);
    EXPECT_TRUE(scene.TopAt(0.0f, 0.0f).has_value());
    scene.Tick(75);
    EXPECT_TRUE(scene.Tiles().empty());
}

TEST(FluidSolid, StaysFluidAroundWhatIsInItUntilThatHasGone)
{
    PoolScene scene;
    const EntityId crate = scene.Solid(PoolScene::At(Vec3d(0.0f, kLevel, 0.0f)), Vec3d(0.3f, 0.3f, 0.3f),
                                       BodyMotion::Kinematic);
    scene.Tick();
    const Vec3d at(0.0f, kLevel, 0.0f);
    ASSERT_EQ(scene.Solidify(at, 3.0f), VerbAdmission::Accepted);
    scene.Tick();
    EXPECT_FALSE(scene.TopAt(0.45f, 0.0f).has_value());
    EXPECT_TRUE(scene.TopAt(2.0f, 0.0f).has_value());

    scene.Entities().DestroyEntity(crate);
    scene.Tick();
    ASSERT_EQ(scene.Solidify(at, 3.0f), VerbAdmission::Accepted);
    scene.Tick();
    EXPECT_TRUE(scene.TopAt(0.0f, 0.0f).has_value());
}

TEST(FluidSolid, OneSolidDoesNotTakeAnothersPlace)
{
    PoolScene scene;
    ASSERT_EQ(scene.Solidify(Vec3d(3.0f, kLevel, 3.0f), 1.0f), VerbAdmission::Accepted);
    const std::vector<EntityId> crust = scene.Tiles();
    ASSERT_EQ(crust.size(), 1u);
    const FluidSolidCornerWords before = scene.Reader().TryGet<FluidSolidTile>(crust.front())->Corners;
    ASSERT_EQ(scene.Solidify(Vec3d(3.0f, kLevel, 3.0f), 2.0f, kGel), VerbAdmission::Accepted);
    EXPECT_EQ(scene.Reader().TryGet<FluidSolidTile>(crust.front())->Corners, before);
    for (const EntityId tile : scene.Tiles())
        if (tile != crust.front())
        {
            EXPECT_LT(scene.Reader().TryGet<FluidSolidTile>(tile)->At(6, 6), kFluidSolidFrom);
            EXPECT_GE(scene.Reader().TryGet<FluidSolidTile>(tile)->At(3, 6), kFluidSolidFrom);
        }
}

TEST(FluidSolid, RefusesWhereThereIsNoSurfaceAndWhatIsNoSolid)
{
    PoolScene scene;
    EXPECT_EQ(scene.Solidify(Vec3d(0.0f, kLevel + 1.0f, 0.0f), 1.0f), VerbAdmission::Refused) << "over the water";
    EXPECT_EQ(scene.Solidify(Vec3d(0.0f, 0.0f, 0.0f), 1.0f), VerbAdmission::Refused) << "deep in it";
    EXPECT_EQ(scene.Solidify(Vec3d(30.0f, kLevel, 0.0f), 1.0f), VerbAdmission::Refused) << "beside it";
    EXPECT_EQ(scene.Solidify(Vec3d(0.0f, kLevel, 0.0f), 0.0f), VerbAdmission::Refused);
    EXPECT_EQ(scene.Solidify(Vec3d(0.0f, kLevel, 0.0f), 1.0f, AssetId{ 0xBAD }), VerbAdmission::UnresolvedReference);
    EXPECT_TRUE(scene.Tiles().empty());
}

TEST(FluidSolid, EndsWithinACellOfTheFluidsEdge)
{
    PoolScene scene;
    ASSERT_EQ(scene.Solidify(Vec3d(19.8f, kLevel, 0.0f), 3.0f), VerbAdmission::Accepted);
    scene.Tick();
    EXPECT_TRUE(scene.TopAt(19.95f, 0.0f).has_value()) << "a gap along the wall";
    EXPECT_FALSE(scene.TopAt(20.0f + kFluidSolidCellMetres, 0.0f).has_value());
}

TEST(FluidSolid, AnUntouchedTileCostsItsBodyNothing)
{
    PoolScene scene;
    ASSERT_EQ(scene.Solidify(Vec3d(3.0f, kLevel, 3.0f), 2.0f), VerbAdmission::Accepted);
    scene.Tick();
    int remade = 0;
    for (int tick = 0; tick < 60; ++tick)
    {
        const std::uint64_t made = scene.Step.GetRigidBodies().BodySetVersion();
        scene.Tick();
        remade += scene.Step.GetRigidBodies().BodySetVersion() != made ? 1 : 0;
    }
    EXPECT_LE(remade, 12) << "more than its steps";
}
