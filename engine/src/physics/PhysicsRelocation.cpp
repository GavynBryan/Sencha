#include <physics/PhysicsRegistration.h>

#include "EntityPose.h"

#include <physics/CharacterMoverPool.h>
#include <physics/PhysicsWorld.h>
#include <physics/SensorOverlaps.h>
#include <world/relocation/RelocationRules.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>
#include <utility>
#include <vector>

namespace
{
    void TurnVelocities(RigidBody& body, const RelocationFrame& frame)
    {
        body.LinearVelocity = frame.MapVector(body.LinearVelocity);
        body.AngularVelocity = frame.MapVector(body.AngularVelocity);
    }

    void ForgetSensorPairs(void*, World& world, std::span<const EntityId> group, const RelocationFrame&)
    {
        SensorOverlaps* overlaps = world.TryGetResource<SensorOverlaps>();
        if (overlaps == nullptr)
            return;
        overlaps->ForgetIf([&](const SensorPair& pair) {
            return std::ranges::find(group, pair.Sensor) != group.end()
                || std::ranges::find(group, pair.Activator) != group.end();
        });
    }

    void TurnLeanAxis(VehicleState& state, const RelocationFrame& frame)
    {
        state.Last.LeanAxis = frame.MapVector(state.Last.LeanAxis);
    }

    void MapPlaced(PhysicsJoint& joint, const RelocationFrame& frame)
    {
        if (!joint.Placed.Known)
            return;
        joint.Placed.Position = frame.MapPoint(joint.Placed.Position);
        joint.Placed.Rotation = (frame.Mapping.Rotation * joint.Placed.Rotation).Normalized();
    }

    // Nothing holds two ends together across a mapping. A joint only stays with ends that
    // crossed together, and not where it is also tied to a place in the world.
    void BreakPartedJoints(void*, World& world, std::span<const EntityId> group, const RelocationFrame&)
    {
        if (!world.IsRegistered<PhysicsJoint>())
            return;
        const World& reader = world;
        std::vector<EntityId> parted;
        reader.ForEachComponent<PhysicsJoint>([&](EntityId entity, const PhysicsJoint& joint) {
            const auto crossed = [&](EntityId member) { return std::ranges::find(group, member) != group.end(); };
            const bool a = crossed(ResolvePersistableRef(reader, joint.A));
            const bool b = crossed(ResolvePersistableRef(reader, joint.B));
            const bool hasPlace = joint.Kind == JointKind::Pulley || IsWorldEnd(joint.A) || IsWorldEnd(joint.B);
            if (a != b || (hasPlace && (a || crossed(entity))))
                parted.push_back(entity);
        });
        for (const EntityId joint : parted)
            world.TryGet<PhysicsJoint>(joint)->Broken = true;
    }

    // A live body's pose and velocities are pulled from the backend each step.
    void MirrorBody(void* context, World& world, EntityId entity, const RelocationFrame&)
    {
        PhysicsWorld& simulation = *static_cast<PhysicsWorld*>(context);
        const World& reader = world;
        const PhysicsBodyLink* link = reader.TryGet<PhysicsBodyLink>(entity);
        const bool isPlaced = reader.TryGetIfRegistered<WorldTransform>(entity) != nullptr
            || reader.TryGet<LocalTransform>(entity) != nullptr;
        if (link == nullptr || !link->Body.IsValid() || !isPlaced)
            return;
        const Transform3f pose = PlaceOf(reader, entity);
        simulation.TeleportBody(link->Body, pose.Position, pose.Rotation);
        const RigidBody* body = world.IsRegistered<RigidBody>() ? reader.TryGet<RigidBody>(entity) : nullptr;
        if (body != nullptr && body->Motion == BodyMotion::Dynamic && !body->Asleep)
        {
            simulation.SetLinearVelocity(link->Body, body->LinearVelocity);
            simulation.SetAngularVelocity(link->Body, body->AngularVelocity);
        }
    }

    void MirrorMover(void* context, World& world, EntityId entity, const RelocationFrame&)
    {
        CharacterMoverPool& movers = *static_cast<CharacterMoverPool*>(context);
        const LocalTransform* local = std::as_const(world).TryGet<LocalTransform>(entity);
        if (local != nullptr)
            (void)movers.RestorePosition(world, entity, local->Value.Position);
    }
}

void RegisterPhysicsRelocation(World& world)
{
    SetRelocationRule<RigidBody>(world, RelocationRuleKind::Maps, &RelocateValue<RigidBody, &TurnVelocities>);
    EnsureRelocationRules(world).AddGroupRule(RelocationRules::GroupRule{ .Relocate = &ForgetSensorPairs });
    SetRelocationRule<VehicleState>(world, RelocationRuleKind::Maps, &RelocateValue<VehicleState, &TurnLeanAxis>);
    SetRelocationRule<PhysicsJoint>(world, RelocationRuleKind::Maps, &RelocateValue<PhysicsJoint, &MapPlaced>);
    EnsureRelocationRules(world).AddGroupRule(RelocationRules::GroupRule{ .Relocate = &BreakPartedJoints });
}

void InstallPhysicsBackendRelocation(World& world, PhysicsWorld& simulation, CharacterMoverPool& movers)
{
    SetRelocationRule<PhysicsBodyLink>(world, RelocationRuleKind::Mirrors, &MirrorBody, &simulation);
    SetRelocationRule<CharacterMoverLink>(world, RelocationRuleKind::Mirrors, &MirrorMover, &movers);
}
