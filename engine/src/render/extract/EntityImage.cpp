#include <render/extract/EntityImage.h>

#include <zone/ResolvedLinks.h>

EntityImage ImageSeenThrough(EntityImage eye, LinkId link, DockSide near)
{
    if (eye == EntityImage::WhereItStands())
        return EntityImage::CarriedOutOf(link, OtherSide(near));
    const bool backWhereItCameFrom = eye == EntityImage::CarriedOutOf(link, near);
    return backWhereItCameFrom ? EntityImage::WhereItStands() : EntityImage::None();
}
