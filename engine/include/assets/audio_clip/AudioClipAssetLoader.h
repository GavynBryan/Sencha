#pragma once

#include <assets/audio_clip/AudioClipFormat.h>
#include <audio/AudioClipCache.h>
#include <core/assets/AssetFormat.h>
#include <core/assets/AssetStager.h>
#include <core/logging/Logger.h>

class LoggingProvider;

//=============================================================================
// AudioClipAssetLoader
//
// Staged-load contract for audio clips (docs/assets/pipeline.md, Decisions
// C and F). Stage: bytes -> AudioClip — a validated copy for cooked .sclip,
// a decode for OGG and for loose WAV bytes. Commit: register with AudioClipCache. Payload type:
// AudioClip.
//
// The whole round trip is CPU-side — the first loader with no GPU half,
// which is what makes it the cheap proof that adding a type is bounded
// (Decision F).
//=============================================================================
class AudioClipAssetLoader final : public IAssetStager
{
public:
    static constexpr AssetFormatRange kReads = AssetFormatRange::Only(kSclipVersion);

    AudioClipAssetLoader(LoggingProvider& logging, AudioClipCache* cache);

    [[nodiscard]] AssetStaging LoadStaged(const AssetRecord& record,
                                          const AssetCatalog& catalog) override;

    // Owner-thread commit returning the typed handle (refcount 1, owned by
    // the caller). The virtual Commit wraps this for heterogeneous drivers.
    [[nodiscard]] AudioClipHandle CommitTyped(AssetStaging&& staged);

private:
    Logger& Log;
    AudioClipCache* Cache = nullptr;
};
