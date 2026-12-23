#include "DocumentAcousticCook.h"

#include "AcousticCookInput.h"
#include "CookArtifactPaths.h"
#include "CookArtifactTransaction.h"
#include "CookStepProgress.h"
#include "DocumentArtifactCatalog.h"
#include "DocumentCookContext.h"
#include "DocumentCookSnapshot.h"

#include <core/assets/AssetPath.h>
#include <core/io/FileBytes.h>
#include <spatial/acoustic/AcousticZoneFile.h>

#include <format>
#include <string>
#include <utility>

namespace
{
struct SummaryCount
{
    const char* Name;
    std::uint32_t AcousticCookSummary::*Value;
};

constexpr SummaryCount kSummaryCounts[] = {
    { "nodes", &AcousticCookSummary::NodeCount },
    { "openings", &AcousticCookSummary::OpeningCount },
    { "cells", &AcousticCookSummary::CellCount },
    { "gaps_left_out", &AcousticCookSummary::GapsLeftOut },
    { "partings_left_out", &AcousticCookSummary::PartingsLeftOut },
};
constexpr const char* kSmallestCell = "smallest_cell";

AcousticCookSummary SummaryIn(const JsonValue& metadata)
{
    AcousticCookSummary summary;
    for (const SummaryCount& count : kSummaryCounts)
        summary.*count.Value = static_cast<std::uint32_t>(metadata.NumberOr(count.Name, 0.0));
    summary.SmallestCell = static_cast<float>(metadata.NumberOr(kSmallestCell, 0.0));
    return summary;
}

AcousticCookSummary SummaryOf(const AcousticBakeResult& baked)
{
    return { .NodeCount = baked.NodeCount,
             .OpeningCount = static_cast<std::uint32_t>(baked.Zone.Openings.size()),
             .CellCount = baked.CellCount,
             .SmallestCell = baked.SmallestCell,
             .GapsLeftOut = baked.GapsLeftOut,
             .PartingsLeftOut = baked.PartingsLeftOut };
}

void Report(const AcousticCookSummary& summary, std::string_view zone, const AcousticBakeParams& asked,
            DocumentCookResult& result)
{
    for (CookDiagnostic& diagnostic : AcousticDiagnostics(zone, summary, asked))
        result.Diagnostics.push_back(std::move(diagnostic));
    result.Acoustics = summary;
}

std::optional<CookedArtifact> StageAcousticFile(const DocumentCookContext& ctx, const AcousticZoneFile& file)
{
    const std::vector<std::byte> bytes = EncodeAcousticZoneFile(file);
    const std::string rel = AcousticsRel(ctx.Stem());
    if (bytes.empty() || !WriteFileBytes(ctx.Transaction.Stage(ctx.AssetsRoot / ".cooked" / rel), bytes))
        return std::nullopt;
    return ctx.Catalog.AddSidecar(AssetType::Acoustics, AssetPathOf(rel), ".cooked/" + rel);
}

bool RestoreAcoustics(const DocumentCookContext& ctx, const CookStepReceipt& reusable, const AcousticBakeParams& asked,
                      std::optional<CookedArtifact>& artifact)
{
    std::string error;
    if (!ctx.Catalog.RestoreStep(reusable, ctx.AssetsRoot, ctx.Stem(), ctx.Transaction, false, artifact.emplace(), &error))
    {
        ctx.Result.Error = "CookDocument: " + error;
        return false;
    }
    ctx.Result.ReusedSteps.emplace_back(CookStepIds::Acoustics);
    ReportReusedAcoustics(reusable, ctx.Stem(), asked, ctx.Result);
    return true;
}

bool BakeAndStageAcoustics(const DocumentCookContext& ctx, const DocumentCookSnapshot& snapshot,
                           std::optional<CookedArtifact>& artifact)
{
    AcousticBakeResult baked = BakeAcoustics(snapshot.Solid, *snapshot.Acoustics);
    if (ctx.Progress.Cancelled(ctx.Result))
        return false;
    Report(SummaryOf(baked), ctx.Stem(), snapshot.Acoustics->Params, ctx.Result);
    if (baked.Status != AcousticBakeStatus::Baked)
    {
        ctx.Result.Error = "CookDocument: " + ctx.Result.Diagnostics.back().Message;
        return false;
    }
    if (baked.Zone.Nodes.empty())
        return true;
    artifact = StageAcousticFile(ctx, { .Zone = std::move(baked.Zone), .SurfaceNames = snapshot.Solid.Surfaces });
    if (!artifact)
        ctx.Result.Error = "CookDocument: could not write acoustics '" + AcousticsRel(ctx.Stem()) + "'";
    return artifact.has_value();
}
} // namespace

