#pragma once

#include "../support/CapturedLog.h"

#include <app/GameContexts.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <ecs/WorldComponentSchema.h>
#include <math/Angle.h>
#include <physics/JointBinding.h>
#include <physics/PhysicsStepSystem.h>
#include <physics/PhysicsWorld.h>
#include <physics/components/Collider.h>
#include <physics/components/PhysicsBodyLink.h>
#include <physics/components/PhysicsJoint.h>
#include <physics/components/RigidBody.h>
#include <time/FrameClock.h>
#include <world/ComponentRegistrar.h>
#include <world/RuntimeComponentSchema.h>
#include <world/RuntimeWorld.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/serialization/EntityPatch.h>
#include <world/serialization/SceneSerializationContext.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

// Joints and what they hold as a level places them, stepped by the engine's own system.
class AuthoredJointScene
{
public:
    static constexpr StoragePartitionId kHere{ 1 };
    static constexpr StoragePartitionId kNextRoom{ 2 };
    static constexpr float kDt = 1.0f / 60.0f;

    AuthoredJointScene()
        : Lines(Logging.AddSink<CapturedLog>())
        , Context(Logging)
        , Schema(EngineSchema(Serializers))
        , Runtime(Schema)
    {
        Step.SetLog(&Logging.GetLogger("physics"));
        Active.Add(kHere);
        Active.Add(kNextRoom);
    }

    World& Entities() { return Runtime.Entities(); }
    const World& Reader() { return Runtime.Entities(); }
    PhysicsWorld& Simulation() { return Step.GetSimulation(); }
    const JointBinding& Joints() { return Step.GetJoints(); }

    EntityId Place(const Transform3f& pose, StoragePartitionId partition = kHere)
    {
        const EntityId entity = Entities().CreateEntity(partition);
        Entities().AddComponent<LocalTransform>(entity, { pose });
        Entities().AddComponent<WorldTransform>(entity, { pose });
        Entities().AddComponent<PersistentIdComponent>(entity, { PersistentEntityId{ ++LastId } });
        return entity;
    }

    static Transform3f At(const Vec3d& position, const Quatf& rotation = Quatf::Identity(),
                          const Vec3d& scale = Vec3d::One())
    {
        return Transform3f(position, rotation, scale);
    }

    EntityId Solid(const Transform3f& pose, const Vec3d& halfExtents, std::optional<BodyMotion> motion,
                   StoragePartitionId partition = kHere)
    {
        const EntityId entity = Place(pose, partition);
        Entities().AddComponent<Collider>(entity, Collider{ CollisionShape::MakeBox(halfExtents) });
        if (motion)
            Entities().AddComponent<RigidBody>(
                entity, RigidBody{ .Motion = *motion, .LinearDamping = 0.0f, .AngularDamping = 0.0f });
        return entity;
    }

    EntityId Crate(const Vec3d& position, StoragePartitionId partition = kHere)
    {
        return Solid(At(position), Vec3d(0.5f, 0.5f, 0.5f), BodyMotion::Dynamic, partition);
    }

    PersistableRef Ref(EntityId entity) { return PersistableRefOf(Reader(), entity); }
    // As a level names it, with no entity found yet.
    PersistableRef Named(EntityId entity) { return { {}, Ref(entity).Target }; }

    EntityId Join(const PhysicsJoint& joint, const Transform3f& pose, StoragePartitionId partition = kHere)
    {
        const EntityId entity = Place(pose, partition);
        Entities().AddComponent<PhysicsJoint>(entity, joint);
        return entity;
    }

    virtual ~AuthoredJointScene() = default;

    void Tick(int ticks = 1)
    {
        for (int tick = 0; tick < ticks; ++tick)
        {
            PhysicsContext context{ Config, Loop, { TickSeconds, ++TickIndex }, Entities(), Active, nullptr };
            BeforeStep(context);
            Step.Physics(context);
            AfterStep(context);
            Entities().AdvanceFrame();
        }
    }

    // A zone leaves the simulation and its entities stay, as a dormant zone's do.
    void Sleep(StoragePartitionId partition)
    {
        const ZoneParticipation stepped{ .Physics = true };
        const ZoneResidencyChange change{ ZoneResidencyChangeKind::ParticipationChanged, ZoneId{ partition.Value },
                                          partition, stepped, ZoneParticipation{} };
        ZoneResidencyContext context{ Config, Entities(), std::span(&change, 1) };
        BeforeResidency(context);
        Step.ZoneResidency(context);
        Active.Remove(partition);
    }
    void Wake(StoragePartitionId partition) { Active.Add(partition); }

