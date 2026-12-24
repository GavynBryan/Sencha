#include <core/assets/AssetRefCodec.h>
#include "SoundTestContent.h"

#include <gtest/gtest.h>

#include <audio/AudioCaptionComponent.h>
#include <audio/AudioClipCache.h>
#include <audio/AudioService.h>
#include <audio/AudioSourceComponent.h>
#include <audio/AudioSystem.h>
#include <assets/audio_clip/AudioClipAssetLoader.h>
#include <assets/data/DataAssetLoader.h>
#include <assets/data/DataAssetTypeRegistry.h>
#include <assets/runtime/AssetSystem.h>
#include <assets/runtime/RegisterAssetKind.h>
#include <core/assets/AssetRegistry.h>
#include <core/assets/AssetStoreTable.h>
#include <core/json/JsonParser.h>
#include <core/logging/LoggingProvider.h>
#include <core/serialization/JsonArchive.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <world/registry/Registry.h>
#include "HandleFieldIo.h"

#include <world/serialization/SceneAssetFieldIo.h>
#include <world/serialization/SceneFieldCodec.h>
#include <world/serialization/SceneSerializer.h>

#include <SDL3/SDL_hints.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace
{
AudioClip MakeClip(
    uint32_t sampleRate = 22050,
    uint8_t channels = 1,
    uint32_t frames = 22050)
{
    AudioClip clip;
    clip.SampleRate = sampleRate;
    clip.ChannelCount = channels;
    clip.Samples.assign(
        static_cast<size_t>(frames) * channels,
        1000);
    return clip;
}

AudioClipHandle RegisterResidentClip(
    AssetRegistry& registry,
    AudioClipCache& cache,
    std::string_view path)
{
    registry.Register(AssetRecord{
        .Type = AssetType::Audio,
        .SourceKind = AssetSourceKind::Procedural,
        .Path = std::string(path),
    });
    return cache.Register(path, MakeClip());
}

EngineAudioConfig SfxConfig()
{
    EngineAudioConfig config;
    EngineAudioBusConfig sfx;
    sfx.Name = "Sfx";
    sfx.MaxVoices = 4;
    sfx.StealPolicy = VoiceStealPolicy::Reject;
    config.Buses.push_back(sfx);
    return config;
}

EngineAudioConfig StealConfig()
{
    EngineAudioConfig config;
    EngineAudioBusConfig sfx;
    sfx.Name = "Sfx";
    sfx.MaxVoices = 1;
    sfx.StealPolicy = VoiceStealPolicy::StealOldest;
    config.Buses.push_back(sfx);

    EngineAudioBusConfig ui;
    ui.Name = "Ui";
    ui.MaxVoices = 1;
    ui.StealPolicy = VoiceStealPolicy::Reject;
    config.Buses.push_back(ui);
    return config;
}

StoragePartitionSet ActivePartitions()
{
    StoragePartitionSet partitions;
    partitions.Add(StoragePartitionId::Default());
    return partitions;
}

void SetupAudioWorld(World& world, SoundTestContent& content)
{
    content.Publish(world);
    world.RegisterComponent<AudioSourceComponent>();
}
} // namespace

TEST(AudioClipCodec, SaveWritesTheIdAndPath)
{
    LoggingProvider logging;
    AssetRegistry registry(logging);
    AudioClipCache cache(logging);
    AudioClipAssetLoader loader(logging, &cache);
    AssetSystem assets(logging, registry);
    RegisterAssetKind(assets, AssetType::Audio, loader, &cache);

    const AudioClipHandle handle = RegisterResidentClip(
        registry,
        cache,
        "asset://audio/boop.wav");

    SceneSerializationContext context(logging, &assets);
    JsonWriteArchive archive;
    ASSERT_TRUE(SaveHandleField<AudioClipHandle>(AssetType::Audio,
        archive,
        "clip",
        handle,
        context));

    const JsonValue json = archive.TakeValue();
const std::optional<AssetRef> written = AssetRefFromJson(json);
    ASSERT_TRUE(written.has_value());
    EXPECT_EQ(written->Path, "asset://audio/boop.wav");
    EXPECT_TRUE(written->Id.IsValid()) << "a registered asset is written by its id too";
}

