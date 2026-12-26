#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <authored/VerbInvocation.h>
#include <ecs/EntityId.h>

#include <vector>

class World;

// Entities asked to end in this logic pass (docs/ecs/entity-destruction.md).
struct PendingEntityDestroys
{
    std::vector<EntityId> Entities;
};

// Ends `entity` and everything parented under it once this logic pass ends, so
// no caller has an entity torn out from under it. False off the authority or for
// an entity already gone.
bool RequestEntityDestroy(World& world, EntityId entity);

// Destroys what was asked for, with every descendant through Parent. The frame
// calls this after the fixed logic pass; a test driving systems by hand calls it
// where that pass ends.
void DestroyRequestedEntities(World& world);

class EntityDestroyOperations
{
public:
    explicit EntityDestroyOperations(World& world)
        : Entities(&world)
    {
    }

    SENCHA_VERB("entity.destroy")
    SENCHA_LABEL("Destroy entity")
    SENCHA_PHRASE("Destroy {entity}")
    SENCHA_CATEGORY("Entities")
    SENCHA_DESCRIPTION("Ends the entity and everything parented under it when this logic pass ends.")
    VerbAdmission Destroy(SENCHA_TARGET("entity") SENCHA_LABEL("Entity")
                              SENCHA_DESCRIPTION("The entity to end.") EntityId entity);

    [[nodiscard]] const World& AuthoredWorld() const { return *Entities; }

private:
    World* Entities;
};

#if !defined(SENCHA_CODEGEN)
#  include <world/EntityDestruction.sencha.h>
#endif
