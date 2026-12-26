#include <assets/cook/AssetImporter.h>
#include <assets/hotreload/AssetHotReloader.h>
#include <assets/runtime/AssetPreloader.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetContent.h>
#include <core/assets/AssetRegistry.h>
#include <effects/EffectDefinitionData.h>
#include <inventory/ItemDefinitionData.h>
#include <jobs/AsyncTaskQueue.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <format>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace
{
    constexpr std::string_view kBase = "asset://effects/base.sdata";
    constexpr std::string_view kFire = "asset://effects/fire.sdata";

    std::string BaseWithSpeed(int speed)
    {
        return std::format(R"({{ "type": "effect.definition", "version": 1, "abstract": true,
            "data": {{ "duration": "infinite", "modifiers": [
                {{ "key": "m_armor", "attribute": "Armor", "op": "add", "magnitude": 10 }},
                {{ "key": "m_speed", "attribute": "MoveSpeed", "op": "add", "magnitude": {} }} ] }} }})", speed);
    }

    constexpr std::string_view kFireText = R"({ "type": "effect.definition", "version": 1, "abstract": true,
        "data": { "modifiers": [ { "key": "m_fire", "attribute": "FireResist", "op": "add", "magnitude": 5 } ] } })";

    std::string ChildWithArmor(int armor)
    {
        return std::format(R"({{ "type": "effect.definition", "version": 1,
            "extends": "{}", "includes": [ "{}" ],
            "data": {{ "modifiers": {{ "m_armor": {{ "magnitude": {} }} }} }} }})", kBase, kFire, armor);
    }

    // Counts what the owner thread reads while it drains commits.
    struct CommitReads
    {
        const std::thread::id Owner = std::this_thread::get_id();
        bool Draining = false;
        int Count = 0;

        void Note()
        {
            if (std::this_thread::get_id() == Owner && Draining)
                ++Count;
        }
    };

    class TextContent final : public IAssetContent
    {
    public:
        TextContent(std::string text, CommitReads& reads)
            : Reads(reads)
            , Text(std::move(text))
        {
        }

        [[nodiscard]] bool Read(std::vector<std::byte>& out, std::string&) const override
        {
            Reads.Note();
            const std::lock_guard lock(Mutex);
            const auto* bytes = reinterpret_cast<const std::byte*>(Text.data());
            out.assign(bytes, bytes + Text.size());
            ++TimesRead;
            return true;
        }

        void Write(std::string text)
        {
            const std::lock_guard lock(Mutex);
            Text = std::move(text);
        }

        mutable std::atomic<int> TimesRead = 0;

    private:
        CommitReads& Reads;
        mutable std::mutex Mutex;
        std::string Text;
    };

    struct Staging
    {
        LoggingProvider Logging;
        ComponentSerializerRegistry Serializers;
        CommitReads Reads;
        RuntimeAssets Assets{ Logging, Serializers };
        AsyncTaskQueue Tasks;
        AssetPreloader Preloader{ Logging, Assets.Registry, Assets.Assets, Tasks };

        explicit Staging(std::uint32_t workers)
            : Tasks(workers)
        {
        }

        std::shared_ptr<TextContent> Add(std::string_view path, std::string text)
        {
            auto content = std::make_shared<TextContent>(std::move(text), Reads);
            EXPECT_TRUE(Assets.Registry.Register(AssetRecord{ .Type = AssetType::Data,
                                                              .SourceKind = AssetSourceKind::File,
                                                              .Path = std::string(path),
                                                              .Content = content }));
            return content;
        }

        // What the file watcher says when a file under the content root changed.
        void Changed(std::string_view sourceRelPath)
        {
            const AssetImporterRegistry importers;
            AssetHotReloader(Logging, Assets.Assets, Assets.Registry, importers, Tasks, {}).ReloadSource(sourceRelPath);
        }

        void WaitUntilRead(const TextContent& content)
        {
            if (Tasks.WorkerCount() == 0)
                (void)Tasks.PumpWork();
            while (content.TimesRead == 0)
                std::this_thread::yield();
        }

        void Drain()
        {
            Reads.Draining = true;
            (void)Tasks.DrainCompletions();
            Reads.Draining = false;
        }

        void Finish(const AssetPreload& preload)
        {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
            while (!preload.IsComplete() && std::chrono::steady_clock::now() < deadline)
            {
                if (Tasks.WorkerCount() == 0)
                    (void)Tasks.PumpWork();
                Drain();
                std::this_thread::yield();
            }
            ASSERT_TRUE(preload.IsComplete());
        }

        // Each modifier's attribute and magnitude, or empty when it is not resident.
        [[nodiscard]] std::map<std::string, float> Modifiers(std::string_view path)
        {
            std::map<std::string, float> found;
            const DataAssetHandle handle = Assets.DataAssets.Find(path);
            if (const auto* effect = Assets.DataAssets.TryGet<EffectDeclaration>(handle, kEffectDefinitionType))
                for (const EffectDeclaration::Modifier& modifier : effect->Modifiers)
                    found[modifier.Attribute] = modifier.Magnitude;
            return found;
        }
    };

    std::string ChildPath(int index) { return std::format("asset://effects/child{}.sdata", index); }

    class DataCompositionStaging : public testing::TestWithParam<std::uint32_t>
    {
    };
}

