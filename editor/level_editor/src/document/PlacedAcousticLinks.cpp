#include "PlacedAcousticLinks.h"

#include "document/EditorDocument.h"
#include "cook/LinkCook.h"
#include "document/WorldDocument.h"

#include <world/registry/Registry.h>

#include <cstdint>
#include <optional>
#include <set>

std::vector<AcousticLink> LinksWithinFocus(const WorldDocument& world, ZoneId zone)
{
    std::vector<AcousticLink> links;
    const EditorDocument& host = world.LinkHostDocument();
    const std::vector<EntityId> held = LinkEntitiesOf(host);
    if (held.empty())
        return links;
    std::vector<AuthoredApertureCookInput> apertures;
    CollectAuthoredApertures(world.FocusDocument(), zone, apertures);
    const std::set<std::uint64_t> refused = RefusedLinks(world.ValidationRecords());
    for (const EntityId entity : held)
    {
        const WorldLink& link = *host.GetRegistry().Components.TryGet<WorldLink>(entity);
        const std::optional<ApertureFrame> a = AuthoredApertureFrame(apertures, link.EndpointA.Target);
        const std::optional<ApertureFrame> b = AuthoredApertureFrame(apertures, link.EndpointB.Target);
        if (a && b && !refused.contains(link.Id.Value))
            links.push_back({ .ZoneA = zone, .ZoneB = zone, .FrameA = *a, .FrameB = *b });
    }
    return links;
}
