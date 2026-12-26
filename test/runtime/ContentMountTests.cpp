#include <assets/cook/ContentManifestCook.h>
#include <assets/runtime/ContentMount.h>
#include <assets/runtime/ContentVocabulary.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetRegistry.h>
#include <core/assets/LooseFile.h>
#include <core/io/FileBytes.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <physics/CollisionFile.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/serialization/SceneSerializer.h>
#include "../support/CapturedLog.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <memory>
#include <span>
#include <string>
#include <vector>

// A root with one asset of each way there is to be one: authored, cooked from a
// source the index names, and lying in the cook cache with no source.
namespace
{
    constexpr std::string_view kAuthoredPath = "asset://materials/dev.smat";
    constexpr std::string_view kSourcelessPath = "asset://meshes/box.smesh";
    constexpr std::string_view kImportedPath = "asset://textures/wall.png";
    constexpr std::string_view kAbstractPath = "asset://effects/base.sdata";

    void WriteFile(const std::filesystem::path& path, std::string_view text)
    {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream out(path, std::ios::binary);
        out << text;
    }

    class ContentRoot
    {
    public:
        explicit ContentRoot(std::string_view name)
            : Root(std::filesystem::temp_directory_path() / ("sencha-content-mount-" + std::string(name)))
        {
            std::filesystem::remove_all(Root);
            WriteFile(Root / "materials/dev.smat", R"({"id": "00000000000000aa", "version": 2})");
            WriteFile(Root / "effects/base.sdata", R"({"type": "effect.definition", "version": 1, "abstract": true})");
            WriteFile(Root / ".cooked/meshes/box.smesh", "");
            WriteFile(Root / ".cooked/textures/wall.png.stex", "");
            WriteFile(Root / ".cooked/index.json", R"({ "version": 11, "sources": [
                { "source": "textures/wall.png", "id": "00000000000000c1", "input_fingerprint": "0000000000000001",
                  "cook_identity": "0000000000000002", "artifacts": [
                  { "path": "asset://textures/wall.png", "file": ".cooked/textures/wall.png.stex", "type": "Texture",
                    "hash": "0000000000000007", "id": "00000000000000c1" } ] } ] })");
        }
        ~ContentRoot()
        {
            std::error_code ec;
            std::filesystem::remove_all(Root, ec);
        }

        [[nodiscard]] ContentRootPaths Paths() const { return ResolveContentRoot(Root); }
        [[nodiscard]] std::filesystem::path Manifest() const { return Paths().Cooked / kContentManifestFileName; }

    private:
        std::filesystem::path Root;
    };

    // As a dedicated host composes one: no graphics, so no cache holds a mesh.
    struct HeadlessStack
    {
        HeadlessStack()
            : Log(Logging.AddSink<CapturedLog>())
            , Assets(Logging, Serializers)
        {
            RegisterEngineSceneSerializers(Serializers);
        }

        ContentMountResult Mount(const ContentRoot& root)
        {
            return MountContentRoot(root.Paths(), Assets);
        }
        void ListAndMount(const ContentRoot& root)
        {
            EXPECT_TRUE(RefreshContentManifest(root.Paths().Authored, Logging.GetLogger<HeadlessStack>()));
            EXPECT_EQ(Mount(root).Error, "");
        }

        LoggingProvider Logging;
        CapturedLog& Log;
        ComponentSerializerRegistry Serializers;
        RuntimeAssets Assets;
    };

    class CountedContent final : public IAssetContent
    {
    public:
        [[nodiscard]] bool Read(std::vector<std::byte>&) const override
        {
            ++Reads;
            return false;
        }
        mutable int Reads = 0;
    };
}

TEST(ContentMount, ResolveNamesTheCookCacheBesideTheAuthoredRoot)
{
    const ContentRootPaths paths = ResolveContentRoot("content");
    EXPECT_EQ(paths.Authored, std::filesystem::path("content"));
    EXPECT_EQ(paths.Cooked, std::filesystem::path("content") / ".cooked");
}

TEST(ContentMount, RegistersEachAssetUnderItsPathAndItsId)
{
    const ContentRoot root("each");
    HeadlessStack stack;
    stack.ListAndMount(root);

    const AssetRegistry& registry = stack.Assets.Registry;
    ASSERT_NE(registry.FindByPath(kAuthoredPath), nullptr);
    EXPECT_EQ(registry.FindByPath(kAuthoredPath)->Id, AssetId{ 0xaa });
    ASSERT_NE(registry.FindByPath(kSourcelessPath), nullptr);
    EXPECT_EQ(registry.FindByPath(kSourcelessPath)->Id, AssetIdOfPath(kSourcelessPath));
    ASSERT_NE(registry.FindByPath(kImportedPath), nullptr);
    EXPECT_EQ(registry.FindByPath(kImportedPath)->Id, AssetId{ 0xc1 });
    EXPECT_EQ(LooseFileOf(*registry.FindByPath(kImportedPath)), root.Paths().Cooked / "textures/wall.png.stex");
    ASSERT_NE(registry.FindByPath(kAbstractPath), nullptr);
    EXPECT_EQ(registry.FindByPath(kAbstractPath)->Data,
              (DataAssetHeader{ .Subtype = "effect.definition", .Abstract = true }));
    EXPECT_EQ(registry.Records().size(), 4u) << "a cooked file is not listed beside the source it came from";
}

