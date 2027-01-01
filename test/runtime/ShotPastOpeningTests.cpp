// What somebody fires or aims starts on the side of an opening its origin really is, whichever side of it they are on
// (docs/zone/links.md, "Which side a shot starts on").

#include "../support/AngleBetween.h"
#include "../support/TurnedUps.h"
#include "GravityFrameChecks.h"
#include "OpeningsInWalls.h"

#include <abilities/AbilityCueLog.h>
#include <controller/AimOrigin.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <jobs/JobSystem.h>
#include <physics/components/Collider.h>
#include <physics/components/FluidVolume.h>
#include <projectile/ProjectileVerbs.h>
#include <strike/StrikeVerbs.h>
#include <world/relocation/RelocationSerial.h>
#include <world/transform/PresentationPose.h>
#include <world/transform/TransformHistory.h>
#include <zone/DisplacedEntities.h>
#include <zone/RecentLinkExits.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

using namespace openings_in_walls;

namespace
{
constexpr float kNear = 1.0e-3f;
const Transform3f kAnnexDoor = At(Vec3d(80.0f, 1.0f, 0.0f));
constexpr float kRadii[] = { 0.0f, 0.1f };
const Vec3d kGunAhead = kIn * kGunLength;
// At OpeningsInWalls' own speed.
constexpr float kFlownInATick = 10.0f * static_cast<float>(kDt);

void ExpectAt(const Vec3d& actual, const Vec3d& expected, const std::string& what = {})
{
    EXPECT_LT((actual - expected).Magnitude(), kNear) << what << ": " << actual << " and not " << expected;
}

bool SameBytes(const Vec3d& a, const Vec3d& b) { return std::memcmp(&a, &b, sizeof(Vec3d)) == 0; }

std::span<const DisplacedEntity> Displaced(OpeningsInWalls& scene)
{
    const DisplacedEntities* displaced = std::as_const(scene.Entities()).TryGetResource<DisplacedEntities>();
    return displaced != nullptr ? displaced->Entries() : std::span<const DisplacedEntity>{};
}

template <typename Check>
void AtEveryOpening(Check&& check)
{
    for (const OpeningPair& pair : EveryPairOfOpenings())
        for (const WallMadeOf wall : { WallMadeOf::ABox, WallMadeOf::AMesh })
        {
            SCOPED_TRACE(pair.Name + (wall == WallMadeOf::ABox ? ", boxes" : ", meshes"));
            check(pair, wall);
        }
}

// Slowly from the room into the hall with a long gun held along `aim`, firing and tracing every tick. Everything
// fired or traced has to meet `target`.
void WalkThroughFiring(OpeningsInWalls& scene, const Vec3d& aim, EntityId target)
{
    constexpr float kStep = 0.05f;
    // Less than a step over a whole number of them, so that none ends on the plane itself.
    constexpr float kFrom = 40 * kStep + 0.013f;
    scene.Stand(scene.RoomDoor, kFrom);
    const Vec3d offTheMiddle(0.2f, 0.3f, 0.0f);
    const Vec3d held = aim * kGunLength + offTheMiddle;
    std::vector<EntityId> struck;
    std::size_t fired = 0;
    bool through = false;
    for (float walked = 0.0f; walked < 2.0f * kFrom; walked += kStep)
    {
        ASSERT_TRUE(scene.Fire(held, aim).IsValid());
        ++fired;
        const std::optional<PhysicsTraceAnswer> trace = scene.Trace(held, aim);
        ASSERT_TRUE(trace && trace->Hit) << walked;
        EXPECT_EQ(trace->Entity, target) << walked;
        scene.TickCounting(struck);
        scene.Walk(kIn * kStep);
        if (!through && walked + kStep > kFrom)
        {
            scene.GoThrough(DockSide::A);
            through = true;
        }
    }
    ASSERT_TRUE(through);
    scene.TickCounting(struck, 20);
    EXPECT_EQ(struck.size(), fired) << "none is lost";
    EXPECT_EQ(static_cast<std::size_t>(std::ranges::count(struck, target)), fired);
}
} // namespace

TEST(ShotPastOpening, WalkingThroughSlowlyWithTheGunAheadEveryShotAndTraceLandsOnTheFarSide)
{
    AtEveryOpening([](const OpeningPair& pair, WallMadeOf wall) {
        for (const float radius : kRadii)
            for (const float speed : { 4.0f, 30.0f })
            {
                SCOPED_TRACE(std::to_string(radius) + " m, " + std::to_string(speed) + " m/s");
                OpeningsInWalls scene(pair, wall);
                scene.Shape(radius, speed);
                WalkThroughFiring(scene, kIn, scene.HallTarget);
            }
    });
}

TEST(ShotPastOpening, BackingThroughSlowlyWithTheGunBehindEveryShotAndTraceLandsOnTheNearSide)
{
    AtEveryOpening([](const OpeningPair& pair, WallMadeOf wall) {
        for (const float radius : kRadii)
            for (const float speed : { 4.0f, 30.0f })
            {
                SCOPED_TRACE(std::to_string(radius) + " m, " + std::to_string(speed) + " m/s");
                OpeningsInWalls scene(pair, wall);
                scene.Shape(radius, speed);
                WalkThroughFiring(scene, kOut, scene.RoomTarget);
            }
    });
}

TEST(ShotPastOpening, GoingInItStartsPastTheOpeningInTheZoneThatIsThere)
{
    AtEveryOpening([](const OpeningPair& pair, WallMadeOf wall) {
        OpeningsInWalls scene(pair, wall);
        scene.Stand(scene.RoomDoor, 0.5f);
        const EntityId shot = scene.Fire(kGunAhead, kIn);
        ASSERT_TRUE(shot.IsValid());
        ExpectAt(scene.Position(shot), scene.HallDoor.TransformPoint(kOut * GunsReachFrom(0.5f)),
                 "as far out as the gun reaches in");
        ExpectAt(std::as_const(scene.Entities()).TryGet<ProjectileMotion>(shot)->Velocity,
                 scene.HallDoor.Rotation.RotateVector(kOut) * 10.0f, "the way the gun points there");
        EXPECT_EQ(scene.Entities().GetEntityPartition(shot), scene.Zones.PartitionOf(kHall));
        EXPECT_TRUE(Displaced(scene).empty()) << "it is stored where it stands";
        EXPECT_EQ(RelocationSerialOf(scene.Entities(), shot), 0u);
        scene.Tick();
        ExpectAt(scene.Position(shot), scene.HallDoor.TransformPoint(kOut * (GunsReachFrom(0.5f) + kFlownInATick)),
                 "a tick further on");
    });
}

TEST(ShotPastOpening, ComingOutItStartsShortOfTheOpeningAndComesOutOnItsFirstTick)
{
    AtEveryOpening([](const OpeningPair& pair, WallMadeOf wall) {
        for (const float radius : kRadii)
        {
            OpeningsInWalls scene(pair, wall);
            scene.Shape(radius);
            scene.Stand(scene.HallDoor, 0.5f);
            const EntityId shot = scene.Fire(kGunAhead, kOut);
            ASSERT_TRUE(shot.IsValid());
            ExpectAt(scene.Position(shot), scene.RoomDoor.TransformPoint(kOut * GunsReachFrom(0.5f)), "still in the room");
            EXPECT_EQ(scene.Entities().GetEntityPartition(shot), scene.Zones.PartitionOf(kRoom));
            scene.Tick();
            ExpectAt(scene.Position(shot), scene.HallDoor.TransformPoint(kOut * (kFlownInATick - GunsReachFrom(0.5f))),
                     "out in front of them");
            ASSERT_EQ(Displaced(scene).size(), 1u);
            EXPECT_EQ(Displaced(scene)[0].Zone, kHall);
            std::vector<EntityId> struck;
            scene.TickCounting(struck, 8);
            EXPECT_EQ(struck, std::vector<EntityId>{ scene.HallTarget });
            EXPECT_EQ(RelocationSerialOf(scene.Entities(), shot), 1u) << "out once and not back";
        }
    });
}

