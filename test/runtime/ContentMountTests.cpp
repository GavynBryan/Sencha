#include <assets/runtime/ContentMount.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetRegistry.h>
#include <core/assets/LooseFile.h>
#include <core/logging/LoggingProvider.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/serialization/SceneSerializer.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>

//=============================================================================
// Mounting a content root: the two steps a runtime host runs back to back and
// the editor runs with an import between them. The fixture is a root with one
// authored asset, one cooked artifact the physical scan can key by location,
// one the index alone can key (a cooked texture still serving its source
// virtual path).
//=============================================================================
namespace
{
    constexpr std::string_view kAuthoredPath = "asset://materials/dev.smat";
    constexpr std::string_view kCookedScannedPath = "asset://meshes/box.smesh";
    constexpr std::string_view kIndexOnlyPath = "asset://textures/wall.png";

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
        {
            Root = std::filesystem::temp_directory_path()
                   / ("sencha-content-mount-" + std::string(name));
            std::filesystem::remove_all(Root);

            WriteFile(Root / "materials" / "dev.smat", "{}");
            // Inside the cook cache, where the authored scan never descends and
            // the cooked scan keys it by its location under that root.
            WriteFile(Root / ".cooked" / "meshes" / "box.smesh", "");
            WriteFile(Root / ".cooked" / "textures" / "wall.stex", "");
            WriteFile(Root / ".cooked" / "index.json", R"({
              "sources": [
                { "artifacts": [
                  { "path": "asset://textures/wall.png",
                    "file": ".cooked/textures/wall.stex",
                    "type": "Texture" }
                ] }
              ]
            })");

        }

        ~ContentRoot()
        {
            std::error_code ec;
            std::filesystem::remove_all(Root, ec);
        }

        [[nodiscard]] ContentRootPaths Paths() const { return ResolveContentRoot(Root); }

    private:
        std::filesystem::path Root;
    };

    // A stack composed the way a dedicated host composes one: no graphics, so
    // no cache holds a mesh, but every kind is still classified and registered.
    struct HeadlessStack
    {
        HeadlessStack()
            : Assets(Logging, Serializers)
        {
            RegisterEngineSceneSerializers(Serializers);
        }

        [[nodiscard]] Logger& Log() { return Logging.GetLogger<HeadlessStack>(); }

        LoggingProvider Logging;
        ComponentSerializerRegistry Serializers;
        RuntimeAssets Assets;
    };
}

TEST(ContentMount, ResolveNamesTheCookCacheBesideTheAuthoredRoot)
{
    const ContentRootPaths paths = ResolveContentRoot("content");
    EXPECT_EQ(paths.Authored, std::filesystem::path("content"));
    EXPECT_EQ(paths.Cooked, std::filesystem::path("content") / ".cooked");
}

// The scan alone registers what physical layout can key, and nothing else. The
// separation is what lets the editor cook on demand before the index is read.
TEST(ContentMount, ScanRegistersAuthoredAndCookedFilesButNotTheIndex)
{
    const ContentRoot root("scan");
    HeadlessStack stack;

    ScanContentRoot(root.Paths(), stack.Assets);

    EXPECT_TRUE(stack.Assets.Registry.Contains(std::string(kAuthoredPath)));
    EXPECT_TRUE(stack.Assets.Registry.Contains(std::string(kCookedScannedPath)));
    EXPECT_FALSE(stack.Assets.Registry.Contains(std::string(kIndexOnlyPath)));

    // The asset states no id, so it has the id of where it is.
    const AssetRecord* record =
        stack.Assets.Registry.FindByPath(std::string(kAuthoredPath));
    ASSERT_NE(record, nullptr);
    EXPECT_EQ(record->Id, AssetIdOfPath(kAuthoredPath));
}

// An asset that states its id keeps it wherever it now is: a document at its
// root, any other file in its sidecar.
TEST(ContentMount, AnAssetGoesByTheIdItStates)
{
    const ContentRoot root("stated");
    WriteFile(root.Paths().Authored / "materials" / "moved.smat", R"({"id": "00000000000000aa", "version": 2})");
    WriteFile(root.Paths().Authored / "meshes" / "baked.smesh", "");
    WriteFile(root.Paths().Authored / "meshes" / "baked.smesh.meta", R"({"id": "00000000000000bb"})");
    HeadlessStack stack;

    ScanContentRoot(root.Paths(), stack.Assets);

    ASSERT_NE(stack.Assets.Registry.FindById(AssetId{ 0xaa }), nullptr);
    EXPECT_EQ(stack.Assets.Registry.FindById(AssetId{ 0xaa })->Path, "asset://materials/moved.smat");
    ASSERT_NE(stack.Assets.Registry.FindById(AssetId{ 0xbb }), nullptr);
    EXPECT_EQ(stack.Assets.Registry.FindById(AssetId{ 0xbb })->Path, "asset://meshes/baked.smesh");
}

