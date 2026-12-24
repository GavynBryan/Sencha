#pragma once

#include <audio/RoomSound.h>
#include <math/Vec.h>
#include <spatial/acoustic/AcousticSurroundings.h>

#include <cstdint>
#include <optional>

struct AcousticRoom;
class AcousticZones;

// What surroundings like these add to a sound in them.
[[nodiscard]] RoomSound RoomSoundOf(const AcousticSurroundings& surroundings);
// What one that a designer placed says, held to what its fields allow.
[[nodiscard]] RoomSound RoomSoundOf(const AcousticRoom& room);

// The room round the listener, measured again as they walk, as zones come and go and as materials change. A walk takes a
// step of the measurement each frame. A listener who jumped, or who is new, has all of it at once. Inside an AcousticRoom
// it is what that says.
class ListenerRoom
{
public:
    // Once a frame. Gives the room when it has a new one.
    [[nodiscard]] std::optional<RoomSound> Follow(const AcousticZones& zones, const AcousticMaterials& materials,
                                                 const Vec3d& position);

private:
    void Measure(const AcousticZones& zones, const AcousticMaterials& materials, const Vec3d& position);

    std::uint64_t ZonesVersion = 0;
    std::uint64_t MaterialsVersion = 0;
    std::optional<AcousticSurvey> Survey; // under way, or the last one
    RoomSound Measured;                   // by the last one done
    std::optional<RoomSound> Given;
};
