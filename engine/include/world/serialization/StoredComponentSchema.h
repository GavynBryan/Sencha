#pragma once

#include <core/assets/AssetRef.h>
#include <ecs/ComponentTypeId.h>

#include <cstdint>
#include <string>
#include <vector>

struct IComponentSerializer;

// How a cooked scene writes one component, field by field. Where the component keeps a field in memory is
// not part of it: docs/assets/pipeline.md, "When a component changes after its scene was cooked".

// The form a field's value is written in. Written into cooked scenes: append, never reorder.
enum class StoredFieldKind : std::uint8_t
{
    Bool,
    Int32,
    UInt32,
    UInt64,
    Float,
    Double,
    // Free text.
    Text,
    // One of a vocabulary's names.
    Name,
    Asset,
    // A form only the field's own codec knows.
    Opaque,
};

struct StoredField
{
    // Dotted path, e.g. "local.position".
    std::string Name;
    StoredFieldKind Kind = StoredFieldKind::Opaque;
    AssetType Asset = AssetType::Unknown;
    AssetArity Arity = AssetArity::Single;
    // How many values are written: three for a position.
    std::uint8_t Count = 1;

    bool operator==(const StoredField&) const = default;
};

struct StoredComponentSchema
{
    ComponentTypeId Type;
    std::string Key;
    std::vector<StoredField> Fields;
};

[[nodiscard]] StoredComponentSchema DescribeStoredComponent(const IComponentSerializer& serializer);

enum class StoredFieldDifference : std::uint8_t
{
    Added,
    Removed,
    // Written in another form, so a stored value cannot be read as this build's.
    Changed,
};

struct StoredFieldChange
{
    StoredFieldDifference Difference = StoredFieldDifference::Changed;
    std::string Field;

    bool operator==(const StoredFieldChange&) const = default;
};

// What happened to each field between `stored` and `current`; the order fields are declared in is not a change.
[[nodiscard]] std::vector<StoredFieldChange> CompareStoredFields(const StoredComponentSchema& stored,
                                                                 const StoredComponentSchema& current);
