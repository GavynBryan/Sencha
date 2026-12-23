#include "../support/BoxTriangles.h"

#include <audio/ListenerRoom.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <physics/components/Collider.h>
#include <spatial/acoustic/AcousticMaterials.h>
#include <spatial/acoustic/AcousticSurroundings.h>
#include <spatial/acoustic/ZoneAcoustics.h>

#include <gtest/gtest.h>

#include <utility>
#include <vector>

namespace
{
RoomSound ShutRoomOf(float metresBetween) { return RoomSoundOf({ .MetresBetween = metresBetween, .OpenShare = 0.0f }); }

void PutRoom(AcousticZones& zones, ZoneId id, const Vec3d& min, const Vec3d& max)
{
    std::vector<Triangle3d> surfaces;
    AppendBox(surfaces, min, max, false);
    LoadedAcousticZone loaded;
    loaded.Zone.Surfaces.Build(std::move(surfaces));
    zones.Put(id, std::move(loaded), {});
}
} // namespace

TEST(ListenerRoom, ALargerRoomRingsLongerAndMoreQuietly)
{
    const RoomSound room = ShutRoomOf(3.0f);
    const RoomSound hangar = ShutRoomOf(9.0f);
    EXPECT_GT(room.RingSeconds, 0.7f);
    EXPECT_LT(room.RingSeconds, 1.6f);
    EXPECT_NEAR(hangar.RingSeconds, room.RingSeconds * 3.0f, 0.01f);
    EXPECT_LT(hangar.RingLevel, room.RingLevel);
    EXPECT_LT(hangar.RingHighShare, room.RingHighShare) << "its air takes more of the highs";
    EXPECT_LT(room.RingHighShare, 1.0f);
}

TEST(ListenerRoom, WhatIsOpenRingsLess)
{
    const RoomSound shut = ShutRoomOf(6.0f);
    const RoomSound yard = RoomSoundOf({ .MetresBetween = 6.0f, .OpenShare = 0.4f });
    EXPECT_LT(yard.RingSeconds, shut.RingSeconds * 0.25f);
    EXPECT_LT(yard.RingLevel, shut.RingLevel * 0.5f);
    EXPECT_EQ(RoomSoundOf(AcousticSurroundings{}).RingLevel, 0.0f);
    EXPECT_EQ(RoomSoundOf({ .MetresBetween = 3.0f, .OpenShare = 1.0f }).RingSeconds, 0.0f);
}

TEST(ListenerRoom, AnEchoTakesAsLongAsSoundThereAndBack)
{
    const RoomSound corridor = RoomSoundOf({ .MetresBetween = 2.5f, .OpenShare = 0.0f, .EchoMetres = 34.3f, .EchoSquareMetres = 5.0f });
    EXPECT_NEAR(corridor.EchoSeconds, 0.2f, 0.0001f);
    EXPECT_GT(corridor.EchoLevel, 0.1f);
    EXPECT_EQ(ShutRoomOf(2.5f).EchoLevel, 0.0f);
    const RoomSound hall = RoomSoundOf({ .MetresBetween = 2.5f, .OpenShare = 0.0f, .EchoMetres = 34.3f, .EchoSquareMetres = 240.0f });
    EXPECT_LT(hall.EchoLevel, corridor.EchoLevel * 0.3f) << "it spreads on the way";
}

