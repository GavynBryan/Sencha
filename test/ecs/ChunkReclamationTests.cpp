#include <ecs/Ecs.h>

#include <gtest/gtest.h>

#include <vector>

struct ReclaimPosition
{
    float X = 0.0f;
    float Y = 0.0f;
};

SENCHA_DECLARE_COMPONENT_TYPE(ReclaimPosition, "test.reclaim_position");

namespace
{
class ChunkReclamationTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        World_.RegisterComponent<ReclaimPosition>();
    }

    EntityId Spawn(StoragePartitionId partition, float x)
    {
        const EntityId entity = World_.CreateEntity(partition);
        World_.AddComponent<ReclaimPosition>(entity, ReclaimPosition{ x, 0.0f });
        return entity;
    }

    const Archetype* PositionArchetype() const
    {
        const ComponentId id = World_.GetComponentId<ReclaimPosition>();
        for (const auto& archetype : World_.GetArchetypes())
        {
            if (archetype->Signature.test(id) && archetype->Columns.size() == 1)
                return archetype.get();
        }
        return nullptr;
    }

    size_t PositionChunks() const
    {
        const Archetype* archetype = PositionArchetype();
        return archetype != nullptr ? archetype->Chunks.size() : 0;
    }

    size_t PositionEmptyChunks() const
    {
        const Archetype* archetype = PositionArchetype();
        if (archetype == nullptr)
            return 0;

        size_t empty = 0;
        for (const auto& chunk : archetype->Chunks)
            empty += chunk->IsEmpty() ? 1 : 0;
        return empty;
    }

    uint32_t RowsPerChunk(StoragePartitionId partition)
    {
        const EntityId probe = Spawn(partition, 0.0f);
        const uint32_t rows = PositionArchetype()->RowsPerChunk;
        World_.DestroyEntity(probe);
        return rows;
    }

    World World_;
};
} // namespace

TEST_F(ChunkReclamationTest, EmptiedHeadersAreReusedInsteadOfGrowingTheCensus)
{
    constexpr StoragePartitionId zone{ 1 };
    const uint32_t perChunk = RowsPerChunk(zone);

    std::vector<EntityId> entities;
    for (uint32_t index = 0; index < perChunk * 3; ++index)
        entities.push_back(Spawn(zone, static_cast<float>(index)));

    const size_t peak = PositionChunks();
    ASSERT_GE(peak, 3u);

    for (const EntityId entity : entities)
        World_.DestroyEntity(entity);
    EXPECT_EQ(PositionChunks(), peak) << "headers remain indexed while blocks return to pool";
    EXPECT_EQ(PositionEmptyChunks(), peak);

    entities.clear();
    for (uint32_t index = 0; index < perChunk * 3; ++index)
        entities.push_back(Spawn(zone, static_cast<float>(index)));

    EXPECT_EQ(PositionChunks(), peak);
    EXPECT_EQ(PositionEmptyChunks(), 0u);

    for (uint32_t index = 0; index < entities.size(); ++index)
    {
        const ReclaimPosition* position =
            std::as_const(World_).TryGet<ReclaimPosition>(entities[index]);
        ASSERT_NE(position, nullptr);
        EXPECT_FLOAT_EQ(position->X, static_cast<float>(index));
    }
}

