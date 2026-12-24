#pragma once

#include <abilities/AbilityActivations.h>
#include <abilities/AbilityGrants.h>
#include <abilities/AbilityLocals.h>
#include <abilities/ActiveAbilities.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <input/InputActionState.h>

#include <cstddef>
#include <span>

// One actor's components, fetched again at every use: an operation an ability
// invokes may change the actor's archetype, and a pointer held across it would
// dangle.
struct AbilityActor
{
    World* Entities = nullptr;
    EntityId Entity;
    InputActionView Input;
    InputActionSourceId Source = kLocalInputActionSource;
    AbilityActivations* Activations = nullptr;
    const AbilityGrantLists* GrantLists = nullptr;

    [[nodiscard]] ActiveAbilities& Active() const { return *Entities->TryGet<ActiveAbilities>(Entity); }
    [[nodiscard]] AbilityRecord& Record(std::size_t slot) const { return Activations->Record(Active(), slot); }
    [[nodiscard]] AbilityRecordLocals& Locals(std::size_t slot) const { return Activations->Locals(Active(), slot); }
    [[nodiscard]] const AbilityGrants* GrantRow() const
    {
        return static_cast<const World&>(*Entities).TryGet<AbilityGrants>(Entity);
    }
    [[nodiscard]] std::span<const AbilityGrant> Grants() const
    {
        const AbilityGrants* grants = GrantRow();
        return grants != nullptr ? GrantLists->Read(grants->Entries) : std::span<const AbilityGrant>{};
    }
    [[nodiscard]] const AbilityGrant* Grant(AbilityGrantId id) const { return FindAbilityGrant(Grants(), id); }
    [[nodiscard]] GameplayTagContainer* Tags() const { return Entities->TryGet<GameplayTagContainer>(Entity); }
    [[nodiscard]] bool Alive() const { return Entities->IsAlive(Entity); }
};
