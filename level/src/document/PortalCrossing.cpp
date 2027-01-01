#include "document/PortalCrossing.h"

#include "document/EditorDocument.h"
#include "document/EditorScene.h"

#include <zone/WorldConnectionComponents.h>

#include <algorithm>

std::vector<ApertureFrame> PortalFramesOf(const EditorDocument& document)
{
    std::vector<ApertureFrame> portals;
    const World& world = document.GetRegistry().Components;
    if (!world.IsRegistered<LinkAperture>())
        return portals;
    world.ForEachComponent<LinkAperture>([&](EntityId entity, const LinkAperture& aperture) {
        const Transform3f* pose = document.GetScene().TryGetWorldTransform(entity);
        if (pose != nullptr && CheckApertureFrame(*pose, aperture.HalfExtents) == ApertureFrameFault::None)
            portals.push_back(MakeApertureFrame(*pose, aperture.HalfExtents));
    });
    return portals;
}

bool CrossesAny(std::span<const ApertureFrame> portals, const Vec3d& from, const Vec3d& to)
{
    return std::ranges::any_of(portals, [&](const ApertureFrame& portal) { return CrossAperture(portal, from, to).has_value(); });
}
