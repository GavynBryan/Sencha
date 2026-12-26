#include "WorldViewSettings.h"

#include <algorithm>
#include <array>
#include <string>
#include <string_view>

namespace
{
struct SavedSwitch
{
    std::string_view Key;
    bool WorldViewSettings::*On;
};

constexpr std::array kSavedSwitches{
    SavedSwitch{ "show_zone_bounds", &WorldViewSettings::ShowZoneBounds },
    SavedSwitch{ "show_zone_graph", &WorldViewSettings::ShowZoneGraph },
    SavedSwitch{ "show_acoustics", &WorldViewSettings::ShowAcoustics },
    SavedSwitch{ "show_cutters", &WorldViewSettings::ShowCutters },
    SavedSwitch{ "streaming_preview", &WorldViewSettings::StreamingPreview },
};
constexpr std::string_view kPreviewHopCount = "preview_hop_count";
} // namespace

WorldPartitionStreamingConfig
ResolvePreviewStreamingConfig(const WorldPartitionManifest& manifest, ZoneId focus,
                              const WorldViewSettings& view)
{
    WorldPartitionStreamingConfig config =
        ResolveGraphStreamingConfig(manifest, focus, WorldPartitionStreamingConfig{});
    if (view.PreviewHopCount)
        config.HopCount = *view.PreviewHopCount;
    if (view.PreviewRadius)
        config.Radius = static_cast<double>(*view.PreviewRadius);
    if (view.PreviewResidentCap)
        config.ResidentZoneCap = *view.PreviewResidentCap;
    return config;
}

void WriteWorldViewSettings(const WorldViewSettings& view, JsonValue::Object& state)
{
    for (const SavedSwitch& saved : kSavedSwitches)
        state.emplace_back(std::string(saved.Key), JsonValue{ view.*saved.On });
    if (view.PreviewHopCount)
        state.emplace_back(std::string(kPreviewHopCount), JsonValue{ *view.PreviewHopCount });
}

void ReadWorldViewSettings(const JsonValue& state, WorldViewSettings& view)
{
    for (const SavedSwitch& saved : kSavedSwitches)
        if (const JsonValue* on = state.Find(saved.Key); on != nullptr && on->IsBool())
            view.*saved.On = on->AsBool();
    if (const JsonValue* hops = state.Find(kPreviewHopCount); hops != nullptr && hops->IsNumber())
        view.PreviewHopCount = std::max(0, static_cast<int>(hops->AsNumber()));
}
