#pragma once

#include <core/metadata/ScalarGroup.h>
#include <ecs/ComponentAnnotations.h>

#include <array>
#include <cstddef>
#include <cstdint>

// Corners along one side of a tile. Tiles side by side both hold the corners between them.
inline constexpr int kFluidSolidCorners = 16;

// Four corners to a word, row after row.
using FluidSolidCornerWords = std::array<std::uint32_t, kFluidSolidCorners * kFluidSolidCorners / 4>;

template <>
struct PackedScalarGroup<FluidSolidCornerWords>
{
    static constexpr std::size_t Count = std::tuple_size_v<FluidSolidCornerWords>;
    using Component = std::uint32_t;
};

// Where one square of a fluid's surface is solid: a value at each corner of a level grid, solid from
// kFluidSolidFrom up and blended between. FluidSolidSystem makes and writes it, on the authority.
struct SENCHA_COMPONENT("sencha.fluid_solid_tile")
       SENCHA_SCHEMA("fluid_solid_tile")
       SENCHA_SCENE_CHUNK("FSTL")
       SENCHA_REPLICATED
       SENCHA_SAVED
FluidSolidTile
{
    SENCHA_FIELD("corners") SENCHA_RUNTIME
    FluidSolidCornerWords Corners{};

    [[nodiscard]] std::uint8_t At(int u, int v) const
    {
        return static_cast<std::uint8_t>(Corners[WordOf(u, v)] >> ShiftOf(u));
    }
    void Set(int u, int v, std::uint8_t value)
    {
        std::uint32_t& word = Corners[WordOf(u, v)];
        word = (word & ~(0xFFu << ShiftOf(u))) | (std::uint32_t{ value } << ShiftOf(u));
    }

private:
    static std::size_t WordOf(int u, int v) { return static_cast<std::size_t>((v * kFluidSolidCorners + u) / 4); }
    static int ShiftOf(int u) { return 8 * (u % 4); }
};

#if !defined(SENCHA_CODEGEN)
#  include <physics/components/FluidSolidTile.sencha.h>
#endif
