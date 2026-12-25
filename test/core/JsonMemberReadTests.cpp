// A member read by key falls back when it is missing or is of another kind.

#include <core/json/JsonParser.h>

#include <gtest/gtest.h>

TEST(JsonMemberReads, AMemberOfAnotherKindOrMissingIsTheFallback)
{
    const JsonValue data = *JsonParse(R"({ "name": "arm", "count": 3 })");
    EXPECT_EQ(data.TextOr("name", "none"), "arm");
    EXPECT_EQ(data.TextOr("count", "none"), "none");
    EXPECT_EQ(data.TextOr("absent", "none"), "none");
    EXPECT_EQ(data.TextOr("absent"), "");
    EXPECT_EQ(data.NumberOr("count", 7.0), 3.0);
    EXPECT_EQ(data.NumberOr("name", 7.0), 7.0);
    EXPECT_EQ(JsonParse("[1]")->TextOr("name", "none"), "none");
}
