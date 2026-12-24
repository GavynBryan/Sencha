#include "../../support/BoxTriangles.h"
#include "../../support/WalledRooms.h"

#include <gameplay_tags/GameplayTagRegistry.h>
#include <math/Angle.h>
#include <math/Quat.h>
#include <spatial/acoustic/AcousticMaterials.h>
#include <spatial/acoustic/AcousticSurroundings.h>
#include <spatial/acoustic/ZoneAcoustics.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace
{
constexpr float kEars = 1.6f;

void Put(AcousticZones& zones, ZoneId id, std::vector<Triangle3d> surfaces)
{
    LoadedAcousticZone loaded;
    loaded.Zone.Surfaces.Build(std::move(surfaces));
    zones.Put(id, std::move(loaded), {});
}

// A space of that size with its corner at the origin, seen from inside.
std::vector<Triangle3d> Hollow(const Vec3d& size)
{
    std::vector<Triangle3d> surfaces;
    AppendBox(surfaces, Vec3d::Zero(), size, false);
    return surfaces;
}

AcousticSurroundings SurveyAll(const AcousticZones& zones, const Vec3d& position, const AcousticMaterials& materials = {})
{
    AcousticSurvey survey(position);
    while (!survey.IsDone())
        survey.Step(zones, materials);
    return survey.Surroundings();
}

AcousticSurroundings MeasureIn(std::vector<Triangle3d> surfaces, const Vec3d& position)
{
    AcousticZones zones;
    Put(zones, ZoneId{ 1 }, std::move(surfaces));
    return SurveyAll(zones, position);
}

// Carpet soaks up half of what meets it, and everything else a tenth.
struct Carpeted
{
    Carpeted()
        : Carpet(*Tags.RegisterTag("Surface.Carpet"))
    {
        std::vector<std::string> errors;
        Materials.Declare("", { .Surfaces = { { .Surface = "Surface.Carpet", .Absorbs = 0.5f, .AbsorbsHighs = 0.8f } } }, Tags, errors);
    }

    // Those of `surfaces` that `isCarpet` picks are its own and carpeted. The rest are a neighbour's.
    template <typename IsCarpet>
    void PutPartly(ZoneId id, std::vector<Triangle3d> surfaces, const IsCarpet& isCarpet)
    {
        const auto rest = std::ranges::stable_partition(surfaces, isCarpet);
        const auto own = static_cast<std::uint32_t>(rest.begin() - surfaces.begin());
        PutWithOwn(id, std::move(surfaces), own);
    }

    // The first `own` of `surfaces` are its own and carpeted.
    void PutWithOwn(ZoneId id, std::vector<Triangle3d> surfaces, std::uint32_t own)
    {
        LoadedAcousticZone loaded;
        loaded.SurfaceTags = { Carpet };
        loaded.Zone.OwnSurfaceCount = own;
        loaded.Zone.SurfaceMaterials.assign(loaded.Zone.OwnSurfaceCount, std::uint8_t{ 0 });
        loaded.Zone.Surfaces.Build(std::move(surfaces));
        Zones.Put(id, std::move(loaded), {});
    }

    GameplayTagRegistry Tags;
    GameplayTagId Carpet;
    AcousticMaterials Materials;
    AcousticZones Zones;
};

// What it comes to in a space of any shape that is shut.
float FourVolumesPerSurface(const Vec3d& size)
{
    return 2.0f * size.X * size.Y * size.Z / (size.X * size.Y + size.Y * size.Z + size.Z * size.X);
}
} // namespace

TEST(AcousticSurroundings, AShutRoomIsAsLargeAsItIs)
{
    for (const Vec3d& size : { Vec3d(3.0f, 2.5f, 4.0f), Vec3d(6.0f, 3.0f, 6.0f), Vec3d(26.0f, 8.0f, 12.0f), Vec3d(2.0f, 2.5f, 30.0f) })
        for (const Vec3d& at : { Vec3d(0.5f, 0.6f, 0.5f), Vec3d(0.1f, 0.5f, 0.9f), Vec3d(0.8f, 0.6f, 0.3f) })
        {
            const AcousticSurroundings room = MeasureIn(Hollow(size), { size.X * at.X, size.Y * at.Y, size.Z * at.Z });
            EXPECT_EQ(room.OpenShare, 0.0f);
            const float expected = FourVolumesPerSurface(size);
            EXPECT_NEAR(room.MetresBetween, expected, expected * 0.2f) << size.X << " by " << size.Z;
        }
}

