#include <audio/ListenerRoom.h>

#include <spatial/acoustic/AcousticWalk.h>
#include <spatial/acoustic/ZoneAcoustics.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace
{
constexpr float kSoundMetresPerSecond = 343.0f;
constexpr float kHighsLostPerMetre = 0.006f; // to the air, at 4 kHz
constexpr float kMostRingSeconds = 10.0f;
constexpr float kMostKept = 0.999f; // whatever content says, no room rings for ever
// Rooms measured as they are drown a mix, so the ringing is this much of what it would be.
constexpr float kRingMix = 0.25f;
constexpr float kEchoMix = 0.35f;

// Eyring: how long energy takes to fall by 60 dB when `kept` of it is left after every flight.
float SecondsToFall(float metresBetween, float kept)
{
    const float flights = 6.0f * std::numbers::ln10_v<float> / -std::log(kept);
    return flights * metresBetween / kSoundMetresPerSecond;
}

// All the ringing together against the sound itself a metre away, for a room about as long as it is wide.
float LoudnessOfRinging(float metresBetween, float kept)
{
    constexpr float kSurfacePerSquareMetreBetween = 13.5f;
    const float surface = kSurfacePerSquareMetreBetween * metresBetween * metresBetween;
    return std::sqrt(16.0f * std::numbers::pi_v<float> * kept / (surface * (1.0f - kept)));
}

// An echo against the sound itself a metre away. Between the walls of a corridor sound stays together, and where it
// comes out into a hall it spreads.
float LoudnessOfEcho(float squareMetres, float kept)
{
    const float sphereOfAMetre = 4.0f * std::numbers::pi_v<float>;
    return kept * std::sqrt(sphereOfAMetre / std::max(squareMetres, sphereOfAMetre));
}
} // namespace

RoomSound RoomSoundOf(const AcousticSurroundings& surroundings)
{
    const float stays = 1.0f - surroundings.OpenShare;
    const float between = surroundings.MetresBetween;
    const float kept = std::min(stays * (1.0f - surroundings.Absorbs), kMostKept);
    if (kept <= 0.0f || between <= 0.0f)
        return {};
    const float highsLeft = stays * (1.0f - surroundings.AbsorbsHighs) * std::exp(-kHighsLostPerMetre * between);
    const float highsKept = std::min(highsLeft, kMostKept);
    const float seconds = std::min(SecondsToFall(between, kept), kMostRingSeconds);
    RoomSound room{ .RingSeconds = seconds,
                    .RingHighShare = std::min(SecondsToFall(between, highsKept) / seconds, 1.0f),
                    .RingLevel = std::min(LoudnessOfRinging(between, kept), 1.0f / kRingMix) * kRingMix };
    if (surroundings.EchoMetres > 0.0f)
    {
        room.EchoSeconds = 2.0f * surroundings.EchoMetres / kSoundMetresPerSecond;
        const float comesBack = stays * (1.0f - surroundings.EchoAbsorbs);
        room.EchoLevel = LoudnessOfEcho(surroundings.EchoSquareMetres, comesBack) * kEchoMix;
    }
    return room;
}

std::optional<RoomSound> ListenerRoom::Follow(const AcousticZones& zones, const AcousticMaterials& materials,
                                              const Vec3d& position)
{
    constexpr float kJumpMetres = 5.0f;
    const bool isJump = !Survey || Vec3d::Distance(position, Survey->From()) > kJumpMetres;
    const bool hasChanged = ZonesVersion != zones.Version() || MaterialsVersion != materials.Version();
    const bool hasWalked = Survey && Survey->IsDone() && Vec3d::Distance(position, Survey->From()) > AcousticWalk::kStride;
    if (isJump || hasChanged || hasWalked)
        Survey.emplace(position);
    ZonesVersion = zones.Version();
    MaterialsVersion = materials.Version();
    if (Survey->IsDone())
        return std::nullopt;
    do
        Survey->Step(zones, materials);
    while (isJump && !Survey->IsDone());
    return Survey->IsDone() ? std::optional(RoomSoundOf(Survey->Surroundings())) : std::nullopt;
}
