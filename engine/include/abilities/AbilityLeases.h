#pragma once

#include <abilities/ActiveAbilities.h>
#include <authored/LeaseKeys.h>

#include <cstdint>

class VerbDispatcher;
struct AbilityDefinition;

// An activation holds each lease under the number of the op that took it. Its keys come
// from its identity, so a guess and the authority's record hold as one.
[[nodiscard]] LeaseKeys AbilityLeaseKeys(EntityId actor, const AbilityRecord& record);

// Lets go of everything `record` holds. `verbs` may be null, and then nothing is held.
void ReleaseAbilityLeases(VerbDispatcher* verbs, EntityId actor, const AbilityRecord& record, std::uint64_t tick);

// Lets go of what `record` holds for its phase, keeping what it holds for the whole activation.
void ReleasePhaseAbilityLeases(VerbDispatcher* verbs, EntityId actor, const AbilityRecord& record,
                               const AbilityDefinition& definition, std::uint64_t tick);
