// Which decals Kyusu warns lie over too many others: more, at one place, than the layers whose cost is measured.

#include "WorkspaceFixture.h"

#include "document/DecalComponent.h"
#include "document/DecalCrowding.h"
#include "workspace/DecalCrowdingProblems.h"

#include <render/MaterialCache.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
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

TEST(DecalCrowding, ShallowOnesCountUnderADeepOneCentredOffTheSurface)
{
    std::vector<DecalPlacement> decals;
    for (std::uint32_t i = 0; i < kMostDecalsUnderOne + 1; ++i)
        decals.push_back(At(i, {}, { 1, 1, 0.1f }));
    decals.push_back(At(20, { 0, 0, 0.4f }, { 1, 1, 1 }));
    EXPECT_EQ(CrowdedAmong(decals), std::vector<EntityIndex>{ 20 });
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

TEST(DecalCrowding, ThoseHungFromTwoMeshesDoNotCount)
{
    std::vector<DecalPlacement> decals;
    for (std::uint32_t i = 0; i < 2 * (kMostDecalsUnderOne + 1); ++i)
    {
        decals.push_back(At(i, {}));
        decals.back().OnlyOnMesh = { 100 + i % 2, 1 };
    }
    EXPECT_TRUE(CrowdedAmong(decals).empty());
    decals.push_back(At(20, {}));
    EXPECT_EQ(CrowdedAmong(decals), std::vector<EntityIndex>{ 20 }) << "one hung from neither lies over all of them";
}

class DecalCrowdingProblemsTest : public WorkspaceTest
{
protected:
    MaterialHandle Registered(MaterialAlphaMode alphaMode, const char* name)
    {
        ::Material material;
        material.AlphaMode = alphaMode;
        return Materials.Register(name, material);
    }

    EntityId Stain(MaterialHandle material)
    {
        const EntityId stain = Scene().CreateEntity(Transform3f::Identity(), "Stain");
        Scene().GetRegistry().Components.AddComponent(stain, Decal{ .Material = material });
        Scene().RefreshDerivedTransforms();
        return stain;
    }

    MaterialCache Materials;
};

TEST_F(DecalCrowdingProblemsTest, TheProblemListNamesItUntilThePileIsThinner)
{
    std::vector<EntityId> pile;
    const MaterialHandle stain = Registered(MaterialAlphaMode::Decal, "stain");
    for (std::size_t i = 0; i < kMostDecalsUnderOne + 2; ++i)
        pile.push_back(Stain(stain));
    DecalCrowdingProblems check;
    const std::vector<Problem> problems = check.Problems(Workspace.ActiveDocument(), {}, Materials);
    ASSERT_EQ(problems.size(), 1u);
    EXPECT_EQ(problems[0].Severity, ProblemSeverity::Warning);
    EXPECT_NE(problems[0].Message.find("lies over 4 other decals"), std::string::npos) << problems[0].Message;
    EXPECT_FALSE(problems[0].Location.empty());
    Scene().SetEntityVisible(pile[0], false);
    EXPECT_TRUE(check.Problems(Workspace.ActiveDocument(), {}, Materials).empty());
}

TEST_F(DecalCrowdingProblemsTest, ADecalThatIsNotDrawnIsNoPartOfAPile)
{
    const MaterialHandle stain = Registered(MaterialAlphaMode::Decal, "stain");
    for (std::size_t i = 0; i < kMostDecalsUnderOne + 1; ++i)
        (void)Stain(stain);
    (void)Stain({});
    (void)Stain(Registered(MaterialAlphaMode::Opaque, "plain"));
    DecalCrowdingProblems check;
    EXPECT_TRUE(check.Problems(Workspace.ActiveDocument(), {}, Materials).empty());
}

TEST(DecalOrderAbove, OneOverTheHighestItOverlapsAndZeroOverNone)
{
    const DecalPlacement added = At(9, {});
    EXPECT_EQ(OrderAbove(added, {}), 0);
    std::vector<DecalPlacement> others{ At(0, { 5, 0, 0 }, { 1, 1, 0.25f }, 40) };
    EXPECT_EQ(OrderAbove(added, others), 0) << "that one is beside it";
    others.push_back(At(1, { 0.5f, 0, 0 }, { 1, 1, 0.25f }, -3));
    EXPECT_EQ(OrderAbove(added, others), -2);
    others.push_back(At(2, { 0, 0.5f, 0 }, { 1, 1, 0.25f }, 7));
    EXPECT_EQ(OrderAbove(added, others), 8);
    others.push_back(At(3, {}, { 1, 1, 0.25f }, std::numeric_limits<std::int32_t>::max()));
    EXPECT_EQ(OrderAbove(added, others), std::numeric_limits<std::int32_t>::max());
}

TEST(DecalOrderAbove, ATinyOneUnderAWideOneIsOverlapped)
{
    const DecalPlacement speck = At(0, { 0.03f, 0.03f, 0 }, { 0.02f, 0.02f, 0.25f }, 4);
    EXPECT_EQ(OrderAbove(At(9, {}, { 8, 8, 0.25f }), { &speck, 1 }), 5);
}

TEST(DecalOrderAbove, OnesOnTheOtherSideOfAThinWallOrHungFromAnotherMeshDoNotCount)
{
    DecalPlacement behind = At(0, {}, { 1, 1, 0.25f }, 4);
    behind.Box.Rotation = Quatf::FromAxisAngle(Vec3d::Up(), std::numbers::pi_v<float>);
    EXPECT_EQ(OrderAbove(At(9, {}), { &behind, 1 }), 0);

    DecalPlacement onOneMesh = At(0, {}, { 1, 1, 0.25f }, 4);
    DecalPlacement onAnother = At(9, {});
    onOneMesh.OnlyOnMesh = { 100, 1 };
    onAnother.OnlyOnMesh = { 101, 1 };
    EXPECT_EQ(OrderAbove(onAnother, { &onOneMesh, 1 }), 0);
}
