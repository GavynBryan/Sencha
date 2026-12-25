#include <core/json/JsonWholeNumber.h>

#include <gtest/gtest.h>

TEST(JsonWholeNumber, ReadsWhatTheTypeHoldsUpToItsEnds)
{
    EXPECT_EQ(JsonWholeNumber<std::uint16_t>(0.0), 0);
    EXPECT_EQ(JsonWholeNumber<std::uint16_t>(65535.0), 65535);
    EXPECT_EQ(JsonWholeNumber<std::int8_t>(-128.0), -128);
    EXPECT_EQ(JsonWholeNumber<std::int32_t>(-2147483648.0), std::numeric_limits<std::int32_t>::min());
    EXPECT_EQ(JsonWholeNumber<std::int64_t>(-static_cast<double>(kMostWholeInJson)), -kMostWholeInJson);
    EXPECT_EQ(JsonWholeNumber<std::uint64_t>(static_cast<double>(kMostWholeInJson)),
              static_cast<std::uint64_t>(kMostWholeInJson));
}

TEST(JsonWholeNumber, IsNothingForWhatTheTypeCannotHold)
{
    EXPECT_FALSE(JsonWholeNumber<std::uint16_t>(65536.0));
    EXPECT_FALSE(JsonWholeNumber<std::uint16_t>(-1.0));
    EXPECT_FALSE(JsonWholeNumber<std::int8_t>(-129.0));
    EXPECT_FALSE(JsonWholeNumber<std::int64_t>(1e30));
    EXPECT_FALSE(JsonWholeNumber<std::uint64_t>(-1e30));
    EXPECT_FALSE(JsonWholeNumber<std::uint64_t>(static_cast<double>(kMostWholeInJson) + 2.0));
    EXPECT_FALSE(JsonWholeNumber<std::int32_t>(0.5));
    EXPECT_FALSE(JsonWholeNumber<std::int32_t>(std::numeric_limits<double>::quiet_NaN()));
    EXPECT_FALSE(JsonWholeNumber<std::int32_t>(std::numeric_limits<double>::infinity()));
    EXPECT_FALSE(JsonWholeNumber<std::int32_t>("3"));
    EXPECT_FALSE(JsonWholeNumber<std::int32_t>(JsonValue{}));
}
