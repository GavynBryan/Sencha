// What a game sees of a content root is the same whether the root is a folder or a package made of it.

#include "../support/CapturedLog.h"
#include "../support/CookedContent.h"
#include "../support/MemoryPackage.h"
#include "../support/PackageFiles.h"
#include "../support/TemporaryFolder.h"

#include <assets/package/PackageFormat.h>
#include <assets/package/PackageReader.h>
#include <assets/runtime/ContentMount.h>
#include <assets/runtime/ContentRoot.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetContent.h>
#include <core/assets/AssetLease.h>
#include <core/assets/AssetRegistry.h>
#include <core/assets/ContentFolder.h>
#include <core/assets/LooseFile.h>
#include <core/io/FileBytes.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace
{
    constexpr std::string_view kMaterial = "asset://materials/wall.smat";
    constexpr std::string_view kTexture = "asset://textures/wall.stex";

    struct HeadlessGame
    {
        HeadlessGame()
            : Log(Logging.AddSink<CapturedLog>())
            , Assets(Logging, Serializers)
        {
            RegisterEngineSceneSerializers(Serializers);
        }

        [[nodiscard]] std::string BytesOf(std::string_view path, std::string& error) const
        {
            std::vector<std::byte> bytes;
            const AssetRecord* record = Assets.Registry.FindByPath(path);
            if (record == nullptr)
                error = "not mounted";
            else if (ReadAssetBytes(*record, bytes, error))
                error.clear();
            return { reinterpret_cast<const char*>(bytes.data()), bytes.size() };
        }

        LoggingProvider Logging;
        CapturedLog& Log;
        ComponentSerializerRegistry Serializers;
        RuntimeAssets Assets;
    };

    // A root of a material and the picture it is made of, with `mark` in the bytes of each.
    void WriteWall(const TemporaryFolder& root, std::string_view mark)
    {
        root.Write("materials/wall.smat",
                   std::string(R"({ "id": "00000000000000aa", "version": 2, "surface": "surface.)") + std::string(mark)
                       + R"(", "base_color_texture": "asset://textures/wall.stex" })");
        root.Write(".cooked/textures/wall.stex", std::string("picture ") + std::string(mark));
        LoggingProvider logging;
        ASSERT_TRUE(RefreshContentManifest(root.Folder, logging.GetLogger<TemporaryFolder>()));
    }

    void WriteWallPackage(const TemporaryFolder& root, const std::filesystem::path& file)
    {
        WritePackageFile(file, { .Runs = LaidOut(root.Folder) });
    }
}

TEST(PackageMount, TheLogSaysWhichBuildAPackageIsFor)
{
    const TemporaryFolder root;
    WriteWall(root, "one");
    const std::filesystem::path told = root.Folder / "told.spak";
    const std::filesystem::path untold = root.Folder / "untold.spak";
    WritePackageFile(told, { .Runs = LaidOut(root.Folder), .Build = "9f3c21a" });
    WriteWallPackage(root, untold);

    HeadlessGame game;
    EXPECT_EQ(MountContentRoot(told, game.Assets).Assets, 2u);
    EXPECT_EQ(MountContentRoot(untold, game.Assets).Assets, 2u);
    EXPECT_EQ(game.Log.Count(LogLevel::Info, "told.spak' (2 assets, build 9f3c21a)"), 1u);
    EXPECT_EQ(game.Log.Count(LogLevel::Info, "untold.spak' (2 assets)"), 1u);
}

TEST(PackageMount, APackageMountsWhatTheFolderItWasMadeOfDoes)
{
    const TemporaryFolder root;
    const TemporaryFolder shipped;
    WriteWall(root, "brick");
    root.Write("effects/base.sdata", R"({ "type": "effect.definition", "version": 1, "abstract": true })");
    LoggingProvider logging;
    ASSERT_TRUE(RefreshContentManifest(root.Folder, logging.GetLogger<TemporaryFolder>()));
    WriteWallPackage(root, shipped.Folder / "game.spak");

    HeadlessGame loose;
    HeadlessGame packaged;
    const ContentMountResult fromFolder = MountContentRoot(root.Folder, loose.Assets);
    const ContentMountResult fromPackage = MountContentRoot(shipped.Folder / "game.spak", packaged.Assets);
    EXPECT_EQ(fromPackage.Error, "");
    EXPECT_EQ(fromPackage.Assets, fromFolder.Assets);
    EXPECT_EQ(fromPackage.Unreadable, fromFolder.Unreadable);
    ASSERT_EQ(fromFolder.Assets, 3u);
    ASSERT_EQ(packaged.Assets.Registry.Records().size(), loose.Assets.Registry.Records().size());
    for (const auto& [path, record] : loose.Assets.Registry.Records())
    {
        const AssetRecord* same = packaged.Assets.Registry.FindByPath(path);
        ASSERT_NE(same, nullptr) << path;
        EXPECT_EQ(same->Type, record.Type) << path;
        EXPECT_EQ(same->Id, record.Id) << path;
        EXPECT_EQ(same->ContentHash, record.ContentHash) << path;
        EXPECT_EQ(same->Data, record.Data) << path;
        EXPECT_TRUE(LooseFileOf(*same).empty()) << path;
        std::string error;
        EXPECT_EQ(packaged.BytesOf(path, error), loose.BytesOf(path, error)) << path << error;
    }
}

