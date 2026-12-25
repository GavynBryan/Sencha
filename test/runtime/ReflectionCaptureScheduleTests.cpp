#include <render/ReflectionCaptureSchedule.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <optional>
#include <vector>

namespace
{
constexpr float kFrameSeconds = 0.05f;

RenderEntityKey KeyOf(std::uint32_t index)
{
    return RenderEntityKey{ .Entity = EntityId{ .Index = index, .Generation = 1 } };
}

// A two metre cube, its nearest side `distance` metres from an eye at the origin.
PlacedReflectionVolume VolumeAt(std::uint32_t index, float distance, std::uint64_t content = 1)
{
    const Vec3d centre(distance + 1.0f, 0.0f, 0.0f);
    return PlacedReflectionVolume{ .Key = KeyOf(index),
                             .Box = Aabb3d::FromCenterHalfExtent(centre, Vec3d::One()),
                             .CapturePoint = centre,
                             .Content = content };
}

std::vector<PlacedReflectionVolume> VolumesAMetreApart(std::uint32_t count)
{
    std::vector<PlacedReflectionVolume> volumes;
    for (std::uint32_t index = 0; index < count; ++index)
        volumes.push_back(VolumeAt(index, static_cast<float>(index + 1)));
    return volumes;
}

void DrawFrame(ReflectionCaptureSchedule& schedule, const std::vector<PlacedReflectionVolume>& volumes,
               std::uint32_t faces = 1)
{
    schedule.Update({ .Volumes = volumes, .FaceBudget = faces, .Seconds = kFrameSeconds });
    schedule.ConfirmJobDone();
}

// The volume whose picture the next frames finish: one draws all its faces, and one puts it in its slot.
std::optional<std::uint32_t> NextPictured(ReflectionCaptureSchedule& schedule,
                                          const std::vector<PlacedReflectionVolume>& volumes)
{
    schedule.Update({ .Volumes = volumes, .FaceBudget = kReflectionCubeFaces, .Seconds = kFrameSeconds });
    if (!schedule.Job())
        return std::nullopt;
    const std::uint32_t pictured = schedule.Job()->Volume.Key.Entity.Index;
    schedule.ConfirmJobDone();
    DrawFrame(schedule, volumes);
    return pictured;
}

std::vector<std::uint32_t> PicturedUntilNoneIsOutOfDate(ReflectionCaptureSchedule& schedule,
                                                        const std::vector<PlacedReflectionVolume>& volumes)
{
    std::vector<std::uint32_t> pictured;
    while (const std::optional<std::uint32_t> next = NextPictured(schedule, volumes))
        pictured.push_back(*next);
    return pictured;
}

std::optional<ReflectionCube> CubeInTheMainView(const ReflectionCaptureSchedule& schedule, RenderEntityKey volume)
{
    return schedule.CubeOf(volume, ViewDrawn::AfterTheJob);
}
} // namespace

TEST(ReflectionCaptureSchedule, TheNearestEightHaveCubesAndTheRestAreCounted)
{
    ReflectionCaptureSchedule schedule;
    std::vector<PlacedReflectionVolume> volumes = VolumesAMetreApart(kMaxReflectionCubes + 2);
    std::ranges::reverse(volumes);

    const std::vector<std::uint32_t> nearestFirst{ 0, 1, 2, 3, 4, 5, 6, 7 };
    EXPECT_EQ(PicturedUntilNoneIsOutOfDate(schedule, volumes), nearestFirst);
    EXPECT_EQ(schedule.VolumesWithoutSlot(), 2u);
    EXPECT_FALSE(CubeInTheMainView(schedule, KeyOf(8)).has_value());

    volumes.erase(volumes.begin(), volumes.begin() + 2);
    DrawFrame(schedule, volumes);
    EXPECT_EQ(schedule.VolumesWithoutSlot(), 0u);
}

