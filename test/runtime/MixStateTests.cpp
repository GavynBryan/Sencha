// A mix state fades in while something holds it and out once nothing does.

#include "SoundTestContent.h"

#include <audio/AudioSystem.h>
#include <audio/AudioVerbs.h>
#include <audio/MixStateHolds.h>
#include <ecs/StoragePartitionSet.h>

#include <gtest/gtest.h>

#include <array>
#include <vector>

namespace
{
constexpr std::string_view kHalfMusic =
    R"({ "changes": [ { "bus": "Music", "gain": 0.5 } ], "fade_in": 1, "fade_out": 2 })";

EngineAudioConfig MusicAndSpeech()
{
    EngineAudioConfig config = SoundTestContent::Bus("Music", 4);
    config.Buses.push_back({ .Name = "Sfx", .MaxVoices = 4 });
    return config;
}

struct MixWorld : SoundTestContent
{
    MixWorld()
        : SoundTestContent(MusicAndSpeech())
    {
        Publish(Entities);
    }

    void Frame(double seconds) { System.Update(&Audio, Entities, StoragePartitionSet{}, 0.0, seconds); }

    World Entities;
    AudioSystem System;
};
} // namespace

TEST(MixFader, FadesInOverItsTimeAndOutOverItsOwn)
{
    SoundTestContent content{ SoundTestContent::NoDevice() };
    const std::array held{ content.AddMixState("half", kHalfMusic) };
    const auto gainAfter = [&](std::span<const DataAssetHandle> states, double seconds) {
        content.Mix.Update(states, seconds);
        return content.Mix.Changes().empty() ? 1.0f : content.Mix.Changes()[0].Gain;
    };
    EXPECT_FLOAT_EQ(gainAfter(held, 0.5), 0.75f);
    EXPECT_FLOAT_EQ(gainAfter({}, 0.5), 0.875f) << "let go half way in, it goes back from there";
    EXPECT_FLOAT_EQ(gainAfter(held, 5.0), 0.5f);
    EXPECT_FLOAT_EQ(gainAfter(held, 5.0), 0.5f);
    EXPECT_FLOAT_EQ(gainAfter({}, 1.0), 0.75f);
    EXPECT_FLOAT_EQ(gainAfter({}, 1.0), 1.0f);
    EXPECT_TRUE(content.Mix.Changes().empty()) << "and is then out of the way";
}

TEST(MixFader, WithNoFadeItIsAtOnce)
{
    SoundTestContent content{ SoundTestContent::NoDevice() };
    const std::array held{ content.AddMixState(
        "cut", R"({ "changes": [ { "bus": "Music", "gain": 0 } ], "fade_in": 0, "fade_out": 0 })") };
    content.Mix.Update(held, 0.001);
    ASSERT_EQ(content.Mix.Changes().size(), 1u);
    EXPECT_EQ(content.Mix.Changes()[0].Gain, 0.0f);
    content.Mix.Update({}, 0.001);
    EXPECT_TRUE(content.Mix.Changes().empty());
}

TEST(MixFader, HeldTwiceItCountsOnce)
{
    SoundTestContent content{ SoundTestContent::NoDevice() };
    const DataAssetHandle state = content.AddMixState("half", kHalfMusic);
    content.Mix.Update(std::array{ state, state }, 5.0);
    ASSERT_EQ(content.Mix.Changes().size(), 1u);
    EXPECT_FLOAT_EQ(content.Mix.Changes()[0].Gain, 0.5f);
}

TEST(MixFader, OneUnloadedWhileInForceStillFadesOut)
{
    SoundTestContent content{ SoundTestContent::NoDevice() };
    const DataAssetHandle state = content.AddMixState("half", kHalfMusic);
    content.Mix.Update(std::array{ state }, 5.0);
    content.Definitions.Release(state);
    ASSERT_FALSE(content.Mix.Find("asset://mix/half.sdata").IsValid());
    content.Mix.Update({}, 1.0);
    ASSERT_EQ(content.Mix.Changes().size(), 1u);
    EXPECT_FLOAT_EQ(content.Mix.Changes()[0].Gain, 0.75f);
}

