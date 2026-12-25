// A shot falls towards the floor of whoever fired it. A link that carries gravity turns that with the shot, and one
// that preserves it leaves it (docs/gameplay/projectiles.md, "Which way it falls").

#include "../support/AngleBetween.h"
#include "../support/TurnedUps.h"
#include "BoltThroughLink.h"
#include "GravityFrameChecks.h"

#include <abilities/AbilityCueLog.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <math/geometry/3d/RigidMapping.h>
#include <world/GravityFrameChanges.h>
#include <world/relocation/RelocationSerial.h>
#include <zone/CrossingAdmission.h>

#include <gtest/gtest.h>

#include <string>
#include <utility>
#include <vector>

using namespace bolt_through_link;

namespace
{
// Metres and metres per second, over a flight of some ten metres.
constexpr float kRounding = 1.0e-3f;
constexpr float kRoundingRadians = 1.0e-3f;
constexpr float kDefaultPull = WorldGravity{}.Strength;
const Vec3d kFarFromBothDoors(0.0f, 300.0f, 0.0f);
const Vec3d kUpAndAcross = Vec3d(0.3f, 0.5f, 1.0f).Normalized();

Quatf HalfRound() { return Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(180.0f)); }

struct Shots : BoltThroughLink
{
    explicit Shots(const Transform3f& roomDoor = At(Vec3d(0.0f, 1.0f, 0.0f)),
                   const Transform3f& hallDoor = At(Vec3d(40.0f, 1.0f, 0.0f), 180.0f),
                   LinkGravity gravity = LinkGravity::Preserved, DoorCollision collision = DoorCollision::Ignored)
        : BoltThroughLink(roomDoor, hallDoor, collision, kDt, gravity)
    {
        Fall(1.0f);
    }

    void Fall(float gravityScale, float speed = 10.0f)
    {
        Bolt([=](Projectile& projectile) {
            projectile.GravityScale = gravityScale;
            projectile.Speed = speed;
            projectile.Lifetime = 30.0f;
        });
    }

    void StandShooter(const Quatf& ground)
    {
        if (!Entities().HasComponent<GravityFrame>(Shooter))
            Entities().AddComponent<GravityFrame>(Shooter, GravityFrame{});
        ASSERT_TRUE(SetGravityFrame(Entities(), Shooter, ground, { "test" }));
    }

    EntityId Scattered(const Vec3d& origin, const Vec3d& direction)
    {
        return System->Launch(ProjectileLaunch{ .Prefab = Prefab,
                                                .Instigator = Shooter,
                                                .Origin = origin,
                                                .Direction = direction,
                                                .Tick = TickIndex + 1,
                                                .SpreadDegrees = 8.0f,
                                                .Seed = 77 });
    }

    Transform3f Pose(EntityId shot) { return std::as_const(Entities()).TryGet<LocalTransform>(shot)->Value; }
    Vec3d Velocity(EntityId shot) { return std::as_const(Entities()).TryGet<ProjectileMotion>(shot)->Velocity; }
    GravityFrame Frame(EntityId entity) { return GravityFrameOf(Entities(), entity); }
    bool HasFrame(EntityId shot) { return Entities().HasComponent<GravityFrame>(shot); }
    std::uint32_t Crossings(EntityId shot) { return RelocationSerialOf(Entities(), shot); }
};

void ExpectNear(const Vec3d& actual, const Vec3d& expected)
{
    EXPECT_LT((actual - expected).Magnitude(), kRounding) << actual << " and not " << expected;
}

// One tick of a shot nothing touches: it gains a tick's fall along `down` and nothing else.
void ExpectTickFalls(Shots& shots, EntityId shot, const Vec3d& down)
{
    const Vec3d velocity = shots.Velocity(shot);
    const Vec3d position = shots.Pose(shot).Position;
    const float dt = static_cast<float>(kDt);
    const Vec3d gained = down * (kDefaultPull * dt);
    shots.Tick();
    ExpectNear(shots.Velocity(shot), velocity + gained);
    ExpectNear(shots.Pose(shot).Position, position + (velocity + gained * 0.5f) * dt);
}

