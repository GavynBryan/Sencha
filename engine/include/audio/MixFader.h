#pragma once

#include <assets/data/DataAssetHandle.h>
#include <audio/AudioService.h>
#include <audio/MixState.h>
#include <core/logging/RepeatedFailureLog.h>

#include <span>
#include <string_view>
#include <vector>

class DataAssetCache;
class Logger;
class LoggingProvider;

// Fades mix states in while they are held and out once they are not, and gives the buses what
// that comes to. States in force together multiply, and the lowest low pass wins, so the order
// they came in does not matter. Main thread only. Docs: docs/audio/mix-states.md.
class MixFader
{
public:
    // Everything given outlives it.
    MixFader(LoggingProvider& logging, AudioService& service, const DataAssetCache& states);
    ~MixFader(); // leaves the mix as the game set it

    MixFader(const MixFader&) = delete;
    MixFader& operator=(const MixFader&) = delete;

    // Invalid when it is not a loaded mix state.
    [[nodiscard]] DataAssetHandle Find(std::string_view path) const;

    // Once a frame, before AudioService::Tick, with every state held now. One named twice counts once.
    void Update(std::span<const DataAssetHandle> held, double wallSeconds);

    // What the last Update asked of the buses.
    [[nodiscard]] std::span<const BusChange> Changes() const { return Asked; }

private:
    struct Fade
    {
        DataAssetHandle State{};
        MixState Settings{}; // kept, so one unloaded while in force still fades out
        float Weight = 0.0f;
        double LingerLeft = 0.0; // below zero, how long ago it ran out

        void Advance(bool held, double seconds);
    };

    [[nodiscard]] const MixState* SettingsOf(DataAssetHandle state) const;

    void StartFade(DataAssetHandle state);

    Logger& Log;
    AudioService& Service;
    const DataAssetCache& States;
    std::vector<Fade> Fades;
    std::vector<BusChange> Asked;
    double DriftSeconds = 0.0;
    RepeatedFailureLog NotMixStates;
};
