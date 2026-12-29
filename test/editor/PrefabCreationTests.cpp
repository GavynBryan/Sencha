#include "authoring/PrefabCreation.h"
#include "properties/PropertyTree.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <string>

// What the "New Prefab" card asks for, before any file is made.
namespace
{
const std::string kGuard = "asset://prefabs/guard.sscene";
constexpr std::uint64_t kLevel = 7;
const std::string kBrain = "asset://data/combat/guard.sdata";
const std::string kFeet = "asset://data/combat/feet.sdata";

struct PrefabCreationTest : ::testing::Test
{
    PrefabCreationTest() { Card.Begin(kGuard, AssetId{ 0xa1 }, { { kBrain, AssetId{ 0xb2 }, true }, { kFeet, AssetId{ 0xc3 } } }, kLevel); }

    std::optional<PrefabOrder> Made;
    std::string Refusal;
    PrefabCreation Card{ [this](const PrefabOrder& order, std::string& error) {
        Made = order;
        error = Refusal;
        return Refusal.empty();
    } };
};
} // namespace

TEST_F(PrefabCreationTest, WhatComesAlongTakesThePrefabsNameInItsOwnFolder)
{
    ASSERT_EQ(Card.CommitEdit("path", "prefabs/bosses/archer"), PropertyEditResult::Applied);
    ASSERT_EQ(Card.Act("create", "create", {}), PropertyEditResult::Applied);
    ASSERT_TRUE(Made.has_value());
    EXPECT_FALSE(Card.IsAsking());
    EXPECT_EQ(Made->How, PrefabDerivation::Variant);
    EXPECT_EQ(Made->Scene.From, kGuard);
    EXPECT_EQ(Made->Scene.To, "asset://prefabs/bosses/archer.sscene");
    ASSERT_EQ(Made->Along.size(), 1u);
    EXPECT_EQ(Made->Along[0].To, "asset://data/combat/archer.sdata");
}

TEST_F(PrefabCreationTest, ItAsksOverTheSceneItWasBegunIn)
{
    EXPECT_TRUE(Card.IsAskingOver(kLevel));
    EXPECT_FALSE(Card.IsAskingOver(kLevel + 1));
    Card.Cancel();
    EXPECT_FALSE(Card.IsAskingOver(kLevel));
}

TEST_F(PrefabCreationTest, TwoOfOneFolderDoNotTakeOneName)
{
    ASSERT_EQ(Card.CommitEdit("path", "prefabs/archer"), PropertyEditResult::Applied);
    ASSERT_EQ(Card.CommitEdit("own:" + kFeet, "true"), PropertyEditResult::Applied);
    const PrefabOrder order = Card.Order();
    ASSERT_EQ(order.Along.size(), 2u);
    EXPECT_EQ(order.Along[1].To, "asset://data/combat/archer_feet.sdata");
}

TEST_F(PrefabCreationTest, WhyItWasNotMadeIsSaid)
{
    Refusal = "asset://prefabs/guard_new.sscene already exists.";
    ASSERT_EQ(Card.Act("create", "create", {}), PropertyEditResult::Refused);
    const std::vector<PropertyNode> nodes = Card.Nodes();
    const PropertyNode* why = FindProperty(nodes, "problem");
    ASSERT_NE(why, nullptr);
    EXPECT_EQ(why->Value, Refusal);
    EXPECT_TRUE(Card.IsAsking()) << "the name can be changed and tried again";

    Made.reset();
    ASSERT_EQ(Card.CommitEdit("path", " / "), PropertyEditResult::Applied);
    EXPECT_TRUE(Card.Order().Along.empty());
    EXPECT_EQ(Card.Act("create", "create", {}), PropertyEditResult::Refused);
    EXPECT_FALSE(Made.has_value()) << "a prefab with no name is not asked for";
}

TEST_F(PrefabCreationTest, WhatComesAlongIsFirstAndFilesOfOneNameAreToldApart)
{
    const std::string reactions = "asset://data/reactions/guard.sdata";
    Card.Begin(kGuard, AssetId{ 0xa1 }, { { reactions, AssetId{ 0xd4 } }, { kBrain, AssetId{ 0xb2 }, true } }, kLevel);
    const std::vector<PropertyNode> nodes = Card.Nodes();
    const PropertyNode* own = FindProperty(nodes, "own");
    ASSERT_NE(own, nullptr);
    ASSERT_EQ(own->Children.size(), 2u);
    EXPECT_EQ(own->Children[0].Descriptor.Label, "combat/guard");
    EXPECT_EQ(own->Children[1].Descriptor.Label, "reactions/guard");
}

TEST_F(PrefabCreationTest, WhatIsOnlyThereToBeBuiltOnCannotBeShared)
{
    Card.Begin(kGuard, AssetId{ 0xa1 }, { { .AssetPath = kBrain, .Id = AssetId{ 0xb2 }, .ComesAlong = true, .OnlyBuiltOn = true } },
               kLevel);
    EXPECT_EQ(Card.CommitEdit("own:" + kBrain, "false"), PropertyEditResult::Refused);
    EXPECT_EQ(Card.Order().Along.size(), 1u);
}