TEST(AudioClipCodec, LoadResolvesPathString)
{
    LoggingProvider logging;
    AssetRegistry registry(logging);
    AudioClipCache cache(logging);
    AudioClipAssetLoader loader(logging, &cache);
    AssetSystem assets(logging, registry);
    RegisterAssetKind(assets, AssetType::Audio, loader, &cache);

    const AudioClipHandle registered = RegisterResidentClip(
        registry,
        cache,
        "asset://audio/boop.wav");
    const auto parsed = JsonParse(R"("asset://audio/boop.wav")");
    ASSERT_TRUE(parsed.has_value());

    SceneSerializationContext context(logging, &assets);
    JsonReadArchive archive(*parsed);
    AudioClipHandle loaded;
    ASSERT_TRUE(LoadHandleField<AudioClipHandle>(AssetType::Audio,
        archive,
        "",
        loaded,
        context));
    EXPECT_EQ(loaded, registered);
}

TEST(AudioSourceCodec, ComponentRoundTripsThroughSceneJson)
{
    ComponentSerializerRegistry serializers;
    RegisterComponent<AudioSourceComponent>(serializers);

    LoggingProvider logging;
    AssetRegistry registry(logging);
    DataAssetTypeRegistry types;
    DataSchemaRegistry schemas;
    DataAssetCache definitions;
    DataAssetLoader loader(logging, &types, &schemas, &definitions);
    AssetSystem assets(logging, registry);
    RegisterAssetKind(assets, AssetType::Data, loader, &definitions);
    constexpr std::string_view kPath = "asset://sounds/hum.sdata";
    (void)registry.Register(AssetRecord{
        .Type = AssetType::Data, .SourceKind = AssetSourceKind::Procedural, .Path = std::string(kPath) });
    const DataAssetHandle sound = definitions.Register(
        kPath, std::string(kSoundDefinitionType),
        SoundTestContent::Compile(R"({ "variations": [ { "clip": "asset://audio/hum.wav" } ] })"));

    Registry source;
    source.Components.RegisterComponent<AudioSourceComponent>();
    source.Components.AddComponent(
        source.Components.CreateEntity(),
        AudioSourceComponent{ .Sound = sound, .Gain = 0.5f, .Looping = true, .PlayOnActive = false });

    SceneSerializationContext saveContext(logging, &assets);
    const JsonValue json = SaveSceneJson(source, serializers, saveContext);

    Registry destination;
    destination.Components.RegisterComponent<AudioSourceComponent>();
    SceneSerializationContext loadContext(logging, &assets);
    ASSERT_TRUE(LoadSceneJson(json, destination, serializers, loadContext));

    int count = 0;
    destination.Components.ForEachComponent<AudioSourceComponent>([&](EntityId, const AudioSourceComponent& component) {
        ++count;
        EXPECT_EQ(component.Sound, sound);
        EXPECT_FLOAT_EQ(component.Gain, 0.5f);
        EXPECT_TRUE(component.Looping);
        EXPECT_FALSE(component.PlayOnActive);
        EXPECT_FALSE(component.Voice.IsValid());
        EXPECT_FALSE(component.Started);
    });
    EXPECT_EQ(count, 1);
}

TEST(AudioSourceLifetime, RemoveStopsTheVoiceAndLetsGoOfTheSound)
{
    SoundTestContent content;
    if (!content.Audio.IsValid())
        GTEST_SKIP() << "no audio backend";
    const DataAssetHandle sound = content.AddTone("boop");

    World world;
    SetupAudioWorld(world, content);
    const EntityId entity = world.CreateEntity();
    world.AddComponent(entity, AudioSourceComponent{ .Sound = sound, .Looping = true });
    content.Definitions.Release(sound);
    ASSERT_NE(content.Definitions.GetRaw(sound), nullptr);

    AudioSystem system;
    system.Update(&content.Audio, world, ActivePartitions());
    const VoiceId voice = world.TryGet<AudioSourceComponent>(entity)->Voice;
    ASSERT_TRUE(content.Audio.IsPlaying(voice));

    world.RemoveComponent<AudioSourceComponent>(entity);
    EXPECT_FALSE(content.Audio.IsPlaying(voice));
    EXPECT_FALSE(content.Definitions.Find("asset://sounds/boop.sdata").IsValid());
}

TEST(AudioServiceVoices, StealOldestSlotIsNotLeftOnFreeList)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    LoggingProvider logging;
    AudioService audio(logging, StealConfig());
    if (!audio.IsValid())
        GTEST_SKIP() << "no audio backend";

    const auto clip = std::make_shared<const AudioClip>(MakeClip());

    PlayParams sfx;
    sfx.Bus = "Sfx";
    const VoiceId first = audio.Play(AudioClipKey{ 1 }, clip, sfx);
    ASSERT_TRUE(first.IsValid());

    const VoiceId second = audio.Play(AudioClipKey{ 2 }, clip, sfx);
    ASSERT_TRUE(second.IsValid());
    EXPECT_FALSE(audio.IsPlaying(first));
    EXPECT_TRUE(audio.IsPlaying(second));

    PlayParams ui;
    ui.Bus = "Ui";
    const VoiceId third = audio.Play(AudioClipKey{ 3 }, clip, ui);
    ASSERT_TRUE(third.IsValid());
    EXPECT_NE(third, second);
    EXPECT_TRUE(audio.IsPlaying(second));
    EXPECT_TRUE(audio.IsPlaying(third));
}

TEST(AudioServiceVoices, ABurstOfReplacementsLeavesOneSoundAndSparesOtherBuses)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    LoggingProvider logging;
    AudioService audio(logging, StealConfig());
    if (!audio.IsValid())
        GTEST_SKIP() << "no audio backend";
    const auto clip = std::make_shared<const AudioClip>(MakeClip());

    std::vector<VoiceId> burst;
    for (int shot = 0; shot < 20; ++shot)
        burst.push_back(audio.Play(AudioClipKey{ 1 }, clip, { .Bus = "Sfx", .Looping = true }));
    EXPECT_EQ(std::ranges::count_if(burst, [&](VoiceId shot) { return audio.IsPlaying(shot); }), 1);
    EXPECT_TRUE(audio.Play(AudioClipKey{ 2 }, clip, { .Bus = "Ui" }).IsValid());
}

TEST(AudioServiceVoices, ASoundThatEndedTakesNoRoomOnItsBus)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    LoggingProvider logging;
    AudioService audio(logging, StealConfig());
    if (!audio.IsValid())
        GTEST_SKIP() << "no audio backend";
    const auto blip = std::make_shared<const AudioClip>(MakeClip(48000, 1, 1));
    ASSERT_TRUE(audio.Play(AudioClipKey{ 1 }, blip, { .Bus = "Ui" }).IsValid());

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    VoiceId second;
    while (!second.IsValid() && std::chrono::steady_clock::now() < deadline)
        second = audio.Play(AudioClipKey{ 1 }, blip, { .Bus = "Ui" });
    EXPECT_TRUE(second.IsValid()) << "no Tick has run, and none is needed";
}

