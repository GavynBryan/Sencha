// A resident data asset follows its document's latest committed version, never a
// preview, never a version the document has since moved past, and never by waiting.

#include "data/DataDocument.h"
#include "data/DataResidentSync.h"
#include "../support/LooseContent.h"

#include <anim/AnimFactSchema.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetRegistry.h>
#include <core/assets/LooseFile.h>
#include <core/json/JsonParser.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <optional>
#include <iterator>
#include <random>

namespace
{
    constexpr std::string_view kGame = "asset://animation/game.facts.sdata";
    constexpr std::string_view kOther = "asset://animation/other.facts.sdata";

    struct ResidentFacts : testing::Test
    {
        std::filesystem::path Root = std::filesystem::temp_directory_path()
            / ("sencha_data_resident_sync_" + std::to_string(std::random_device{}()));
        LoggingProvider Logging;
        ComponentSerializerRegistry Serializers;
        RuntimeAssets Assets{ Logging, Serializers };
        DataResidentSync Sync{ Assets, [this](std::string_view path) { return DataSourceRoot{ FileRoot(path), {} }; } };
        std::unique_ptr<DataDocument> Game;
        std::unique_ptr<DataDocument> Other;

        void SetUp() override
        {
            std::filesystem::create_directories(Root / "animation");
            Write("base.facts.sdata", "", "Grounded");
            Write("game.facts.sdata", "asset://animation/base.facts.sdata", "Crouched");
            Write("other.facts.sdata", "", "Wet");
            std::ofstream(Root / "animation" / "game.rig.sdata")
                << R"({ "type": "animation.rig", "version": 1, "data": { "facts": "asset://animation/game.facts.sdata",
                        "layers": [ { "name": "anim.layer.base" } ] } })";
            (void)ScanAssetsDirectory(Root.generic_string(), Assets.Registry, Assets.Assets.Kinds());
            Game = Open(kGame);
            Other = Open(kOther);
        }

        void TearDown() override
        {
            Sync.Forget(*Game);
            Sync.Forget(*Other);
            std::error_code ec;
            std::filesystem::remove_all(Root, ec);
        }

        [[nodiscard]] static std::string Envelope(std::string_view extends, std::string_view slot)
        {
            const std::string extendsField = extends.empty() ? "" : "\"extends\": \"" + std::string(extends) + "\", ";
            return R"({ "type": "animation.fact_schema", "version": 2, )" + extendsField
                + R"("data": { "slots": [ { "name": ")" + std::string(slot) + R"(", "kind": "bool" } ] } })";
        }

        void Write(const std::string& name, std::string_view extends, std::string_view slot) const
        {
            std::ofstream(Root / "animation" / name, std::ios::trunc) << Envelope(extends, slot);
        }

        [[nodiscard]] std::optional<JsonValue> FileRoot(std::string_view path) const
        {
            const AssetRecord* record = Assets.Registry.FindByPath(path);
            if (record == nullptr)
                return std::nullopt;
            std::ifstream in(LooseFileOf(*record));
            return JsonParse(std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()));
        }

        std::unique_ptr<DataDocument> Open(std::string_view path)
        {
            const AssetRecord* record = Assets.Registry.FindByPath(path);
            std::string error;
            auto document = DataDocument::Open(LooseFileOf(*record).string(), std::string(path), Assets.DataTypes,
                                               Assets.DataSchemas, &error);
            EXPECT_NE(document, nullptr) << error;
            return document;
        }

        static JsonValue WithSlot(const DataDocument& document, std::string_view slot)
        {
            JsonValue root = document.CopyRoot();
            root.Find("data")->Find("slots")->AsArray()[0].AsObject()[0].second = JsonValue(std::string(slot));
            return root;
        }

        static void Commit(DataDocument& document, std::string_view slot)
        {
            document.ReplaceRoot(WithSlot(document, slot));
        }

        [[nodiscard]] std::string ResidentSlot(std::string_view path) const
        {
            const AnimFactSchema* facts =
                Assets.DataAssets.TryGet<AnimFactSchema>(Assets.DataAssets.Find(path), kAnimFactSchemaType);
            return facts == nullptr || facts->Slots.empty() ? "" : facts->Slots.back().Name;
        }

        [[nodiscard]] uint64_t Reloads(std::string_view path) const
        {
            return Assets.DataAssets.GetReloadVersion(Assets.DataAssets.Find(path));
        }

        [[nodiscard]] AssetLease Load(std::string_view path)
        {
            return Assets.Assets.LoadLease(path, AssetType::Data);
        }

        [[nodiscard]] DataResidentStatus Status(const DataDocument& document) const
        {
            const DataResidentState* state = Sync.StateOf(document);
            EXPECT_NE(state, nullptr);
            return state == nullptr ? DataResidentStatus::Pending : state->Status;
        }
    };
}

