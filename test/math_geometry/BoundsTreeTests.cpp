// A walk of the tree finds what looking at every item would, and does not look at every item to do it.

#include "../support/RandomTriangles.h"

#include <math/geometry/3d/AabbDistance.h>
#include <math/spatial/BoundsTree.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <vector>

namespace
{
// Around the sizes at which a leaf becomes two, and one of many levels.
constexpr std::size_t kCounts[] = { 0, 1, 4, 5, 9, 2000 };

std::vector<BoundsTreeItem> ItemsOf(const std::vector<Triangle3d>& triangles)
{
    std::vector<BoundsTreeItem> items;
    for (const Triangle3d& triangle : triangles)
        items.push_back({ .Bounds = BoundsOf(triangle), .Centre = CentroidOf(triangle) });
    return items;
}

std::vector<std::uint32_t> Meeting(const std::vector<BoundsTreeItem>& items, const Aabb3d& bounds)
{
    std::vector<std::uint32_t> meeting;
    for (std::uint32_t item = 0; item < items.size(); ++item)
        if (items[item].Bounds.Intersects(bounds))
            meeting.push_back(item);
    return meeting;
}
}

TEST(BoundsTree, AWalkOfABoxOffersEveryItemThatMeetsItOnce)
{
    RandomTriangles random;
    for (const std::size_t count : kCounts)
    {
        const std::vector<BoundsTreeItem> items = ItemsOf(random.Make(count, 20.0f));
        BoundsTree tree;
        tree.Build(items);
        std::size_t foundInAll = 0;
        for (int question = 0; question < 200; ++question)
        {
            const Vec3d corner = random.Within(20.0f);
            Aabb3d box(corner, corner);
            box.ExpandToInclude(corner + random.Within(6.0f));

            std::vector<std::uint32_t> offered;
            tree.VisitMeeting(box, [&](std::uint32_t item) { offered.push_back(item); });
            std::ranges::sort(offered);
            EXPECT_EQ(std::ranges::adjacent_find(offered), offered.end());
            std::erase_if(offered, [&](std::uint32_t item) { return !items[item].Bounds.Intersects(box); });
            EXPECT_EQ(offered, Meeting(items, box));
            foundInAll += offered.size();
        }
        EXPECT_TRUE(foundInAll > 0 || count < 100) << count;
    }
}

TEST(BoundsTree, ASmallBoxIsOfferedFewOfManyItems)
{
    RandomTriangles random;
    const std::vector<BoundsTreeItem> items = ItemsOf(random.Make(2000, 20.0f));
    BoundsTree tree;
    tree.Build(items);
    std::size_t offered = 0;
    for (int question = 0; question < 100; ++question)
    {
        const Vec3d corner = random.Within(20.0f);
        tree.VisitMeeting(Aabb3d(corner, corner + Vec3d(0.1f, 0.1f, 0.1f)), [&](std::uint32_t) { ++offered; });
    }
    EXPECT_LT(offered / 100, 40u);
}

TEST(BoundsTree, AWalkThatShrinksItsReachStillMeetsTheNearest)
{
    RandomTriangles random;
    for (const std::size_t count : kCounts)
    {
        const std::vector<BoundsTreeItem> items = ItemsOf(random.Make(count, 20.0f));
        BoundsTree tree;
        tree.Build(items);
        for (int question = 0; question < 200; ++question)
        {
            const Vec3d point = random.Within(25.0f);
            float expected = 30.0f;
            for (const BoundsTreeItem& item : items)
                expected = std::min(expected, DistanceToBounds(point, item.Bounds));

            float nearest = 30.0f;
            std::size_t offered = 0;
            tree.VisitNear(point, [&] { return nearest; }, [&](std::uint32_t item) {
                nearest = std::min(nearest, DistanceToBounds(point, items[item].Bounds));
                ++offered;
            });
            EXPECT_EQ(nearest, expected);
            EXPECT_TRUE(count < 100 || offered < count / 4) << offered;
        }
    }
}

TEST(BoundsTree, AWalkAlongALineOffersWhatItMeetsAndEndsWhenToldTo)
{
    RandomTriangles random;
    const std::vector<Triangle3d> triangles = random.Make(2000, 20.0f);
    const std::vector<BoundsTreeItem> items = ItemsOf(triangles);
    BoundsTree tree;
    tree.Build(items);
    for (int question = 0; question < 200; ++question)
    {
        if (AreaNormalOf(triangles[static_cast<std::size_t>(question)]).Magnitude() == 0.0f)
            continue; // rounding decides whether a line meets a box that is itself a line or a point

        // Through the middle of an item, sometimes along an axis.
        const Vec3d target = items[static_cast<std::size_t>(question)].Bounds.Center();
        const Vec3d direction = question % 3 == 0 ? Vec3d(0.0f, 0.0f, 8.0f) : random.Within(8.0f);
        std::vector<std::uint32_t> offered;
        tree.VisitAlong(target - direction, direction, 0.0, [] { return 1.001; },
                        [&](std::uint32_t item) { offered.push_back(item); return true; });
        EXPECT_NE(std::ranges::find(offered, static_cast<std::uint32_t>(question)), offered.end());

        std::size_t before = 0;
        tree.VisitAlong(target - direction, direction, 0.0, [] { return 1.001; },
                        [&](std::uint32_t) { ++before; return before < 2; });
        EXPECT_EQ(before, std::min<std::size_t>(offered.size(), 2));
    }
}
