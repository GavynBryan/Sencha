// Compiles and runs the golden generated data type; check_component_codegen.sh
// byte-compares it against a real generator run.

#include "component_codegen/GoldenDataType.h"
#include "component_codegen/GoldenDataType.sencha.h.expected"

#include <assets/data/DataAssetTypeRegistry.h>
#include <assets/data/DataType.h>
#include <core/json/JsonParser.h>
#include <core/metadata/DataSchema.h>

#include <gtest/gtest.h>

#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace
{
const DataFieldSchema* Child(const DataFieldSchema& field, std::string_view key)
{
    for (const DataFieldSchema& child : field.Children)
        if (child.Key == key)
            return &child;
    return nullptr;
}

JsonValue Parse(std::string_view text)
{
    std::optional<JsonValue> value = JsonParse(text);
    EXPECT_TRUE(value.has_value()) << text;
    return value ? *value : JsonValue{};
}

// The least a file may say: everything else is optional.
constexpr std::string_view kSmallest = R"({
    "name": "Drizzle",
    "backdrop": "asset://textures/sky.png"
})";

constexpr std::string_view kEverything = R"({
    "name": "Storm",
    "count": 5,
    "backdrop": "asset://textures/storm.png",
    "next": "asset://data/calm.sdata",
    "sky": "clear",
    "wind": [1, 0, 0],
    "regions": [ { "key": "head", "region": "body.head", "scale": 2 },
                 { "key": "legs", "region": "body.legs", "scale": 0.5 } ],
    "gust": { "attack": 0.1 },
    "attack": 1,
    "release": 2
})";
}

