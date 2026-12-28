#pragma once

#include <abilities/AbilityWirePrecision.h>
#include <abilities/ActiveAbilities.h>
#include <core/metadata/ScalarGroup.h>
#include <core/metadata/TypeSchema.h>
#include <math/MathSchemas.h>
#include <net/ReplicationLayout.h>
#include <world/GravityFrame.h>

#include <cstdint>
#include <tuple>

// What a record says to every machine that presents it: its activation, phase,
// pulse cues and end. Leases, owned tags, the trigger and the pulses themselves stay
// with the authority; the grant goes only as the number the activation is named by.
// One run per rate of change, so a pulse resends only how often its cues were given
// and where (docs/gameplay/abilitykit.md, "Replication").

// CommandTick, PhaseStart, EndTick: at its start, each phase and its end.
struct ActiveAbilityWireTicks
{
    std::uint64_t Values[3] = {};
};

// The ability's wire key; Origin | State << 8 | Phase << 16 | EndReason << 24;
// EndElement; the grant's id.
struct ActiveAbilityWireWords
{
    std::uint32_t Values[4] = {};
};

struct ActiveAbilityWireRecord
{
    ActiveAbilityWireTicks Ticks;
    ActiveAbilityWireWords Words;
};

static_assert(kAbilityRecordCapacity == 6, "ActiveAbilitiesWire names one member per record.");

struct ActiveAbilitiesWire
{
    ActiveAbilityWireRecord R0, R1, R2, R3, R4, R5;
};

static_assert(kAbilityPulseCueCapacity == 4, "ActiveAbilitiesWire names one member per pulse cue of a record.");

// A record's pulse cues, in three lists of one element a record: what changes with each pulse, what they struck, and
// which way things fall there.
struct ActiveAbilityWirePulseCues
{
    // AbilityPulseCue::Given, a cue's in the low half of a word and the next one's in the high half.
    std::uint32_t Given01 = 0;
    std::uint32_t Given23 = 0;
    // AbilityPulseCues' LatestCue in the lowest byte, Phase in the next and PhaseChanges in the upper half.
    std::uint32_t Which = 0;
    Vec3d Point0 = Vec3d::Zero();
    Vec3d Point1 = Vec3d::Zero();
    Vec3d Point2 = Vec3d::Zero();
    Vec3d Point3 = Vec3d::Zero();
};

struct ActiveAbilityWirePulseHits
{
    // As wire entities.
    std::uint64_t Target0 = 0, Target1 = 0, Target2 = 0, Target3 = 0;
    Vec3d Normal0 = Vec3d::Zero();
    Vec3d Normal1 = Vec3d::Zero();
    Vec3d Normal2 = Vec3d::Zero();
    Vec3d Normal3 = Vec3d::Zero();
};

struct ActiveAbilityWireFrames
{
    GravityFrame Cue0, Cue1, Cue2, Cue3;
    // AbilityRecord::PhaseGravityFrame.
    GravityFrame Phase;
};

template <>
struct PackedScalarGroup<ActiveAbilityWireWords>
{
    static constexpr std::size_t Count = 4;
    using Component = std::uint32_t;
};

template <>
struct PackedScalarGroup<ActiveAbilityWireTicks>
{
    static constexpr std::size_t Count = 3;
    using Component = std::uint64_t;
};

template <>
struct TypeSchema<ActiveAbilityWireRecord>
{
    static constexpr std::string_view Name = "active_ability_wire_record";
    static auto Fields()
    {
        return std::tuple{
            MakeField("ticks", &ActiveAbilityWireRecord::Ticks),
            MakeField("words", &ActiveAbilityWireRecord::Words),
        };
    }
};

template <>
struct TypeSchema<ActiveAbilitiesWire>
{
    static constexpr std::string_view Name = "active_abilities_wire";
    static auto Fields()
    {
        return std::tuple{ MakeField("r0", &ActiveAbilitiesWire::R0), MakeField("r1", &ActiveAbilitiesWire::R1),
                           MakeField("r2", &ActiveAbilitiesWire::R2), MakeField("r3", &ActiveAbilitiesWire::R3),
                           MakeField("r4", &ActiveAbilitiesWire::R4), MakeField("r5", &ActiveAbilitiesWire::R5) };
    }
};

template <>
struct TypeSchema<ActiveAbilityWirePulseCues>
{
    using Cues = ActiveAbilityWirePulseCues;
    static constexpr std::string_view Name = "active_ability_wire_pulse_cues";
    static auto Fields()
    {
        const auto point = [](std::string_view name, Vec3d Cues::*member) {
            return MakeField(name, member).Quantize(-kNetPositionRange, kNetPositionRange, kAbilityHitPointBits);
        };
        return std::tuple{ MakeField("given01", &Cues::Given01), MakeField("given23", &Cues::Given23),
                           MakeField("which", &Cues::Which),     point("point0", &Cues::Point0),
                           point("point1", &Cues::Point1),       point("point2", &Cues::Point2),
                           point("point3", &Cues::Point3) };
    }
};

template <>
struct TypeSchema<ActiveAbilityWirePulseHits>
{
    using Hits = ActiveAbilityWirePulseHits;
    static constexpr std::string_view Name = "active_ability_wire_pulse_hits";
    static auto Fields()
    {
        const auto normal = [](std::string_view name, Vec3d Hits::*member) {
            return MakeField(name, member).Quantize(-1.0f, 1.0f, kAbilityHitNormalBits);
        };
        return std::tuple{ MakeField("target0", &Hits::Target0), MakeField("target1", &Hits::Target1),
                           MakeField("target2", &Hits::Target2), MakeField("target3", &Hits::Target3),
                           normal("normal0", &Hits::Normal0),    normal("normal1", &Hits::Normal1),
                           normal("normal2", &Hits::Normal2),    normal("normal3", &Hits::Normal3) };
    }
};

template <>
struct TypeSchema<ActiveAbilityWireFrames>
{
    static constexpr std::string_view Name = "active_ability_wire_frames";
    static auto Fields()
    {
        return std::tuple{ MakeField("cue0", &ActiveAbilityWireFrames::Cue0),
                           MakeField("cue1", &ActiveAbilityWireFrames::Cue1),
                           MakeField("cue2", &ActiveAbilityWireFrames::Cue2),
                           MakeField("cue3", &ActiveAbilityWireFrames::Cue3),
                           MakeField("phase", &ActiveAbilityWireFrames::Phase) };
    }
};

template <>
struct ReplicationCodec<ActiveAbilities>
{
    using Wire = ActiveAbilitiesWire;
    // Always one element a record: a list that grew would send every element it grew by.
    using Lists = std::tuple<ReplicatedListOf<ActiveAbilityWirePulseCues, kAbilityRecordCapacity>,
                             ReplicatedListOf<ActiveAbilityWirePulseHits, kAbilityRecordCapacity>,
                             ReplicatedListOf<ActiveAbilityWireFrames, kAbilityRecordCapacity>>;
    static constexpr std::string_view ListNames[] = { "pulse_cues", "pulse_hits", "gravity_frames" };
    static void ToWire(const ReplicationWireContext& context, const ActiveAbilities& active, ReplicationImage& image);
    static void FromWire(const ReplicationWireContext& context, const ReplicationImage& image, ActiveAbilities& active);
};
