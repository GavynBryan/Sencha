// What a sound's data may say, and what one playing of it draws from that.

#include <assets/data/DataType.h>
#include <audio/SoundDefinition.h>
#include <core/json/JsonParser.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

namespace
{
std::string Refusal(std::string_view json)
{
    SoundDefinition sound;
    std::string error;
    return ReadDataType(*JsonParse(json), sound, error) ? std::string() : error;
}

SoundDefinition Weighted(std::initializer_list<float> weights)
{
    SoundDefinition sound;
    for (const float weight : weights)
        sound.Variations.push_back({ .Clip = "asset://audio/a.wav", .Weight = weight });
    return sound;
}
} // namespace

TEST(SoundDefinition, ItsStartAndEndLoadWithItsClip)
{
    SoundDefinition sound;
    std::string error;
    std::vector<AssetRef> clips;
    ASSERT_TRUE(ReadDataType(*JsonParse(R"({ "variations": [ { "start": "asset://audio/a.wav",
        "clip": "asset://audio/b.wav", "end": "asset://audio/c.wav" } ] })"), sound, error, &clips))
        << error;
    EXPECT_EQ(clips.size(), 3u);
}

TEST(SoundDefinition, AClipAloneIsASound)
{
    SoundDefinition sound;
    std::string error;
    std::vector<AssetRef> clips;
    ASSERT_TRUE(ReadDataType(*JsonParse(R"({ "variations": [ { "clip": "asset://audio/a.wav" } ] })"), sound, error,
                             &clips))
        << error;
    EXPECT_EQ(sound.Bus, "Sfx");
    EXPECT_FALSE(sound.Falloff.has_value()) << "heard the same everywhere";
    ASSERT_EQ(clips.size(), 1u) << "loading the sound loads its clip";
    EXPECT_EQ(clips.front().Type, AssetType::Audio);
}

TEST(SoundDefinition, ItsMixStateLoadsWithIt)
{
    SoundDefinition sound;
    std::string error;
    std::vector<AssetRef> needed;
    ASSERT_TRUE(ReadDataType(*JsonParse(R"({ "variations": [ { "clip": "asset://audio/a.wav" } ],
        "mix_state": "asset://mix/speech.sdata" })"), sound, error, &needed))
        << error;
    const auto state = std::ranges::find(needed, "asset://mix/speech.sdata", &AssetRef::Path);
    ASSERT_NE(state, needed.end());
    EXPECT_EQ(state->Type, AssetType::Data);
}

TEST(SoundDefinition, OneThatCouldNeverPlayIsRefused)
{
    EXPECT_NE(Refusal(R"({ "variations": [] })"), "");
    EXPECT_NE(Refusal(R"({ "variations": [ { "clip": "asset://audio/a.wav", "weight": 0 } ] })"), "");
    EXPECT_NE(Refusal(R"({ "variations": [ { "clip": "asset://audio/a.wav" } ], "falloff": { "inner": 5, "outer": 5 } })"),
              "");
    EXPECT_NE(Refusal(R"({ "variations": [ { "clip": "asset://audio/a.wav" } ], "pitch": 0 })"), "");
    EXPECT_NE(Refusal(R"({ "variations": [ { "clip": "asset://audio/a.wav" } ],
        "pitch_follows": { "query": "", "semitones": 5 } })"), "");
    EXPECT_NE(Refusal(R"({ "variations": [ { "clip": "asset://audio/a.wav" } ],
        "pitch_follows": { "query": "physics.speed", "from": 1, "to": 1, "semitones": 5 } })"), "");
}

TEST(SoundDefinition, TheLowestPitchCountsOneThatFallsWithWhatItFollows)
{
    SoundDefinition sound = Weighted({ 1.0f });
    sound.PitchFollows = SoundPitchFollow{ .Semitones = 12.0f };
    EXPECT_FLOAT_EQ(LowestPitch(sound), 1.0f);
    sound.PitchFollows->Semitones = -12.0f;
    EXPECT_FLOAT_EQ(LowestPitch(sound), 0.5f);
}

TEST(SoundDefinition, AnAnswerIsAShareOfTheWayFromOneEndToTheOther)
{
    const SoundPitchFollow rises{ .From = 800.0f, .To = 6000.0f };
    EXPECT_FLOAT_EQ(rises.ShareAt(0.0f), 0.0f);
    EXPECT_FLOAT_EQ(rises.ShareAt(3400.0f), 0.5f);
    EXPECT_FLOAT_EQ(rises.ShareAt(9000.0f), 1.0f);
    const SoundPitchFollow nearing{ .From = 20.0f, .To = 0.0f };
    EXPECT_FLOAT_EQ(nearing.ShareAt(5.0f), 0.75f) << "it may count down";
    const SoundPitchFollow vast{ .From = -3e38f, .To = 3e38f };
    EXPECT_FLOAT_EQ(vast.ShareAt(3e38f), 1.0f) << "further apart than a float holds";
}

TEST(SoundDefinition, SixteenVariationsAreAllowedAndSeventeenAreNot)
{
    SoundDefinition sound = Weighted({});
    sound.Variations.assign(kMaxSoundVariations, { .Clip = "asset://audio/a.wav" });
    EXPECT_EQ(SoundDefinition::Finish(sound), "");
    sound.Variations.push_back(sound.Variations.front());
    EXPECT_NE(SoundDefinition::Finish(sound), "");
}

TEST(SoundTake, TheSameVariationNeverPlaysTwiceRunning)
{
    const SoundDefinition sound = Weighted({ 1.0f, 1.0f, 1.0f });
    std::uint64_t seed = 7;
    std::size_t previous = DrawSoundTake(sound, seed).Variation;
    for (int i = 0; i < 200; ++i)
    {
        const std::size_t next = DrawSoundTake(sound, seed, previous).Variation;
        ASSERT_NE(next, previous);
        previous = next;
    }
}

TEST(SoundTake, AVariationAloneRepeats)
{
    std::uint64_t seed = 7;
    EXPECT_EQ(DrawSoundTake(Weighted({ 1.0f }), seed, 0).Variation, 0u);
    EXPECT_EQ(DrawSoundTake(Weighted({ 0.0f, 1.0f }), seed, 1).Variation, 1u) << "the other is never picked";
}

TEST(SoundTake, TwiceTheWeightIsPickedTwiceAsOften)
{
    const SoundDefinition sound = Weighted({ 1.0f, 2.0f, 0.0f });
    std::uint64_t seed = 7;
    std::array<int, 3> picked{};
    for (int i = 0; i < 3000; ++i)
        ++picked[DrawSoundTake(sound, seed).Variation];
    EXPECT_NEAR(picked[0], 1000, 100);
    EXPECT_NEAR(picked[1], 2000, 100);
    EXPECT_EQ(picked[2], 0);
}

TEST(SoundDefinition, OneThatStartsAnywhereHasNoStartClip)
{
    EXPECT_TRUE(Refusal(R"({ "variations": [ { "clip": "asset://audio/a.wav" } ], "starts_anywhere": true })").empty());
    EXPECT_FALSE(Refusal(R"({ "variations": [ { "clip": "asset://audio/a.wav", "start": "asset://audio/b.wav" } ],
        "starts_anywhere": true })").empty());
}

TEST(SoundTake, OnlyOneThatStartsAnywhereBeginsPartWayThrough)
{
    SoundDefinition sound = Weighted({ 1.0f });
    std::uint64_t seed = 7;
    EXPECT_EQ(DrawSoundTake(sound, seed).LoopBeginsAt, 0.0f);
    sound.StartsAnywhere = true;
    const float first = DrawSoundTake(sound, seed).LoopBeginsAt;
    const float second = DrawSoundTake(sound, seed).LoopBeginsAt;
    EXPECT_NE(first, second);
    for (const float begins : { first, second })
    {
        EXPECT_GE(begins, 0.0f);
        EXPECT_LT(begins, 1.0f);
    }
}

TEST(SoundTake, GainAndPitchStayInTheirRange)
{
    SoundDefinition sound = Weighted({ 1.0f });
    sound.Gain = 0.5f;
    sound.GainDrop = 0.2f;
    sound.PitchSpreadSemitones = 12.0f;
    std::uint64_t seed = 7;
    std::vector<SoundTake> takes(1000);
    for (SoundTake& take : takes)
        take = DrawSoundTake(sound, seed);
    const auto [quietest, loudest] = std::ranges::minmax(takes, {}, &SoundTake::Gain);
    EXPECT_GE(quietest.Gain, 0.4f);
    EXPECT_LE(loudest.Gain, 0.5f);
    EXPECT_GT(loudest.Gain - quietest.Gain, 0.09f);
    const auto [lowest, highest] = std::ranges::minmax(takes, {}, &SoundTake::Pitch);
    EXPECT_GE(lowest.Pitch, 0.5f);
    EXPECT_LE(highest.Pitch, 2.0f);
    EXPECT_GT(std::log2(highest.Pitch / lowest.Pitch), 1.9f);
}
