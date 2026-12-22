#include <assets/audio_clip/CompressedClipAssetLoader.h>

#include <audio/AudioClipLoader.h>
#include <core/logging/LoggingProvider.h>

#include <any>
#include <format>
#include <optional>
#include <utility>
#include <vector>

CompressedClipAssetLoader::CompressedClipAssetLoader(LoggingProvider& logging, CompressedClipCache* cache)
    : Log(logging.GetLogger<CompressedClipAssetLoader>())
    , Cache(cache)
{
}

AssetStaging CompressedClipAssetLoader::LoadStaged(const AssetRecord& record, const AssetCatalog&)
{
    AssetStaging staging;
    staging.Record = record;
    std::vector<std::byte> bytes;
    if (!ReadAssetBytes(record, bytes))
    {
        staging.Error = std::format("could not read '{}'", record.Path);
        return staging;
    }
    std::optional<CompressedClip> clip = LoadCompressedClipFromOggBytes(bytes);
    if (!clip)
    {
        staging.Error = std::format("'{}' is not Ogg Vorbis", record.Path);
        return staging;
    }
    staging.Payload = std::move(*clip);
    return staging;
}

CompressedClipHandle CompressedClipAssetLoader::CommitTyped(AssetStaging&& staged)
{
    CompressedClip* clip = std::any_cast<CompressedClip>(&staged.Payload);
    if (!staged.IsValid() || clip == nullptr || Cache == nullptr)
    {
        Log.Error("cannot commit '{}': {}", staged.Record.Path,
                  staged.Error.empty() ? "it is not a compressed clip, or nothing holds them" : staged.Error);
        return {};
    }
    return Cache->Register(staged.Record.Path, std::move(*clip));
}
