#include <world/serialization/StoredComponentSchema.h>

#include <core/metadata/RuntimeSchema.h>
#include <world/serialization/IComponentSerializer.h>

#include <algorithm>

namespace
{
StoredFieldKind StoredKindOf(const RuntimeField& field)
{
    if (field.Asset != AssetType::Unknown)
        return StoredFieldKind::Asset;
    if (field.Names != nullptr || !field.Enum.empty())
        return StoredFieldKind::Name;
    if (field.InlineText)
        return StoredFieldKind::Text;
    switch (field.Scalar)
    {
    case FieldScalar::Bool: return StoredFieldKind::Bool;
    case FieldScalar::Int32: return StoredFieldKind::Int32;
    case FieldScalar::UInt32: return StoredFieldKind::UInt32;
    case FieldScalar::UInt64: return StoredFieldKind::UInt64;
    case FieldScalar::Float:
    case FieldScalar::Color3: return StoredFieldKind::Float;
    case FieldScalar::Double: return StoredFieldKind::Double;
    case FieldScalar::Unsupported: break;
    }
    return StoredFieldKind::Opaque;
}

const StoredField* FindStoredField(const StoredComponentSchema& schema, const std::string& name)
{
    const auto found = std::ranges::find(schema.Fields, name, &StoredField::Name);
    return found != schema.Fields.end() ? &*found : nullptr;
}
} // namespace

StoredComponentSchema DescribeStoredComponent(const IComponentSerializer& serializer)
{
    StoredComponentSchema schema{ .Type = serializer.TypeId(), .Key = std::string(serializer.JsonKey()), .Fields = {} };
    for (const RuntimeField& field : serializer.RuntimeFields())
        schema.Fields.push_back(StoredField{
            .Name = field.Name,
            .Kind = StoredKindOf(field),
            .Asset = field.Asset,
            .Arity = field.Arity,
            // A colour is three floats whether or not an editor shows it as one swatch.
            .Count = field.Scalar == FieldScalar::Color3 ? std::uint8_t{ 3 } : field.Count,
        });
    return schema;
}

std::vector<StoredFieldChange> CompareStoredFields(const StoredComponentSchema& stored,
                                                   const StoredComponentSchema& current)
{
    std::vector<StoredFieldChange> changes;
    for (const StoredField& field : current.Fields)
    {
        const StoredField* was = FindStoredField(stored, field.Name);
        if (was == nullptr)
            changes.push_back({ StoredFieldDifference::Added, field.Name });
        else if (*was != field)
            changes.push_back({ StoredFieldDifference::Changed, field.Name });
    }
    for (const StoredField& field : stored.Fields)
        if (FindStoredField(current, field.Name) == nullptr)
            changes.push_back({ StoredFieldDifference::Removed, field.Name });
    return changes;
}
