#include <audio/MixFader.h>

#include "ShareOfFade.h"

#include <assets/data/DataAssetCache.h>
#include <core/logging/LoggingProvider.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace
{
// From -1 to 1. Two swings of unlike length, so it does not sound like a siren.
float DriftAt(double seconds)
{
    constexpr double kSwingsPerSecond = 0.55;
    constexpr double kSecondSwingRatio = 1.618;
    const double turns = 2.0 * std::numbers::pi * kSwingsPerSecond * seconds;
    return static_cast<float>(0.6 * std::sin(turns) + 0.4 * std::sin(turns * kSecondSwingRatio));
}

BusChange ChangeAt(const MixChange& change, float weight, float drift)
{
    // Frequency is heard in ratios, so the cutoff moves by ratio. In hertz, most of the fade would be inaudible.
    return { .Bus = change.Bus,
             .Gain = std::lerp(1.0f, change.Gain, weight),
             .LowPassHz = kUnfilteredHz * std::pow(change.LowPassHz / kUnfilteredHz, weight),
             .Pitch = std::exp2(change.WaverSemitones * weight * drift / 12.0f) };
}
} // namespace

void MixFader::Fade::Advance(bool held, double seconds)
{
    if (held)
    {
        LingerLeft = Settings.LingerSeconds;
        Weight = std::min(1.0f, Weight + ShareOfFade(seconds, Settings.FadeInSeconds));
        return;
    }
    LingerLeft -= seconds;
    if (LingerLeft <= 0.0)
        Weight = std::max(0.0f, Weight - ShareOfFade(std::min(seconds, -LingerLeft), Settings.FadeOutSeconds));
}

MixFader::MixFader(LoggingProvider& logging, AudioService& service, const DataAssetCache& states)
    : Log(logging.GetLogger<MixFader>())
    , Service(service)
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

void MixFader::StartFade(DataAssetHandle state)
{
    if (SettingsOf(state) != nullptr)
        Fades.push_back({ .State = state });
    else if (const std::string_view type = States.GetSubtype(state); !type.empty() && NotMixStates.Record())
        Log.Error("'{}' is held as a mix state, and is a '{}'", States.GetName(state), type);
}

void MixFader::Update(std::span<const DataAssetHandle> held, double wallSeconds)
{
    for (const DataAssetHandle state : held)
        if (std::ranges::find(Fades, state, &Fade::State) == Fades.end())
            StartFade(state);
    if (const auto wrong = NotMixStates.EndPeriod())
        Log.Error("what is not a mix state was held as one {} times over {} frames", wrong->Failures, wrong->Periods);

    for (Fade& fade : Fades)
    {
        // Read again, so a change made while the game runs is heard at once.
        if (const MixState* loaded = SettingsOf(fade.State))
            fade.Settings = *loaded;
        fade.Advance(std::ranges::find(held, fade.State) != held.end(), wallSeconds);
    }
    std::erase_if(Fades, [](const Fade& fade) { return fade.Weight <= 0.0f; });

    DriftSeconds += wallSeconds;
    const float drift = DriftAt(DriftSeconds);
    Asked.clear();
    for (const Fade& fade : Fades)
        for (const MixChange& change : fade.Settings.Changes)
            Asked.push_back(ChangeAt(change, fade.Weight, drift));
    Service.SetBusChanges(Asked);
}
