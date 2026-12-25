#include <authored/SavedAuthoredValue.h>
#include <core/json/JsonParser.h>
#include <core/json/JsonStringify.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace
{
class SavedAuthoredValue : public ::testing::Test
{
protected:
    void SetUp() override { Red = *Entities.AddResource<GameplayTagRegistry>().RegisterTag("Color.Red"); }

    World Entities;
    GameplayTagId Red;
};
} // namespace

TEST_F(SavedAuthoredValue, ReadsBackAsItWas)
{
    AuthoredVectorValue place;
    place.Length = 3;
    place.Components = { 1.0, 2.5, -3.0 };
    const std::vector<AuthoredValue> values = {
        AuthoredValue{},
        AuthoredValue::Bool(true),
        AuthoredValue::Int(-7),
        AuthoredValue::Int((std::int64_t{ 1 } << 60) + 1),
        AuthoredValue::Float(0.25),
        AuthoredValue::String("a \"word\""),
        AuthoredValue::Enum("torn"),
        AuthoredValue::Vector(place),
        AuthoredValue::Tag(Red),
        AuthoredValue::PersistentEntity(PersistentEntityId{ 0x61 }),
        AuthoredValue::Array({ AuthoredValue::Int(1), AuthoredValue::Record({ AuthoredValue::Tag(Red) }) }),
    };
    for (const AuthoredValue& value : values)
    {
        const std::string saved = JsonStringify(SavedFormOfValue(value, Entities));
        const std::optional<AuthoredValue> read = ValueFromSavedForm(*JsonParse(saved), Entities);
        ASSERT_TRUE(read.has_value()) << saved;
        EXPECT_EQ(*read, value) << saved;
    }
}

TEST_F(SavedAuthoredValue, ATagThatIsGoneIsNoValueAndWhatDoesNotReadIsRefused)
{
    const std::optional<AuthoredValue> gone = ValueFromSavedForm(*JsonParse(R"({"tag": "Color.Gone"})"), Entities);
    ASSERT_TRUE(gone.has_value());
    EXPECT_TRUE(gone->IsNone());
    for (const std::string_view broken : { "3", R"({"wrong": 1})", R"({"bool": 1})", R"({"int": "7x"})", R"({"int": 0.5})",
                                           R"({"int": 1e30})", R"({"tag": 4})",
                                           R"({"entity": "not one"})", R"({"vector": ["a"]})", R"({"list": [{"wrong": 1}]})" })
        EXPECT_FALSE(ValueFromSavedForm(*JsonParse(broken), Entities).has_value()) << broken;
}
