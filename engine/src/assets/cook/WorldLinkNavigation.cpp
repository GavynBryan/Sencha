#include <assets/cook/WorldLinkNavigation.h>

#include <core/hash/SplitMix64.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/RigidMapping.h>
#include <navigation/NavLinkComponent.h>
#include <navigation/NavTraversal.h>
#include <zone/WorldConnectionComponents.h>

#include <algorithm>
#include <string>

namespace
{
    // Stable across cooks, distinct per link and direction; a clash with an
    // authored id is the cook's nav.link.id_duplicate.
    NavLinkId NavLinkIdThrough(LinkId link, DockSide entered)
    {
        std::uint64_t state = link.Value * 2u + (entered == DockSide::B ? 1u : 0u);
        return NavLinkId{ SplitMix64(state) | 1u };
    }

    const LinkEndpoint* EndOf(const ZoneHeader& zone, LinkId link, DockSide side)
    {
        const auto found = std::ranges::find_if(zone.Links, [&](const LinkEndpoint& endpoint) {
            return endpoint.Id == link && endpoint.Side == side;
        });
        return found != zone.Links.end() ? &*found : nullptr;
    }
}

std::vector<NavLinkRecord> WorldLinkNavLinks(const ZoneHeader& zone)
{
    std::vector<NavLinkRecord> records;
    for (const LinkEndpoint& a : zone.Links)
    {
        if (a.Side != DockSide::A || a.OtherZone != zone.Id || !a.Aperture)
            continue;
        const LinkEndpoint* b = EndOf(zone, a.Id, DockSide::B);
        if (b == nullptr || !b->Aperture || !IsValidApertureFrame(*a.Aperture) || !IsValidApertureFrame(*b->Aperture)
            || !ApertureExtentsMatch(a.Aperture->HalfExtents, b->Aperture->HalfExtents)
            || !IsUprightMapping(ApertureMapping(*a.Aperture, *b->Aperture)))
            continue;
        for (const DockSide entered : { DockSide::A, DockSide::B })
        {
            const std::uint32_t direction = entered == DockSide::A ? DockDirectionAToB : DockDirectionBToA;
            if ((a.Directions & direction) == 0)
                continue;
            const ApertureFrame& entry = entered == DockSide::A ? *a.Aperture : *b->Aperture;
            const ApertureFrame& exit = entered == DockSide::A ? *b->Aperture : *a.Aperture;
            records.push_back(NavLinkRecord{
                .Id = NavLinkIdThrough(a.Id, entered),
                .Traversal = std::string(kNavWorldLinkTraversal),
                .Directions = NavLinkDirectionForward,
                // Walked to the plane and on from it: the stand-off each side.
                .BaseCost = 2.0f * kNavWorldLinkStandOff,
                .EntryRadius = kNavWorldLinkStandOff * 0.5f,
                .Entry = NavWorldLinkAnchor(entry),
                .Exit = NavWorldLinkAnchor(exit),
            });
        }
    }
    std::ranges::sort(records, {}, [](const NavLinkRecord& record) { return record.Id.Value; });
    return records;
}