TEST(ListenerRoom, WhoWalksHearsTheRoomAheadAFewFramesOnAndWhoJumpsAtOnce)
{
    AcousticZones zones;
    PutRoom(zones, ZoneId{ 1 }, Vec3d::Zero(), { 6.0f, 3.0f, 6.0f });
    PutRoom(zones, ZoneId{ 2 }, { 100.0f, 0.0f, 0.0f }, { 130.0f, 9.0f, 130.0f });
    ListenerRoom listener;
    const Vec3d ears(3.0f, 1.6f, 3.0f);
    const auto first = listener.Follow(zones, {}, ears);
    ASSERT_TRUE(first);
    EXPECT_GT(first->RingLevel, 0.0f);
    EXPECT_FALSE(listener.Follow(zones, {}, ears + Vec3d(0.4f, 0.0f, 0.0f)));

    std::uint32_t frames = 1;
    while (!listener.Follow(zones, {}, ears + Vec3d(0.6f, 0.0f, 0.0f)))
        ASSERT_LE(++frames, AcousticSurvey::kSteps);
    EXPECT_EQ(frames, AcousticSurvey::kSteps);
    EXPECT_FALSE(listener.Follow(zones, {}, ears + Vec3d(0.6f, 0.0f, 0.0f)));

    const auto beyond = listener.Follow(zones, {}, { 110.0f, 1.6f, 20.0f });
    ASSERT_TRUE(beyond);
    EXPECT_GT(beyond->RingSeconds, first->RingSeconds * 1.5f);
}

TEST(ListenerRoom, AZoneThatGoesHalfwayStartsItAgain)
{
    AcousticZones zones;
    PutRoom(zones, ZoneId{ 1 }, Vec3d::Zero(), { 6.0f, 3.0f, 6.0f });
    ListenerRoom listener;
    const Vec3d ears(3.0f, 1.6f, 3.0f);
    ASSERT_TRUE(listener.Follow(zones, {}, ears));
    const Vec3d onward = ears + Vec3d(0.6f, 0.0f, 0.0f);
    EXPECT_FALSE(listener.Follow(zones, {}, onward));
    zones.Remove(ZoneId{ 1 });
    std::optional<RoomSound> room;
    for (std::uint32_t frame = 0; frame < AcousticSurvey::kSteps; ++frame)
    {
        ASSERT_FALSE(room);
        room = listener.Follow(zones, {}, onward);
    }
    ASSERT_TRUE(room);
    EXPECT_EQ(room->RingLevel, 0.0f);
}

TEST(ListenerRoom, WhatSoaksUpSoundRingsLessAndDuller)
{
    const RoomSound bare = ShutRoomOf(4.0f);
    const RoomSound carpeted = RoomSoundOf({ .MetresBetween = 4.0f, .OpenShare = 0.0f, .Absorbs = 0.3f, .AbsorbsHighs = 0.6f });
    EXPECT_LT(carpeted.RingSeconds, bare.RingSeconds * 0.5f);
    EXPECT_LT(carpeted.RingLevel, bare.RingLevel * 0.7f);
    EXPECT_LT(carpeted.RingHighShare, bare.RingHighShare);
    const RoomSound dead = RoomSoundOf({ .MetresBetween = 4.0f, .OpenShare = 0.0f, .EchoMetres = 30.0f, .Absorbs = 1.0f, .AbsorbsHighs = 1.0f });
    EXPECT_EQ(dead.RingSeconds, 0.0f);
    EXPECT_EQ(dead.RingLevel, 0.0f);

    const auto echoFrom = [](float absorbs) {
        return RoomSoundOf({ .MetresBetween = 2.5f, .OpenShare = 0.0f, .EchoMetres = 30.0f, .EchoSquareMetres = 5.0f, .EchoAbsorbs = absorbs }).EchoLevel;
    };
    EXPECT_NEAR(echoFrom(0.55f), echoFrom(0.1f) * 0.5f, 0.001f) << "a curtain across the end";
}

TEST(ListenerRoom, NothingIsSoHardThatARoomRingsForEver)
{
    const RoomSound tank = RoomSoundOf({ .MetresBetween = 4.0f, .OpenShare = 0.0f, .Absorbs = 0.0f, .AbsorbsHighs = 0.0f });
    EXPECT_FLOAT_EQ(tank.RingSeconds, 10.0f);
    EXPECT_FLOAT_EQ(tank.RingLevel, 1.0f);
    const float highs = RoomSoundOf({ .MetresBetween = 4.0f, .OpenShare = 0.0f, .Absorbs = 0.02f, .AbsorbsHighs = 0.02f }).RingHighShare;
    EXPECT_GT(tank.RingHighShare, highs * 0.9f) << "the share is of the ten seconds it is held to";
    EXPECT_LE(tank.RingHighShare, 1.0f);
}

