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
using far_places::HallDoorBeside;
using far_places::PlaceOut;

namespace
{
    constexpr double kGameTick = 1.0 / 60.0;
    constexpr int kBolts = 120;
    constexpr int kYawsInASpread = 5;

    // Degrees off head on, spread evenly over a volley's bolts.
    struct YawSpread
    {
        float LeastDegrees;
        float MostDegrees;
    };

    constexpr YawSpread kEitherSideOfHeadOn{ -40.0f, 40.0f };
    constexpr YawSpread kObliquely{ 60.0f, 80.0f };

    Transform3f Standing(const Vec3d& at, const Quatf& facing) { return Transform3f{ at, facing, Vec3d::One() }; }

    // Both doors flat on walls.
    struct FarDoors : BoltThroughLink
    {
        FarDoors(const Facing& facing, const Vec3d& roomDoor, const Vec3d& hallDoor, float metresPerSecond)
            : BoltThroughLink(Standing(roomDoor, facing.RoomRotation), Standing(hallDoor, facing.HallRotation),
                              DoorCollision::Met, kGameTick)
            , Faces(facing)
            , RoomDoor(roomDoor)
            , HallDoor(hallDoor)
        {
            AddWallBehind(RoomDoor, Faces.RoomRotation);
            AddWallBehind(HallDoor, Faces.HallRotation);
            BuildSets();
            Bolt([=](Projectile& projectile) {
                projectile.Speed = metresPerSecond;
                projectile.Radius = 0.05f;
            });
        }

        void AddWallBehind(const Vec3d& at, const Quatf& facing)
        {
            (void)Box(at + facing.RotateVector(Vec3d::Backward()) * 0.25f, Vec3d(6.0f, 6.0f, 0.25f), facing);
        }

        void AddWindowFacingTheHallDoor(float ahead, const Vec2d& half)
        {
            constexpr PersistentEntityId kHallWindow{ 0x60 };
            constexpr PersistentEntityId kFarWindow{ 0x61 };
            const Vec3d at = HallDoor + Faces.HallRotation.RotateVector(Vec3d(0.0f, 0.0f, -ahead));
            const Quatf back = Faces.HallRotation * Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(180.0f));
            ZoneImportError error;
            EXPECT_TRUE(ImportPackageIntoPartition(
                Entities(), Zones.Schema,
                ZoneWith({ { kHallWindow, Standing(at, back), half },
                           { kFarWindow, Standing(HallDoor + Vec3d(30.0f, 0.0f, 0.0f), Quatf::Identity()), half } }),
                Zones.PartitionOf(kHall), ZoneStateScope{}, &error))
                << error.Message;
            Zones.Author({ Link(LinkId{ 0xe9 }, kHall, kHallWindow, kHall, kFarWindow) });
            Zones.Resolve();
            AddWallBehind(at, back);
            BuildSets();
        }

        // The shot's `index` chooses how far past the room's door its second tick ends, from `least`
        // metres to `most`, and how far off head on it is aimed.
        std::vector<EntityId> Volley(float tickMetres, float least, float most, const YawSpread& yaws)
        {
            std::vector<EntityId> bolts;
            for (int index = 0; index < kBolts; ++index)
            {
                const float yawStep = static_cast<float>(index % kYawsInASpread) / (kYawsInASpread - 1);
                const float yaw = ToRadians(yaws.LeastDegrees + (yaws.MostDegrees - yaws.LeastDegrees) * yawStep);
                const Vec3d direction =
                    Faces.RoomRotation.RotateVector(Vec3d(std::sin(yaw), 0.1f, std::cos(yaw)).Normalized());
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

    // A window in front of the hall's door catches what the first tick had left over.
    struct Window
    {
        float AheadMetres;
        Vec2d Half;
    };

    void ExpectBoltsReachingASecondDoorCrossItOnTheNext(const Facing& facing, const YawSpread& yaws,
                                                        const Window& window, float speed)
    {
        const float tick = speed * static_cast<float>(kGameTick);
        for (const float metres : kMetresOut)
            for (int variant = 0; variant < far_places::VariantsAt(metres, 4); ++variant)
            {
                const Vec3d roomDoor = PlaceOut(metres, variant);
                FarDoors doors(facing, roomDoor, HallDoorBeside(-roomDoor), speed);
                doors.AddWindowFacingTheHallDoor(window.AheadMetres, window.Half);
                const std::vector<EntityId> bolts = doors.Volley(tick, 0.0f, tick, yaws);
                doors.Ticks(4);
                for (std::size_t index = 0; index < bolts.size(); ++index)
                {
                    const std::string what = std::format("{} m out, place {}, bolt {}", metres, variant, index);
                    EXPECT_TRUE(doors.Flying(bolts[index])) << what << " struck a wall across an opening";
                    EXPECT_EQ(RelocationSerialOf(doors.Entities(), bolts[index]), 2u) << what;
                }
            }
    }
}

// Every bolt's tick ends within millimetres of a door's plane, one side of the link or the other.
TEST_P(FarProjectile, ABoltWhoseTickEndsAtADoorFliesOn)
{
    constexpr float speed = 8.0f;
    for (const float metres : kMetresOut)
        for (int variant = 0; variant < far_places::VariantsAt(metres, 4); ++variant)
        {
            const Vec3d roomDoor = PlaceOut(metres, variant);
            FarDoors doors(GetParam(), roomDoor, HallDoorBeside(-roomDoor), speed);
            const std::vector<EntityId> bolts =
                doors.Volley(speed * static_cast<float>(kGameTick), -0.002f, 0.004f, kEitherSideOfHeadOn);
            doors.Ticks(4);
            for (std::size_t index = 0; index < bolts.size(); ++index)
            {
                const std::string what = std::format("{} m out, place {}, bolt {}", metres, variant, index);
                EXPECT_TRUE(doors.Flying(bolts[index])) << what << " struck a wall across an opening";
                EXPECT_EQ(RelocationSerialOf(doors.Entities(), bolts[index]), 1u) << what;
            }
        }
}

TEST_P(FarProjectile, ABoltReachingASecondDoorInTheSameTickCrossesItOnTheNext)
{
    ExpectBoltsReachingASecondDoorCrossItOnTheNext(GetParam(), kEitherSideOfHeadOn, { 0.3f, Vec2d{ 1.0f, 2.0f } }, 60.0f);
}

// Fast and through a wide window: it crosses the hall's door sideways, and the window's ends must match.
TEST_P(FarProjectile, ABoltReachingASecondDoorObliquelyCrossesItOnTheNext)
{
    ExpectBoltsReachingASecondDoorCrossItOnTheNext(GetParam(), kObliquely, { 0.3f, Vec2d{ 4.0f, 2.0f } }, 240.0f);
}

INSTANTIATE_TEST_SUITE_P(EveryWayUp, FarProjectile, ::testing::ValuesIn(far_places::Facings()),
                         [](const auto& facing) { return std::string(facing.param.Name); });
