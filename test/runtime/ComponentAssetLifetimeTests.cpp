// An asset a component names is held for exactly as long as the component
// holds it: one reference, taken when the component arrives and dropped when
// it leaves, no matter which path put it there.
//
// The paths differ in how the handle is produced -- a scene load resolves a
// path through the asset system, code assigns a handle it already holds -- and
// they have to agree, because the same component is destroyed the same way in
// both cases.

#include "../support/WavBytes.h"

#include <core/assets/LooseFile.h>
#include <gtest/gtest.h>

#include <assets/audio_clip/AudioClipAssetLoader.h>
#include <assets/data/DataAssetLoader.h>
#include <assets/data/DataType.h>
#include <assets/runtime/AssetSystem.h>
#include <assets/runtime/RegisterAssetKind.h>
#include <audio/AudioClipCache.h>
#include <core/assets/AssetLease.h>
#include <audio/AudioSourceComponent.h>
#include <audio/MixState.h>
#include <core/assets/AssetRegistry.h>
#include <core/io/FileBytes.h>
#include <core/json/JsonParser.h>
#include <core/logging/LoggingProvider.h>
#include <logic/Responses.h>
#include <physics/components/FluidVolume.h>
#include <world/registry/Registry.h>
#include <world/registry/SceneRegistryInitialization.h>
#include <world/serialization/SceneSerializer.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

namespace
{
    constexpr std::string_view kClipPath = "asset://audio/test/tone.wav";
    constexpr std::string_view kSoundPath = "asset://sounds/test/tone.sdata";
    constexpr std::string_view kMixPath = "asset://mix/test/water.sdata";

    void WriteTinyWav(const std::filesystem::path& path)
    {
        ASSERT_TRUE(WriteFileBytes(path, MakeWavBytes(8000, 1, std::vector<std::int16_t>{ 0, 8000, 0, -8000 })));
    }

    class ComponentAssetLifetimeTest : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            File = std::filesystem::temp_directory_path()
                / ("sencha_component_asset_lifetime_"
                   + std::to_string(reinterpret_cast<std::uintptr_t>(this)) + ".wav");
            WriteTinyWav(File);
            SoundFile = std::filesystem::path(File).replace_extension(".sdata");
            std::ofstream(SoundFile, std::ios::trunc) << R"({ "type": "sound.definition", "version": 1,
                "data": { "variations": [ { "clip": "asset://audio/test/tone.wav" } ] } })";

            MixFile = std::filesystem::path(File).replace_extension(".mix.sdata");
            std::ofstream(MixFile, std::ios::trunc) << R"({ "type": "mix.state", "version": 1,
                "data": { "changes": [ { "bus": "World", "low_pass": 800 } ] } })";

            AssetRecord record;
            record.Type = AssetType::Audio;
            record.SourceKind = AssetSourceKind::File;
            record.Path = std::string(kClipPath);
            record.Content = LooseFile(File.generic_string());
            ASSERT_TRUE(Registry_.Register(record));
            ASSERT_TRUE(Registry_.Register(AssetRecord{ .Type = AssetType::Data,
                                                        .SourceKind = AssetSourceKind::File,
                                                        .Path = std::string(kSoundPath),
                                                        .Content = LooseFile(SoundFile.generic_string()) }));
            ASSERT_TRUE(Registry_.Register(AssetRecord{ .Type = AssetType::Data,
                                                        .SourceKind = AssetSourceKind::File,
                                                        .Path = std::string(kMixPath),
                                                        .Content = LooseFile(MixFile.generic_string()) }));
            ASSERT_TRUE(RegisterDataType<SoundDefinition>(DataTypes, DataSchemas));
            ASSERT_TRUE(RegisterDataType<MixState>(DataTypes, DataSchemas));
            ASSERT_FALSE(Clips.IsResident(kClipPath));

            RegisterAssetKind(Assets, AssetType::Audio, ClipLoader, &Clips);
            RegisterAssetKind(Assets, AssetType::Data, SoundLoader, &Sounds);
            InitializeSceneRegistry(Scene, Assets.Stores());
            RegisterEngineSceneSerializers(Serializers);
        }

        void TearDown() override
        {
            std::error_code ec;
            std::filesystem::remove(File, ec);
            std::filesystem::remove(SoundFile, ec);
            std::filesystem::remove(MixFile, ec);
        }

        std::filesystem::path File;
        std::filesystem::path SoundFile;
        std::filesystem::path MixFile;
        LoggingProvider Logging;
        AssetRegistry Registry_{ Logging };
        AudioClipCache Clips{ Logging };
        AudioClipAssetLoader ClipLoader{ Logging, &Clips };
        DataAssetTypeRegistry DataTypes;
        DataSchemaRegistry DataSchemas;
        DataAssetCache Sounds; // after Clips, which its sounds hold
        DataAssetLoader SoundLoader{ Logging, &DataTypes, &DataSchemas, &Sounds };
        AssetSystem Assets{ Logging, Registry_ };
        Registry Scene;
        ComponentSerializerRegistry Serializers;
    };
}

