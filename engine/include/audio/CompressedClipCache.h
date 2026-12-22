#pragma once

#include <audio/ClipCache.h>
#include <audio/CompressedClip.h>
#include <core/logging/LoggingProvider.h>

// Recordings held compressed.
class CompressedClipCache : public ClipCache<CompressedClip, CompressedClipHandle, AssetType::CompressedAudio>
{
public:
    explicit CompressedClipCache(LoggingProvider& logging)
        : ClipCache(logging.GetLogger<CompressedClipCache>())
    {
    }
};
