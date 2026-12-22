// The most important track that is wanted plays, and one goes into the next with no silence between.

#include "../core/AudioOggFixture.h"
#include "SoundTestContent.h"

#include <app/GameContexts.h>
#include <audio/AudioClipLoader.h>
#include <audio/AudioSystem.h>
#include <audio/AudioVerbs.h>
#include <audio/MusicSourceComponent.h>
#include <ecs/StoragePartitionSet.h>
#include <render/PresentationLifetimeSystem.h>
#include <runtime/RuntimeFrameLoop.h>

#include <gtest/gtest.h>

#include <chrono>
#include <format>
#include <initializer_list>
#include <span>
#include <string_view>
#include <thread>
#include <vector>

namespace
{
constexpr std::string_view kSine = "asset://audio/sine.ogg#compressed"; // 46 ms

EngineAudioConfig MusicBus(std::uint8_t mostVoices = 2)
{
    return SoundTestContent::Bus("Music", mostVoices);
}

struct MusicWorld : SoundTestContent
{
    explicit MusicWorld(const EngineAudioConfig& config = MusicBus())
        : SoundTestContent(config)
    {
        (void)Tracks.Register(kSine, *LoadCompressedClipFromOggBytes(std::as_bytes(std::span(kSineOggFixture))));
        Publish(Entities);
        Entities.RegisterComponent<MusicSourceComponent>();
        Zones.Add(StoragePartitionId::Default());
    }

    DataAssetHandle AddTrack(std::string_view name, std::string_view json)
    {
        return Definitions.Register(std::format("asset://music/{}.sdata", name), std::string(kMusicTrackType),
                                    Compile<MusicTrack>(json));
    }

    // Fades take a second each way.
    DataAssetHandle AddLoop(std::string_view name)
    {
        return AddTrack(name, std::format(R"({{ "loop": "{}", "fade_in": 1, "fade_out": 1 }})", kSine));
    }

    void Decode()
    {
        Tasks.PumpWork();
        Tasks.DrainCompletions();
    }

    // Asks, lets what that needs be decoded, and goes on for `seconds`.
    void Want(std::initializer_list<MusicRequest> wanted, double seconds)
    {
        Music.Update(wanted, 0.0);
        Decode();
        Music.Update(wanted, seconds);
        Audio.Tick();
    }

    void Frame(double seconds)
    {
        Decode();
        FrameUpdateContext ctx{ .Config = Config, .Runtime = Runtime, .Input = Input, .WallDeltaSeconds = seconds,
                                .Presentation = {}, .Entities = Entities, .Partitions = Zones };
        PresentationLifetimeSystem{}.FrameUpdate(ctx);
        System.Update(&Audio, Entities, Zones, 0.0, seconds);
    }

    EngineConfig Config;
    RuntimeFrameLoop Runtime;
    InputFrame Input;
    World Entities;
    StoragePartitionSet Zones;
    AudioSystem System;
};
} // namespace

#define SKIP_WITHOUT_AUDIO(scene)                                                                                      \
    if (!(scene).Sounds.CanPlay())                                                                                     \
    GTEST_SKIP() << "no audio backend"

TEST(Music, FadesInOverItsTimeAndOutOverItsOwn)
{
    MusicWorld scene;
    SKIP_WITHOUT_AUDIO(scene);
    const DataAssetHandle calm = scene.AddLoop("calm");
    scene.Want({ { .Track = calm } }, 0.5);
    EXPECT_NEAR(scene.Music.VolumeOf(calm), 0.7071f, 1e-3f);
    scene.Want({ { .Track = calm } }, 0.5);
    EXPECT_FLOAT_EQ(scene.Music.VolumeOf(calm), 1.0f);
    scene.Want({}, 0.5);
    EXPECT_NEAR(scene.Music.VolumeOf(calm), 0.7071f, 1e-3f);
    scene.Want({}, 0.6);
    EXPECT_EQ(scene.Music.VolumeOf(calm), 0.0f);
}

