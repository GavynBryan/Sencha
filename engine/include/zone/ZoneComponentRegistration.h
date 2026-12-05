#pragma once

#include <world/ComponentRegistrar.h>
#include <zone/CrossesZones.h>
#include <zone/WorldConnectionComponents.h>
#include <zone/ZoneHunt.h>

// How one zone reaches another: the authored attachment points and the links
// between them, the apertures a link joins, what gates a link, which
// characters may cross, and which hunt through zones that are not loaded.
using ZoneComponents = ComponentSet<WorldDock, WorldLink, LinkAperture, DockGateBinding, CrossesZones, ZoneHunt>;

inline void RegisterZoneComponents(ComponentRegistrar& registrar)
{
    registrar.AddAll<ZoneComponents>();
}
