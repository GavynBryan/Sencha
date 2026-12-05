#pragma once

#include <core/metadata/EnumSchema.h>

#include <array>
#include <cstdint>

// Where an anchored effect's particles live once spawned.
enum class ParticleSimulationSpace : std::uint8_t
{
    World,
    Local,
};

template <>
struct EnumSchema<ParticleSimulationSpace>
{
    static constexpr std::array Values = {
        EnumValue{ ParticleSimulationSpace::World, "world", "World",
                   "Particles move freely once spawned and leave the emitter behind: a trail." },
        EnumValue{ ParticleSimulationSpace::Local, "local", "Local",
                   "Particles keep their place relative to the emitter as it moves and turns." },
    };
};

// How an anchored effect ends when what kept it going goes: its lease is let
// go or its holder dies (on release), or the entity it follows is destroyed (on
// loss). See docs/particles/runtime.md, "Instance kinds".
enum class ParticleEndPolicy : std::uint8_t
{
    Expire,
    Destroy,
    Continue,
};

template <>
struct EnumSchema<ParticleEndPolicy>
{
    static constexpr std::array Values = {
        EnumValue{ ParticleEndPolicy::Expire, "expire", "Stop and fade",
                   "Stops emitting; the particles already spawned live out their lifetimes." },
        EnumValue{ ParticleEndPolicy::Destroy, "destroy", "End at once",
                   "Every particle of the effect disappears immediately." },
        EnumValue{ ParticleEndPolicy::Continue, "continue", "Finish where it is",
                   "Stays where it was last drawn and finishes its emission there; an endless emitter stops." },
    };
};