// Two rooms, each standing on its own turn of the world, and a door upright in each.
struct Rooms
{
    std::string Name;
    Quatf Room;
    Quatf Hall;

    [[nodiscard]] Transform3f RoomDoor() const { return { Vec3d(0.0f, 1.0f, 0.0f), Room, Vec3d::One() }; }
    [[nodiscard]] Transform3f HallDoor() const { return { Vec3d(40.0f, 1.0f, 0.0f), Hall * HalfRound(), Vec3d::One() }; }
};

std::vector<Rooms> EveryRooms()
{
    const Quatf floor = Quatf::Identity();
    std::vector<Rooms> rooms;
    for (const TurnedUp& wall : TurnsOntoAnything())
    {
        rooms.push_back({ "floor " + wall.Name, floor, wall.Rotation });
        rooms.push_back({ "back to the floor from " + wall.Name, wall.Rotation, floor });
    }
    rooms.push_back({ "wall to wall", TurnedByDegrees(90.0f, 0.0f, 0.0f), TurnedByDegrees(0.0f, 0.0f, 90.0f) });
    rooms.push_back({ "wall to ceiling", TurnedByDegrees(0.0f, 0.0f, -90.0f), TurnedByDegrees(180.0f, 0.0f, 0.0f) });
    return rooms;
}

// Into `door` from 4.5 m in front of it, by somebody on the floor it is upright on.
struct IntoADoor
{
    Vec3d Origin;
    Vec3d Direction;
    // A lane beside the door, where a shot meets no opening.
    Vec3d Aside;
};

IntoADoor Into(const Transform3f& door)
{
    return { .Origin = door.TransformPoint(Vec3d(0.0f, 0.8f, -4.5f)),
             .Direction = door.Rotation.RotateVector(Vec3d(0.0f, 0.0f, 1.0f)),
             .Aside = door.Rotation.RotateVector(Vec3d(100.0f, 0.0f, 0.0f)) };
}
} // namespace

TEST(ProjectileGravity, FiredFromAWallOrTheCeilingItsArcAndItsRollAreTheFloorsTurned)
{
    Shots floor;
    const EntityId onTheFloor = floor.Scattered(kFarFromBothDoors, kUpAndAcross);
    floor.Ticks(20);
    ASSERT_FALSE(floor.HasFrame(onTheFloor));
    ASSERT_LT(floor.Pose(onTheFloor).Position.Y, kFarFromBothDoors.Y - 5.0f) << "it has come down again";
    for (const TurnedUp& ground : TurnsOntoAnything())
    {
        SCOPED_TRACE(ground.Name);
        Shots shots;
        shots.StandShooter(ground.Rotation);
        const GravityFrame frame = shots.Frame(shots.Shooter);
        const EntityId shot = shots.Scattered(kFarFromBothDoors, FrameToWorld(frame, kUpAndAcross));
        EXPECT_TRUE(SameFrameBytes(shots.Frame(shot), frame));
        shots.Ticks(20);
        ExpectNear(shots.Pose(shot).Position - kFarFromBothDoors,
                   FrameToWorld(frame, floor.Pose(onTheFloor).Position - kFarFromBothDoors));
        ExpectNear(shots.Velocity(shot), FrameToWorld(frame, floor.Velocity(onTheFloor)));
        EXPECT_LT(AngleBetween(shots.Pose(shot).Rotation, FrameToWorld(frame, floor.Pose(onTheFloor).Rotation)),
                  kRoundingRadians);
    }
}

TEST(ProjectileGravity, AStraightShotFromAWallFliesStraightAndStillKnowsItsFloor)
{
    for (const TurnedUp& ground : TurnsOntoAnything())
    {
        SCOPED_TRACE(ground.Name);
        Shots shots;
        shots.Fall(0.0f);
        shots.StandShooter(ground.Rotation);
        const EntityId shot = shots.Launch(kFarFromBothDoors, {}, kUpAndAcross);
        shots.Ticks(20);
        ExpectNear(shots.Pose(shot).Position, kFarFromBothDoors + kUpAndAcross * 20.0f);
        EXPECT_TRUE(SameFrameBytes(shots.Frame(shot), shots.Frame(shots.Shooter)));
    }
}

