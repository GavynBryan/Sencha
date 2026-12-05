#pragma once

#include <core/containers/SpareRetention.h>

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

// Thread-safe pool of 16 KB 64-byte-aligned chunk blocks shared across archetypes and Worlds.
class ChunkBlockPool
{
public:
    static constexpr SpareRetention kRetention{};

    struct Counters
    {
        std::size_t InUse = 0;
        std::size_t Retained = 0;
        std::size_t PeakInUse = 0;
        std::uint64_t FromAllocator = 0;
        std::uint64_t FromRetained = 0;
        std::uint64_t ToAllocator = 0;
    };

    ChunkBlockPool() = default;
    ~ChunkBlockPool();

    ChunkBlockPool(const ChunkBlockPool&) = delete;
    ChunkBlockPool& operator=(const ChunkBlockPool&) = delete;

    [[nodiscard]] std::uint8_t* Acquire();
    void Release(std::uint8_t* block) noexcept;

    [[nodiscard]] Counters Stats() const;

private:
    mutable std::mutex Lock;
    std::vector<std::uint8_t*> Retained;
    Counters Counts;
};
