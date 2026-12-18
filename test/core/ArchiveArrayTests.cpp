#include <gtest/gtest.h>

#include <core/json/JsonParser.h>
#include <core/json/JsonValue.h>
#include <core/metadata/Field.h>
#include <core/metadata/TypeSchema.h>
#include <core/serialization/BinaryReader.h>
#include <core/serialization/BinaryWriter.h>
#include <core/serialization/Serialize.h>

#include <array>
#include <sstream>
#include <string_view>
#include <tuple>

namespace
{
struct Spoke
{
    float Length = 1.0f;
    std::int32_t Holes = 2;

    bool operator==(const Spoke&) const = default;
};

struct Hub
{
    std::array<float, 2> Offsets{};
    std::array<Spoke, 3> Spokes{};

    bool operator==(const Hub&) const = default;
};
}

template <>
struct TypeSchema<Spoke>
{
    static constexpr std::string_view Name = "Spoke";

    static auto Fields()
    {
        return std::tuple{ MakeField("length", &Spoke::Length), MakeField("holes", &Spoke::Holes) };
    }
};

template <>
struct TypeSchema<Hub>
{
    static constexpr std::string_view Name = "Hub";

    static auto Fields()
    {
        return std::tuple{ MakeField("offsets", &Hub::Offsets), MakeField("spokes", &Hub::Spokes) };
    }
};

namespace
{
constexpr Hub kHub{ .Offsets = { 0.1f, -3.0f }, .Spokes = { { { 5.0f, 6 }, { 7.0f, -8 }, { 9.0f, 10 } } } };

bool Reads(std::string_view json, Hub& out)
{
    return FromJson(*JsonParse(json), out);
}
}

TEST(ArchiveArrays, AFixedArrayRoundTripsAsAList)
{
    const JsonValue json = ToJson(kHub);
    EXPECT_EQ(json.Find("spokes")->AsArray().size(), 3u);
    Hub read;
    ASSERT_TRUE(FromJson(json, read));
    EXPECT_EQ(read, kHub);
}

TEST(ArchiveArrays, AFixedArrayRoundTripsThroughTheBinaryArchiveWithoutACount)
{
    std::stringstream stream(std::ios::in | std::ios::out | std::ios::binary);
    BinaryWriter writer(stream);
    ASSERT_TRUE(Serialize(writer, kHub));
    EXPECT_EQ(stream.str().size(), 4u * 8u);
    stream.seekg(0);
    BinaryReader reader(stream);
    Hub read;
    ASSERT_TRUE(Deserialize(reader, read));
    EXPECT_EQ(read, kHub);
}

TEST(ArchiveArrays, WhatTextLeavesOutAtTheEndIsAsANewValueHasIt)
{
    Hub read = kHub;
    ASSERT_TRUE(Reads(R"({ "offsets": [4], "spokes": [ { "length": 5, "holes": 6 } ] })", read));
    EXPECT_EQ(read, (Hub{ .Offsets = { 4.0f, 0.0f }, .Spokes = { { { 5.0f, 6 } } } }));
}

TEST(ArchiveArrays, MoreThanThereIsRoomForOrNoListAtAllIsRefused)
{
    Hub read;
    EXPECT_FALSE(Reads(R"({ "offsets": [1, 2, 3], "spokes": [] })", read));
    EXPECT_FALSE(Reads(R"({ "offsets": 1, "spokes": [] })", read));
    EXPECT_FALSE(Reads(R"({ "offsets": [1, "two"], "spokes": [] })", read));
}
