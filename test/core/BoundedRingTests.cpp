#include <core/containers/BoundedRing.h>

#include <gtest/gtest.h>

#include <memory>
#include <vector>

namespace
{
// Three pushed after `turns` have been through it, so the oldest is anywhere in the storage.
BoundedRing<int> RingTurned(int turns)
{
    BoundedRing<int> ring(4);
    for (int i = 0; i < turns; ++i)
    {
        ring.Push(-1);
        ring.PopOldest();
    }
    for (const int value : { 1, 2, 3 })
        ring.Push(value);
    return ring;
}
} // namespace

TEST(BoundedRing, KeepsTheNewestAndCountsWhatItOverwrote)
{
    BoundedRing<int> ring(3);
    for (int value = 0; value < 5; ++value)
        ring.Push(value);
    EXPECT_EQ(ring.Snapshot(), (std::vector{ 2, 3, 4 }));
    EXPECT_EQ(ring.DroppedCount(), 2u);
    EXPECT_TRUE(ring.IsFull());
}

TEST(BoundedRing, GivesThemBackOldestFirst)
{
    for (int turns = 0; turns < 5; ++turns)
    {
        BoundedRing<int> ring = RingTurned(turns);
        EXPECT_EQ(ring.Oldest(), 1);
        ring.PopOldest();
        ring.Push(4);
        EXPECT_EQ(ring.Snapshot(), (std::vector{ 2, 3, 4 })) << turns;
        EXPECT_EQ(ring.DroppedCount(), 0u);
    }
}

TEST(BoundedRing, ErasesAnyOfThemAndKeepsTheRestInOrder)
{
    for (int turns = 0; turns < 5; ++turns)
        for (int gone = 0; gone < 8; ++gone)
        {
            BoundedRing<int> ring = RingTurned(turns);
            std::vector<int> expected;
            for (int value = 1; value <= 3; ++value)
                if ((gone & (1 << (value - 1))) == 0)
                    expected.push_back(value);
            EXPECT_EQ(ring.EraseIf([&](int value) { return (gone & (1 << (value - 1))) != 0; }), 3 - expected.size());
            ring.Push(9);
            expected.push_back(9);
            EXPECT_EQ(ring.Snapshot(), expected) << turns << " " << gone;
        }
}

TEST(BoundedRing, LetsGoOfWhatIsTakenOut)
{
    const auto shared = std::make_shared<int>(0);
    BoundedRing<std::shared_ptr<int>> ring(3);
    ring.Push(shared);
    ring.Push(shared);
    ring.Push(shared);
    ring.PopOldest();
    EXPECT_EQ(shared.use_count(), 3);
    (void)ring.EraseIf([](const std::shared_ptr<int>&) { return true; });
    EXPECT_EQ(shared.use_count(), 1);
    EXPECT_TRUE(ring.IsEmpty());
}
