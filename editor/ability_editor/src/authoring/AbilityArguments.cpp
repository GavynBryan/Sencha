#include "authoring/AbilityArguments.h"

#include "authoring/AbilityElements.h"
#include "authoring/AbilityWorkbench.h"
#include "data/DataPath.h"
#include "json/JsonObjectEdit.h"
#include "properties/PropertyTree.h"
#include "properties/SettingProperties.h"
#include "vocabulary/AuthoredValueRows.h"

#include <core/json/JsonEquals.h>
#include <effects/EffectDefinitionData.h>

#include <algorithm>
#include <utility>

namespace
{
// What the values an op holds itself are keyed under.
constexpr std::string_view kOnOp = "op";
constexpr std::string_view kArgumentKey = "arguments.";
constexpr std::string_view kValueSuffix = ".value";

std::string_view KeyOf(const AbilityOpContract& contract)
{
    return contract.Under.empty() ? kOnOp : contract.Under;
}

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
    std::optional<AbilityOpContract> contract =
        op != nullptr ? AbilityOpContractOf(*data, *op, Workbench.Names()) : std::nullopt;
    if (!contract)
        return std::nullopt;
    return SelectedOp{ .Path = element->Path, .Op = *op, .Contract = std::move(*contract) };
}

std::vector<PropertyNode> AbilityArgumentProperties::Nodes() const
{
    const std::optional<SelectedOp> selected = Selected();
    if (!selected)
        return {};
    const AbilityOpContract& contract = selected->Contract;
    const std::string key(KeyOf(contract));
    PropertyNode group = GroupProperty(key, "Arguments");
    AppendAuthoredFieldRows(key, contract.Fields, contract.Under.empty() ? &selected->Op
                                                                        : FindMember(selected->Op, contract.Under),
                            contract.Names, group);
    for (std::size_t index = 0; index < group.Children.size(); ++index)
        OfferNewEffect(contract.Fields.Children[index], group.Children[index]);
    if (contract.Now)
        group.Children.push_back(NoteProperty(key + ".now", contract.Now->Label, contract.Now->Text));
    if (contract.Under.empty() || group.Children.empty())
        return std::move(group.Children);
    return { std::move(group) };
}

PropertyEditResult AbilityArgumentProperties::CommitEdit(std::string_view key, std::string_view value)
{
    const std::optional<SelectedOp> selected = Selected();
    if (!selected)
        return PropertyEditResult::Gone;
    const AbilityOpContract& contract = selected->Contract;
    const std::string_view held = KeyOf(contract);
    if (!key.starts_with(held) || key.substr(held.size(), 1) != ".")
        return PropertyEditResult::Gone;
    const std::string_view field = key.substr(held.size() + 1);
    JsonValue edited = selected->Op;
    const bool set = contract.Under.empty()
        ? SetAuthoredFieldIn(edited, contract.Fields, field, value, contract.Names)
        : SetAuthoredField(edited, contract.Under, contract.Fields, field, value, contract.Names);
    if (!set)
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
    return Workbench.Documents.Store().AssetPathsFor(Nodes(), key);
}

PropertyEditResult AbilityArgumentProperties::Act(std::string_view key, std::string_view verb, std::string_view)
{
    const std::string_view argument = ArgumentValued(key);
    if (argument.empty() || verb != "new" || !CreateEffect)
        return PropertyEditResult::Gone;
    CreateEffect(std::string(argument));
    return PropertyEditResult::Applied;
}
