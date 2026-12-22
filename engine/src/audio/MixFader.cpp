#include <audio/MixFader.h>

#include <assets/data/DataAssetCache.h>

#include <algorithm>
#include <cmath>

namespace
{
float WeightAfter(const MixState& state, float weight, bool held, double seconds)
{
    const float fadeSeconds = held ? state.FadeInSeconds : state.FadeOutSeconds;
    const float step = fadeSeconds > 0.0f ? static_cast<float>(seconds) / fadeSeconds : 1.0f;
    return std::clamp(held ? weight + step : weight - step, 0.0f, 1.0f);
}

BusChange ChangeAt(const MixChange& change, float weight)
{
    // Pitch is heard in ratios, so the cutoff moves by ratio. In hertz, most of the fade would be inaudible.
    return { .Bus = change.Bus,
             .Gain = std::lerp(1.0f, change.Gain, weight),
             .LowPassHz = kUnfilteredHz * std::pow(change.LowPassHz / kUnfilteredHz, weight) };
}
} // namespace

MixFader::MixFader(AudioService& service, const DataAssetCache& states)
    : Service(service)
    , States(states)
{
}

MixFader::~MixFader()
{
    Service.SetBusChanges({});
}

const MixState* MixFader::SettingsOf(DataAssetHandle state) const
{
    return States.TryGet<MixState>(state, kMixStateType);
}

DataAssetHandle MixFader::Find(std::string_view path) const
{
    const DataAssetHandle state = States.Find(path);
    return SettingsOf(state) != nullptr ? state : DataAssetHandle{};
}

void MixFader::Update(std::span<const DataAssetHandle> held, double wallSeconds)
{
    for (const DataAssetHandle state : held)
        if (std::ranges::find(Fades, state, &Fade::State) == Fades.end() && SettingsOf(state) != nullptr)
            Fades.push_back({ .State = state });

    for (Fade& fade : Fades)
    {
        // Read again, so a change made while the game runs is heard at once.
        if (const MixState* loaded = SettingsOf(fade.State))
            fade.Settings = *loaded;
        const bool isHeld = std::ranges::find(held, fade.State) != held.end();
        fade.Weight = WeightAfter(fade.Settings, fade.Weight, isHeld, wallSeconds);
    }
    std::erase_if(Fades, [](const Fade& fade) { return fade.Weight <= 0.0f; });

    Asked.clear();
    for (const Fade& fade : Fades)
        for (const MixChange& change : fade.Settings.Changes)
            Asked.push_back(ChangeAt(change, fade.Weight));
    Service.SetBusChanges(Asked);
}
