#pragma once

#include "CookReceipt.h"
#include "DocumentCook.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

class CookArtifactTransaction;

// What the last cook of the source for this target published.
[[nodiscard]] std::filesystem::path DocumentCookReceiptPath(
    const std::filesystem::path& assetsRoot, std::string_view sourceRel, std::string_view target);
[[nodiscard]] bool CookedSourceArtifactsMatch(
    const std::filesystem::path& assetsRoot, const CookedSourceEntry& entry);

// What a step made of a source is kept by the fingerprint of what the step read,
// whichever target it was made for. Nothing when it was not kept, or its files
// are gone or altered.
[[nodiscard]] std::optional<CookStepReceipt> FindReusableCookStep(
    const std::filesystem::path& assetsRoot,
    std::string_view sourceRel,
    std::string_view stepId,
    std::uint64_t fingerprint);
// Keeps `step`, whose artifacts are staged where this cook publishes them.
[[nodiscard]] bool KeepCookStep(
    CookStepReceipt step,
    const std::filesystem::path& assetsRoot,
    std::string_view sourceRel,
    CookArtifactTransaction& transaction,
    std::string* error = nullptr);
// Stages what was kept as this cook's own, under its `stem`.
[[nodiscard]] bool RestoreCookStepArtifacts(
    const CookStepReceipt& receipt,
    const std::filesystem::path& assetsRoot,
    std::string_view stem,
    CookArtifactTransaction& transaction,
    std::vector<CookedArtifact>& publicArtifacts,
    std::unordered_set<std::string>& generatedPaths,
    std::vector<std::string>& materialRefs,
    bool sceneReference,
    std::string* error = nullptr);

void RestoreDocumentCookResultMetadata(
    const JsonValue& metadata, DocumentCookResult& result);
[[nodiscard]] JsonValue DocumentCookResultMetadata(
    const DocumentCookResult& result);