TEST(ReflectionCaptureSchedule, ASlotIsTakenOnlyByAVolumeAQuarterNearer)
{
    ReflectionCaptureSchedule schedule;
    std::vector<PlacedReflectionVolume> volumes = VolumesAMetreApart(kMaxReflectionCubes);
    (void)PicturedUntilNoneIsOutOfDate(schedule, volumes);

    volumes.push_back(VolumeAt(20, 6.5f));
    DrawFrame(schedule, volumes);
    EXPECT_TRUE(CubeInTheMainView(schedule, KeyOf(7)).has_value()) << "8 m away and holding, against 6.5 m";

    volumes.back() = VolumeAt(20, 5.5f);
    DrawFrame(schedule, volumes);
    EXPECT_FALSE(CubeInTheMainView(schedule, KeyOf(7)).has_value()) << "8 m away and holding, against 5.5 m";
    EXPECT_FALSE(CubeInTheMainView(schedule, KeyOf(20)).has_value()) << "it has a slot and no picture yet";
}

TEST(ReflectionCaptureSchedule, AHolderKeepsItsSlotFromOneThatRanksTheSame)
{
    ReflectionCaptureSchedule schedule;
    std::vector<PlacedReflectionVolume> volumes;
    for (std::uint32_t index = 1; index <= kMaxReflectionCubes; ++index)
        volumes.push_back(VolumeAt(index, 0.0f));
    (void)PicturedUntilNoneIsOutOfDate(schedule, volumes);

    volumes.push_back(VolumeAt(0, 0.0f));
    DrawFrame(schedule, volumes);
    for (std::uint32_t index = 1; index <= kMaxReflectionCubes; ++index)
        EXPECT_TRUE(CubeInTheMainView(schedule, KeyOf(index)).has_value()) << index;
}

TEST(ReflectionCaptureSchedule, FacesAreDrawnAsTheBudgetAllowsAndTheirSlotIsFilledInAFrameOfItsOwn)
{
    ReflectionCaptureSchedule schedule;
    const std::vector<PlacedReflectionVolume> volumes{ VolumeAt(0, 1.0f) };
    const auto update = [&](std::uint32_t budget) {
        schedule.Update({ .Volumes = volumes, .FaceBudget = budget, .Seconds = kFrameSeconds });
        return schedule.Job();
    };

    EXPECT_FALSE(update(0).has_value());

    std::optional<ReflectionCaptureJob> job = update(4);
    ASSERT_TRUE(job.has_value());
    EXPECT_EQ(job->FirstFace, 0u);
    EXPECT_EQ(job->FaceCount, 4u);
    EXPECT_FALSE(job->FillsSlot());
    schedule.ConfirmJobDone();

    job = update(4);
    ASSERT_TRUE(job.has_value());
    EXPECT_EQ(job->FirstFace, 4u);
    EXPECT_EQ(job->FaceCount, 2u);
    EXPECT_FALSE(job->FillsSlot());
    schedule.ConfirmJobDone();

    job = update(4);
    ASSERT_TRUE(job.has_value());
    EXPECT_TRUE(job->FillsSlot());
    EXPECT_EQ(job->FaceCount, 0u);
    schedule.ConfirmJobDone();

    EXPECT_FALSE(update(4).has_value()) << "nothing is out of date";
}

TEST(ReflectionCaptureSchedule, FacesThatWereNotDrawnComeAgain)
{
    ReflectionCaptureSchedule schedule;
    const std::vector<PlacedReflectionVolume> volumes{ VolumeAt(0, 1.0f) };
    DrawFrame(schedule, volumes);

    for (int frame = 0; frame < 2; ++frame)
    {
        schedule.Update({ .Volumes = volumes, .Seconds = kFrameSeconds });
        ASSERT_TRUE(schedule.Job().has_value());
        EXPECT_EQ(schedule.Job()->FirstFace, 1u);
    }
}

