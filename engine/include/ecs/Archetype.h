#pragma once

#include <ecs/ArchetypeSignature.h>
#include <ecs/Chunk.h>
#include <ecs/ChunkBlockPool.h>
#include <ecs/ComponentId.h>
#include <ecs/EntityId.h>
#include <ecs/StoragePartitionId.h>

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <unordered_map>
#include <vector>

struct ComponentInfo
{
    ComponentId Id;
    size_t      Size;      // 0 for a tag
    size_t      Alignment;
};

struct Archetype
{
    ArchetypeSignature Signature;

    // Chunk::Columns points into this vector; never reallocate after the first chunk.
    std::vector<ColumnDescriptor> Columns;

    std::vector<std::unique_ptr<Chunk>> Chunks;

    uint32_t RowsPerChunk = 0;
    uint32_t Id           = 0;

    // Non-owning; must outlive this archetype.
    ChunkBlockPool* Blocks = nullptr;

    Archetype() = default;
    Archetype(const Archetype&) = delete;
    Archetype& operator=(const Archetype&) = delete;

    ~Archetype()
    {
        for (const auto& chunk : Chunks)
            if (chunk->Data != nullptr)
                Blocks->Release(chunk->Data);
    }

    void BuildLayout(const std::vector<ComponentInfo>& components)
    {
        Columns.clear();

        size_t rowByteSize = sizeof(EntityIndex);
        for (const auto& comp : components)
        {
            assert(comp.Alignment <= kChunkBlockAlignment);
            if (comp.Size > 0)
                rowByteSize += comp.Size;
        }

        if (rowByteSize == sizeof(EntityIndex))
        {
            RowsPerChunk = static_cast<uint32_t>(ChunkSizeBytes / sizeof(EntityIndex));
        }
        else
        {
            RowsPerChunk = static_cast<uint32_t>(ChunkSizeBytes / rowByteSize);
            if (RowsPerChunk == 0)
                RowsPerChunk = 1;

            const auto layoutEnd = [&](uint32_t rows) {
                size_t end = 0;
                for (const auto& comp : components)
                    if (comp.Size > 0)
                        end = ((end + comp.Alignment - 1) & ~(comp.Alignment - 1)) + comp.Size * rows;
                end = (end + alignof(EntityIndex) - 1) & ~(alignof(EntityIndex) - 1);
                return end + sizeof(EntityIndex) * rows;
            };
            while (RowsPerChunk > 1 && layoutEnd(RowsPerChunk) > ChunkSizeBytes)
                --RowsPerChunk;
        }

        size_t offset = 0;
        for (const auto& comp : components)
        {
            if (comp.Size == 0) continue;

            offset = (offset + comp.Alignment - 1) & ~(comp.Alignment - 1);

            ColumnDescriptor desc{};
            desc.Id     = comp.Id;
            desc.Offset = offset;
            desc.Stride = comp.Size;
            Columns.push_back(desc);

            offset += comp.Size * RowsPerChunk;
        }

        offset = (offset + alignof(EntityIndex) - 1) & ~(alignof(EntityIndex) - 1);
        EntityColumnOffset_ = offset;
    }

    [[nodiscard]] bool RowsFitChunk() const
    {
        return EntityColumnOffset_ + sizeof(EntityIndex) * RowsPerChunk <= ChunkSizeBytes;
    }

    // Every path that places a row comes here, and a new row stamps every column as written.
    std::pair<uint32_t, uint32_t> AddRow(
        EntityIndex entityIndex,
        StoragePartitionId partition = StoragePartitionId::Default(),
        uint32_t frame = 0)
    {
        std::vector<uint32_t>& available = AvailableByPartition_[partition.Value];
        if (available.empty())
            available.push_back(AllocChunkIndex(partition));

        const uint32_t ci = available.back();
        Chunk* chunk = Chunks[ci].get();
        assert(chunk->Partition == partition);
        assert(!chunk->IsFull());

        const uint32_t ri = chunk->RowCount++;
        chunk->EntityIndices()[ri] = entityIndex;
        if (chunk->IsFull())
        {
            available.pop_back();
            if (available.empty())
                AvailableByPartition_.erase(partition.Value);
        }

        for (uint32_t col = 0; col < chunk->ColumnCount; ++col)
            if (chunk->ColumnLastWrittenFrame(col) != frame)
                chunk->BumpColumnVersion(col, frame);

        return { ci, ri };
    }