TEST(AudioServiceVoices, AClipOutlivesItsCacheEntryWhileItPlaysAndNoLonger)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    LoggingProvider logging;
    std::weak_ptr<const AudioClip> watched;
    {
        AudioService audio(logging, SfxConfig());
        if (!audio.IsValid())
            GTEST_SKIP() << "no audio backend";
        AudioClipCache cache(logging);
        const AudioClipHandle clip = cache.Register("asset://audio/boop.wav", MakeClip());
        watched = cache.Share(clip);
        const VoiceId voice = audio.Play(AudioClipKey{ 1 }, cache.Share(clip), { .Bus = "Sfx", .Looping = true });
        ASSERT_TRUE(voice.IsValid());

        cache.Release(clip);
        EXPECT_EQ(cache.Get(clip), nullptr);
        EXPECT_FALSE(watched.expired()) << "the device is still reading it";
        EXPECT_TRUE(audio.IsPlaying(voice));
    }
    EXPECT_TRUE(watched.expired());
}

TEST(AudioServiceVoices, ABusHoldsItsVolumeMuteAndLimit)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    LoggingProvider logging;
    AudioService audio(logging, SfxConfig());
    if (!audio.IsValid())
        GTEST_SKIP() << "no audio backend";
    const auto clip = std::make_shared<const AudioClip>(MakeClip());
    const PlayParams loop{ .Bus = "Sfx", .Looping = true };
    for (int sound = 0; sound < 4; ++sound)
        EXPECT_TRUE(audio.Play(AudioClipKey{ 1 }, clip, loop).IsValid());
    EXPECT_FALSE(audio.Play(AudioClipKey{ 1 }, clip, loop).IsValid()) << "the bus takes four";
    EXPECT_FALSE(audio.Play(AudioClipKey{ 1 }, clip, { .Bus = "Nowhere" }).IsValid());

    EXPECT_TRUE(audio.SetBusVolume("Sfx", 0.25f));
    EXPECT_FLOAT_EQ(audio.GetBusVolume("Sfx"), 0.25f);
    EXPECT_TRUE(audio.SetBusMuted("Sfx", true));
    EXPECT_TRUE(audio.IsBusMuted("Sfx"));
    EXPECT_FALSE(audio.SetBusVolume("Nowhere", 1.0f));
}

