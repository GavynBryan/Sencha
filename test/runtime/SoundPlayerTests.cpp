// A sound plays as its definition says, and stays where it belongs as it and the listener move.

#include "SoundTestContent.h"

#include <attributes/AttributeQueries.h>
#include <attributes/AttributeRegistry.h>
#include <attributes/AttributeSet.h>
#include <audio/AudioVerbs.h>
#include <authored/AuthoredApi.h>
#include <authored/AuthoredQueryDispatcher.h>
#include <time/ActorTime.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <thread>
#include <vector>

namespace
{
constexpr std::string_view kNearby = R"(, "falloff": { "inner": 1, "outer": 10 })";

class SoundPlaying : public ::testing::Test
{
protected:
    void SetUp() override
    {
        if (!Sounds.CanPlay())
            GTEST_SKIP() << "no audio backend";
        Scene.Frame();
    }

    // Answers nothing until a test declares and binds something.
    AuthoredQueryRegistry Declared;
    AuthoredQueryDispatcher Queries{ Declared };
    SoundWorld Scene{ SoundTestContent::Bus("Sfx", 8), &Queries };
    SoundPlayer& Sounds = Scene.Sounds;
    World& Entities = Scene.Entities;
};
} // namespace

TEST_F(SoundPlaying, OneThatDoesNotFadeIsHeardWithNoPlace)
{
    const VoiceId voice = Sounds.Play(Entities, Scene.AddTone("menu"));
    ASSERT_TRUE(voice.IsValid());
    EXPECT_TRUE(Sounds.IsInReach(voice));
    Sounds.Update(Entities, nullptr, 0.0, 0.0);
    EXPECT_TRUE(Sounds.IsInReach(voice)) << "nor does it need a listener";
}

TEST_F(SoundPlaying, OneThatFadesAndHasNoPlaceIsRefused)
{
    EXPECT_FALSE(Sounds.Play(Entities, Scene.AddTone("drip", kNearby)).IsValid());
    EXPECT_FALSE(Sounds.Play(Entities, "asset://sounds/missing.sdata").IsValid()) << "and so is one that is not loaded";
}

TEST_F(SoundPlaying, WalkingAwayPutsItOutOfReachAndComingBackBringsItBack)
{
    const VoiceId voice = Sounds.Play(Entities, Scene.AddTone("drip", kNearby),
                                      { .Looping = true, .Point = Vec3d(100.0f, 0.0f, 0.0f) });
    ASSERT_TRUE(voice.IsValid()) << "too far away to hear is not a refusal";
    EXPECT_FALSE(Sounds.IsInReach(voice));
    Scene.Frame(Vec3d(95.0f, 0.0f, 0.0f));
    EXPECT_TRUE(Sounds.IsInReach(voice));
    EXPECT_TRUE(Scene.Audio.IsHeard(voice));
    Scene.Frame();
    EXPECT_FALSE(Sounds.IsInReach(voice));
    EXPECT_FALSE(Scene.Audio.IsHeard(voice));
    EXPECT_TRUE(Sounds.IsPlaying(voice)) << "it goes on unheard";
}

TEST_F(SoundPlaying, WithNoViewThisFrameTheLastListenerStands)
{
    const VoiceId voice =
        Sounds.Play(Entities, Scene.AddTone("drip", kNearby), { .Looping = true, .Point = Vec3d::Zero() });
    ASSERT_TRUE(Sounds.IsInReach(voice));
    Sounds.Update(Entities, nullptr, 0.0, 0.0);
    EXPECT_TRUE(Sounds.IsInReach(voice)) << "a minimised window is not a silent one";
}

TEST(SoundPlayer, BeforeTheFirstViewOneThatFadesIsSilent)
{
    SoundWorld scene;
    if (!scene.Sounds.CanPlay())
        GTEST_SKIP() << "no audio backend";
    const VoiceId voice =
        scene.Sounds.Play(scene.Entities, scene.AddTone("drip", kNearby), { .Looping = true, .Point = Vec3d::Zero() });
    ASSERT_TRUE(voice.IsValid());
    EXPECT_FALSE(scene.Sounds.IsInReach(voice));
    scene.Frame();
    EXPECT_TRUE(scene.Sounds.IsInReach(voice));
}