    // Swap-and-pop; returns the EntityIndex moved into rowIdx, or InvalidEntityIndex.
    EntityIndex RemoveRow(uint32_t chunkIdx, uint32_t rowIdx)
    {
        assert(chunkIdx < Chunks.size());
        Chunk* chunk = Chunks[chunkIdx].get();
        assert(rowIdx < chunk->RowCount);

        const bool wasFull = chunk->IsFull();
        const uint32_t lastRow = chunk->RowCount - 1;
        EntityIndex movedEntity = InvalidEntityIndex;

        if (rowIdx != lastRow)
        {
            movedEntity = chunk->EntityIndices()[lastRow];
            chunk->EntityIndices()[rowIdx] = movedEntity;

            for (uint32_t c = 0; c < chunk->ColumnCount; ++c)
            {
                const size_t stride = chunk->Columns[c].Stride;
                if (stride == 0) continue;
                uint8_t* dst = chunk->ColumnData(c) + rowIdx * stride;
                uint8_t* src = chunk->ColumnData(c) + lastRow * stride;
                std::memcpy(dst, src, stride);
            }
        }

        --chunk->RowCount;

        if (chunk->RowCount == 0)
        {
            if (!wasFull)
                RemoveFromAvailable(chunk->Partition, chunkIdx);
            ReleaseChunk(chunkIdx);
        }
        else if (wasFull)
        {
            AvailableByPartition_[chunk->Partition.Value].push_back(chunkIdx);
        }

        return movedEntity;
    }

    template <typename T>
    void WriteComponent(uint32_t chunkIdx, uint32_t rowIdx, ComponentId id, const T& value)
    {
        assert(chunkIdx < Chunks.size());
        Chunk* chunk = Chunks[chunkIdx].get();
        const uint32_t col = chunk->FindColumn(id);
        assert(col != UINT32_MAX && "Component not found in archetype");
        assert(chunk->Columns[col].Stride == sizeof(T));
        T* ptr = reinterpret_cast<T*>(chunk->ColumnData(col)) + rowIdx;
        std::memcpy(ptr, &value, sizeof(T));
    }

    void CopySharedComponents(
        uint32_t dstChunkIdx, uint32_t dstRowIdx,
        const Archetype& srcArch, uint32_t srcChunkIdx, uint32_t srcRowIdx)
    {
        const Chunk* src = srcArch.Chunks[srcChunkIdx].get();
        Chunk*       dst = Chunks[dstChunkIdx].get();

        for (uint32_t dc = 0; dc < dst->ColumnCount; ++dc)
        {
            const ComponentId id     = dst->Columns[dc].Id;
            const size_t      stride = dst->Columns[dc].Stride;
            if (stride == 0) continue;

            const uint32_t sc = src->FindColumn(id);
            if (sc == UINT32_MAX) continue;

            assert(src->Columns[sc].Stride == stride);
            uint8_t*       dstPtr = dst->ColumnData(dc) + dstRowIdx * stride;
            const uint8_t* srcPtr = src->ColumnData(sc) + srcRowIdx * stride;
            std::memcpy(dstPtr, srcPtr, stride);
        }
    }

    size_t FreeChunkCount() const { return FreeChunks_.size(); }

private:
    uint32_t AllocChunkIndex(StoragePartitionId partition)
    {
        if (!FreeChunks_.empty())
        {
            const uint32_t index = FreeChunks_.back();
            FreeChunks_.pop_back();

            Chunk& recycled = *Chunks[index];
            assert(recycled.IsEmpty() && "a chunk on the free list holds rows");
            recycled.Data = Blocks->Acquire();
            recycled.Partition = partition;
            return index;
        }

        auto chunk = std::make_unique<Chunk>();
        chunk->Data               = Blocks->Acquire();
        chunk->RowCount           = 0;
        chunk->RowCapacity        = RowsPerChunk;
        chunk->Partition          = partition;
        chunk->Columns            = Columns.data();
        chunk->ColumnCount        = static_cast<uint32_t>(Columns.size());
        chunk->LastWrittenFrames.assign(Columns.size(), 0);
        chunk->EntityColumnOffset = EntityColumnOffset_;
        Chunks.push_back(std::move(chunk));
        return static_cast<uint32_t>(Chunks.size()) - 1;
    }

    void RemoveFromAvailable(StoragePartitionId partition, uint32_t chunkIdx)
    {
        const auto found = AvailableByPartition_.find(partition.Value);
        if (found == AvailableByPartition_.end())
            return;
        std::vector<uint32_t>& list = found->second;
        const auto pos = std::find(list.begin(), list.end(), chunkIdx);
        if (pos != list.end())
        {
            *pos = list.back();
            list.pop_back();
        }
        if (list.empty())
            AvailableByPartition_.erase(found);
    }

    // Keeps the header at its index: EntityLocations name chunks by index, so nothing is compacted.
    void ReleaseChunk(uint32_t chunkIdx)
    {
        Chunk& chunk = *Chunks[chunkIdx];
        Blocks->Release(chunk.Data);
        chunk.Data = nullptr;
        FreeChunks_.push_back(chunkIdx);
    }

    size_t EntityColumnOffset_ = 0;
    std::unordered_map<uint32_t, std::vector<uint32_t>> AvailableByPartition_;
    std::vector<uint32_t> FreeChunks_;
};
