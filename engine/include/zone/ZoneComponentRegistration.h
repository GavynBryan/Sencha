#pragma once

#include <world/ComponentRegistrar.h>
#include <zone/CrossesZones.h>
#include <zone/WorldConnectionComponents.h>

// How one zone reaches another: the authored attachment points and the links
// between them, the apertures a link joins, what gates a link, and which
// characters may cross.
using ZoneComponents = ComponentSet<WorldDock, WorldLink, LinkAperture, DockGateBinding, CrossesZones>;

inline void RegisterZoneComponents(ComponentRegistrar& registrar)
{
    registrar.AddAll<ZoneComponents>();
}
