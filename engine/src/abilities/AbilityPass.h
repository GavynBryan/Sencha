#pragma once

#include "AbilityActor.h"
#include "AbilityInputs.h"

#include <abilities/AbilityCapacity.h>
#include <abilities/AbilityDefinition.h>
#include <abilities/AbilitySystem.h>
#include <abilities/AbilityTrace.h>
#include <abilities/ActiveAbilities.h>
#include <authored/AuthoredEvaluator.h>
#include <authored/AuthoredValue.h>
#include <ecs/World.h>
#include <time/FrameClock.h>

#include <abilities/AbilityCostProviders.h>
#include <effects/EffectCost.h>
#include <effects/EffectId.h>

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

class AbilityPredictionJournal;
class AbilityRegistry;
class AttributeRegistry;
class GameplayTagRegistry;

// How many cues one op has logged at one target this tick: the next one's ordinal.
struct AbilityCueEmission
{
    EntityId Actor;
    std::uint64_t Activation = 0;
    std::uint16_t Op = 0;
    EntityId Target;
    std::uint8_t Count = 0;
};

// An entity a cue is given at.
struct AbilityCueTarget
{
    // Place.Target is the entity.
    AbilityCuePlace Place;
    std::uint64_t Name = 0; // AbilityCueEntry::TargetName
    // Whether other machines are told of it at all.
    bool IsReplicated = false;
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
    AuthoredEvaluator Evaluator;
    AuthoredValue Scratch;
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
    // Whether another of `ability` may run beside what the actor is running.
    [[nodiscard]] AbilityRefusal RoomToRun(const AbilityActor& actor, AbilityId ability,
                                           const AbilityDefinition& definition) const;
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
    // What an ability's values read for one record, or for a grant that has none yet.
    [[nodiscard]] AbilityInputs InputsOf(const AbilityActor& actor, std::size_t slot,
                                         const AbilityDefinition& definition) const;
    [[nodiscard]] AuthoredReadContext Reading(const AbilityInputs& inputs) const;
    [[nodiscard]] bool Passes(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition,
                             std::uint16_t condition);
    [[nodiscard]] bool AllHold(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition,
                               const std::vector<std::uint16_t>& conditions, std::uint16_t& failing);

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
    // Where it was given.
    Vec3d GiveCue(const AbilityActor& actor, std::size_t slot, const AbilityOp& op, const AbilityInputs& inputs,
                  std::uint16_t index);
    static void GivePulseCue(AbilityRecord& record, const AbilityOp& op, const AbilityCuePlace& place);
    void LogCue(const AbilityActor& actor, const AbilityRecord& record, std::uint16_t op, GameplayTagId cue,
                const AbilityCuePlace& place, const AbilityCueTarget& target);
    [[nodiscard]] AbilityCueTarget CueTargetOf(EntityId entity) const;
    // Keeps where each of the entities local is, before the ops of a list run on them.
    void NoteCueTargets(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition);
    // Null for one that was gone before the list.
    [[nodiscard]] const AbilityCueTarget* NotedCueTarget(EntityId entity) const;
    bool Operate(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition,
                 std::uint16_t index);
    bool GoesOnAfter(const AbilityActor& actor, std::size_t slot, VerbAnswer answer, AbilityEndReason refused,
                     std::uint16_t index);
    VerbAnswer AcquireHold(const AbilityActor& actor, std::size_t slot, const AbilityOp& op,
                           const AuthoredReadContext& reading, std::uint16_t index);
    void Pulse(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition);
    [[nodiscard]] AbilityCuePlace PlaceOf(const AbilityActor& actor, std::size_t slot, const AbilityOp& op,
                                          const AbilityInputs& inputs);
    [[nodiscard]] bool Live(const AbilityActor& actor, std::size_t slot) const;
    // An ended guess stays while the authority's copy of it still runs.
    [[nodiscard]] bool AuthorityRuns(const AbilityActor& actor, const AbilityRecord& guess) const;
    // Whether a client's guess runs `op` at its ability's prediction level.
    [[nodiscard]] bool Predicts(const AbilityDefinition& definition, const AbilityOp& op) const;
    // Writes what a query or a set found, or that it found nothing, into the local of `op`. `atPlace` is which way things
    // fall at the place a set copies.
    void Write(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition, const AbilityOp& op,
               const AuthoredValue* found, const std::optional<GravityFrame>& atPlace);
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

    // Both are what InputsOf hands on for a port to read. The element an op with `targets` is on:
    EntityId Target;
    // The grant being admitted, which has no record yet:
    AbilityGrant Admitting{};
    // The entities local of activation NotedOf as the list of ops at hand found it, for a cue given at one that an
    // earlier op of the list ended.
    std::array<AbilityCueTarget, kAbilityEntityListCapacity> Noted{};
    std::uint64_t NotedOf = 0;
    // Borrowed from the World's AbilityPassBuffers, so a warm pass allocates nothing.
    AuthoredEvaluator& Evaluator;
    AuthoredValue& Scratch;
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
