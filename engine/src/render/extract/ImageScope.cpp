#include <render/extract/ImageScope.h>

#include <zone/ResolvedLinks.h>

std::uint64_t CarriedRenderScope(LinkId link, DockSide far)
{
    return (link.Value << 1) | (far == DockSide::B ? 1u : 0u);
}

std::uint64_t ImageSeenThrough(std::uint64_t eye, LinkId link, DockSide near)
{
    if (eye == kImageWhereItStands)
        return CarriedRenderScope(link, OtherSide(near));
    const bool backWhereItCameFrom = eye == CarriedRenderScope(link, near);
    return backWhereItCameFrom ? kImageWhereItStands : kNoImage;
}