TEST(AudioServiceMix, ChangesToOneBusMultiplyAndTheLowestLowPassWinsInEitherOrder)
{
    MixWorld scene;
    if (!scene.Sounds.CanPlay())
        GTEST_SKIP() << "no audio backend";
    const VoiceId music = scene.Audio.Play(AudioClipKey{ 1 }, std::make_shared<const AudioClip>(scene.MakeClip()),
                                           { .Bus = "Music", .Looping = true });
    const BusChange muffled{ .Bus = "Music", .LowPassHz = 800.0f };
    const BusChange silent{ .Bus = "Music", .Gain = 0.0f, .LowPassHz = 2000.0f };
    const BusChange lost{ .Bus = "Nowhere", .Gain = 0.0f };
    for (const std::array<BusChange, 3>& changes : { std::array{ muffled, silent, lost }, std::array{ lost, silent, muffled } })
    {
        scene.Audio.SetBusChanges(changes);
        scene.Audio.Tick();
        EXPECT_FLOAT_EQ(scene.Audio.GetLowPassHz(music), 800.0f);
        EXPECT_FALSE(scene.Audio.IsHeard(music));
    }
    EXPECT_FLOAT_EQ(scene.Audio.GetBusVolume("Music"), 1.0f) << "the game's own mix is as it was";
    scene.Audio.SetBusChanges({});
    scene.Audio.Tick();
    EXPECT_FLOAT_EQ(scene.Audio.GetLowPassHz(music), kUnfilteredHz);
    EXPECT_TRUE(scene.Audio.IsHeard(music));
}

TEST(MixStates, ASoundHoldsItsOwnWhileItPlaysInReach)
{
    MixWorld scene;
    if (!scene.Sounds.CanPlay())
        GTEST_SKIP() << "no audio backend";
    (void)scene.AddMixState("muffled", R"({ "changes": [ { "bus": "Music", "low_pass": 800 } ], "fade_in": 0, "fade_out": 0 })");
    const VoiceId music = scene.Audio.Play(AudioClipKey{ 1 }, std::make_shared<const AudioClip>(scene.MakeClip()),
                                           { .Bus = "Music", .Looping = true });
    const DataAssetHandle line = scene.AddTone(
        "line", R"(, "mix_state": "asset://mix/muffled.sdata", "falloff": { "inner": 1, "outer": 10 })");
    const Transform3f here = Transform3f::Identity();
    scene.Sounds.Update(scene.Entities, &here, 0.0, 0.0);

    const VoiceId far = scene.Sounds.Play(scene.Entities, line, { .Looping = true, .Point = Vec3d(50.0f, 0.0f, 0.0f) });
    ASSERT_TRUE(far.IsValid());
    scene.Frame(0.1);
    EXPECT_FLOAT_EQ(scene.Audio.GetLowPassHz(music), kUnfilteredHz) << "too far away to hear";

    const VoiceId near = scene.Sounds.Play(scene.Entities, line, { .Looping = true, .Point = Vec3d::Zero() });
    ASSERT_TRUE(near.IsValid());
    scene.Frame(0.1);
    EXPECT_NEAR(scene.Audio.GetLowPassHz(music), 800.0f, 0.1f);
    scene.Sounds.Stop(near);
    scene.Frame(0.1);
    EXPECT_FLOAT_EQ(scene.Audio.GetLowPassHz(music), kUnfilteredHz);
}

TEST(AudioVerbs, AMixLastsAsLongAsTheLeaseAndNoLongerThanItsHolder)
{
    MixWorld scene;
    if (!scene.Sounds.CanPlay())
        GTEST_SKIP() << "no audio backend";
    (void)scene.AddMixState("cut", R"({ "changes": [ { "bus": "Music", "gain": 0 } ], "fade_in": 0, "fade_out": 0 })");
    (void)scene.AddTone("tone");
    const AssetRef cut{ .Type = AssetType::Data, .Path = "asset://mix/cut.sdata" };
    const AssetRef sound{ .Type = AssetType::Data, .Path = "asset://sounds/tone.sdata" };
    AudioOperations audio(scene.Entities);
    VerbInvocation first;
    first.Owner.Entity = scene.Entities.CreateEntity();
    VerbInvocation second;
    second.Owner.Entity = scene.Entities.CreateEntity();
    const auto inForce = [&] {
        SweepMixStateHolders(scene.Entities);
        scene.Frame(0.1);
        return !scene.Mix.Changes().empty();
    };

    EXPECT_EQ(audio.HoldMix(first, { &sound }), VerbAdmission::Refused) << "it is not a mix state";
    EXPECT_EQ(audio.HoldMix(first, { &cut }), VerbAdmission::Accepted);
    EXPECT_EQ(audio.HoldMix(second, { &cut }), VerbAdmission::Accepted);
    EXPECT_TRUE(inForce());
    EXPECT_EQ(audio.EndMix(first), VerbAdmission::Accepted);
    EXPECT_TRUE(inForce()) << "the other still holds it";
    scene.Entities.DestroyEntity(second.Owner.Entity);
    EXPECT_FALSE(inForce());
}
