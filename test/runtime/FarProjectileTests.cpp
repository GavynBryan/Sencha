// Bolts through a link as far out as docs/zone/links.md, "Far from the world's origin", promises.

#include "../support/FarPlaces.h"
#include "BoltThroughLink.h"

#include <world/relocation/RelocationSerial.h>
#include <zone/ZonePackageImporter.h>

#include <cmath>
#include <format>
#include <string>
#include <vector>

using namespace bolt_through_link;
using far_places::Facing;
using far_places::PlaceOut;

namespace
{
    constexpr double kGameTick = 1.0 / 60.0;
    constexpr int kBolts = 120;

    Transform3f Standing(const Vec3d& at, const Quatf& facing) { return Transform3f{ at, facing, Vec3d::One() }; }

    // Both doors flat on walls, at `out` and opposite it.
    struct FarDoors : BoltThroughLink
    {
        FarDoors(const Facing& facing, const Vec3d& out, float metresPerSecond)
            : BoltThroughLink(Standing(out, facing.Room), Standing(HallDoorFor(out), facing.Hall), true, kGameTick)
            , Faces(facing)
            , RoomDoor(out)
            , HallDoor(HallDoorFor(out))
        {
            AddWallBehind(RoomDoor, Faces.Room);
            AddWallBehind(HallDoor, Faces.Hall);
            BuildSets();
            Bolt([=](Projectile& projectile) {
                projectile.Speed = metresPerSecond;
                projectile.Radius = 0.05f;
            });
        }

        static Vec3d HallDoorFor(const Vec3d& out) { return Vec3d(40.0f, 0.0f, 0.0f) - out; }

        void AddWallBehind(const Vec3d& at, const Quatf& facing)
        {
            (void)Box(at + facing.RotateVector(Vec3d::Backward()) * 0.25f, Vec3d(6.0f, 6.0f, 0.25f), facing);
        }

        void AddWindowFacingTheHallDoor(float ahead)
        {
            constexpr PersistentEntityId kHallWindow{ 0x60 };
            constexpr PersistentEntityId kFarWindow{ 0x61 };
            const Vec3d at = HallDoor + Faces.Hall.RotateVector(Vec3d(0.0f, 0.0f, -ahead));
            const Quatf back = Faces.Hall * Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(180.0f));
            ZoneImportError error;
            EXPECT_TRUE(ImportPackageIntoPartition(
                Entities(), Zones.Schema,
                ZoneWith({ { kHallWindow, Standing(at, back) },
                           { kFarWindow, Standing(HallDoor + Vec3d(30.0f, 0.0f, 0.0f), Quatf::Identity()) } }),
                Zones.PartitionOf(kHall), ZoneStateScope{}, &error))
                << error.Message;
            Zones.Author({ Link(LinkId{ 0xe9 }, kHall, kHallWindow, kHall, kFarWindow) });
            Zones.Resolve();
            AddWallBehind(at, back);
            BuildSets();
        }

        // Bolts aimed up to 40 degrees off head on, the shot's `index` choosing how far past the
        // room's door its second tick ends, from `least` metres to `most`.
        std::vector<EntityId> Volley(float tickMetres, float least, float most)
        {
            std::vector<EntityId> bolts;
            for (int index = 0; index < kBolts; ++index)
            {
                const float yaw = ToRadians(-40.0f + 20.0f * static_cast<float>(index % 5));
                const Vec3d direction =
                    Faces.Room.RotateVector(Vec3d(std::sin(yaw), 0.1f, std::cos(yaw)).Normalized());
                const float past = least + (most - least) * static_cast<float>(index) / static_cast<float>(kBolts);
                bolts.push_back(Launch(RoomDoor - direction * (2.0f * tickMetres - past), {}, direction));
            }
            return bolts;
        }

        Facing Faces;
        Vec3d RoomDoor;
        Vec3d HallDoor;
    };

    struct FarProjectile : ::testing::TestWithParam<Facing>
    {
    };

    constexpr std::array<float, 5> kMetresOut{ 0.0f, 200.0f, 2000.0f, 4000.0f, 8000.0f };
}

// Every bolt's tick ends within millimetres of a door's plane, one side of the link or the other.
TEST_P(FarProjectile, ABoltWhoseTickEndsAtADoorFliesOn)
{
    for (const float metres : kMetresOut)
        for (int which = 0; which < 4; ++which)
        {
            constexpr float speed = 8.0f;
            FarDoors doors(GetParam(), PlaceOut(metres, which), speed);
            const std::vector<EntityId> bolts =
                doors.Volley(speed * static_cast<float>(kGameTick), -0.002f, 0.004f);
            doors.Ticks(4);
            for (std::size_t index = 0; index < bolts.size(); ++index)
            {
                const std::string what = std::format("{} m out, place {}, bolt {}", metres, which, index);
                EXPECT_TRUE(doors.Flying(bolts[index])) << what << " struck a wall across an opening";
                EXPECT_EQ(RelocationSerialOf(doors.Entities(), bolts[index]), 1u) << what;
            }
        }
}

TEST_P(FarProjectile, ABoltReachingASecondDoorInTheSameTickCrossesItOnTheNext)
{
    for (const float metres : kMetresOut)
        for (int which = 0; which < 4; ++which)
        {
            constexpr float speed = 60.0f;
            constexpr float tick = speed * static_cast<float>(kGameTick);
            FarDoors doors(GetParam(), PlaceOut(metres, which), speed);
            doors.AddWindowFacingTheHallDoor(0.3f);
            const std::vector<EntityId> bolts = doors.Volley(tick, 0.0f, tick);
            doors.Ticks(4);
            for (std::size_t index = 0; index < bolts.size(); ++index)
            {
                const std::string what = std::format("{} m out, place {}, bolt {}", metres, which, index);
                EXPECT_TRUE(doors.Flying(bolts[index])) << what << " struck a wall across an opening";
                EXPECT_EQ(RelocationSerialOf(doors.Entities(), bolts[index]), 2u) << what;
            }
        }
}

INSTANTIATE_TEST_SUITE_P(EveryWayUp, FarProjectile, ::testing::ValuesIn(far_places::Facings()),
                         [](const auto& facing) { return std::string(facing.param.Name); });
