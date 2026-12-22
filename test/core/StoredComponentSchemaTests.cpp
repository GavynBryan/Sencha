#include <core/metadata/EnumSchema.h>
#include <core/metadata/Field.h>
#include <core/metadata/TypeSchema.h>
#include <core/serialization/FourCC.h>
#include <core/text/InlineString.h>
#include <math/MathSchemas.h>
#include <world/serialization/ComponentSerializer.h>
#include <world/serialization/StoredComponentSchema.h>

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <string>
#include <tuple>
#include <vector>

enum class StoredMood : std::uint32_t
{
    Calm,
    Cross,
};

template <>
struct EnumSchema<StoredMood>
{
    static constexpr std::array Values = { EnumValue{ StoredMood::Calm, "calm" }, EnumValue{ StoredMood::Cross, "cross" } };
};

struct StoredThing
{
    std::uint32_t Number = 0;
    StoredMood Mood = StoredMood::Calm;
    InlineString<8> Label;
    Vec3d Place{};
    Vec3d Tint{};
};

template <>
struct TypeSchema<StoredThing>
{
    static constexpr std::string_view Name = "stored_thing";
    static constexpr std::uint32_t SceneChunkId = MakeFourCC('S', 'T', 'H', 'G');

    static auto Fields()
    {
        return std::tuple{
            MakeField("number", &StoredThing::Number), MakeField("mood", &StoredThing::Mood),
            MakeField("label", &StoredThing::Label),   MakeField("place", &StoredThing::Place),
            MakeField("tint", &StoredThing::Tint).AsColor(),
        };
    }
};

namespace
{
StoredComponentSchema SchemaOf(std::vector<StoredField> fields)
{
    return StoredComponentSchema{ .Type = {}, .Key = "thing", .Fields = std::move(fields) };
}

const StoredField kSpeed{ .Name = "speed", .Kind = StoredFieldKind::Float };
const StoredField kLives{ .Name = "lives", .Kind = StoredFieldKind::Int32 };
} // namespace

TEST(StoredComponentSchema, TellsApartFormsThatAreTheSameSizeInMemory)
{
    const ComponentSerializer<StoredThing> serializer;
    const StoredComponentSchema schema = DescribeStoredComponent(serializer);
    EXPECT_EQ(schema.Key, "stored_thing");
    ASSERT_EQ(schema.Fields.size(), 5u);
    EXPECT_EQ(schema.Fields[0].Kind, StoredFieldKind::UInt32);
    EXPECT_EQ(schema.Fields[1].Kind, StoredFieldKind::Name) << "an enum is stored by name";
    EXPECT_EQ(schema.Fields[2].Kind, StoredFieldKind::Text);
}

TEST(StoredComponentSchema, ShowingAFieldAsAColourDoesNotChangeHowItIsStored)
{
    const ComponentSerializer<StoredThing> serializer;
    const std::vector<StoredField> fields = DescribeStoredComponent(serializer).Fields;
    StoredField place = fields.at(3);
    EXPECT_EQ(place.Count, 3);
    place.Name = "tint";
    EXPECT_EQ(place, fields.at(4));
}

TEST(StoredComponentSchema, ReportsWhatWasAddedRemovedAndChanged)
{
    StoredField speed = kSpeed;
    speed.Count = 3;
    StoredField body{ .Name = "body", .Kind = StoredFieldKind::Asset, .Asset = AssetType::StaticMesh };
    StoredField skinned = body;
    skinned.Asset = AssetType::SkinnedMesh;
    StoredField bodies = body;
    bodies.Arity = AssetArity::List;

    using Changes = std::vector<StoredFieldChange>;
    EXPECT_EQ(CompareStoredFields(SchemaOf({ kSpeed, kLives }), SchemaOf({ kLives, kSpeed })), Changes{});
    EXPECT_EQ(CompareStoredFields(SchemaOf({ kSpeed }), SchemaOf({ kSpeed, kLives })),
              (Changes{ { StoredFieldDifference::Added, "lives" } }));
    EXPECT_EQ(CompareStoredFields(SchemaOf({ kSpeed, kLives }), SchemaOf({ kSpeed })),
              (Changes{ { StoredFieldDifference::Removed, "lives" } }));
    EXPECT_EQ(CompareStoredFields(SchemaOf({ kSpeed }), SchemaOf({ speed })),
              (Changes{ { StoredFieldDifference::Changed, "speed" } }));
    EXPECT_EQ(CompareStoredFields(SchemaOf({ body }), SchemaOf({ skinned })),
              (Changes{ { StoredFieldDifference::Changed, "body" } }));
    EXPECT_EQ(CompareStoredFields(SchemaOf({ body }), SchemaOf({ bodies })),
              (Changes{ { StoredFieldDifference::Changed, "body" } }));
}