TEST(AudioServiceVoices, PastTheLimitTheLeastImportantPlaysUnheardUntilThereIsRoom)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    LoggingProvider logging;
    EngineAudioConfig config;
    config.Buses.push_back(EngineAudioBusConfig{ .Name = "Sfx", .MaxVoices = 100 });
    AudioService audio(logging, config);
    if (!audio.IsValid())
        GTEST_SKIP() << "no audio backend";
    const auto clip = std::make_shared<const AudioClip>(MakeClip());

    const VoiceId quiet = audio.Play(AudioClipKey{ 1 }, clip, { .Bus = "Sfx", .Gain = 0.2f, .Looping = true });
    std::vector<VoiceId> loud;
    for (std::uint32_t sound = 1; sound < AudioService::kMostSoundsHeard; ++sound)
        loud.push_back(audio.Play(AudioClipKey{ 1 }, clip, { .Bus = "Sfx", .Gain = 0.8f, .Looping = true }));
    EXPECT_TRUE(audio.IsHeard(quiet)) << "exactly as many as can be heard";

    const VoiceId important =
        audio.Play(AudioClipKey{ 1 }, clip, { .Bus = "Sfx", .Gain = 0.1f, .Priority = 1, .Looping = true });
    EXPECT_TRUE(audio.IsHeard(important));
    EXPECT_FALSE(audio.IsHeard(quiet));
    EXPECT_TRUE(audio.IsPlaying(quiet)) << "it goes on in silence";

    audio.Set(loud.front(), { .Gain = 0.0f });
    audio.Tick();
    EXPECT_TRUE(audio.IsHeard(quiet)) << "one moved out of earshot";

    audio.Set(loud.back(), { .Gain = std::numeric_limits<float>::infinity() });
    audio.Tick();
    EXPECT_FALSE(audio.IsHeard(loud.back())) << "the mixer plays such a gain as silence, so it takes no place";
}

TEST(AudioServiceVoices, OneHeardOnlyRingingKeepsItsPlaceWhileTheRoomRings)
{
    EngineAudioConfig config = SoundTestContent::Bus("Sfx", 100);
    config.Buses.front().Rings = true;
    SoundTestContent content(config);
    AudioService& audio = content.Audio;
    if (!audio.IsValid())
        GTEST_SKIP() << "no audio backend";
    const auto clip = std::make_shared<const AudioClip>(MakeClip());
    const VoiceId distant =
        audio.Play(AudioClipKey{ 1 }, clip, { .Bus = "Sfx", .Gain = 0.0f, .RoomShare = 1.0f, .Looping = true });
    for (std::uint32_t sound = 0; sound < AudioService::kMostSoundsHeard; ++sound)
        (void)audio.Play(AudioClipKey{ 1 }, clip, { .Bus = "Sfx", .Gain = 0.1f, .Looping = true });
    audio.Tick();
    EXPECT_FALSE(audio.IsHeard(distant)) << "nothing rings yet";
    audio.SetRoom({ .RingSeconds = 1.0f, .RingLevel = 0.5f });
    audio.Tick();
    EXPECT_TRUE(audio.IsHeard(distant));
    audio.SetRoomStrength(0.0f);
    EXPECT_FALSE(audio.IsHeard(distant));
}