TEST(GeneratedDataType, NamesItselfAndDescribesEveryMember)
{
    EXPECT_EQ(DataTypeDefinition<GoldenWeather>::TypeName, "test.codegen.golden_weather");
    EXPECT_EQ(DataTypeDefinition<GoldenWeather>::Version, 2u);

    const DataSchema schema = DataTypeSchema<GoldenWeather>();
    EXPECT_EQ(schema.TypeName, "test.codegen.golden_weather");
    EXPECT_EQ(schema.DisplayName, "Golden weather");
    EXPECT_EQ(schema.Description, "Weather a level can ask for.");
    ASSERT_EQ(schema.Root.Kind, DataFieldKind::Record);

    std::vector<std::string> keys;
    for (const DataFieldSchema& child : schema.Root.Children)
        keys.push_back(child.Key);
    // The inlined timing's members sit at the top level, after the members before it.
    EXPECT_EQ(keys, (std::vector<std::string>{ "name", "count", "backdrop", "next", "next_settings", "sky", "wind",
                                               "regions", "gust", "attack", "release" }));

    const DataFieldSchema* name = Child(schema.Root, "name");
    ASSERT_NE(name, nullptr);
    EXPECT_EQ(name->Kind, DataFieldKind::String);
    EXPECT_TRUE(name->Required);
    EXPECT_EQ(name->Summary, "What players see.");

    const DataFieldSchema* count = Child(schema.Root, "count");
    ASSERT_NE(count, nullptr);
    EXPECT_EQ(count->Kind, DataFieldKind::Int);
    EXPECT_FALSE(count->Required);
    EXPECT_EQ(count->Default, DataDefaultValue{ int64_t{ 3 } });
    EXPECT_EQ(count->Numeric.Minimum, 1.0);
    EXPECT_EQ(count->Numeric.Maximum, 8.0);

    const DataFieldSchema* backdrop = Child(schema.Root, "backdrop");
    ASSERT_NE(backdrop, nullptr);
    EXPECT_EQ(backdrop->Kind, DataFieldKind::AssetRef);
    EXPECT_EQ(backdrop->Reference.AssetTypeFilter, AssetType::Texture);

    const DataFieldSchema* next = Child(schema.Root, "next");
    ASSERT_NE(next, nullptr);
    EXPECT_EQ(next->Kind, DataFieldKind::DataAssetRef);
    EXPECT_EQ(next->Reference.DataSubtype, "test.codegen.golden_weather");

    const DataFieldSchema* settings = Child(schema.Root, "next_settings");
    ASSERT_NE(settings, nullptr);
    EXPECT_EQ(settings->Reference.ParametersOf, "next");

    const DataFieldSchema* sky = Child(schema.Root, "sky");
    ASSERT_NE(sky, nullptr);
    EXPECT_EQ(sky->Kind, DataFieldKind::Enum);
    EXPECT_EQ(sky->Default, DataDefaultValue{ std::string("rain") });

    const DataFieldSchema* wind = Child(schema.Root, "wind");
    ASSERT_NE(wind, nullptr);
    EXPECT_EQ(wind->Kind, DataFieldKind::Vector);
    EXPECT_EQ(wind->Editor.Widget, "direction");

    const DataFieldSchema* regions = Child(schema.Root, "regions");
    ASSERT_NE(regions, nullptr);
    EXPECT_EQ(regions->Kind, DataFieldKind::Array);
    EXPECT_EQ(regions->Editor.Widget, "cards");
    EXPECT_EQ(regions->Editor.TitleKey, "region");
    ASSERT_EQ(regions->Children.size(), 1u);
    const DataFieldSchema& element = regions->Children.front();
    ASSERT_NE(Child(element, "region"), nullptr);
    EXPECT_EQ(Child(element, "region")->Kind, DataFieldKind::GameplayTag);
    ASSERT_NE(Child(element, "key"), nullptr);
    EXPECT_EQ(Child(element, "key")->Kind, DataFieldKind::StableKey);
    ASSERT_NE(Child(element, "scale"), nullptr);
    EXPECT_EQ(Child(element, "scale")->Numeric.Minimum, 0.0);
    EXPECT_EQ(Child(element, "scale")->Numeric.Maximum, 4.0);

    const DataFieldSchema* gust = Child(schema.Root, "gust");
    ASSERT_NE(gust, nullptr);
    EXPECT_FALSE(gust->Required);
    EXPECT_EQ(gust->Kind, DataFieldKind::Optional);

    const DataFieldSchema* attack = Child(schema.Root, "attack");
    ASSERT_NE(attack, nullptr);
    EXPECT_EQ(attack->Kind, DataFieldKind::Float);
    EXPECT_EQ(attack->Units, "s");
    EXPECT_EQ(attack->Numeric.Minimum, 0.0);
    EXPECT_EQ(attack->Numeric.Step, 0.05);
    ASSERT_TRUE(std::holds_alternative<double>(attack->Default));
    EXPECT_FLOAT_EQ(static_cast<float>(std::get<double>(attack->Default)), 0.25f);
}

TEST(GeneratedDataType, ReadsTheSmallestFileWithItsDefaults)
{
    GoldenWeather weather;
    std::string error;
    std::vector<AssetRef> dependencies;
    ASSERT_TRUE(ReadDataType(Parse(kSmallest), weather, error, &dependencies)) << error;

    EXPECT_EQ(weather.Name, "Drizzle");
    EXPECT_EQ(weather.Count, 3);
    EXPECT_EQ(weather.Sky, GoldenSky::Rain);
    EXPECT_EQ(weather.Wind, (Vec3d{ 0.0f, 0.0f, 1.0f }));
    EXPECT_TRUE(weather.Regions.empty());
    EXPECT_FALSE(weather.Gust.has_value());
    EXPECT_FLOAT_EQ(weather.Timing.Attack, 0.25f);
    EXPECT_FLOAT_EQ(weather.Span, 0.75f) << "Finish did not run";
    ASSERT_EQ(dependencies.size(), 1u);
    EXPECT_EQ(dependencies[0].Type, AssetType::Texture);
}