TEST(ProjectileGravity, WhoFallsAsTheWorldDoesGivesAShotNoFrame)
{
    Shots shots;
    const auto fallsToTheWorldsFloorWithNoFrame = [&](const char* who) {
        SCOPED_TRACE(who);
        const EntityId shot = shots.Launch(kFarFromBothDoors);
        EXPECT_FALSE(shots.HasFrame(shot));
        ExpectTickFalls(shots, shot, -Vec3d::Up());
    };
    fallsToTheWorldsFloorWithNoFrame("one without a frame");
    shots.StandShooter(Quatf::Identity());
    fallsToTheWorldsFloorWithNoFrame("one whose frame turns nothing");
    shots.StandShooter(TurnedByDegrees(0.0f, 70.0f, 0.0f));
    fallsToTheWorldsFloorWithNoFrame("one turned about the world's up");

    const EntityId fromNobody = shots.System->Launch(
        ProjectileLaunch{ .Prefab = shots.Prefab, .Origin = kFarFromBothDoors, .Tick = shots.TickIndex + 1 });
    EXPECT_FALSE(shots.HasFrame(fromNobody));
    ExpectTickFalls(shots, fromNobody, -Vec3d::Up());
}

TEST(ProjectileGravity, AFrameItsPrefabWasGivenIsReplacedByItsLaunchers)
{
    const Quatf wall = TurnedByDegrees(0.0f, 0.0f, 90.0f);
    Shots shots;
    const AssetId prefab{ 0xB0171FFF };
    Projectile falls;
    falls.GravityScale = 1.0f;
    shots.Prefabs.Register(prefab, [&](World& world, StoragePartitionId partition) {
        const EntityId root = world.CreateEntity(partition);
        world.AddComponent<LocalTransform>(root, LocalTransform{});
        world.AddComponent<WorldTransform>(root, WorldTransform{});
        world.AddComponent<Projectile>(root, falls);
        world.AddComponent<GravityFrame>(root, GravityFrame{ StoredFrameOf(wall) });
        return std::vector<EntityId>{ root };
    });
    shots.Prefab = prefab;
    ExpectTickFalls(shots, shots.Launch(kFarFromBothDoors), -Vec3d::Up());
    shots.StandShooter(TurnedByDegrees(180.0f, 0.0f, 0.0f));
    ExpectTickFalls(shots, shots.Launch(kFarFromBothDoors), Vec3d::Up());
}

TEST(ProjectileGravity, ALauncherWhoTurnsOverBendsNoShotInTheAir)
{
    Shots shots;
    const EntityId fromTheFloor = shots.Launch(kFarFromBothDoors);
    shots.StandShooter(TurnedByDegrees(0.0f, 0.0f, 90.0f));
    const Vec3d wallsDown = -UpOf(shots.Entities(), shots.Shooter);
    const EntityId fromTheWall = shots.Launch(kFarFromBothDoors + Vec3d(0.0f, 50.0f, 0.0f));
    shots.StandShooter(TurnedByDegrees(180.0f, 0.0f, 0.0f));
    ExpectTickFalls(shots, fromTheFloor, -Vec3d::Up());
    ExpectTickFalls(shots, fromTheWall, wallsDown);
}

TEST(ProjectileGravity, ThroughALinkThatCarriesItItsWholeArcIsCarried)
{
    for (const Rooms& rooms : EveryRooms())
        for (const DockSide entered : { DockSide::A, DockSide::B })
        {
            SCOPED_TRACE(rooms.Name + (entered == DockSide::A ? "" : ", the other way"));
            Shots shots(rooms.RoomDoor(), rooms.HallDoor(), LinkGravity::Carried);
            const ResolvedLink& link = shots.Zones.Links().Active().front();
            const Transform3f& mapping = MappingFrom(link, entered);
            shots.StandShooter(entered == DockSide::A ? rooms.Room : rooms.Hall);
            const GravityFrame before = shots.Frame(shots.Shooter);
            const IntoADoor way = Into(entered == DockSide::A ? rooms.RoomDoor() : rooms.HallDoor());
            const EntityId shot = shots.Launch(way.Origin, {}, way.Direction);
            const EntityId beside = shots.Launch(way.Origin + way.Aside, {}, way.Direction);
            EXPECT_EQ(shots.HasFrame(shot), !FallsAsTheWorldDoes(before));

            shots.Ticks(9);
            ASSERT_EQ(shots.Crossings(shot), 1u);
            ASSERT_EQ(shots.Crossings(beside), 0u);
            ExpectNear(shots.Pose(shot).Position, mapping.TransformPoint(shots.Pose(beside).Position - way.Aside));
            ExpectNear(shots.Velocity(shot), mapping.Rotation.RotateVector(shots.Velocity(beside)));
            const GravityFrame after = CarriedGravityFrame(before, mapping.Rotation);
            EXPECT_TRUE(SameFrameBytes(shots.Frame(shot), after));
            EXPECT_TRUE(shots.HasFrame(shot)) << "one of the two rooms is turned";
            ExpectTickFalls(shots, shot, -UpOf(after));
            EXPECT_TRUE(SameFrameBytes(shots.Frame(beside), before));
        }
}

