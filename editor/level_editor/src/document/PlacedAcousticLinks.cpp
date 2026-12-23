#include "PlacedAcousticLinks.h"

#include "EditorDocument.h"
#include "LinkCook.h"

#include <world/registry/Registry.h>

#include <optional>

namespace
{
std::optional<ApertureFrame> FrameOf(std::span<const AuthoredApertureCookInput> apertures, const PersistableRef& end)
{
    const AuthoredApertureCookInput* aperture = FindAuthoredAperture(apertures, end.Target);
    if (aperture == nullptr
        || CheckApertureFrame(aperture->Transform, aperture->Aperture.HalfExtents) != ApertureFrameFault::None)
        return std::nullopt;
    return MakeApertureFrame(aperture->Transform, aperture->Aperture.HalfExtents);
}
} // namespace

std::vector<AcousticLink> LinksWithin(const EditorDocument& level, ZoneId zone)
{
    std::vector<AcousticLink> links;
    const std::vector<EntityId> held = LinkEntitiesOf(level);
    if (held.empty())
        return links;
    std::vector<AuthoredApertureCookInput> apertures;
    CollectAuthoredApertures(level, zone, apertures);
    for (const EntityId entity : held)
    {
        const WorldLink& link = *level.GetRegistry().Components.TryGet<WorldLink>(entity);
        const std::optional<ApertureFrame> a = FrameOf(apertures, link.EndpointA);
        const std::optional<ApertureFrame> b = FrameOf(apertures, link.EndpointB);
        if (a && b && ApertureExtentsMatch(a->HalfExtents, b->HalfExtents))
            links.push_back({ .ZoneA = zone, .ZoneB = zone, .FrameA = *a, .FrameB = *b });
    }
    return links;
}
