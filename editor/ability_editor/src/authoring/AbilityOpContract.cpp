#include "authoring/AbilityOpContract.h"

#include "authoring/AbilityPartNames.h"
#include "authoring/AbilityReadables.h"
#include "authoring/AbilityWords.h"
#include "json/JsonObjectEdit.h"
#include "vocabulary/VocabularyCatalog.h"

#include <abilities/AbilityDefinitionData.h>
#include <abilities/AbilityValueNames.h>
#include <abilities/AbilityValueShape.h>

#include <algorithm>
#include <utility>

namespace
{
const DataFieldSchema* DeclaredArguments(AbilityOpKind kind, const JsonValue& op, const VocabularyCatalog& names)
{
    if (kind == AbilityOpKind::Query)
    {
        const AuthoredQueryDefinition* query = names.Queries().Get(names.Queries().Find(ReadMemberString(op, "query")));
        return query != nullptr ? &query->Arguments : nullptr;
    }
    const std::string verb = ReadMemberString(op, kind == AbilityOpKind::Lease ? "lease" : "verb");
    const VerbDefinition* definition = names.Verbs().Get(names.Verbs().Find(verb));
    return definition != nullptr ? &definition->Arguments : nullptr;
}

// The port that reads the one of its targets an op is on is there only while it has some.
void KeepTargetForOpsWithTargets(const JsonValue& op, AuthoringNames& names)
{
    if (!ReadMemberString(op, "targets").empty())
        return;
    const std::string_view target = AbilityNameOf(kAbilityPortNames, AbilityPort::Target);
    for (ReadableSource& source : names.Sources)
        std::erase_if(source.Values, [target](const ReadableValue& value) {
            return ReadMemberString(value.Written, "port") == target;
        });
}

std::optional<AbilityOpContract> ContractOfOperation(AbilityOpKind kind, const JsonValue& ability, const JsonValue& op,
                                                     const VocabularyCatalog& names)
{
    const DataFieldSchema* arguments = DeclaredArguments(kind, op, names);
    if (arguments == nullptr)
        return std::nullopt;
    return AbilityOpContract{ .Fields = *arguments, .Names = AbilityAuthoringNames(ability, names),
                              .Under = "arguments", .Now = {} };
}

AbilityOpContract ContractOfCue(const JsonValue& ability, const JsonValue& op, const VocabularyCatalog& names)
{
    AbilityOpContract contract{ .Fields = {}, .Names = AbilityCuePlaceNames(ability, names), .Under = {}, .Now = {} };
    DataFieldSchema place = AbilityShapeField(AbilityValueShape::Place);
    place.Key = "at";
    place.DisplayName = "Where";
    place.Summary = "Where the cue is given. Unset, it is given at each of its targets. With no targets either, it has "
                    "only the actor, and a presentation that asks for a point gets 0, 0, 0.";
    place.Required = false;
    contract.Fields.Children.push_back(std::move(place));
    if (FindMember(op, "at") == nullptr)
        contract.Now = { .Label = "Given", .Text = AbilityUnplacedCueWords(ability, op, contract.Names) };
    return contract;
}

AbilityOpContract ContractOfSet(const JsonValue& ability, const JsonValue& op, const VocabularyCatalog& names)
{
    constexpr std::string_view kLabel = "Set to";
    AbilityOpContract contract{ .Fields = {}, .Names = AbilityAuthoringNames(ability, names), .Under = {}, .Now = {} };
    const std::optional<AbilityLocalType> type = AbilityTypeOfLocalNamed(ability, ReadMemberString(op, "local"));
    if (!type || !CanSetAbilityLocal(*type))
    {
        contract.Now = { .Label = std::string(kLabel), .Text = "Pick the local it sets first." };
        return contract;
    }
    DataFieldSchema from = AbilityLocalField(*type);
    from.Key = "from";
    from.DisplayName = kLabel;
    from.Summary = "What the local holds once this has run.";
    contract.Fields.Children.push_back(std::move(from));
    return contract;
}

std::optional<AbilityOpContract> ContractOf(AbilityOpKind kind, const JsonValue& ability, const JsonValue& op,
                                            const VocabularyCatalog& names)
{
    switch (kind)
    {
    case AbilityOpKind::Invoke:
    case AbilityOpKind::Query:
    case AbilityOpKind::Lease: return ContractOfOperation(kind, ability, op, names);
    case AbilityOpKind::Set: return ContractOfSet(ability, op, names);
    case AbilityOpKind::Cue: return ContractOfCue(ability, op, names);
    case AbilityOpKind::Commit: break;
    }
    return std::nullopt;
}
} // namespace

std::optional<AbilityOpContract> AbilityOpContractOf(const JsonValue& ability, const JsonValue& op,
                                                     const VocabularyCatalog& names)
{
    const std::optional<AbilityOpKind> kind = AbilityOpKindOf(op);
    std::optional<AbilityOpContract> contract = kind ? ContractOf(*kind, ability, op, names) : std::nullopt;
    if (contract)
        KeepTargetForOpsWithTargets(op, contract->Names);
    return contract;
}
