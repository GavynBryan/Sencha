#pragma once

class PlacementSession;
struct EditorOverlayState;

// The pending placement's cross and facing arrow (warning-coloured when
// refused), and an entity's marker; for a chain, the line it runs along, its joints and how
// many links it takes. Appended to the markers and labels rebuilt just before this runs.
void AppendPlacementMarks(const PlacementSession& session, float gridSpacing, EditorOverlayState& overlay);
