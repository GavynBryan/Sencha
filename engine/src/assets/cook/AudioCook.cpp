#include <assets/cook/AudioCook.h>

#include <core/assets/AssetPath.h>
#include <assets/cook/CookFingerprint.h>
#include <assets/audio_clip/AudioClipSerializer.h>
#include <audio/AudioClip.h>
#include <audio/AudioClipLoader.h>

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
    std::string_view ExtensionOf(std::string_view path)
    {
        const size_t dot = path.rfind('.');
        return dot == std::string_view::npos ? std::string_view{} : path.substr(dot);
    }

    bool Emit(const ImportInput& input, ICookOutputWriter& output, AssetType type, std::string_view fragment,
              std::string_view fileSuffix, std::span<const std::byte> bytes, ImportResult& result)
    {
        CookedArtifact artifact;
        artifact.Path = AssetPathOf(input.SourceRelPath) + std::string(fragment);
        artifact.FileRelPath = ".cooked/" + std::string(input.SourceRelPath) + std::string(fileSuffix);
        artifact.Type = type;
        if (!output.WriteBytes(artifact.FileRelPath, bytes))
        {
            result = ImportResult{ .Error = "audio import: artifact write failed" };
            return false;
        }
        result.Artifacts.push_back(std::move(artifact));
        return true;
    }

    ImportResult ImportWav(const ImportInput& input, ICookOutputWriter& output)
    {
        const std::optional<AudioClip> clip = LoadAudioClipFromWavBytes(input.Bytes);
        if (!clip)
            return ImportResult{ .Error = "audio import: decode failed" };
        std::vector<std::byte> sclipBytes;
        if (!WriteSclipToBytes(*clip, sclipBytes))
            return ImportResult{ .Error = "audio import: sclip serialization failed" };
        ImportResult result;
        (void)Emit(input, output, AssetType::Audio, "", ".sclip", sclipBytes, result);
        return result;
    }

    // Kept as it came, twice over: once to be decoded when it loads, once as it plays.
    ImportResult ImportOgg(const ImportInput& input, ICookOutputWriter& output)
    {
        if (!LoadCompressedClipFromOggBytes(input.Bytes))
            return ImportResult{ .Error = "audio import: decode failed" };
        ImportResult result;
        if (Emit(input, output, AssetType::Audio, "", ".sogg", input.Bytes, result))
            (void)Emit(input, output, AssetType::CompressedAudio, "#compressed", ".compressed.sogg", input.Bytes, result);
        return result;
    }
} // namespace

std::vector<std::string_view> AudioClipImporter::SourceExtensions() const
{
    return { ".wav", ".ogg" };
}

std::uint64_t AudioClipImporter::CookIdentity() const
{
    return CookFingerprint("audio_clip", 2).Value();
}

ImportResult AudioClipImporter::Import(const ImportInput& input, ICookOutputWriter& output)
{
    const std::string_view extension = ExtensionOf(input.SourceRelPath);
    if (extension == ".wav")
        return ImportWav(input, output);
    if (extension == ".ogg")
        return ImportOgg(input, output);
    return ImportResult{ .Error = "audio import: unsupported source extension" };
}
