#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

inline constexpr std::uint32_t kNoParticleBlock = 0xFFFFFFFFu;
// The rest age of a particle that has not come to rest.
inline constexpr float kParticleMoving = std::numeric_limits<float>::infinity();

// Every particle's state, a column per value. Index a block's particles from
// `ParticleBlockPool::First(block)`.
template <typename Float, typename Word, typename Byte>
struct ParticleColumnsOf
{
    Float* PositionX = nullptr;
    Float* PositionY = nullptr;
    Float* PositionZ = nullptr;
    Float* VelocityX = nullptr;
    Float* VelocityY = nullptr;
    Float* VelocityZ = nullptr;
    Float* Age = nullptr;
    Float* InverseLifetime = nullptr;
    // The age a colliding particle came to rest on a surface at, after which it
    // neither moves nor turns; kParticleMoving until then.
    Float* RestAge = nullptr;
    Word* Seed = nullptr;
    // Nonzero on a ribbon's first particle after its emitter jumped: nothing
    // joins it to the particle spawned before it.
    Byte* StartsStrip = nullptr;
};

using ParticleColumns = ParticleColumnsOf<float, std::uint32_t, std::uint8_t>;
using ParticleColumnsView = ParticleColumnsOf<const float, const std::uint32_t, const std::uint8_t>;

// Particle storage for every emitter, in equal blocks allocated up front. An
// emitter holds a chain of blocks whose links live here, so holding one
// allocates nothing; exhaustion refuses rather than grows. Owner-thread only.
class ParticleBlockPool
{
public:
    ParticleBlockPool(std::uint32_t blockSize, std::uint32_t blockCount);

    // kNoParticleBlock when every block is held.
    [[nodiscard]] std::uint32_t Acquire();
    void Release(std::uint32_t block);
    void ReleaseAll();

    [[nodiscard]] std::uint32_t BlockSize() const { return Size; }
    [[nodiscard]] std::uint32_t BlockCount() const { return static_cast<std::uint32_t>(Next.size()); }
    [[nodiscard]] std::uint32_t FreeBlocks() const { return static_cast<std::uint32_t>(Free.size()); }
    [[nodiscard]] std::uint32_t HeldBlocks() const { return BlockCount() - FreeBlocks(); }
    [[nodiscard]] std::uint32_t Capacity() const { return Size * BlockCount(); }
    [[nodiscard]] std::size_t MemoryBytes() const;

    [[nodiscard]] std::size_t First(std::uint32_t block) const { return static_cast<std::size_t>(block) * Size; }
    [[nodiscard]] std::uint32_t& NextOf(std::uint32_t block) { return Next[block]; }
    [[nodiscard]] std::uint32_t NextOf(std::uint32_t block) const { return Next[block]; }
    [[nodiscard]] std::uint32_t& PreviousOf(std::uint32_t block) { return Previous[block]; }

    [[nodiscard]] ParticleColumns Columns();
    [[nodiscard]] ParticleColumnsView Columns() const;

    // Copies every column of particle `from` over particle `to`.
    void Move(std::size_t from, std::size_t to);

private:
    std::uint32_t Size = 0;
    std::vector<float> PositionX, PositionY, PositionZ;
    std::vector<float> VelocityX, VelocityY, VelocityZ;
    std::vector<float> Age, InverseLifetime, RestAge;
    std::vector<std::uint32_t> Seed;
    std::vector<std::uint8_t> StartsStrip;
    std::vector<std::uint32_t> Next, Previous;
    std::vector<std::uint32_t> Free;
};