TEST(ShotPastOpening, WhereTheFarZoneRunsNoLogicItIsStoredWithItsOwnerAndDrawnWhereItIs)
{
    OpeningsInWalls scene;
    scene.Zones.Participate(kHall, ZoneParticipation{ .Visible = true, .Physics = true });
    scene.Zones.Resolve();
    scene.Logic = StoragePartitionSet{};
    scene.Logic.Add(PersistentStoragePartition);
    scene.Logic.Add(scene.Zones.PartitionOf(kRoom));
    World& world = scene.Entities();
    const EntityId guard = world.CreateEntity(scene.Zones.PartitionOf(kRoom));
    const Transform3f pose{ scene.RoomDoor.TransformPoint(kOut * 0.5f), Quatf::Identity(), Vec3d::One() };
    world.AddComponent<LocalTransform>(guard, LocalTransform{ pose });
    world.AddComponent<WorldTransform>(guard, WorldTransform{ pose });

    const EntityId shot = scene.Launch(scene.RoomDoor.TransformPoint(kIn * 0.7f), guard, Vec3d(0.0f, 0.0f, 1.0f));
    EXPECT_EQ(world.GetEntityPartition(shot), scene.Zones.PartitionOf(kRoom));
    ASSERT_EQ(Displaced(scene).size(), 1u);
    EXPECT_EQ(Displaced(scene)[0].Entity, shot);
    EXPECT_EQ(Displaced(scene)[0].StandsIn, scene.Zones.PartitionOf(kHall));
    scene.Tick();
    ExpectAt(scene.Position(shot), scene.HallDoor.TransformPoint(kOut * 1.7f), "it flies");
}

TEST(ShotPastOpening, AMuzzleOnThePlaneIsStillOnItsOwnersSideAndItsShotGoesThrough)
{
    for (const WallMadeOf wall : { WallMadeOf::ABox, WallMadeOf::AMesh })
        for (const float radius : kRadii)
        {
            OpeningsInWalls scene({}, wall);
            scene.Shape(radius);
            scene.Stand(scene.RoomDoor, 0.5f);
            const Vec3d onThePlane = scene.RoomDoor.Position;
            const Vec3d in = scene.Toward(kIn);
            EXPECT_TRUE(scene.Start(onThePlane, in).Past.Hops().empty());
            (void)scene.Launch(onThePlane, scene.Shooter, in);
            std::vector<EntityId> struck;
            scene.TickCounting(struck, 10);
            EXPECT_EQ(struck, std::vector<EntityId>{ scene.HallTarget });

            scene.Stand(scene.HallDoor, 0.5f);
            struck.clear();
            (void)scene.Launch(scene.HallDoor.Position, scene.Shooter, scene.HallDoor.Rotation.RotateVector(kOut));
            scene.TickCounting(struck, 10);
            EXPECT_EQ(struck, std::vector<EntityId>{ scene.HallTarget }) << "out of the far one";
        }
}

TEST(ShotPastOpening, AMuzzleBesideTheOpeningStaysAndItsShotStrikesTheWall)
{
    OpeningsInWalls scene;
    for (const float radius : kRadii)
    {
        scene.Shape(radius);
        const float before = scene.HealthOf(scene.RoomWall);
        scene.Stand(scene.RoomDoor, 0.5f, Vec3d(1.5f, 0.0f, 0.0f));
        const Vec3d muzzle = scene.Muzzle(kIn * 0.7f);
        EXPECT_TRUE(SameBytes(scene.Start(muzzle, scene.Toward(kIn)).Origin, muzzle));
        const EntityId shot = scene.Fire(kIn * 0.7f, kIn);
        scene.Tick();
        EXPECT_FALSE(scene.Flying(shot));
        EXPECT_FLOAT_EQ(scene.HealthOf(scene.RoomWall), before - 10.0f);
        const std::optional<PhysicsTraceAnswer> trace = scene.Trace(kIn * 0.7f, kIn);
        ASSERT_TRUE(trace && trace->Hit);
        EXPECT_EQ(trace->Entity, scene.RoomWall);
        EXPECT_FALSE(trace->Link.IsValid());
    }
}

TEST(ShotPastOpening, ATraceSaysWhichLinkItsHitIsPastAndNoneForAHitOnItsOwnSide)
{
    OpeningsInWalls scene;
    scene.Stand(scene.RoomDoor, 0.5f);
    const std::optional<PhysicsTraceAnswer> in = scene.Trace(kGunAhead, kIn);
    ASSERT_TRUE(in && in->Hit);
    EXPECT_EQ(in->Link, scene.Door().Link);
    ExpectAt(in->Point, scene.HallDoor.TransformPoint(kOut * OpeningsInWalls::kTargetFace), "on the far target");

    scene.Stand(scene.HallDoor, 0.5f);
    const std::optional<PhysicsTraceAnswer> out = scene.Trace(kGunAhead, kOut);
    ASSERT_TRUE(out && out->Hit);
    EXPECT_EQ(out->Entity, scene.HallTarget);
    EXPECT_FALSE(out->Link.IsValid()) << "it went through and came back to where they stand";
}

TEST(ShotPastOpening, ATraceFindsTheSurfaceOfAFluidPastTheOpening)
{
    OpeningsInWalls scene({ .Name = "wall to ceiling", .Hall = Turned(-90.0f, 0.0f) });
    World& world = scene.Entities();
    const auto addPool = [&](const Vec3d& position) {
        const EntityId pool = world.CreateEntity(PersistentStoragePartition);
        const CollisionShape box = CollisionShape::MakeBox(Vec3d(2.0f, 1.0f, 2.0f));
        world.AddComponent<LocalTransform>(pool, LocalTransform{ At(position) });
        world.AddComponent<WorldTransform>(pool, WorldTransform{ At(position) });
        world.AddComponent<Collider>(pool, Collider{ .Shape = box, .IsTrigger = true });
        world.AddComponent<FluidVolume>(pool, FluidVolume{});
        BodyDesc body;
        body.Shape = box;
        body.Position = position;
        body.Layer = CollisionLayer::Trigger;
        body.IsTrigger = true;
        body.UserData = PackEntity(pool);
        EXPECT_TRUE(scene.Physics.AddBody(body).IsValid());
        return pool;
    };
    const EntityId pool = addPool(Vec3d(40.0f, -2.0f, 0.0f));
    (void)addPool(Vec3d(40.0f, 2.0f, 0.0f));

    for (const float ahead : { 0.5f, 2.0f })
    {
        scene.Stand(scene.RoomDoor, ahead);
        const std::optional<PhysicsTraceAnswer> met = scene.Trace(kGunAhead, kIn, TraceTriggers::Fluids);
        ASSERT_TRUE(met && met->Hit);
        EXPECT_EQ(met->Entity, pool);
        EXPECT_EQ(met->Link, scene.Door().Link);
        ExpectAt(met->Point, Vec3d(40.0f, -1.0f, 0.0f), "on the surface past the opening");
        EXPECT_EQ(met->Up, Vec3d::Up());
    }

    scene.Stand(scene.RoomDoor, 0.5f);
    const std::optional<PhysicsTraceAnswer> back = scene.Trace(kGunAhead, kOut, TraceTriggers::Fluids);
    ASSERT_TRUE(back && back->Hit);
    EXPECT_EQ(back->Entity, scene.RoomTarget) << "it left by the opening, short of the pool above the ceiling";
}

TEST(ShotPastOpening, AnOverlapHeldPastTheOpeningFindsWhatIsThere)
{
    OpeningsInWalls scene;
    const EntityId there = scene.Box(scene.HallDoor.TransformPoint(kOut * 1.0f), Vec3d(0.1f, 0.1f, 0.1f));
    scene.Stand(scene.RoomDoor, 0.5f);
    const PhysicsQueryOperations queries(scene.Physics, scene.Entities(), &scene.Sets);
    const std::vector<EntityId> found = queries.Overlap(scene.Muzzle(kIn * 1.5f), 0.3f, scene.Shooter);
    EXPECT_EQ(found, std::vector<EntityId>{ there });
}

TEST(ShotPastOpening, WhereItsOwnerMayNotGoInTheShotStrikesTheWall)
{
    const auto strikesTheWall = [](OpeningsInWalls& scene) {
        scene.Stand(scene.RoomDoor, 0.2f);
        const Vec3d held = kIn * 0.3f;
        EXPECT_TRUE(scene.Start(scene.Muzzle(held), scene.Toward(kIn)).Past.Hops().empty());
        const EntityId shot = scene.Fire(held, kIn);
        scene.Tick();
        EXPECT_FALSE(scene.Flying(shot));
        EXPECT_FLOAT_EQ(scene.HealthOf(scene.RoomWall), 90.0f);
        EXPECT_EQ(scene.Trace(held, kIn)->Entity, scene.RoomWall);
    };
    {
        SCOPED_TRACE("one that lets nobody in");
        OpeningsInWalls scene({}, WallMadeOf::ABox, DockDirectionBToA);
        strikesTheWall(scene);
    }
    {
        SCOPED_TRACE("a far zone with no physics");
        OpeningsInWalls scene;
        scene.Zones.Participate(kHall, ZoneParticipation{ .Visible = true, .Logic = true });
        scene.Zones.Resolve();
        strikesTheWall(scene);
    }
    {
        SCOPED_TRACE("a link whose local collision is not built");
        OpeningsInWalls scene;
        scene.Sets.Reconcile({});
        strikesTheWall(scene);
    }
}