TEST_F(SoundPlaying, ItFollowsItsTargetAndStaysWhereTheTargetDied)
{
    const EntityId target = Scene.Stand(Vec3d(100.0f, 0.0f, 0.0f));
    const VoiceId voice =
        Sounds.Play(Entities, Scene.AddTone("engine", kNearby), { .Looping = true, .Target = target });
    ASSERT_TRUE(voice.IsValid());
    EXPECT_FALSE(Sounds.IsInReach(voice));

    Entities.TryGet<WorldTransform>(target)->Value.Position = Vec3d(2.0f, 0.0f, 0.0f);
    Scene.Frame();
    EXPECT_TRUE(Sounds.IsInReach(voice));

    Entities.DestroyEntity(target);
    Scene.Frame();
    EXPECT_TRUE(Sounds.IsInReach(voice));
    Scene.Frame(Vec3d(50.0f, 0.0f, 0.0f));
    EXPECT_FALSE(Sounds.IsInReach(voice)) << "it still has the place its target left";
}

TEST_F(SoundPlaying, AskedForAgainTooSoonItDoesNotPlay)
{
    const DataAssetHandle step = Scene.AddTone("step", R"(, "shortest_gap": 0.1)");
    EXPECT_TRUE(Sounds.Play(Entities, step).IsValid());
    EXPECT_FALSE(Sounds.Play(Entities, step).IsValid());
    EXPECT_TRUE(Sounds.Play(Entities, Scene.AddTone("other")).IsValid()) << "only that sound waits";
    Scene.Frame({}, 0.05);
    EXPECT_FALSE(Sounds.Play(Entities, step).IsValid());
    Scene.Frame({}, 0.06);
    EXPECT_TRUE(Sounds.Play(Entities, step).IsValid());
}

TEST_F(SoundPlaying, OneMoreThanItAllowsReplacesTheOldest)
{
    const DataAssetHandle shot = Scene.AddTone("shot", R"(, "most_at_once": 2)");
    const std::array<VoiceId, 3> voices{ Sounds.Play(Entities, shot), Sounds.Play(Entities, shot),
                                         Sounds.Play(Entities, shot) };
    EXPECT_FALSE(Sounds.IsPlaying(voices[0]));
    EXPECT_TRUE(Sounds.IsPlaying(voices[1]));
    EXPECT_TRUE(Sounds.IsPlaying(voices[2]));
}

