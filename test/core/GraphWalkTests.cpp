#include <core/containers/GraphWalk.h>

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <vector>

namespace
{
using Nodes = std::vector<std::size_t>;
}

TEST(GraphWalk, ReachesWhatAnyStartLeadsTo)
{
    // 0 to 1 and back; 2 to 3; nothing leads to 4.
    const std::vector<Nodes> next{ { 1 }, { 0 }, { 3 }, {}, { 0 } };
    EXPECT_EQ(ReachableFrom(std::array<std::size_t, 1>{ 0 }, next), (std::vector<bool>{ true, true, false, false, false }));
    EXPECT_EQ(ReachableFrom(std::array<std::size_t, 2>{ 0, 2 }, next), (std::vector<bool>{ true, true, true, true, false }));
    EXPECT_EQ(ReachableFrom({}, next), std::vector<bool>(5, false));
}

TEST(GraphWalk, NamesOnlyTheNodesOfTheLoopInTheOrderTheyLead)
{
    // 0 leads into the loop 1, 3, 2 and is not on it; 4 leads out.
    const std::vector<Nodes> next{ { 1 }, { 4, 3 }, { 1 }, { 2 }, {} };
    EXPECT_EQ(FindLoop(next), (Nodes{ 1, 3, 2 }));
}

TEST(GraphWalk, ANodeLeadingToItselfIsALoop)
{
    EXPECT_EQ(FindLoop(std::vector<Nodes>{ {}, { 1 } }), (Nodes{ 1 }));
}

TEST(GraphWalk, TwoWaysToOneNodeAreNotALoop)
{
    EXPECT_TRUE(FindLoop(std::vector<Nodes>{ { 1, 2 }, { 3 }, { 3 }, {} }).empty());
}

TEST(GraphWalk, AnIndexPastTheEndNamesNothing)
{
    const std::vector<Nodes> next{ { 7 } };
    EXPECT_EQ(ReachableFrom(std::array<std::size_t, 2>{ 0, 9 }, next), (std::vector<bool>{ true }));
    EXPECT_TRUE(FindLoop(next).empty());
}
