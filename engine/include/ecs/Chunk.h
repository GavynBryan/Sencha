#pragma once

#include <ecs/ComponentId.h>
#include <ecs/EntityId.h>
#include <ecs/StoragePartitionId.h>

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

constexpr size_t ChunkSizeBytes = 16 * 1024;
constexpr size_t kChunkBlockAlignment = 64;

struct ColumnDescriptor
{
    ComponentId Id;
    size_t      Offset;
    size_t      Stride;
};

// Fixed-size SoA slab for one archetype and one storage partition; Data is null while empty.
struct Chunk
{
    uint8_t* Data = nullptr;

    uint32_t RowCount    = 0;
    uint32_t RowCapacity = 0;

    StoragePartitionId Partition = StoragePartitionId::Default();

    // Non-owning pointer into the owning Archetype's Columns vector.
    const ColumnDescriptor* Columns     = nullptr;
    uint32_t                ColumnCount = 0;
    std::vector<uint32_t>   LastWrittenFrames;

    size_t EntityColumnOffset = 0;

    bool IsFull()  const { return RowCount == RowCapacity; }
    bool IsEmpty() const { return RowCount == 0; }

    EntityIndex* EntityIndices()
    {
        assert(Data != nullptr);
        return reinterpret_cast<EntityIndex*>(Data + EntityColumnOffset);
    }

    const EntityIndex* EntityIndices() const
    {
        assert(Data != nullptr);
        return reinterpret_cast<const EntityIndex*>(Data + EntityColumnOffset);
    }

    uint8_t* ColumnData(uint32_t col)
    {
        assert(col < ColumnCount);
        assert(Data != nullptr);
        return Data + Columns[col].Offset;
    }

    const uint8_t* ColumnData(uint32_t col) const
    {
        assert(col < ColumnCount);
        assert(Data != nullptr);
        return Data + Columns[col].Offset;
    }

    template <typename T>
    std::span<T> ColumnSpan(uint32_t col)
    {
        assert(col < ColumnCount);
        assert(Columns[col].Stride == sizeof(T));
        if (RowCount == 0)
            return {};
        assert(Data != nullptr);
        return { reinterpret_cast<T*>(Data + Columns[col].Offset), RowCount };
    }

    template <typename T>
    std::span<const T> ColumnSpan(uint32_t col) const
    {
        assert(col < ColumnCount);
        assert(Columns[col].Stride == sizeof(T));
        if (RowCount == 0)
            return {};
        assert(Data != nullptr);
        return { reinterpret_cast<const T*>(Data + Columns[col].Offset), RowCount };
    }

    uint32_t FindColumn(ComponentId id) const
    {
        for (uint32_t i = 0; i < ColumnCount; ++i)
            if (Columns[i].Id == id)
                return i;
        return UINT32_MAX;
    }

    void BumpColumnVersion(uint32_t col, uint32_t frame)
    {
        assert(col < ColumnCount);
        assert(col < LastWrittenFrames.size());
        LastWrittenFrames[col] = frame;
    }

    void BumpAllColumnVersions(uint32_t frame)
    {
        for (uint32_t col = 0; col < ColumnCount; ++col)
            LastWrittenFrames[col] = frame;
    }

    uint32_t ColumnLastWrittenFrame(uint32_t col) const
    {
        assert(col < LastWrittenFrames.size());
        return LastWrittenFrames[col];
    }

    void BumpColumnVersionById(ComponentId id, uint32_t frame)
    {
        const uint32_t col = FindColumn(id);
        if (col != UINT32_MAX)
            BumpColumnVersion(col, frame);
    }
};