TEST_F(SoundPlaying, OneThatCannotStartEndsNothing)
{
    const DataAssetHandle shot = Scene.AddTone("shot", R"(, "most_at_once": 1)");
    const VoiceId first = Sounds.Play(Entities, shot);
    ASSERT_TRUE(Scene.Definitions.ReloadInPlace("asset://sounds/shot.sdata", kSoundDefinitionType,
                                                SoundTestContent::Compile(R"({ "variations":
        [ { "clip": "asset://audio/shot.wav" } ], "most_at_once": 1, "bus": "Nowhere" })")));
    EXPECT_FALSE(Sounds.Play(Entities, shot).IsValid());
    EXPECT_TRUE(Sounds.IsPlaying(first));
}

TEST_F(SoundPlaying, OneThatHasEndedTakesNoPlace)
{
    const DataAssetHandle shot = Scene.AddTone("shot", R"(, "most_at_once": 2)");
    const VoiceId first = Sounds.Play(Entities, shot);
    Scene.Audio.Stop(Sounds.Play(Entities, shot));
    EXPECT_TRUE(Sounds.Play(Entities, shot).IsValid());
    EXPECT_TRUE(Sounds.IsPlaying(first));
}

TEST_F(SoundPlaying, OneOutOfReachGivesWayFirstAndNeverTakesTheirPlace)
{
    const DataAssetHandle shot =
        Scene.AddTone("shot", R"(, "most_at_once": 2, "falloff": { "inner": 1, "outer": 10 })");
    const SoundStart near{ .Point = Vec3d(2.0f, 0.0f, 0.0f) };
    const SoundStart far{ .Point = Vec3d(500.0f, 0.0f, 0.0f) };
    const VoiceId oldest = Sounds.Play(Entities, shot, near);
    const VoiceId distant = Sounds.Play(Entities, shot, far);
    const VoiceId latest = Sounds.Play(Entities, shot, near);
    EXPECT_TRUE(Sounds.IsPlaying(oldest));
    EXPECT_FALSE(Sounds.IsPlaying(distant));
    EXPECT_TRUE(Sounds.IsPlaying(latest));
    EXPECT_FALSE(Sounds.Play(Entities, shot, far).IsValid());
}

TEST(SoundPlayer, StopsWhatItPlaysWhenItGoes)
{
    SoundWorld scene;
    if (!scene.Sounds.CanPlay())
        GTEST_SKIP() << "no audio backend";
    VoiceId voice;
    {
        SoundPlayer passing(scene.Logging, scene.Audio, scene.Clips, scene.Definitions, nullptr);
        voice = passing.Play(scene.Entities, scene.AddTone("hum"), { .Looping = true });
        ASSERT_TRUE(scene.Audio.IsPlaying(voice));
    }
    EXPECT_FALSE(scene.Audio.IsPlaying(voice));
}

TEST_F(SoundPlaying, ALoopIsNeverReplacedByItsOwnSound)
{
    const DataAssetHandle hum = Scene.AddTone("hum", R"(, "most_at_once": 1)");
    const VoiceId loop = Sounds.Play(Entities, hum, { .Looping = true });
    EXPECT_FALSE(Sounds.Play(Entities, hum).IsValid());
    EXPECT_TRUE(Sounds.IsPlaying(loop));
    Sounds.Stop(loop);
    EXPECT_TRUE(Sounds.Play(Entities, hum).IsValid()) << "stopping one makes room at once";
}

TEST_F(SoundPlaying, AFalloffChangedWhileItPlaysIsHeard)
{
    const VoiceId voice = Sounds.Play(Entities, Scene.AddTone("drip", kNearby),
                                      { .Looping = true, .Point = Vec3d(50.0f, 0.0f, 0.0f) });
    ASSERT_FALSE(Sounds.IsInReach(voice));
    ASSERT_TRUE(Scene.Definitions.ReloadInPlace(
        "asset://sounds/drip.sdata", kSoundDefinitionType,
        SoundTestContent::Compile(
            R"({ "variations": [ { "clip": "asset://audio/drip.wav" } ], "falloff": { "inner": 1, "outer": 100 } })")));
    Scene.Frame();
    EXPECT_TRUE(Sounds.IsInReach(voice));
}

TEST_F(SoundPlaying, LongestSecondsIsTheLongestVariationAtItsLowestPitch)
{
    (void)Scene.Clips.Register("asset://audio/short.wav", SoundTestContent::MakeClip(11025));
    (void)Scene.Clips.Register("asset://audio/long.wav", SoundTestContent::MakeClip(44100));
    const DataAssetHandle sound = Scene.Add("asset://sounds/both.sdata", R"({ "variations": [
        { "clip": "asset://audio/short.wav" }, { "clip": "asset://audio/long.wav" } ], "pitch": 2, "pitch_spread": 12 })");
    EXPECT_FLOAT_EQ(Sounds.LongestSeconds(sound), 2.0f) << "as recorded, when its pitch falls an octave";
    EXPECT_FLOAT_EQ(Sounds.LongestSeconds(DataAssetHandle{}), 0.0f);
}

TEST_F(SoundPlaying, LongestSecondsCountsItsStartAndEnd)
{
    EXPECT_FLOAT_EQ(Sounds.LongestSeconds(Scene.AddRifle()), 2.6f);
}

TEST_F(SoundPlaying, ALoopLetGoPlaysItsEndAndIsThenAsReplaceableAsAnyOther)
{
    const DataAssetHandle rifle = Scene.AddRifle(R"(, "most_at_once": 1)");
    const VoiceId burst = Sounds.Play(Entities, rifle, { .Looping = true });
    ASSERT_TRUE(burst.IsValid());
    Sounds.LetGo(burst);
    Scene.Frame();
    EXPECT_TRUE(Sounds.IsPlaying(burst)) << "its end is still to come";
    EXPECT_TRUE(Sounds.Play(Entities, rifle, { .Looping = true }).IsValid());
    EXPECT_FALSE(Sounds.IsPlaying(burst)) << "firing again cuts the old end short";
}

TEST_F(SoundPlaying, ALoopLetGoIsOverOnceItsEndIs)
{
    const VoiceId burst = Sounds.Play(Entities, Scene.AddRifle("", 0.1f), { .Looping = true });
    ASSERT_TRUE(burst.IsValid());
    Sounds.LetGo(burst);
    EXPECT_TRUE(Scene.WaitUntilOver(burst));
}

TEST_F(SoundPlaying, ALoopWithNoEndMakesRoomAsSoonAsItIsLetGo)
{
    const VoiceId hum = Sounds.Play(Entities, Scene.AddTone("hum"), { .Looping = true });
    ASSERT_TRUE(Sounds.IsPlaying(hum));
    Sounds.LetGo(hum);
    EXPECT_FALSE(Sounds.IsPlaying(hum));
}

TEST_F(SoundPlaying, OneWhoseClipsDoNotMatchOrAreMissingIsRefused)
{
    AudioClip faster = SoundTestContent::MakeClip();
    faster.SampleRate = 48000;
    (void)Scene.Clips.Register("asset://audio/faster.wav", std::move(faster));
    (void)Scene.AddTone("tone");
    EXPECT_FALSE(Sounds.Play(Entities, Scene.Add("asset://sounds/mixed.sdata", R"({ "variations": [ {
        "clip": "asset://audio/tone.wav", "end": "asset://audio/faster.wav" } ] })")).IsValid());
    EXPECT_FALSE(Sounds.Play(Entities, Scene.Add("asset://sounds/half.sdata", R"({ "variations": [ {
        "clip": "asset://audio/tone.wav", "start": "asset://audio/missing.wav" } ] })")).IsValid());
}

