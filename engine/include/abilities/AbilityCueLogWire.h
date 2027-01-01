#pragma once

#include <abilities/AbilityWirePrecision.h>
#include <abilities/AbilityCueLog.h>
#include <core/metadata/ScalarGroup.h>
#include <core/metadata/TypeSchema.h>
#include <math/MathSchemas.h>
#include <net/ReplicationLayout.h>
#include <world/GravityFrame.h>

#include <cstdint>
#include <tuple>

// Activation, Tick, the target's NetEntityId.
struct AbilityCueWireTicks
{
    std::uint64_t Values[3] = {};
};

// Seq | Op << 16; the cue's wire key; the ordinal.
struct AbilityCueWireWords
{
    std::uint32_t Values[3] = {};
};

struct AbilityCueWireEntry
{
    AbilityCueWireTicks Ticks;
    AbilityCueWireWords Words;
    Vec3d Point = Vec3d::Zero();
    Vec3d Normal = Vec3d::Zero();
    ::GravityFrame GravityFrame{};
};

// NextSeq, Overwritten.
struct AbilityCueWireCounters
{
    std::uint32_t Values[2] = {};
};

// What of the log is no list.
struct AbilityCueLogWire
{
    AbilityCueWireCounters Counters;
};

template <>
struct PackedScalarGroup<AbilityCueWireTicks>
{
    static constexpr std::size_t Count = 3;
    using Component = std::uint64_t;
};

template <>
struct PackedScalarGroup<AbilityCueWireWords>
{
    static constexpr std::size_t Count = 3;
    using Component = std::uint32_t;
};

template <>
struct PackedScalarGroup<AbilityCueWireCounters>
{
    static constexpr std::size_t Count = 2;
    using Component = std::uint32_t;
};

template <>
struct TypeSchema<AbilityCueWireEntry>
{
    static constexpr std::string_view Name = "ability_cue_wire_entry";
    static auto Fields()
    {
        return std::tuple{
            MakeField("ticks", &AbilityCueWireEntry::Ticks),
            MakeField("words", &AbilityCueWireEntry::Words),
            MakeField("point", &AbilityCueWireEntry::Point)
                .Quantize(-kNetPositionRange, kNetPositionRange, kAbilityHitPointBits),
            MakeField("normal", &AbilityCueWireEntry::Normal)
                .Quantize(-1.0f, 1.0f, kAbilityHitNormalBits),
            MakeField("gravity_frame", &AbilityCueWireEntry::GravityFrame),
        };
    }
};

template <>
struct TypeSchema<AbilityCueLogWire>
{
    static constexpr std::string_view Name = "ability_cue_log_wire";
    static auto Fields() { return std::tuple{ MakeField("counters", &AbilityCueLogWire::Counters) }; }
};

template <>
struct ReplicationCodec<AbilityCueLog>
{
    using Wire = AbilityCueLogWire;
    // Always as long as the ring: a list that grew would send every element it grew by.
    using Lists = std::tuple<ReplicatedListOf<AbilityCueWireEntry, kAbilityCueLogCapacity>>;
    static constexpr std::string_view ListNames[] = { "entries" };
    static void ToWire(const ReplicationWireContext& context, const AbilityCueLog& log, ReplicationImage& image);
    static void FromWire(const ReplicationWireContext& context, const ReplicationImage& image, AbilityCueLog& log);
};
