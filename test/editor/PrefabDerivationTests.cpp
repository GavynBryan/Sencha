#include "authoring/PrefabDerivation.h"

#include <core/metadata/DataSchema.h>

#include <gtest/gtest.h>

#include <map>
#include <string>
#include <vector>

// A prefab made from another: a variant says only what differs and follows the original, a copy never names it.
namespace
{
constexpr AssetId kGuardId{ 0xa1 };
constexpr AssetId kBrainId{ 0xb2 };
constexpr AssetId kMovedAwayId{ 0xe5 };
const DerivedAsset kScene{ "asset://prefabs/guard.sscene", kGuardId, "asset://prefabs/archer.sscene", AssetId{ 0xa9 } };
const DerivedAsset kBrain{ "asset://data/guard.sdata", kBrainId, "asset://data/archer.sdata", AssetId{ 0xb9 } };

class Scenes final : public ISceneSourceLookup
{
public:
    void Add(const std::string& path, std::string_view text)
    {
        std::string error;
        std::optional<SceneSourceDocument> parsed = ParseSceneSource(text, &error);
        ASSERT_TRUE(parsed.has_value()) << error << "\n" << text;
        Parsed.insert_or_assign(path, std::move(*parsed));
    }
    const SceneSourceDocument* Find(std::string_view assetPath) override
    {
        const auto found = Parsed.find(std::string(assetPath));
        return found != Parsed.end() ? &found->second : nullptr;
    }

private:
    std::map<std::string, SceneSourceDocument> Parsed;
};

class NoRules final : public ISceneComponentRules
{
public:
    const DataFieldSchema& EntitySchema() const override { return Entity; }
    std::vector<std::string> OwedBy(std::string_view) const override { return {}; }
    bool IsRemovable(std::string_view) const override { return true; }

private:
    DataFieldSchema Entity = MakeDataField(DataFieldKind::Record, {}, {});
};

std::string Guard(std::string_view brain, int health)
{
    return "{ format_version: 3, entities: [ { id: '00000000000000c1', components: {"
           " Health: { base: " + std::to_string(health) + " }, Brain: { profile: " + std::string(brain) + " },"
           " Feet: { profile: 'asset://data/feet.sdata' } } } ] }";
}

struct PrefabDerivationTest : ::testing::Test
{
    void SetUp() override { Sources.Add(kScene.From, Guard("'asset://data/guard.sdata'", 50)); }

    // What the new prefab's one entity comes to, once made and read back.
    Json5Value Made(PrefabDerivation derivation)
    {
        std::string error;
        const std::vector along{ kBrain };
        std::optional<std::string> text = DerivedSceneText(derivation, kScene, along, Content, error);
        EXPECT_TRUE(text.has_value()) << error;
        Text = text.value_or("");
        Sources.Add(kScene.To, Text);
        return Composed();
    }
    Json5Value Composed()
    {
        std::string error;
        const auto made = ResolveSceneComposition(*Sources.Find(kScene.To), Sources, &error, &Rules);
        EXPECT_TRUE(made.has_value() && made->Entities.size() == 1) << error;
        return made.has_value() && !made->Entities.empty() ? made->Entities.front().Components : Json5Value{};
    }

    static double HealthOf(const Json5Value& entity) { return entity.Find("Health")->Find("base")->Number; }
    static std::string BrainOf(const Json5Value& entity, std::string_view part)
    {
        return entity.Find("Brain")->Find("profile")->Find(part)->Text;
    }

    Scenes Sources;
    NoRules Rules;
    // The project as it is: the guard's brain goes by its id wherever a reference says it is.
    PrefabContent Content{ Sources, Rules, [](AssetRef ref) {
        if (ref.Id == kBrainId)
            ref.Path = kBrain.From;
        else if (ref.Id == kMovedAwayId)
            ref.Path = "asset://data/moved_away.sdata";
        else if (ref.Path == kBrain.To) // a file made here before, and renamed since
            ref.Path = "asset://data/renamed_archer.sdata";
        return ref;
    } };
    std::string Text;
};
} // namespace

TEST_F(PrefabDerivationTest, AVariantSaysOnlyWhatDiffersAndFollowsTheOriginal)
{
    const Json5Value made = Made(PrefabDerivation::Variant);
    EXPECT_EQ(BrainOf(made, "path"), kBrain.To);
    EXPECT_EQ(Text.find("Health"), std::string::npos) << Text;
    EXPECT_EQ(Text.find("feet"), std::string::npos) << Text;

    Sources.Add(kScene.From, Guard("'asset://data/guard.sdata'", 80));
    const Json5Value later = Composed();
    EXPECT_EQ(HealthOf(later), 80.0);
    EXPECT_EQ(BrainOf(later, "path"), kBrain.To);
}

TEST_F(PrefabDerivationTest, ACopyKeepsWhatItWasMadeWith)
{
    const Json5Value made = Made(PrefabDerivation::Copy);
    EXPECT_EQ(BrainOf(made, "path"), kBrain.To);
    EXPECT_EQ(Text.find("guard"), std::string::npos) << Text;

    Sources.Add(kScene.From, Guard("'asset://data/guard.sdata'", 80));
    EXPECT_EQ(HealthOf(Composed()), 50.0);
}