TEST(AudioServiceVoices, AFullBusKeepsASoundHeardRingingOverASilentOne)
{
    EngineAudioConfig config = SoundTestContent::Bus("Sfx", 2);
    config.Buses.front().StealPolicy = VoiceStealPolicy::StealOldest;
    config.Buses.front().Rings = true;
    SoundTestContent content(config);
    AudioService& audio = content.Audio;
    if (!audio.IsValid())
        GTEST_SKIP() << "no audio backend";
    const auto clip = std::make_shared<const AudioClip>(MakeClip());
    const auto play = [&](float roomShare) {
        return audio.Play(AudioClipKey{ 1 }, clip, { .Bus = "Sfx", .Gain = 0.0f, .RoomShare = roomShare, .Looping = true });
    };
    audio.SetRoom({ .RingSeconds = 1.0f, .RingLevel = 0.5f });
    const VoiceId ringing = play(1.0f);
    const VoiceId silent = play(0.0f);
    EXPECT_TRUE(play(1.0f).IsValid());
    EXPECT_TRUE(audio.IsPlaying(ringing)) << "older, and heard";
    EXPECT_FALSE(audio.IsPlaying(silent));
    EXPECT_FALSE(play(0.0f).IsValid());
}

TEST(AudioServiceVoices, ASoundThatWouldOnlyRingTakesNoHeardOnesPlaceWhereNothingRings)
{
    EngineAudioConfig config = SoundTestContent::Bus("Sfx", 1);
    config.Buses.front().StealPolicy = VoiceStealPolicy::StealOldest;
    config.Buses.front().Rings = true;
    SoundTestContent content(config);
    AudioService& audio = content.Audio;
    if (!audio.IsValid())
        GTEST_SKIP() << "no audio backend";
    const auto clip = std::make_shared<const AudioClip>(MakeClip());
    const VoiceId heard = audio.Play(AudioClipKey{ 1 }, clip, { .Bus = "Sfx", .Gain = 1.0f, .Looping = true });
    EXPECT_FALSE(audio.Play(AudioClipKey{ 1 }, clip, { .Bus = "Sfx", .Gain = 0.0f, .RoomShare = 0.5f }).IsValid());
    EXPECT_TRUE(audio.IsPlaying(heard));
}

TEST(AudioServiceVoices, OnlyTheFirstOfTwoBusesRings)
{
    EngineAudioConfig config = SoundTestContent::Bus("Music", 2);
    config.Buses.push_back({ .Name = "World", .MaxVoices = 2, .Rings = true });
    config.Buses.push_back({ .Name = "Voices", .MaxVoices = 2, .Rings = true });
    SoundTestContent content(config);
    AudioService& audio = content.Audio;
    if (!audio.IsValid())
        GTEST_SKIP() << "no audio backend";
    ASSERT_TRUE(audio.HasRoom());
    audio.SetRoom({ .RingSeconds = 1.0f, .RingLevel = 0.5f });
    const auto clip = std::make_shared<const AudioClip>(MakeClip());
    const auto isHeardOn = [&](std::string_view bus) {
        return audio.IsHeard(audio.Play(AudioClipKey{ 1 }, clip, { .Bus = bus, .Gain = 0.0f, .RoomShare = 1.0f }));
    };
    EXPECT_TRUE(isHeardOn("World"));
    EXPECT_FALSE(isHeardOn("Voices"));
    EXPECT_FALSE(isHeardOn("Music"));
}