TEST(AcousticSurroundings, ACorridorEchoesFromItsFartherEnd)
{
    constexpr float kLong = 30.0f;
    for (const float turned : { 0.0f, 17.0f, 45.0f })
        for (const float along : { 2.0f, 9.0f, 15.0f, 26.0f })
        {
            const Quatf turn = Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(turned));
            std::vector<Triangle3d> corridor = Hollow({ 2.0f, 2.5f, kLong });
            for (Triangle3d& surface : corridor)
                surface = { turn.RotateVector(surface.V0), turn.RotateVector(surface.V1), turn.RotateVector(surface.V2) };
            const float echo = MeasureIn(std::move(corridor), turn.RotateVector({ 0.8f, kEars, along })).EchoMetres;
            EXPECT_NEAR(echo, std::max(along, kLong - along), 0.2f) << along << " m along, turned " << turned;
        }
}

TEST(AcousticSurroundings, ACorridorOpenAtOneEndEchoesFromTheOther)
{
    std::vector<Triangle3d> corridor = Hollow({ 2.0f, 2.5f, 40.0f });
    std::erase_if(corridor, [](const Triangle3d& surface) { return surface.V0.Z + surface.V1.Z + surface.V2.Z > 119.0f; });
    EXPECT_NEAR(MeasureIn(std::move(corridor), { 1.0f, kEars, 25.0f }).EchoMetres, 25.0f, 0.2f);
}

TEST(AcousticSurroundings, ARoomHasNoEcho)
{
    EXPECT_EQ(MeasureIn(Hollow({ 6.0f, 3.0f, 6.0f }), { 2.0f, kEars, 1.0f }).EchoMetres, 0.0f);
    EXPECT_EQ(MeasureIn(Hollow({ 16.0f, 8.0f, 20.0f }), { 5.0f, kEars, 4.0f }).EchoMetres, 0.0f)
        << "its farthest place is a corner";
    EXPECT_EQ(MeasureIn(Hollow({ 2.0f, 2.5f, 10.5f }), { 1.0f, kEars, 1.0f }).EchoMetres, 0.0f)
        << "its end is too near to hear apart";
}

TEST(AcousticSurroundings, ALongYardEchoesThoughTheSkyIsOpen)
{
    std::vector<Triangle3d> yard = Hollow({ 10.0f, 6.0f, 45.0f });
    std::erase_if(yard, [](const Triangle3d& surface) { return surface.V0.Y + surface.V1.Y + surface.V2.Y > 17.0f; });
    EXPECT_NEAR(MeasureIn(std::move(yard), { 5.0f, kEars, 5.0f }).EchoMetres, 40.0f, 1.0f);
}

TEST(AcousticSurroundings, OpenGroundHandsNothingBack)
{
    std::vector<Triangle3d> ground;
    AppendBox(ground, { -200.0f, -1.0f, -200.0f }, { 200.0f, 0.0f, 200.0f }, true);
    const AcousticSurroundings outside = MeasureIn(std::move(ground), { 0.0f, kEars, 0.0f });
    EXPECT_EQ(outside.OpenShare, 1.0f);
    EXPECT_EQ(outside.EchoMetres, 0.0f);

    const AcousticSurroundings nowhere = SurveyAll(AcousticZones(), Vec3d::Zero());
    EXPECT_EQ(nowhere.OpenShare, 1.0f);
    EXPECT_EQ(nowhere.MetresBetween, 0.0f);
}

TEST(AcousticSurroundings, ARoomWithoutARoofIsPartlyOpen)
{
    std::vector<Triangle3d> yard = Hollow({ 10.0f, 5.0f, 10.0f });
    std::erase_if(yard, [](const Triangle3d& surface) { return surface.V0.Y + surface.V1.Y + surface.V2.Y > 14.0f; });
    const float open = MeasureIn(std::move(yard), { 5.0f, kEars, 5.0f }).OpenShare;
    EXPECT_GT(open, 0.2f);
    EXPECT_LT(open, 0.6f);
}

TEST(AcousticSurroundings, ARoomInTwoZonesIsOneRoom)
{
    const Vec3d size(26.0f, 8.0f, 12.0f);
    const Vec3d ears(4.0f, kEars, 5.0f);
    const std::vector<Triangle3d> whole = Hollow(size);
    AcousticZones halves;
    Put(halves, ZoneId{ 1 }, { whole.begin(), whole.begin() + 5 });
    Put(halves, ZoneId{ 2 }, { whole.begin() + 5, whole.end() });
    const AcousticSurroundings inHalves = SurveyAll(halves, ears);
    const AcousticSurroundings inOne = MeasureIn(whole, ears);
    EXPECT_FLOAT_EQ(inHalves.MetresBetween, inOne.MetresBetween);
    EXPECT_EQ(inHalves.OpenShare, inOne.OpenShare);
}

