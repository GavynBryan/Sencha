#include "authoring/AbilityReadables.h"

#include "json/JsonObjectEdit.h"
#include "vocabulary/VocabularyCatalog.h"

#include <abilities/AbilityDefinitionResolve.h>
#include <abilities/AbilityValueNames.h>
#include <core/metadata/DataSchemaFields.h>

#include <format>
#include <optional>
#include <utility>

namespace
{
DataFieldSchema DirectionField()
{
    DataFieldSchema field = MakeDataField(DataFieldKind::Vector, {}, {});
    field.VectorLength = 3;
    return field;
}

DataFieldSchema PortField(AbilityPort port)
{
    switch (port)
    {
    case AbilityPort::Actor:
    case AbilityPort::Instigator:
    case AbilityPort::Target:
    case AbilityPort::Source: return MakeDataField(DataFieldKind::Entity, {}, {});
    case AbilityPort::AimOrigin:
    case AbilityPort::AimStart:
    case AbilityPort::AimDirection: return DirectionField();
    case AbilityPort::PhaseProgress:
    case AbilityPort::PhaseTicks:
    case AbilityPort::Pulse:
    case AbilityPort::TimeScale: break;
    }
    return MakeDataField(DataFieldKind::Float, {}, {});
}

DataFieldSchema LocalField(AbilityLocalType type)
{
    switch (type)
    {
    case AbilityLocalType::Bool: return MakeDataField(DataFieldKind::Bool, {}, {});
    case AbilityLocalType::Int: return MakeDataField(DataFieldKind::Int, {}, {});
    case AbilityLocalType::Vec3: return DirectionField();
    case AbilityLocalType::Entity: return MakeDataField(DataFieldKind::Entity, {}, {});
    case AbilityLocalType::Hit: return MakeDataField(DataFieldKind::Record, {}, {});
    case AbilityLocalType::Entities: return DataField::ArrayOf({}, {}, {}, MakeDataField(DataFieldKind::Entity, {}, {}));
    default: return MakeDataField(DataFieldKind::Float, {}, {});
    }
}

std::vector<ReadableValue> PortsToRead()
{
    std::vector<ReadableValue> ports;
    for (const AbilityNamed<AbilityPort>& port : kAbilityPortNames)
        ports.push_back({ std::string(port.Name),
                          JsonValue(JsonValue::Object{ { "port", JsonValue(std::string(port.Name)) } }),
                          PortField(port.Value) });
    return ports;
}

bool FieldRefusesPort(const JsonValue& written, const DataFieldSchema& field)
{
    const std::optional<AbilityPort> port = FindAbilityNamed(kAbilityPortNames, ReadMemberString(written, "port"));
    return port && WouldPassOpeningsTwice(*port, field);
}

void AppendLocal(const JsonValue& local, std::vector<ReadableValue>& into)
{
    const std::string key = ReadMemberString(local, "key");
    const std::string named = ReadMemberString(local, "name");
    const std::string name = named.empty() ? key : named;
    const AbilityLocalType kind =
        FindAbilityNamed(kAbilityLocalTypeNames, ReadMemberString(local, "type")).value_or(AbilityLocalType::Float);
    into.push_back({ name, JsonValue(JsonValue::Object{ { "local", JsonValue(key) } }), LocalField(kind) });
    if (kind != AbilityLocalType::Hit)
        return;
    for (const AbilityNamed<AbilityHitField>& field : kAbilityHitFieldNames)
        into.push_back({ std::format("{}.{}", name, field.Name),
                         JsonValue(JsonValue::Object{ { "local", JsonValue(key) },
                                                      { "field", JsonValue(std::string(field.Name)) } }),
                         field.Value == AbilityHitField::Entity ? MakeDataField(DataFieldKind::Entity, {}, {})
                                                                : DirectionField() });
}
} // namespace

AuthoringNames AbilityAuthoringNames(const JsonValue& data, const VocabularyCatalog& catalog)
{
    std::vector<ReadableValue> locals;
    if (const JsonValue* declared = FindMember(data, "locals"); declared != nullptr && declared->IsArray())
        for (const JsonValue& local : declared->AsArray())
            AppendLocal(local, locals);
    AuthoringNames names{ .Verbs = &catalog.Verbs(), .Queries = &catalog.Queries(), .Sources = {}, .Frames = false,
                          .StartsAt = {} };
    names.Sources = { { .Kind = FindReadableSourceKind("port"), .Values = PortsToRead(), .AnyNumber = true,
                        .FieldRefuses = &FieldRefusesPort },
                      { .Kind = FindReadableSourceKind("local"), .Values = std::move(locals), .AnyNumber = true },
                      ReadableParameters(data) };
    return names;
}
