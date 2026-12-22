#pragma once

#include <audio/AudioClip.h>
#include <audio/AudioClipHandle.h>
#include <audio/ClipCache.h>
#include <core/handle/Owned.h>
#include <core/logging/LoggingProvider.h>

using AudioClipCacheHandle = Owned<AudioClipHandle>;

// Recordings held as samples.
class AudioClipCache : public ClipCache<AudioClip, AudioClipHandle, AssetType::Audio>
{
public:
    explicit AudioClipCache(LoggingProvider& logging)
        : ClipCache(logging.GetLogger<AudioClipCache>())
    {
    }
};
