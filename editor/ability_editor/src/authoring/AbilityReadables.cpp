#include "authoring/AbilityReadables.h"

#include "authoring/AbilityPartNames.h"
#include "json/JsonObjectEdit.h"
#include "vocabulary/VocabularyCatalog.h"

#include <abilities/AbilityDefinitionResolve.h>
#include <abilities/AbilityValueNames.h>
#include <abilities/AbilityValueShape.h>

#include <algorithm>
#include <format>
#include <optional>
#include <utility>

namespace
{
std::vector<ReadableValue> PortsToRead()
{
    std::vector<ReadableValue> ports;
    for (const AbilityNamed<AbilityPort>& port : kAbilityPortNames)
        ports.push_back({ std::string(port.Name),
                          JsonValue(JsonValue::Object{ { "port", JsonValue(std::string(port.Name)) } }),
                          AbilityShapeField(AbilityPortShape(port.Value)) });
    return ports;
}

bool FieldRefusesPort(const JsonValue& written, const DataFieldSchema& field)
{
    const std::optional<AbilityPort> port = FindAbilityNamed(kAbilityPortNames, ReadMemberString(written, "port"));
    return port && WouldPassOpeningsTwice(*port, field);
}

void AppendLocal(const AbilityPart& local, std::vector<ReadableValue>& into)
{
    const AbilityLocalType type = AbilityTypeOfLocal(*local.Written).value_or(AbilityLocalType::Float);
    into.push_back({ local.Name, JsonValue(JsonValue::Object{ { "local", JsonValue(local.Key) } }),
                     AbilityLocalField(type) });
    if (type != AbilityLocalType::Hit)
        return;
    for (const AbilityNamed<AbilityHitField>& field : kAbilityHitFieldNames)
        into.push_back({ std::format("{}.{}", local.Name, field.Name),
                         JsonValue(JsonValue::Object{ { "local", JsonValue(local.Key) },
                                                      { "field", JsonValue(std::string(field.Name)) } }),
                         AbilityShapeField(AbilityLocalShape(type, field.Value)) });
}

bool PlacesCue(const JsonValue& data, const JsonValue& written)
{
    if (const auto port = FindAbilityNamed(kAbilityPortNames, ReadMemberString(written, "port")))
        return CanPlaceAbilityCue(AbilityPortShape(*port));
    const std::optional<AbilityLocalType> type = AbilityTypeOfLocalNamed(data, ReadMemberString(written, "local"));
    const AbilityHitField field =
        FindAbilityNamed(kAbilityHitFieldNames, ReadMemberString(written, "field")).value_or(AbilityHitField::None);
    return type && CanPlaceAbilityCue(AbilityLocalShape(*type, field));
}
} // namespace

AuthoringNames AbilityAuthoringNames(const JsonValue& data, const VocabularyCatalog& catalog)
{
    std::vector<ReadableValue> locals;
    for (const AbilityPart& local : AbilityPartsIn(data, "locals"))
        AppendLocal(local, locals);
    AuthoringNames names = catalog.Declared();
    names.Frames = false;
    names.Sources = { { .Kind = FindReadableSourceKind("port"), .Values = PortsToRead(), .AnyNumber = true,
                        .FieldRefuses = &FieldRefusesPort },
                      { .Kind = FindReadableSourceKind("local"), .Values = std::move(locals), .AnyNumber = true },
                      ReadableParameters(data) };
    return names;
}

AuthoringNames AbilityCuePlaceNames(const JsonValue& data, const VocabularyCatalog& catalog)
{
    AuthoringNames names = AbilityAuthoringNames(data, catalog);
    for (ReadableSource& source : names.Sources)
    {
        std::erase_if(source.Values, [&](const ReadableValue& value) { return !PlacesCue(data, value.Written); });
        // A whole hit does for a place, though the kind of value it is would not.
        for (ReadableValue& value : source.Values)
            value.Field = AbilityShapeField(AbilityValueShape::Place);
    }
    return names;
}