TEST(PackageMount, FoldersAndPackagesReplaceEachOthersAssetsInMountOrder)
{
    const TemporaryFolder base;
    const TemporaryFolder mod;
    const TemporaryFolder shipped;
    WriteWall(base, "base");
    WriteWall(mod, "mod");
    WriteWallPackage(base, shipped.Folder / "base.spak");
    WriteWallPackage(mod, shipped.Folder / "mod.spak");

    for (const std::filesystem::path& under : { base.Folder, shipped.Folder / "base.spak" })
        for (const std::filesystem::path& over : { mod.Folder, shipped.Folder / "mod.spak" })
        {
            HeadlessGame game;
            EXPECT_EQ(MountContentRoot(under, game.Assets).Error, "");
            EXPECT_EQ(MountContentRoot(over, game.Assets).Error, "");
            std::string error;
            EXPECT_EQ(game.BytesOf(kTexture, error), "picture mod") << under << over << error;
            EXPECT_EQ(game.Assets.Registry.HoldersOf(kTexture).size(), 2u);
        }
}

TEST(PackageMount, WhatAnUnmountedGroupHoldsIsKnownAndSaysWhyItCannotBeRead)
{
    const TemporaryFolder root;
    const TemporaryFolder shipped;
    WriteWall(root, "brick");
    PackageByGroup(root.Folder, DefaultPackageGroups(), shipped.Folder);

    HeadlessGame server;
    EXPECT_EQ(MountContentRoot(shipped.Folder / "shared.spak", server.Assets).Assets, 1u);
    const AssetRecord* picture = server.Assets.Registry.FindByPath(kTexture);
    ASSERT_NE(picture, nullptr);
    EXPECT_EQ(picture->Type, AssetType::Texture);
    EXPECT_FALSE(server.Assets.Registry.Records().contains(std::string(kTexture))) << "it is not something to list or watch";
    EXPECT_TRUE(server.Assets.Registry.HoldersOf(kTexture).empty());
    std::string error;
    (void)server.BytesOf(kTexture, error);
    EXPECT_NE(error.find("'client'"), std::string::npos) << error;
    EXPECT_EQ(server.Log.Errors(), std::vector<std::string>{});
}

TEST(PackageMount, TheGroupsOfAGameMountInEitherOrder)
{
    const TemporaryFolder root;
    const TemporaryFolder shipped;
    WriteWall(root, "brick");
    PackageByGroup(root.Folder, DefaultPackageGroups(), shipped.Folder);

    for (const std::vector<const char*>& order : std::vector<std::vector<const char*>>{ { "shared", "client" },
                                                                                        { "client", "shared" } })
    {
        HeadlessGame game;
        for (const char* group : order)
            EXPECT_EQ(MountContentRoot(shipped.Folder / (std::string(group) + ".spak"), game.Assets).Error, "");
        std::string error;
        EXPECT_EQ(game.BytesOf(kTexture, error), "picture brick") << order[0] << error;
        EXPECT_NE(game.BytesOf(kMaterial, error), "") << error;
        EXPECT_EQ(game.Assets.Registry.HoldersOf(kTexture).size(), 1u);
    }
}

// A mod that lists a picture its own client package holds does not hide the game's until that is mounted.
TEST(PackageMount, AListedAssetHidesNoneThatIsThere)
{
    const TemporaryFolder base;
    const TemporaryFolder mod;
    const TemporaryFolder shipped;
    WriteWall(base, "base");
    WriteWall(mod, "mod");
    PackageByGroup(mod.Folder, DefaultPackageGroups(), shipped.Folder);

    HeadlessGame game;
    (void)MountContentRoot(base.Folder, game.Assets);
    (void)MountContentRoot(shipped.Folder / "shared.spak", game.Assets);
    std::string error;
    EXPECT_EQ(game.BytesOf(kTexture, error), "picture base") << error;
    (void)MountContentRoot(shipped.Folder / "client.spak", game.Assets);
    EXPECT_EQ(game.BytesOf(kTexture, error), "picture mod") << error;
}

