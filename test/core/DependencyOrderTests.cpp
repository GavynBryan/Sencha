#include <core/containers/DependencyOrder.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <vector>

TEST(DependencyOrder, EachNodeFollowsItsDependenciesAndTiesKeepTheirOrder)
{
    // 0 depends on 2; 1 and 3 depend on nothing.
    const std::vector<std::vector<std::size_t>> dependencies{ { 2 }, {}, {}, {} };
    const DependencyOrder order = OrderByDependencies(dependencies);
    EXPECT_EQ(order.Order, (std::vector<std::size_t>{ 1, 2, 0, 3 }));
    EXPECT_TRUE(order.Unordered.empty());
}

TEST(DependencyOrder, ACycleAndWhatWaitsBehindItAreLeftUnordered)
{
    // 0 and 1 depend on each other, 2 waits on 1, 3 depends on nothing.
    const std::vector<std::vector<std::size_t>> dependencies{ { 1 }, { 0 }, { 1 }, {} };
    const DependencyOrder order = OrderByDependencies(dependencies);
    EXPECT_EQ(order.Order, (std::vector<std::size_t>{ 3 }));
    EXPECT_EQ(order.Unordered, (std::vector<std::size_t>{ 0, 1, 2 }));
}

TEST(DependencyOrder, AnIndexPastTheEndNamesNothing)
{
    const std::vector<std::vector<std::size_t>> dependencies{ { 7 }, { static_cast<std::size_t>(-1) } };
    EXPECT_EQ(OrderByDependencies(dependencies).Order, (std::vector<std::size_t>{ 0, 1 }));
}
