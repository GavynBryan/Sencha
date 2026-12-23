#include <abilities/ActiveAbilities.h>

#include <abilities/AbilityActivations.h>
#include <abilities/AbilityBindingNames.h>

#include <core/hash/Fnv1a.h>

#include <array>

namespace
{
    constexpr std::array<AbilityNamed<AbilityEndReason>, 20> kEndReasonNames{ {
        { "none", AbilityEndReason::None },
        { "completed", AbilityEndReason::Completed },
        { "input released", AbilityEndReason::InputReleased },
        { "input interrupted", AbilityEndReason::InputInterrupted },
        { "input lost", AbilityEndReason::InputLost },
        { "grant revoked", AbilityEndReason::GrantRevoked },
        { "continuation failed", AbilityEndReason::ContinuationFailed },
        { "cancel triggered", AbilityEndReason::CancelTriggered },
        { "cancelled by an ability", AbilityEndReason::CancelledByAbility },
        { "target lost", AbilityEndReason::TargetLost },
        { "commit failed", AbilityEndReason::CommitFailed },
        { "lease refused", AbilityEndReason::LeaseRefused },
        { "actor ended", AbilityEndReason::ActorEnded },
        { "zone detached", AbilityEndReason::ZoneDetached },
        { "authority denied", AbilityEndReason::AuthorityDenied },
        { "hot reload", AbilityEndReason::HotReload },
        { "cancelled", AbilityEndReason::ExplicitCancel },
        { "step budget", AbilityEndReason::StepBudget },
        { "capacity exceeded", AbilityEndReason::CapacityExceeded },
        { "invoke refused", AbilityEndReason::InvokeRefused },
    } };
} // namespace

std::string_view AbilityEndReasonName(AbilityEndReason reason)
{
    const std::string_view name = AbilityNameOf(kEndReasonNames, reason);
    return name.empty() ? "unknown" : name;
}

std::uint64_t AbilityActivationIdentity(const AbilityActivationKey& key, std::uint32_t abilityWireKey,
                                        AbilityGrantId grant)
{
    std::uint64_t hash = kFnv1aOffsetBasis;
    HashFnv1aValue(hash, key.CommandTick);
    HashFnv1aValue(hash, abilityWireKey);
    HashFnv1aValue(hash, key.Origin);
    HashFnv1aValue(hash, grant.Value);
    return hash == 0 ? 1u : hash;
}

bool IsAbilityRecordShadowed(const ActiveAbilities& active, const AbilityActivations& activations, std::size_t slot)
{
    const AbilityRecord& record = activations.Record(active, slot);
    if (record.State == AbilityRecordState::Free || record.Predicted)
        return false;
    for (std::size_t i = 0; i < kAbilitySlotCapacity; ++i)
    {
        const AbilityRecord& other = activations.Record(active, i);
        if (other.Predicted && other.State != AbilityRecordState::Free && other.Identity == record.Identity)
            return true;
    }
    return false;
}
