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
const DerivedAsset kScene{ "asset://prefabs/guard.sscene", kGuardId, "asset://prefabs/archer.sscene" };
const DerivedAsset kBrain{ "asset://data/guard.sdata", kBrainId, "asset://data/archer.sdata" };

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
        std::optional<std::string> text = DerivedSceneText(derivation, kScene, along, Sources, Rules, error);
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
    // The id wins over the path when a reference is read, so an old id would go on naming the original.
    Sources.Add(kScene.From, Guard("{ id: '00000000000000b2', path: 'asset://data/moved_since.sdata' }", 50));
    for (const PrefabDerivation derivation : { PrefabDerivation::Variant, PrefabDerivation::Copy })
    {
        const Json5Value made = Made(derivation);
        EXPECT_EQ(BrainOf(made, "id"), AssetIdToString(AssetIdOfPath(kBrain.To)));
        EXPECT_EQ(BrainOf(made, "path"), kBrain.To);
    }
}

TEST_F(PrefabDerivationTest, AnOriginalThatIsNotThereIsSaid)
{
    std::string error;
    const DerivedAsset gone{ "asset://prefabs/gone.sscene", AssetId{ 0xd4 }, "asset://prefabs/new.sscene" };
    EXPECT_FALSE(DerivedSceneText(PrefabDerivation::Variant, gone, {}, Sources, Rules, error).has_value());
    EXPECT_NE(error.find("gone.sscene"), std::string::npos) << error;
}
