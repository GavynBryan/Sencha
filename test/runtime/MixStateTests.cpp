// A mix state fades in while something holds it and out once nothing does.

#include "SoundTestContent.h"

#include <app/GameContexts.h>
#include <audio/AudioSystem.h>
#include <audio/AudioVerbs.h>
#include <presentation/DataAssetHolds.h>
#include <ecs/StoragePartitionSet.h>
#include <render/PresentationLifetimeSystem.h>
#include <runtime/RuntimeFrameLoop.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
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
    explicit MixWorld(const EngineAudioConfig& config = MusicAndSpeech())
        : SoundTestContent(config)
    {
        Publish(Entities);
    }

    void Frame(double seconds)
    {
        const StoragePartitionSet partitions;
        FrameUpdateContext ctx{ .Config = Config, .Runtime = Runtime, .Input = Input, .WallDeltaSeconds = seconds,
                                .Presentation = {}, .Entities = Entities, .Partitions = partitions };
        PresentationLifetimeSystem{}.FrameUpdate(ctx);
        System.Update(&Audio, Entities, partitions, 0.0, seconds);
    }

    EngineConfig Config;
    RuntimeFrameLoop Runtime;
    InputFrame Input;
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

TEST(MixFader, ItLingersInFullAndThenFadesWithoutLosingTime)
{
    SoundTestContent content{ SoundTestContent::NoDevice() };
    const std::array held{ content.AddMixState(
        "speech", R"({ "changes": [ { "bus": "Music", "gain": 0 } ], "fade_in": 0, "linger": 1, "fade_out": 2 })") };
    const auto gainAfter = [&](std::span<const DataAssetHandle> states, double seconds) {
        content.Mix.Update(states, seconds);
        return content.Mix.Changes()[0].Gain;
    };
    EXPECT_FLOAT_EQ(gainAfter(held, 0.1), 0.0f);
    EXPECT_FLOAT_EQ(gainAfter({}, 0.75), 0.0f);
    EXPECT_FLOAT_EQ(gainAfter(held, 0.1), 0.0f);
    EXPECT_FLOAT_EQ(gainAfter({}, 0.75), 0.0f) << "each hold starts it again";
    EXPECT_FLOAT_EQ(gainAfter({}, 0.75), 0.25f) << "half a second past the end of it";
    EXPECT_FLOAT_EQ(gainAfter({}, 0.5), 0.5f);
}

TEST(MixFader, TheLowPassMovesByRatio)
{
    SoundTestContent content{ SoundTestContent::NoDevice() };
    const std::array held{ content.AddMixState(
        "water", R"({ "changes": [ { "bus": "Music", "low_pass": 800 } ], "fade_in": 1 })") };
    content.Mix.Update(held, 0.5);
    ASSERT_EQ(content.Mix.Changes().size(), 1u);
    EXPECT_NEAR(content.Mix.Changes()[0].LowPassHz, 4000.0f, 1.0f) << "as far below 20000 as it is above 800";
}

