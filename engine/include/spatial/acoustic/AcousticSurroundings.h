#pragma once

#include <math/Vec.h>

#include <cstdint>
#include <vector>

class AcousticZones;

// How the surfaces around one position hand sound back and forth. Docs: docs/audio/ringing.md
struct AcousticSurroundings
{
    float MetresBetween = 0.0f; // on average from one surface to the next; 0 where there are none
    float OpenShare = 1.0f;     // of the sound that leaves a surface, what meets no other
    float EchoMetres = 0.0f;    // to the farthest wall, where that is far off and faces back; 0 without one
    float EchoSquareMetres = 0.0f; // across the widest place on the way there
};

// Measures the surroundings of one position in steps, so that no frame has to do all of it. It takes no account of
// doors, nor of what surfaces are made of.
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

    // Every step takes the same zones, unchanged since the first.
    void Step(const AcousticZones& zones);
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
    };

    struct Look
    {
        Vec3d Direction;
        Surface Met;
    };

    [[nodiscard]] static bool FindSurface(const AcousticZones& zones, const Vec3d& from, const Vec3d& direction,
                                          Surface& met);
    void LookRound(const AcousticZones& zones, std::uint32_t firstDirection);
    void FollowFlights(const AcousticZones& zones, Surface surface, std::uint32_t direction);
    void LookForEcho(const AcousticZones& zones, const Vec3d& toward);
    [[nodiscard]] Look LookFarther(const AcousticZones& zones, Look longest) const;
    [[nodiscard]] float WidestOnTheWay(const AcousticZones& zones, const Look& look) const;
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
};