TEST(AcousticSurroundings, TheNearestSurfaceCountsWhicheverZoneItIsIn)
{
    const Vec3d size(6.0f, 3.0f, 6.0f);
    std::vector<Triangle3d> yardWall;
    AppendBox(yardWall, { -20.0f, -5.0f, -20.0f }, { 40.0f, 30.0f, 40.0f }, false);
    AcousticZones zones;
    Put(zones, ZoneId{ 1 }, std::move(yardWall));
    Put(zones, ZoneId{ 2 }, Hollow(size));
    const Vec3d ears(2.0f, kEars, 4.0f);
    EXPECT_FLOAT_EQ(SurveyAll(zones, ears).MetresBetween, MeasureIn(Hollow(size), ears).MetresBetween);
}

TEST(AcousticSurroundings, AnEchoSaysHowWideItsWayIs)
{
    EXPECT_NEAR(MeasureIn(Hollow({ 2.0f, 2.5f, 30.0f }), { 1.0f, kEars, 4.0f }).EchoSquareMetres, 5.0f, 0.5f);

    // A small room whose door opens onto a hall.
    WalledRooms::Level level;
    WalledRooms::AddShell(level, { 34.0f, 10.0f, 24.0f });
    level.AddSolid({ 4.0f, 0.0f, 0.0f }, { 4.2f, 10.0f, 11.4f });
    level.AddSolid({ 4.0f, 0.0f, 12.6f }, { 4.2f, 10.0f, 24.0f });
    level.AddSolid({ 4.0f, 2.1f, 11.4f }, { 4.2f, 10.0f, 12.6f });
    level.AddSolid({ 0.0f, 0.0f, 0.0f }, { 4.0f, 10.0f, 10.0f });
    level.AddSolid({ 0.0f, 0.0f, 14.0f }, { 4.0f, 10.0f, 24.0f });
    level.AddSolid({ 0.0f, 2.7f, 10.0f }, { 4.0f, 10.0f, 14.0f });
    const AcousticSurroundings byTheDoor = MeasureIn(level.Triangles, { 2.0f, kEars, 12.0f });
    ASSERT_GT(byTheDoor.EchoMetres, 30.0f) << "it sees the far wall through the door";
    EXPECT_GT(byTheDoor.EchoSquareMetres, 200.0f);
}

TEST(AcousticSurroundings, ASideDoorLeavesACorridorsEchoAsItWas)
{
    WalledRooms::Level level;
    WalledRooms::AddShell(level, { 14.6f, 3.0f, 40.0f });
    level.AddSolid({ 2.4f, 0.0f, 0.0f }, { 2.6f, 3.0f, 19.4f });
    level.AddSolid({ 2.4f, 0.0f, 20.6f }, { 2.6f, 3.0f, 40.0f });
    level.AddSolid({ 2.4f, 2.2f, 19.4f }, { 2.6f, 3.0f, 20.6f });
    for (float along = 1.0f; along < 39.0f; along += 0.6f)
    {
        if (std::abs(along - 20.0f) < 3.0f)
            continue; // the longest look goes through the door
        const AcousticSurroundings walked = MeasureIn(level.Triangles, { 1.2f, kEars, along });
        EXPECT_NEAR(walked.EchoMetres, std::max(along, 40.0f - along), 0.7f) << along;
        EXPECT_NEAR(walked.EchoSquareMetres, 7.2f, 0.7f) << along;
    }
}

TEST(AcousticSurroundings, ACorridorsOwnEndEchoesBeforeAHallFartherOff)
{
    WalledRooms::Level level;
    WalledRooms::AddShell(level, { 24.0f, 10.0f, 50.0f });
    level.AddSolid({ 0.0f, 0.0f, 0.0f }, { 11.0f, 10.0f, 20.0f });
    level.AddSolid({ 13.0f, 0.0f, 0.0f }, { 24.0f, 10.0f, 20.0f });
    level.AddSolid({ 11.0f, 2.5f, 0.0f }, { 13.0f, 10.0f, 20.0f });
    const AcousticSurroundings nearItsMouth = MeasureIn(level.Triangles, { 12.0f, kEars, 17.0f });
    EXPECT_NEAR(nearItsMouth.EchoMetres, 17.0f, 0.2f) << "the hall's far wall is 33 m off";
    EXPECT_NEAR(nearItsMouth.EchoSquareMetres, 5.0f, 0.5f);
}

