#include <ecs/ChunkBlockPool.h>

#include <ecs/Chunk.h>

#include <algorithm>
#include <cassert>
#include <cstring>
#include <new>

namespace
{
constexpr std::align_val_t kBlockAlignment{ kChunkBlockAlignment };

std::uint8_t* NewBlock()
{
    return static_cast<std::uint8_t*>(::operator new(ChunkSizeBytes, kBlockAlignment));
}

void DeleteBlock(std::uint8_t* block) noexcept
{
    ::operator delete(block, ChunkSizeBytes, kBlockAlignment);
}
}

ChunkBlockPool::~ChunkBlockPool()
{
    assert(Counts.InUse == 0 && "a chunk outlived the pool its block came from");
    for (std::uint8_t* block : Retained)
        DeleteBlock(block);
}

std::uint8_t* ChunkBlockPool::Acquire()
{
    std::uint8_t* block = nullptr;
    {
        const std::lock_guard guard(Lock);
        if (!Retained.empty())
        {
            block = Retained.back();
            Retained.pop_back();
            Counts.Retained = Retained.size();
            ++Counts.FromRetained;
            ++Counts.InUse;
            Counts.PeakInUse = std::max(Counts.PeakInUse, Counts.InUse);
        }
    }
    if (block == nullptr)
    {
        block = NewBlock();
        const std::lock_guard guard(Lock);
        ++Counts.FromAllocator;
        ++Counts.InUse;
        Counts.PeakInUse = std::max(Counts.PeakInUse, Counts.InUse);
    }
#ifndef NDEBUG
    std::memset(block, 0xCD, ChunkSizeBytes);
#endif
    return block;
}

void ChunkBlockPool::Release(std::uint8_t* block) noexcept
{
    assert(block != nullptr);
#ifndef NDEBUG
    std::memset(block, 0xDD, ChunkSizeBytes);
#endif
    std::uint8_t* toDelete[2] = { nullptr, nullptr };
    std::size_t deleteCount = 0;
    {
        const std::lock_guard guard(Lock);
        assert(Counts.InUse > 0);
        --Counts.InUse;
        const std::size_t limit = kRetention.Limit(Counts.InUse);
        if (Retained.size() < limit)
        {
            try
            {
                Retained.push_back(block);
            }
            catch (...)
            {
                toDelete[deleteCount++] = block;
                ++Counts.ToAllocator;
            }
        }
        else
        {
            toDelete[deleteCount++] = block;
            ++Counts.ToAllocator;
            if (Retained.size() > limit)
            {
                toDelete[deleteCount++] = Retained.back();
                Retained.pop_back();
                ++Counts.ToAllocator;
            }
        }
        Counts.Retained = Retained.size();
    }
    for (std::size_t i = 0; i < deleteCount; ++i)
        DeleteBlock(toDelete[i]);
}

ChunkBlockPool::Counters ChunkBlockPool::Stats() const
{
    const std::lock_guard guard(Lock);
    return Counts;
}