TEST(Music, OneTrackHoldsUntilTheNextIsReadyAndTheyCrossWithoutADip)
{
    MusicWorld scene;
    SKIP_WITHOUT_AUDIO(scene);
    const DataAssetHandle calm = scene.AddLoop("calm");
    const DataAssetHandle fight = scene.AddLoop("fight");
    scene.Want({ { .Track = calm } }, 2.0);

    const MusicRequest wanted[] = { { .Track = calm }, { .Track = fight, .Priority = 1 } };
    scene.Music.Update(wanted, 5.0);
    scene.Music.Update(wanted, 5.0);
    EXPECT_FLOAT_EQ(scene.Music.VolumeOf(calm), 1.0f) << "nothing of the other is decoded yet";
    scene.Decode();
    for (int step = 0; step < 9; ++step)
    {
        scene.Music.Update(wanted, 0.1);
        const float out = scene.Music.VolumeOf(calm);
        const float in = scene.Music.VolumeOf(fight);
        EXPECT_NEAR(out * out + in * in, 1.0f, 1e-3f) << "step " << step;
    }
    scene.Music.Update(wanted, 0.2);
    EXPECT_FLOAT_EQ(scene.Music.VolumeOf(fight), 1.0f);
    EXPECT_EQ(scene.Music.VolumeOf(calm), 0.0f);
}

TEST(Music, WantedAgainBeforeItHasGoneItComesBackFromWhereItIs)
{
    MusicWorld scene;
    SKIP_WITHOUT_AUDIO(scene);
    const DataAssetHandle calm = scene.AddLoop("calm");
    const DataAssetHandle fight = scene.AddLoop("fight");
    scene.Want({ { .Track = calm } }, 2.0);
    scene.Want({ { .Track = fight } }, 0.5);
    ASSERT_NEAR(scene.Music.VolumeOf(calm), 0.7071f, 1e-3f);
    scene.Music.Update(std::vector<MusicRequest>{ { .Track = calm } }, 0.25);
    EXPECT_GT(scene.Music.VolumeOf(calm), 0.9f);
    EXPECT_LT(scene.Music.VolumeOf(fight), 0.4f);
}

TEST(Music, AThirdTrackCutsTheQuietestShort)
{
    MusicWorld scene;
    SKIP_WITHOUT_AUDIO(scene);
    const DataAssetHandle first = scene.AddLoop("first");
    const DataAssetHandle second = scene.AddLoop("second");
    const DataAssetHandle third = scene.AddLoop("third");
    scene.Want({ { .Track = first } }, 2.0);
    scene.Want({ { .Track = second } }, 0.75);
    ASSERT_GT(scene.Music.VolumeOf(first), 0.0f);
    scene.Want({ { .Track = third } }, 0.1);
    EXPECT_EQ(scene.Music.VolumeOf(first), 0.0f);
    EXPECT_GT(scene.Music.VolumeOf(second), 0.0f);
    EXPECT_GT(scene.Music.VolumeOf(third), 0.0f);
}

TEST(Music, OnABusWithRoomForOneTheNextWaitsForTheLastToGo)
{
    MusicWorld scene{ MusicBus(1) };
    SKIP_WITHOUT_AUDIO(scene);
    const DataAssetHandle first = scene.AddLoop("first");
    const DataAssetHandle second = scene.AddLoop("second");
    scene.Want({ { .Track = first } }, 2.0);
    scene.Want({ { .Track = second } }, 0.5);
    EXPECT_GT(scene.Music.VolumeOf(first), 0.0f);
    EXPECT_EQ(scene.Music.VolumeOf(second), 0.0f);
    scene.Want({ { .Track = second } }, 0.6);
    scene.Want({ { .Track = second } }, 1.0);
    EXPECT_EQ(scene.Music.VolumeOf(first), 0.0f);
    EXPECT_FLOAT_EQ(scene.Music.VolumeOf(second), 1.0f);
}

TEST(Music, OfTracksThatMatterAsMuchTheOnePlayingGoesOnWhateverTheOrder)
{
    MusicWorld scene;
    SKIP_WITHOUT_AUDIO(scene);
    const DataAssetHandle first = scene.AddLoop("first");
    const DataAssetHandle second = scene.AddLoop("second");
    scene.Want({ { .Track = second } }, 2.0);
    scene.Want({ { .Track = first }, { .Track = second } }, 2.0);
    EXPECT_FLOAT_EQ(scene.Music.VolumeOf(second), 1.0f);
    scene.Want({ { .Track = second }, { .Track = first } }, 2.0);
    EXPECT_FLOAT_EQ(scene.Music.VolumeOf(second), 1.0f);
    scene.Want({ { .Track = second }, { .Track = first, .Priority = 1 } }, 2.0);
    EXPECT_FLOAT_EQ(scene.Music.VolumeOf(first), 1.0f);
}