TEST(ReflectionCaptureSchedule, WhoseTurnItIsStaysOpenUntilAFaceIsDrawn)
{
    ReflectionCaptureSchedule schedule;
    std::vector<PlacedReflectionVolume> volumes{ VolumeAt(0, 5.0f) };
    schedule.Update({ .Volumes = volumes, .Seconds = kFrameSeconds });

    volumes.front() = VolumeAt(0, 6.0f, 2);
    schedule.Update({ .Volumes = volumes, .Seconds = kFrameSeconds });
    ASSERT_TRUE(schedule.Job().has_value());
    EXPECT_EQ(schedule.Job()->Volume.CapturePoint, volumes.front().CapturePoint) << "from where it is now";

    volumes.push_back(VolumeAt(1, 1.0f));
    schedule.Update({ .Volumes = volumes, .Seconds = kFrameSeconds });
    ASSERT_TRUE(schedule.Job().has_value());
    EXPECT_EQ(schedule.Job()->Volume.Key, KeyOf(1)) << "the nearer one goes first";
}

TEST(ReflectionCaptureSchedule, ACubeShowsOnceItIsWholeAndFadesIn)
{
    ReflectionCaptureSchedule schedule;
    const std::vector<PlacedReflectionVolume> volumes{ VolumeAt(0, 1.0f) };
    for (std::uint32_t face = 0; face < kReflectionCubeFaces; ++face)
        DrawFrame(schedule, volumes);
    EXPECT_FALSE(CubeInTheMainView(schedule, KeyOf(0)).has_value());

    DrawFrame(schedule, volumes);
    ASSERT_TRUE(CubeInTheMainView(schedule, KeyOf(0)).has_value());
    EXPECT_EQ(CubeInTheMainView(schedule, KeyOf(0))->Weight, 0.0f);
    EXPECT_EQ(CubeInTheMainView(schedule, KeyOf(0))->CapturePoint, volumes.front().CapturePoint);

    DrawFrame(schedule, volumes);
    EXPECT_NEAR(CubeInTheMainView(schedule, KeyOf(0))->Weight, kFrameSeconds / ReflectionCaptureSchedule::kFadeInSeconds, 1e-5f);

    schedule.Update({ .Volumes = volumes, .Seconds = 1.0f });
    EXPECT_EQ(CubeInTheMainView(schedule, KeyOf(0))->Weight, 1.0f);
}

TEST(ReflectionCaptureSchedule, AVolumeThatChangesDuringItsCaptureIsTakenAgainAfterIt)
{
    ReflectionCaptureSchedule schedule;
    std::vector<PlacedReflectionVolume> volumes{ VolumeAt(0, 1.0f) };
    DrawFrame(schedule, volumes);
    const Vec3d before = volumes.front().CapturePoint;

    volumes.front() = VolumeAt(0, 2.0f, 2);
    schedule.Update({ .Volumes = volumes, .FaceBudget = kReflectionCubeFaces, .Seconds = kFrameSeconds });
    ASSERT_TRUE(schedule.Job().has_value());
    EXPECT_EQ(schedule.Job()->FirstFace, 1u);
    EXPECT_EQ(schedule.Job()->Volume.CapturePoint, before) << "all six from one place";
    schedule.ConfirmJobDone();
    DrawFrame(schedule, volumes);
    EXPECT_EQ(CubeInTheMainView(schedule, KeyOf(0))->CapturePoint, before);

    EXPECT_EQ(NextPictured(schedule, volumes), 0u);
    EXPECT_EQ(CubeInTheMainView(schedule, KeyOf(0))->CapturePoint, volumes.front().CapturePoint);
    EXPECT_EQ(NextPictured(schedule, volumes), std::nullopt);
}