TEST(ProjectileGravity, ThroughALinkThatPreservesItItGoesOnFallingTheWayItFell)
{
    for (const Rooms& rooms : EveryRooms())
        for (const DockSide entered : { DockSide::A, DockSide::B })
        {
            SCOPED_TRACE(rooms.Name + (entered == DockSide::A ? "" : ", the other way"));
            Shots shots(rooms.RoomDoor(), rooms.HallDoor(), LinkGravity::Preserved);
            shots.StandShooter(entered == DockSide::A ? rooms.Room : rooms.Hall);
            const GravityFrame before = shots.Frame(shots.Shooter);
            const IntoADoor way = Into(entered == DockSide::A ? rooms.RoomDoor() : rooms.HallDoor());
            const EntityId shot = shots.Launch(way.Origin, {}, way.Direction);
            shots.Ticks(5);
            ASSERT_EQ(shots.Crossings(shot), 1u);
            EXPECT_TRUE(SameFrameBytes(shots.Frame(shot), before));
            EXPECT_EQ(shots.HasFrame(shot), !FallsAsTheWorldDoes(before));
            for (int tick = 0; tick < 4; ++tick)
                ExpectTickFalls(shots, shot, -UpOf(before));
        }
}

TEST(ProjectileGravity, AnUprightDoorwayThatCarriesItGivesNoFrame)
{
    Shots shots(At(Vec3d(0.0f, 1.0f, 0.0f)), At(Vec3d(40.0f, 1.0f, 0.0f), 90.0f), LinkGravity::Carried);
    const IntoADoor way = Into(At(Vec3d(0.0f, 1.0f, 0.0f)));
    const EntityId shot = shots.Launch(way.Origin, {}, way.Direction);
    shots.Ticks(5);
    ASSERT_EQ(shots.Crossings(shot), 1u);
    EXPECT_FALSE(shots.HasFrame(shot)) << "the World's floor is still its floor";
    ExpectTickFalls(shots, shot, -Vec3d::Up());
}

TEST(ProjectileGravity, TheLinkIsRememberedAsWhatTurnedIt)
{
    const Rooms rooms{ "", Quatf::Identity(), TurnedByDegrees(0.0f, 0.0f, 90.0f) };
    Shots shots(rooms.RoomDoor(), rooms.HallDoor(), LinkGravity::Carried);
    const IntoADoor way = Into(rooms.RoomDoor());
    const EntityId shot = shots.Launch(way.Origin, {}, way.Direction);
    EXPECT_EQ(LastGravityFrameChange(shots.Entities(), shot), nullptr);
    shots.Ticks(5);
    const GravityFrameChange* change = LastGravityFrameChange(shots.Entities(), shot);
    ASSERT_NE(change, nullptr);
    EXPECT_EQ(change->Cause, "link");
    EXPECT_EQ(change->Source, shots.Zones.Links().Active().front().Link);
    EXPECT_EQ(change->UpBefore, Vec3d::Up());
}

