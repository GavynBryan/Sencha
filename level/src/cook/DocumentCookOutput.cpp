#include "DocumentCookOutput.h"

#include "CookArtifactPaths.h"
#include "CookArtifactTransaction.h"
#include "CookReceipt.h"
#include "DocumentArtifactCatalog.h"
#include "DocumentCook.h"
#include "DocumentCookContext.h"

#include <core/assets/AssetPath.h>

#include <filesystem>
#include <format>
#include <string>

namespace
{
CookedArtifact ArtifactAt(const std::string& pathInCookedFolder, AssetType kind)
{
    return { AssetPathOf(pathInCookedFolder), CookedFilePath(pathInCookedFolder), kind };
}

std::optional<CookedArtifact> Stage(const DocumentCookContext& ctx, const CookedArtifact& artifact,
                                    std::span<const std::byte> bytes)
{
    if (bytes.empty() || !ctx.Transaction.Write(ctx.AssetsRoot / artifact.FileRelPath, bytes))
    {
        ctx.Result.Error = std::format("CookDocument: could not write '{}'", artifact.FileRelPath);
        return std::nullopt;
    }
    ctx.Catalog.Add(artifact);
    return artifact;
}
} // namespace

std::optional<CookedArtifact> StageArtifact(const DocumentCookContext& ctx, AssetType kind, std::string_view file,
                                            std::span<const std::byte> bytes)
{
    return Stage(ctx, ArtifactAt(DocumentArtifactRel(ctx.Stem(), file), kind), bytes);
}

std::optional<CookedArtifact> StageCookedScene(const DocumentCookContext& ctx, std::span<const std::byte> smap)
{
    return Stage(ctx, ArtifactAt(ctx.Paths.Stem + ".smap", AssetType::Scene), smap);
}

std::optional<CookedArtifact> RestoreKeptStep(const DocumentCookContext& ctx, const CookStepReceipt& kept)
{
    std::optional<CookedArtifact> restored;
    for (const CookedArtifact& copy : kept.Artifacts)
    {
        const std::filesystem::path file = std::filesystem::path(copy.FileRelPath).filename();
        restored = ArtifactAt(DocumentArtifactRel(ctx.Stem(), file.generic_string()), copy.Type);
        std::string error;
        if (!ctx.Transaction.Copy(ctx.AssetsRoot / copy.FileRelPath, ctx.AssetsRoot / restored->FileRelPath, &error))
        {
            ctx.Result.Error = "CookDocument: " + error;
            return std::nullopt;
        }
        ctx.Catalog.Add(*restored);
    }
    if (!restored)
        ctx.Result.Error = std::format("CookDocument: what was kept of '{}' names no file", kept.StepId);
    return restored;
}
