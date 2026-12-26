#include "DocumentProbeBake.h"

#include "CookArtifactPaths.h"
#include "CookProfile.h"
#include "CookStepProgress.h"
#include "DocumentCookContext.h"
#include "DocumentCookOutput.h"
#include "DocumentCookReuse.h"

#include <assets/cook/ProbeBake.h>
#include <assets/probes/ProbeVolumeFormat.h>
#include <math/geometry/3d/EvenDirections.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

bool BakeDocumentProbes(const DocumentCookContext& ctx,
                        const DocumentCookSnapshot& snapshot,
                        const TriangleBvh& occlusionBvh,
                        std::span<const LinkedBakeDomain> linkedDomains,
                        const DocumentCookReuse& reuse,
                        std::optional<CookedArtifact>& probeArtifact)
{
    CookStepProgress& progress = ctx.Progress;
    DocumentCookResult& result = ctx.Result;
    const LightingCookParams& params = snapshot.Lighting;
    progress.Begin(CookStepIds::IrradianceProbes);
    result.ProbeVolumeCount = snapshot.ProbeVolumes.size();
    for (const ProbeVolumeInput& volume : snapshot.ProbeVolumes)
        result.ProbeCount += volume.Grid.PointCount();
    if (reuse.Probes)
    {
        probeArtifact = RestoreKeptStep(ctx, *reuse.Probes);
        if (!probeArtifact)
            return false;
        result.ReusedSteps.push_back(std::string(CookStepIds::IrradianceProbes));
        progress.Complete();
        return true;
    }

    ProbeBakeParams probeParams = params.Probe;
    probeParams.Shading = params.Shading;
    const std::vector<Vec3d> rayTable = EvenDirections(params.ProbeRayCount);

    ProbeVolumeFile probeFile;
    for (std::size_t i = 0; i < snapshot.ProbeVolumes.size(); ++i)
    {
        if (progress.Cancelled(result))
            return false;
        const ProbeVolumeInput& input = snapshot.ProbeVolumes[i];
        const ProbeVolumeBakeResult baked = BakeProbeVolume(
            input.Grid, occlusionBvh, snapshot.BounceLights, rayTable, probeParams,
            nullptr, linkedDomains);
        result.LinkedProbes += baked.Linked;

        ProbeVolumeRecord record;
        record.Grid = input.Grid;
        record.Priority = input.Priority;
        record.StableIndex = static_cast<std::uint32_t>(i);
        record.ShHalf = PackProbeShHalf(baked.Sh);
        record.ValidityBits = PackValidityBits(baked.Valid);
        probeFile.Volumes.push_back(std::move(record));
    }

    probeArtifact = StageArtifact(ctx, AssetType::ProbeVolume, kProbeVolumeFile, EncodeProbeVolumeFile(probeFile));
    if (!probeArtifact)
        return false;
    progress.Complete();
    return true;
}
