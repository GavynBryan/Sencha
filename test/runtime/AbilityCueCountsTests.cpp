#include "../../engine/src/abilities/AbilityCueCounts.h"

#include <AllocationCounter.h>

#include <gtest/gtest.h>

#include <vector>

namespace
{
// A crowd's cues of one tick, no two alike: each differs from another in only one part.
std::vector<AbilityCueSource> Crowd()
{
    std::vector<AbilityCueSource> sources;
    for (std::uint32_t actor = 1; actor <= 40; ++actor)
        for (std::uint64_t activation : { 77u, 78u })
            for (std::uint16_t op : { 3u, 4u })
                for (std::uint32_t target = 0; target < 8; ++target)
                    sources.push_back({ .Actor = { actor, 1 }, .Activation = activation, .Target = { target, 1 }, .Op = op });
    // An entity that took the place of another.
    sources.push_back({ .Actor = { 1, 1 }, .Activation = 77, .Target = { 3, 2 }, .Op = 3 });
    return sources;
}
} // namespace

// Round the whole crowd three times, so that whoever gives a cue again does so after all the others.
TEST(AbilityCueCounts, EachSourceIsCountedAloneWhateverIsCountedBetween)
{
    const std::vector<AbilityCueSource> crowd = Crowd();
    AbilityCueCounts counts;
    for (int tick = 0; tick < 2; ++tick)
    {
        const std::size_t before = AllocationCount();
        for (int round = 0; round < 3; ++round)
            for (const AbilityCueSource& source : crowd)
                ASSERT_EQ(counts.CountOneMore(source), round);
        counts.Clear();
        EXPECT_TRUE(tick == 0 || AllocationCount() == before) << "it kept its memory";
    }
}

TEST(AbilityCueCounts, MoreThanAnOrdinalHoldsStayAtTheMost)
{
    AbilityCueCounts counts;
    for (int cue = 0; cue < 255; ++cue)
        EXPECT_EQ(counts.CountOneMore({}), cue);
    EXPECT_EQ(counts.CountOneMore({}), 255u);
    EXPECT_EQ(counts.CountOneMore({}), 255u);
}