TEST(GeneratedDataType, ReadsNestedRecordsListsOptionalsAndInlinedMembers)
{
    GoldenWeather weather;
    std::string error;
    std::vector<AssetRef> dependencies;
    ASSERT_TRUE(ReadDataType(Parse(kEverything), weather, error, &dependencies)) << error;

    EXPECT_EQ(weather.Count, 5);
    EXPECT_EQ(weather.Sky, GoldenSky::Clear);
    EXPECT_EQ(weather.Wind, (Vec3d{ 1.0f, 0.0f, 0.0f }));
    ASSERT_EQ(weather.Regions.size(), 2u);
    EXPECT_EQ(weather.Regions[0].Region, "body.head");
    EXPECT_FLOAT_EQ(weather.Regions[1].Scale, 0.5f);
    ASSERT_TRUE(weather.Gust.has_value());
    EXPECT_FLOAT_EQ(weather.Gust->Attack, 0.1f);
    EXPECT_FLOAT_EQ(weather.Gust->Release, 0.5f) << "an absent optional member lost its initialiser";
    EXPECT_FLOAT_EQ(weather.Timing.Attack, 1.0f);
    EXPECT_FLOAT_EQ(weather.Span, 3.0f);

    // Both references are dependencies of the asset, each by its own kind.
    ASSERT_EQ(dependencies.size(), 2u);
    EXPECT_EQ(dependencies[0].Type, AssetType::Texture);
    EXPECT_EQ(dependencies[0].Path, "asset://textures/storm.png");
    EXPECT_EQ(dependencies[1].Type, AssetType::Data);
    EXPECT_EQ(dependencies[1].Path, "asset://data/calm.sdata");
}

TEST(GeneratedDataType, RefusesWhatTheSchemaRefusesNamingTheMember)
{
    const auto refused = [](std::string_view text) {
        GoldenWeather weather;
        std::string error;
        EXPECT_FALSE(ReadDataType(Parse(text), weather, error)) << text;
        return error;
    };

    EXPECT_NE(refused(R"({ "backdrop": "asset://textures/sky.png" })").find("$.data.name"),
              std::string::npos)
        << "a missing required member was not named";
    EXPECT_NE(refused(R"({ "name": "x", "count": 0, "backdrop": "asset://textures/sky.png" })").find("$.data.count"),
              std::string::npos)
        << "a count below its minimum was not named";
    EXPECT_NE(refused(R"({ "name": "x", "backdrop": "asset://textures/sky.png",
                          "regions": [ { "key": "a", "region": "a", "scale": 9 } ] })").find("$.data.regions[0].scale"),
              std::string::npos)
        << "a nested value above its maximum was not named";
    EXPECT_NE(refused(R"({ "name": "x", "backdrop": "asset://textures/sky.png", "attack": -1 })").find("$.data.attack"),
              std::string::npos)
        << "an inlined member below its minimum was not named";
}

TEST(GeneratedDataType, FinishRefusingFailsTheAsset)
{
    const DataAssetCompileResult result = CompileDataType<GoldenWeather>(
        Parse(R"({ "name": "refused", "backdrop": "asset://textures/sky.png", "gust": null })"));
    EXPECT_FALSE(result.IsValid());
    EXPECT_NE(result.Error.find("the name 'refused' is refused"), std::string::npos) << result.Error;
    EXPECT_TRUE(result.Dependencies.empty());
}

TEST(GeneratedDataType, RegistersBothHalvesAndTakesThemBackOut)
{
    DataAssetTypeRegistry types;
    DataSchemaRegistry schemas;
    ASSERT_TRUE(RegisterDataType<GoldenWeather>(types, schemas));
    const DataAssetTypeRegistration* type = types.Find("test.codegen.golden_weather");
    ASSERT_NE(type, nullptr);
    EXPECT_EQ(type->CurrentVersion, 2u);
    EXPECT_NE(schemas.Find("test.codegen.golden_weather"), nullptr);

    const DataAssetCompileResult result = type->Compile(Parse(kSmallest));
    ASSERT_TRUE(result.IsValid()) << result.Error;
    EXPECT_EQ(static_cast<const GoldenWeather*>(result.Value.get())->Name, "Drizzle");

    EXPECT_FALSE(RegisterDataType<GoldenWeather>(types, schemas)) << "a second registration was accepted";
}
