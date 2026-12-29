#pragma once

#include <abilities/AbilityDeclaration.h>
#include <abilities/AbilityGrants.h>
#include <attributes/AttributeId.h>
#include <authored/AuthoredValue.h>
#include <core/identity/NamedDefinitionRegistry.h>
#include <core/identity/StrongId.h>
#include <core/metadata/NamedIdField.h>
#include <effects/EffectId.h>
#include <gameplay_tags/GameplayTagId.h>
#include <gameplay_tags/GameplayTagQuery.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

using ItemId = StrongId<struct ItemIdTag, std::uint32_t>;

template <>
struct NamedIdField<ItemId>
{
    static constexpr NamedIdKind Kind = NamedIdKind::DataDefinition;
    static const NamedIdVocabulary& Vocabulary();
};

struct ItemAttributeSeed
{
    AttributeId Attribute;
    float Base = 0.0f;
};

struct ItemEquipEffect
{
    EffectId Effect;
    float Scale = 1.0f;
};

inline constexpr std::size_t kMaxItemModes = 32;

// One way a worn item works, of which one is selected at a time (docs/gameplay/equipment.md, "Modes").
// A record holds its WireKey, NameWireKey(Key).
struct ItemMode
{
    std::string Key;
    std::uint32_t WireKey = 0;
    // Maintained while it is selected, beside the item's equip effects; no effect is none.
    std::optional<ItemEquipEffect> Effect{};
    std::string Group{};
    GameplayTagQuery Require{};
    bool HasRequire = false;
};

struct ItemGrantParameters
{
    std::string Key;
    std::vector<AuthoredParameterValue> Parameters;

    friend bool operator==(const ItemGrantParameters&, const ItemGrantParameters&) = default;
};

struct ItemProperty
{
    GameplayTagId Name;
    AuthoredValue Value;
};

struct ItemDefinition
{
    std::string Name{};
    std::vector<GameplayTagId> Tags{};
    std::uint32_t StackMax = 1;
    bool Keep = true;
    std::vector<EffectId> TakeEffects{};
    std::vector<ItemAttributeSeed> Attributes{};
    std::vector<GameplayTagId> InstanceTags{};
    std::uint16_t UseEntry = kAbilityNoGrantEntry;
    std::vector<std::string> Occupies{};
    std::vector<ItemEquipEffect> EquipEffects{};
    std::vector<GameplayTagId> EquipLockTags{};
    std::vector<ItemGrantParameters> GrantParameters{};
    GameplayTagQuery EquipRequire{};
    bool HasEquipRequire = false;
    std::vector<ItemProperty> Properties{};
    // What its wearer sees of it from inside their body: a view.model data asset's path, or empty.
    std::string ViewModel{};
    // None, or one or more, of which DefaultMode is selected when it is put on.
    std::vector<ItemMode> Modes{};
    std::uint8_t DefaultMode = 0;
};

class ItemRegistry final : public NamedDefinitionRegistry<ItemId, ItemDefinition>
{
};