// The way back in is closed to them, and the muzzle is behind it still.
TEST(ShotPastOpening, OutOfAnEndThatLetsNobodyInAShotStillComesOutBehindItsOwner)
{
    OpeningsInWalls scene({}, WallMadeOf::ABox, DockDirectionAToB);
    scene.Stand(scene.RoomDoor, -0.3f);
    scene.GoThrough(DockSide::A);
    ExpectAt(scene.ShooterPose().Position, scene.HallDoor.TransformPoint(kOut * 0.3f));
    // Turned about by the doorway: what they hold out behind them points back at it.
    const Vec3d behind = kOut * 0.8f;
    const EntityId shot = scene.Fire(behind, kIn);
    std::vector<EntityId> struck;
    scene.TickCounting(struck, 10);
    EXPECT_EQ(RelocationSerialOf(scene.Entities(), shot), 1u);
    EXPECT_EQ(struck, std::vector<EntityId>{ scene.HallTarget });
    EXPECT_EQ(scene.Trace(behind, kIn)->Entity, scene.HallTarget);

    scene.Entities().GetResource<RecentLinkExits>().Forget(scene.Shooter);
    EXPECT_EQ(scene.Trace(behind, kIn)->Entity, scene.HallWall) << "to anybody who did not come out of it, it is wall";
}

TEST(ShotPastOpening, OnlyWhatItsOwnerCouldBeHoldingIsTakenThrough)
{
    OpeningsInWalls scene;
    scene.Stand(scene.RoomDoor, 1.0f);
    const Vec3d in = scene.Toward(kIn);
    EXPECT_EQ(scene.Start(scene.Muzzle(kIn * (kHeldOriginReach - 0.01f)), in).Past.Hops().size(), 1u);
    const Vec3d chosen = scene.Muzzle(kIn * (kHeldOriginReach + 0.01f));
    const RayStart stays = scene.Start(chosen, in);
    EXPECT_TRUE(stays.Past.Hops().empty());
    EXPECT_TRUE(SameBytes(stays.Origin, chosen));

    const Vec3d past = scene.Muzzle(kGunAhead);
    const RayStart nobodys = RayStartFromOwner(scene.Entities(), EntityId{}, past, in, &scene.Sets);
    EXPECT_TRUE(SameBytes(nobodys.Origin, past));
    EXPECT_TRUE(nobodys.Past.Hops().empty());
}

// An opening through a wall and out of its other side, so that what is taken through once is behind it again.
TEST(ShotPastOpening, AShotLaunchedByTheVerbGoesThroughTheOpeningOnlyOnce)
{
    BoltThroughLink scene(At(Vec3d(0.0f, 1.0f, 0.0f)), At(Vec3d(0.0f, 1.0f, 0.5f), 180.0f), DoorCollision::Ignored);
    World& world = scene.Entities();
    // Its forward is -Z, so it faces +Z and in.
    const Transform3f pose = At(Vec3d(0.0f, 1.0f, -0.5f), 180.0f);
    scene.PlaceEntity(scene.Shooter, pose);
    world.AddComponent<AimOrigin>(scene.Shooter, AimOrigin{ Vec3d(0.0f, 0.0f, -0.9f) });

    ProjectileOperations verbs(world, *scene.System);
    VerbInvocation invocation;
    invocation.Tick = 1;
    const AssetRef bolt{ AssetType::Scene, "asset://bolt.smap", scene.Prefab };
    ASSERT_EQ(verbs.Launch(invocation, scene.Shooter, bolt, std::nullopt, std::nullopt), VerbAdmission::Accepted);
    std::vector<EntityId> shots;
    std::as_const(world).ForEachComponent<ProjectileMotion>([&](EntityId shot, const ProjectileMotion&) { shots.push_back(shot); });
    ASSERT_EQ(shots.size(), 1u);
    ExpectAt(scene.Position(shots[0]), Vec3d(0.0f, 1.0f, 0.9f), "0.4 m out of the far side");
}

TEST(ShotPastOpening, OfTwoOpeningsSideBySideItGoesThroughTheOneTheGunIsIn)
{
    constexpr LinkId kBeside{ 0xe5 };
    constexpr PersistentEntityId kNearEnd{ 0x60 };
    constexpr PersistentEntityId kFarEnd{ 0x61 };
    constexpr ZoneId kAnnex{ 0x84 };
    OpeningsInWalls scene;
    scene.Zones.Import(kAnnex, ZoneWith({ { kFarEnd, kAnnexDoor } }));
    ZoneImportError error;
    ASSERT_TRUE(ImportPackageIntoPartition(scene.Entities(), scene.Zones.Schema,
                                           ZoneWith({ { kNearEnd, At(Vec3d(2.1f, 1.0f, 0.0f)) } }),
                                           scene.Zones.PartitionOf(kRoom), ZoneStateScope{}, &error))
        << error.Message;
    scene.Zones.Author({ Link(kBeside, kRoom, kNearEnd, kAnnex, kFarEnd) });
    scene.Zones.Resolve();
    scene.BuildSets();

    // Between the two, the gun first into one and then into the other.
    scene.Stand(scene.RoomDoor, 0.5f, Vec3d(1.05f, 0.0f, 0.0f));
    const RayStart left = scene.Start(scene.Muzzle(Vec3d(-0.4f, 0.0f, 0.8f)), scene.Toward(kIn));
    EXPECT_TRUE(left.Past.IsOnly({ kDoor, DockSide::A }));
    const RayStart right = scene.Start(scene.Muzzle(Vec3d(0.4f, 0.0f, 0.8f)), scene.Toward(kIn));
    EXPECT_TRUE(right.Past.IsOnly({ kBeside, DockSide::A }));
    ExpectAt(right.Origin, kAnnexDoor.TransformPoint(Vec3d(0.65f, 0.0f, -0.3f)));
    EXPECT_TRUE(scene.Start(scene.Muzzle(kIn * 0.8f), scene.Toward(kIn)).Past.Hops().empty()) << "the post between";
}

namespace
{
// Where the ray ran, stretch by stretch, comes to where it struck.
void ExpectStretchesLeadToTheHit(const OwnedRaycastHit& ray)
{
    ASSERT_TRUE(ray.Ray.Hit.Hit);
    const OwnedRayStretch& last = ray.Last();
    ExpectAt(last.End(), ray.Ray.Hit.Point, "the end of its last stretch");
    EXPECT_NEAR(ray.First.Length + (ray.Beyond ? ray.Beyond->Length : 0.0f), ray.Ray.Hit.Distance, kNear);
    EXPECT_EQ(last.PastLink, ray.Ray.Through ? ray.Ray.Through->Link : EntityId{});
}

struct RaysAtOpenings : OpeningsInWalls
{
    using OpeningsInWalls::OpeningsInWalls;

    LinkedRaycastHit Ray(const Vec3d& held, const Vec3d& aim)
    {
        const std::array<EntityId, 1> ignored{ Shooter };
        const OwnedRaycastHit ray = RaycastFromOwner(Entities(), Shooter, PhysicsQueries(Physics), &Sets, Muzzle(held),
                                                     Toward(aim), 30.0f, { .IgnoreEntities = ignored });
        ExpectStretchesLeadToTheHit(ray);
        return ray.Ray;
    }
};

// The hall has a window that faces its door, half a metre off, and leads on into a third zone.
struct WindowFacingTheDoor : RaysAtOpenings
{
    static constexpr LinkId kWindow{ 0xe6 };
    static constexpr ZoneId kAnnex{ 0x85 };
    static constexpr float kDoorToWindow = 0.5f;
    static constexpr float kAnnexFace = 4.0f;

