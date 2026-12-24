#include <app/ActorReadoutCommands.h>

#include <abilities/AbilityActivations.h>
#include <abilities/AbilityGrantEntries.h>
#include <abilities/AbilityGrants.h>
#include <abilities/AbilityRegistry.h>
#include <abilities/ActiveAbilities.h>
#include <app/Engine.h>
#include <app/VocabularyCommands.h>
#include <attributes/AttributeRegistry.h>
#include <attributes/AttributeSet.h>
#include <core/console/ConsoleService.h>
#include <ecs/EntityText.h>
#include <ecs/World.h>
#include <world/RuntimeWorld.h>
#include <world/identity/PersistableRef.h>

#include <format>
#include <string_view>

namespace
{
ConsoleResult Refused(ConsoleStatus status, std::string message)
{
    ConsoleResult result;
    result.Status = status;
    result.Error(std::move(message));
    return result;
}

// The actor the line names, or the refusal that says why there is none.
EntityId ActorOf(const World& world, std::span<const std::string> args, std::string_view usage, ConsoleResult& refusal)
{
    if (args.size() > 1)
    {
        refusal = Refused(ConsoleStatus::InvalidArguments, std::format("usage: {}", usage));
        return {};
    }
    const std::string_view text = args.empty() ? kConsoleSelf : std::string_view(args[0]);
    const EntityId actor = ConsoleEntity(world, text);
    if (!actor.IsValid())
        refusal = Refused(ConsoleStatus::InvalidArguments,
                          std::format("'{}' names no living entity: write @me, index:generation or a persistent id",
                                      text));
    return actor;
}

std::string_view KindName(AbilityGrantKind kind)
{
    switch (kind)
    {
    case AbilityGrantKind::Authored: return "authored";
    case AbilityGrantKind::Effect: return "effect";
    case AbilityGrantKind::Request: return "request";
    case AbilityGrantKind::Transient: return "transient";
    }
    return "unknown";
}

std::string EntityName(EntityId entity)
{
    if (!entity.IsValid())
        return "none";
    std::string text;
    AppendEntityText(text, entity);
    return text;
}

std::string GrantLine(const World& world, const AbilityRegistry& registry, const AbilityGrantEntries* entries,
                      const AbilityGrant& grant)
{
    const AbilityGrantEntry* entry = entries != nullptr ? entries->Find(grant.Entry) : nullptr;
    std::string line = std::format("{} key={} kind={} source={}", registry.GetName(grant.Ability),
                                   entry != nullptr ? std::string_view(entry->Key) : std::string_view("?"),
                                   KindName(grant.Kind), EntityName(ResolvePersistableRef(world, grant.Source)));
    if (entry != nullptr)
        for (const AuthoredParameterValue& parameter : entry->Parameters)
            line += parameter.Text ? std::format(" {}=\"{}\"", parameter.Key, *parameter.Text)
                                   : std::format(" {}={}", parameter.Key, parameter.Value.value_or(0.0));
    return line;
}

void ListRunning(const World& world, const AbilityRegistry& registry, EntityId actor, ConsoleResult& result)
{
    const ActiveAbilities* active = world.TryGet<ActiveAbilities>(actor);
    const AbilityActivations* activations = world.TryGetResource<AbilityActivations>();
    if (active == nullptr || activations == nullptr)
        return;
    for (std::size_t slot = 0; slot < std::size(active->Slots); ++slot)
    {
        if (!active->Slots[slot].IsValid())
            continue;
        const AbilityRecord& record = activations->Record(*active, slot);
        if (record.State != AbilityRecordState::Live)
            continue;
        const AbilityDefinition* definition = registry.Get(record.Key.Ability);
        const std::string_view phase = definition != nullptr && record.Phase < definition->Phases.size()
                                           ? std::string_view(definition->Phases[record.Phase].Key)
                                           : std::string_view("?");
        result.Info(std::format("running {} phase={}{}", registry.GetName(record.Key.Ability), phase,
                                record.Predicted ? " (predicted)" : ""));
    }
}
} // namespace

ConsoleResult RunAbilityListCommand(const World& world, std::span<const std::string> args)
{
    ConsoleResult result;
    const EntityId actor = ActorOf(world, args, "ability.list [entity]", result);
    if (!actor.IsValid())
        return result;
    const AbilityRegistry* registry = world.TryGetResource<AbilityRegistry>();
    if (registry == nullptr || !world.IsRegistered<AbilityGrants>() || world.TryGet<AbilityGrants>(actor) == nullptr)
        return Refused(ConsoleStatus::ExecutionFailed, std::format("{} holds no abilities", EntityName(actor)));
    const AbilityGrantEntries* entries = world.TryGetResource<AbilityGrantEntries>();
    const std::span<const AbilityGrant> grants = AbilityGrantsOf(world, actor);
    result.Info(std::format("{}: {} grants", EntityName(actor), grants.size()));
    for (const AbilityGrant& grant : grants)
        result.Info(GrantLine(world, *registry, entries, grant));
    ListRunning(world, *registry, actor, result);
    return result;
}

ConsoleResult RunAttributeListCommand(const World& world, std::span<const std::string> args)
{
    ConsoleResult result;
    const EntityId actor = ActorOf(world, args, "attribute.list [entity]", result);
    if (!actor.IsValid())
        return result;
    const AttributeRegistry* registry = world.TryGetResource<AttributeRegistry>();
    const AttributeSet* set = world.IsRegistered<AttributeSet>() ? world.TryGet<AttributeSet>(actor) : nullptr;
    if (registry == nullptr || set == nullptr)
        return Refused(ConsoleStatus::ExecutionFailed, std::format("{} has no attributes", EntityName(actor)));
    result.Info(std::format("{}: {} attributes", EntityName(actor), static_cast<unsigned>(set->Size())));
    for (std::uint8_t i = 0; i < set->Size(); ++i)
        result.Info(std::format("{} base={:g} current={:g}", registry->GetName(set->Ids[i]), set->Base[i],
                                set->Current[i]));
    return result;
}

void RegisterActorReadoutCommands(ConsoleService& console, Engine& engine)
{
    console.Registry().RegisterCommand({
        .Name = "ability.list",
        .Owner = "engine",
        .Usage = "ability.list [entity]",
        .Help = "Lists the abilities an actor is granted, under which keys and from what, and what it is running. "
                "Grant and revoke with `verb ability.grant` and `verb ability.revoke`.",
        .Examples = { "ability.list", "ability.list 12:1" },
        .Flags = ConsoleCommandFlags::Developer,
        .RequiredPhase = ConsolePhase::GameLoaded,
        .Callback = [&engine](ConsoleExecutionContext&, std::span<const std::string> args) {
            return RunAbilityListCommand(engine.World().Entities(), args);
        },
    });
    console.Registry().RegisterCommand({
        .Name = "attribute.list",
        .Owner = "engine",
        .Usage = "attribute.list [entity]",
        .Help = "Lists an entity's attributes with their base and current values. Change them with "
                "`verb effect.apply`.",
        .Examples = { "attribute.list", "attribute.list 12:1" },
        .Flags = ConsoleCommandFlags::Developer,
        .RequiredPhase = ConsolePhase::GameLoaded,
        .Callback = [&engine](ConsoleExecutionContext&, std::span<const std::string> args) {
            return RunAttributeListCommand(engine.World().Entities(), args);
        },
    });
}
