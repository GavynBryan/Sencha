#pragma once

#include <assets/cook/BrushClustering.h>
#include <math/Vec.h>
#include <math/geometry/3d/Aabb3d.h>

#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <vector>

//=============================================================================
// Static collision triangles
//
// The single source of static collision geometry for every cook product that
// needs to agree on what is solid: the collision, navigation and acoustic cooks
// read the same triangles, so a wall that exists physically cannot vanish from
// another product because two cooks classified geometry differently.
//
// Today every static collider is a brush. Authored static colliders join this
// source when they gain an authored form.
//=============================================================================

// The gameplay tag each material names as its surface, by the material's path; none for one that names none.
using SurfaceByMaterialPath = std::map<std::string, std::string, std::less<>>;

// A triangle soup: every three indices name one triangle's positions.
struct StaticCollisionGeometry
{
    std::vector<Vec3d> Positions;
    std::vector<std::uint32_t> Indices;
    Aabb3d Bounds = Aabb3d::Empty();
    // Surface kinds by name. The first is empty and means none.
    std::vector<std::string> Surfaces{ std::string{} };
    // For each triangle, its place in Surfaces.
    std::vector<std::uint8_t> TriangleSurfaces;
    // The kinds that did not fit in Surfaces. Their triangles have none.
    std::vector<std::string> SurfacesLeftOut;
};

// Every brush's triangles in world space, in order. Positions are the brushes'
// own, to the bit, so corners that brushes share stay shared; vertices are not
// welded.
[[nodiscard]] StaticCollisionGeometry
CollectStaticCollisionGeometry(std::span<const CookBrushGeometry> brushes, const SurfaceByMaterialPath& surfaces = {});