// Whoever fired it stands still in the room it was fired in. What it strikes on the far side is struck by something
// that falls the way the shot does there.
TEST(ProjectileGravity, WhatItsImpactShowsFallsTheWayTheShotDidWhereItStruck)
{
    GameplayTagRegistry tags;
    for (const LinkGravity gravity : { LinkGravity::Preserved, LinkGravity::Carried })
        for (const Rooms& rooms : EveryRooms())
        {
            SCOPED_TRACE(rooms.Name + (gravity == LinkGravity::Carried ? ", carried" : ", preserved"));
            Shots shots(rooms.RoomDoor(), rooms.HallDoor(), gravity);
            const GameplayTagId struck = *tags.RegisterTag("cue.struck");
            shots.Bolt([&](Projectile& projectile) {
                projectile.Speed = 20.0f;
                projectile.ImpactCue = struck;
            });
            shots.Entities().AddComponent<AbilityCueLog>(shots.Shooter, AbilityCueLog{});
            shots.StandShooter(rooms.Room);
            const auto shoot = [&](const Transform3f& door, const Vec3d& wallInFront) {
                (void)shots.Box(door.TransformPoint(wallInFront), Vec3d(3.0f, 3.0f, 0.5f), door.Rotation);
                const EntityId shot = shots.Launch(rooms.RoomDoor().TransformPoint(Vec3d(0.0f, 0.5f, -3.0f)), {},
                                                   rooms.RoomDoor().Rotation.RotateVector(Vec3d(0.0f, 0.0f, 1.0f)));
                for (int tick = 0; tick < 60 && shots.Flying(shot); ++tick)
                    shots.Tick();
                EXPECT_FALSE(shots.Flying(shot));
                const AbilityCueLog& log = *std::as_const(shots.Entities()).TryGet<AbilityCueLog>(shots.Shooter);
                const AbilityCueEntry& last = log.Entries[(log.NextSeq - 1) % kAbilityCueLogCapacity];
                EXPECT_EQ(last.Cue, struck);
                ASSERT_TRUE(last.GravityFrame.has_value());
                EXPECT_TRUE(SameFrameBytes(*last.GravityFrame, shots.Frame(shot)));
                const GravityFrame shooters = shots.Frame(shots.Shooter);
                const ResolvedLink& link = *shots.Zones.Links().Find(kDoor);
                const bool wentThrough = shots.Crossings(shot) > 0;
                ExpectNear(UpOf(*last.GravityFrame), UpOf(wentThrough ? GravityFramePast(link, DockSide::A, shooters) : shooters));
            };
            shoot(rooms.HallDoor(), Vec3d(0.0f, 0.0f, -4.0f));
            shoot(rooms.RoomDoor(), Vec3d(0.0f, 0.0f, -1.5f));
        }
}

// Out of the hall's door a window faces it, which leads to a door behind where the shot set out.
TEST(ProjectileGravity, RoundALoopOfDoorwaysItFallsTheSameWayToTheByte)
{
    constexpr PersistentEntityId kHallWindow{ 0x21 };
    constexpr PersistentEntityId kRoomWindow{ 0x11 };
    constexpr int kLaps = 12;
    for (const TurnedUp& hall : TurnsOntoAnything())
        for (const TurnedUp& room : { TurnedUp{ "on the floor", Quatf::Identity() }, TurnsOntoWallsAndCeiling().front() })
        {
            SCOPED_TRACE(room.Name + ", " + hall.Name);
            const Rooms rooms{ "", room.Rotation, hall.Rotation };
            Shots shots(rooms.RoomDoor(), rooms.HallDoor(), LinkGravity::Carried);
            const Transform3f roomWindow{ rooms.RoomDoor().TransformPoint(Vec3d(0.0f, 0.0f, -8.0f)),
                                          room.Rotation * HalfRound(), Vec3d::One() };
            const Transform3f hallWindow{ rooms.HallDoor().TransformPoint(Vec3d(0.0f, 0.0f, -4.0f)), hall.Rotation,
                                          Vec3d::One() };
            ZoneImportError error;
            ASSERT_TRUE(ImportPackageIntoPartition(shots.Entities(), shots.Zones.Schema,
                                                   ZoneWith({ { kHallWindow, hallWindow }, { kRoomWindow, roomWindow } }),
                                                   shots.Zones.PartitionOf(kHall), ZoneStateScope{}, &error))
                << error.Message;
            WorldLink back = Link(LinkId{ 0xe2 }, kHall, kHallWindow, kHall, kRoomWindow);
            back.Gravity = LinkGravity::Carried;
            shots.Zones.Author({ back });
            shots.Zones.Resolve();
            ASSERT_EQ(shots.Zones.Links().Active().size(), 2u);

            shots.Fall(0.005f, 20.0f);
            shots.StandShooter(room.Rotation);
            const EntityId shot =
                shots.Launch(rooms.RoomDoor().TransformPoint(Vec3d(0.0f, 0.5f, -3.0f)), {},
                             rooms.RoomDoor().Rotation.RotateVector(Vec3d(0.0f, 0.0f, 1.0f)));
            const GravityFrame started = shots.Frame(shot);
            const GravityFrame carried =
                CarriedGravityFrame(started, shots.Zones.Links().Find(kDoor)->AToB.Rotation);
            for (int tick = 0; shots.Crossings(shot) < 2 * kLaps; ++tick)
            {
                shots.Tick();
                ASSERT_TRUE(shots.Flying(shot)) << "it went round " << tick << " ticks and missed a door";
                const bool isInTheHall = shots.Crossings(shot) % 2 == 1;
                ASSERT_TRUE(SameFrameBytes(shots.Frame(shot), isInTheHall ? carried : started)) << "tick " << tick;
            }
        }
}

