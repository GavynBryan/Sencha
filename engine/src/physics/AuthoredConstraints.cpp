#include "AuthoredConstraints.h"

#include <ecs/EntityText.h>
#include <ecs/World.h>
#include <physics/PhysicsWorld.h>
#include <world/identity/PersistableRef.h>

#include <tuple>

void OrderBySaveIdentity(const World& world, PhysicsWorld& simulation, std::span<const EntityConstraint> constraints)
{
    struct Placing
    {
        PersistentEntityId Id;
        EntityId Entity;
        PhysicsConstraintId Constraint;
    };
    std::vector<Placing> live;
    for (const EntityConstraint& made : constraints)
        if (simulation.IsConstraintValid(made.Constraint))
            live.push_back({ PersistableRefOf(world, made.Entity).Target, made.Entity, made.Constraint });
    std::ranges::sort(live, {}, [](const Placing& placing) {
        return std::tuple(!placing.Id.IsValid(), placing.Id.Value, placing.Entity);
    });
    std::vector<PhysicsConstraintId> order;
    order.reserve(live.size());
    for (const Placing& placing : live)
        order.push_back(placing.Constraint);
    simulation.OrderConstraints(order);
}

std::string NameForLog(const World& world, EntityId entity)
{
    if (const PersistentEntityId id = PersistableRefOf(world, entity).Target; id.IsValid())
        return PersistentEntityIdToString(id);
    std::string name;
    AppendEntityText(name, entity);
    return name;
}
