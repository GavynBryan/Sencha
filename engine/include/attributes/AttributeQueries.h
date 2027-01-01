#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <authored/AuthoredValueTraits.h>
#include <attributes/AttributeId.h>
#include <ecs/EntityId.h>

#include <optional>

class World;

// A declared attribute by its name; one nothing declares is refused.
template<>
struct AuthoredValueTraits<AttributeId>
{
    static void Describe(DataFieldSchema& field) { field.Kind = DataFieldKind::String; }
    static bool DecodeIn(const World& world, const AuthoredValue& value, AttributeId& out);
};

// What content reads of an entity's attributes (AttributeSet).
class AttributeQueries
{
public:
    explicit AttributeQueries(const World& entities)
        : Entities(entities)
    {
    }

    SENCHA_QUERY("attribute.fraction")
    SENCHA_LABEL("Attribute fraction")
    SENCHA_PHRASE("{target}'s share of {attribute}")
    SENCHA_CATEGORY("Attribute")
    SENCHA_DESCRIPTION("An attribute as a share, 0 to 1, of the attribute declared to bound it, as Health is of MaxHealth; "
                       "unavailable without both.")
    std::optional<float> Fraction(SENCHA_ARG("target") SENCHA_LABEL("Target") EntityId target,
                                  SENCHA_ARG("attribute") SENCHA_LABEL("Attribute") AttributeId attribute) const;

    SENCHA_QUERY("attribute.value")
    SENCHA_LABEL("Attribute value")
    SENCHA_PHRASE("{target}'s {attribute}")
    SENCHA_CATEGORY("Attribute")
    SENCHA_DESCRIPTION("An attribute's current value, its lasting effects included; unavailable where the target "
                       "holds no such attribute.")
    std::optional<float> Value(SENCHA_ARG("target") SENCHA_LABEL("Target") EntityId target,
                               SENCHA_ARG("attribute") SENCHA_LABEL("Attribute") AttributeId attribute) const;

    [[nodiscard]] const World& AuthoredWorld() const { return Entities; }

private:
    const World& Entities;
};

#if !defined(SENCHA_CODEGEN)
#  include <attributes/AttributeQueries.sencha.h>
#endif
