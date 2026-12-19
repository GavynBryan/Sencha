#pragma once

#include "BrushBakeCache.h"
#include "document/BrushPlacementFacts.h"

#include <core/assets/AssetRef.h>
#include <math/Mat.h>
#include <math/Vec.h>
#include <math/geometry/3d/Aabb3d.h>

#include <cstdint>
#include <span>
#include <string>
#include <vector>

class EditorScene;

// The surface each fluid volume of a document will have in game, resident for the solid
// viewport: the faces the cook takes (CookFluidSurfaceFaces), baked again only when the
// volume's shape, paint or turn changes. A volume the cook would refuse draws none.
class FluidSurfaceDraws
{
public:
    // Everything the faces follow from. The volume's position is no part of it.
    struct Source
    {
        BrushPlacementKey Shape;
        std::uint64_t     Content = 0; // the evaluated meshes, with their paint
        std::string       LevelDefault; // the material an unpainted face takes
        Vec3d             Up;
        bool              AlreadyDrawsAMesh = false;

        bool operator==(const Source&) const = default;
    };

    struct Surface
    {
        Source         From;
        BrushBakedMesh Baked;
        Mat4           World = Mat4::Identity();
        Aabb3d         WorldBounds = Aabb3d::Empty();
    };

    explicit FluidSurfaceDraws(BrushBakeCache& bakes);
    ~FluidSurfaceDraws();

    FluidSurfaceDraws(const FluidSurfaceDraws&) = delete;
    FluidSurfaceDraws& operator=(const FluidSurfaceDraws&) = delete;

    // Returns whether anything to draw changed, so a queue built from it can be redone.
    bool Refresh(const EditorScene& scene, const AssetRef& levelDefault);

    [[nodiscard]] std::span<const Surface> Surfaces() const { return Drawn; }

private:
    BrushBakeCache& Bakes;
    std::vector<Surface> Drawn;
};
