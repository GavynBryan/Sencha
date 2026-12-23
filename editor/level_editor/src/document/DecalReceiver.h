#pragma once

#include "DecalPlacement.h"

#include <assets/static_mesh/MeshGeometry.h>
#include <ecs/EntityId.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/Transform3d.h>
#include <render/DecalClip.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

class MeshTriangles;

// Brushwork or a placed mesh, as decals see it. A cell of the cook and a brush of the solid view are both one.
struct DecalReceiver
{
    Aabb3d LocalBounds = Aabb3d::Empty();
    Transform3f ToWorld = Transform3f::Identity();
    std::uint32_t Sections = 0; // that take decals, one bit each
    EntityId PlacedMesh;        // none for brushwork, which always stands still
    bool MovedByPhysics = false;

    friend bool operator==(const DecalReceiver&, const DecalReceiver&) = default;
};

// Whether the decal is for this receiver and their bounds meet.
[[nodiscard]] bool MayLieOn(const DecalPlacement& decal, const DecalReceiver& receiver);

// The receiver's triangles inside the decal's box, cut to it, in the receiver's space. Empty when there are none.
[[nodiscard]] DecalGeometry CutOutOf(const DecalReceiver& receiver, const MeshTriangles& triangles,
                                     const DecalPlacement& decal);

// One decal's triangles on one receiver.
struct DecalCut
{
    const DecalPlacement* Decal = nullptr;
    const DecalGeometry* Geometry = nullptr;
};

// Decals of one order on one receiver, a section for each run of one material.
struct DecalMeshPart
{
    std::int32_t Order = 0;
    MeshGeometry Geometry;
    std::vector<const DecalPlacement*> Slots; // a decal of each slot's material
};

// One receiver's cuts, given in document order, as meshes by ascending order. Within an order the later decal is
// drawn over the earlier. An order that needs more than a mesh's sections takes several parts, and which of those
// lies on top is not certain.
[[nodiscard]] std::vector<DecalMeshPart> MeshesOfDecals(std::span<const DecalCut> cuts);
