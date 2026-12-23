#pragma once

#include "CookReceipt.h"
#include "DocumentCook.h"

#include <assets/cook/AcousticBake.h>
#include <assets/cook/CookedCache.h>

#include <optional>
#include <string_view>
#include <vector>

struct DocumentCookContext;
struct DocumentCookSnapshot;

// Writes the zone's acoustics beside its scene, or restores `reusable`. Leaves `artifact` empty
// when the zone has no air to describe. False with the result's error or cancellation set.
[[nodiscard]] bool CookDocumentAcoustics(const DocumentCookContext& ctx, const DocumentCookSnapshot& snapshot,
                                         const std::optional<CookStepReceipt>& reusable, std::optional<CookedArtifact>& artifact);

// An error for a bake that failed, and a warning for each way one fell short of what was asked.
[[nodiscard]] std::vector<CookDiagnostic> AcousticDiagnostics(std::string_view zone, const AcousticCookSummary& summary,
                                                              const AcousticBakeParams& asked);

// Reports acoustics an earlier cook baked as this cook's.
void ReportReusedAcoustics(const CookStepReceipt& receipt, std::string_view zone, const AcousticBakeParams& asked,
                           DocumentCookResult& result);

// What the step's receipt carries, for ReportReusedAcoustics.
[[nodiscard]] JsonValue AcousticReceiptMetadata(const DocumentCookResult& result);