    // What a save keeps of everything in `partition`, and what a load makes of it.
    std::vector<JsonValue> Save(StoragePartitionId partition)
    {
        const EntityScope all{ .Declared = { .Authored = true, .Saved = true, .Identity = true } };
        std::vector<JsonValue> records;
        for (const EntityId entity : Entities().GetAliveEntities())
            if (Entities().GetEntityPartition(entity) == partition)
                records.push_back(WriteEntityRecord(Reader(), entity, Serializers, Context, all,
                                                    SceneRecordPurpose::Save));
        return records;
    }
    void Load(const std::vector<JsonValue>& records, StoragePartitionId partition)
    {
        for (const JsonValue& record : records)
        {
            const EntityId entity = Entities().CreateEntity(partition);
            std::string failed;
            EXPECT_TRUE(ReadEntityRecord(Entities(), entity, record, Serializers, Context, &failed)) << failed;
            const Transform3f pose = Reader().TryGet<LocalTransform>(entity)->Value;
            if (WorldTransform* transform = Entities().TryGet<WorldTransform>(entity))
                transform->Value = pose;
            else
                Entities().AddComponent<WorldTransform>(entity, { pose });
        }
    }
    void Unload(StoragePartitionId partition)
    {
        Sleep(partition);
        std::vector<EntityId> leaving;
        for (const EntityId entity : Entities().GetAliveEntities())
            if (Entities().GetEntityPartition(entity) == partition)
                leaving.push_back(entity);
        for (const EntityId entity : leaving)
            Entities().DestroyEntity(entity);
    }
    EntityId Find(PersistentEntityId id) { return ResolvePersistableRef(Reader(), { {}, id }); }

    PhysicsBodyId BodyOf(EntityId entity)
    {
        const PhysicsBodyLink* link = Reader().TryGet<PhysicsBodyLink>(entity);
        return link != nullptr ? link->Body : PhysicsBodyId{};
    }
    BodyTransform PoseOf(EntityId entity) { return Simulation().GetBodyTransform(BodyOf(entity)); }
    // Where a point of the entity's own space is now.
    Vec3d PointOf(EntityId entity, const Vec3d& point)
    {
        const BodyTransform pose = PoseOf(entity);
        return pose.Position + pose.Rotation.RotateVector(point);
    }
    bool IsMade(EntityId joint) { return Simulation().IsConstraintValid(Joints().ConstraintOf(joint)); }
    float PositionOf(EntityId joint) { return Joints().PositionOf(joint).value_or(1000.0f); }
    const PhysicsJoint& Kept(EntityId joint) { return *Reader().TryGet<PhysicsJoint>(joint); }
    PhysicsJoint& Edit(EntityId joint) { return *Entities().TryGet<PhysicsJoint>(joint); }

    // What a tick lasts; a test may set it to anything, zero included.
    float TickSeconds = kDt;

    LoggingProvider Logging;
    CapturedLog& Lines;
    SceneSerializationContext Context;
    ComponentSerializerRegistry Serializers;
    WorldComponentSchema Schema;
    RuntimeWorld Runtime;
    PhysicsStepSystem Step;
    StoragePartitionSet Active;

protected:
    // What else a tick runs around the physics step.
    virtual void BeforeStep(PhysicsContext&) {}
    virtual void AfterStep(PhysicsContext&) {}
    virtual void BeforeResidency(ZoneResidencyContext&) {}

private:
    static WorldComponentSchema EngineSchema(ComponentSerializerRegistry& serializers)
    {
        WorldComponentSchema schema;
        ComponentRegistrar registrar(&schema, &serializers, nullptr);
        RegisterEngineComponents(registrar);
        schema.Seal();
        return schema;
    }

    EngineConfig Config;
    RuntimeFrameLoop Loop;
    std::uint64_t LastId = 0;
    std::uint64_t TickIndex = 0;
};

// A door a metre wide, hung on its edge at the origin and turning about up.
struct HungDoor
{
    explicit HungDoor(AuthoredJointScene& scene, PhysicsJoint joint = {},
                      StoragePartitionId jointIn = AuthoredJointScene::kHere,
                      StoragePartitionId doorIn = AuthoredJointScene::kHere)
        : Frame(scene.Solid(AuthoredJointScene::At(Vec3d(-0.5f, 1.0f, 0.0f)), Vec3d(0.5f, 1.0f, 0.1f), std::nullopt,
                            jointIn))
        , Door(scene.Solid(AuthoredJointScene::At(Vec3d(0.5f, 1.0f, 0.0f)), Vec3d(0.5f, 1.0f, 0.05f),
                           BodyMotion::Dynamic, doorIn))
    {
        joint.Kind = JointKind::Hinge;
        joint.A = scene.Named(Frame);
        joint.B = scene.Named(Door);
        Joint = scene.Join(joint, AuthoredJointScene::At(Vec3d(0.0f, 1.0f, 0.0f)), jointIn);
    }

    EntityId Frame;
    EntityId Door;
    EntityId Joint;
};

// Driven to an angle, in radians, and held there.
inline PhysicsJoint DrivenTo(float angle)
{
    return PhysicsJoint{ .MotorMode = JointMotorMode::Position, .MotorTarget = angle };
}