TEST_F(ResidentFacts, APushAppliesAtOnceWhenResident)
{
    AssetLease game = Load(kGame);
    Commit(*Game, "Sliding");
    EXPECT_TRUE(Sync.Push(*Game));
    EXPECT_EQ(ResidentSlot(kGame), "Sliding");
    EXPECT_EQ(Status(*Game), DataResidentStatus::Current);
    EXPECT_TRUE(Game->IsDirty()) << "the file is not the resident asset";
}

TEST_F(ResidentFacts, APushWaitsForResidencyAndAppliesOnce)
{
    Commit(*Game, "Sliding");
    EXPECT_FALSE(Sync.Push(*Game));
    EXPECT_EQ(Status(*Game), DataResidentStatus::Pending);

    AssetLease game = Load(kGame);
    EXPECT_EQ(ResidentSlot(kGame), "Crouched") << "a load reads the file";
    EXPECT_TRUE(Sync.PushWaiting());
    EXPECT_EQ(ResidentSlot(kGame), "Sliding");
    EXPECT_EQ(Status(*Game), DataResidentStatus::Current);
    EXPECT_FALSE(Sync.PushWaiting());
}

TEST_F(ResidentFacts, OnlyTheLatestCommitAppliesAndOnlyOnce)
{
    Commit(*Game, "Sliding");
    (void)Sync.Push(*Game);
    Commit(*Game, "Swimming");
    (void)Sync.Push(*Game);

    AssetLease game = Load(kGame);
    const uint64_t loaded = Reloads(kGame);
    EXPECT_TRUE(Sync.PushWaiting());
    EXPECT_EQ(ResidentSlot(kGame), "Swimming");
    EXPECT_EQ(Reloads(kGame), loaded + 1);
}

TEST_F(ResidentFacts, AVersionTheDocumentMovedPastIsNeverApplied)
{
    Commit(*Game, "Sliding");
    (void)Sync.Push(*Game);
    Game->Undo();

    AssetLease game = Load(kGame);
    const uint64_t loaded = Reloads(kGame);
    EXPECT_FALSE(Sync.PushWaiting());
    EXPECT_EQ(Reloads(kGame), loaded);
    EXPECT_EQ(Sync.StateOf(*Game), nullptr);
}

TEST_F(ResidentFacts, ReloadOrForgetWhilePendingAppliesNothing)
{
    Commit(*Game, "Sliding");
    (void)Sync.Push(*Game);
    ASSERT_TRUE(Game->Reload(Assets.DataTypes, Assets.DataSchemas));

    Commit(*Other, "Dry");
    (void)Sync.Push(*Other);
    Sync.Forget(*Other);

    AssetLease game = Load(kGame);
    AssetLease other = Load(kOther);
    EXPECT_FALSE(Sync.PushWaiting());
    EXPECT_EQ(ResidentSlot(kGame), "Crouched");
    EXPECT_EQ(ResidentSlot(kOther), "Wet");
}

