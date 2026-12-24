#pragma once

#include "authoring/EditorComponentAdapter.h"
#include "properties/PropertyNode.h"

#include <math/Vec.h>

#include <vector>

class WorldDocument;
struct WorldLink;

// What the views and a link's sheet show of who comes out of it (document/LinkArrival.h), read from the link and its
// apertures as they stand now. Nothing for a link the game would refuse, or with an end in a zone that is not open.

// A figure outside each end somebody can come out of, and an arrow along its down. It has no pick proxy, so a click
// goes to what is behind it.
void AppendArrivalFigures(ViewportAffordanceOutput& output, WorldDocument& world, const WorldLink& link, Vec4 colour);

// What whoever comes out stands on: one note, or one for each end where the two differ.
[[nodiscard]] std::vector<PropertyNode> ArrivalNotes(WorldDocument& world, const WorldLink& link);