TEST(AudioServiceVoices, OneThatIsPausedMutedOrStandsStillTakesNoPlaceAmongTheHeard)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    LoggingProvider logging;
    AudioService audio(logging, SfxConfig());
    if (!audio.IsValid())
        GTEST_SKIP() << "no audio backend";
    const auto clip = std::make_shared<const AudioClip>(MakeClip());
    const VoiceId sound = audio.Play(AudioClipKey{ 1 }, clip, { .Bus = "Sfx", .Looping = true });
    ASSERT_TRUE(audio.IsHeard(sound));
    audio.Pause(sound);
    EXPECT_FALSE(audio.IsHeard(sound));
    audio.Resume(sound);
    EXPECT_TRUE(audio.IsHeard(sound));
    audio.Set(sound, { .Gain = 1.0f, .Pitch = 0.0f });
    audio.Tick();
    EXPECT_FALSE(audio.IsHeard(sound));
    audio.Set(sound, { .Gain = 1.0f });
    audio.Tick();
    EXPECT_TRUE(audio.IsHeard(sound));
    audio.SetBusMuted("Sfx", true);
    EXPECT_FALSE(audio.IsHeard(sound));
}

TEST(AudioServiceVoices, ABusIsUnderEverythingAboveIt)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    LoggingProvider logging;
    EngineAudioConfig config;
    config.Buses.push_back({ .Name = "World", .MaxVoices = 4, .LowPassHz = 900.0f });
    config.Buses.push_back({ .Name = "Steps", .MaxVoices = 4, .Parent = "World" });
    config.Buses.push_back({ .Name = "Music", .MaxVoices = 4, .Parent = "Nowhere" });
    AudioService audio(logging, config);
    if (!audio.IsValid())
        GTEST_SKIP() << "no audio backend";
    const auto clip = std::make_shared<const AudioClip>(MakeClip());
    const VoiceId step = audio.Play(AudioClipKey{ 1 }, clip, { .Bus = "Steps", .Looping = true });
    const VoiceId music = audio.Play(AudioClipKey{ 1 }, clip, { .Bus = "Music", .Looping = true });
    ASSERT_TRUE(audio.IsHeard(step));
    EXPECT_FLOAT_EQ(audio.GetLowPassHz(step), 900.0f);
    EXPECT_FLOAT_EQ(audio.GetLowPassHz(music), kUnfilteredHz);

    audio.SetBusMuted("World", true);
    EXPECT_FALSE(audio.IsHeard(step));
    EXPECT_TRUE(audio.IsHeard(music)) << "one under a bus that is not there is under none";
    audio.SetBusMuted("World", false);
    EXPECT_TRUE(audio.IsHeard(step));

    EXPECT_TRUE(audio.SetPlayerVolume("World", 0.0f));
    EXPECT_FALSE(audio.IsHeard(step));
    EXPECT_FLOAT_EQ(audio.GetBusVolume("World"), 1.0f) << "the game's own mix is as it was";
    EXPECT_FALSE(audio.SetPlayerVolume("Nowhere", 0.5f));
}

TEST(AudioServiceVoices, UnfocusedItIsSilentOnlyWhenThePlayerAsked)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    LoggingProvider logging;
    AudioService audio(logging, SfxConfig());
    if (!audio.IsValid())
        GTEST_SKIP() << "no audio backend";
    const auto clip = std::make_shared<const AudioClip>(MakeClip());
    const VoiceId sound = audio.Play(AudioClipKey{ 1 }, clip, { .Bus = "Sfx", .Looping = true });
    audio.SetWindowFocused(false);
    EXPECT_TRUE(audio.IsHeard(sound));
    audio.SetMuteUnfocused(true);
    EXPECT_FALSE(audio.IsHeard(sound));
    EXPECT_TRUE(audio.IsPlaying(sound)) << "it keeps time";
    audio.SetWindowFocused(true);
    EXPECT_TRUE(audio.IsHeard(sound));
}

