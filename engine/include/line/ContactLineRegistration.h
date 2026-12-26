#pragma once

#include <line/ContactLine.h>
#include <world/ComponentRegistrar.h>

// A line prefab's authored definition and the authority's working state while
// it is out. Its mesh is a Span (span/Span.h).
using ContactLineComponents = ComponentSet<ContactLine, ContactLineState>;

inline void RegisterContactLineComponents(ComponentRegistrar& registrar)
{
    registrar.AddAll<ContactLineComponents>();
}

// A line out from something relocated draws home (docs/gameplay/relocation.md).
void RegisterContactLineRelocation(World& world);
