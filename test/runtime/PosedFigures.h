#pragma once

// Characters with a capsule, a rig that stands and lunges, and an anatomy, run through the systems a host registers.
// The lunge carries the chest and the head out of the capsule, along -Z.

#include "AnimRigFixture.h"

#include <anatomy/AnatomyBinding.h>
#include <anatomy/AnatomyData.h>
#include <anatomy/PoseGoalSystem.h>
#include <anatomy/PosedHitBodySystem.h>
#include <anim/AnimationRegistration.h>
#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <core/config/EngineConfig.h>
#include <core/logging/LoggingProvider.h>
#include <jobs/JobSystem.h>
#include <physics/BodyPrimitives.h>
#include <physics/CharacterControllerSystem.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsRegistration.h>
#include <physics/PhysicsStepSystem.h>
#include <physics/PhysicsWorld.h>
#include <physics/components/CharacterController.h>
#include <runtime/RuntimeFrameLoop.h>
#include <world/RuntimeComponentSchema.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>
#include <world/transform/TransformPropagation.h>

#include <functional>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace PosedFigures
{
inline const Vec3d kChest(0.0f, 0.2f, 0.0f);
inline const Vec3d kHead(0.0f, 0.65f, 0.0f);
inline const Vec3d kLungedHead(0.0f, 0.55f, -1.4f);
inline const Vec3d kLeftLeg(-0.18f, -0.5f, 0.0f);
inline const Vec3d kBetweenTheLegs(0.0f, -0.5f, 0.0f);
// In the capsule and in no part.
inline const Vec3d kBesideTheChest(0.35f, 0.2f, 0.0f);

inline constexpr std::string_view kSkeleton = "asset://figure/figure.sskel";
inline constexpr std::string_view kAnatomyPath = "asset://figure/figure.anatomy.sdata";
inline constexpr std::string_view kRigPath = "asset://figure/figure.rig.sdata";

inline constexpr std::string_view kAnatomy = R"({
    "skeleton": "asset://figure/figure.sskel", "mass": 70,
    "parts": [
        { "name": "chest", "bone": "chest", "region": "test.region.torso",
          "shapes": [ { "type": "capsule", "radius": 0.2, "half_height": 0.1 } ] },
        { "name": "head", "bone": "head", "hangs_from": "chest", "region": "test.region.head",
          "shapes": [ { "type": "sphere", "radius": 0.12 } ] },
        { "name": "leg_l", "bone": "leg_l", "hangs_from": "chest",
          "shapes": [ { "type": "capsule", "radius": 0.08, "half_height": 0.3 } ] },
        { "name": "leg_r", "bone": "leg_r", "hangs_from": "chest",
          "shapes": [ { "type": "capsule", "radius": 0.08, "half_height": 0.3 } ] } ] })";

inline SkeletonData FigureSkeleton()
{
    const auto joint = [](std::string name, std::int32_t parent, const Vec3d& at) {
        SkeletonJoint made;
        made.Name = std::move(name);
        made.ParentIndex = parent;
        made.BindTranslation = at;
        return made;
    };
    SkeletonData skeleton;
    skeleton.Joints = { joint("root", -1, Vec3d::Zero()), joint("chest", 0, kChest),
                        joint("head", 1, kHead - kChest), joint("leg_l", 0, kLeftLeg),
                        joint("leg_r", 0, Vec3d(-kLeftLeg.X, kLeftLeg.Y, kLeftLeg.Z)),
                        joint("twin", 0, Vec3d::Zero()), joint("twin", 0, Vec3d::Zero()) };
    return skeleton;
}

struct Fixture : AnimRigFixture
{
    LoggingProvider Logging;
    JobSystem Workers;
    EngineConfig Config;
    RuntimeFrameLoop Runtime;
    StoragePartitionSet Partitions;
    // Of Partitions, those with physics and no logic.
    StoragePartitionSet WithoutLogic;
    EngineSchedule Schedule;
    PhysicsStepSystem* Step = nullptr;
    PosedHitBodySystem* Parts = nullptr;
    DataAssetHandle Rig;
    // Called wherever a shot may be fired: after each phase of every tick.
    std::function<void()> AfterEachPhase;