TEST(AudioServiceVoices, AFullBusGivesUpItsLeastImportantSound)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    LoggingProvider logging;
    EngineAudioConfig config;
    config.Buses.push_back(
        EngineAudioBusConfig{ .Name = "Sfx", .MaxVoices = 2, .StealPolicy = VoiceStealPolicy::StealOldest });
    AudioService audio(logging, config);
    if (!audio.IsValid())
        GTEST_SKIP() << "no audio backend";
    const auto clip = std::make_shared<const AudioClip>(MakeClip());
    const auto play = [&](std::uint8_t priority) {
        return audio.Play(AudioClipKey{ 1 }, clip, { .Bus = "Sfx", .Priority = priority, .Looping = true });
    };
    const VoiceId alarm = play(5);
    const VoiceId step = play(1);
    const VoiceId shot = play(3);
    EXPECT_TRUE(audio.IsPlaying(alarm)) << "the oldest, and the most important";
    EXPECT_FALSE(audio.IsPlaying(step));
    EXPECT_TRUE(audio.IsPlaying(shot));
    EXPECT_FALSE(play(1).IsValid()) << "nothing here matters less";
}

TEST(AudioServiceVoices, AFullBusGivesUpASilentSoundFirstAndNoneForASilentOne)
{
    EngineAudioConfig config = SoundTestContent::Bus("Sfx", 2);
    config.Buses.front().StealPolicy = VoiceStealPolicy::StealOldest;
    SoundTestContent content(config);
    AudioService& audio = content.Audio;
    if (!audio.IsValid())
        GTEST_SKIP() << "no audio backend";
    const auto clip = std::make_shared<const AudioClip>(MakeClip());
    const auto play = [&](float gain) { return audio.Play(AudioClipKey{ 1 }, clip, { .Bus = "Sfx", .Gain = gain }); };
    const VoiceId near = play(1.0f);
    const VoiceId distant = play(0.0f);
    const VoiceId latest = play(1.0f);
    EXPECT_TRUE(audio.IsPlaying(near)) << "older, and heard";
    EXPECT_FALSE(audio.IsPlaying(distant));
    EXPECT_FALSE(play(0.0f).IsValid());
    EXPECT_TRUE(audio.IsPlaying(near));
    EXPECT_TRUE(audio.IsPlaying(latest));
}

TEST(AudioServiceVoices, TheOneItReplacesEndsOnlyWhenItStarts)
{
    SoundTestContent content(SoundTestContent::Bus("Sfx", 1));
    AudioService& audio = content.Audio;
    if (!audio.IsValid())
        GTEST_SKIP() << "no audio backend";
    const auto clip = std::make_shared<const AudioClip>(MakeClip());
    const VoiceId first = audio.Play(AudioClipKey{ 1 }, clip, { .Bus = "Sfx" });
    ASSERT_TRUE(first.IsValid());

    EXPECT_FALSE(audio.Play(AudioClipKey{ 1 }, clip, { .Bus = "Nowhere", .Replaces = first }).IsValid());
    EXPECT_TRUE(audio.IsPlaying(first));
    EXPECT_TRUE(audio.Play(AudioClipKey{ 1 }, clip, { .Bus = "Sfx", .Replaces = first }).IsValid())
        << "the bus is full and refuses, but this one makes its own room";
    EXPECT_FALSE(audio.IsPlaying(first));
}