TEST_F(PrefabDerivationTest, AReferenceByIdTakesTheNewIdToo)
{
    // An id nothing has any more leaves the path to say which asset is meant.
    for (const std::string_view brain : { "{ id: '00000000000000b2', path: 'asset://data/moved_since.sdata' }",
                                          "{ id: '00000000000000b2' }",
                                          "{ id: '00000000000000ff', path: 'asset://data/guard.sdata' }" })
        for (const PrefabDerivation derivation : { PrefabDerivation::Variant, PrefabDerivation::Copy })
        {
            Sources.Add(kScene.From, Guard(brain, 50));
            const Json5Value made = Made(derivation);
            EXPECT_EQ(BrainOf(made, "id"), AssetIdToString(kBrain.ToId)) << brain;
            EXPECT_EQ(BrainOf(made, "path"), kBrain.To) << brain;
        }
}

TEST_F(PrefabDerivationTest, AReferenceToAnAssetThatMovedAwayIsLeftAlone)
{
    // Its path is where that asset used to be, and names the brain only by chance; nothing here uses the brain.
    Sources.Add(kScene.From, Guard("{ id: '00000000000000e5', path: 'asset://data/guard.sdata' }", 50));
    for (const PrefabDerivation derivation : { PrefabDerivation::Variant, PrefabDerivation::Copy })
    {
        std::string error;
        const std::vector along{ kBrain };
        EXPECT_FALSE(DerivedSceneText(derivation, kScene, along, Content, error).has_value());
        EXPECT_NE(error.find("archer.sdata"), std::string::npos) << error;
    }
}

TEST_F(PrefabDerivationTest, ACopyNamesItsOwnWhereTheOriginalOnlyInheritsIt)
{
    Sources.Add("asset://prefabs/base.sscene", Guard("'asset://data/guard.sdata'", 50));
    Sources.Add("asset://prefabs/thinking.sscene",
                "{ format_version: 3, entities: [ { id: '00000000000000f1', components: {"
                " Brain: { profile: 'asset://data/guard.sdata' } } } ] }");
    Sources.Add("asset://prefabs/bare.sscene", Guard("'asset://data/other.sdata'", 50));

    const std::string base = "{ format_version: 3, abstract: true, extends: 'asset://prefabs/base.sscene', patch: {"
                             " '00000000000000c1': { Health: { base: 70 }, Brain: { mood: 'calm' } } } }";
    const std::string fragment = "{ format_version: 3, extends: 'asset://prefabs/bare.sscene',"
                                 " includes: [ { fragment: 'asset://prefabs/thinking.sscene' } ],"
                                 " patch: { '00000000000000c1': { Health: { base: 70 }, Brain: { mood: 'calm' } } } }";
    for (const std::string& original : { base, fragment })
    {
        Sources.Add(kScene.From, original);
        const Json5Value made = Made(PrefabDerivation::Copy);
        EXPECT_EQ(BrainOf(made, "path"), kBrain.To) << Text;
        EXPECT_EQ(made.Find("Brain")->Find("mood")->Text, "calm") << "what the original says is kept";
        EXPECT_EQ(HealthOf(made), 70.0);
        EXPECT_FALSE(Sources.Find(kScene.To)->Abstract) << "a copy is there to be used";
    }
}

TEST_F(PrefabDerivationTest, ACopyNamesItsOwnInsideAPlacedPrefab)
{
    Sources.Add("asset://prefabs/rider.sscene", Guard("'asset://data/guard.sdata'", 50));
    Sources.Add(kScene.From, "{ format_version: 3, entities: [], instances: [ { id: '00000000000000d1',"
                             " source: 'asset://prefabs/rider.sscene',"
                             " entity_ids: { '00000000000000c1': '00000000000000d2' },"
                             " patch: { '00000000000000c1': { Health: { base: 70 } } } } ] }");
    std::string error;
    const std::vector along{ kBrain };
    const std::optional<std::string> text = DerivedSceneText(PrefabDerivation::Copy, kScene, along, Content, error);
    ASSERT_TRUE(text.has_value()) << error;
    Sources.Add(kScene.To, *text);
    const auto made = ResolveSceneComposition(*Sources.Find(kScene.To), Sources, &error, &Rules);
    ASSERT_TRUE(made.has_value()) << error;
    ASSERT_EQ(made->Entities.size(), 2u) << *text;
    EXPECT_EQ(BrainOf(made->Entities[1].Components, "path"), kBrain.To) << *text;
    EXPECT_EQ(HealthOf(made->Entities[1].Components), 70.0);
}

TEST_F(PrefabDerivationTest, AnOriginalThatIsNotThereIsSaid)
{
    std::string error;
    const DerivedAsset gone{ "asset://prefabs/gone.sscene", AssetId{ 0xd4 }, "asset://prefabs/new.sscene" };
    EXPECT_FALSE(DerivedSceneText(PrefabDerivation::Variant, gone, {}, Content, error).has_value());
    EXPECT_NE(error.find("gone.sscene"), std::string::npos) << error;
}
