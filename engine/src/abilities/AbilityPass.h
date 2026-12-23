#pragma once

#include <abilities/AbilityDefinition.h>
#include <abilities/AbilityGrants.h>
#include <abilities/AbilityActivations.h>
#include <abilities/AbilityLocals.h>
#include <abilities/AbilitySystem.h>
#include <abilities/AbilityTrace.h>
#include <abilities/ActiveAbilities.h>
#include <authored/AuthoredValue.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <input/InputActionState.h>
#include <time/ActorTime.h>
#include <time/FrameClock.h>

#include <abilities/AbilityCostProviders.h>
#include <effects/EffectCost.h>
#include <effects/EffectId.h>

#include <cstdint>
#include <optional>
#include <vector>

class AbilityPredictionJournal;
struct AbilityParameterValue;
class AbilityRegistry;
class AttributeRegistry;
class GameplayTagRegistry;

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

// How many cues one op has logged at one target this tick: the next one's ordinal.
struct AbilityCueEmission
{
    EntityId Actor;
    std::uint64_t Activation = 0;
    std::uint16_t Op = 0;
    EntityId Target;
    std::uint8_t Count = 0;
};

struct AbilityCostBatch
{
    const AbilityCostProviderDefinition* Provider = nullptr;
    std::uint32_t Begin = 0;
    std::uint32_t End = 0;
};

// What one pass reuses from the last, as a World resource.
struct AbilityPassBuffers
{
    std::vector<AuthoredValue> Inputs;
    AuthoredValue Answer;
    std::vector<EffectCostRow> EffectCosts;
    std::vector<AuthoredValue> CostArguments;
    std::vector<AbilityCostRow> CostRows;
    std::vector<std::uint8_t> CostRowGroups;
    std::vector<std::uint32_t> CostRowArguments;
    std::vector<AbilityCostBatch> CostBatches;
    std::vector<AuthoredValue> CostTranslating;
    std::vector<AbilityCueEmission> Emitted;
    std::vector<GameplayTagId> StartTags;
};

struct AbilityCommitResult
{
    bool Paid = false;
    // The cost group whose check failed, when one did.
    std::uint8_t Group = 0;
};

struct AbilityStart
{
    int Slot = -1;
    // None as well when a client leaves the start to the authority.
    AbilityRefusal Refusal = AbilityRefusal::None;

    [[nodiscard]] bool Started() const { return Slot >= 0; }
};

// One fixed tick's ability work, over every actor. Owner-thread only; the operations
// it invokes may create and destroy entities, so it is never run inside a query.
class AbilityPass
{
public:
    // `predicting`: a client's guesses at its own pawn (docs/gameplay/abilitykit.md,
    // "Prediction").
    AbilityPass(World& world, AbilityPassBuffers& buffers, const AbilityHost& host, const FixedSimTime& now,
                std::uint32_t stepBudget, std::uint32_t lingerTicks, bool predicting = false);

    [[nodiscard]] std::uint64_t Tick() const { return Now.TickIndex; }

    // Admission: everything a start needs, checked without changing anything.
    [[nodiscard]] AbilityRefusal CanActivate(const AbilityActor& actor, const AbilityGrant& grant,
                                             std::uint16_t& failing);
    // Admits and starts, then runs the new record until it waits or ends.
    AbilityStart TryStart(const AbilityActor& actor, const AbilityGrant& grant, AbilityActivationKey key,
                          std::uint8_t triggerAction, EntityId instigator);
    // Traces a start turned away.
    AbilityStart Refuse(EntityId actor, const AbilityActivationKey& key, AbilityRefusal refusal,
                        std::uint16_t failing = kAbilityNoCondition);

    // Live and this machine's to run: every record on the authority, a client's own
    // guesses. Nothing changes a record this does not hold for.
    [[nodiscard]] bool Runs(const AbilityActor& actor, std::size_t slot) const;

    void Run(const AbilityActor& actor, std::size_t slot);
    // Every hold of the record's phase that can complete has, and it holds one.
    [[nodiscard]] bool HoldsCompleted(const AbilityActor& actor, std::size_t slot);
    void End(const AbilityActor& actor, std::size_t slot, AbilityEndReason reason, std::uint16_t element = 0xFFFF);

    void Sweep(const AbilityActor& actor);
    void Advance(const AbilityActor& actor);
    void Linger(const AbilityActor& actor);

