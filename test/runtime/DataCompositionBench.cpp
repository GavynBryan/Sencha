#include "BenchRecorder.h"
#include "../support/LooseContent.h"

#include <assets/runtime/AssetPreloader.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetRegistry.h>
#include <jobs/AsyncTaskQueue.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>
#include <vector>

namespace
{
    // Loads `paths` through the preloader and returns the time the owner thread
    // spent committing them.
    double MillisecondsCommitting(RuntimeAssets& assets, LoggingProvider& logging, const std::vector<std::string>& paths)
    {
        AsyncTaskQueue tasks{ 0 };
        AssetPreloader preloader(logging, assets.Registry, assets.Assets, tasks);
        const auto preload = preloader.Begin(paths);
        (void)tasks.PumpWork();
        const auto start = Bench::Clock::now();
        (void)tasks.DrainCompletions();
        const double spent = Bench::MillisecondsSince(start);
        EXPECT_TRUE(preload->IsComplete());
        EXPECT_EQ(preload->HeldHandleCount(), paths.size());
        return spent;
    }

    double MillisecondsToSnapshot(int records)
    {
        LoggingProvider logging;
        AssetRegistry registry(logging);
        for (int i = 0; i < records; ++i)
            EXPECT_TRUE(registry.Register(AssetRecord{ .Type = AssetType::Material,
                                                       .SourceKind = AssetSourceKind::Procedural,
                                                       .Path = std::format("asset://materials/generated/m{}.smat", i) }));
        std::vector<double> samples;
        for (int rep = 0; rep < 21; ++rep)
        {
            registry.NoteContentChanged("asset://materials/generated/m0.smat");
            const auto start = Bench::Clock::now();
            const auto snapshot = registry.CatalogSnapshot();
            samples.push_back(Bench::MillisecondsSince(start));
        }
        return Bench::Median(samples);
    }
}

TEST(DataCompositionBench, Generate)
{
    const char* out = std::getenv("SENCHA_DATA_COMPOSITION_BENCH_OUT");
    if (out == nullptr)
        GTEST_SKIP() << "set SENCHA_DATA_COMPOSITION_BENCH_OUT to record the data composition bench";

    const std::filesystem::path root = std::filesystem::temp_directory_path() / "sencha_data_composition_bench";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root / "effects");
    std::string modifiers;
    for (int i = 0; i < 40; ++i)
        modifiers += std::format(R"({}{{ "key": "m{}", "attribute": "Armor", "op": "add", "magnitude": {} }})",
                                 i == 0 ? "" : ", ", i, i);
    std::ofstream(root / "effects" / "base.sdata")
        << std::format(R"({{ "type": "effect.definition", "version": 1, "abstract": true,
            "data": {{ "duration": "infinite", "modifiers": [ {} ] }} }})", modifiers);
    constexpr int kVariants = 500;
    for (int i = 0; i < kVariants; ++i)
        std::ofstream(root / "effects" / std::format("variant{}.sdata", i))
            << std::format(R"({{ "type": "effect.definition", "version": 1, "extends": "asset://effects/base.sdata",
                "data": {{ "modifiers": {{ "m{}": {{ "magnitude": {} }} }} }} }})", i % 40, i);

    Bench::Recorder recorder;
    const int reps = Bench::RepsFromEnvironment("SENCHA_DATA_COMPOSITION_BENCH_REPS", 3);
    std::vector<double> samples;
    std::vector<double> commitSamples;
    std::vector<std::string> variants;
    for (int i = 0; i < kVariants; ++i)
        variants.push_back(std::format("asset://effects/variant{}.sdata", i));
    for (int rep = 0; rep < reps; ++rep)
    {
        LoggingProvider logging;
        ComponentSerializerRegistry serializers;
        RuntimeAssets assets(logging, serializers);
        (void)ScanAssetsDirectory(root.generic_string(), assets.Registry, assets.Assets.Kinds());
        std::vector<AssetLease> leases;
        const auto start = Bench::Clock::now();
        for (const std::string& variant : variants)
            leases.push_back(assets.Assets.LoadLease(variant, AssetType::Data));
        samples.push_back(Bench::MillisecondsSince(start));
        for (const AssetLease& lease : leases)
            ASSERT_TRUE(lease);
        leases.clear();
        commitSamples.push_back(MillisecondsCommitting(assets, logging, variants));
    }
    recorder.Record(std::format("data_composition.load_{}_variants_of_one_base", kVariants), "ms",
                    Bench::Median(samples));
    recorder.Record(std::format("data_composition.commit_{}_preloaded_variants", kVariants), "ms",
                    Bench::Median(commitSamples));
    constexpr int kRecords = 5000;
    recorder.Record(std::format("asset_catalog.snapshot_of_{}_records", kRecords), "ms",
                    MillisecondsToSnapshot(kRecords));
    std::filesystem::remove_all(root);
    ASSERT_TRUE(recorder.WriteJson(out));
}