TEST(AcousticSurroundings, AFloorSoaksUpSoundByItsShareOfTheRoom)
{
    const Vec3d size(6.0f, 3.0f, 6.0f);
    Carpeted room;
    room.PutPartly(ZoneId{ 1 }, Hollow(size), [](const Triangle3d& surface) { return surface.V0.Y + surface.V1.Y + surface.V2.Y == 0.0f; });
    const AcousticSurroundings around = SurveyAll(room.Zones, { 2.0f, kEars, 3.5f }, room.Materials);
    const float share = size.X * size.Z / (2.0f * (size.X * size.Z + size.X * size.Y + size.Z * size.Y));
    EXPECT_NEAR(around.Absorbs, 0.1f + 0.4f * share, 0.03f);
    EXPECT_NEAR(around.AbsorbsHighs, 0.2f + 0.6f * share, 0.045f);
}

TEST(AcousticSurroundings, OnlyTheWallAnEchoComesFromDecidesIt)
{
    for (const bool atEnd : { true, false })
    {
        Carpeted corridor;
        corridor.PutPartly(ZoneId{ 1 }, Hollow({ 2.0f, 2.5f, 40.0f }), [atEnd](const Triangle3d& surface) {
            return (surface.V0.Z + surface.V1.Z + surface.V2.Z > 119.0f) == atEnd;
        });
        const AcousticSurroundings around = SurveyAll(corridor.Zones, { 1.0f, kEars, 5.0f }, corridor.Materials);
        EXPECT_NEAR(around.EchoMetres, 35.0f, 0.2f);
        EXPECT_FLOAT_EQ(around.EchoAbsorbs, atEnd ? 0.5f : 0.1f);
    }
}

// Whichever of the two is asked first.
TEST(AcousticSurroundings, AWallTwoZonesKnowOfIsMadeOfWhatItsOwnSays)
{
    const auto all = [](const Triangle3d&) { return true; };
    const auto none = [](const Triangle3d&) { return false; };
    for (const bool ownFirst : { true, false })
    {
        constexpr float kRounded = 0.00002f; // two copies of a wall are not in the same place to the last digit
        Carpeted room;
        room.PutPartly(ZoneId{ ownFirst ? 1u : 2u }, Hollow({ 6.0f, 3.0f, 6.0f }), all);
        room.PutPartly(ZoneId{ ownFirst ? 2u : 1u }, Hollow({ 6.0f - kRounded, 3.0f - kRounded, 6.0f - kRounded }), none);
        EXPECT_NEAR(SurveyAll(room.Zones, { 2.0f, kEars, 3.5f }, room.Materials).Absorbs, 0.5f, 0.005f);
    }
}

// Each zone then has its own, and the other's in the same place.
TEST(AcousticSurroundings, AWallTwoZonesBothBuiltIsMadeOfWhatTheySay)
{
    const std::vector<Triangle3d> walls = Hollow({ 6.0f, 3.0f, 6.0f });
    std::vector<Triangle3d> twice = walls;
    twice.insert(twice.end(), walls.begin(), walls.end());
    Carpeted room;
    for (const std::uint32_t id : { 1u, 2u })
        room.PutWithOwn(ZoneId{ id }, twice, static_cast<std::uint32_t>(walls.size()));
    EXPECT_FLOAT_EQ(SurveyAll(room.Zones, { 2.0f, kEars, 3.5f }, room.Materials).Absorbs, 0.5f);
}

TEST(AcousticSurroundings, AWallACentimetreBehindAnotherIsNotHeard)
{
    std::vector<Triangle3d> behind;
    AppendBox(behind, Vec3d(-0.01f, -0.01f, -0.01f), { 6.01f, 3.01f, 6.01f }, false);
    const auto count = static_cast<std::uint32_t>(behind.size());
    Carpeted room;
    room.PutWithOwn(ZoneId{ 1 }, Hollow({ 6.0f, 3.0f, 6.0f }), 0);
    room.PutWithOwn(ZoneId{ 2 }, std::move(behind), count);
    EXPECT_NEAR(SurveyAll(room.Zones, { 2.0f, kEars, 3.5f }, room.Materials).Absorbs, 0.1f, 0.001f);
}