// The reference a component owns is the one its lifecycle hooks take, so an
// entity built in code balances exactly.
TEST_F(ComponentAssetLifetimeTest, AComponentAddedInCodeHoldsOneReference)
{
    const EntityId entity = Scene.Components.CreateEntity();

    AssetLease held = Assets.LoadLease(kSoundPath, AssetType::Data);
    ASSERT_TRUE(held.IsValid());

    AudioSourceComponent source{};
    source.Sound = DataAssetHandle::FromToken(held.OpaqueToken());
    Scene.Components.AddComponent(entity, source); // OnAdd retains

    held.Reset(); // the caller lets go of its own
    EXPECT_TRUE(Clips.IsResident(kClipPath))
        << "the component still names the sound, which names the clip";

    Scene.Components.DestroyEntity(entity); // OnRemove releases
    EXPECT_FALSE(Clips.IsResident(kClipPath))
        << "nothing names the sound any more";
}

// The same entity, arriving from content instead.
TEST_F(ComponentAssetLifetimeTest, ASceneLoadedComponentHoldsOneReference)
{
    const auto parsed = JsonParse(R"({
        "version": 1,
        "entities": [
            {
                "components": {
                    "AudioSource": { "sound": "asset://sounds/test/tone.sdata" }
                }
            }
        ]
    })");
    ASSERT_TRUE(parsed.has_value());
    SceneSerializationContext context(Logging, &Assets);
    ASSERT_TRUE(LoadSceneJson(*parsed, Scene, Serializers, context));
    ASSERT_EQ(Scene.Components.CountComponents<AudioSourceComponent>(), 1u);
    EXPECT_TRUE(Clips.IsResident(kClipPath));

    EntityId loaded{};
    Scene.Components.ForEachComponent<AudioSourceComponent>(
        [&](EntityId entity, const AudioSourceComponent&) { loaded = entity; });
    ASSERT_TRUE(loaded.IsValid());

    Scene.Components.DestroyEntity(loaded);
    EXPECT_FALSE(Clips.IsResident(kClipPath))
        << "a sound named only by a destroyed entity is still held";
}

// Written as an asset, the clip does not say its kind; as data, the sound does.
TEST_F(ComponentAssetLifetimeTest, ResponsesLoadAndHoldWhatTheirCommandsName)
{
    const auto parsed = JsonParse(R"({
        "version": 1,
        "entities": [ { "components": { "responses": { "bindings": { "shot": { "on": "test.shot", "sequence": {
            "commands": [
                { "verb": "test.play", "arguments": { "what": { "data": "asset://mix/test/water.sdata" } } },
                { "verb": "test.play", "arguments": { "what": { "asset": "asset://audio/test/tone.wav" } } }
            ] } } } } } } ]
    })");
    ASSERT_TRUE(parsed.has_value());
    SceneSerializationContext context(Logging, &Assets);
    ASSERT_TRUE(LoadSceneJson(*parsed, Scene, Serializers, context));
    EXPECT_TRUE(Sounds.IsResident(kMixPath));
    EXPECT_TRUE(Clips.IsResident(kClipPath));

    EntityId loaded{};
    Scene.Components.ForEachComponent<Responses>([&](EntityId entity, const Responses&) { loaded = entity; });
    ASSERT_TRUE(loaded.IsValid());
    Scene.Components.DestroyEntity(loaded);
    EXPECT_FALSE(Sounds.IsResident(kMixPath));
    EXPECT_FALSE(Clips.IsResident(kClipPath));
}

TEST_F(ComponentAssetLifetimeTest, WaterHoldsWhatItSoundsLikeFromInside)
{
    const auto parsed = JsonParse(R"({
        "version": 1,
        "entities": [ { "components": { "fluid_volume": { "submerged_mix": "asset://mix/test/water.sdata" } } },
                      { "components": { "fluid_volume": {} } } ]
    })");
    ASSERT_TRUE(parsed.has_value());
    SceneSerializationContext context(Logging, &Assets);
    ASSERT_TRUE(LoadSceneJson(*parsed, Scene, Serializers, context));
    const DataAssetHandle water = Sounds.Find(kMixPath);
    ASSERT_NE(Sounds.TryGet<MixState>(water, kMixStateType), nullptr);

    std::vector<EntityId> volumes;
    int naming = 0;
    Scene.Components.ForEachComponent<FluidVolume>([&](EntityId entity, const FluidVolume& volume) {
        volumes.push_back(entity);
        naming += volume.SubmergedMix == water ? 1 : 0;
    });
    ASSERT_EQ(volumes.size(), 2u) << "one that says nothing loads too";
    EXPECT_EQ(naming, 1);
    for (const EntityId volume : volumes)
        Scene.Components.DestroyEntity(volume);
    EXPECT_FALSE(Sounds.IsResident(kMixPath));
}
