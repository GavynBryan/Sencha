#include <particles/ParticleBlockPool.h>

#include <algorithm>
#include <cassert>

ParticleBlockPool::ParticleBlockPool(std::uint32_t blockSize, std::uint32_t blockCount)
    : Size(std::max<std::uint32_t>(blockSize, 1))
{
    const std::size_t capacity = static_cast<std::size_t>(Size) * blockCount;
    for (std::vector<float>* column :
         { &PositionX, &PositionY, &PositionZ, &VelocityX, &VelocityY, &VelocityZ, &Age, &InverseLifetime })
        column->assign(capacity, 0.0f);
    RestAge.assign(capacity, kParticleMoving);
    Seed.assign(capacity, 0);
    StartsStrip.assign(capacity, 0);
    Next.assign(blockCount, kNoParticleBlock);
    Previous.assign(blockCount, kNoParticleBlock);
    ReleaseAll();
}

std::uint32_t ParticleBlockPool::Acquire()
{
    if (Free.empty())
        return kNoParticleBlock;
    const std::uint32_t block = Free.back();
    Free.pop_back();
    Next[block] = kNoParticleBlock;
    Previous[block] = kNoParticleBlock;
    return block;
}

void ParticleBlockPool::Release(std::uint32_t block)
{
    assert(block < Next.size() && Free.size() < Next.size());
    Free.push_back(block);
}

void ParticleBlockPool::ReleaseAll()
{
    Free.clear();
    Free.reserve(Next.size());
    for (std::uint32_t block = BlockCount(); block > 0; --block)
        Free.push_back(block - 1);
}

std::size_t ParticleBlockPool::MemoryBytes() const
{
    const std::size_t perParticle = 9 * sizeof(float) + sizeof(std::uint32_t) + sizeof(std::uint8_t);
    const std::size_t perBlock = 3 * sizeof(std::uint32_t);
    return static_cast<std::size_t>(Capacity()) * perParticle + Next.size() * perBlock;
}

ParticleColumns ParticleBlockPool::Columns()
{
    return { PositionX.data(), PositionY.data(), PositionZ.data(), VelocityX.data(), VelocityY.data(),
             VelocityZ.data(), Age.data(),       InverseLifetime.data(), RestAge.data(), Seed.data(),
             StartsStrip.data() };
}

ParticleColumnsView ParticleBlockPool::Columns() const
{
    return { PositionX.data(), PositionY.data(), PositionZ.data(), VelocityX.data(), VelocityY.data(),
             VelocityZ.data(), Age.data(),       InverseLifetime.data(), RestAge.data(), Seed.data(),
             StartsStrip.data() };
}

void ParticleBlockPool::Move(std::size_t from, std::size_t to)
{
    PositionX[to] = PositionX[from];
    PositionY[to] = PositionY[from];
    PositionZ[to] = PositionZ[from];
    VelocityX[to] = VelocityX[from];
    VelocityY[to] = VelocityY[from];
    VelocityZ[to] = VelocityZ[from];
    Age[to] = Age[from];
    InverseLifetime[to] = InverseLifetime[from];
    RestAge[to] = RestAge[from];
    Seed[to] = Seed[from];
    StartsStrip[to] = StartsStrip[from];
}
