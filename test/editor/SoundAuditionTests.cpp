#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "hearing/SoundAudition.h"
#include "project/GameConfiguration.h"
#include "selection/SelectableRef.h"

#include "../runtime/SoundTestContent.h"
#include "../support/AcousticBaking.h"

#include <app/Game.h>
#include <app/GameContexts.h>
#include <audio/AudioSourceComponent.h>
#include <core/config/EngineConfig.h>
#include <spatial/acoustic/ZoneAcoustics.h>
#include <world/registry/Registry.h>

#include <gtest/gtest.h>

#include <array>
#include <vector>

using namespace WalledRooms;

namespace
{
constexpr std::string_view kAcrossTheHouse = R"(, "falloff": { "inner": 1, "outer": 60 })";
constexpr Vec3d kInWest(3.0f, 1.6f, 1.0f);
constexpr Vec3d kInEast(9.0f, 1.6f, 1.0f);

class SoundAuditionTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        if (!Audition.CanPlay())
            GTEST_SKIP() << "no audio backend";
    }

    SoundTestContent Content;
    SoundAudition Audition{ Content.Logging, SoundTestContent::Bus("Sfx", 8), Content.Clips, Content.Definitions };
    DataAssetHandle Hum = Content.AddTone("hum", kAcrossTheHouse);
};
} // namespace

TEST_F(SoundAuditionTest, PlaysWhatIsGivenInsteadOfWhatPlayedUntilStopped)
{
    const Transform3f ears = SoundWorld::At(kInWest);
    const AuditionedSound hum{ .Sound = Hum, .Looping = true, .Position = kInWest };
    EXPECT_FALSE(Audition.IsPlaying());
    EXPECT_EQ(Audition.Play(std::array{ hum, hum }, nullptr, ears), 2u);
    const std::vector<VoiceId> before(Audition.StartedVoices().begin(), Audition.StartedVoices().end());
    Audition.Update(nullptr, ears, 1.0);
    EXPECT_TRUE(Audition.IsPlaying());

    EXPECT_EQ(Audition.Play(std::array{ hum }, nullptr, ears), 1u);
    for (const VoiceId voice : before)
        EXPECT_FALSE(Audition.Mixer().IsPlaying(voice));
    EXPECT_TRUE(Audition.IsPlaying());
    Audition.Stop();
    EXPECT_FALSE(Audition.IsPlaying());
}

TEST_F(SoundAuditionTest, WallsMuffleItAsTheyWouldInTheGameAndOnlyWhenThereAreAny)
{
    World acoustics;
    acoustics.AddResource<AcousticZones>().Put(
        ZoneId{ 1 }, { .Zone = Bake(TwoRooms(std::array{ kDoor })).Zone, .SurfaceTags = {}, .Ways = {}, .Joins = {} }, {});
    const Transform3f ears = SoundWorld::At(kInWest);
    const std::array hum{ AuditionedSound{ .Sound = Hum, .Looping = true, .Position = kInEast } };
    ASSERT_EQ(Audition.Play(hum, nullptr, ears), 1u);
    EXPECT_FLOAT_EQ(Audition.Mixer().GetLowPassHz(Audition.StartedVoices().front()), kUnfilteredHz);
    ASSERT_EQ(Audition.Play(hum, &acoustics, ears), 1u);
    EXPECT_LT(Audition.Mixer().GetLowPassHz(Audition.StartedVoices().front()), 8000.0f);
    Audition.Update(&acoustics, SoundWorld::At(kInEast + Vec3d(0.5f, 0.0f, 0.0f)), 2.0);
    EXPECT_FLOAT_EQ(Audition.Mixer().GetLowPassHz(Audition.StartedVoices().front()), kUnfilteredHz) << "the camera flew round";
}

TEST_F(SoundAuditionTest, OneThatCannotPlayIsCountedOut)
{
    const DataAssetHandle elsewhere = Content.AddTone("elsewhere", R"(, "bus": "Nowhere")");
    const std::array sounds{ AuditionedSound{ .Sound = Hum, .Looping = true, .Position = kInWest },
                             AuditionedSound{ .Sound = elsewhere, .Looping = true, .Position = kInWest } };
    EXPECT_EQ(Audition.Play(sounds, nullptr, SoundWorld::At(kInWest)), 1u);
}

TEST(SoundsOfSelection, AreThoseOfItsAudioSourcesWhereTheyStand)
{
    RegisterDocumentSerializers();
    SoundTestContent content;
    const DataAssetHandle hum = content.AddTone("hum");
    EditorDocument level(content.Logging);
    World& world = level.GetScene().GetRegistry().Components;
    AssetStoreTable stores;
    stores.Add(AssetType::Data, AssetArity::Single, content.Definitions);
    world.SetResource<AssetStoreTable>(std::move(stores));
    const EntityId generator = level.GetScene().CreateEntity(kInEast);
    const EntityId silent = level.GetScene().CreateEntity(kInWest);
    const EntityId bare = level.GetScene().CreateEntity(kInWest);
    world.AddComponent<AudioSourceComponent>(generator, { .Sound = hum, .Gain = 0.5f, .Looping = true });
    world.AddComponent<AudioSourceComponent>(silent, {});
    const std::array selected{ SelectableRef::EntitySelection(level.GetRegistry().Id, generator),
                               SelectableRef::EntitySelection(level.GetRegistry().Id, silent),
                               SelectableRef::EntitySelection(level.GetRegistry().Id, bare) };
    const std::vector<AuditionedSound> sounds = SoundsOf(level, selected);
    ASSERT_EQ(sounds.size(), 1u);
    EXPECT_EQ(sounds[0].Sound, hum);
    EXPECT_EQ(sounds[0].Gain, 0.5f);
    EXPECT_TRUE(sounds[0].Looping);
    EXPECT_EQ(sounds[0].Position, kInEast);
}

TEST(GameConfigurationOf, IsWhatTheGameAsksFor)
{
    struct TwoBuses final : Game
    {
        void OnConfigure(GameConfigureContext& context) override
        {
            context.Config.Audio.Buses = { { .Name = "Sfx" }, { .Name = "Music", .MaxVoices = 2 } };
        }
    } game;
    ASSERT_EQ(GameConfigurationOf(&game).Audio.Buses.size(), 2u);
    EXPECT_EQ(GameConfigurationOf(&game).Audio.Buses[1].Name, "Music");
    EXPECT_TRUE(GameConfigurationOf(nullptr).Audio.Buses.empty());
}
