#include "DocumentPublicationPlan.h"

#include "CookArtifactPaths.h"
#include "CookGraph.h"
#include "DocumentArtifactCatalog.h"
#include "DocumentLightmapBake.h"

#include <assets/probes/ProbeVolumeFormat.h>
#include <core/io/FileBytes.h>
#include <navigation/NavigationFile.h>

#include <cstddef>
#include <span>
#include <string_view>
#include <system_error>
#include <utility>

namespace
{
    bool Withdraws(const DocumentCookRequest& request, std::string_view family, CookStepOutcome outcome)
    {
        return outcome == CookStepOutcome::MadeNothing
            || request.Disposition(family) == CookOutputDisposition::Withdraw;
    }

    FamilyPublication ResolveFamily(const DocumentCookRequest& request,
                                    std::string_view family, CookStepOutcome outcome,
                                    const CookedArtifact* prior)
    {
        if (outcome == CookStepOutcome::Made)
            return FamilyPublication::Produced;
        if (Withdraws(request, family, outcome))
            return FamilyPublication::Absent;
        return prior != nullptr ? FamilyPublication::Preserved : FamilyPublication::Absent;
    }

    template<typename TFile>
    using DecodeFile = bool (*)(std::span<const std::byte>, TFile&, std::string*);

    // Nothing when `artifact` decodes, else the warning that it is dropped.
    template<typename TFile>
    std::optional<CookDiagnostic> DescribeUnreadable(const std::filesystem::path& assetsRoot,
                                                     const CookedArtifact& artifact, DecodeFile<TFile> decode)
    {
        std::vector<std::byte> bytes;
        TFile file;
        std::string reason = "it cannot be read";
        if (ReadFileBytes(assetsRoot / artifact.FileRelPath, bytes) && decode(bytes, file, &reason))
            return std::nullopt;
        return CookDiagnostic{
            .Severity = CookDiagnosticSeverity::Warning,
            .Source = CookDiagnosticSource::Document,
            .Rule = "publication.preserved_unreadable",
            .Message = "'" + artifact.FileRelPath + "' from an earlier cook was dropped: " + reason,
        };
    }
}

bool DocumentPublicationPlan::ValidatePreservedLighting(
    const std::filesystem::path& assetsRoot, std::string* error) const
{
    const auto check = [&](const std::optional<CookedArtifact>& artifact) -> bool
    {
        if (!artifact.has_value())
            return true;
        std::error_code ec;
        if (std::filesystem::exists(assetsRoot / artifact->FileRelPath, ec))
            return true;
        if (error != nullptr)
            *error = "preserved cook artifact is missing '" + artifact->FileRelPath + "'";
        return false;
    };
    return check(PreservedDirect) && check(PreservedAo);
}

void DocumentPublicationPlan::WithdrawUnreadable(const std::filesystem::path& assetsRoot,
                                                 std::vector<CookDiagnostic>& diagnostics)
{
    if (PreservedProbe)
        if (std::optional<CookDiagnostic> dropped =
                DescribeUnreadable<ProbeVolumeFile>(assetsRoot, *PreservedProbe, DecodeProbeVolumeFile))
        {
            diagnostics.push_back(std::move(*dropped));
            IrradianceProbes = FamilyPublication::Absent;
            PreservedProbe.reset();
            WithdrawProbe = true;
        }
    if (PreservedNavigation)
        if (std::optional<CookDiagnostic> dropped =
                DescribeUnreadable<NavigationFile>(assetsRoot, *PreservedNavigation, DecodeNavigationFile))
        {
            diagnostics.push_back(std::move(*dropped));
            Navigation = FamilyPublication::Absent;
            PreservedNavigation.reset();
            WithdrawNavigation = true;
        }
}

