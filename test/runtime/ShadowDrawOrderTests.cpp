#include <render/ShadowDrawOrder.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <vector>

namespace
{
    ShadowCasterItem Caster(bool clipped, std::uint32_t meshIndex = 1)
    {
        ShadowCasterItem item{};
        item.Mesh = StaticMeshHandle{ meshIndex, 1 };
        if (clipped)
            item.ClipPlane = Plane::FromNormalAndPoint(Vec3d{ 0.0f, 0.0f, 1.0f }, Vec3d::Zero());
        return item;
    }
}

TEST(ShadowDrawOrder, AClippedCasterNeverSharesADrawWithAnUnclippedOne)
{
    EXPECT_TRUE(SameShadowDraw(Caster(false), Caster(false)));
    EXPECT_TRUE(SameShadowDraw(Caster(true), Caster(true)));
    EXPECT_FALSE(SameShadowDraw(Caster(true), Caster(false)));
    EXPECT_FALSE(SameShadowDraw(Caster(false), Caster(true)));
}

TEST(ShadowDrawOrder, ClippedCastersWithDifferentPlanesShareADraw)
{
    ShadowCasterItem other = Caster(true);
    other.ClipPlane = Plane::FromNormalAndPoint(Vec3d{ 1.0f, 0.0f, 0.0f }, Vec3d{ 4.0f, 0.0f, 0.0f });
    EXPECT_TRUE(SameShadowDraw(Caster(true), other));
}

TEST(ShadowDrawOrder, SortingGroupsEveryDrawIntoOneRun)
{
    std::vector<ShadowCasterItem> items{ Caster(true, 1), Caster(false, 1), Caster(true, 2), Caster(false, 1),
                                         Caster(true, 1), Caster(false, 2) };
    std::ranges::sort(items, ShadowDrawOrderLess);

    std::size_t draws = 0;
    for (std::size_t first = 0; first < items.size();)
    {
        std::size_t last = first + 1;
        while (last < items.size() && SameShadowDraw(items[first], items[last]))
            ++last;
        ++draws;
        first = last;
    }
    EXPECT_EQ(draws, 4u);
    EXPECT_FALSE(items.front().ClipPlane.has_value());
    EXPECT_TRUE(items.back().ClipPlane.has_value());
}
