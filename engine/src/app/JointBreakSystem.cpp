#include <app/JointBreakSystem.h>

#include <app/GameContexts.h>
#include <authored/AuthoredEventDispatcher.h>
#include <ecs/World.h>
#include <physics/JointBinding.h>
#include <physics/JointBrokenEvent.h>

void JointBreakSystem::Physics(PhysicsContext& ctx)
{
    const World& world = ctx.Entities;
    for (const EntityId entity : Joints.Broken())
        if (const PhysicsJoint* joint = world.TryGet<PhysicsJoint>(entity))
            (void)Events.Announce(entity, JointBroken{ .A = ResolvePersistableRef(world, joint->A),
                                                       .B = ResolvePersistableRef(world, joint->B) });
}