TEST(MixFader, AWaverDriftsBothWaysAsFarAsItSaysAndSlowly)
{
    SoundTestContent content{ SoundTestContent::NoDevice() };
    const std::array held{ content.AddMixState(
        "water", R"({ "changes": [ { "bus": "Sfx", "waver": 0.5 }, { "bus": "Music" } ], "fade_in": 1, "fade_out": 1 })") };
    constexpr double kFrame = 1.0 / 60.0;
    const auto semitonesOff = [&](std::span<const DataAssetHandle> states) {
        content.Mix.Update(states, kFrame);
        EXPECT_EQ(content.Mix.Changes()[1].Pitch, 1.0f) << "the other bus holds its pitch";
        return 12.0f * std::log2(content.Mix.Changes()[0].Pitch);
    };
    float before = semitonesOff(held);
    EXPECT_NEAR(before, 0.0f, 0.02f) << "it fades in";
    float lowest = 0.0f;
    float highest = 0.0f;
    for (int frame = 0; frame < 60 * 60; ++frame)
    {
        const float now = semitonesOff(held);
        EXPECT_LT(std::abs(now - before), 0.05f) << "a step the ear could hear, at " << frame;
        lowest = std::min(lowest, now);
        highest = std::max(highest, now);
        before = now;
    }
    EXPECT_GT(highest, 0.45f);
    EXPECT_LE(highest, 0.5001f);
    EXPECT_LT(lowest, -0.45f);
    EXPECT_GE(lowest, -0.5001f);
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
    const BusChange muffled{ .Bus = "Music", .Gain = 0.02f, .LowPassHz = 800.0f };
    // Either alone is still heard; a thousandth is where silence begins.
    const BusChange faint{ .Bus = "Music", .Gain = 0.02f, .LowPassHz = 2000.0f };
    scene.Audio.SetBusChanges(std::array{ faint });
    scene.Audio.Tick();
    ASSERT_TRUE(scene.Audio.IsHeard(music));
    const BusChange lost{ .Bus = "Nowhere", .Gain = 0.0f };
    for (const std::array<BusChange, 3>& changes : { std::array{ muffled, faint, lost }, std::array{ lost, faint, muffled } })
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

TEST(MixFader, AWaverComesInAndGoesWithItsState)
{
    SoundTestContent content{ SoundTestContent::NoDevice() };
    const std::array held{ content.AddMixState(
        "water", R"({ "changes": [ { "bus": "Sfx", "waver": 0.5 } ], "fade_in": 1, "fade_out": 1 })") };
    const auto semitonesOffAfter = [&](std::span<const DataAssetHandle> states, double seconds) {
        content.Mix.Update(states, seconds);
        return 12.0f * std::log2(content.Mix.Changes()[0].Pitch);
    };
    content.Mix.Update({}, 0.4); // to where the drift is nearly at its farthest
    EXPECT_NEAR(semitonesOffAfter(held, 0.01), 0.0f, 0.02f);
    EXPECT_GT(std::abs(semitonesOffAfter(held, 1.9)), 0.3f);
    EXPECT_NEAR(semitonesOffAfter({}, 0.98), 0.0f, 0.02f);
}

TEST(AudioServiceMix, APitchChangeReachesTheSoundsOnItsBusAndNoOthers)
{
    SoundWorld scene{ MusicAndSpeech() };
    if (!scene.Sounds.CanPlay())
        GTEST_SKIP() << "no audio backend";
    const auto play = [&](std::string_view name, std::string_view bus) {
        return scene.Sounds.Play(scene.Entities, scene.AddTone(name, std::format(R"(, "bus": "{}")", bus)), {});
    };
    scene.Audio.SetBusChanges(std::array{ BusChange{ .Bus = "Sfx", .Pitch = 8.0f } }); // gone with the next
    scene.Audio.SetBusChanges(std::array{ BusChange{ .Bus = "Music", .Pitch = 8.0f }, BusChange{ .Bus = "Music" } });
    const VoiceId steady = play("steady", "Sfx");
    const VoiceId hurried = play("hurried", "Music");
    ASSERT_TRUE(scene.Sounds.IsPlaying(steady));
    ASSERT_TRUE(scene.WaitUntilOver(hurried));
    scene.Frame(); // both can end between two looks of the last one
    EXPECT_TRUE(scene.Sounds.IsPlaying(steady)) << "it is as long and started first, so it was not hurried";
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

TEST(DataAssetHolds, AnOwnerThatHoldsAnotherLetsGoOfTheOneBefore)
{
    World world;
    const DataAssetHandle calm{ .Index = 1, .Generation = 1 };
    const DataAssetHandle fight{ .Index = 2, .Generation = 1 };
    const PresentationOwner first{ .Writer = { 1 }, .Holder = { .Entity = world.CreateEntity(), .Key = 1 } };
    const PresentationOwner second{ .Writer = first.Writer, .Holder = { .Entity = first.Holder.Entity, .Key = 2 } };
    const auto holdersOf = [&](DataAssetHandle asset) {
        std::size_t holders = 0;
        ForEachDataAssetHeld<MixState>(world, [&](DataAssetHandle held, const std::vector<DataAssetHold>& by) {
            holders += held == asset ? by.size() : 0;
        });
        return holders;
    };
    HoldDataAsset<MixState>(world, calm, first);
    HoldDataAsset<MixState>(world, calm, second);
    HoldDataAsset<MixState>(world, fight, first);
    EXPECT_EQ(holdersOf(calm), 1u) << "the other holder's";
    EXPECT_EQ(holdersOf(fight), 1u);
}

TEST(MixStates, WhatHeldThemAndWhatFadedThemLeaveNothingBehind)
{
    MixWorld scene;
    if (!scene.Sounds.CanPlay())
        GTEST_SKIP() << "no audio backend";
    const DataAssetHandle muffled = scene.AddMixState(
        "muffled", R"({ "changes": [ { "bus": "Music", "low_pass": 800 } ], "fade_in": 0, "fade_out": 0 })");
    const AssetRef state{ .Type = AssetType::Data, .Path = "asset://mix/muffled.sdata" };
    {
        AudioOperations audio(scene.Entities);
        VerbInvocation held;
        held.Owner.Entity = scene.Entities.CreateEntity();
        ASSERT_EQ(audio.HoldMix(held, { &state }), VerbAdmission::Accepted);
        scene.Frame(0.1);
        ASSERT_FALSE(scene.Mix.Changes().empty());
    }
    scene.Frame(0.1);
    EXPECT_TRUE(scene.Mix.Changes().empty()) << "the lease provider has gone";

    const VoiceId music = scene.Audio.Play(AudioClipKey{ 1 }, std::make_shared<const AudioClip>(scene.MakeClip()),
                                           { .Bus = "Music", .Looping = true });
    {
        MixFader other(scene.Logging, scene.Audio, scene.Definitions);
        other.Update(std::array{ muffled }, 0.1);
        scene.Audio.Tick();
        ASSERT_NEAR(scene.Audio.GetLowPassHz(music), 800.0f, 0.1f);
    }
    scene.Audio.Tick();
    EXPECT_FLOAT_EQ(scene.Audio.GetLowPassHz(music), kUnfilteredHz);
}

TEST(AudioVerbs, AMixIsRefusedWhereNothingCanBeHeard)
{
    MixWorld scene{ SoundTestContent::NoDevice() };
    (void)scene.AddMixState("half", kHalfMusic);
    const AssetRef state{ .Type = AssetType::Data, .Path = "asset://mix/half.sdata" };
    AudioOperations audio(scene.Entities);
    VerbInvocation held;
    held.Owner.Entity = scene.Entities.CreateEntity();
    EXPECT_EQ(audio.HoldMix(held, { &state }), VerbAdmission::Unavailable);
    ForEachDataAssetHeld<MixState>(scene.Entities, [](DataAssetHandle, const std::vector<DataAssetHold>&) {
        ADD_FAILURE() << "a server would never sweep it";
    });
}