TEST(PackageMount, APackageThatIsNotThereOrIsCutShortMountsNothingAndIsReported)
{
    const TemporaryFolder root;
    const TemporaryFolder shipped;
    WriteWall(root, "brick");
    const std::filesystem::path file = shipped.Folder / "game.spak";
    for (const bool there : { false, true })
    {
        if (there)
        {
            WriteWallPackage(root, file);
            std::filesystem::resize_file(file, std::filesystem::file_size(file) - 1);
        }
        HeadlessGame game;
        EXPECT_FALSE(MountContentRoot(file, game.Assets).Error.empty());
        EXPECT_TRUE(game.Assets.Registry.Records().empty());
        ASSERT_EQ(game.Log.Errors().size(), 1u);
        EXPECT_NE(game.Log.Errors()[0].find("game.spak"), std::string::npos);
    }
}

TEST(PackageMount, ADamagedAssetIsNamedOnceWithWhatIsWrongAndTheRestLoad)
{
    const TemporaryFolder root;
    const TemporaryFolder shipped;
    WriteWall(root, "brick");
    root.Write("materials/other.smat", R"({ "version": 2 })");
    LoggingProvider logging;
    ASSERT_TRUE(RefreshContentManifest(root.Folder, logging.GetLogger<TemporaryFolder>()));
    const std::filesystem::path file = shipped.Folder / "game.spak";
    WriteWallPackage(root, file);

    std::string error;
    const std::shared_ptr<const PackageReader> package = PackageReader::OpenFiles(file, error);
    ASSERT_NE(package, nullptr) << error;
    const auto entry = std::ranges::find(package->Entries(), kMaterial, &ContentManifestEntry::Path);
    std::vector<std::byte> bytes;
    ASSERT_TRUE(ReadFileBytes(file, bytes));
    MemoryPackage damaged;
    damaged.Volumes = { bytes };
    bytes[damaged.Table().Blobs[PackageBlobOf(*entry)->Value].Offset] ^= std::byte{ 1 };
    ASSERT_TRUE(WriteFileBytes(file, bytes));

    HeadlessGame game;
    EXPECT_EQ(MountContentRoot(file, game.Assets).Error, "");
    const AssetLease standIn = game.Assets.Assets.LoadLease(kMaterial, AssetType::Material);
    EXPECT_EQ(game.Log.Count(LogLevel::Error, kMaterial), 1u);
    EXPECT_FALSE(ReadAssetBytes(*game.Assets.Registry.FindByPath(kMaterial), bytes, error));
    EXPECT_EQ(game.Log.Count(LogLevel::Error, error), 1u) << error;
    EXPECT_TRUE(game.BytesOf("asset://materials/other.smat", error).starts_with("{")) << error;
}

// A package built again over the one a game has open is a new file; what the game had is still read from the old.
TEST(PackageMount, MountingAPackageThatWasBuiltAgainReadsTheNewOneWhileOthersFinishTheOld)
{
    const TemporaryFolder root;
    const TemporaryFolder shipped;
    const std::filesystem::path file = shipped.Folder / "game.spak";
    root.Write(".cooked/textures/same.stex", "the same picture");
    WriteWall(root, "old");
    WriteWallPackage(root, file);
    HeadlessGame game;
    EXPECT_EQ(MountContentRoot(file, game.Assets).Error, "");
    const AssetRecord held = *game.Assets.Registry.FindByPath(kTexture);
    const AssetRecord heldSame = *game.Assets.Registry.FindByPath("asset://textures/same.stex");

    int oldReads = 0;
    {
        std::jthread reader([&] {
            for (int i = 0; i < 200; ++i)
            {
                std::vector<std::byte> bytes;
                std::string error;
                oldReads += ReadAssetBytes(held, bytes, error) && bytes.size() == std::string_view("picture old").size();
            }
        });
        // What has not changed stands elsewhere in the new file.
        root.Write(".cooked/textures/first.stex", std::string(5000, 'n'));
        WriteWall(root, "new");
        WriteWallPackage(root, file);
        EXPECT_EQ(MountContentRoot(file, game.Assets).Error, "");
    }
    EXPECT_EQ(oldReads, 200);
    std::string error;
    std::vector<std::byte> old;
    EXPECT_TRUE(ReadAssetBytes(held, old, error)) << error;
    EXPECT_EQ(old.size(), std::string_view("picture old").size());
    EXPECT_EQ(game.BytesOf(kTexture, error), "picture new") << error;
    EXPECT_NE(game.BytesOf(kMaterial, error).find("surface.new"), std::string::npos) << error;
    EXPECT_EQ(game.BytesOf("asset://textures/same.stex", error), "the same picture") << error;
    EXPECT_NE(game.Assets.Registry.FindByPath("asset://textures/same.stex")->Content, heldSame.Content)
        << "it is still read out of the package that was replaced";
}
