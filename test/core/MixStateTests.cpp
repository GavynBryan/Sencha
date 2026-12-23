// What a mix state's data may say.

#include <assets/data/DataType.h>
#include <audio/MixState.h>
#include <core/json/JsonParser.h>

#include <gtest/gtest.h>

#include <string>
#include <string_view>

namespace
{
std::string Refusal(std::string_view json)
{
    MixState state;
    std::string error;
    return ReadDataType(*JsonParse(json), state, error) ? std::string() : error;
}
} // namespace

TEST(MixStateData, ABusAloneIsLeftAsItIs)
{
    MixState state;
    std::string error;
    ASSERT_TRUE(ReadDataType(*JsonParse(R"({ "changes": [ { "bus": "Music" } ] })"), state, error)) << error;
    ASSERT_EQ(state.Changes.size(), 1u);
    EXPECT_FLOAT_EQ(state.Changes[0].Gain, 1.0f);
    EXPECT_FLOAT_EQ(state.Changes[0].LowPassHz, kUnfilteredHz);
    EXPECT_FLOAT_EQ(state.Changes[0].WaverSemitones, 0.0f);
}

TEST(MixStateData, OneThatMakesNoSenseIsRefused)
{
    for (const char* json : {
             R"({ "changes": [] })",
             R"({ "changes": [ { "bus": "" } ] })",
             R"({ "changes": [ { "bus": "Music", "gain": 0.5 }, { "bus": "Music", "low_pass": 900 } ] })",
             R"({ "changes": [ { "bus": "Music", "gain": 1.5 } ] })",
             R"({ "changes": [ { "bus": "Music", "low_pass": 0 } ] })",
             R"({ "changes": [ { "bus": "Music", "waver": -1 } ] })",
             R"({ "changes": [ { "bus": "Music" } ], "fade_in": -1 })",
         })
        EXPECT_NE(Refusal(json), "") << json;
}