TEST(ReflectionCaptureSchedule, TheFrameThatFillsASlotSeesTheNewPictureFromWhereItWasTaken)
{
    ReflectionCaptureSchedule schedule;
    std::vector<PlacedReflectionVolume> volumes{ VolumeAt(0, 1.0f) };
    EXPECT_EQ(NextPictured(schedule, volumes), 0u);
    const Vec3d before = volumes.front().CapturePoint;

    volumes.front() = VolumeAt(0, 2.0f, 2);
    DrawFrame(schedule, volumes, kReflectionCubeFaces);
    EXPECT_EQ(CubeInTheMainView(schedule, KeyOf(0))->CapturePoint, before) << "the slot still holds the old picture";

    schedule.Update({ .Volumes = volumes, .Seconds = kFrameSeconds });
    ASSERT_TRUE(schedule.Job()->FillsSlot());
    EXPECT_EQ(CubeInTheMainView(schedule, KeyOf(0))->CapturePoint, volumes.front().CapturePoint)
        << "views are built before it is filled";
    EXPECT_EQ(schedule.CubeOf(KeyOf(0), ViewDrawn::BeforeTheJob)->CapturePoint, before)
        << "a view drawn before it is filled samples the old picture";
    schedule.DropJob();
    EXPECT_EQ(CubeInTheMainView(schedule, KeyOf(0))->CapturePoint, before) << "a frame with no job fills nothing";
}

TEST(ReflectionCaptureSchedule, AFinishedPictureReachesItsSlotThoughNoMoreAreTaken)
{
    ReflectionCaptureSchedule schedule;
    const std::vector<PlacedReflectionVolume> volumes{ VolumeAt(0, 1.0f) };
    schedule.Update({ .Volumes = volumes, .FaceBudget = kReflectionCubeFaces - 1, .Seconds = kFrameSeconds });
    schedule.ConfirmJobDone();
    schedule.Update({ .Volumes = volumes, .FaceBudget = 0, .Seconds = kFrameSeconds });
    EXPECT_FALSE(schedule.Job().has_value()) << "a face is left to draw";

    schedule.Update({ .Volumes = volumes, .FaceBudget = 1, .Seconds = kFrameSeconds });
    schedule.ConfirmJobDone();
    schedule.Update({ .Volumes = volumes, .FaceBudget = 0, .Seconds = kFrameSeconds });
    ASSERT_TRUE(schedule.Job().has_value());
    EXPECT_TRUE(schedule.Job()->FillsSlot());
}

TEST(ReflectionCaptureSchedule, AChangeThatIsUndoneDuringACaptureStillCounts)
{
    ReflectionCaptureSchedule schedule;
    std::vector<PlacedReflectionVolume> volumes{ VolumeAt(0, 1.0f) };
    DrawFrame(schedule, volumes);
    volumes.front().Content = 2;
    DrawFrame(schedule, volumes);
    volumes.front().Content = 1;

    EXPECT_EQ(NextPictured(schedule, volumes), 0u) << "the rest of the picture under way";
    EXPECT_EQ(NextPictured(schedule, volumes), 0u) << "one of its faces shows what was undone";
    EXPECT_EQ(NextPictured(schedule, volumes), std::nullopt);
}

TEST(ReflectionCaptureSchedule, APictureUnderWayWhenAllAreInvalidatedIsTakenAgain)
{
    ReflectionCaptureSchedule schedule;
    const std::vector<PlacedReflectionVolume> volumes{ VolumeAt(0, 1.0f) };
    DrawFrame(schedule, volumes);
    schedule.InvalidateAll();
    EXPECT_EQ(PicturedUntilNoneIsOutOfDate(schedule, volumes), (std::vector<std::uint32_t>{ 0, 0 }));
}

TEST(ReflectionCaptureSchedule, AVolumeWithNoPictureGoesBeforeOnesOutOfDate)
{
    ReflectionCaptureSchedule schedule;
    std::vector<PlacedReflectionVolume> volumes = VolumesAMetreApart(2);
    (void)PicturedUntilNoneIsOutOfDate(schedule, volumes);
    schedule.InvalidateAll();
    volumes.push_back(VolumeAt(2, 30.0f));
    EXPECT_EQ(PicturedUntilNoneIsOutOfDate(schedule, volumes), (std::vector<std::uint32_t>{ 2, 0, 1 }));
}