// A muzzle ahead of its owner can be past an opening before they are, and one behind them short of the plane they have
// passed. The shot starts on its owner's side of the link either way: it falls as its owner does, and a solid wall the
// opening is set flat on stops it where it starts.
TEST(ProjectileGravity, FromAMuzzlePastAnOpeningItsOwnerIsNotItStaysOnItsOwnersSide)
{
    struct OwnerAtADoor
    {
        const char* Name;
        Quatf Ground;
        Transform3f Door;
        // Along the door's own axes, which it is entered along +Z of.
        Vec3d Direction;
    };
    const Rooms rooms{ "", Quatf::Identity(), TurnedByDegrees(0.0f, 0.0f, 90.0f) };
    const OwnerAtADoor goingIn{ "going in", rooms.Room, rooms.RoomDoor(), Vec3d(0.0f, 0.0f, 1.0f) };
    const OwnerAtADoor comingOut{ "coming out", rooms.Hall, rooms.HallDoor(), Vec3d(0.0f, 0.0f, -1.0f) };
    for (const OwnerAtADoor& owner : { goingIn, comingOut })
    {
        SCOPED_TRACE(owner.Name);
        const Vec3d behindTheOpening = owner.Door.TransformPoint(Vec3d(0.0f, 0.5f, 0.3f));
        const Vec3d direction = owner.Door.Rotation.RotateVector(owner.Direction);

        Shots inTheOpen(rooms.RoomDoor(), rooms.HallDoor(), LinkGravity::Carried);
        inTheOpen.StandShooter(owner.Ground);
        const EntityId flies = inTheOpen.Launch(behindTheOpening, {}, direction);
        for (int tick = 0; tick < 3; ++tick)
            ExpectTickFalls(inTheOpen, flies, -UpOf(inTheOpen.Entities(), inTheOpen.Shooter));
        EXPECT_EQ(inTheOpen.Crossings(flies), 0u);

        Shots onAWall(rooms.RoomDoor(), rooms.HallDoor(), LinkGravity::Carried, DoorCollision::Met);
        const EntityId wall =
            onAWall.Box(owner.Door.TransformPoint(Vec3d(0.0f, 0.0f, 0.5f)), Vec3d(3.0f, 3.0f, 0.5f), owner.Door.Rotation);
        onAWall.BuildSets();
        onAWall.StandShooter(owner.Ground);
        const EntityId stopped = onAWall.Launch(behindTheOpening, {}, direction);
        onAWall.Tick();
        EXPECT_FALSE(onAWall.Flying(stopped));
        EXPECT_FLOAT_EQ(onAWall.HealthOf(wall), 90.0f);
        EXPECT_EQ(onAWall.Crossings(stopped), 0u);
        ExpectNear(onAWall.Pose(stopped).Position, behindTheOpening);
    }
}
