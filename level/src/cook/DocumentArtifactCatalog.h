#pragma once

#include <assets/cook/CookedCache.h>
#include <core/assets/AssetId.h>
#include <core/assets/AssetRef.h>

#include <algorithm>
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
    // What this cook made. The scene names its textures among its dependencies and a mesh by the
    // entity that draws it; it names the files beside it through SidecarRef.
    void Add(CookedArtifact artifact)
    {
        if (artifact.Type == AssetType::StaticMesh || artifact.Type == AssetType::Texture)
            Generated_.insert(artifact.Path);
        if (artifact.Type == AssetType::Texture)
            SceneRefs_.push_back(artifact.Path);
        Artifacts_.push_back(std::move(artifact));
    }

    // What an earlier cook made and this one keeps where it is: its bytes are not staged again.
    void AddPreserved(const CookedArtifact& artifact)
    {
        Preserved_.insert(artifact.FileRelPath);
        Add(artifact);
    }

    // A distinct authored material the assembled scene references.
    void AddMaterial(const std::string& path)
    {
        if (SeenMaterial_.insert(path).second)
            SceneRefs_.push_back(path);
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

    // True for an artifact carried forward from a prior cook: its active bytes are
    // reused as-is, so publication content-hashes them in place instead of staging.
    [[nodiscard]] bool IsPreserved(std::string_view fileRelPath) const
    {
        return Preserved_.count(std::string(fileRelPath)) != 0;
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
