#pragma once

#include <carry/BodyCarry.h>
#include <core/metadata/TypeSchema.h>
#include <net/ReplicationLayout.h>

#include <cstdint>

// What a client is told of a carry: which body, and nothing of how it is held, which is for who simulates it.
struct BodyCarryWire
{
    std::uint64_t Body = 0;
};

template <>
struct TypeSchema<BodyCarryWire>
{
    static constexpr std::string_view Name = "body_carry_wire";
    static auto Fields() { return std::tuple{ MakeField("body", &BodyCarryWire::Body) }; }
};

template <>
struct ReplicationCodec<BodyCarry>
{
    using Wire = BodyCarryWire;
    static void ToWire(const ReplicationWireContext& context, const BodyCarry& carry, BodyCarryWire& wire);
    static void FromWire(const ReplicationWireContext& context, const BodyCarryWire& wire, BodyCarry& carry);
};
