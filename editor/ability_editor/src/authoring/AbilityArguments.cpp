#include "authoring/AbilityArguments.h"

#include "authoring/AbilityElements.h"
#include "authoring/AbilityReadables.h"
#include "authoring/AbilityWorkbench.h"
#include "data/DataPath.h"
#include "json/JsonObjectEdit.h"
#include "properties/SettingProperties.h"
#include "vocabulary/AuthoredValueRows.h"
#include "vocabulary/VocabularyCatalog.h"

#include <core/json/JsonEquals.h>
#include <effects/EffectDefinitionData.h>

#include <algorithm>
#include <utility>

namespace
{
constexpr std::string_view kArguments = "arguments";
constexpr std::string_view kArgumentKey = "arguments.";
constexpr std::string_view kValueSuffix = ".value";

// The argument whose value `key` is, or empty.
std::string_view ArgumentValued(std::string_view key)
{
    if (!key.starts_with(kArgumentKey) || !key.ends_with(kValueSuffix))
        return {};
    key.remove_prefix(kArgumentKey.size());
    return key.substr(0, key.size() - std::min(key.size(), kValueSuffix.size()));
}

void OfferNewEffect(const DataFieldSchema& field, PropertyNode& row)
{
    if (UnwrapDataField(field).Reference.DataSubtype != kEffectDefinitionType)
        return;
    for (PropertyNode& child : row.Children)
        if (child.Descriptor.Kind == PropertyKind::Asset)
            child.Descriptor.Verbs.push_back({ .Id = "new", .Label = "New effect\xE2\x80\xA6" });
}
} // namespace

const DataFieldSchema* AbilityOpContract(const JsonValue& op, const VocabularyCatalog& names)
{
    const std::string lease = ReadMemberString(op, "lease");
    const std::string verb = lease.empty() ? ReadMemberString(op, "verb") : lease;
    if (!verb.empty() && (!lease.empty() || ReadMemberString(op, "op") == "invoke"))
    {
        const VerbDefinition* definition = names.Verbs().Get(names.Verbs().Find(verb));
        return definition != nullptr ? &definition->Arguments : nullptr;
    }
    if (ReadMemberString(op, "op") == "query")
    {
        const AuthoredQueryDefinition* definition =
            names.Queries().Get(names.Queries().Find(ReadMemberString(op, "query")));
        return definition != nullptr ? &definition->Arguments : nullptr;
    }
    return nullptr;
}

AbilityArgumentProperties::AbilityArgumentProperties(AbilityWorkbench& workbench,
                                                     std::function<void(std::string)> createEffect)
    : Workbench(workbench)
    , CreateEffect(std::move(createEffect))
{
}

std::optional<AbilityArgumentProperties::SelectedOp> AbilityArgumentProperties::Selected() const
{
    const std::optional<AbilityElement> element = Workbench.SelectedElement();
    const JsonValue* data = Workbench.AbilityData();
    if (!element || element->Kind != AbilityElementKind::Op || data == nullptr)
        return std::nullopt;
    const JsonValue* op = FindDataValue(*data, element->Path);
    const DataFieldSchema* contract = op != nullptr ? AbilityOpContract(*op, Workbench.Names()) : nullptr;
    if (contract == nullptr)
        return std::nullopt;
    return SelectedOp{ .Path = element->Path, .Op = *op, .Contract = *contract, .Ability = *data };
}

std::vector<PropertyNode> AbilityArgumentProperties::Nodes() const
{
    const std::optional<SelectedOp> selected = Selected();
    if (!selected || selected->Contract.Children.empty())
        return {};
    PropertyNode group = GroupProperty(std::string(kArguments), "Arguments");
    AppendAuthoredFieldRows(std::string(kArguments), selected->Contract, FindMember(selected->Op, kArguments),
                            AbilityAuthoringNames(selected->Ability, Workbench.Names()), group);
    for (std::size_t index = 0; index < group.Children.size(); ++index)
        OfferNewEffect(selected->Contract.Children[index], group.Children[index]);
    return { std::move(group) };
}

PropertyEditResult AbilityArgumentProperties::CommitEdit(std::string_view key, std::string_view value)
{
    const std::optional<SelectedOp> selected = Selected();
    if (!selected || !key.starts_with(kArgumentKey))
        return PropertyEditResult::Gone;
    JsonValue edited = selected->Op;
    if (!SetAuthoredField(edited, kArguments, selected->Contract, key.substr(kArgumentKey.size()), value,
                          AbilityAuthoringNames(selected->Ability, Workbench.Names())))
        return PropertyEditResult::Refused;
    if (JsonEquals(edited, selected->Op))
        return PropertyEditResult::Unchanged;
    const bool applied = Workbench.Edit([&](JsonValue& ability) {
        JsonValue* op = FindDataValue(ability, selected->Path);
        if (op != nullptr)
            *op = std::move(edited);
        return op != nullptr;
    });
    return applied ? PropertyEditResult::Applied : PropertyEditResult::Refused;
}

std::vector<std::string> AbilityArgumentProperties::Candidates(std::string_view key) const
{
    const std::optional<SelectedOp> selected = Selected();
    if (!selected)
        return {};
    const auto field = std::ranges::find(selected->Contract.Children, ArgumentValued(key), &DataFieldSchema::Key);
    if (field == selected->Contract.Children.end() || UnwrapDataField(*field).Kind != DataFieldKind::DataAssetRef)
        return {};
    std::vector<std::string> paths;
    for (const ProjectFile& file : Workbench.FilesOf(UnwrapDataField(*field).Reference.DataSubtype))
        paths.push_back(file.AssetPath);
    return paths;
}

PropertyEditResult AbilityArgumentProperties::Act(std::string_view key, std::string_view verb, std::string_view)
{
    const std::string_view argument = ArgumentValued(key);
    if (argument.empty() || verb != "new" || !CreateEffect)
        return PropertyEditResult::Gone;
    CreateEffect(std::string(argument));
    return PropertyEditResult::Applied;
}
