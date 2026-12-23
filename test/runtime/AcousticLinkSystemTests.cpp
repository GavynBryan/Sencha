#include "../support/AcousticBaking.h"
#include "../support/LinkedZonesFixture.h"

#include <spatial/acoustic/AcousticLinkSystem.h>
#include <spatial/acoustic/AcousticMaterials.h>
#include <spatial/acoustic/AcousticQuery.h>
#include <spatial/acoustic/ZoneAcoustics.h>

#include <gtest/gtest.h>

#include <algorithm>

using namespace WalledRooms;
using namespace linked_zones;

namespace
{
constexpr ZoneId kHere{ 0x81 };
constexpr ZoneId kFarOff{ 0x82 };
constexpr PersistentEntityId kEndHere{ 0x10 };
constexpr PersistentEntityId kEndFarOff{ 0x20 };
constexpr Vec3d kAway(500.0f, 0.0f, 0.0f);

LoadedAcousticZone RoomAt(const Vec3d& corner)
{
    Level level;
    AddShell(level, { kRoom, kHeight, kRoom });
    level.Move(corner);
    return { .Zone = Bake(level).Zone, .SurfaceTags = {}, .Ways = {}, .Joins = {} };
}
} // namespace

TEST(AcousticLinkSystem, AnAuthoredLinkCarriesSoundForAsLongAsBothItsZonesAreHere)
{
    LinkedZones runtime;
    AcousticZones& zones = runtime.Entities().AddResource<AcousticZones>();
    AcousticLinkSystem system;
    AcousticQuery query;
    const auto isHeardByLink = [&] {
        runtime.Resolve();
        system.Update(runtime.Entities());
        query.StandAt(zones, { 4.0f, 1.6f, 3.0f });
        return std::ranges::any_of(query.Ask(kAway + Vec3d(2.0f, 1.6f, 3.0f), {}),
                                   [](const AcousticArrival& arrival) { return arrival.Route.PassesLink; });
    };
    // Each looks into its own room: forward is -Z before the turn.
    const Vec2d half{ 0.5f, 1.05f };
    const auto importFarOff = [&] {
        runtime.Import(kFarOff, ZoneWith({ { kEndFarOff, At(kAway + Vec3d(0.0f, 1.05f, 3.0f), -90.0f), half } }));
        zones.Put(kFarOff, RoomAt(kAway), {});
    };
    runtime.Author({ Link(LinkId{ 0xe1 }, kHere, kEndHere, kFarOff, kEndFarOff) });
    runtime.Import(kHere, ZoneWith({ { kEndHere, At({ kRoom, 1.05f, 3.0f }, 90.0f), half } }));
    zones.Put(kHere, RoomAt({}), {});
    EXPECT_FALSE(isHeardByLink());
    importFarOff();
    EXPECT_TRUE(isHeardByLink());

    const std::uint64_t joined = zones.Version();
    EXPECT_TRUE(isHeardByLink());
    EXPECT_EQ(zones.Version(), joined) << "nothing is joined or walked again while nothing changes";

    zones.Put(kFarOff, RoomAt(kAway), {});
    EXPECT_TRUE(isHeardByLink()) << "a zone cooked and loaded again";
    ASSERT_TRUE(runtime.Runtime.RequestDetach(kFarOff));
    runtime.FinishResidency();
    zones.Remove(kFarOff);
    EXPECT_FALSE(isHeardByLink());
    importFarOff();
    EXPECT_TRUE(isHeardByLink());
}

TEST(AcousticLinkSystem, WithoutLinksNothingIsWalkedAgain)
{
    LinkedZones runtime;
    AcousticZones& zones = runtime.Entities().AddResource<AcousticZones>();
    zones.Put(kHere, RoomAt({}), {});
    const std::uint64_t before = zones.Version();
    runtime.Resolve();
    AcousticLinkSystem{}.Update(runtime.Entities());
    EXPECT_EQ(zones.Version(), before);
}