    explicit WindowFacingTheDoor(const OpeningPair& door = {}, LinkGravity windowGravity = LinkGravity::Preserved)
        : RaysAtOpenings(door)
    {
        constexpr PersistentEntityId kHallWindow{ 0x62 };
        constexpr PersistentEntityId kAnnexWindow{ 0x63 };
        Zones.Import(kAnnex, ZoneWith({ { kAnnexWindow, kAnnexDoor } }));
        const Transform3f window{ HallDoor.TransformPoint(kOut * kDoorToWindow), HallDoor.Rotation * Turned(0.0f, 180.0f),
                                  Vec3d::One() };
        ZoneImportError error;
        EXPECT_TRUE(ImportPackageIntoPartition(Entities(), Zones.Schema, ZoneWith({ { kHallWindow, window } }),
                                               Zones.PartitionOf(kHall), ZoneStateScope{}, &error))
            << error.Message;
        WorldLink link = Link(kWindow, kHall, kHallWindow, kAnnex, kAnnexWindow);
        link.Gravity = windowGravity;
        Zones.Author({ link });
        Zones.Resolve();
        BuildSets();
        const Vec3d half(1.0f, 1.0f, 0.25f);
        AnnexTarget = Box(kAnnexDoor.TransformPoint(kOut * (kAnnexFace + half.Z)), half);
    }

    EntityId AnnexTarget;
};

// The hit is as far along the ray's last stretch as its passage says that began.
void ExpectPassageLeadsToTheHit(const LinkedRaycastHit& ray)
{
    ASSERT_TRUE(ray.Hit.Hit && ray.Through);
    const LinkPassage& last = *ray.Through;
    ExpectAt(last.Exit + last.ExitDirection * (ray.Hit.Distance - last.Distance), ray.Hit.Point, "where it struck");
}
} // namespace

TEST(ShotPastOpening, AGunThroughTwoOpeningsInARowStartsPastBoth)
{
    WindowFacingTheDoor scene;
    scene.Stand(scene.RoomDoor, 0.3f);
    const EntityId shot = scene.Fire(kGunAhead, kIn);
    ExpectAt(scene.Position(shot), kAnnexDoor.TransformPoint(kOut * (GunsReachFrom(0.3f) - scene.kDoorToWindow)));
    EXPECT_EQ(scene.Entities().GetEntityPartition(shot), scene.Zones.PartitionOf(scene.kAnnex));
    ExpectAt(std::as_const(scene.Entities()).TryGet<ProjectileMotion>(shot)->Velocity,
             kAnnexDoor.Rotation.RotateVector(kOut) * 10.0f);
}

TEST(ShotPastOpening, ARayThatStartsPastOpeningsSaysWhichWasTheLastBeforeItsHit)
{
    WindowFacingTheDoor scene;
    scene.Stand(scene.RoomDoor, 0.3f);
    {
        SCOPED_TRACE("past both, and on");
        const LinkedRaycastHit ray = scene.Ray(kGunAhead, kIn);
        ASSERT_NO_FATAL_FAILURE(ExpectPassageLeadsToTheHit(ray));
        EXPECT_EQ(ray.Hit.Entity, scene.AnnexTarget);
        EXPECT_EQ(ray.Through->Id, scene.kWindow);
        EXPECT_FLOAT_EQ(ray.Through->Distance, 0.0f);
    }
    {
        SCOPED_TRACE("past both, and back through the second");
        const LinkedRaycastHit ray = scene.Ray(kGunAhead, kOut);
        ASSERT_NO_FATAL_FAILURE(ExpectPassageLeadsToTheHit(ray));
        EXPECT_EQ(ray.Hit.Entity, scene.HallWall) << "a ray goes through one more opening and no second";
        EXPECT_EQ(ray.Through->Id, kDoor);
        EXPECT_EQ(ray.Through->Entered, DockSide::A);
        EXPECT_NEAR(ray.Through->Distance, GunsReachFrom(0.3f) - scene.kDoorToWindow, kNear);
        ExpectAt(ray.Through->Mapping.TransformPoint(scene.RoomDoor.Position), scene.HallDoor.Position, "the door's own");
    }
    {
        SCOPED_TRACE("past the first, and through the second");
        const LinkedRaycastHit ray = scene.Ray(kIn * 0.6f, kIn);
        ASSERT_NO_FATAL_FAILURE(ExpectPassageLeadsToTheHit(ray));
        EXPECT_EQ(ray.Hit.Entity, scene.AnnexTarget);
        EXPECT_EQ(ray.Through->Id, scene.kWindow);
        EXPECT_NEAR(ray.Through->Distance, scene.kDoorToWindow - 0.3f, kNear);
    }
    {
        SCOPED_TRACE("past the first, and back through it");
        const LinkedRaycastHit ray = scene.Ray(kIn * 0.6f, kOut);
        ASSERT_TRUE(ray.Hit.Hit);
        EXPECT_EQ(ray.Hit.Entity, scene.RoomTarget);
        EXPECT_FALSE(ray.Through) << "that is the owner's side";
    }
}

TEST(ShotPastOpening, ARayByAnEndThatLetsNobodyInSaysWhichOpeningWasTheLastBeforeItsHit)
{
    RaysAtOpenings scene({}, WallMadeOf::ABox, DockDirectionAToB);
    scene.Stand(scene.RoomDoor, 0.3f);
    {
        SCOPED_TRACE("in, and back at the end that lets nobody in");
        const LinkedRaycastHit ray = scene.Ray(kGunAhead, kOut);
        ASSERT_NO_FATAL_FAILURE(ExpectPassageLeadsToTheHit(ray));
        EXPECT_EQ(ray.Hit.Entity, scene.HallWall);
        EXPECT_EQ(ray.Through->Entered, DockSide::A);
        EXPECT_FLOAT_EQ(ray.Through->Distance, 0.0f);
    }
    // Out in the hall, with a gun behind them that is still in the room.
    scene.Stand(scene.RoomDoor, -0.3f);
    scene.GoThrough(DockSide::A);
    const Vec3d gunBehind = kOut * 0.8f;
    {
        SCOPED_TRACE("out behind them, and on into the room");
        const LinkedRaycastHit ray = scene.Ray(gunBehind, kOut);
        ASSERT_NO_FATAL_FAILURE(ExpectPassageLeadsToTheHit(ray));
        EXPECT_EQ(ray.Hit.Entity, scene.RoomTarget);
        EXPECT_EQ(ray.Through->Entered, DockSide::B) << "the end they came out of";
        EXPECT_FLOAT_EQ(ray.Through->Distance, 0.0f);
    }
    {
        SCOPED_TRACE("out behind them, and the way they came");
        const LinkedRaycastHit ray = scene.Ray(gunBehind, kIn);
        ASSERT_TRUE(ray.Hit.Hit);
        EXPECT_EQ(ray.Hit.Entity, scene.HallTarget);
        EXPECT_FALSE(ray.Through) << "that is the owner's side";
    }
}

TEST(ShotPastOpening, ARayMeetsWhatStandsInTheOpeningOnTheFarSideOfIt)
{
    OpeningsInWalls scene;
    constexpr float kHalf = 0.1f;
    const EntityId inTheOpening = scene.Box(scene.HallDoor.Position, Vec3d(kHalf, kHalf, kHalf), scene.HallDoor.Rotation);
    scene.BuildSets();
    scene.Stand(scene.RoomDoor, 0.5f);
    const std::array<EntityId, 1> ignored{ scene.Shooter };
    const OwnedRaycastHit ray =
        RaycastFromOwner(scene.Entities(), scene.Shooter, PhysicsQueries(scene.Physics), &scene.Sets,
                         scene.Muzzle(kIn * 0.2f), scene.Toward(kIn), 30.0f, { .IgnoreEntities = ignored });
    ASSERT_NO_FATAL_FAILURE(ExpectStretchesLeadToTheHit(ray));
    EXPECT_EQ(ray.Ray.Hit.Entity, inTheOpening);
    EXPECT_NEAR(ray.First.Length, 0.3f, kNear) << "to the plane, though the box stands on both sides of it";
    ASSERT_TRUE(ray.Beyond);
    EXPECT_GT(ray.Beyond->Length, 0.0f);
    EXPECT_LT(ray.Beyond->Length, kHalf);
    EXPECT_EQ(ray.Beyond->PastLink, scene.Door().Link);
}