TEST_F(ResidentFacts, APreviewIsNeverPushed)
{
    AssetLease game = Load(kGame);
    Commit(*Game, "Sliding");
    Game->BeginEdit();
    Game->PreviewRoot(WithSlot(*Game, "Swimming"));
    EXPECT_TRUE(Sync.Push(*Game));
    EXPECT_EQ(ResidentSlot(kGame), "Sliding");
    Game->CancelEdit();
}

TEST_F(ResidentFacts, ARefusedVersionKeepsTheLastValidOne)
{
    AssetLease game = Load(kGame);
    Commit(*Game, "not a fact name");
    EXPECT_FALSE(Sync.Push(*Game));
    EXPECT_EQ(Status(*Game), DataResidentStatus::KeptLastValid);
    EXPECT_FALSE(Sync.StateOf(*Game)->Error.empty());
    EXPECT_EQ(ResidentSlot(kGame), "Crouched");
}

TEST_F(ResidentFacts, AnAppliedVersionReleasesAPushWaitingOnWhatItLoads)
{
    constexpr std::string_view kRig = "asset://animation/game.rig.sdata";
    std::unique_ptr<DataDocument> rig = Open(kRig);
    AssetLease resident = Load(kRig);
    Commit(*Other, "Dry");
    EXPECT_FALSE(Sync.Push(*Other));

    JsonValue root = rig->CopyRoot();
    *root.Find("data")->Find("facts") = JsonValue(std::string(kOther));
    rig->ReplaceRoot(std::move(root));
    EXPECT_TRUE(Sync.Push(*rig)) << "the rig's new facts load with it";
    EXPECT_EQ(ResidentSlot(kOther), "Dry");
    EXPECT_EQ(Status(*Other), DataResidentStatus::Current);
    Sync.Forget(*rig);
}

TEST_F(ResidentFacts, AVersionThatWasAppliedOutlivesWhoeverLoadedIt)
{
    AssetLease game = Load(kGame);
    Commit(*Game, "Sliding");
    ASSERT_TRUE(Sync.Push(*Game));
    game = {};
    game = Load(kGame);
    EXPECT_EQ(ResidentSlot(kGame), "Sliding") << "loaded again, it is not the file's";
    game = {};
    Sync.Forget(*Game);
    EXPECT_FALSE(Assets.Assets.IsResident(kGame, AssetType::Data)) << "nothing keeps it for a document that closed";
}

TEST_F(ResidentFacts, NothingIsKeptLoadedOnceItLetsGo)
{
    AssetLease game = Load(kGame);
    Commit(*Game, "Sliding");
    ASSERT_TRUE(Sync.Push(*Game));
    game = {};
    ASSERT_TRUE(Assets.Assets.IsResident(kGame, AssetType::Data));
    Sync.LetGo();
    EXPECT_FALSE(Assets.Assets.IsResident(kGame, AssetType::Data)) << "its type may be of a module about to unload";
}

TEST_F(ResidentFacts, RestoringFromFileDropsTheWorkingVersion)
{
    AssetLease game = Load(kGame);
    Commit(*Game, "Sliding");
    ASSERT_TRUE(Sync.Push(*Game));
    Sync.RestoreFromFile(*Game);
    EXPECT_EQ(ResidentSlot(kGame), "Crouched");
    EXPECT_EQ(Sync.StateOf(*Game), nullptr);
}

TEST_F(ResidentFacts, RestoringFromAFileThatNoLongerComposesSaysWhy)
{
    AssetLease game = Load(kGame);
    Write("game.facts.sdata", "asset://animation/missing.facts.sdata", "Crouched");
    Sync.RestoreFromFile(*Game);
    EXPECT_EQ(ResidentSlot(kGame), "Crouched");
    ASSERT_EQ(Assets.Assets.LoadFailures().size(), 1u);
    EXPECT_EQ(Assets.Assets.LoadFailures()[0].Path, kGame);
}
