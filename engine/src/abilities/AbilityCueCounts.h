#pragma once

#include <ecs/EntityId.h>

#include <cstddef>
#include <cstdint>
#include <vector>

// One op of one activation, at one target.
struct AbilityCueSource
{
    EntityId Actor;
    std::uint64_t Activation = 0;
    EntityId Target;
    std::uint16_t Op = 0;

    friend bool operator==(const AbilityCueSource&, const AbilityCueSource&) = default;
};

// How many cues each source has given this tick. Counting one takes as long however many there are. Keeps its memory
// from tick to tick.
class AbilityCueCounts
{
public:
    // How many `source` had given before this one, 255 at most.
    [[nodiscard]] std::uint8_t CountOneMore(const AbilityCueSource& source);
    void Clear();

private:
    static constexpr std::uint32_t kNone = 0xFFFFFFFF;

    struct Counted
    {
        AbilityCueSource Source;
        std::uint8_t Count = 0;
        std::uint32_t NextInBucket = kNone;
    };

    [[nodiscard]] std::uint32_t& BucketOf(const AbilityCueSource& source);
    void Grow();

    std::vector<Counted> Sources;
    // The first of Sources in each, a power of two of them and never fewer than there are sources.
    std::vector<std::uint32_t> Buckets;
};