// A face that leans across the plane, met in the opening's own collision half a millimetre past it.
TEST(ShotPastOpening, ARayThatMeetsSomethingRightPastThePlaneHardlyRunsBeyondIt)
{
    OpeningsInWalls scene;
    constexpr float kHalf = 0.1f;
    constexpr float kPastThePlane = 5.0e-4f;
    const Quatf leans = scene.HallDoor.Rotation * Turned(-45.0f, 0.0f);
    const Vec3d outOfTheFace = leans.RotateVector(kIn);
    const Vec3d half(kHalf, kHalf, kHalf);
    const Vec3d met = scene.HallDoor.TransformPoint(kOut * kPastThePlane);
    const EntityId leaning = scene.Box(met - outOfTheFace * kHalf, half, leans);
    scene.BuildSets();
    scene.Stand(scene.RoomDoor, 0.5f);
    const std::array<EntityId, 1> ignored{ scene.Shooter };
    const OwnedRaycastHit ray =
        RaycastFromOwner(scene.Entities(), scene.Shooter, PhysicsQueries(scene.Physics), &scene.Sets,
                         scene.Muzzle(kIn * 0.2f), scene.Toward(kIn), 30.0f, { .IgnoreEntities = ignored });
    ASSERT_NO_FATAL_FAILURE(ExpectStretchesLeadToTheHit(ray));
    EXPECT_EQ(ray.Ray.Hit.Entity, leaning);
    EXPECT_LT((ray.Ray.Hit.Point - met).Magnitude(), 1.0e-4f) << "in the hall";
    ExpectAt(ray.Ray.Hit.Normal, outOfTheFace, "as the face leans in the hall");
    EXPECT_NEAR(ray.First.Length, 0.3f, 1.0e-4f) << "to the plane";
    EXPECT_FALSE(ray.First.PastLink.IsValid());
    ASSERT_TRUE(ray.Beyond) << "it is past the opening all the same";
    EXPECT_NEAR(ray.Beyond->Length, kPastThePlane, 1.0e-4f);
    EXPECT_EQ(ray.Beyond->PastLink, scene.Door().Link);
}

// The two ends of one link face each other half a metre apart, so that going in at one comes out of the other and leads
// in again.
TEST(ShotPastOpening, ARayThatStartsPastAsManyOpeningsAsArePassedSaysWhichWasTheLastBeforeItsHit)
{
    constexpr float kApart = 0.5f;
    constexpr float kFromTheDoor = 0.1f;
    const auto alongTheRow = [](float z) { return Vec3d(0.0f, 1.0f, z); };
    BoltThroughLink scene(At(alongTheRow(0.0f)), At(alongTheRow(-kApart), 180.0f), DoorCollision::Ignored);
    scene.PlaceEntity(scene.Shooter, At(alongTheRow(-kFromTheDoor)));
    const Vec3d half(0.5f, 0.5f, 0.05f);
    const EntityId ahead = scene.Box(alongTheRow(1.0f), half);
    const EntityId behind = scene.Box(alongTheRow(-1.5f), half);
    constexpr float kBeyond = 0.1f;
    const EntityId aside = scene.Box(Vec3d(2.0f, 1.0f, -kApart + kBeyond), half);

    // A gun that reaches past four of them, and `beyond` metres on.
    const auto rayFrom = [&](float beyond, const Vec3d& direction) {
        const std::array<EntityId, 1> ignored{ scene.Shooter };
        const float reach = kFromTheDoor + kApart * static_cast<float>(kMostOpeningsToAHeldPoint - 1) + beyond;
        const OwnedRaycastHit ray =
            RaycastFromOwner(scene.Entities(), scene.Shooter, PhysicsQueries(scene.Physics), nullptr,
                             alongTheRow(-kFromTheDoor + reach), direction, 30.0f, { .IgnoreEntities = ignored });
        ExpectStretchesLeadToTheHit(ray);
        return ray.Ray;
    };
    const Vec3d in(0.0f, 0.0f, 1.0f);
    {
        SCOPED_TRACE("aside, past no more");
        const LinkedRaycastHit ray = rayFrom(kBeyond, Vec3d(1.0f, 0.0f, 0.0f));
        ASSERT_NO_FATAL_FAILURE(ExpectPassageLeadsToTheHit(ray));
        EXPECT_EQ(ray.Hit.Entity, aside);
        EXPECT_EQ(ray.Through->Entered, DockSide::A);
        EXPECT_FLOAT_EQ(ray.Through->Distance, 0.0f);
        ExpectAt(ray.Through->Exit, alongTheRow(-kApart + kBeyond), "where the fourth lets it out");
    }
    {
        SCOPED_TRACE("on through a fifth");
        const LinkedRaycastHit ray = rayFrom(kBeyond, in);
        ASSERT_NO_FATAL_FAILURE(ExpectPassageLeadsToTheHit(ray));
        EXPECT_EQ(ray.Hit.Entity, ahead);
        EXPECT_EQ(ray.Through->Entered, DockSide::A);
        EXPECT_NEAR(ray.Through->Distance, kApart - kBeyond, kNear);
    }
    {
        SCOPED_TRACE("back through the fourth");
        const LinkedRaycastHit ray = rayFrom(kBeyond, -in);
        ASSERT_NO_FATAL_FAILURE(ExpectPassageLeadsToTheHit(ray));
        EXPECT_EQ(ray.Hit.Entity, behind);
        EXPECT_EQ(ray.Through->Entered, DockSide::A) << "the third, which it went in by and has not undone";
        EXPECT_NEAR(ray.Through->Distance, kBeyond, kNear);
    }
    {
        SCOPED_TRACE("a gun past a fifth, which stands behind that one's plane");
        const LinkedRaycastHit ray = rayFrom(kApart + kBeyond, in);
        ASSERT_NO_FATAL_FAILURE(ExpectPassageLeadsToTheHit(ray));
        EXPECT_EQ(ray.Hit.Entity, ahead);
        EXPECT_FLOAT_EQ(ray.Through->Distance, 0.0f);
        ExpectAt(ray.Through->Exit, alongTheRow(kBeyond), "as far behind the fifth as the gun reaches past it");
    }
}

namespace
{
// `scene`'s shooter standing on `ground`, and the frame they fall by.
GravityFrame StandOn(OpeningsInWalls& scene, const Quatf& ground)
{
    World& world = scene.Entities();
    world.AddComponent<GravityFrame>(scene.Shooter, GravityFrame{});
    EXPECT_TRUE(SetGravityFrame(world, scene.Shooter, ground, { "test" }));
    return GravityFrameOf(world, scene.Shooter);
}

void ExpectUpAtTheHit(const std::optional<PhysicsTraceAnswer>& trace, EntityId struck, const GravityFrame& falls)
{
    ASSERT_TRUE(trace && trace->Hit);
    EXPECT_EQ(trace->Entity, struck);
    EXPECT_TRUE(SameBytes(trace->Up, UpOf(falls))) << trace->Up << " and not " << UpOf(falls);
}
} // namespace

TEST(ShotPastOpening, ATraceSaysWhichWayIsUpForItsOwnerWhereItStruck)
{
    for (const OpeningPair& pair : EveryPairOfOpenings())
        for (const Quatf& ground : { Quatf::Identity(), Turned(180.0f, 0.0f), Turned(37.0f, 71.0f) })
        {
            SCOPED_TRACE(pair.Name);
            OpeningsInWalls scene(pair);
            const GravityFrame here = StandOn(scene, ground);
            const GravityFrame there = GravityFramePast(scene.Door(), DockSide::A, here);
            scene.Stand(scene.RoomDoor, 0.5f);
            ExpectUpAtTheHit(scene.Trace(kGunAhead, kIn), scene.HallTarget, there);
            ExpectUpAtTheHit(scene.Trace(kIn * 0.4f, kIn), scene.HallTarget, there);
            ExpectUpAtTheHit(scene.Trace(kGunAhead, kOut), scene.RoomTarget, here);
            ExpectUpAtTheHit(scene.Trace(kIn * 0.4f, kOut), scene.RoomTarget, here);

            const std::optional<PhysicsTraceAnswer> missed = scene.Trace(kIn * 0.4f, Vec3d(0.0f, 1.0f, 0.0f));
            ASSERT_TRUE(missed && !missed->Hit);
            EXPECT_TRUE(SameBytes(missed->Up, UpOf(here)));

            const PhysicsQueryOperations queries(scene.Physics, scene.Entities(), &scene.Sets);
            const EntityId gone = scene.Entities().CreateEntity();
            scene.Entities().DestroyEntity(gone);
            const std::optional<PhysicsTraceAnswer> ofOneThatIsGone =
                queries.Trace(scene.Muzzle(kIn * 0.4f), scene.Toward(kIn), 30.0f, gone);
            ASSERT_TRUE(ofOneThatIsGone && ofOneThatIsGone->Hit);
            EXPECT_EQ(ofOneThatIsGone->Up, Vec3d::Zero());

            const std::optional<PhysicsTraceAnswer> ofNobody =
                queries.Trace(scene.Muzzle(kIn * 0.4f), scene.Toward(kIn), 30.0f);
            ASSERT_TRUE(ofNobody && ofNobody->Hit);
            EXPECT_EQ(ofNobody->Entity, scene.HallTarget);
            EXPECT_EQ(ofNobody->Up, Vec3d::Zero()) << "nobody is ignored, so nobody holds the origin";
        }
}

