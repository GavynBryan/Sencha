#include "DocumentPublicationPlan.h"

#include "CookArtifactPaths.h"
#include "CookGraph.h"
#include "DocumentArtifactCatalog.h"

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
    FamilyPublication ResolveFamily(const DocumentCookRequest& request,
                                    std::string_view family, bool produced,
                                    const CookedArtifact* prior)
    {
        if (produced)
            return FamilyPublication::Produced;
        if (request.Disposition(family) == CookOutputDisposition::Withdraw)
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

bool DocumentPublicationPlan::ValidatePreserved(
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
    if (!check(PreservedDirect) || !check(PreservedAo) || !check(PreservedProbe)
        || !check(PreservedNavigation) || !check(PreservedCollision))
        return false;
    return true;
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
            WithdrawPriorNavigation();
        }
}

void DocumentPublicationPlan::WithdrawPriorNavigation()
{
    Navigation = FamilyPublication::Absent;
    PreservedNavigation.reset();
    WithdrawNavigation = true;
}

DocumentPublicationPlan ResolveDocumentPublicationPlan(
    const DocumentCookRequest& request, bool directProduced, bool aoProduced,
    bool probesProduced, bool collisionProduced, bool navigationProduced,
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
                                        directProduced, priorDirect);
    plan.IrradianceProbes = ResolveFamily(request, CookOutputFamilies::IrradianceProbes,
                                          probesProduced, priorProbe);
    plan.Navigation = ResolveFamily(request, CookOutputFamilies::Navigation,
                                    navigationProduced, priorNavigation);
    plan.Collision = ResolveFamily(request, CookOutputFamilies::Collision,
                                   collisionProduced, priorCollision);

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
    plan.WithdrawNavigation = request.Disposition(CookOutputFamilies::Navigation)
        == CookOutputDisposition::Withdraw;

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
        JsonValue::Object lightmapFields{
            { "texture", JsonValue(plan.PreservedDirect->Path) },
        };
        catalog.AddPreservedTexture(plan.PreservedDirect->Path,
                                    plan.PreservedDirect->FileRelPath);
        if (plan.AmbientOcclusion == FamilyPublication::Preserved)
        {
            lightmapFields.push_back({ "ao", JsonValue(plan.PreservedAo->Path) });
            catalog.AddPreservedTexture(plan.PreservedAo->Path,
                                        plan.PreservedAo->FileRelPath);
        }
        cellEntities.push_back(JsonValue(JsonValue::Object{
            { "components", JsonValue(JsonValue::Object{
                { "ZoneLightmap", JsonValue(std::move(lightmapFields)) },
            }) },
        }));
    }

    if (plan.IrradianceProbes == FamilyPublication::Preserved)
        catalog.AddPreserved(*plan.PreservedProbe);
    if (plan.Navigation == FamilyPublication::Preserved)
        catalog.AddPreserved(*plan.PreservedNavigation);
    if (plan.Collision == FamilyPublication::Preserved)
        catalog.AddPreserved(*plan.PreservedCollision);
}