TEST(ListenerRoom, MaterialsThatChangeAreHeardWithoutAStep)
{
    AcousticZones zones;
    PutRoom(zones, ZoneId{ 1 }, Vec3d::Zero(), { 6.0f, 3.0f, 6.0f });
    AcousticMaterials materials;
    ListenerRoom listener;
    const Vec3d ears(3.0f, 1.6f, 3.0f);
    const auto first = listener.Follow(zones, materials, ears);
    ASSERT_TRUE(first);
    EXPECT_FALSE(listener.Follow(zones, materials, ears));
    std::vector<std::string> errors;
    materials.Declare("", { .Surfaces = { { .Absorbs = 0.5f } } }, {}, errors);
    std::optional<RoomSound> after;
    for (std::uint32_t frame = 0; frame < AcousticSurvey::kSteps; ++frame)
        after = listener.Follow(zones, materials, ears);
    ASSERT_TRUE(after);
    EXPECT_LT(after->RingSeconds, first->RingSeconds * 0.5f);
}

TEST(ListenerRoom, InsideAPlacedRoomItIsWhatThatSaysAndOutsideWhatWasMeasured)
{
    AcousticZones zones;
    PutRoom(zones, ZoneId{ 1 }, Vec3d::Zero(), { 6.0f, 3.0f, 6.0f });
    ListenerRoom listener;
    const Vec3d ears(3.0f, 1.6f, 3.0f);
    const auto measured = listener.Follow(zones, {}, ears);
    ASSERT_TRUE(measured);

    Transform3f place = Transform3f::Identity();
    place.Position = ears;
    const Collider sensor{ .Shape = CollisionShape::MakeBox({ 1.0f, 1.0f, 1.0f }), .IsTrigger = true };
    zones.Volumes.Add({ .RingSeconds = 5.0f, .RingLevel = 0.6f, .RingHighShare = 0.2f, .EchoSeconds = 0.3f, .EchoLevel = 0.4f },
                      sensor, place);
    const RoomSound says{ .RingSeconds = 5.0f, .RingHighShare = 0.2f, .RingLevel = 0.6f, .EchoSeconds = 0.3f, .EchoLevel = 0.4f };
    EXPECT_EQ(listener.Follow(zones, {}, ears), says) << "without a step";
    EXPECT_FALSE(listener.Follow(zones, {}, ears)) << "said once";
    zones.Volumes.Clear();
    EXPECT_EQ(listener.Follow(zones, {}, ears), measured);
}

TEST(ListenerRoom, APlacedRoomIsHeldToWhatItsFieldsAllow)
{
    const RoomSound most = RoomSoundOf(
        AcousticRoom{ .RingSeconds = 99.0f, .RingLevel = 9.0f, .RingHighShare = 9.0f, .EchoSeconds = 9.0f, .EchoLevel = 9.0f });
    EXPECT_EQ(most, (RoomSound{ .RingSeconds = 10.0f, .RingHighShare = 1.0f, .RingLevel = 1.0f, .EchoSeconds = 1.0f, .EchoLevel = 1.0f }));
    const RoomSound least = RoomSoundOf(
        AcousticRoom{ .RingSeconds = -1.0f, .RingLevel = -1.0f, .RingHighShare = -1.0f, .EchoSeconds = -1.0f, .EchoLevel = -1.0f });
    EXPECT_EQ(least, (RoomSound{ .RingHighShare = 0.0f }));
}

TEST(ListenerRoom, APlacedRoomNeedsNoCookedAcoustics)
{
    AcousticZones zones;
    zones.Volumes.Add(AcousticRoom{ .RingSeconds = 3.0f },
                      { .Shape = CollisionShape::MakeBox({ 1.0f, 1.0f, 1.0f }), .IsTrigger = true }, Transform3f::Identity());
    ListenerRoom listener;
    const auto inside = listener.Follow(zones, {}, {});
    ASSERT_TRUE(inside);
    EXPECT_FLOAT_EQ(inside->RingSeconds, 3.0f);
}
