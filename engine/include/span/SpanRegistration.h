#pragma once

#include <span/Span.h>
#include <world/ComponentRegistrar.h>

// A stretched mesh and where it runs.
using SpanComponents = ComponentSet<Span, SpanEnds>;

inline void RegisterSpanComponents(ComponentRegistrar& registrar)
{
    registrar.AddAll<SpanComponents>();
}