TEST(ShotPastOpening, ATraceThatMeetsNothingEndsOnTheSideItCameTo)
{
    for (const OpeningPair& pair : EveryPairOfOpenings())
    {
        SCOPED_TRACE(pair.Name);
        OpeningsInWalls scene(pair);
        const GravityFrame here = StandOn(scene, Turned(37.0f, 71.0f));
        const GravityFrame there = GravityFramePast(scene.Door(), DockSide::A, here);
        scene.Stand(scene.RoomDoor, 0.5f);
        const PhysicsQueryOperations queries(scene.Physics, scene.Entities(), &scene.Sets);
        const auto endsAt = [&](float ahead, const Vec3d& aim, const Vec3d& end, const GravityFrame& falls) {
            constexpr float kRange = 2.0f;
            const std::optional<PhysicsTraceAnswer> missed =
                queries.Trace(scene.Muzzle(kIn * ahead), scene.Toward(aim), kRange, scene.Shooter);
            ASSERT_TRUE(missed && !missed->Hit);
            ExpectAt(missed->Point, end, "where it ended");
            EXPECT_TRUE(SameBytes(missed->Up, UpOf(falls)));
        };
        endsAt(0.4f, kIn, scene.HallDoor.TransformPoint(kOut * 1.9f), there);
        endsAt(kGunLength, kIn, scene.HallDoor.TransformPoint(kOut * 2.7f), there);
        endsAt(kGunLength, kOut, scene.RoomDoor.TransformPoint(kOut * 1.3f), here);
        endsAt(0.4f, kOut, scene.RoomDoor.TransformPoint(kOut * 2.1f), here);
    }
}

TEST(ShotPastOpening, ATracePastTwoOpeningsHasTheUpThatBothMake)
{
    for (const LinkGravity ofTheDoor : { LinkGravity::Carried, LinkGravity::Preserved })
        for (const LinkGravity ofTheWindow : { LinkGravity::Carried, LinkGravity::Preserved })
        {
            SCOPED_TRACE(ofTheDoor == LinkGravity::Carried ? "the door carries it" : "the door does not");
            SCOPED_TRACE(ofTheWindow == LinkGravity::Carried ? "the window carries it" : "the window does not");
            WindowFacingTheDoor scene({ "", Quatf::Identity(), Turned(90.0f, 0.0f), ofTheDoor }, ofTheWindow);
            const GravityFrame here = StandOn(scene, Turned(0.0f, 90.0f) * Turned(37.0f, 0.0f));
            const GravityFrame inTheHall = GravityFramePast(scene.Door(), DockSide::A, here);
            const GravityFrame inTheAnnex =
                GravityFramePast(*scene.Zones.Links().Find(scene.kWindow), DockSide::A, inTheHall);
            scene.Stand(scene.RoomDoor, 0.3f);
            ExpectUpAtTheHit(scene.Trace(kGunAhead, kIn), scene.AnnexTarget, inTheAnnex);
            ExpectUpAtTheHit(scene.Trace(kIn * 0.6f, kIn), scene.AnnexTarget, inTheAnnex);
            ExpectUpAtTheHit(scene.Trace(kGunAhead, kOut), scene.HallWall, inTheHall);
            ExpectUpAtTheHit(scene.Trace(kIn * 0.6f, kOut), scene.RoomTarget, here);

            constexpr float kShortOfTheTarget = 1.0f;
            const std::optional<PhysicsTraceAnswer> missed =
                PhysicsQueryOperations(scene.Physics, scene.Entities(), &scene.Sets)
                    .Trace(scene.Muzzle(kGunAhead), scene.Toward(kIn), kShortOfTheTarget, scene.Shooter);
            ASSERT_TRUE(missed && !missed->Hit);
            const float pastTheWindow = GunsReachFrom(0.3f) - scene.kDoorToWindow + kShortOfTheTarget;
            ExpectAt(missed->Point, kAnnexDoor.TransformPoint(kOut * pastTheWindow), "where it ended");
            EXPECT_TRUE(SameBytes(missed->Up, UpOf(inTheAnnex)));
        }
}

// The row of openings above, with each turning what goes through a quarter about the way it goes.
TEST(ShotPastOpening, ARayOnPastAsManyOpeningsAsAGunReachesHasTheUpThatAllOfThemMake)
{
    constexpr float kApart = 0.5f;
    constexpr float kFromTheDoor = 0.1f;
    const Vec3d in(0.0f, 0.0f, 1.0f);
    const Vec3d middle(0.0f, 1.0f, -kFromTheDoor);
    const Transform3f end{ Vec3d(0.0f, 1.0f, -kApart), Turned(0.0f, 180.0f) * Quatf::FromPitchYawRollDegrees(Vec3d(0.0f, 0.0f, 90.0f)),
                           Vec3d::One() };
    BoltThroughLink scene(At(Vec3d(0.0f, 1.0f, 0.0f)), end, DoorCollision::Ignored, kDt, LinkGravity::Carried);
    scene.PlaceEntity(scene.Shooter, At(middle));
    const EntityId ahead = scene.Box(Vec3d(0.0f, 1.0f, 1.0f), Vec3d(0.5f, 0.5f, 0.05f));
    const ResolvedLink& door = *scene.Zones.Links().Find(kDoor);

    GravityFrame expected{};
    for (std::size_t passed = 0; passed <= kMostOpeningsToAHeldPoint; ++passed)
        expected = GravityFramePast(door, DockSide::A, expected);
    ASSERT_FALSE(FallAlike(expected, GravityFrame{}));

    const float reach = kFromTheDoor + kApart * static_cast<float>(kMostOpeningsToAHeldPoint - 1) + 0.1f;
    const PhysicsQueryOperations queries(scene.Physics, scene.Entities());
    ExpectUpAtTheHit(queries.Trace(middle + in * reach, in, 30.0f, scene.Shooter), ahead, expected);
}

// Two openings back to back in a thin wall, so that a point past them is still near its owner in plain space.
TEST(ShotPastOpening, AnOverlapWhereATraceStruckLooksThereOnlyWhenItIsNotToldWhoseTheTraceWas)
{
    constexpr float kWallThick = 0.5f;
    constexpr float kAhead = 0.7f;
    BoltThroughLink scene(At(Vec3d(0.0f, 1.0f, 0.0f)), At(Vec3d(0.0f, 1.0f, kWallThick), 180.0f),
                          DoorCollision::Ignored);
    const Vec3d owner(0.0f, 1.0f, -0.5f);
    scene.PlaceEntity(scene.Shooter, At(owner));
    const Vec3d half(0.5f, 0.5f, 0.05f);
    const EntityId target = scene.Box(Vec3d(0.0f, 1.0f, kWallThick + kAhead + half.Z), half);

    const PhysicsQueryOperations queries(scene.Physics, scene.Entities());
    const std::optional<PhysicsTraceAnswer> struck = queries.Trace(owner, Vec3d(0.0f, 0.0f, 1.0f), 10.0f, scene.Shooter);
    ASSERT_TRUE(struck && struck->Hit);
    ASSERT_EQ(struck->Entity, target);
    ASSERT_TRUE(struck->Link.IsValid());
    ASSERT_LT((struck->Point - owner).Magnitude(), kHeldOriginReach);

    constexpr float kRadius = 0.2f;
    EXPECT_EQ(queries.Overlap(struck->Point, kRadius), std::vector<EntityId>{ target });
    EXPECT_TRUE(queries.Overlap(struck->Point, kRadius, scene.Shooter).empty())
        << "it is taken for a place they hold, and through the opening a second time";
}

