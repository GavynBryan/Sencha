#include <strike/ShotSeeds.h>

#include <ecs/World.h>

std::uint64_t NextShotSeed(World& world, EntityId instigator, std::uint64_t tick)
{
    ShotSeeds* seeds = world.TryGetResource<ShotSeeds>();
    if (seeds == nullptr)
        seeds = &world.AddResource<ShotSeeds>();
    if (tick != seeds->Tick)
    {
        seeds->Tick = tick;
        seeds->ThisTick.clear();
    }
    const std::uint32_t ordinal = seeds->ThisTick[instigator]++;
    std::uint64_t seed = (static_cast<std::uint64_t>(instigator.Index) << 32) | instigator.Generation;
    for (const std::uint64_t part : { tick, static_cast<std::uint64_t>(ordinal) })
    {
        seed ^= part + 0x9E3779B97F4A7C15ull + (seed << 6) + (seed >> 2);
        seed = (seed ^ (seed >> 30)) * 0xBF58476D1CE4E5B9ull;
        seed = (seed ^ (seed >> 27)) * 0x94D049BB133111EBull;
        seed ^= seed >> 31;
    }
    return seed;
}
