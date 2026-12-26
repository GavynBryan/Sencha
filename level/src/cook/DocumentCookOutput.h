#pragma once

#include <assets/cook/CookedCache.h>
#include <core/assets/AssetRef.h>

#include <cstddef>
#include <optional>
#include <span>
#include <string_view>

struct CookStepReceipt;
struct DocumentCookContext;

// Where the files of one document's cook go. A cooker hands over what it made; each of
// these puts it in place when the cook commits, and enters it in the catalog. Nothing,
// with the context's result carrying the error, when it could not be written.

// `file` in the folder of this document's own.
[[nodiscard]] std::optional<CookedArtifact> StageArtifact(const DocumentCookContext& ctx, AssetType kind,
                                                          std::string_view file, std::span<const std::byte> bytes);
[[nodiscard]] std::optional<CookedArtifact> StageCookedScene(const DocumentCookContext& ctx,
                                                             std::span<const std::byte> smap);
// What an earlier cook kept of a step (CookStepCache.h), as this cook's own.
[[nodiscard]] std::optional<CookedArtifact> RestoreKeptStep(const DocumentCookContext& ctx, const CookStepReceipt& kept);
