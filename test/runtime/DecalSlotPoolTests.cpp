// A slot of the marks' buffers is written again only once the frames that drew from it have finished, and there are
// as many as it takes for a new piece never to wait for one.

#include <render/decal_marks/DecalSlotPool.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <deque>
#include <set>

namespace
{
// The clock as extraction reads it: `begun` frames begun, the slot of the next one waited for.
GpuFrameRetirement ClockAt(std::uint64_t begun, std::uint32_t framesInFlight)
{
    return { .Current = begun, .RetiredThrough = begun + 2 > framesInFlight ? begun + 2 - framesInFlight : 0 };
}
} // namespace

TEST(DecalSlotPool, HandsOutEachSlotOnce)
{
    DecalSlotPool pool(5);
    std::set<std::uint32_t> taken;
    while (pool.FreeCount() > 0)
        taken.insert(pool.Take());
    EXPECT_EQ(taken, (std::set<std::uint32_t>{ 0, 1, 2, 3, 4 }));
}

TEST(DecalSlotPool, ASlotGivenUpComesBackWhenNoFrameUnderWayDrawsFromIt)
{
    for (const std::uint32_t framesInFlight : { 1u, 2u, 4u })
    {
        DecalSlotPool pool(1);
        const std::uint32_t slot = pool.Take();
        constexpr std::uint64_t begun = 10;
        pool.GiveUp(slot, ClockAt(begun, framesInFlight));
        for (std::uint64_t later = 1; later < framesInFlight; ++later)
        {
            EXPECT_EQ(pool.FreeCount(), 0u) << framesInFlight << " in flight, " << later - 1 << " later";
            pool.Reclaim(ClockAt(begun + later, framesInFlight));
        }
        pool.Reclaim(ClockAt(begun + framesInFlight - 1, framesInFlight));
        EXPECT_EQ(pool.FreeCount(), 1u) << framesInFlight << " in flight";
    }
}

TEST(DecalSlotPool, ThereAreEnoughForEveryFrameToReplaceItsWholeShare)
{
    constexpr std::uint32_t living = 12;
    constexpr std::uint32_t share = 5;
    for (const std::uint32_t framesInFlight : { 1u, 2u, 4u })
    {
        DecalSlotPool pool(DecalSlotsFor(living, share, framesInFlight));
        std::deque<std::uint32_t> held;
        for (std::uint32_t slot = 0; slot < living; ++slot)
            held.push_back(pool.Take());
        for (std::uint64_t begun = 0; begun < 50; ++begun)
        {
            const GpuFrameRetirement clock = ClockAt(begun, framesInFlight);
            pool.Reclaim(clock);
            ASSERT_GE(pool.FreeCount(), share) << framesInFlight << " in flight, frame " << begun;
            for (std::uint32_t replaced = 0; replaced < share; ++replaced)
            {
                pool.GiveUp(held.front(), clock);
                held.pop_front();
                held.push_back(pool.Take());
            }
        }
    }
}

TEST(DecalSlotPool, NothingComesBackWhileNoFrameBegins)
{
    DecalSlotPool pool(4);
    const GpuFrameRetirement stopped = ClockAt(10, 2);
    for (std::uint32_t expected = 4; expected > 0; --expected)
    {
        pool.Reclaim(stopped);
        ASSERT_EQ(pool.FreeCount(), expected);
        pool.GiveUp(pool.Take(), stopped);
    }
    pool.Reclaim(stopped);
    EXPECT_EQ(pool.FreeCount(), 0u);
    pool.Reclaim(ClockAt(11, 2));
    EXPECT_EQ(pool.FreeCount(), 4u);
}
