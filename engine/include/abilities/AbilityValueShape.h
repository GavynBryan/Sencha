#pragma once

#include <abilities/AbilityDeclaration.h>
#include <core/metadata/DataSchema.h>

#include <cstdint>

// What each thing an ability can read gives, and what may be done with it. The compiler checks by these and an
// editor offers by them, so what is offered is what compiles.

enum class AbilityValueShape : std::uint8_t
{
    Bool,
    Number,
    Place,
    Direction,
    // A vec3 local, which may hold either.
    PlaceOrDirection,
    Entity,
    Hit,
    Entities,
    Text,
    Tag,
};

[[nodiscard]] AbilityValueShape AbilityPortShape(AbilityPort port);
// Of the whole local, or of one field of a hit.
[[nodiscard]] AbilityValueShape AbilityLocalShape(AbilityLocalType type, AbilityHitField field = AbilityHitField::None);

// The kind of field a value of that shape fills.
[[nodiscard]] DataFieldSchema AbilityShapeField(AbilityValueShape shape);
// The same for a whole local, where an int is a whole number.
[[nodiscard]] DataFieldSchema AbilityLocalField(AbilityLocalType type);

// Whether a cue can be at it: a place, or a hit, whose normal and entity the cue then has too.
[[nodiscard]] bool CanPlaceAbilityCue(AbilityValueShape shape);
// Whether a `set` can write one. A hit and a list of entities are only ever what a query answered.
[[nodiscard]] bool CanSetAbilityLocal(AbilityLocalType type);