TEST_F(SoundPlaying, OnlyOneOnActorTimeSlowsWithItsTarget)
{
    Entities.RegisterComponent<ActorTime>();
    const EntityId stopped = Scene.Stand(Vec3d::Zero());
    Entities.AddComponent(stopped, ActorTime{ .ScaleQ16 = 0 });
    (void)Scene.Clips.Register("asset://audio/blip.wav", SoundTestContent::MakeClip(200));
    constexpr std::string_view kBlip = R"({{ "variations": [ {{ "clip": "asset://audio/blip.wav" }} ], "actor_time": {} }})";
    const VoiceId theirs = Sounds.Play(
        Entities, Scene.Add("asset://sounds/theirs.sdata", std::format(kBlip, true)), { .Target = stopped });
    const VoiceId worlds = Sounds.Play(
        Entities, Scene.Add("asset://sounds/worlds.sdata", std::format(kBlip, false)), { .Target = stopped });
    EXPECT_TRUE(Scene.WaitUntilOver(worlds));
    EXPECT_TRUE(Sounds.IsPlaying(theirs)) << "its time stands still";
    Entities.DestroyEntity(stopped);
    EXPECT_TRUE(Scene.WaitUntilOver(theirs)) << "gone, it no longer holds the sound still";
}

TEST_F(SoundPlaying, AtHalfSpeedItTakesTwiceAsLong)
{
    Entities.RegisterComponent<ActorTime>();
    const EntityId actor = Scene.Stand(Vec3d::Zero());
    Entities.AddComponent(actor, ActorTime{});
    const auto play = [&](std::string_view name, float seconds, std::string_view more) {
        const std::string clip = std::format("asset://audio/{}.wav", name);
        (void)Scene.Clips.Register(clip, SoundTestContent::MakeClip(static_cast<std::uint32_t>(seconds * 22050.0f)));
        return Sounds.Play(Entities, Scene.Add(std::format("asset://sounds/{}.sdata", name),
                                               std::format(R"({{ "variations": [ {{ "clip": "{}" }} ]{} }})", clip, more)),
                           { .Target = actor });
    };
    const VoiceId slowed = play("slowed", 0.5f, R"(, "actor_time": true)");
    const VoiceId shorter = play("shorter", 0.6f, "");
    const VoiceId longer = play("longer", 1.6f, "");
    Entities.TryGet<ActorTime>(actor)->ScaleQ16 = kActorTimeOne / 2;
    ASSERT_TRUE(Scene.WaitUntilOver(shorter));
    EXPECT_TRUE(Sounds.IsPlaying(slowed));
    ASSERT_TRUE(Scene.WaitUntilOver(slowed));
    EXPECT_TRUE(Sounds.IsPlaying(longer));
}

