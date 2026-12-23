#pragma once

#include <audio/RoomSound.h>
#include <math/Vec.h>
#include <spatial/acoustic/AcousticSurroundings.h>

#include <cstdint>
#include <optional>

class AcousticZones;

// What surroundings like these add to a sound in them.
[[nodiscard]] RoomSound RoomSoundOf(const AcousticSurroundings& surroundings);

// The room round the listener, measured again as they walk and as zones come and go. A walk takes a step of the
// measurement each frame. A listener who jumped, or who is new, has all of it at once.
class ListenerRoom
{
public:
    // Once a frame. Gives the room when it has a new one.
    [[nodiscard]] std::optional<RoomSound> Follow(const AcousticZones& zones, const Vec3d& position);

private:
    std::uint64_t ZonesVersion = 0;
    std::optional<AcousticSurvey> Survey; // under way, or the last one
};