TEST(ReflectionCaptureSchedule, VolumesThatNeverSettleTakeTurns)
{
    ReflectionCaptureSchedule schedule;
    std::vector<PlacedReflectionVolume> volumes = VolumesAMetreApart(3);
    std::vector<std::uint32_t> pictured;
    for (int turn = 0; turn < 6; ++turn)
    {
        pictured.push_back(*NextPictured(schedule, volumes));
        for (PlacedReflectionVolume& volume : volumes)
            ++volume.Content;
    }
    EXPECT_EQ(pictured, (std::vector<std::uint32_t>{ 0, 1, 2, 0, 1, 2 }));
}

TEST(ReflectionCaptureSchedule, AVolumeThatLeavesGivesUpItsSlotAndItsCapture)
{
    ReflectionCaptureSchedule schedule;
    const std::vector<PlacedReflectionVolume> leaving{ VolumeAt(0, 1.0f) };
    DrawFrame(schedule, leaving);
    DrawFrame(schedule, leaving);

    const std::vector<PlacedReflectionVolume> arriving{ VolumeAt(1, 1.0f) };
    schedule.Update({ .Volumes = arriving, .Seconds = kFrameSeconds });
    ASSERT_TRUE(schedule.Job().has_value());
    EXPECT_EQ(schedule.Job()->FirstFace, 0u) << "none of the other room's faces are in it";
    schedule.ConfirmJobDone();

    schedule.Update({ .Seconds = kFrameSeconds });
    EXPECT_FALSE(schedule.Job().has_value());
}

TEST(ReflectionCaptureSchedule, InvalidatedPicturesAreTakenAgainAndShownUntilThen)
{
    ReflectionCaptureSchedule schedule;
    const std::vector<PlacedReflectionVolume> volumes = VolumesAMetreApart(2);
    (void)PicturedUntilNoneIsOutOfDate(schedule, volumes);
    schedule.Update({ .Volumes = volumes, .Seconds = 1.0f });

    schedule.InvalidateAll();
    schedule.Update({ .Volumes = volumes, .Seconds = kFrameSeconds });
    EXPECT_EQ(CubeInTheMainView(schedule, KeyOf(0))->Weight, 1.0f);
    EXPECT_EQ(CubeInTheMainView(schedule, KeyOf(1))->Weight, 1.0f);
    EXPECT_EQ(PicturedUntilNoneIsOutOfDate(schedule, volumes), (std::vector<std::uint32_t>{ 0, 1 }));
    EXPECT_EQ(CubeInTheMainView(schedule, KeyOf(0))->Weight, 1.0f) << "a new picture of the same room does not fade in";
}

TEST(ReflectionCaptureSchedule, TheOrderVolumesAreListedInDoesNotCount)
{
    std::vector<PlacedReflectionVolume> volumes;
    for (std::uint32_t index = 0; index < kMaxReflectionCubes + 4; ++index)
        volumes.push_back(VolumeAt(index, 3.0f));
    std::vector<PlacedReflectionVolume> reversed = volumes;
    std::ranges::reverse(reversed);

    ReflectionCaptureSchedule one;
    ReflectionCaptureSchedule other;
    for (int frame = 0; frame < 60; ++frame)
    {
        DrawFrame(one, volumes);
        DrawFrame(other, reversed);
        for (const PlacedReflectionVolume& volume : volumes)
        {
            const std::optional<ReflectionCube> a = CubeInTheMainView(one, volume.Key);
            const std::optional<ReflectionCube> b = CubeInTheMainView(other, volume.Key);
            ASSERT_EQ(a.has_value(), b.has_value()) << volume.Key.Entity.Index << " in frame " << frame;
            if (a)
            {
                ASSERT_EQ(a->Slot, b->Slot);
            }
        }
    }
}