// Three octaves up at the most, so that a second is over in an eighth of one.
class SoundPitchFollowing : public SoundPlaying
{
protected:
    static constexpr std::string_view kFollows = R"(, "pitch_follows": {
        "query": "attribute.fraction", "arguments": { "attribute": "Heat" }, "semitones": 36 })";

    void SetUp() override
    {
        SoundPlaying::SetUp();
        AttributeRegistry& attributes = Entities.AddResource<AttributeRegistry>();
        Heat = attributes.RegisterAttribute("Heat");
        Most = attributes.RegisterAttribute("MaxHeat");
        ASSERT_TRUE(attributes.SetBounds(Heat, { .Lower = {}, .Upper = Most }));
        Entities.RegisterComponent<AttributeSet>();
        AuthoredQueryRegistrationScope scope(Declared, "engine");
        DeclareAuthoredApi<AttributeQueries>(nullptr, &scope);
        ASSERT_TRUE(scope.Commit());
        Bound = BindAuthoredApi(nullptr, &Queries, Answers);
    }

    EntityId StandAtHeat(float degrees)
    {
        const EntityId thing = Scene.Stand(Vec3d::Zero());
        AttributeSet held;
        held.Add(Heat, degrees);
        held.Add(Most, 10.0f);
        Entities.AddComponent(thing, held);
        return thing;
    }

    // The tone of this name, from now on with what kFollows says.
    void Reload(std::string_view name)
    {
        ASSERT_TRUE(Scene.Definitions.ReloadInPlace(
            std::format("asset://sounds/{}.sdata", name), kSoundDefinitionType,
            SoundTestContent::Compile(std::format(R"({{ "variations": [ {{ "clip": "asset://audio/{}.wav" }} ]{} }})", name,
                                                  kFollows))));
    }

    void Warm(EntityId thing) { *Entities.TryGet<AttributeSet>(thing)->CurrentPtr(Heat) = 10.0f; }

    AttributeQueries Answers{ Entities };
    AuthoredApiBindings Bound;
    AttributeId Heat;
    AttributeId Most;
};

TEST_F(SoundPitchFollowing, OnePlayedOnceStartsAsHighAsWhatItComesFromOrIsOf)
{
    const DataAssetHandle tone = Scene.AddTone("struck", kFollows);
    const EntityId warms = StandAtHeat(0.0f);
    const VoiceId withNone = Sounds.Play(Entities, tone, { .Target = Scene.Stand(Vec3d::Zero()) });
    const VoiceId warmedLater = Sounds.Play(Entities, tone, { .Target = warms });
    const VoiceId hot = Sounds.Play(Entities, tone, { .Target = StandAtHeat(10.0f) });
    const VoiceId ofHot = Sounds.Play(Entities, tone, { .Point = Vec3d::Zero(), .Of = StandAtHeat(10.0f) });
    Warm(warms);
    EXPECT_TRUE(Scene.WaitUntilOver(hot));
    EXPECT_TRUE(Scene.WaitUntilOver(ofHot));
    EXPECT_TRUE(Sounds.IsPlaying(warmedLater)) << "it keeps the pitch it began at";
    EXPECT_TRUE(Sounds.IsPlaying(withNone)) << "it has no heat to follow";
}

TEST_F(SoundPitchFollowing, ItIsAllTheWayThereAtTheEndOfTheAnswersItNames)
{
    const DataAssetHandle tone = Scene.AddTone("revs", R"(, "pitch_follows": { "query": "attribute.value",
        "arguments": { "attribute": "Heat" }, "from": 2, "to": 6, "semitones": 36 })");
    const VoiceId below = Sounds.Play(Entities, tone, { .Target = StandAtHeat(2.0f) });
    const VoiceId past = Sounds.Play(Entities, tone, { .Target = StandAtHeat(9.0f) });
    const VoiceId there = Sounds.Play(Entities, tone, { .Target = StandAtHeat(6.0f) });
    EXPECT_TRUE(Scene.WaitUntilOver(there));
    EXPECT_TRUE(Scene.WaitUntilOver(past));
    EXPECT_TRUE(Sounds.IsPlaying(below));
}

