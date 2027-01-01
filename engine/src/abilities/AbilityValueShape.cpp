#include <abilities/AbilityValueShape.h>

#include <core/metadata/DataSchemaFields.h>

AbilityValueShape AbilityPortShape(AbilityPort port)
{
    switch (port)
    {
    case AbilityPort::Actor:
    case AbilityPort::Instigator:
    case AbilityPort::Target:
    case AbilityPort::Source: return AbilityValueShape::Entity;
    case AbilityPort::AimOrigin:
    case AbilityPort::AimStart: return AbilityValueShape::Place;
    case AbilityPort::AimDirection: return AbilityValueShape::Direction;
    case AbilityPort::PhaseProgress:
    case AbilityPort::PhaseTicks:
    case AbilityPort::Pulse:
    case AbilityPort::TimeScale: break;
    }
    return AbilityValueShape::Number;
}

namespace
{
AbilityValueShape ShapeOfHitField(AbilityHitField field)
{
    switch (field)
    {
    case AbilityHitField::Entity: return AbilityValueShape::Entity;
    case AbilityHitField::Point: return AbilityValueShape::Place;
    case AbilityHitField::Normal:
    case AbilityHitField::Up: return AbilityValueShape::Direction;
    case AbilityHitField::None: break;
    }
    return AbilityValueShape::Hit;
}
} // namespace

AbilityValueShape AbilityLocalShape(AbilityLocalType type, AbilityHitField field)
{
    switch (type)
    {
    case AbilityLocalType::Bool: return AbilityValueShape::Bool;
    case AbilityLocalType::Int:
    case AbilityLocalType::Float: break;
    case AbilityLocalType::Vec3: return AbilityValueShape::PlaceOrDirection;
    case AbilityLocalType::Entity: return AbilityValueShape::Entity;
    case AbilityLocalType::Hit: return ShapeOfHitField(field);
    case AbilityLocalType::Entities: return AbilityValueShape::Entities;
    }
    return AbilityValueShape::Number;
}

DataFieldSchema AbilityShapeField(AbilityValueShape shape)
{
    switch (shape)
    {
    case AbilityValueShape::Bool: return MakeDataField(DataFieldKind::Bool, {}, {});
    case AbilityValueShape::Number: break;
    case AbilityValueShape::Place:
    case AbilityValueShape::Direction:
    case AbilityValueShape::PlaceOrDirection: return MakeDataField(DataFieldKind::Vector, {}, {});
    case AbilityValueShape::Entity: return MakeDataField(DataFieldKind::Entity, {}, {});
    case AbilityValueShape::Hit: return MakeDataField(DataFieldKind::Record, {}, {});
    case AbilityValueShape::Entities:
        return DataField::ArrayOf({}, {}, {}, MakeDataField(DataFieldKind::Entity, {}, {}));
    case AbilityValueShape::Text: return MakeDataField(DataFieldKind::String, {}, {});
    case AbilityValueShape::Tag: return MakeDataField(DataFieldKind::GameplayTag, {}, {});
    }
    return MakeDataField(DataFieldKind::Float, {}, {});
}

DataFieldSchema AbilityLocalField(AbilityLocalType type)
{
    return type == AbilityLocalType::Int ? MakeDataField(DataFieldKind::Int, {}, {})
                                         : AbilityShapeField(AbilityLocalShape(type));
}

bool CanPlaceAbilityCue(AbilityValueShape shape)
{
    return shape == AbilityValueShape::Place || shape == AbilityValueShape::PlaceOrDirection
        || shape == AbilityValueShape::Hit;
}

bool CanSetAbilityLocal(AbilityLocalType type)
{
    return type != AbilityLocalType::Hit && type != AbilityLocalType::Entities;
}
