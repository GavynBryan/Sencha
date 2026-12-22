#pragma once

#include <audio/CompressedClipCache.h>
#include <core/assets/AssetStager.h>
#include <core/logging/Logger.h>

class LoggingProvider;

// Loads recordings that stay compressed. Payload type: CompressedClip.
class CompressedClipAssetLoader final : public IAssetStager
{
public:
    CompressedClipAssetLoader(LoggingProvider& logging, CompressedClipCache* cache);

    [[nodiscard]] AssetStaging LoadStaged(const AssetRecord& record, const AssetCatalog& catalog) override;
    // Main thread. One reference, the caller's.
    [[nodiscard]] CompressedClipHandle CommitTyped(AssetStaging&& staged);

private:
    Logger& Log;
    CompressedClipCache* Cache = nullptr;
};
