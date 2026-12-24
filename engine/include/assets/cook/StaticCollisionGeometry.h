#pragma once

#include <assets/cook/BrushClustering.h>
#include <math/Vec.h>
#include <math/geometry/3d/Aabb3d.h>

#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

//=============================================================================
// Static collision triangles
//
// The single source of static collision geometry for every cook product that
// needs to agree on what is solid: the collision, navigation and acoustic cooks
// read the same triangles, so a wall that exists physically cannot vanish from
// another product because two cooks classified geometry differently.
//
// What it collects is the brushes. A placed collider is a body of its own at run
// time and navigation finds it there, so a cook that has to know of one at bake
// time adds it with AppendSolid.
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

// Adds triangles in world space, every three corners one, all made of `surface`: a gameplay tag, or empty for none.
void AppendSolid(StaticCollisionGeometry& geometry, std::span<const Vec3d> corners, std::string_view surface);