TEST(AudioSystemSweep, LoopRestartsAcrossDormancyAndOneShotDoesNot)
{
    SoundTestContent content;
    if (!content.Audio.IsValid())
        GTEST_SKIP() << "no audio backend";
    const DataAssetHandle sound = content.AddTone("ambient");

    World world;
    SetupAudioWorld(world, content);
    const EntityId loop = world.CreateEntity();
    world.AddComponent(loop, AudioSourceComponent{ .Sound = sound, .Looping = true });
    const EntityId oneShot = world.CreateEntity();
    world.AddComponent(oneShot, AudioSourceComponent{ .Sound = sound, .Looping = false });

    AudioSystem system;
    const StoragePartitionSet active = ActivePartitions();
    const StoragePartitionSet dormant;

    system.Update(&content.Audio, world, active);
    const VoiceId firstLoopVoice = world.TryGet<AudioSourceComponent>(loop)->Voice;
    const VoiceId firstShotVoice = world.TryGet<AudioSourceComponent>(oneShot)->Voice;
    EXPECT_TRUE(content.Audio.IsPlaying(firstLoopVoice));
    EXPECT_TRUE(content.Audio.IsPlaying(firstShotVoice));
    EXPECT_TRUE(world.TryGet<AudioSourceComponent>(oneShot)->Started);

    system.Update(&content.Audio, world, dormant);
    EXPECT_FALSE(content.Audio.IsPlaying(firstLoopVoice));
    EXPECT_FALSE(content.Audio.IsPlaying(firstShotVoice));

    system.Update(&content.Audio, world, active);
    const VoiceId secondLoopVoice = world.TryGet<AudioSourceComponent>(loop)->Voice;
    EXPECT_NE(secondLoopVoice, firstLoopVoice);
    EXPECT_TRUE(content.Audio.IsPlaying(secondLoopVoice));

    const AudioSourceComponent* shot = world.TryGet<AudioSourceComponent>(oneShot);
    EXPECT_TRUE(shot->Started);
    EXPECT_FALSE(content.Audio.IsPlaying(shot->Voice));
}

TEST(AudioSystemSweep, ALoopTurnedOffPlaysItsEnd)
{
    SoundTestContent content;
    if (!content.Audio.IsValid())
        GTEST_SKIP() << "no audio backend";
    World world;
    SetupAudioWorld(world, content);
    const EntityId fan = world.CreateEntity();
    world.AddComponent(fan, AudioSourceComponent{ .Sound = content.AddRifle("", 0.5f), .Looping = true });

    AudioSystem system;
    system.Update(&content.Audio, world, ActivePartitions());
    const VoiceId voice = world.TryGet<AudioSourceComponent>(fan)->Voice;
    ASSERT_TRUE(content.Audio.IsPlaying(voice));
    world.TryGet<AudioSourceComponent>(fan)->PlayOnActive = false;
    system.Update(&content.Audio, world, ActivePartitions());
    EXPECT_TRUE(content.Audio.IsPlaying(voice)) << "its end is still to come";

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (content.Audio.IsPlaying(voice) && std::chrono::steady_clock::now() < deadline)
    {
        system.Update(&content.Audio, world, ActivePartitions());
        std::this_thread::yield();
    }
    EXPECT_FALSE(content.Audio.IsPlaying(voice));
}

TEST(AudioSystemSweep, NoServiceAndPlayOnActiveOffAreSilent)
{
    SoundTestContent content;
    const DataAssetHandle sound = content.AddTone("ambient");

    World world;
    SetupAudioWorld(world, content);
    const EntityId entity = world.CreateEntity();
    world.AddComponent(entity, AudioSourceComponent{ .Sound = sound, .Looping = true, .PlayOnActive = false });

    AudioSystem system;
    system.Update(nullptr, world, ActivePartitions());
    EXPECT_FALSE(world.TryGet<AudioSourceComponent>(entity)->Voice.IsValid());
    system.Update(&content.Audio, world, ActivePartitions());
    EXPECT_FALSE(world.TryGet<AudioSourceComponent>(entity)->Voice.IsValid());
}

// A process nobody is listening to holds no playback device: a dedicated host
// mixes nothing, and asking for a device it will never use reports a failure
// on a machine with no sound card that was never a problem. The service is
// still constructed, in the same invalid state a failed open leaves, which is
// what every consumer already checks for.
TEST(AudioService, PlaybackDisabledOpensNoDevice)
{
    LoggingProvider logging;
    EngineAudioConfig config;
    config.EnablePlayback = false;
    config.Buses.push_back(EngineAudioBusConfig{ .Name = "Sfx", .MaxVoices = 4 });

    AudioService audio(logging, config);

    EXPECT_FALSE(audio.IsValid())
        << "no device means nothing can play, exactly as a failed open reports";
    EXPECT_TRUE(audio.SetBusVolume("Sfx", 0.5f)) << "its buses are there all the same";
    EXPECT_FLOAT_EQ(audio.GetBusVolume("Sfx"), 0.5f);
}
