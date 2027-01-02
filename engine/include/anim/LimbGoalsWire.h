#pragma once

#include <anim/LimbGoals.h>
#include <core/metadata/ScalarGroup.h>
#include <core/metadata/TypeSchema.h>
#include <net/ReplicationLayout.h>

#include <cstdint>

// The owner's wire entity, the owner's key, the target's wire entity.
struct LimbGoalWireEntities
{
    std::uint64_t Values[3] = {};
};

// Limb, Socket, Sequence, the point's three coordinates as they are in memory, then Kind | AtTarget << 8.
struct LimbGoalWireWords
{
    std::uint32_t Values[7] = {};
};

struct LimbGoalWire
{
    LimbGoalWireEntities Entities{};
    LimbGoalWireWords Words{};
};

static_assert(kMostLimbGoals == 8, "LimbGoalsWire names one member per goal.");

struct LimbGoalsWire
{
    LimbGoalWire G0{}, G1{}, G2{}, G3{}, G4{}, G5{}, G6{}, G7{};
    std::uint32_t LastSequence = 0;
    std::uint32_t Count = 0;
};

template <>
struct PackedScalarGroup<LimbGoalWireEntities>
{
    static constexpr std::size_t Count = 3;
    using Component = std::uint64_t;
};

template <>
struct PackedScalarGroup<LimbGoalWireWords>
{
    static constexpr std::size_t Count = 7;
    using Component = std::uint32_t;
};

template <>
struct TypeSchema<LimbGoalWire>
{
    static constexpr std::string_view Name = "limb_goal_wire";
    static auto Fields()
    {
        return std::tuple{ MakeField("entities", &LimbGoalWire::Entities), MakeField("words", &LimbGoalWire::Words) };
    }
};

template <>
struct TypeSchema<LimbGoalsWire>
{
    static constexpr std::string_view Name = "limb_goals_wire";
    static auto Fields()
    {
        using W = LimbGoalsWire;
        return std::tuple{ MakeField("g0", &W::G0), MakeField("g1", &W::G1), MakeField("g2", &W::G2),
                           MakeField("g3", &W::G3), MakeField("g4", &W::G4), MakeField("g5", &W::G5),
                           MakeField("g6", &W::G6), MakeField("g7", &W::G7),
                           MakeField("last_sequence", &W::LastSequence), MakeField("count", &W::Count) };
    }
};

// A character's goals go to every machine that sees it, and each poses the limbs for itself.
template <>
struct ReplicationCodec<LimbGoals>
{
    using Wire = LimbGoalsWire;
    static void ToWire(const ReplicationWireContext& context, const LimbGoals& goals, LimbGoalsWire& wire);
    static void FromWire(const ReplicationWireContext& context, const LimbGoalsWire& wire, LimbGoals& goals);
};
