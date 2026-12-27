#pragma once

#include <authored/AuthoredValue.h>
#include <core/metadata/DataSchema.h>
#include <ecs/EntityId.h>
#include <logic/EntitySlots.h>

#include <cstdint>
#include <functional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class GameplayTagRegistry;
class World;
struct ComponentMeta;

// The entities a rehearsed graph works with in place of a level's, each under a label of its own.
class RehearsalStandIns
{
public:
    explicit RehearsalStandIns(World& world) : Entities(world) {}

    // It is somewhere and takes tags. A label that is taken gets a number after it.
    EntityId Make(std::string_view label);
    // The component of this identity, as it starts. False for one that no entity can be given.
    [[nodiscard]] bool CanGive(std::string_view component) const { return Named(component) != nullptr; }
    bool Give(EntityId entity, std::string_view component);

    // In the order they were made, ended ones too, each as a slot by its label.
    [[nodiscard]] std::span<const EntitySlot> All() const { return Made; }
    [[nodiscard]] std::vector<std::string> Labels() const;
    // Empty for an entity that is none of them.
    [[nodiscard]] std::string_view LabelOf(EntityId entity) const;

    // As a person reads it, and the same in every run: each entity by its label.
    [[nodiscard]] std::string TextOf(AuthoredValue value) const;
    // "target gate, amount 1", without what was not given.
    [[nodiscard]] std::string ArgumentsText(std::span<const DataFieldSchema> fields, std::span<const AuthoredValue> values) const;

private:
    [[nodiscard]] const ComponentMeta* Named(std::string_view component) const;

    World& Entities;
    std::vector<EntitySlot> Made;
    std::set<std::string, std::less<>> Taken;
};
