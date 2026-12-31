#pragma once

#include <abilities/AbilityCostProviders.h>
#include <abilities/AbilityDeclaration.h>
#include <attributes/AttributeId.h>
#include <authored/AuthoredCondition.h>
#include <authored/VerbBinding.h>
#include <core/metadata/DataSchema.h>
#include <effects/EffectId.h>
#include <gameplay_tags/GameplayTagId.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// An ability declared into one World: every name resolved to that World's ids, and
// every element in flat tables addressed by index. Keys stay beside the indices for
// traces and diagnostics. Built by ResolveAbilityDeclaration.

inline constexpr std::uint16_t kAbilityNoCondition = 0xFFFF;
inline constexpr std::uint8_t kAbilityEndPhase = 0xFF;
inline constexpr std::uint8_t kAbilityNoLocal = 0xFF;
inline constexpr std::uint8_t kAbilityNoParameter = 0xFF;
inline constexpr std::uint8_t kAbilityNoPulseCue = 0xFF;

enum class AbilityInputKind : std::uint8_t
{
    Port,
    Parameter,
    // A local, zero or no entity while it is unset.
    Local,
    // A local, nothing while it is unset or its hit struck nothing.
    LocalIfSet,
    Attribute,
    // Whether a hit local struck something.
    Struck,
    // Whether the entity a local named has ended.
    TargetLost,
    // Whether the input that started the activation is held.
    TriggerHeld,
};

// One thing an ability's values and conditions read, by its index in
// AbilityDefinition::Inputs. AbilityInputs answers it for one activation.
struct AbilityInput
{
    AbilityInputKind Kind = AbilityInputKind::Port;
    AbilityPort Port = AbilityPort::Actor;
    std::uint8_t Local = kAbilityNoLocal;
    AbilityHitField Field = AbilityHitField::None;
    std::uint8_t Parameter = kAbilityNoParameter;
    AttributeId Attribute{};
    // The kind a number is handed on as: what the field it feeds declares.
    DataFieldKind As = DataFieldKind::Float;

    friend bool operator==(const AbilityInput&, const AbilityInput&) = default;
};

// Where a query's answer holds each member of a hit, found by name when it resolved.
struct AbilityHitLayout
{
    std::uint8_t Hit = 0;
    std::uint8_t Entity = 1;
    std::uint8_t Point = 2;
    std::uint8_t Normal = 3;
    // None for a query that does not say which way is up there.
    std::optional<std::uint8_t> Up;
};

struct AbilityOp
{
    std::string Key;
    AbilityOpKind Kind = AbilityOpKind::Invoke;
    std::uint16_t When = kAbilityNoCondition;
    // Invoke, Lease: the binding, and one value per binding input in its order.
    CompiledVerbBinding Binding;
    std::vector<CompiledAuthoredValue> Inputs;
    std::uint8_t Targets = kAbilityNoLocal;
    // Invoke: runs on the first of a phase's pulses and on each so many after it.
    std::uint32_t EveryPulses = 1;
    // Lease: held until the activation ends, not until its phase does.
    bool ForActivation = false;
    // Query, Set: the local written, from `From`; and where a hit's members are in a query's answer.
    std::uint8_t Local = kAbilityNoLocal;
    AbilityHitLayout HitFields;
    CompiledAuthoredValue From;
    // Commit: a bit per cost group.
    std::uint8_t Groups = 0;
    // Commit, Invoke: a refusal ends the activation.
    bool EndsOnFail = false;
    GameplayTagId Cue;
    std::optional<CompiledAuthoredValue> At;
    // The local when `At` is a whole hit, whose normal and entity the cue has with its point.
    std::uint8_t AtHit = kAbilityNoLocal;
    // Its number among the cues of its phase's pulse, which AbilityRecord::PulseCues carries. None for a discrete cue,
    // which the cue log does: one outside a pulse, or given at each of `Targets`.
    std::uint8_t PulseCue = kAbilityNoPulseCue;
};

struct AbilityTransition
{
    std::string Key;
    AbilityTransitionTrigger Trigger = AbilityTransitionTrigger::Immediate;
    std::uint32_t Ticks = 0;
    std::uint16_t When = kAbilityNoCondition;
    std::uint8_t To = kAbilityEndPhase;
};

// Indices into AbilityDefinition::Ops, run one after another.
struct AbilityOpSequence
{
    std::vector<std::uint16_t> Ops;
    // One of them gives a cue at each of the entities local.
    bool GivesCuesAtTargets = false;

    [[nodiscard]] auto begin() const { return Ops.begin(); }
    [[nodiscard]] auto end() const { return Ops.end(); }
};

struct AbilityPhase
{
    std::string Key;
    std::string Name;
    AbilityTimeDomain Domain = AbilityTimeDomain::Actor;
    std::uint32_t ProgressTicks = 0;
    AbilityOpSequence Enter;
    bool Pulses = false;
    std::uint32_t PulseEvery = 1;
    bool PulseFirstOnEntry = true;
    AbilityOpSequence PulseOps;
    AbilityOpSequence Hold;
    AbilityOpSequence Exit;
    std::vector<GameplayTagId> Present;
    std::vector<std::uint16_t> Continue;
    std::vector<AbilityTransition> Then;
};

struct AbilityCostResource
{
    std::string Key;
    AbilityCostProviderHandle Provider;
    std::vector<CompiledAuthoredValue> Arguments;
};

struct AbilityCostGroup
{
    std::string Key;
    std::string Name;
    AbilityCostTiming Timing = AbilityCostTiming::Commit;
    AbilityCostRepeat Repeat = AbilityCostRepeat::Once;
    AbilityCostTarget Target = AbilityCostTarget::Actor;
    std::vector<EffectId> Effects;
    std::vector<AbilityCostResource> Resources;
};

struct AbilityCooldown
{
    EffectId Effect;
    AbilityCooldownStart Start = AbilityCooldownStart::OnStart;
    std::uint8_t Group = 0;
};

struct AbilityDefinition
{
    std::string DisplayName;
    // What a grant inherits; still names, resolved per grant by the binding table.
    std::optional<AbilityBindingDecl> InputDefault;
    std::vector<AbilityInput> Inputs;
    std::vector<CompiledAuthoredCondition> Conditions;
    std::vector<std::uint16_t> Activation;
    std::vector<std::uint16_t> Continuation;
    std::vector<std::uint16_t> CancelOn;
    std::vector<GameplayTagId> OwnedTags;
    std::vector<GameplayTagId> CancelTags;
    std::uint8_t Instances = 1;
    std::vector<AbilityLocalDecl> Locals;
    std::uint8_t EntitiesLocal = kAbilityNoLocal;
    std::vector<AuthoredParameter> Parameters;
    std::vector<AbilityOp> Ops;
    // Stable names of the components its operations act on in whoever runs it, each once.
    std::vector<std::string> ActorComponents;
    std::vector<AbilityPhase> Phases;
    std::vector<AbilityCostGroup> Costs;
    std::optional<AbilityCooldown> Cooldown;
    AbilityPredictionLevel Prediction = AbilityPredictionLevel::Presentation;
    bool CancelOnReload = true;
    // A bit per cost group paid at Start.
    std::uint8_t StartGroups = 0;
};
