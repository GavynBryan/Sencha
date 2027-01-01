#pragma once

#include <abilities/AbilityDeclaration.h>
#include <assets/data/DataAssetTypeRegistry.h>
#include <core/metadata/DataSchema.h>

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

inline constexpr std::string_view kAbilityDefinitionType = "ability.definition";

void RegisterAbilityDefinitionData(DataAssetTypeRegistry& types, DataSchemaRegistry& schemas);

// Reads `data` into a declaration and checks everything that needs no World:
// keys, references between elements, reachability, zero-time cycles, cost and
// commit placement, guards on values that may be empty, capacities. True when
// nothing found is an error. Effect and asset references are appended to
// `dependencies`.
[[nodiscard]] bool CompileAbilityDeclaration(const JsonValue& data,
                                             AbilityDeclaration& out,
                                             std::vector<AssetRef>& dependencies,
                                             std::vector<AbilityDiagnostic>& diagnostics);

// What kind of op `op` is in a file, a lease by the member that names it; none for one that says no kind there is.
[[nodiscard]] std::optional<AbilityOpKind> AbilityOpKindOf(const JsonValue& op);
// The members an op of `kind` may have in a file; any other is refused.
[[nodiscard]] std::span<const std::string_view> AbilityOpMembers(AbilityOpKind kind);
// Whether a commit can pay a cost group paid then and so often, in a phase's pulse or outside one.
[[nodiscard]] bool CanCommitPay(AbilityCostTiming timing, AbilityCostRepeat repeat, bool inPulse);

// Where an ability document declares its parameter `index`.
[[nodiscard]] std::string AbilityParameterPath(std::size_t index);

// Grant entries -- { key, ability: { "data": ... }, binding? } -- wherever content
// states them outside a scene: an effect's granted_abilities. True when none is
// malformed; ability references are appended to `dependencies`.
[[nodiscard]] bool ParseAbilityGrantEntries(const JsonValue& list,
                                            const std::string& path,
                                            std::vector<AbilityGrantDeclaration>& out,
                                            std::vector<AssetRef>& dependencies,
                                            std::vector<AbilityDiagnostic>& diagnostics);
[[nodiscard]] DataFieldSchema AbilityGrantEntriesSchema(std::string key, std::string label);
