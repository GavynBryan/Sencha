#include "PublishedHall.h"
#include "WorkspaceFixture.h"
#include "workspace/LevelHearing.h"

#include "../runtime/SoundTestContent.h"
#include "../support/AcousticBaking.h"

#include <audio/AudioSourceComponent.h>
#include <perception/HearingSensor.h>
#include <spatial/acoustic/AcousticZoneFile.h>
#include <world/registry/Registry.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <string>
#include <string_view>
#include <thread>

using namespace WalledRooms;

namespace
{
constexpr std::string_view kAcrossTheHouse = R"(, "falloff": { "inner": 1, "outer": 60 })";
constexpr Vec3d kInWest(3.0f, 1.6f, 1.0f);
constexpr Vec3d kInEast(9.0f, 1.6f, 1.0f);
constexpr Vec3d kBesideTheSound(9.5f, 1.6f, 1.0f);

// Constructed before the workspace, whose level holds these sounds until it is gone.
struct SoundsAndHall
{
    SoundTestContent Content;
    PublishedHall Hall;
    NoticeQueue Notices;
};

// Two rooms with a doorway, a sound in the east one, and the camera in the west one.
class LevelHearingTest : protected SoundsAndHall, public WorkspaceTest
{
protected:
    void SetUp() override
    {
        if (!Content.Sounds.CanPlay())
            GTEST_SKIP() << "no audio backend";
        WorkspaceTest::SetUp();
        Hall.PublishAcoustics(EncodeAcousticZoneFile({ .Zone = Bake(TwoRooms(std::array{ kDoor })).Zone }));
        AssetStoreTable stores;
        stores.Add(AssetType::Data, AssetArity::Single, Content.Definitions);
        Scene().GetRegistry().Components.SetResource<AssetStoreTable>(std::move(stores));
        Camera().Position = kInWest;
        SelectEntity(Place(Content.AddTone("hum", kAcrossTheHouse), true));
    }

    [[nodiscard]] EntityId Place(DataAssetHandle sound, bool looping)
    {
        const EntityId placed = Scene().CreateEntity(kInEast);
        Scene().GetRegistry().Components.AddComponent<AudioSourceComponent>(placed, { .Sound = sound, .Looping = looping });
        return placed;
    }

    [[nodiscard]] EditorCamera& Camera()
    {
        return Workspace.Layout.Find(Workspace.Layout.FindFacing(ViewportOrientation::Perspective)->Id)->Camera;
    }

    void Frame(double seconds = 1.0 / 60.0)
    {
        Hearing.Update(Hearing.NeedsAcoustics() ? Published : std::nullopt, Serial, seconds);
    }

    void FinishReading()
    {
        Content.Tasks.PumpWork();
        Content.Tasks.DrainCompletions();
    }

    [[nodiscard]] float LowPassHz() const
    {
        return Hearing.Audition()->Mixer().GetLowPassHz(Hearing.Audition()->StartedVoices().front());
    }

    std::optional<CookSession::Publication> Published = Hall.Published();
    std::uint64_t Serial = 1;
    LevelHearing Hearing{ { .Logging = Content.Logging, .Tasks = Content.Tasks, .Clips = Content.Clips,
                            .Definitions = Content.Definitions, .Notices = Notices },
                          Workspace, SoundTestContent::Bus("Sfx", 8) };
};
} // namespace

TEST_F(LevelHearingTest, ASoundWaitsForTheWallsAndIsMuffledFromItsFirstMoment)
{
    Frame();
    EXPECT_FALSE(Hearing.NeedsAcoustics()) << "nothing is read for an author who asked for nothing";
    Hearing.TogglePlaying();
    Frame();
    EXPECT_TRUE(Hearing.IsPlaying());
    EXPECT_EQ(Hearing.Audition(), nullptr);
    FinishReading();
    Frame(0.0); // no time for it to become muffled in
    ASSERT_NE(Hearing.Audition(), nullptr);
    ASSERT_TRUE(Hearing.Audition()->IsPlaying());
    EXPECT_LT(LowPassHz(), 8000.0f);
}

TEST_F(LevelHearingTest, ASecondPressStopsItWhetherItPlaysOrWaits)
{
    Hearing.TogglePlaying();
    Hearing.TogglePlaying();
    EXPECT_FALSE(Hearing.IsPlaying());
    FinishReading();
    Frame();
    EXPECT_EQ(Hearing.Audition(), nullptr);

    Hearing.TogglePlaying();
    Frame();
    FinishReading();
    Frame();
    ASSERT_TRUE(Hearing.Audition()->IsPlaying());
    Hearing.TogglePlaying();
    EXPECT_FALSE(Hearing.IsPlaying());
    EXPECT_FALSE(Hearing.Audition()->IsPlaying());
}