INSTANTIATE_TEST_SUITE_P(Workers, DataCompositionStaging, testing::Values(0u, 1u, 4u));

TEST_P(DataCompositionStaging, NothingIsReadWhileADefinitionCommits)
{
    Staging staging(GetParam());
    const auto base = staging.Add(kBase, BaseWithSpeed(1));
    staging.Add(kFire, std::string(kFireText));
    staging.Add(ChildPath(0), ChildWithArmor(14));

    const auto preload = staging.Preloader.Begin(std::vector<std::string>{ ChildPath(0) });
    staging.Finish(*preload);

    EXPECT_EQ(staging.Modifiers(ChildPath(0)),
              (std::map<std::string, float>{ { "Armor", 14.0f }, { "MoveSpeed", 1.0f }, { "FireResist", 5.0f } }));
    EXPECT_GT(base->TimesRead, 0) << "the guard proves nothing if the base was never read";
    EXPECT_EQ(staging.Reads.Count, 0) << "the owner thread read a source while it committed";
}

TEST_P(DataCompositionStaging, ManyChildrenOfOneBaseComposeAsTheyDoOnTheOwnerThread)
{
    constexpr int kChildren = 64;
    const auto load = [](std::uint32_t workers) {
        Staging staging(workers);
        staging.Add(kBase, BaseWithSpeed(1));
        staging.Add(kFire, std::string(kFireText));
        std::vector<std::string> paths;
        for (int i = 0; i < kChildren; ++i)
        {
            paths.push_back(ChildPath(i));
            staging.Add(paths.back(), ChildWithArmor(i));
        }
        const auto preload = staging.Preloader.Begin(paths);
        staging.Finish(*preload);
        std::vector<std::map<std::string, float>> composed;
        for (const std::string& path : paths)
            composed.push_back(staging.Modifiers(path));
        return composed;
    };
    const auto composed = load(GetParam());
    EXPECT_EQ(composed, load(0));
    EXPECT_EQ(composed.back().at("Armor"), kChildren - 1.0f);
}

TEST_P(DataCompositionStaging, ABaseEditedWhileItsChildLoadsReachesTheChild)
{
    Staging staging(GetParam());
    const auto base = staging.Add(kBase, BaseWithSpeed(1));
    staging.Add(kFire, std::string(kFireText));
    staging.Add(ChildPath(0), ChildWithArmor(14));

    const auto preload = staging.Preloader.Begin(std::vector<std::string>{ ChildPath(0) });
    staging.WaitUntilRead(*base);
    base->Write(BaseWithSpeed(7));
    staging.Changed("effects/base.sdata");
    staging.Finish(*preload);

    EXPECT_EQ(staging.Modifiers(ChildPath(0))["MoveSpeed"], 7.0f)
        << "nothing would reload the child later: it was not resident when its base changed";
    EXPECT_EQ(staging.Reads.Count, 0);
}

TEST_P(DataCompositionStaging, ABaseRegisteredWhileItsChildLoadsIsFound)
{
    Staging staging(GetParam());
    staging.Add(kFire, std::string(kFireText));
    const auto child = staging.Add(ChildPath(0), ChildWithArmor(14));

    const auto preload = staging.Preloader.Begin(std::vector<std::string>{ ChildPath(0) });
    staging.WaitUntilRead(*child);
    staging.Add(kBase, BaseWithSpeed(1));
    staging.Finish(*preload);

    EXPECT_EQ(staging.Modifiers(ChildPath(0))["MoveSpeed"], 1.0f);
}

TEST_P(DataCompositionStaging, ABaseReplacedWhileItsChildLoadsReachesTheChild)
{
    Staging staging(GetParam());
    const auto base = staging.Add(kBase, BaseWithSpeed(1));
    staging.Add(kFire, std::string(kFireText));
    staging.Add(ChildPath(0), ChildWithArmor(14));

    const auto preload = staging.Preloader.Begin(std::vector<std::string>{ ChildPath(0) });
    staging.WaitUntilRead(*base);
    ASSERT_TRUE(staging.Assets.Registry.Unregister(kBase));
    staging.Add(kBase, BaseWithSpeed(7));
    staging.Finish(*preload);

    EXPECT_EQ(staging.Modifiers(ChildPath(0))["MoveSpeed"], 7.0f);
}