// With every listed file gone, only the manifest can have said what the assets are; and a
// file it does not list is not looked for.
TEST(ContentMount, ReadsTheManifestAndNothingElse)
{
    const ContentRoot root("cold");
    HeadlessStack warm;
    warm.ListAndMount(root);

    const std::vector<std::byte> manifest = [&] {
        std::vector<std::byte> bytes;
        EXPECT_TRUE(ReadFileBytes(root.Manifest(), bytes));
        return bytes;
    }();
    std::filesystem::remove_all(root.Paths().Authored);
    WriteFile(root.Manifest(), std::string_view(reinterpret_cast<const char*>(manifest.data()), manifest.size()));
    WriteFile(root.Paths().Authored / "materials/unlisted.smat", "{}");

    HeadlessStack cold;
    EXPECT_EQ(cold.Mount(root).Error, "");
    ASSERT_EQ(cold.Assets.Registry.Records().size(), warm.Assets.Registry.Records().size());
    for (const auto& [path, record] : warm.Assets.Registry.Records())
    {
        const AssetRecord* listed = cold.Assets.Registry.FindByPath(path);
        ASSERT_NE(listed, nullptr) << path;
        EXPECT_EQ(listed->Type, record.Type) << path;
        EXPECT_EQ(listed->Id, record.Id) << path;
        EXPECT_EQ(listed->ContentHash, record.ContentHash) << path;
        EXPECT_EQ(listed->Data, record.Data) << path;
        EXPECT_EQ(LooseFileOf(*listed), LooseFileOf(record)) << path;
    }
}

// Startup asks of every data asset what kind it is; the registry answers without opening one.
TEST(ContentMount, DeclaringContentOpensNoDataAssetItDoesNotDeclare)
{
    HeadlessStack stack;
    const auto content = std::make_shared<CountedContent>();
    AssetRecord other{ .Type = AssetType::Data, .SourceKind = AssetSourceKind::File, .Path = "asset://other.sdata",
                       .Content = content };
    other.Data.Subtype = "movement.profile";
    ASSERT_TRUE(stack.Assets.Registry.Register(other));

    World world;
    world.AddResource<GameplayTagRegistry>();
    std::vector<std::string> errors;
    DeclareContentVocabulary(stack.Assets, world, ContentVocabularyReload::Once, errors);
    EXPECT_TRUE(errors.empty());
    EXPECT_EQ(content->Reads, 0);
}

TEST(ContentMount, ARootWithNoManifestSaysToCookIt)
{
    const ContentRoot root("unlisted");
    HeadlessStack stack;
    const ContentMountResult mounted = stack.Mount(root);
    EXPECT_NE(mounted.Error.find("cook the project"), std::string::npos) << mounted.Error;
    EXPECT_TRUE(stack.Assets.Registry.Records().empty());
    ASSERT_EQ(stack.Log.Errors().size(), 1u);
    EXPECT_NE(stack.Log.Errors().front().find(root.Paths().Authored.generic_string()), std::string::npos);
}

TEST(ContentMount, ADamagedManifestMountsNothingAndIsReported)
{
    const ContentRoot root("damaged");
    WriteFile(root.Manifest(), "not a manifest");
    HeadlessStack stack;
    EXPECT_FALSE(stack.Mount(root).Error.empty());
    EXPECT_TRUE(stack.Assets.Registry.Records().empty());
    EXPECT_EQ(stack.Log.Errors().size(), 1u);
}

TEST(ContentMount, ARootPastTheLastMountIsReportedAndMountsNothing)
{
    const ContentRoot root("too-many");
    HeadlessStack stack;
    while (stack.Assets.Registry.Mounts().size() <= kMaxContentMounts)
        (void)stack.Assets.Registry.AddMount("root" + std::to_string(stack.Assets.Registry.Mounts().size()));
    LoggingProvider logging;
    ASSERT_TRUE(RefreshContentManifest(root.Paths().Authored, logging.GetLogger<ContentManifestEntry>()));
    EXPECT_NE(stack.Mount(root).Error.find("256 content roots are mounted"), std::string::npos);
    EXPECT_TRUE(stack.Assets.Registry.Records().empty());
}