    explicit Fixture(bool draws = false, std::uint32_t workers = 0, std::string_view anatomy = kAnatomy,
                     SkeletonData skeleton = FigureSkeleton(), bool limbsFeelGround = true)
        : AnimRigFixture({ "Anim.Idle", "Anim.Lunge", "test.region.head", "test.region.torso" })
        , Workers(workers)
    {
        ComponentRegistrar registrar(Entities);
        RegisterEngineComponents(registrar);
        RegisterAnatomyData(Types, Schemas);
        Entities.SetResource(AnatomyBindings{ &Data, &Skeletons });
        (void)Skeletons.Register(kSkeleton, std::move(skeleton));
        MakeClip("asset://figure/idle.sanim", kChest);
        MakeClip("asset://figure/lunge.sanim", kLungedHead - (kHead - kChest));
        (void)Load("asset://figure/facts.sdata", kAnimFactSchemaType,
                   R"({ "slots": [ { "name": "Speed", "kind": "float" } ] })");
        (void)Load("asset://figure/behaviors.sdata", kAnimBehaviorSetType, R"({ "behaviors": [
            { "tag": "Anim.Idle", "kind": "cyclic", "blend": { "in": "inertialize", "in_ms": 50 } },
            { "tag": "Anim.Lunge", "kind": "cyclic", "blend": { "in": "inertialize", "in_ms": 50 } } ] })");
        (void)Load("asset://figure/selector.sdata", kAnimSelectorType, R"({ "rules": [
            { "name": "idle", "priority": 0, "enter": [], "behavior": "Anim.Idle" },
            { "name": "lunge", "priority": 10, "enter": [ { "fact": "Speed", "compare": "gt", "value": 0.1 } ],
              "behavior": "Anim.Lunge" } ] })");
        (void)Load("asset://figure/slots.sdata", kAnimSlotMapType, R"({ "rows": [
            { "id": "idle", "behavior": "Anim.Idle", "clip": "asset://figure/idle.sanim" },
            { "id": "lunge", "behavior": "Anim.Lunge", "clip": "asset://figure/lunge.sanim" } ] })");
        (void)Load(kAnatomyPath, kAnatomyType, anatomy);
        Rig = Load(kRigPath, kAnimRigType, RigJson(true));
        EXPECT_TRUE(Bound(Rig).Valid) << Describe(Bound(Rig));

        Partitions.Add(PersistentStoragePartition);
        RegisterAnimationSystems(Schedule, nullptr, AnimationHost{ .MachineDraws = draws, .Jobs = &Workers });
        Step = &Schedule.Register<PhysicsStepSystem>();
        Schedule.Register<CharacterControllerSystem>(*Step);
        Schedule.After<CharacterControllerSystem, PhysicsStepSystem>();
        Schedule.Register<PoseGoalSystem>(PoseGoalSystem::Services{ .Physics = limbsFeelGround ? &Step->GetSimulation()
                                                                                                : nullptr,
                                                                    .Openings = Step->GetCharacterMovers().LocalCollision(),
                                                                    .Jobs = &Workers,
                                                                    .Log = &Logging.GetLogger<PoseGoalSystem>() });
        Parts = &Schedule.Register<PosedHitBodySystem>(
            Entities, PosedHitBodySystem::Services{ .Physics = &Step->GetSimulation(),
                                                    .Movers = &Step->GetCharacterMovers(),
                                                    .Log = &Logging.GetLogger<PosedHitBodySystem>() });
        RegisterEngineRelocation(Entities);
        InstallPhysicsBackendRelocation(Entities, Step->GetSimulation(), Step->GetCharacterMovers());
        Schedule.Init();
    }

    ~Fixture() { Schedule.Shutdown(); }

    static std::string RigJson(bool withAnatomy)
    {
        return std::string(R"({ "skeleton": "asset://figure/figure.sskel", "facts": "asset://figure/facts.sdata",)")
             + (withAnatomy ? R"("anatomy": "asset://figure/figure.anatomy.sdata",)" : "")
             + R"("behaviors": [ "asset://figure/behaviors.sdata" ], "slot_maps": [ "asset://figure/slots.sdata" ],
                  "layers": [ { "name": "anim.layer.base", "selector": "asset://figure/selector.sdata",
                                "idle": "Anim.Idle" } ] })";
    }

    void MakeClip(std::string_view path, const Vec3d& chest)
    {
        AnimationJointTrack track;
        track.JointIndex = 1;
        track.Path = AnimationChannelPath::Translation;
        track.TimesSeconds = { 0.0f, 0.5f };
        track.Values = { chest.X, chest.Y, chest.Z, chest.X, chest.Y, chest.Z };
        AnimationClipData clip;
        clip.DurationSeconds = 0.5f;
        clip.SkeletonPath = std::string(kSkeleton);
        clip.Tracks.push_back(std::move(track));
        (void)Clips.Register(path, std::move(clip), Skeletons.AcquireOwned(kSkeleton));
    }

    EntityId Place(const Vec3d& at, StoragePartitionId partition = PersistentStoragePartition, float scale = 1.0f)
    {
        const EntityId entity = Entities.CreateEntity(partition);
        const Transform3f place{ at, Quatf::Identity(), Vec3d(scale, scale, scale) };
        Entities.AddComponent(entity, LocalTransform{ place });
        Entities.AddComponent(entity, WorldTransform{ place });
        return entity;
    }

    EntityId Figure(const Vec3d& at = Vec3d::Zero(), StoragePartitionId partition = PersistentStoragePartition)
    {
        const EntityId entity = Place(at, partition);
        Entities.AddComponent(entity, CharacterController{ .Radius = 0.4f, .Height = 1.8f });
        Animate(entity, Rig);
        return entity;
    }

    void Animate(EntityId entity, DataAssetHandle rig)
    {
        Entities.AddComponent(entity, AnimRig{ rig });
        Entities.AddComponent(entity, AnimTestMotion{});
    }

    void Lunge(EntityId entity, bool lunges = true)
    {
        Entities.TryGet<AnimTestMotion>(entity)->Speed = lunges ? 1.0f : 0.0f;
    }

    void Phase()
    {
        if (AfterEachPhase)
            AfterEachPhase();
    }

    // A tick in the order FixedTickRunner runs one.
    void RunTicks(int count = 1)
    {
        for (int i = 0; i < count; ++i, ++Now)
        {
            const FixedSimTime time{ .DeltaSeconds = kTick, .TickIndex = Now };
            StoragePartitionSet withLogic = Partitions;
            for (const StoragePartitionId without : WithoutLogic.Members())
                withLogic.Remove(without);
            FixedLogicContext logic{ .Config = Config, .Runtime = Runtime, .Time = time, .Entities = Entities,
                                     .Partitions = withLogic };
            Schedule.RunFixedLogic(logic);
            Phase();
            PhysicsContext physics{ .Config = Config, .Runtime = Runtime, .Time = time, .Entities = Entities,
                                    .Partitions = Partitions };
            Schedule.RunPhysics(physics);
            Phase();
            PropagateTransforms(Entities);
            PostFixedContext post{ .Config = Config, .Runtime = Runtime, .Time = time, .Entities = Entities,
                                   .Partitions = withLogic };
            Schedule.RunPostFixed(post);
            CaptureWorldTransformHistory(Entities, Partitions, false);
            Phase();
        }
    }

    void Change(const ZoneResidencyChange& change)
    {
        ZoneResidencyContext context{ .Config = Config, .Entities = Entities, .Changes = std::span(&change, 1) };
        Schedule.RunZoneResidency(context);
    }

    PhysicsWorld& Simulation() { return Step->GetSimulation(); }

    // From five metres along +X, so past whatever stands in front of or behind `at`.
    RaycastHit ShotAt(const Vec3d& at)
    {
        return PhysicsQueries(Simulation()).Raycast(at + Vec3d(5.0f, 0.0f, 0.0f), Vec3d(-1.0f, 0.0f, 0.0f), 10.0f,
                                                    { .Collision = kShotQuery });
    }

    ShapeSweepHit BallAt(const Vec3d& at)
    {
        return PhysicsQueries(Simulation())
            .SweepShape(CollisionShape::MakeSphere(0.05f), at + Vec3d(5.0f, 0.0f, 0.0f), Quatf::Identity(),
                        Vec3d(-1.0f, 0.0f, 0.0f), 10.0f, { .Collision = kShotQuery });
    }

    // Along Z, which is the way the legs are apart to.
    RaycastHit ShotAlongZ(const Vec3d& at)
    {
        return PhysicsQueries(Simulation()).Raycast(at + Vec3d(0.0f, 0.0f, 5.0f), Vec3d(0.0f, 0.0f, -1.0f), 10.0f,
                                                    { .Collision = kShotQuery });
    }

    [[nodiscard]] bool CapsuleIsStruck(const Vec3d& at) { return ShotAlongZ(at + kBesideTheChest).Hit; }
    // A leg has no region, so by where the chest is struck: the capsule is nearer.
    [[nodiscard]] bool PartsAreStruck(const Vec3d& at)
    {
        const RaycastHit hit = ShotAlongZ(at + kChest);
        return hit.Hit && hit.Region == Tag("test.region.torso");
    }
    // Every body near the origin that shots meet. The capsule hides the parts from a ray.
    std::set<std::uint32_t> StruckBodies()
    {
        std::vector<BodyPrimitive> near;
        CollectBodyPrimitives(Simulation(), Aabb3d(Vec3d(-2.0f, -2.0f, -2.0f), Vec3d(2.0f, 2.0f, 2.0f)), near);
        std::set<std::uint32_t> struck;
        for (const BodyPrimitive& primitive : near)
            if ((primitive.Collision.Meets & CollisionChannels::Shot) != 0)
                struck.insert(primitive.Body.Value);
        return struck;
    }

    // The capsule or the parts answer for the character at the origin, and never both.
    void ExpectOneAnswer() { EXPECT_EQ(StruckBodies().size(), 1u) << "on tick " << Now; }

    [[nodiscard]] PhysicsBodyId CapsuleOf(EntityId character)
    {
        return Step->GetCharacterMovers().BodyOf(Entities, character);
    }
};
} // namespace PosedFigures
