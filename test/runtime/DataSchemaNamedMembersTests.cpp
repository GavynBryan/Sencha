#include <assets/runtime/RuntimeAssets.h>
#include <core/logging/LoggingProvider.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <functional>
#include <ranges>

// A schema names some members by key: what titles a list's records, and what declares the
// parameters a list gives. An editor passes over a name that is not there, so nothing else would say so.
namespace
{
const DataFieldSchema* MemberAt(const DataFieldSchema& record, std::string_view path)
{
    const DataFieldSchema* at = &record;
    for (const auto step : std::views::split(path, '.'))
    {
        at = FindChild(*UnwrapDataField(at), std::string_view(step.begin(), step.end()));
        if (at == nullptr)
            return nullptr;
    }
    return at;
}

void ForEachMember(const DataFieldSchema& record, const std::string& path,
                   const std::function<void(const DataFieldSchema&, const DataFieldSchema&, const std::string&)>& visit)
{
    for (const DataFieldSchema& member : record.Children)
    {
        const std::string here = path + "." + member.Key;
        visit(record, member, here);
        ForEachMember(member, here, visit);
    }
}

struct DataSchemaNamedMembers : testing::Test
{
    LoggingProvider Logging;
    ComponentSerializerRegistry Serializers;
    RuntimeAssets Assets{ Logging, Serializers };

    void ForEach(const std::function<void(const DataFieldSchema&, const DataFieldSchema&, const std::string&)>& visit) const
    {
        for (const DataSchema& schema : Assets.DataSchemas.Entries())
            ForEachMember(schema.Root, schema.TypeName, visit);
    }
};
} // namespace

TEST_F(DataSchemaNamedMembers, EveryListIsTitledByAMemberItsRecordsHave)
{
    int titled = 0;
    ForEach([&](const DataFieldSchema&, const DataFieldSchema& list, const std::string& path) {
        if (list.Editor.TitleKey.empty())
            return;
        ++titled;
        ASSERT_NE(DataFieldElement(list), nullptr) << path;
        EXPECT_NE(MemberAt(*DataFieldElement(list), list.Editor.TitleKey), nullptr)
            << path << " titles its records by '" << list.Editor.TitleKey << "'";
    });
    EXPECT_GT(titled, 0);
}

TEST_F(DataSchemaNamedMembers, EveryListOfSettingsIsDeclaredByAnAssetItsRecordNames)
{
    int lists = 0;
    ForEach([&](const DataFieldSchema& record, const DataFieldSchema& list, const std::string& path) {
        if (list.Reference.ParametersOf.empty())
            return;
        ++lists;
        const DataFieldSchema* asset = MemberAt(record, list.Reference.ParametersOf);
        ASSERT_NE(asset, nullptr) << path << " is declared by '" << list.Reference.ParametersOf << "'";
        EXPECT_EQ(asset->Kind, DataFieldKind::DataAssetRef) << path;
    });
    EXPECT_GE(lists, 3) << "a tactic's, a position's and a grant's";
}
