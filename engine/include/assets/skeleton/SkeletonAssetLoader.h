#pragma once

#include <anim/SkeletonHandle.h>
#include <assets/skeleton/SkeletonSerializer.h>
#include <core/assets/AssetFormat.h>
#include <core/assets/AssetStager.h>
#include <core/logging/Logger.h>

class LoggingProvider;
class SkeletonCache;

//=============================================================================
// SkeletonAssetLoader (docs/assets/pipeline.md, Decision J)
//
// Staged-load contract for .sskel. Stage: bytes -> SkeletonData (a validated
// parse — pure, no engine state). Commit: register with SkeletonCache.
// Payload type: SkeletonData. Fully CPU-side, no GPU half — the MaterialCache
// pattern for a leaf asset.
//=============================================================================
class SkeletonAssetLoader final : public IAssetStager
{
public:
    static constexpr AssetFormatRange kReads = AssetFormatRange::Only(kSskelFormatVersion);

    SkeletonAssetLoader(LoggingProvider& logging, SkeletonCache* cache);

    [[nodiscard]] AssetStaging LoadStaged(const AssetRecord& record,
                                          const AssetCatalog& catalog) override;

    [[nodiscard]] SkeletonHandle CommitTyped(AssetStaging&& staged);

private:
    Logger& Log;
    SkeletonCache* Cache = nullptr;
};
