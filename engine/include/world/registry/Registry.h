#pragma once

#include <cstdint>
#include <cassert>
#include <ecs/World.h>
#include <world/registry/RegistryId.h>
#include <zone/ZoneId.h>

enum class RegistryKind : uint8_t
{
    Global,
    Zone,
    Transient,
};

struct Registry
{
    Registry() = default;

    Registry(Registry&&) = default;
    Registry& operator=(Registry&&) = default;

    Registry(const Registry&) = delete;
    Registry& operator=(const Registry&) = delete;

    RegistryId Id;
    RegistryKind Kind = RegistryKind::Zone;
    ZoneId Zone;

    World Components;
};
