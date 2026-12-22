#include "DocumentCollisionCook.h"

#include "CookArtifactPaths.h"
#include "CookArtifactTransaction.h"
#include "CookStepProgress.h"
#include "DocumentArtifactCatalog.h"
#include "DocumentCookContext.h"

#include <assets/cook/CollisionShapeCook.h>
#include <core/assets/AssetPath.h>
#include <physics/PhysicsTypes.h>
#include <project/CookProfile.h>

#include <cmath>
#include <fstream>
#include <string>
#include <system_error>

namespace
{
CookDiagnostic SurfaceLeftOut(const std::string& surface)
{
    CookDiagnostic diagnostic;
    diagnostic.Severity = CookDiagnosticSeverity::Warning;
    diagnostic.Source = CookDiagnosticSource::Document;
    diagnostic.Rule = "collision.surfaces.too_many";
    diagnostic.Message = "the level uses more than " + std::to_string(kMaxSurfacesOfMesh - 1)
        + " surfaces: '" + surface + "' is left out, and hits on it report no surface";
    return diagnostic;
}
} // namespace

bool CookDocumentCollision(const DocumentCookContext& ctx,
                           const StaticCollisionGeometry& geometry,
                           std::optional<SmapCollision>& collision)
{
    DocumentCookResult& result = ctx.Result;
    ctx.Progress.Begin(CookStepIds::Collision);
    if (ctx.Progress.Cancelled(result))
        return false;
    collision.reset();
    if (!geometry.Indices.empty())
    {
        // Far from the world's origin the mesh is kept near its own, where its floats are finer. One
        // offset for all, so corners that were shared stay so.
        const Vec3d middle = geometry.Bounds.Center();
        const Vec3d origin(std::round(middle.X), std::round(middle.Y), std::round(middle.Z));
        std::vector<Vec3d> positions = geometry.Positions;
        for (Vec3d& position : positions)
            position = position - origin;

        std::string error;
        const std::vector<std::byte> blob = BakeCollisionBlob(positions, geometry.Indices, geometry.TriangleSurfaces, &error);
        if (blob.empty())
        {
            result.Error = "CookDocument: " + error;
            return false;
        }
        const std::string rel = CollisionRel(ctx.Stem());
        const std::filesystem::path staged = ctx.Transaction.Stage(ctx.AssetsRoot / ".cooked" / rel);
        std::error_code ec;
        std::filesystem::create_directories(staged.parent_path(), ec);
        std::ofstream stream(staged, std::ios::binary | std::ios::trunc);
        stream.write(reinterpret_cast<const char*>(blob.data()), static_cast<std::streamsize>(blob.size()));
        if (!stream.good())
        {
            result.Error = "CookDocument: could not write collision '" + rel + "'";
            return false;
        }
        ctx.Catalog.AddCollision(AssetPathOf(rel), ".cooked/" + rel);
        collision = SmapCollision{ .BlobPath = rel, .Origin = origin };
        if (geometry.Surfaces.size() > 1)
            collision->Surfaces = geometry.Surfaces;
        for (const std::string& surface : geometry.SurfacesLeftOut)
            result.Diagnostics.push_back(SurfaceLeftOut(surface));
    }
    ctx.Progress.Complete();
    return true;
}
