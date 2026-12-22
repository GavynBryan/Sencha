#pragma once

#include <assets/cook/AssetImporter.h>

//=============================================================================
// Audio cook (docs/assets/pipeline.md, Decisions B, F). Dev-only — compiled
// under SENCHA_ENABLE_COOK, never shipped.
//
// A WAV cooks to samples, in a .sclip container. An OGG stays as it is, about a
// tenth of the size, and cooks to two assets: "asset://.../theme.ogg", which is
// decoded when it loads, and "asset://.../theme.ogg#compressed", which music
// decodes as it plays (docs/audio/music.md). No resampling: the mixer converts a
// recording as it plays.
//=============================================================================

//=============================================================================
// AudioClipImporter
//
// The first asset keeps the source's virtual path, so authored references never
// churn when the cooked format evolves.
//=============================================================================
class AudioClipImporter final : public IAssetImporter
{
public:
    [[nodiscard]] std::vector<std::string_view> SourceExtensions() const override;
    [[nodiscard]] ImportResult Import(const ImportInput& input,
                                      ICookOutputWriter& output) override;
    [[nodiscard]] std::uint64_t CookIdentity() const override;
};
