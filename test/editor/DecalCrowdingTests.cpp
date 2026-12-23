// Which decals Kyusu warns lie over too many others: more, at one place, than the layers whose cost is measured.

#include "WorkspaceFixture.h"

#include "document/DecalComponent.h"
#include "document/DecalCrowding.h"
#include "workspace/DecalCrowdingProblems.h"

#include <gtest/gtest.h>

#include <numbers>
#include <vector>

namespace
{
DecalPlacement At(std::uint32_t entity, Vec3d center, Vec3d size = { 1, 1, 0.25f }, std::int32_t order = 0)
{
    return { .Entity = { entity, 1 }, .Material = {}, .Box = { .Center = center, .Size = size }, .Order = order,
             .OnlyOnMesh = {} };
}

std::vector<EntityIndex> CrowdedAmong(const std::vector<DecalPlacement>& decals)
{
    std::vector<EntityIndex> entities;
    for (const CrowdedDecal& decal : CrowdedDecalsOf(decals))
        entities.push_back(decal.Entity.Index);
    return entities;
}
}

TEST(DecalCrowding, OneOverThreeOthersIsWithinWhatIsMeasuredAndOneOverFourIsNot)
{
    std::vector<DecalPlacement> pile;
    for (std::uint32_t i = 0; i < kMostDecalsUnderOne + 1; ++i)
        pile.push_back(At(i, { 0.1f * static_cast<float>(i), 0, 0 }));
    EXPECT_TRUE(CrowdedAmong(pile).empty());
    pile.push_back(At(9, {}));
    EXPECT_EQ(CrowdedAmong(pile), std::vector<EntityIndex>{ 9 });
    EXPECT_EQ(CrowdedDecalsOf(pile)[0].Under, kMostDecalsUnderOne + 1);

    pile.back().Order = -1;
    EXPECT_EQ(CrowdedAmong(pile), std::vector<EntityIndex>{ kMostDecalsUnderOne }) << "another is on top now";
}

TEST(DecalCrowding, ManySmallOnesSideBySideUnderOneAreNoPile)
{
    std::vector<DecalPlacement> decals;
    for (std::uint32_t i = 0; i < 16; ++i)
        decals.push_back(At(i, { static_cast<float>(i % 4), static_cast<float>(i / 4), 0 }, { 0.9f, 0.9f, 0.25f }));
    decals.push_back(At(20, { 1.5f, 1.5f, 0 }, { 4, 4, 0.25f }));
    EXPECT_TRUE(CrowdedAmong(decals).empty());
}

TEST(DecalCrowding, ThoseOnTheOtherSideOfAThinWallDoNotCount)
{
    std::vector<DecalPlacement> decals;
    for (std::uint32_t i = 0; i < 8; ++i)
    {
        decals.push_back(At(i, {}));
        if (i % 2 == 0)
            decals.back().Box.Rotation = Quatf::FromAxisAngle(Vec3d::Up(), std::numbers::pi_v<float>);
    }
    EXPECT_TRUE(CrowdedAmong(decals).empty());
}

class DecalCrowdingProblemsTest : public WorkspaceTest
{
};

TEST_F(DecalCrowdingProblemsTest, TheProblemListNamesItUntilThePileIsThinner)
{
    std::vector<EntityId> pile;
    for (std::size_t i = 0; i < kMostDecalsUnderOne + 2; ++i)
    {
        pile.push_back(Scene().CreateEntity(Transform3f::Identity(), "Stain"));
        Scene().GetRegistry().Components.AddComponent(pile.back(), Decal{});
    }
    Scene().RefreshDerivedTransforms();
    DecalCrowdingProblems check;
    const std::vector<Problem> problems = check.Problems(Workspace.ActiveDocument(), {});
    ASSERT_EQ(problems.size(), 1u);
    EXPECT_EQ(problems[0].Severity, ProblemSeverity::Warning);
    EXPECT_NE(problems[0].Message.find("lies over 4 other decals"), std::string::npos) << problems[0].Message;
    EXPECT_FALSE(problems[0].Location.empty());
    Scene().SetEntityVisible(pile[0], false);
    EXPECT_TRUE(check.Problems(Workspace.ActiveDocument(), {}).empty());
}