namespace
{
// `scene`'s shooter strikes along `aim` from a point they hold, both in the axes of the opening they stand at.
struct StrikeAtOpening
{
    StrikeAtOpening(OpeningsInWalls& scene, const Vec3d& held, const Vec3d& aim)
        : Entities(scene.Entities())
        , Shooter(scene.Shooter)
        , Operations(Entities, Loop, { .Physics = &scene.Physics, .LocalCollision = &scene.Sets })
    {
        GameplayTagRegistry& tags = Entities.EnsureResource<GameplayTagRegistry>();
        Shot = *tags.RegisterTag("Cue.Test.Shot");
        Impact = *tags.RegisterTag("Cue.Test.Impact");
        const Quatf facing = aim == kOut ? Quatf::Identity() : Turned(0.0f, 180.0f);
        Transform3f pose = scene.ShooterPose();
        pose.Rotation = pose.Rotation * facing;
        scene.PlaceEntity(Shooter, pose);
        Entities.AddComponent<AimOrigin>(Shooter, AimOrigin{ facing.Conjugate().RotateVector(held) });
        Entities.AddComponent<AbilityCueLog>(Shooter, AbilityCueLog{});
    }

    bool Strike(float range = 30.0f)
    {
        const AssetRef damage{ .Type = AssetType::Data, .Path = "asset://effects/damage.sdata" };
        VerbInvocation call;
        call.Tick = 1;
        return Operations.Trace(call, Shooter, AuthoredDataRef{ &damage }, range, 0.0f, std::nullopt, Shot, Impact).Status
            == VerbAdmission::Accepted;
    }

    std::optional<AbilityCueEntry> Cue(GameplayTagId cue) const
    {
        const auto& entries = std::as_const(Entities).TryGet<AbilityCueLog>(Shooter)->Entries;
        const auto found = std::ranges::find(entries, cue, &AbilityCueEntry::Cue);
        return found != std::end(entries) ? std::optional(*found) : std::nullopt;
    }

    World& Entities;
    EntityId Shooter;
    FixedSimulationLoop Loop{ kDt };
    StrikeOperations Operations;
    GameplayTagId Shot;
    GameplayTagId Impact;
};

void ExpectFallsAs(const AbilityCueEntry& cue, const GravityFrame& frame)
{
    EXPECT_TRUE(SameFrameBytes(cue.GravityFrame, GravityFrameForEffect(frame)));
}
} // namespace

TEST(ShotPastOpening, WhatAStrikeShowsFallsTheWayOfTheSideItIsOn)
{
    for (const OpeningPair& pair : EveryPairOfOpenings())
        for (const float ahead : { 0.4f, kGunLength })
        {
            SCOPED_TRACE(pair.Name + (ahead < 0.5f ? ", aimed from short of the opening" : ", aimed from past it"));
            OpeningsInWalls scene(pair);
            const GravityFrame here = StandOn(scene, Turned(37.0f, 71.0f));
            const GravityFrame there = GravityFramePast(scene.Door(), DockSide::A, here);
            scene.Stand(scene.RoomDoor, 0.5f);
            StrikeAtOpening striker(scene, kIn * ahead, kIn);
            ASSERT_TRUE(striker.Strike());

            const std::optional<AbilityCueEntry> impact = striker.Cue(striker.Impact);
            ASSERT_TRUE(impact);
            EXPECT_EQ(impact->Target, scene.HallTarget);
            EXPECT_EQ(scene.TargetWhoseFaceHolds(impact->Point), scene.HallTarget);
            ExpectFallsAs(*impact, there);
            const std::optional<AbilityCueEntry> shot = striker.Cue(striker.Shot);
            ASSERT_TRUE(shot);
            ExpectFallsAs(*shot, here);
        }
}

TEST(ShotPastOpening, AStrikeShowsItsShotOnItsOwnersSideAndItsImpactPastEveryOpeningBetween)
{
    struct StrikeCase
    {
        std::string Name;
        // Metres into the door the aim is from, and which way it goes.
        float Held;
        Vec3d Aim;
        float Range;
        EntityId WindowFacingTheDoor::*Meets;
        std::size_t OpeningsToItsEnd;
        // Metres into the door, in the room's own space.
        float ShotShownAt;
    };
    constexpr float kFar = 30.0f;
    constexpr float kFromTheDoor = 0.3f;
    constexpr float kWindow = WindowFacingTheDoor::kDoorToWindow;
    constexpr float kFace = OpeningsInWalls::kTargetFace;
    const StrikeCase cases[] = {
        { "past the door, and on through the window", 0.6f, kIn, kFar, &WindowFacingTheDoor::AnnexTarget, 2, kWindow },
        { "past the door, and back through it", 0.6f, kOut, kFar, &WindowFacingTheDoor::RoomTarget, 0, -kFace },
        { "past both", kGunLength, kIn, kFar, &WindowFacingTheDoor::AnnexTarget, 2, GunsReachFrom(kFromTheDoor) },
        { "past both, and back through the window", kGunLength, kOut, kFar, &WindowFacingTheDoor::HallWall, 1, kWindow },
        { "to nothing, in at the door", 0.2f, kIn, 0.3f, nullptr, 1, 0.0f },
        { "to nothing, past the door", 0.6f, kIn, 0.1f, nullptr, 1, 0.3f },
        { "to nothing, back through the door", 0.6f, kOut, 1.0f, nullptr, 0, -0.7f },
        { "to nothing, away from the door", 0.2f, kOut, 1.0f, nullptr, 0, -1.1f },
    };
    for (const StrikeCase& made : cases)
    {
        SCOPED_TRACE(made.Name);
        WindowFacingTheDoor scene({ "", Quatf::Identity(), Turned(90.0f, 0.0f), LinkGravity::Carried },
                                  LinkGravity::Carried);
        const GravityFrame here = StandOn(scene, Turned(0.0f, 90.0f) * Turned(37.0f, 0.0f));
        const GravityFrame inTheHall = GravityFramePast(scene.Door(), DockSide::A, here);
        const GravityFrame falls[] = { here, inTheHall,
                                       GravityFramePast(*scene.Zones.Links().Find(scene.kWindow), DockSide::A, inTheHall) };
        scene.Stand(scene.RoomDoor, kFromTheDoor);
        StrikeAtOpening striker(scene, kIn * made.Held, made.Aim);
        ASSERT_TRUE(striker.Strike(made.Range));

        const std::optional<AbilityCueEntry> shot = striker.Cue(striker.Shot);
        ASSERT_TRUE(shot);
        ExpectAt(shot->Point, scene.RoomDoor.TransformPoint(kIn * made.ShotShownAt), "the shot");
        ExpectAt(shot->Normal, scene.RoomDoor.Rotation.RotateVector(made.Aim), "the way it went");
        ExpectFallsAs(*shot, here);

        const std::optional<AbilityCueEntry> impact = striker.Cue(striker.Impact);
        ASSERT_EQ(impact.has_value(), made.Meets != nullptr);
        if (impact)
        {
            EXPECT_EQ(impact->Target, scene.*made.Meets);
            ExpectFallsAs(*impact, falls[made.OpeningsToItsEnd]);
        }
    }
}

TEST(ShotPastOpening, ItFallsTheWayOneThatFlewThroughDoes)
{
    for (const OpeningPair& pair : EveryPairOfOpenings())
        for (const Quatf& ground : { Quatf::Identity(), Quatf::FromPitchYawRollDegrees(Vec3d(0.0f, 0.0f, 90.0f)) })
        {
            SCOPED_TRACE(pair.Name);
            OpeningsInWalls scene(pair);
            scene.Shape(0.0f, 10.0f, 1.0f);
            World& world = scene.Entities();
            world.AddComponent<GravityFrame>(scene.Shooter, GravityFrame{});
            ASSERT_TRUE(SetGravityFrame(world, scene.Shooter, ground, { "test" }));
            const GravityFrame held = GravityFrameOf(world, scene.Shooter);
            scene.Stand(scene.RoomDoor, 0.5f);
            const EntityId flewThrough = scene.Fire(kIn * 0.4f, kIn);
            const EntityId startedPast = scene.Fire(kGunAhead, kIn);
            ExpectAt(UpOf(world, startedPast), UpOf(GravityFramePast(scene.Door(), DockSide::A, held)), "its up");
            scene.Tick();
            ASSERT_EQ(RelocationSerialOf(world, flewThrough), 1u);
            EXPECT_TRUE(SameFrameBytes(GravityFrameOf(world, startedPast), GravityFrameOf(world, flewThrough)));
            EXPECT_EQ(world.HasComponent<GravityFrame>(startedPast), world.HasComponent<GravityFrame>(flewThrough));

            const Vec3d before = std::as_const(world).TryGet<ProjectileMotion>(startedPast)->Velocity;
            scene.Tick();
            const Vec3d gained = std::as_const(world).TryGet<ProjectileMotion>(startedPast)->Velocity - before;
            ExpectAt(gained, GravityOf(world, flewThrough).Acceleration() * static_cast<float>(kDt), "a tick's fall");
        }
}