TEST_F(SoundPitchFollowing, WhatCannotBeAskedLeavesThePitchAlone)
{
    const EntityId hot = StandAtHeat(10.0f);
    const auto play = [&](std::string_view name, std::string_view question) {
        return Sounds.Play(Entities, Scene.AddTone(name, std::format(R"(, "pitch_follows": {{ {}, "semitones": 36 }})", question)),
                           { .Target = hot });
    };
    const VoiceId follows = play("follows", R"("query": "attribute.fraction", "arguments": { "attribute": "Heat" })");
    const VoiceId misspelt = play("misspelt", R"("query": "attribute.fraction", "arguments": { "attribute": "Heta" })");
    const VoiceId undeclared = play("undeclared", R"("query": "attribute.share", "arguments": { "attribute": "Heat" })");
    const VoiceId unnamed = play("unnamed", R"("query": "attribute.fraction")");
    ASSERT_TRUE(Scene.WaitUntilOver(follows));
    for (const VoiceId voice : { misspelt, undeclared, unnamed })
        EXPECT_TRUE(Sounds.IsPlaying(voice));
}

TEST_F(SoundPitchFollowing, ASoundReloadedAsksWhatItNowNames)
{
    const DataAssetHandle tone = Scene.AddTone("reloaded", R"(, "pitch_follows": { "query": "attribute.fraction",
        "arguments": { "attribute": "MaxHeat" }, "semitones": 36 })");
    const EntityId hot = StandAtHeat(10.0f);
    const VoiceId before = Sounds.Play(Entities, tone, { .Target = hot });
    Reload("reloaded");
    const VoiceId after = Sounds.Play(Entities, tone, { .Target = hot });
    ASSERT_TRUE(Scene.WaitUntilOver(after));
    EXPECT_TRUE(Sounds.IsPlaying(before)) << "nothing bounds MaxHeat";
}

TEST_F(SoundPitchFollowing, OnePlayedOnceKeepsItsPitchThroughAReload)
{
    const DataAssetHandle tone = Scene.AddTone("higher", R"(, "pitch_follows": { "query": "attribute.fraction",
        "arguments": { "attribute": "Heat" }, "semitones": 1 })");
    const EntityId hot = StandAtHeat(10.0f);
    const VoiceId before = Sounds.Play(Entities, tone, { .Target = hot });
    Reload("higher");
    const VoiceId after = Sounds.Play(Entities, tone, { .Target = hot });
    ASSERT_TRUE(Scene.WaitUntilOver(after));
    EXPECT_TRUE(Sounds.IsPlaying(before));
}

// Says ten, and how often it was asked.
struct CountedRevs
{
    mutable int TimesAsked = 0;
};

AuthoredQueryStatus AnswerRevs(const CountedRevs& revs, std::span<const AuthoredValue>, AuthoredValue& result)
{
    ++revs.TimesAsked;
    result = AuthoredValue::Float(10.0);
    return AuthoredQueryStatus::Value;
}

TEST_F(SoundPlaying, AQueryDeclaredLaterIsAskedFromThenOnAndOnlyWithinReach)
{
    const DataAssetHandle tone = Scene.AddTone("late", R"(, "falloff": { "inner": 1, "outer": 10 },
        "pitch_follows": { "query": "test.revs", "to": 10, "semitones": 36 })");
    const VoiceId before = Sounds.Play(Entities, tone, { .Point = Vec3d::Zero() });

    AuthoredQueryRegistrationScope scope(Declared, "test");
    AuthoredQueryDefinition revs;
    revs.Name = "test.revs";
    revs.Result = MakeDataField(DataFieldKind::Float, "result", "Result");
    ASSERT_TRUE(scope.Declare(std::move(revs)));
    ASSERT_TRUE(scope.Commit());
    const CountedRevs counted;
    const AuthoredQueryBindingToken bound = Queries.Bind<&AnswerRevs>(Declared.Find("test.revs"), counted);

    const VoiceId after = Sounds.Play(Entities, tone, { .Point = Vec3d::Zero() });
    EXPECT_TRUE(Scene.WaitUntilOver(after));
    EXPECT_TRUE(Sounds.IsPlaying(before));

    (void)Sounds.Play(Entities, tone, { .Looping = true, .Point = Vec3d(100.0f, 0.0f, 0.0f) });
    Scene.Frame();
    const int askedFarOff = counted.TimesAsked;
    Scene.Frame();
    EXPECT_EQ(counted.TimesAsked, askedFarOff) << "nobody hears it";
    Scene.Frame(Vec3d(95.0f, 0.0f, 0.0f));
    Scene.Frame(Vec3d(95.0f, 0.0f, 0.0f));
    EXPECT_GT(counted.TimesAsked, askedFarOff);
}