DocumentPublicationPlan ResolveDocumentPublicationPlan(
    const DocumentCookRequest& request, bool directProduced, bool aoProduced,
    bool probesProduced, CookStepOutcome collision, CookStepOutcome navigation,
    const CookedSourceEntry* priorEntry)
{
    const CookedArtifact* priorDirect = nullptr;
    const CookedArtifact* priorAo = nullptr;
    const CookedArtifact* priorProbe = nullptr;
    const CookedArtifact* priorNavigation = nullptr;
    const CookedArtifact* priorCollision = nullptr;
    if (priorEntry != nullptr)
        for (const CookedArtifact& artifact : priorEntry->Artifacts)
        {
            if (artifact.Type == AssetType::Texture)
            {
                if (PathHasArtifactFile(artifact.Path, kLightmapAtlasFile))
                    priorDirect = &artifact;
                else if (PathHasArtifactFile(artifact.Path, kAoAtlasFile))
                    priorAo = &artifact;
            }
            else if (artifact.Type == AssetType::ProbeVolume)
                priorProbe = &artifact;
            else if (artifact.Type == AssetType::Navigation)
                priorNavigation = &artifact;
            else if (artifact.Type == AssetType::Collision)
                priorCollision = &artifact;
        }

    DocumentPublicationPlan plan;
    plan.DirectLightmap = ResolveFamily(request, CookOutputFamilies::DirectLightmap,
                                        OutcomeOf(directProduced), priorDirect);
    plan.IrradianceProbes = ResolveFamily(request, CookOutputFamilies::IrradianceProbes,
                                          OutcomeOf(probesProduced), priorProbe);
    plan.Navigation = ResolveFamily(request, CookOutputFamilies::Navigation,
                                    navigation, priorNavigation);
    plan.Collision = ResolveFamily(request, CookOutputFamilies::Collision,
                                   collision, priorCollision);

    // AO shares the ZoneLightmap entity with direct, so it produces or preserves
    // only alongside direct. A direct-only cook (AO disabled) leaves AO absent,
    // matching the atlas it emits.
    if (plan.DirectLightmap == FamilyPublication::Produced)
        plan.AmbientOcclusion = aoProduced
            ? FamilyPublication::Produced : FamilyPublication::Absent;
    else if (plan.DirectLightmap == FamilyPublication::Preserved && priorAo != nullptr
             && request.Disposition(CookOutputFamilies::AmbientOcclusion)
                != CookOutputDisposition::Withdraw)
        plan.AmbientOcclusion = FamilyPublication::Preserved;
    else
        plan.AmbientOcclusion = FamilyPublication::Absent;

    // Withdrawal is a profile disposition, resolved here so the publisher reads
    // one value instead of re-querying the profile per family.
    plan.WithdrawDirect = request.Disposition(CookOutputFamilies::DirectLightmap)
        == CookOutputDisposition::Withdraw;
    plan.WithdrawAo = request.Disposition(CookOutputFamilies::AmbientOcclusion)
        == CookOutputDisposition::Withdraw;
    plan.WithdrawProbe = request.Disposition(CookOutputFamilies::IrradianceProbes)
        == CookOutputDisposition::Withdraw;
    plan.WithdrawNavigation = Withdraws(request, CookOutputFamilies::Navigation, navigation);
    plan.WithdrawCollision = Withdraws(request, CookOutputFamilies::Collision, collision);

    if (plan.DirectLightmap == FamilyPublication::Preserved)
        plan.PreservedDirect = *priorDirect;
    if (plan.AmbientOcclusion == FamilyPublication::Preserved)
        plan.PreservedAo = *priorAo;
    if (plan.IrradianceProbes == FamilyPublication::Preserved)
        plan.PreservedProbe = *priorProbe;
    if (plan.Navigation == FamilyPublication::Preserved)
        plan.PreservedNavigation = *priorNavigation;
    if (plan.Collision == FamilyPublication::Preserved)
        plan.PreservedCollision = *priorCollision;

    return plan;
}

void ApplyPreservedPublication(const DocumentPublicationPlan& plan,
                               DocumentArtifactCatalog& catalog,
                               JsonValue::Array& cellEntities)
{
    if (plan.DirectLightmap == FamilyPublication::Preserved)
    {
        const std::optional<std::string> aoPath =
            plan.AmbientOcclusion == FamilyPublication::Preserved ? std::optional(plan.PreservedAo->Path) : std::nullopt;
        catalog.AddPreservedTexture(plan.PreservedDirect->Path,
                                    plan.PreservedDirect->FileRelPath);
        if (aoPath)
            catalog.AddPreservedTexture(*aoPath, plan.PreservedAo->FileRelPath);
        cellEntities.push_back(BuildZoneLightmapEntity(plan.PreservedDirect->Path, aoPath));
    }

    if (plan.IrradianceProbes == FamilyPublication::Preserved)
        catalog.AddPreserved(*plan.PreservedProbe);
    if (plan.Navigation == FamilyPublication::Preserved)
        catalog.AddPreserved(*plan.PreservedNavigation);
    if (plan.Collision == FamilyPublication::Preserved)
        catalog.AddPreserved(*plan.PreservedCollision);
}
