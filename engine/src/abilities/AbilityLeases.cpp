#include <abilities/AbilityLeases.h>

#include <abilities/AbilityDefinition.h>
#include <authored/VerbDispatcher.h>

namespace
{
VerbInvocationSource LettingGoFor(EntityId actor, const AbilityRecord& record, std::uint64_t tick)
{
    return { .Producer = actor, .Instigator = record.Instigator, .Tick = tick };
}
} // namespace

LeaseKeys AbilityLeaseKeys(EntityId actor, const AbilityRecord& record)
{
    return { actor, "ability", record.Identity };
}

void ReleaseAbilityLeases(VerbDispatcher* verbs, EntityId actor, const AbilityRecord& record, std::uint64_t tick)
{
    if (verbs != nullptr)
        verbs->ReleaseLeases(AbilityLeaseKeys(actor, record), LettingGoFor(actor, record, tick));
}

void ReleasePhaseAbilityLeases(VerbDispatcher* verbs, EntityId actor, const AbilityRecord& record,
                               const AbilityDefinition& definition, std::uint64_t tick)
{
    if (verbs == nullptr)
        return;
    const LeaseKeys keys = AbilityLeaseKeys(actor, record);
    verbs->ReleaseLeases(keys, LettingGoFor(actor, record, tick), [&](const HeldLease& held) {
        return !definition.Ops[keys.NumberOf(held.Owner)].ForActivation;
    });
}
