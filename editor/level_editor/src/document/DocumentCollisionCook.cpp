#include "DocumentCollisionCook.h"

#include "CookArtifactPaths.h"
#include "CookArtifactTransaction.h"
#include "CookStepProgress.h"
#include "DocumentArtifactCatalog.h"
#include "DocumentCookContext.h"
#include "DocumentCookRequest.h"

#include <assets/cook/CollisionShapeCook.h>
#include <assets/cook/CookedCache.h>
#include <core/assets/AssetPath.h>
#include <core/io/FileBytes.h>
#include <physics/CollisionFile.h>
#include <physics/PhysicsTypes.h>
#include <project/CookProfile.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace
{
// False when nothing is published that this build reads.
bool ReadPublishedCollision(const std::filesystem::path& assetsRoot, const CookedSourceEntry* published,
                            std::optional<SmapCollision>& collision)
{
    if (published == nullptr)
        return false;
    const auto cookedScene = std::ranges::find(published->Artifacts, AssetType::Scene, &CookedArtifact::Type);
    std::vector<std::byte> bytes;
    SmapContents scene;
    if (cookedScene == published->Artifacts.end() || !ReadFileBytes(assetsRoot / cookedScene->FileRelPath, bytes)
        || !ReadSmapMetadata(bytes, scene))
        return false;
    if (scene.Sidecars.Collision)
    {
        const std::string& path = scene.Sidecars.Collision->Shape.Path;
        std::vector<std::byte> shape;
        if (std::ranges::find(published->Artifacts, path, &CookedArtifact::Path) == published->Artifacts.end()
            || !ReadFileBytes(assetsRoot / ".cooked" / ContentRelativePath(path), bytes)
            || !DecodeCollisionFile(bytes, shape, nullptr))
            return false;
    }
    collision = std::move(scene.Sidecars.Collision);
    return true;
}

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
        const std::vector<std::byte> shape = BakeCollisionBlob(positions, geometry.Indices, geometry.TriangleSurfaces, &error);
        if (shape.empty())
        {
            result.Error = "CookDocument: " + error;
            return false;
        }
        const std::string rel = CollisionRel(ctx.Stem());
        if (!WriteFileBytes(ctx.Transaction.Stage(ctx.AssetsRoot / ".cooked" / rel), EncodeCollisionFile(shape)))
        {
            result.Error = "CookDocument: could not write collision '" + rel + "'";
            return false;
        }
        (void)ctx.Catalog.AddSidecar(AssetType::Collision, AssetPathOf(rel), ".cooked/" + rel);
        collision = SmapCollision{ .Shape = *ctx.Catalog.SidecarRef(AssetType::Collision), .Origin = origin };
        if (geometry.Surfaces.size() > 1)
            collision->Surfaces = geometry.Surfaces;
        for (const std::string& surface : geometry.SurfacesLeftOut)
            result.Diagnostics.push_back(SurfaceLeftOut(surface));
    }
    ctx.Progress.Complete();
    return true;
}

bool NeedsCollisionBake(const DocumentCookRequest& request, const std::filesystem::path& assetsRoot,
                        const CookedSourceEntry* published, std::optional<SmapCollision>& collision)
{
    if (request.Disposition(CookOutputFamilies::Collision) == CookOutputDisposition::Withdraw)
        return false;
    return request.Selects(CookStepIds::Collision)
        || !ReadPublishedCollision(assetsRoot, published, collision);
}