// Found by the version each file says, so nobody has to try to load it.
TEST(ContentMount, AssetsInAnotherFormatAreCountedAndStillMounted)
{
    const ContentRoot root("formats");
    WriteFile(root.Paths().Authored / "materials/dev.smat", R"({"id": "00000000000000aa", "version": 1})");
    constexpr std::byte kShape{ 0x5a };
    std::vector<std::byte> collision = EncodeCollisionFile(std::span(&kShape, 1));
    std::filesystem::create_directories(root.Paths().Cooked / "levels");
    ASSERT_TRUE(WriteFileBytes(root.Paths().Cooked / "levels/same.scol", collision));
    collision[kCollisionBackendBytes - 1] ^= std::byte{ 1 };
    ASSERT_TRUE(WriteFileBytes(root.Paths().Cooked / "levels/other.scol", collision));

    HeadlessStack stack;
    ASSERT_TRUE(RefreshContentManifest(root.Paths().Authored, stack.Logging.GetLogger<HeadlessStack>()));
    const ContentMountResult mounted = stack.Mount(root);
    EXPECT_EQ(mounted.Unreadable, (std::vector<std::string>{ "asset://levels/other.scol", std::string(kAuthoredPath) }));
    EXPECT_EQ(mounted.Assets, 6u);
    EXPECT_TRUE(stack.Assets.Registry.Contains("asset://levels/other.scol"));
    EXPECT_EQ(stack.Log.Count(LogLevel::Error, "2 assets in a format this build does not read"), 1u);
}

// A kind whose files state a version has to say which it reads, or a mount could never tell.
TEST(ContentMount, EveryVersionedKindStatesTheFormatsItReads)
{
    const HeadlessStack stack;
    for (const AssetKindRegistration& kind : stack.Assets.Assets.Kinds().Entries())
    {
        const bool versioned = kind.Type != AssetType::Data && kind.Type != AssetType::CompressedAudio;
        EXPECT_EQ(kind.Reads.Reads({ .Version = 1'000'000 }), !versioned) << kind.Name;
    }
}

// The engine's content mounts first and a game's after it, so the game's copy is
// the one read, whatever else the two hold.
TEST(ContentMount, ALaterRootReplacesAnEarlierOnes)
{
    const ContentRoot engine("under");
    const ContentRoot game("over");
    HeadlessStack stack;
    stack.ListAndMount(engine);
    stack.ListAndMount(game);

    const AssetRegistry& registry = stack.Assets.Registry;
    for (const std::string_view path : { kAuthoredPath, kSourcelessPath, kImportedPath })
    {
        const AssetRecord* read = registry.FindByPath(path);
        ASSERT_NE(read, nullptr) << path;
        EXPECT_EQ(read->Mount, registry.MountHolding(game.Paths().Authored)) << path;
        EXPECT_EQ(registry.HoldersOf(path).size(), 2u) << path;
    }
}

TEST(ContentMount, AnEntryTakesThePlaceOfTheAssetItOverrides)
{
    const ContentRoot engine("overridden");
    const ContentRoot mod("overriding");
    HeadlessStack stack;
    stack.ListAndMount(engine);
    ASSERT_TRUE(WriteFileBytes(mod.Manifest(), EncodeContentManifest({ { .Path = "asset://mine/wall.png",
                                                                         .Type = AssetType::Texture,
                                                                         .Overrides = AssetId{ 0xc1 },
                                                                         .Blob = "mine/wall.stex" } })));
    ASSERT_EQ(stack.Mount(mod).Error, "");

    const AssetRecord* read = stack.Assets.Registry.FindByPath(kImportedPath);
    ASSERT_NE(read, nullptr);
    EXPECT_EQ(LooseFileOf(*read), mod.Paths().Authored / "mine/wall.stex");
    EXPECT_FALSE(stack.Assets.Registry.Contains("asset://mine/wall.png"));
}

TEST(ContentMount, MountingAgainTakesUpWhatTheNextCookListed)
{
    const ContentRoot root("again");
    HeadlessStack stack;
    stack.ListAndMount(root);
    WriteFile(root.Paths().Authored / "effects/base.sdata", R"({"type": "item.definition", "version": 1})");
    WriteFile(root.Paths().Authored / "materials/new.smat", R"({"version": 2})");
    stack.ListAndMount(root);

    EXPECT_EQ(stack.Assets.Registry.FindByPath(kAbstractPath)->Data, (DataAssetHeader{ .Subtype = "item.definition" }));
    EXPECT_TRUE(stack.Assets.Registry.Contains("asset://materials/new.smat"));
    EXPECT_EQ(stack.Log.Warnings(), std::vector<std::string>{});
}
