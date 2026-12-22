// What a music track's data may say.

#include <assets/data/DataType.h>
#include <audio/MusicTrack.h>
#include <core/json/JsonParser.h>

#include <gtest/gtest.h>

#include <string>

TEST(MusicTrackData, AnOpeningOrALoopIsEnough)
{
    for (const char* json : { R"({ "opening": "asset://a.ogg#compressed" })", R"({ "loop": "asset://a.ogg#compressed" })" })
    {
        MusicTrack track;
        std::string error;
        EXPECT_TRUE(ReadDataType(*JsonParse(json), track, error)) << error;
        EXPECT_EQ(track.Bus, "Music");
    }
}

TEST(MusicTrackData, OneThatMakesNoSenseIsRefused)
{
    for (const char* json : { "{}", R"({ "loop": "asset://a.ogg#compressed", "gain": 2 })",
                              R"({ "loop": "asset://a.ogg#compressed", "fade_out": -1 })" })
    {
        MusicTrack track;
        std::string error;
        EXPECT_FALSE(ReadDataType(*JsonParse(json), track, error)) << json;
    }
}
