// The solid parts of a fluid's surface reach a client, which gives them the shape the authority does.

#include "ReplicatedPair.h"
#include "StubPrefabSpawner.h"

#include <net/NetSpawnPrefab.h>
#include <physics/components/FluidSolid.h>
#include <physics/components/FluidSolidTile.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

namespace
{
constexpr AssetId kCrust{ 0xC0 };
}

TEST(FluidSolidReplication, AClientHoldsEveryCornerTheAuthorityWroteAndLosesTheTileWithIt)
{
    const auto build = [](World& world, StoragePartitionId partition) {
        const EntityId root = world.CreateEntity(partition);
        world.AddComponent<LocalTransform>(root, LocalTransform{});
        world.AddComponent<FluidSolid>(root, FluidSolid{});
        return std::vector{ root };
    };
    ReplicatedPair pair;
    StubPrefabSpawner prefabs;
    prefabs.Register(kCrust, build);
    ReplicationInterpolation interpolation;
    const EntityId tile = build(pair.Authority, StoragePartitionId::Default()).front();
    FluidSolidTile solid;
    for (int v = 0; v < kFluidSolidCorners; ++v)
        for (int u = 0; u < kFluidSolidCorners; ++u)
            solid.Set(u, v, static_cast<std::uint8_t>(v * kFluidSolidCorners + u));
    pair.Authority.AddComponent<FluidSolidTile>(tile, solid);
    ReplicateSpawnedPrefab(pair.Authority, tile, kCrust);
    pair.Replicate(1, prefabs, interpolation);
    const EntityId mirror = pair.Mirror(tile);
    ASSERT_TRUE(mirror.IsValid());
    ASSERT_NE(pair.Client.TryGet<FluidSolidTile>(mirror), nullptr);
    EXPECT_EQ(pair.Client.TryGet<FluidSolidTile>(mirror)->Corners, solid.Corners);

    pair.Authority.TryGet<FluidSolidTile>(tile)->Set(15, 15, 7);
    pair.Replicate(2, prefabs, interpolation);
    EXPECT_EQ(pair.Client.TryGet<FluidSolidTile>(mirror)->At(15, 15), 7);

    pair.Authority.DestroyEntity(tile);
    pair.Replicate(3, prefabs, interpolation);
    EXPECT_FALSE(pair.Client.IsAlive(mirror));
}
