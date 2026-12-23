#pragma once

#include <gameplay_tags/GameplayTagId.h>
#include <math/Vec.h>
#include <spatial/acoustic/AcousticMaterials.h>

#include <cstdint>
#include <vector>

class AcousticZones;

// How the surfaces around one position hand sound back and forth. Docs: docs/audio/ringing.md
struct AcousticSurroundings
{
    float MetresBetween = 0.0f;    // on average from one surface to the next; 0 where there are none
    float OpenShare = 1.0f;        // of the sound that leaves a surface, what meets no other
    float EchoMetres = 0.0f;       // to a wall that is far off and faces back; 0 without one
    float EchoSquareMetres = 0.0f; // across the way there
    // Of the sound that meets a surface, what does not leave it again: all round, and at the wall that echoes.
    float Absorbs = AcousticMaterial{}.Absorbs;
    float AbsorbsHighs = AcousticMaterial{}.AbsorbsHighs;
    float EchoAbsorbs = AcousticMaterial{}.Absorbs;
};

// Measures the surroundings of one position in steps, so that no frame has to do all of it. It takes no account of
// doors.
class AcousticSurvey
{
public:
    // Metres of the farthest surface it sees.
    static constexpr float kMostMetres = 150.0f;
    static constexpr std::uint32_t kSteps = 8;

    explicit AcousticSurvey(const Vec3d& position)
        : Position(position)
    {
    }

    // Every step takes the same zones and materials, unchanged since the first.
    void Step(const AcousticZones& zones, const AcousticMaterials& materials);
    [[nodiscard]] bool IsDone() const { return StepsTaken == kSteps; }
    [[nodiscard]] const Vec3d& From() const { return Position; }
    // Once done.
    [[nodiscard]] AcousticSurroundings Surroundings() const;

private:
    struct Surface
    {
        Vec3d Position;
        Vec3d Normal; // toward where it was met from
        float Metres = 0.0f;
        GameplayTagId Tag{};
    };

    struct Look
    {
        Vec3d Direction;
        Surface Met;
    };

    [[nodiscard]] static bool FindSurface(const AcousticZones& zones, const Vec3d& from, const Vec3d& direction,
                                          Surface& met);
    void LookRound(const AcousticZones& zones, const AcousticMaterials& materials, std::uint32_t firstDirection);
    void FollowFlights(const AcousticZones& zones, const AcousticMaterials& materials, Surface surface,
                       std::uint32_t direction);
    void LookForEcho(const AcousticZones& zones, const AcousticMaterials& materials, const Vec3d& toward);
    [[nodiscard]] Look LookFarther(const AcousticZones& zones, Look longest) const;
    [[nodiscard]] float AcrossTheWay(const AcousticZones& zones, const Look& look) const;
    // Of those within a right angle of `toward`; of all when that is zero.
    [[nodiscard]] const Look* LongestToward(const Vec3d& toward) const;

    Vec3d Position;
    std::uint32_t StepsTaken = 0;
    std::vector<Look> Looks;
    float MetresFlown = 0.0f;
    std::uint32_t FlightsMet = 0;
    std::uint32_t FlightsEscaped = 0;
    float EchoMetres = 0.0f;
    float EchoSquareMetres = 0.0f;
    float EchoAbsorbs = 0.0f;
    float Absorbed = 0.0f; // summed over every flight, at the surface it leaves
    float AbsorbedHighs = 0.0f;
};