    [[nodiscard]] const AbilityDefinition* DefinitionOf(const AbilityRecord& record) const;
    void Trace(AbilityTraceRecord record);

private:
    // Conditions and values (AbilityConditions.cpp).
    [[nodiscard]] bool Holds(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition,
                             std::uint16_t condition);
    [[nodiscard]] bool AllHold(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition,
                               const std::vector<std::uint16_t>& conditions, std::uint16_t& failing);
    void Evaluate(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition,
                  const AbilityValue& value, AuthoredValue& out);
    [[nodiscard]] AuthoredValue ParameterValue(const AbilityActor& actor, std::size_t slot,
                                               const AbilityDefinition& definition, const AbilityValue& value) const;
    [[nodiscard]] static AuthoredValue LocalValue(const AbilityActor& actor, std::size_t slot,
                                                  const AbilityDefinition& definition, const AbilityValue& value);
    [[nodiscard]] double Number(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition,
                                const AbilityValue& value);
    [[nodiscard]] EntityId EntityOf(const AbilityActor& actor, std::size_t slot, const AbilityValue& value) const;
    [[nodiscard]] const AbilityGrant* GrantOf(const AbilityActor& actor, std::size_t slot) const;
    // What the grant entry gives `parameter`; null when there is no entry to read.
    [[nodiscard]] const AbilityParameterValue* ParameterOf(const AbilityActor& actor, std::size_t slot,
                                                           std::uint8_t parameter) const;
    // The condition's own tags, then the tags its parameters name.
    [[nodiscard]] bool TagsHold(const AbilityActor& actor, std::size_t slot, const AbilityCondition& condition) const;
    [[nodiscard]] std::uint64_t PhaseTicks(const AbilityActor& actor, const AbilityRecord& record,
                                           const AbilityDefinition& definition) const;
    [[nodiscard]] std::uint64_t ClockOf(const AbilityActor& actor, AbilityTimeDomain domain) const;

    // Costs (AbilityCommit.cpp).
    [[nodiscard]] AbilityCommitResult CheckCosts(const AbilityActor& actor, std::size_t slot,
                                                 const AbilityDefinition& definition, std::uint8_t groups,
                                                 bool cooldown, EntityId source);
    [[nodiscard]] std::optional<std::uint8_t> CheckResources(const AbilityActor& actor, std::size_t slot,
                                                             const AbilityDefinition& definition, std::uint8_t groups,
                                                             EntityId source);
    AbilityCommitResult Commit(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition,
                               std::uint8_t groups);
    void StartCooldown(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition);
    [[nodiscard]] bool StartTagsFit(const AbilityActor& actor, const AbilityDefinition& definition, bool cooldown,
                                    bool costed);

    // Execution (AbilityPass.cpp).
    void EnterPhase(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition,
                    std::uint8_t phase);
    void LeavePhase(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition,
                    bool runExit);
    void ReleaseLeases(const AbilityActor& actor, std::size_t slot);
    bool RunOps(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition,
                const std::vector<std::uint16_t>& ops);
    bool RunOp(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition,
               std::uint16_t index);
    bool Operate(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition,
                 std::uint16_t index);
    bool GoesOnAfterInvoke(const AbilityActor& actor, std::size_t slot, const AbilityOp& op, VerbAnswer answer,
                           std::uint16_t index);
    void Pulse(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition);
    // Where a cue happened, as its `at` value says.
    struct CuePlace
    {
        Vec3d Point = Vec3d::Zero();
        Vec3d Normal = Vec3d::Zero();
        EntityId Target;
    };
    [[nodiscard]] static CuePlace PlaceOf(const AuthoredValue& at);
    [[nodiscard]] bool Live(const AbilityActor& actor, std::size_t slot) const;
    // An ended guess stays while the authority's copy of it still runs.
    [[nodiscard]] bool AuthorityRuns(const AbilityActor& actor, const AbilityRecord& guess) const;
    // Whether a client's guess runs `op` at its ability's prediction level.
    [[nodiscard]] bool Predicts(const AbilityDefinition& definition, const AbilityOp& op) const;
    [[nodiscard]] LeaseOwner OwnerOf(const AbilityActor& actor, std::size_t slot, std::uint8_t op) const;
    void Write(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition, std::uint8_t local,
               const AuthoredValue& answer, bool answered, const AbilityHitLayout& hit = {});
    int ClaimSlot(const AbilityActor& actor);
    [[nodiscard]] std::uint8_t NextCueOrdinal(EntityId actor, std::uint64_t activation, std::uint16_t op,
                                              EntityId target);

    World& Entities;
    AbilityHost Host;
    FixedSimTime Now;
    std::uint32_t StepBudget;
    std::uint32_t LingerTicks;
    bool Predicting = false;
    const AbilityRegistry* Abilities = nullptr;
    const GameplayTagRegistry* TagRegistry = nullptr;
    const AttributeRegistry* Attributes = nullptr;
    AbilityTrace* History = nullptr;
    AbilityPredictionJournal* Journal = nullptr;

    // The op being run with `targets`, and its current element.
    EntityId Target;
    // Valid only while a grant is admitted, before it has a record.
    AbilityGrant Admitting{};
    // Borrowed from the World's AbilityPassBuffers, so a warm pass allocates nothing.
    std::vector<AuthoredValue>& Inputs;
    AuthoredValue& Answer;
    std::vector<EffectCostRow>& EffectCosts;
    std::vector<AuthoredValue>& CostArguments;
    std::vector<AbilityCostRow>& CostRows;
    std::vector<std::uint8_t>& CostRowGroups;
    std::vector<std::uint32_t>& CostRowArguments;
    std::vector<AbilityCostBatch>& CostBatches;
    std::vector<AuthoredValue>& CostTranslating;
    std::vector<AbilityCueEmission>& Emitted;
    std::vector<GameplayTagId>& StartTags;
};
