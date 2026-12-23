#include "DocumentPublicationPlan.h"

#include "CookArtifactPaths.h"
#include "CookGraph.h"
#include "DocumentArtifactCatalog.h"
#include "DocumentLightmapBake.h"

#include <assets/probes/ProbeVolumeFormat.h>
#include <core/io/FileBytes.h>
#include <navigation/NavigationFile.h>
#include <spatial/acoustic/AcousticZoneFile.h>

#include <algorithm>
#include <cstddef>
#include <span>
#include <string_view>
#include <system_error>
#include <utility>

namespace
{
    const CookedArtifact* FindPrior(const CookedSourceEntry* entry, AssetType type, std::string_view file)
    {
        if (entry == nullptr)
            return nullptr;
        const auto prior = std::ranges::find_if(entry->Artifacts, [&](const CookedArtifact& artifact) {
            return artifact.Type == type && PathHasArtifactFile(artifact.Path, file);
        });
        return prior != entry->Artifacts.end() ? &*prior : nullptr;
    }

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

    template<typename TFile>
    void WithdrawIfUnreadable(const std::filesystem::path& assetsRoot, DecodeFile<TFile> decode,
                              std::optional<CookedArtifact>& preserved, FamilyPublication& family, bool& withdraw,
                              std::vector<CookDiagnostic>& diagnostics)
    {
        if (!preserved)
            return;
        std::optional<CookDiagnostic> dropped = DescribeUnreadable<TFile>(assetsRoot, *preserved, decode);
        if (!dropped)
            return;
        diagnostics.push_back(std::move(*dropped));
        family = FamilyPublication::Absent;
        preserved.reset();
        withdraw = true;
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
    WithdrawIfUnreadable<ProbeVolumeFile>(assetsRoot, DecodeProbeVolumeFile, PreservedProbe, IrradianceProbes,
                                          WithdrawProbe, diagnostics);
    WithdrawIfUnreadable<NavigationFile>(assetsRoot, DecodeNavigationFile, PreservedNavigation, Navigation,
                                         WithdrawNavigation, diagnostics);
    WithdrawIfUnreadable<AcousticZoneFile>(assetsRoot, DecodeAcousticZoneFile, PreservedAcoustics, Acoustics,
                                           WithdrawAcoustics, diagnostics);
}

DocumentPublicationPlan ResolveDocumentPublicationPlan(
    const DocumentCookRequest& request, bool directProduced, bool aoProduced,
    bool probesProduced, CookStepOutcome collision, CookStepOutcome navigation,
    CookStepOutcome acoustics, const CookedSourceEntry* priorEntry)
{
    const CookedArtifact* priorDirect = FindPrior(priorEntry, AssetType::Texture, kLightmapAtlasFile);
    const CookedArtifact* priorAo = FindPrior(priorEntry, AssetType::Texture, kAoAtlasFile);
    const CookedArtifact* priorProbe = FindPrior(priorEntry, AssetType::ProbeVolume, kProbeVolumeFile);
    const CookedArtifact* priorNavigation = FindPrior(priorEntry, AssetType::Navigation, kNavigationFile);
    const CookedArtifact* priorAcoustics = FindPrior(priorEntry, AssetType::Acoustics, kAcousticsFile);
    const CookedArtifact* priorCollision = FindPrior(priorEntry, AssetType::Collision, kCollisionFile);

    DocumentPublicationPlan plan;
    plan.DirectLightmap = ResolveFamily(request, CookOutputFamilies::DirectLightmap,
                                        OutcomeOf(directProduced), priorDirect);
    plan.IrradianceProbes = ResolveFamily(request, CookOutputFamilies::IrradianceProbes,
                                          OutcomeOf(probesProduced), priorProbe);
    plan.Navigation = ResolveFamily(request, CookOutputFamilies::Navigation,
                                    navigation, priorNavigation);
    plan.Acoustics = ResolveFamily(request, CookOutputFamilies::Acoustics,
                                   acoustics, priorAcoustics);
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
    plan.WithdrawAcoustics = Withdraws(request, CookOutputFamilies::Acoustics, acoustics);
    plan.WithdrawCollision = Withdraws(request, CookOutputFamilies::Collision, collision);

    if (plan.DirectLightmap == FamilyPublication::Preserved)
        plan.PreservedDirect = *priorDirect;
    if (plan.AmbientOcclusion == FamilyPublication::Preserved)
        plan.PreservedAo = *priorAo;
    if (plan.IrradianceProbes == FamilyPublication::Preserved)
        plan.PreservedProbe = *priorProbe;
    if (plan.Navigation == FamilyPublication::Preserved)
        plan.PreservedNavigation = *priorNavigation;
    if (plan.Acoustics == FamilyPublication::Preserved)
        plan.PreservedAcoustics = *priorAcoustics;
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
    if (plan.Acoustics == FamilyPublication::Preserved)
        catalog.AddPreserved(*plan.PreservedAcoustics);
    if (plan.Collision == FamilyPublication::Preserved)
        catalog.AddPreserved(*plan.PreservedCollision);
}
