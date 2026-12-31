#pragma once

#include <attributes/AttributeId.h>
#include <ecs/EntityId.h>

#include <optional>

class World;

// An attribute as a share, 0 to 1, of the attribute declared to bound it. Nothing where `target` holds not both.
[[nodiscard]] std::optional<float> AttributeFraction(const World& world, EntityId target, AttributeId attribute);