TEST(Music, OneThatHasEndedGivesWayUntilItIsAskedForAnew)
{
    MusicWorld scene;
    SKIP_WITHOUT_AUDIO(scene);
    const DataAssetHandle calm = scene.AddLoop("calm");
    const DataAssetHandle won = scene.AddTrack("won", std::format(R"({{ "opening": "{}", "fade_out": 0 }})", kSine));
    const std::initializer_list<MusicRequest> both{ { .Track = calm }, { .Track = won, .Priority = 5 } };
    scene.Want(both, 0.0);
    ASSERT_FLOAT_EQ(scene.Music.VolumeOf(won), 1.0f);
    // The device hears it in real time, so this waits for it as a game would.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (scene.Music.VolumeOf(won) > 0.0f && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        scene.Want(both, 0.0);
    }
    scene.Want(both, 2.0);
    EXPECT_EQ(scene.Music.VolumeOf(won), 0.0f);
    EXPECT_FLOAT_EQ(scene.Music.VolumeOf(calm), 1.0f);
    scene.Want({ { .Track = calm } }, 0.0);
    scene.Want(both, 0.0);
    EXPECT_FLOAT_EQ(scene.Music.VolumeOf(won), 1.0f);
}

TEST(Music, OneThatCannotBePlayedGivesWay)
{
    MusicWorld scene;
    SKIP_WITHOUT_AUDIO(scene);
    const DataAssetHandle calm = scene.AddLoop("calm");
    const DataAssetHandle lost = scene.AddTrack("lost", R"({ "loop": "asset://audio/nowhere.ogg#compressed" })");
    scene.Want({ { .Track = calm }, { .Track = lost, .Priority = 5 } }, 2.0);
    EXPECT_FLOAT_EQ(scene.Music.VolumeOf(calm), 1.0f);
}

TEST(Music, OneWithNothingInItThatCanBeDecodedGivesWay)
{
    MusicWorld scene;
    SKIP_WITHOUT_AUDIO(scene);
    const DataAssetHandle calm = scene.AddLoop("calm");
    (void)scene.Tracks.Register("asset://audio/noise.ogg#compressed",
                                CompressedClip{ .Vorbis = std::vector<std::byte>(64), .SampleRate = 22050,
                                                .ChannelCount = 1, .FrameCount = 1024 });
    const DataAssetHandle noise = scene.AddTrack("noise", R"({ "loop": "asset://audio/noise.ogg#compressed" })");
    const std::initializer_list<MusicRequest> both{ { .Track = calm }, { .Track = noise, .Priority = 5 } };
    scene.Want(both, 0.0);
    scene.Want(both, 2.0);
    EXPECT_FLOAT_EQ(scene.Music.VolumeOf(calm), 1.0f);
}

TEST(Music, OneOnABusThatDoesNotExistGivesWayAndCutsNothing)
{
    MusicWorld scene;
    SKIP_WITHOUT_AUDIO(scene);
    const DataAssetHandle first = scene.AddLoop("first");
    const DataAssetHandle second = scene.AddLoop("second");
    const DataAssetHandle lost = scene.AddTrack("lost", std::format(R"({{ "loop": "{}", "bus": "Nowhere" }})", kSine));
    scene.Want({ { .Track = first } }, 2.0);
    scene.Want({ { .Track = second } }, 0.5);
    scene.Want({ { .Track = second }, { .Track = lost, .Priority = 5 } }, 0.25);
    EXPECT_GT(scene.Music.VolumeOf(first), 0.0f);
    EXPECT_GT(scene.Music.VolumeOf(second), 0.9f);
}

TEST(Music, ALoopGivenToAnOpeningWhileItPlaysDoesNotMakeTheOpeningRepeat)
{
    MusicWorld scene;
    SKIP_WITHOUT_AUDIO(scene);
    const DataAssetHandle won = scene.AddTrack("won", std::format(R"({{ "opening": "{}" }})", kSine));
    scene.Want({ { .Track = won } }, 0.0);
    ASSERT_GT(scene.Music.VolumeOf(won), 0.0f);
    ASSERT_TRUE(scene.Definitions.ReloadInPlace(
        "asset://music/won.sdata", std::string(kMusicTrackType),
        scene.Compile<MusicTrack>(std::format(R"({{ "opening": "{0}", "loop": "{0}" }})", kSine))));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (scene.Music.VolumeOf(won) > 0.0f && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        scene.Want({ { .Track = won } }, 0.0);
    }
    scene.Want({ { .Track = won } }, 0.0);
    EXPECT_EQ(scene.Music.VolumeOf(won), 0.0f);
}

TEST(Music, OneUnloadedWhileItPlaysStillFadesOut)
{
    MusicWorld scene;
    SKIP_WITHOUT_AUDIO(scene);
    const DataAssetHandle calm = scene.AddLoop("calm");
    scene.Want({ { .Track = calm } }, 2.0);
    scene.Definitions.Release(calm);
    ASSERT_FALSE(scene.Music.Find("asset://music/calm.sdata").IsValid());
    scene.Want({ { .Track = calm } }, 0.5);
    EXPECT_NEAR(scene.Music.VolumeOf(calm), 0.7071f, 1e-3f);
}

TEST(MusicSources, APlaceWantsItsMusicWhileItsZoneIsHeard)
{
    MusicWorld scene;
    SKIP_WITHOUT_AUDIO(scene);
    const DataAssetHandle calm = scene.AddLoop("calm");
    const EntityId place = scene.Entities.CreateEntity();
    scene.Entities.AddComponent(place, MusicSourceComponent{ .Track = calm });
    const auto volumeAfter = [&](double seconds) {
        scene.Frame(0.0);
        scene.Frame(seconds);
        return scene.Music.VolumeOf(calm);
    };
    EXPECT_FLOAT_EQ(volumeAfter(1.0), 1.0f);
    scene.Zones = {};
    EXPECT_EQ(volumeAfter(1.0), 0.0f);
    scene.Zones.Add(StoragePartitionId::Default());
    EXPECT_FLOAT_EQ(volumeAfter(1.0), 1.0f);
    scene.Entities.DestroyEntity(place);
    EXPECT_EQ(volumeAfter(1.0), 0.0f);
}

TEST(AudioVerbs, MusicIsWantedAsLongAsTheLeaseAndNoLongerThanItsHolder)
{
    MusicWorld scene;
    SKIP_WITHOUT_AUDIO(scene);
    const DataAssetHandle calm = scene.AddLoop("calm");
    const DataAssetHandle fight = scene.AddLoop("fight");
    const AssetRef calmRef{ .Type = AssetType::Data, .Path = "asset://music/calm.sdata" };
    const AssetRef fightRef{ .Type = AssetType::Data, .Path = "asset://music/fight.sdata" };
    const AssetRef nowhere{ .Type = AssetType::Data, .Path = "asset://music/nowhere.sdata" };
    AudioOperations audio(scene.Entities);
    VerbInvocation place;
    place.Owner.Entity = scene.Entities.CreateEntity();
    VerbInvocation enemy;
    enemy.Owner.Entity = scene.Entities.CreateEntity();
    const auto loudest = [&] {
        scene.Frame(0.0);
        scene.Frame(1.0);
        return scene.Music.VolumeOf(fight) > 0.9f ? fight : scene.Music.VolumeOf(calm) > 0.9f ? calm : DataAssetHandle{};
    };

    EXPECT_EQ(audio.HoldMusic(place, { &nowhere }, 0), VerbAdmission::Refused);
    EXPECT_EQ(audio.HoldMusic(place, { &calmRef }, 0), VerbAdmission::Accepted);
    EXPECT_EQ(loudest(), calm);
    EXPECT_EQ(audio.HoldMusic(enemy, { &fightRef }, 1), VerbAdmission::Accepted);
    EXPECT_EQ(loudest(), fight);
    scene.Entities.DestroyEntity(enemy.Owner.Entity);
    EXPECT_EQ(loudest(), calm);
    EXPECT_EQ(audio.EndMusic(place), VerbAdmission::Accepted);
    EXPECT_EQ(loudest(), DataAssetHandle{});
}

TEST(AudioVerbs, MusicIsRefusedWhereNothingCanBeHeard)
{
    MusicWorld scene{ SoundTestContent::NoDevice() };
    (void)scene.AddLoop("calm");
    const AssetRef calm{ .Type = AssetType::Data, .Path = "asset://music/calm.sdata" };
    AudioOperations audio(scene.Entities);
    VerbInvocation held;
    held.Owner.Entity = scene.Entities.CreateEntity();
    EXPECT_EQ(audio.HoldMusic(held, { &calm }, 0), VerbAdmission::Unavailable);
}