TEST(ContentMount, CookedRegistrationAddsTheIndexEntries)
{
    const ContentRoot root("cooked");
    HeadlessStack stack;

    ScanContentRoot(root.Paths(), stack.Assets);
    RegisterCookedContent(root.Paths(), stack.Assets);

    EXPECT_TRUE(stack.Assets.Registry.Contains(std::string(kIndexOnlyPath)));

    const AssetRecord* record =
        stack.Assets.Registry.FindByPath(std::string(kAuthoredPath));
    ASSERT_NE(record, nullptr);
    EXPECT_EQ(record->Id, AssetIdOfPath(kAuthoredPath));
}

// A cooked artifact goes by the id its index names, whether the scan or the
// index registered it.
TEST(ContentMount, CookedArtifactsGoByTheIdsTheIndexNames)
{
    const ContentRoot root("cookedids");
    WriteFile(root.Paths().Cooked / "index.json", R"({
      "sources": [
        { "artifacts": [
          { "path": "asset://textures/wall.png", "id": "00000000000000c1",
            "file": ".cooked/textures/wall.stex", "type": "Texture" },
          { "path": "asset://meshes/box.smesh", "id": "00000000000000c2",
            "file": ".cooked/meshes/box.smesh", "type": "StaticMesh" }
        ] }
      ]
    })");
    HeadlessStack stack;

    MountContentRoot(root.Paths(), stack.Assets);

    EXPECT_EQ(stack.Assets.Registry.FindByPath(std::string(kIndexOnlyPath))->Id, AssetId{ 0xc1 });
    EXPECT_EQ(stack.Assets.Registry.FindByPath(std::string(kCookedScannedPath))->Id, AssetId{ 0xc2 });
}

// The editor runs the two steps with an import between them; a runtime host
// runs them back to back. With nothing to import they must agree, or the
// viewport the editor calls WYSIWYG is resolving against a different registry
// than the runtime does.
TEST(ContentMount, MountEqualsScanThenRegister)
{
    const ContentRoot root("equal");
    HeadlessStack stepwise;
    HeadlessStack mounted;

    ScanContentRoot(root.Paths(), stepwise.Assets);
    RegisterCookedContent(root.Paths(), stepwise.Assets);
    MountContentRoot(root.Paths(), mounted.Assets);

    ASSERT_EQ(stepwise.Assets.Registry.Records().size(),
              mounted.Assets.Registry.Records().size());
    for (const auto& [path, record] : stepwise.Assets.Registry.Records())
    {
        const AssetRecord* other = mounted.Assets.Registry.FindByPath(path);
        ASSERT_NE(other, nullptr) << path;
        EXPECT_EQ(other->Type, record.Type) << path;
        EXPECT_EQ(other->Id, record.Id) << path;
        EXPECT_EQ(LooseFileOf(*other), LooseFileOf(record)) << path;
    }
}

// The engine's content mounts first and a game's after it, so the game's copy is
// the one read, whatever else the two hold.
TEST(ContentMount, ALaterRootReplacesAnEarlierOnes)
{
    const ContentRoot engine("under");
    const ContentRoot game("over");
    HeadlessStack stack;

    MountContentRoot(engine.Paths(), stack.Assets);
    MountContentRoot(game.Paths(), stack.Assets);

    AssetRegistry& registry = stack.Assets.Registry;
    for (const std::string_view path : { kAuthoredPath, kCookedScannedPath, kIndexOnlyPath })
    {
        const AssetRecord* read = registry.FindByPath(path);
        ASSERT_NE(read, nullptr) << path;
        EXPECT_EQ(read->Mount, registry.MountHolding(game.Paths().Authored)) << path;
        EXPECT_EQ(registry.HoldersOf(path).size(), 2u) << path;
    }
}

// The editor cooks a file into the root it belongs to while a later one replaces it.
TEST(ContentMount, ACookedFileJoinsTheMountItWasWrittenInto)
{
    const ContentRoot engine("cookunder");
    const ContentRoot game("cookover");
    HeadlessStack stack;
    MountContentRoot(engine.Paths(), stack.Assets);
    MountContentRoot(game.Paths(), stack.Assets);

    const std::filesystem::path cooked = engine.Paths().Cooked / "meshes" / "new.smesh";
    WriteFile(cooked, "");
    MountCookedFile(engine.Paths(), stack.Assets, cooked);

    const AssetRecord* record = stack.Assets.Registry.FindByPath("asset://meshes/new.smesh");
    ASSERT_NE(record, nullptr);
    EXPECT_EQ(record->Mount, stack.Assets.Registry.MountHolding(engine.Paths().Authored));
}
