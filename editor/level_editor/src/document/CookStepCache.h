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
// How many bakes of one step are kept for a source: what it is baked as now, by
// itself and in a world, and two it went from. One past it is baked again when
// it is needed.
inline constexpr std::size_t kMaxKeptBakes = 4;
// Marks the bake a cook just used as the one used last. Not for a cook that
// changed nothing: what it kept is as it was.
void MarkKeptStepUsed(const std::filesystem::path& assetsRoot, std::string_view sourceRel, std::string_view stepId,
                      std::uint64_t fingerprint);
// Deletes all but the kMaxKeptBakes last used of each step in `stateFolder` and
// every one this build cannot use, and says how many files that was. One it
// cannot delete waits for the next time.
std::size_t DeleteSurplusKeptSteps(const std::filesystem::path& stateFolder);
// Holds a folder for each source, of everything the cook keeps for itself about it.
inline constexpr std::string_view kCookStateRoot = ".cooked/.cook-state";
[[nodiscard]] std::filesystem::path CookStateFolder(const std::filesystem::path& assetsRoot,
                                                    std::string_view sourceRel);
// The folder's name is a hash, so it holds its source's name as well.
[[nodiscard]] bool NameCookState(const std::filesystem::path& assetsRoot, std::string_view sourceRel,
                                 CookArtifactTransaction& transaction);
[[nodiscard]] std::optional<std::string> SourceOfCookState(const std::filesystem::path& stateFolder);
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
