#include "../support/MemoryPackage.h"

#include <assets/package/PackageGroups.h>
#include <core/json/JsonParser.h>

#include <gtest/gtest.h>

#include <algorithm>

namespace
{
    std::string WhyRefused(std::string_view text)
    {
        std::vector<PackageGroup> groups = DefaultPackageGroups();
        std::string error;
        EXPECT_FALSE(ReadPackageGroups(JsonParse(text).value(), groups, error)) << text;
        EXPECT_EQ(groups.size(), DefaultPackageGroups().size()) << "a refusal changed them: " << text;
        return error;
    }

    ContentRootAsset AssetOfKind(std::string path, AssetType kind)
    {
        ContentRootAsset asset = AssetOf(std::move(path), RepeatedBytes(10, 'x'));
        asset.Entry.Type = kind;
        return asset;
    }

    std::vector<std::string> PathsIn(const PackagedRun& run)
    {
        std::vector<std::string> paths;
        std::ranges::transform(run, std::back_inserter(paths), [](const auto& asset) { return asset.Entry.Path; });
        return paths;
    }

    using Paths = std::vector<std::string>;
}

TEST(PackageGroups, AProjectSaysWhichKindsAreApart)
{
    std::vector<PackageGroup> groups;
    std::string error;
    ASSERT_TRUE(ReadPackageGroups(
        JsonParse(R"([{ "name": "pictures", "kinds": ["Texture"] }, { "name": "sound", "kinds": ["Audio"] }])").value(),
        groups, error)) << error;
    ASSERT_EQ(groups.size(), 2u);
    EXPECT_EQ(groups[0].Name, "pictures");
    EXPECT_EQ(groups[0].Kinds, std::vector{ AssetType::Texture });
    EXPECT_TRUE(HasPackageGroup(groups, "sound"));
    EXPECT_TRUE(HasPackageGroup(groups, kSharedPackageGroup));
    EXPECT_FALSE(HasPackageGroup(groups, "client"));
}

TEST(PackageGroups, AnEmptyListLeavesEverythingShared)
{
    std::vector<PackageGroup> groups = DefaultPackageGroups();
    std::string error;
    ASSERT_TRUE(ReadPackageGroups(JsonParse("[]").value(), groups, error)) << error;
    EXPECT_TRUE(groups.empty());
}

TEST(PackageGroups, RefusesWhatDoesNotSayOneGroupForEachKind)
{
    EXPECT_NE(WhyRefused(R"({ "client": ["Texture"] })").find("must be an array"), std::string::npos);
    EXPECT_NE(WhyRefused(R"([{ "kinds": ["Texture"] }])").find("needs a name"), std::string::npos);
    EXPECT_NE(WhyRefused(R"([{ "name": "a", "kinds": "Texture" }])").find("array of kinds"), std::string::npos);
    EXPECT_NE(WhyRefused(R"([{ "name": "a", "kinds": ["Picture"] }])").find("'Picture'"), std::string::npos);
    EXPECT_NE(WhyRefused(R"([{ "name": "a", "kinds": [3] }])").find("none of"), std::string::npos);
    EXPECT_NE(WhyRefused(R"([{ "name": "shared", "kinds": ["Texture"] }])").find("'shared'"), std::string::npos);
    EXPECT_NE(WhyRefused(R"([{ "name": "a", "kinds": [] }, { "name": "a", "kinds": [] }])").find("two package groups"),
              std::string::npos);
    EXPECT_NE(WhyRefused(R"([{ "name": "a", "kinds": ["Texture", "Texture"] }])").find("claimed twice"),
              std::string::npos);
    EXPECT_NE(WhyRefused(R"([{ "name": "a", "kinds": ["Texture"] }, { "name": "b", "kinds": ["Texture"] }])")
                  .find("claimed twice"),
              std::string::npos);
}

TEST(PackageGroups, EachAssetIsInOneGroupAndTheSharedOneListsTheOthers)
{
    const std::vector<PackagedRun> runs{
        { AssetOfKind("asset://boot.sdata", AssetType::Data), AssetOfKind("asset://boot.png", AssetType::Texture) },
        { AssetOfKind("asset://hall.png", AssetType::Texture) },
        { AssetOfKind("asset://hall.smap", AssetType::Scene), AssetOfKind("asset://hall.wav", AssetType::Audio) },
    };
    const std::vector<PackageGroup> groups = DefaultPackageGroups();

    const PackageContents shared = ContentsOfGroup(runs, groups, kSharedPackageGroup);
    ASSERT_EQ(shared.Runs.size(), 2u) << "a run with nothing in this group is left out";
    EXPECT_EQ(PathsIn(shared.Runs[0]), Paths{ "asset://boot.sdata" });
    EXPECT_EQ(PathsIn(shared.Runs[1]), Paths{ "asset://hall.smap" });
    ASSERT_EQ(shared.OtherGroups.size(), 1u);
    EXPECT_EQ(shared.OtherGroups[0].Group, "client");
    EXPECT_EQ(shared.OtherGroups[0].Entries.size(), 3u);

    const PackageContents client = ContentsOfGroup(runs, groups, "client");
    ASSERT_EQ(client.Runs.size(), 3u);
    EXPECT_EQ(PathsIn(client.Runs[1]), Paths{ "asset://hall.png" });
    EXPECT_TRUE(client.OtherGroups.empty());
}

// Or a server's package would be another one every time a picture is touched up.
TEST(PackageGroups, NewBytesInAnotherGroupLeaveTheSharedPackageAsItWas)
{
    const auto shared = [](char picture) {
        ContentRootAsset art = AssetOf("asset://hall.png", RepeatedBytes(10, picture));
        art.Entry.Type = AssetType::Texture;
        const std::vector<PackageGroup> groups = DefaultPackageGroups();
        MemoryPackage package;
        std::string error;
        EXPECT_TRUE(WritePackage(ContentsOfGroup({ { AssetOfKind("asset://a.sdata", AssetType::Data), art } }, groups,
                                                 kSharedPackageGroup),
                                 kDefaultPackageVolumeBytes, package, error)) << error;
        return package.Volumes;
    };
    EXPECT_EQ(shared('a'), shared('b'));
}
