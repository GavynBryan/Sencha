#pragma once

#include <zone/WorldPartitionIds.h>

#include <cstdint>

// Which image of an entity a draw shows, and which one an eye stands in: where the
// entity stands, or the half a link carried out of one side.
// docs/renderer/straddling-meshes.md, "What a camera excludes".
class EntityImage
{
public:
    [[nodiscard]] static constexpr EntityImage WhereItStands() { return EntityImage(Kind::WhereItStands, {}, {}); }
    // The image of an eye past two different links, which no draw shows.
    [[nodiscard]] static constexpr EntityImage None() { return EntityImage(Kind::None, {}, {}); }
    [[nodiscard]] static constexpr EntityImage CarriedOutOf(LinkId link, DockSide side)
    {
        return EntityImage(Kind::Carried, link, side);
    }

    friend constexpr bool operator==(const EntityImage&, const EntityImage&) = default;

private:
    enum class Kind : std::uint8_t
    {
        None,
        WhereItStands,
        Carried,
    };

    constexpr EntityImage(Kind kind, LinkId link, DockSide side)
        : Link(link)
        , Shown(kind)
        , Side(side)
    {
    }

    LinkId Link;
    Kind Shown;
    DockSide Side;
};

// The image an eye standing in `eye` is in once it looks in through the `near` side of `link`.
[[nodiscard]] EntityImage ImageSeenThrough(EntityImage eye, LinkId link, DockSide near);
