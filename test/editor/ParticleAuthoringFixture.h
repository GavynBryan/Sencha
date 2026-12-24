#pragma once

#include "authoring/ParticleEffectWorkbench.h"
#include "data/DataDocument.h"
#include "documents/DocumentSourceSet.h"
#include "../support/LooseContent.h"

#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetRegistry.h>
#include <core/json/JsonFormat.h>
#include <core/json/JsonParser.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <memory>
#include <random>
#include <string>
#include <string_view>

// A content root holding one effect with no textures, so the headless asset
// stack can stage it, open in a particle workbench.
struct ParticleAuthoringFixture : testing::Test
{
    static constexpr std::string_view kEffect = "asset://effects/sparks.sdata";
    static constexpr std::string_view kEffectData = R"({ "emitters": [
        { "name": "flash", "bursts": [ { "count": 3 } ], "lifetime": [0.5, 0.5], "size": [0.2, 0.2],
          "size_over_life": [ { "at": 0, "value": 1 }, { "at": 0.4, "value": 2.5 }, { "at": 1, "value": 0.5 } ] },
        { "name": "sparks", "bursts": [ { "count": 20 } ], "rate": 30, "duration": 1, "lifetime": [0.6, 1.2],
          "shape": "cone", "angle": 40, "speed": [2, 5], "gravity": 1,
          "opacity_over_life": [ { "at": 0, "value": 1 }, { "at": 0.7, "value": 1 }, { "at": 1, "value": 0 } ],
          "color_over_life": [ { "at": 0, "color": [1, 0.9, 0.5] }, { "at": 1, "color": [1, 0.3, 0.1] } ] } ] })";

    std::filesystem::path Root = std::filesystem::temp_directory_path()
        / ("sencha_particle_authoring_" + std::to_string(std::random_device{}()));
    LoggingProvider Logging;
    ComponentSerializerRegistry Serializers;
    RuntimeAssets Assets{ Logging, Serializers };
    DocumentSourceSet Sources;
    DataDocumentStore Store{ Assets, Sources };
    std::unique_ptr<ParticleEffectWorkbench> Bench;

    void SetUp() override
    {
        WriteEffect("effects/sparks.sdata", kEffectData);
        (void)ScanAssetsDirectory(Root.generic_string(), Assets.Registry, Assets.Assets.Kinds());
        Bench = std::make_unique<ParticleEffectWorkbench>(Store, std::vector<std::filesystem::path>{ Root });
        std::string error;
        ASSERT_TRUE(Bench->Open(kEffect, error)) << error;
    }

    void TearDown() override
    {
        Sources.DiscardAll();
        Bench.reset();
        std::error_code ec;
        std::filesystem::remove_all(Root, ec);
    }

    void WriteEffect(const std::string& relative, std::string_view data)
    {
        std::filesystem::create_directories((Root / relative).parent_path());
        std::ofstream(Root / relative) << R"({ "type": "particle.effect", "version": 1, "data": )" << data << " }";
    }

    [[nodiscard]] const JsonValue& Data() const { return *Bench->EffectData(); }
    [[nodiscard]] JsonValue RootCopy() const { return Bench->Effect()->CopyRoot(); }
    [[nodiscard]] std::string Text() const { return JsonFormat(Bench->Effect()->Root()); }
};
