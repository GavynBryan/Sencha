#pragma once

#include "CookArtifactTransaction.h"
#include "CookReceipt.h"
#include "CookStepCache.h"

#include <assets/cook/CookedCache.h>
#include <core/assets/AssetId.h>
#include <core/assets/AssetRef.h>

#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

// Owns every artifact known during one document cook and the invariant that a
// scene-referenced output, its public record, and its staged-vs-authored
// classification agree. It records membership only; it writes no files and
// decides no output policy.
class DocumentArtifactCatalog
{
public:
    // A generated cell mesh: staged under .cooked, referenced by its cell entity
    // (not an extra scene ref, since the entity names it directly).
    void AddMesh(std::string assetPath, std::string relPath)
    {
        Generated_.insert(assetPath);
        Artifacts_.push_back(CookedArtifact{
            std::move(assetPath), std::move(relPath), AssetType::StaticMesh });
    }

    // A distinct authored material the assembled scene references.
    void AddMaterial(const std::string& path)
    {
        if (SeenMaterial_.insert(path).second)
            SceneRefs_.push_back(path);
    }

    // A generated texture the scene references (lightmap atlas, AO plane): staged
    // and added to the scene's extra refs. Returns the recorded artifact.
    [[nodiscard]] CookedArtifact AddSceneTexture(std::string assetPath, std::string relPath)
    {
        Generated_.insert(assetPath);
        SceneRefs_.push_back(assetPath);
        Artifacts_.push_back(CookedArtifact{
            std::move(assetPath), std::move(relPath), AssetType::Texture });
        return Artifacts_.back();
    }

    // A file the zone loads beside its scene: its collision, probes,
    // navigation or acoustics. Staged, and named by the scene through SidecarRef rather than
    // its dependencies. Returns the recorded artifact.
    [[nodiscard]] CookedArtifact AddSidecar(AssetType kind, std::string assetPath, std::string relPath)
    {
        Artifacts_.push_back(CookedArtifact{ std::move(assetPath), std::move(relPath), kind });
        return Artifacts_.back();
    }

    // The cooked scene itself, once it is staged.
    void AddScene(std::string assetPath, std::string relPath)
    {
        Artifacts_.push_back(CookedArtifact{ std::move(assetPath), std::move(relPath), AssetType::Scene });
    }

    // How the scene names its sidecar of `kind`; nothing when this cook
    // publishes none, neither baked nor preserved.
    [[nodiscard]] std::optional<AssetRef> SidecarRef(AssetType kind) const
    {
        const auto found = std::ranges::find(Artifacts_, kind, &CookedArtifact::Type);
        if (found == Artifacts_.end())
            return std::nullopt;
        return AssetRef{ .Type = kind, .Path = found->Path, .Id = AssetIdOfPath(found->Path) };
    }

    // A generated texture the scene references, preserved from a prior cook (a
    // Preserve disposition on a cook that does not rebake lighting): scene
    // referenced and path-located under .cooked like a produced atlas, but its
    // bytes already exist, so the transaction must not re-stage it.
    void AddPreservedTexture(std::string assetPath, std::string relPath)
    {
        Generated_.insert(assetPath);
        SceneRefs_.push_back(assetPath);
        Preserved_.insert(relPath);
        Artifacts_.push_back(CookedArtifact{
            std::move(assetPath), std::move(relPath), AssetType::Texture });
    }

    // Pull a prior artifact forward unchanged (preserved collision or probes on a
    // cook that does not refresh them). Not scene-referenced; its bytes already
    // exist, so the transaction records but does not re-stage it.
    void AddPreserved(const CookedArtifact& artifact)
    {
        Preserved_.insert(artifact.FileRelPath);
        Artifacts_.push_back(artifact);
    }

    // True for an artifact carried forward from a prior cook: its active bytes are
    // reused as-is, so publication content-hashes them in place instead of staging.
    [[nodiscard]] bool IsPreserved(std::string_view fileRelPath) const
    {
        return Preserved_.count(std::string(fileRelPath)) != 0;
    }

    // Restore a cached step's artifacts through the transaction, returning the
    // primary (last) restored artifact. `sceneReferenced` re-enters them into the
    // generated set and scene refs (direct/AO); false leaves them sidecars
    // (probes).
    [[nodiscard]] bool RestoreStep(const CookStepReceipt& receipt,
                                   const std::filesystem::path& assetsRoot,
                                   std::string_view stem,
                                   CookArtifactTransaction& transaction,
                                   bool sceneReferenced,
                                   CookedArtifact& primary,
                                   std::string* error)
    {
        if (!RestoreCookStepArtifacts(receipt, assetsRoot, stem, transaction, Artifacts_,
                                      Generated_, SceneRefs_, sceneReferenced, error))
            return false;
        primary = Artifacts_.back();
        return true;
    }

    [[nodiscard]] bool IsGenerated(std::string_view assetPath) const
    {
        return Generated_.count(std::string(assetPath)) != 0;
    }

    [[nodiscard]] std::vector<CookedArtifact>& Artifacts() { return Artifacts_; }
    [[nodiscard]] const std::vector<CookedArtifact>& Artifacts() const { return Artifacts_; }
    [[nodiscard]] const std::vector<std::string>& SceneRefs() const { return SceneRefs_; }

private:
    std::vector<CookedArtifact> Artifacts_;
    std::unordered_set<std::string> Generated_;
    std::unordered_set<std::string> SeenMaterial_;
    std::unordered_set<std::string> Preserved_;
    std::vector<std::string> SceneRefs_;
};
