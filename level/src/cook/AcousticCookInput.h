#pragma once

#include <assets/cook/AcousticBake.h>
#include <assets/cook/ProbeBake.h>
#include <assets/cook/StaticCollisionGeometry.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/Triangle3d.h>

#include <optional>
#include <span>
#include <vector>

class EditorDocument;

// What a zone's acoustics are baked from.
struct AcousticCookInput
{
    StaticCollisionGeometry Solid; // the zone's own: its brushes, then its placed colliders that never move
    AcousticBakeParams Params;
    Aabb3d Zone; // the space baked: around the zone's solids, and the air over them
    // The neighbours' triangles that reach into Zone, in an order that says nothing of whose they are.
    std::vector<Triangle3d> NeighbourSolids;
    // Of the zone's own SoundBlockers, those that stand in Zone.
    std::vector<ApertureFrame> Partings;
};

// Where each SoundBlocker placed in the document stands, for those whose collider is a box flat enough to shut a
// passage: a rectangle through its middle. In an order that says nothing of whose they are.
[[nodiscard]] std::vector<ApertureFrame> CollectPartings(const EditorDocument& document);

// Nothing for a zone with nothing solid in it.
[[nodiscard]] std::optional<AcousticCookInput> CollectAcousticCookInput(StaticCollisionGeometry solid,
                                                                        std::span<const ProbeHaloZone> neighbours,
                                                                        std::span<const ApertureFrame> partings);

[[nodiscard]] AcousticBakeResult BakeAcoustics(const AcousticCookInput& input);