TEST_P(DataCompositionStaging, AFailureInASourceNamesTheAssetThatDidNotLoad)
{
    Staging staging(GetParam());
    staging.Add(kBase, "{ not json");
    staging.Add(kFire, std::string(kFireText));
    staging.Add(ChildPath(0), ChildWithArmor(14));

    const auto preload = staging.Preloader.Begin(std::vector<std::string>{ ChildPath(0) });
    staging.Finish(*preload);

    const auto failures = staging.Assets.Assets.LoadFailures();
    ASSERT_EQ(failures.size(), 1u);
    EXPECT_NE(failures[0].Reason.find(ChildPath(0)), std::string::npos) << failures[0].Reason;
    EXPECT_NE(failures[0].Reason.find(kBase), std::string::npos) << failures[0].Reason;
}

TEST(DataCompositionInFlight, ABaseEditedWhileItsChildAwaitsADependencyReachesTheChild)
{
    Staging staging(0);
    staging.Add("asset://items/fire.sdata",
                R"({ "type": "effect.definition", "version": 1, "data": { "duration": "infinite" } })");
    const auto ring = [](int scale) {
        return std::format(R"({{ "type": "item.definition", "version": 1, "abstract": true,
            "data": {{ "name": "Ring", "tags": [ "Item.Ring" ], "equip": {{ "occupies": [ "ring" ], "effects": [
                {{ "key": "e_cast", "scale": {}, "effect": {{ "data": "asset://items/fire.sdata" }} }} ] }} }} }})", scale);
    };
    const auto base = staging.Add("asset://items/ring.sdata", ring(1));
    const std::string strong = "asset://items/strong.sdata";
    staging.Add(strong, R"({ "type": "item.definition", "version": 1, "extends": "asset://items/ring.sdata",
        "data": { "name": "Strong Ring" } })");

    const auto preload = staging.Preloader.Begin(std::vector<std::string>{ strong });
    (void)staging.Tasks.PumpWork();
    staging.Drain();
    ASSERT_FALSE(preload->IsComplete()) << "the ring is staged and waits for the effect it names";
    base->Write(ring(3));
    staging.Changed("items/ring.sdata");
    staging.Finish(*preload);

    const auto* item = staging.Assets.DataAssets.TryGet<ItemDeclaration>(staging.Assets.DataAssets.Find(strong),
                                                                         kItemDefinitionType);
    ASSERT_NE(item, nullptr);
    ASSERT_EQ(item->EquipEffects.size(), 1u);
    EXPECT_FLOAT_EQ(item->EquipEffects[0].Scale, 3.0f);
    EXPECT_EQ(staging.Reads.Count, 0) << "the effect the ring names was read before the ring committed";
}

TEST(DataCompositionInFlight, AReloadReadBeforeALaterEditNeverReplacesTheValue)
{
    Staging staging(0);
    const auto base = staging.Add(kBase, BaseWithSpeed(1));
    staging.Add(kFire, std::string(kFireText));
    staging.Add(ChildPath(0), ChildWithArmor(14));
    const AssetLease child = staging.Assets.Assets.LoadLease(ChildPath(0), AssetType::Data);
    ASSERT_TRUE(child);

    base->Write(BaseWithSpeed(2));
    staging.Changed("effects/base.sdata");
    (void)staging.Tasks.PumpWork();
    base->Write(BaseWithSpeed(3));
    staging.Changed("effects/base.sdata");
    staging.Drain();
    EXPECT_EQ(staging.Modifiers(ChildPath(0))["MoveSpeed"], 1.0f) << "the first edit is out of date before it commits";

    (void)staging.Tasks.PumpWork();
    staging.Drain();
    EXPECT_EQ(staging.Modifiers(ChildPath(0))["MoveSpeed"], 3.0f);
}

TEST(DataCompositionInFlight, ASourceReachedTwiceIsReadOnce)
{
    Staging staging(0);
    staging.Add(kBase, std::format(R"({{ "type": "effect.definition", "version": 1, "abstract": true,
        "includes": [ "{}" ], "data": {{ "duration": "infinite" }} }})", kFire));
    const auto fire = staging.Add(kFire, std::string(kFireText));
    staging.Add(ChildPath(0), std::format(R"({{ "type": "effect.definition", "version": 1,
        "extends": "{}", "includes": [ "{}" ], "data": {{}} }})", kBase, kFire));
    const AssetLease child = staging.Assets.Assets.LoadLease(ChildPath(0), AssetType::Data);
    ASSERT_TRUE(child);
    EXPECT_EQ(fire->TimesRead, 1);
}