TEST_F(ChunkReclamationTest, PartiallyEmptiedEarlierChunksAreReusedBeforeAllocatingNewOnes)
{
    constexpr StoragePartitionId zone{ 1 };
    const uint32_t perChunk = RowsPerChunk(zone);

    std::vector<EntityId> entities;
    entities.reserve(perChunk * 2);
    for (uint32_t index = 0; index < perChunk * 2; ++index)
        entities.push_back(Spawn(zone, static_cast<float>(index)));

    ASSERT_EQ(PositionChunks(), 2u);

    // Leave one surviving row in chunk 0 so it cannot be freed, then refill those slots.
    for (uint32_t index = 1; index < perChunk; ++index)
        World_.DestroyEntity(entities[index]);
    EXPECT_EQ(PositionEmptyChunks(), 0u);

    for (uint32_t index = 1; index < perChunk; ++index)
        entities[index] = Spawn(zone, static_cast<float>(index + 10000));

    EXPECT_EQ(PositionChunks(), 2u) << "freed slots in chunk 0 must be reused";
    EXPECT_FLOAT_EQ(std::as_const(World_).TryGet<ReclaimPosition>(entities[0])->X, 0.0f);
    EXPECT_FLOAT_EQ(std::as_const(World_).TryGet<ReclaimPosition>(entities[1])->X, 10001.0f);
}

TEST_F(ChunkReclamationTest, AReclaimedSlabCanServeADifferentPartition)
{
    constexpr StoragePartitionId first{ 1 };
    constexpr StoragePartitionId second{ 2 };

    const EntityId original = Spawn(first, 1.0f);
    const size_t peak = PositionChunks();
    World_.DestroyEntity(original);
    ASSERT_EQ(PositionArchetype()->FreeChunkCount(), 1u);

    const EntityId adopted = Spawn(second, 2.0f);
    EXPECT_EQ(PositionChunks(), peak);
    EXPECT_EQ(World_.GetEntityPartition(adopted), second);
    EXPECT_EQ(PositionArchetype()->FreeChunkCount(), 0u);

    const EntityId returning = Spawn(first, 3.0f);
    EXPECT_EQ(World_.GetEntityPartition(returning), first);
    EXPECT_GT(PositionChunks(), peak);

    EXPECT_FLOAT_EQ(std::as_const(World_).TryGet<ReclaimPosition>(adopted)->X, 2.0f);
    EXPECT_FLOAT_EQ(std::as_const(World_).TryGet<ReclaimPosition>(returning)->X, 3.0f);
}

TEST_F(ChunkReclamationTest, ASlabKeepingOneRowIsNotReclaimed)
{
    constexpr StoragePartitionId zone{ 1 };

    const EntityId kept = Spawn(zone, 1.0f);
    const EntityId dropped = Spawn(zone, 2.0f);
    ASSERT_EQ(PositionArchetype()->FreeChunkCount(), 0u);

    World_.DestroyEntity(dropped);
    EXPECT_EQ(PositionArchetype()->FreeChunkCount(), 0u);
    EXPECT_EQ(PositionEmptyChunks(), 0u);

    World_.DestroyEntity(kept);
    EXPECT_EQ(PositionArchetype()->FreeChunkCount(), 1u);
}

TEST_F(ChunkReclamationTest, ARecycledSlabIsStampedWhenItsNewTenantArrives)
{
    constexpr StoragePartitionId first{ 1 };
    constexpr StoragePartitionId second{ 2 };

    World_.AdvanceFrame();
    World_.AdvanceFrame();
    const uint32_t firstFrame = World_.CurrentFrame();
    ASSERT_EQ(firstFrame, 3u);

    const EntityId original = Spawn(first, 1.0f);
    const Archetype* archetype = PositionArchetype();
    ASSERT_NE(archetype, nullptr);
    ASSERT_EQ(archetype->Chunks[0]->ColumnLastWrittenFrame(0), firstFrame);

    World_.DestroyEntity(original);
    World_.AdvanceFrame();
    World_.AdvanceFrame();
    const uint32_t secondFrame = World_.CurrentFrame();
    ASSERT_EQ(secondFrame, 5u);

    ArchetypeSignature signature;
    signature.set(World_.GetComponentId<ReclaimPosition>());
    const EntityId adopted = World_.CreateEntityWithSignature(second, signature);
    ASSERT_TRUE(World_.IsAlive(adopted));

    EXPECT_EQ(archetype->Chunks[0]->ColumnLastWrittenFrame(0), secondFrame);
}