// What inventory.drop and scene.spawn put into the world.
TEST(ShotPastOpening, SomethingItsOwnerPutsPastTheOpeningIsTurnedStoredAndFallsAsOneThatWentThrough)
{
    AtEveryOpening([](const OpeningPair& pair, WallMadeOf wall) {
        OpeningsInWalls scene(pair, wall);
        World& world = scene.Entities();
        world.AddComponent<GravityFrame>(scene.Shooter, GravityFrameTurnedBy(TurnedByDegrees(0.0f, 0.0f, 90.0f)));
        const Transform3f stands{ scene.RoomDoor.TransformPoint(kOut * 0.5f), scene.RoomDoor.Rotation, Vec3d::One() };
        const EntityId owner = world.CreateEntity(scene.Zones.PartitionOf(kRoom));
        world.AddComponent<WorldTransform>(owner, WorldTransform{ stands });
        world.AddComponent<GravityFrame>(owner, GravityFrameOf(world, scene.Shooter));
        const auto putAt = [&](const Vec3d& held) {
            const Quatf aside = stands.Rotation * Quatf::FromAxisAngle(Vec3d::Up(), 0.6f);
            return Transform3f(stands.TransformPoint(held), aside, Vec3d::One());
        };

        const Transform3f shortOfIt = putAt(kIn * 0.3f);
        const PlaceFromOwner before = PlaceFromOwnerAt(world, owner, shortOfIt, &scene.Sets);
        EXPECT_TRUE(SameBytes(before.Pose.Position, shortOfIt.Position));
        EXPECT_EQ(before.Pose.Rotation, shortOfIt.Rotation);
        EXPECT_EQ(before.Zone, scene.Zones.PartitionOf(kRoom));

        const Transform3f pastIt = putAt(kGunAhead);
        const PlaceFromOwner past = PlaceFromOwnerAt(world, owner, pastIt, &scene.Sets);
        const Transform3f wentThrough = scene.Door().AToB * pastIt;
        ExpectAt(past.Pose.Position, wentThrough.Position);
        EXPECT_LT(AngleBetween(past.Pose.Rotation, wentThrough.Rotation), 1.0e-5f);
        EXPECT_EQ(past.Zone, scene.Zones.PartitionOf(kHall));
        EXPECT_TRUE(SameFrameBytes(past.GravityFrame,
                                   GravityFramePast(scene.Door(), DockSide::A, before.GravityFrame)));
    });
}

TEST(ShotPastOpening, ItIsDrawnFromWhereItStartsAndNotFromItsOwner)
{
    OpeningsInWalls scene;
    World& world = scene.Entities();
    scene.Stand(scene.RoomDoor, 0.5f);
    const AssetId drawn{ 0xB0171FFE };
    scene.Prefabs.Register(drawn, [](World& entities, StoragePartitionId partition) {
        const EntityId root = entities.CreateEntity(partition);
        entities.AddComponent<LocalTransform>(root, LocalTransform{});
        entities.AddComponent<WorldTransform>(root, WorldTransform{});
        entities.AddComponent<WorldTransformHistory>(root, WorldTransformHistory{});
        entities.AddComponent<Projectile>(root, Projectile{});
        return std::vector<EntityId>{ root };
    });
    scene.Prefab = drawn;
    const EntityId shot = scene.Fire(kGunAhead, kIn);
    const Vec3d start = scene.HallDoor.TransformPoint(kOut * GunsReachFrom(0.5f));
    StoragePartitionSet partitions = scene.Logic;
    CaptureWorldTransformHistory(world, partitions, false);
    for (const double alpha : { 0.0, 0.5, 1.0 })
        ExpectAt(PresentationPoseOf(world, shot, alpha).Position, start, "before it has flown");
}

// A gun on something that goes through whole is where that thing's middle says, and not where the gun's own does.
TEST(ShotPastOpening, WhatHangsFromAMoverIsOnTheSideTheMoverIs)
{
    OpeningsInWalls scene;
    World& world = scene.Entities();
    scene.Stand(scene.RoomDoor, 0.5f);
    world.AddComponent<WorldTransformHistory>(scene.Shooter, WorldTransformHistory{});
    const EntityId turret = world.CreateEntity(PersistentStoragePartition);
    const Transform3f onItsFront{ kIn * 0.8f, Quatf::Identity(), Vec3d::One() };
    world.AddComponent<LocalTransform>(turret, LocalTransform{ onItsFront });
    world.AddComponent<WorldTransform>(turret, WorldTransform{ scene.ShooterPose() * onItsFront });
    world.AddComponent<Parent>(turret, Parent{ scene.Shooter });

    const Vec3d muzzle = scene.Muzzle(kIn * 1.5f);
    const Vec3d in = scene.Toward(kIn);
    ExpectAt(RayStartFromOwner(world, turret, muzzle, in, &scene.Sets).Origin, scene.HallDoor.TransformPoint(kOut));

    world.RemoveComponent<WorldTransformHistory>(scene.Shooter);
    EXPECT_TRUE(RayStartFromOwner(world, turret, muzzle, in, &scene.Sets).Past.Hops().empty())
        << "nothing moves it, so it is behind the plane because somebody put it there";
}

TEST(ShotPastOpening, WithNoLinkNothingIsChangedToTheBit)
{
    LinkedZones zones;
    World& world = zones.Entities();
    const EntityId owner = world.CreateEntity();
    world.AddComponent<WorldTransform>(owner, WorldTransform{ At(Vec3d(0.0f, 1.0f, -0.5f)) });
    for (const Vec3d& origin : { Vec3d(-0.0f, 1.1f, 0.3f), Vec3d(1.0e-30f, -0.0f, 7.7f) })
    {
        const Vec3d direction(-0.0f, 0.1f, 3.0f);
        const RayStart start = RayStartFromOwner(world, owner, origin, direction, nullptr);
        EXPECT_TRUE(SameBytes(start.Origin, origin));
        EXPECT_TRUE(SameBytes(start.Direction, direction));
        EXPECT_TRUE(start.Past.Hops().empty());
    }
}

TEST(ShotPastOpening, OnWorkersItIsTheSameAsOnOneThread)
{
    OpeningsInWalls scene({ "", Quatf::Identity(), Turned(37.0f, 71.0f), LinkGravity::Carried });
    scene.Stand(scene.RoomDoor, 0.6f);
    constexpr std::uint32_t kMuzzles = 512;
    const auto startOf = [&](std::uint32_t index) {
        const float along = static_cast<float>(index) / static_cast<float>(kMuzzles);
        const Vec3d held(1.6f * along - 0.8f, 0.5f - along, 2.0f * along);
        return scene.Start(scene.Muzzle(held), scene.Toward(held));
    };
    std::vector<RayStart> serial;
    for (std::uint32_t index = 0; index < kMuzzles; ++index)
        serial.push_back(startOf(index));
    EXPECT_TRUE(std::ranges::any_of(serial, [](const RayStart& start) { return !start.Past.Hops().empty(); }));
    for (const std::uint32_t workers : { 0u, 1u, 4u })
    {
        JobSystem jobs(workers);
        std::vector<RayStart> parallel(kMuzzles);
        jobs.ParallelFor(kMuzzles, [&](std::uint32_t index) { parallel[index] = startOf(index); });
        for (std::uint32_t index = 0; index < kMuzzles; ++index)
        {
            EXPECT_TRUE(SameBytes(parallel[index].Origin, serial[index].Origin)) << index;
            EXPECT_TRUE(SameBytes(parallel[index].Direction, serial[index].Direction)) << index;
            EXPECT_TRUE(std::ranges::equal(parallel[index].Past.Hops(), serial[index].Past.Hops())) << index;
        }
    }
}
