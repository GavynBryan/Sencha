#include <assets/runtime/RuntimeAssets.h>
#include <core/logging/LoggingProvider.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <gtest/gtest.h>

#include <algorithm>

// An editor titles a list's records by a member the schema names; one that is not there would
// leave every record a number, and nothing else would say so.
namespace
{
void ExpectTitlesNameMembers(const DataFieldSchema& field, const std::string& path)
{
    const std::string here = path + "." + field.Key;
    if (!field.Editor.TitleKey.empty())
    {
        ASSERT_EQ(field.Children.size(), 1u) << here;
        EXPECT_TRUE(std::ranges::count(field.Children.front().Children, field.Editor.TitleKey, &DataFieldSchema::Key) == 1)
            << here << " titles its records by '" << field.Editor.TitleKey << "', which they do not have";
    }
    for (const DataFieldSchema& child : field.Children)
        ExpectTitlesNameMembers(child, here);
}
} // namespace

TEST(DataSchemaTitles, EveryListIsTitledByAMemberItsRecordsHave)
{
    LoggingProvider logging;
    ComponentSerializerRegistry serializers;
    const RuntimeAssets assets{ logging, serializers };
    ASSERT_NE(assets.DataSchemas.Find("decision.profile"), nullptr);
    for (const DataSchema& schema : assets.DataSchemas.Entries())
        ExpectTitlesNameMembers(schema.Root, schema.TypeName);
}