TEST_F(LevelHearingTest, WallsStayReadAfterASoundEndsByItself)
{
    (void)Content.Clips.Register("asset://audio/click.wav", SoundTestContent::MakeClip(1000));
    SelectEntity(Place(Content.Add("asset://sounds/click.sdata",
                                   R"({ "variations": [ { "clip": "asset://audio/click.wav" } ],
                                        "falloff": { "inner": 1, "outer": 60 } })"),
                       false));
    Hearing.TogglePlaying();
    Frame();
    FinishReading();
    Frame();
    ASSERT_NE(Hearing.Audition(), nullptr);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (Hearing.IsPlaying() && std::chrono::steady_clock::now() < deadline)
    {
        Frame();
        std::this_thread::yield();
    }
    ASSERT_FALSE(Hearing.IsPlaying());
    Frame();

    Hearing.TogglePlaying();
    Frame();
    ASSERT_TRUE(Hearing.Audition()->IsPlaying()) << "with nothing to read again";
    EXPECT_LT(LowPassHz(), 8000.0f);
}

TEST_F(LevelHearingTest, ANewCookLeavesItAsMuffledAsItWasUntilItsWallsAreRead)
{
    Hearing.TogglePlaying();
    Frame();
    FinishReading();
    Frame();
    ASSERT_LT(LowPassHz(), 8000.0f);
    ++Serial;
    Frame(2.0);
    EXPECT_LT(LowPassHz(), 8000.0f);
    FinishReading();
    Frame(2.0);
    EXPECT_LT(LowPassHz(), 8000.0f);
}

TEST_F(LevelHearingTest, SaysNothingOfOldWallsOnceNothingIsHeard)
{
    Hearing.TogglePlaying();
    Frame();
    FinishReading();
    Frame();
    Hearing.TogglePlaying();
    Workspace.ActiveDocument().MarkDirty();
    Frame();
    EXPECT_TRUE(Notices.Showing(NoticeClockNow()).empty());
    Hearing.TogglePlaying();
    Frame();
    EXPECT_EQ(Notices.Showing(NoticeClockNow()).size(), 1u);
}

TEST_F(LevelHearingTest, IsHeardFromTheCameraUntilThereIsAPlaceToListenFrom)
{
    Camera().Position = kBesideTheSound;
    Hearing.TogglePlaying();
    Frame();
    FinishReading();
    Frame();
    EXPECT_FLOAT_EQ(LowPassHz(), kUnfilteredHz);
    Workspace.WorldView.ListenFrom = kInWest;
    Frame(2.0);
    EXPECT_LT(LowPassHz(), 8000.0f);
}

TEST_F(LevelHearingTest, PlaysWithNothingInTheWayWhereNothingWasCooked)
{
    Published.reset();
    Hearing.TogglePlaying();
    Frame();
    ASSERT_NE(Hearing.Audition(), nullptr);
    EXPECT_TRUE(Hearing.Audition()->IsPlaying());
    EXPECT_FLOAT_EQ(LowPassHz(), kUnfilteredHz);
    ASSERT_FALSE(Notices.Showing(NoticeClockNow()).empty()) << "the author is told that there are no walls";
}

TEST_F(LevelHearingTest, StopsWhenAnotherLevelIsOpened)
{
    const ZoneId first = Workspace.World.FocusZone();
    const ZoneId second = AddSecondZone();
    Hearing.TogglePlaying();
    Frame();
    FinishReading();
    Frame();
    ASSERT_TRUE(Hearing.IsPlaying());
    ASSERT_TRUE(Workspace.World.SetFocusZone(second));
    Frame();
    EXPECT_FALSE(Hearing.IsPlaying());
    EXPECT_FALSE(Hearing.NeedsAcoustics());
    ASSERT_TRUE(Workspace.World.SetFocusZone(first));
    EXPECT_FALSE(Hearing.NeedsAcoustics()) << "until something is played there again";
}

TEST_F(LevelHearingTest, SaysSoWhenNothingSelectedHasASound)
{
    SelectEntity(Scene().CreateEntity(kInEast));
    Hearing.TogglePlaying();
    EXPECT_FALSE(Hearing.IsPlaying());
    EXPECT_EQ(Notices.Showing(NoticeClockNow()).size(), 1u);
}

TEST_F(LevelHearingTest, ASelectedCharacterIsAskedAboutAtTheirEar)
{
    World& world = Scene().GetRegistry().Components;
    if (!world.IsRegistered<HearingSensor>())
        world.RegisterComponent<HearingSensor>();
    const EntityId guard = Scene().CreateEntity({ 9.0f, 0.2f, 1.0f });
    world.AddComponent<HearingSensor>(guard, { .Sensitivity = 1.0f, .EarOffset = { 0.0f, 1.4f, 0.0f } });
    SelectEntity(guard);
    Workspace.WorldView.ListenFrom = Vec3d(9.0f, 1.6f, 4.0f);
    Frame();
    FinishReading();
    Workspace.Interaction.Overlay.Labels.clear();
    Frame();
    EXPECT_TRUE(std::ranges::any_of(Workspace.Interaction.Overlay.Labels, [](const LabelRequest& label)
                                    { return label.Text.find("if it carries 3.0 m or more") != std::string::npos; }));
}