bool CookDocumentAcoustics(const DocumentCookContext& ctx, const DocumentCookSnapshot& snapshot,
                           const std::optional<CookStepReceipt>& reusable, std::optional<CookedArtifact>& artifact)
{
    ctx.Progress.Begin(CookStepIds::Acoustics);
    if (ctx.Progress.Cancelled(ctx.Result))
        return false;
    if (snapshot.Acoustics.has_value())
    {
        const bool made = reusable
            ? RestoreAcoustics(ctx, *reusable, snapshot.Acoustics->Params, artifact)
            : BakeAndStageAcoustics(ctx, snapshot, artifact);
        if (!made)
            return false;
    }
    ctx.Progress.Complete();
    return true;
}

std::vector<CookDiagnostic> AcousticDiagnostics(std::string_view zone, const AcousticCookSummary& summary,
                                                const AcousticBakeParams& asked)
{
    std::vector<CookDiagnostic> diagnostics;
    const auto add = [&](CookDiagnosticSeverity severity, const char* rule, std::string message) {
        diagnostics.push_back(CookDiagnostic{ .Severity = severity,
                                              .Source = CookDiagnosticSource::Document,
                                              .Rule = rule,
                                              .Message = std::move(message) });
    };
    if (summary.SmallestCell > asked.SmallestCell)
        add(CookDiagnosticSeverity::Warning, "acoustics.cells.coarse",
            std::format("'{}' has too much in it for acoustic cells {} m across, so they are {} m; sound may miss a "
                        "doorway narrower than that",
                        zone, asked.SmallestCell, summary.SmallestCell));
    if (summary.GapsLeftOut > 0)
        add(CookDiagnosticSeverity::Warning, "acoustics.gaps.left_out",
            std::format("'{}' has {} gaps between rooms too narrow to measure; sound does not go through them", zone,
                        summary.GapsLeftOut));
    if (summary.PartingsLeftOut > 0)
        add(CookDiagnosticSeverity::Warning, "acoustics.partings.left_out",
            std::format("'{}' has no room in its acoustics for its {} doors, so one part way along a passage muffles "
                        "nothing: divide it into more zones",
                        zone, summary.PartingsLeftOut));
    if (summary.NodeCount > asked.MaxNodes)
        add(CookDiagnosticSeverity::Error, "acoustics.nodes.too_many",
            std::format("the acoustics of '{}' need {} nodes, and a zone can have {}: divide it into more zones", zone,
                        summary.NodeCount, asked.MaxNodes));
    return diagnostics;
}

void ReportReusedAcoustics(const CookStepReceipt& receipt, std::string_view zone, const AcousticBakeParams& asked,
                           DocumentCookResult& result)
{
    Report(SummaryIn(receipt.Metadata), zone, asked, result);
}

JsonValue AcousticReceiptMetadata(const DocumentCookResult& result)
{
    const AcousticCookSummary summary = result.Acoustics.value_or(AcousticCookSummary{});
    JsonValue::Object metadata;
    for (const SummaryCount& count : kSummaryCounts)
        metadata.emplace_back(count.Name, JsonValue(static_cast<double>(summary.*count.Value)));
    metadata.emplace_back(kSmallestCell, JsonValue(static_cast<double>(summary.SmallestCell)));
    return JsonValue(std::move(metadata));
}
