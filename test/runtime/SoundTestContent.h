#pragma once

#include <assets/data/DataAssetCache.h>
#include <assets/data/DataType.h>
#include <audio/AudioClipCache.h>
#include <audio/AudioService.h>
#include <audio/AudioSourceRuntime.h>
#include <audio/CompressedClipCache.h>
#include <audio/MixFader.h>
#include <audio/MusicPlayer.h>
#include <audio/SoundDefinition.h>
#include <audio/SoundPlayer.h>
#include <core/assets/AssetStoreTable.h>
#include <core/json/JsonParser.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/World.h>
#include <jobs/AsyncTaskQueue.h>

#include <gtest/gtest.h>

#include <SDL3/SDL_hints.h>

#include <cstdint>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

// Sounds compiled from their authored `data` and resident in real caches, with a player for them.
struct SoundTestContent
{
    explicit SoundTestContent(const EngineAudioConfig& config = Bus("Sfx", 8))
        : Audio(Logging, WithDummyDevice(config))
        , Sounds(Logging, Audio, Clips, Definitions)
        , Mix(Logging, Audio, Definitions)
        , Music(Logging, Audio, Tasks, Tracks, Definitions)
    {
    }

    static EngineAudioConfig Bus(std::string name, std::uint8_t mostVoices)
    {
        EngineAudioConfig config;
        config.Buses.push_back(
            { .Name = std::move(name), .MaxVoices = mostVoices, .StealPolicy = VoiceStealPolicy::Reject });
        return config;
    }

    static EngineAudioConfig NoDevice()
    {
        EngineAudioConfig config = Bus("Sfx", 8);
        config.EnablePlayback = false;
        return config;
    }

    static AudioClip MakeClip(std::uint32_t frames = 22050)
    {
        AudioClip clip;
        clip.SampleRate = 22050;
        clip.ChannelCount = 1;
        clip.Samples.assign(frames, 1000);
        return clip;
    }

    template <typename T = SoundDefinition>
    static std::shared_ptr<const void> Compile(std::string_view json)
    {
        const std::optional<JsonValue> data = JsonParse(json);
        EXPECT_TRUE(data.has_value()) << json;
        DataAssetCompileResult compiled = CompileDataType<T>(data.value_or(JsonValue{}));
        EXPECT_NE(compiled.Value, nullptr) << compiled.Error;
        return compiled.Value;
    }

    DataAssetHandle Add(std::string_view path, std::string_view json)
    {
        return Definitions.Register(path, std::string(kSoundDefinitionType), Compile(json));
    }

    DataAssetHandle AddMixState(std::string_view name, std::string_view json)
    {
        return Definitions.Register(std::format("asset://mix/{}.sdata", name), std::string(kMixStateType),
                                    Compile<MixState>(json));
    }

    // One second of tone, with whatever else the definition should say.
    DataAssetHandle AddTone(std::string_view name, std::string_view more = "")
    {
        const std::string clip = std::format("asset://audio/{}.wav", name);
        (void)Clips.Register(clip, MakeClip());
        return Add(std::format("asset://sounds/{}.sdata", name),
                   std::format(R"({{ "variations": [ {{ "clip": "{}" }} ]{} }})", clip, more));
    }

    // Half a second of start, a tenth that loops, and an end.
    DataAssetHandle AddRifle(std::string_view more = "", float endSeconds = 2.0f)
    {
        (void)Clips.Register("asset://audio/rifle_start.wav", MakeClip(11025));
        (void)Clips.Register("asset://audio/rifle_loop.wav", MakeClip(2205));
        (void)Clips.Register("asset://audio/rifle_end.wav", MakeClip(static_cast<std::uint32_t>(endSeconds * 22050.0f)));
        return Add("asset://sounds/rifle.sdata", std::format(R"({{ "variations": [ {{
            "start": "asset://audio/rifle_start.wav", "clip": "asset://audio/rifle_loop.wav",
            "end": "asset://audio/rifle_end.wav" }} ]{} }})", more));
    }

    // Before anything that plays a sound is added to the world.
    void Publish(World& world, CaptionRuntime* captions = nullptr)
    {
        AssetStoreTable stores;
        stores.Add(AssetType::Data, AssetArity::Single, Definitions);
        world.AddResource<AssetStoreTable>(std::move(stores));
        world.AddResource<AudioSourceRuntime>(AudioSourceRuntime{ .Sounds = &Sounds, .Captions = captions, .Mix = &Mix, .Music = &Music });
    }

    LoggingProvider Logging;
    AudioClipCache Clips{ Logging };
    CompressedClipCache Tracks{ Logging };
    AsyncTaskQueue Tasks{ 0 };
    DataAssetCache Definitions;
    AudioService Audio;
    SoundPlayer Sounds;
    MixFader Mix;
    MusicPlayer Music;

private:
    static const EngineAudioConfig& WithDummyDevice(const EngineAudioConfig& config)
    {
        SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
        return config;
    }
};