TEST_F(SoundPitchFollowing, ALoopFollowsWhileItIsHeldAndItsEndKeepsWhereItGotTo)
{
    const DataAssetHandle rifle = Scene.AddRifle(kFollows, 1.0f);
    const EntityId warms = StandAtHeat(0.0f);
    const VoiceId warmed = Sounds.Play(Entities, rifle, { .Looping = true, .Target = warms });
    const VoiceId cold = Sounds.Play(Entities, rifle, { .Looping = true, .Target = StandAtHeat(0.0f) });
    Warm(warms);
    Scene.Frame(Vec3d::Zero(), 1.0);
    Sounds.LetGo(warmed);
    Sounds.LetGo(cold);
    EXPECT_TRUE(Scene.WaitUntilOver(warmed));
    EXPECT_TRUE(Sounds.IsPlaying(cold));
}

TEST(AudioVerbs, LettingGoOfALoopPlaysItsEndAndThenMakesRoom)
{
    const auto letGo = [](bool holderDies) {
        SoundWorld scene{ SoundTestContent::Bus("Sfx", 1) };
        scene.Publish(scene.Entities);
        (void)scene.AddRifle("", 0.5f);
        (void)scene.AddTone("other");
        const AssetRef rifle{ .Type = AssetType::Data, .Path = "asset://sounds/rifle.sdata" };
        const AssetRef other{ .Type = AssetType::Data, .Path = "asset://sounds/other.sdata" };
        AudioOperations audio(scene.Entities);
        const EntityId holder = scene.Entities.CreateEntity();
        VerbInvocation held;
        held.Owner.Entity = holder;
        EXPECT_EQ(audio.Loop(held, { &rifle }), VerbAdmission::Accepted);
        if (holderDies)
            scene.Entities.DestroyEntity(holder);
        EXPECT_EQ(audio.EndLoop(held), VerbAdmission::Accepted);
        EXPECT_EQ(audio.Play({ &other }), VerbAdmission::Refused) << "the end holds the bus's one place";
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (audio.Play({ &other }) != VerbAdmission::Accepted)
        {
            ASSERT_LT(std::chrono::steady_clock::now(), deadline) << "it never came to its end";
            scene.Frame();
            std::this_thread::yield();
        }
    };
    if (!SoundWorld().Sounds.CanPlay())
        GTEST_SKIP() << "no audio backend";
    letGo(false);
    letGo(true);
}

TEST(AudioVerbs, ALoopTakenAgainTakesThePlaceOfTheOneBefore)
{
    SoundWorld scene{ SoundTestContent::Bus("Sfx", 2) };
    if (!scene.Sounds.CanPlay())
        GTEST_SKIP() << "no audio backend";
    scene.Publish(scene.Entities);
    for (const char* name : { "rain", "storm", "other" })
        (void)scene.AddTone(name);
    const AssetRef rain{ .Type = AssetType::Data, .Path = "asset://sounds/rain.sdata" };
    const AssetRef storm{ .Type = AssetType::Data, .Path = "asset://sounds/storm.sdata" };
    const AssetRef other{ .Type = AssetType::Data, .Path = "asset://sounds/other.sdata" };
    AudioOperations audio(scene.Entities);
    VerbInvocation held;
    held.Owner.Entity = scene.Entities.CreateEntity();
    EXPECT_EQ(audio.Loop(held, { &rain }), VerbAdmission::Accepted);
    EXPECT_EQ(audio.Loop(held, { &storm }), VerbAdmission::Accepted);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (audio.Play({ &other }) != VerbAdmission::Accepted)
    {
        ASSERT_LT(std::chrono::steady_clock::now(), deadline) << "both loops still hold the bus's two places";
        scene.Frame();
        std::this_thread::yield();
    }
}

TEST(SoundPlayer, WithNoDeviceNothingPlaysAndLengthsAreStillKnown)
{
    SoundTestContent content(SoundTestContent::NoDevice());
    const World world;
    const DataAssetHandle line = content.AddTone("line");
    EXPECT_FALSE(content.Sounds.CanPlay());
    EXPECT_FALSE(content.Sounds.Play(world, line).IsValid());
    EXPECT_FLOAT_EQ(content.Sounds.LongestSeconds(line), 1.0f);
}
