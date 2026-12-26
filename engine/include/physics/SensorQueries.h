#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <ecs/EntityId.h>
#include <gameplay_tags/GameplayTagId.h>
#include <physics/components/Collider.h>

#include <cstdint>
#include <optional>

class World;

// The sensor queries, answered from the last sample of a World's SensorOverlaps.
class SensorQueries
{
public:
    explicit SensorQueries(const World& entities)
        : Entities(&entities)
    {
    }

    SENCHA_QUERY("sensor.occupants")
    SENCHA_LABEL("Occupants")
    SENCHA_PHRASE("how many things[ tagged {tag}] are in {sensor}")
    SENCHA_CATEGORY("Sensor")
    SENCHA_DESCRIPTION("How many things are inside a sensor volume now. Not known until it has looked, nor while "
                       "something that was inside is still on its way back after a load.")
    AuthoredQueryAnswer<std::int64_t> Occupants(
        SENCHA_TARGET("sensor", Collider) SENCHA_LABEL("Sensor") SENCHA_DESCRIPTION("The volume, a collider that is a trigger.")
            EntityId sensor,
        SENCHA_ARG("tag") SENCHA_LABEL("Tag")
            SENCHA_DESCRIPTION("Counts only what carries it, or a tag beneath it. Left out, everything counts.")
                std::optional<GameplayTagId> tag = std::nullopt) const;

    [[nodiscard]] const World& AuthoredWorld() const { return *Entities; }

private:
    [[nodiscard]] bool Counts(EntityId occupant, std::optional<GameplayTagId> tag) const;

    const World* Entities;
};

#if !defined(SENCHA_CODEGEN)
#  include <physics/SensorQueries.sencha.h>
#endif
