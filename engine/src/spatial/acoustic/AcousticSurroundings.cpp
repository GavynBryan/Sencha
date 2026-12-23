#include <spatial/acoustic/AcousticSurroundings.h>

#include <math/geometry/3d/EvenDirections.h>
#include <math/geometry/3d/OrthonormalBasis.h>
#include <spatial/acoustic/ZoneAcoustics.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <numbers>

namespace
{
constexpr std::uint32_t kStepsForEcho = 2;
constexpr std::uint32_t kDirections = 48;
constexpr std::uint32_t kDirectionsPerStep = kDirections / (AcousticSurvey::kSteps - kStepsForEcho);
static_assert(kDirectionsPerStep * (AcousticSurvey::kSteps - kStepsForEcho) == kDirections);
constexpr std::uint32_t kBounces = 5;
constexpr float kOffSurface = 0.001f;

// From nearer than this an echo is back within 60 ms, and is heard as part of the sound.
constexpr float kLeastEchoMetres = 10.0f;
constexpr float kFacesBack = 0.9f; // the cosine of 26 degrees

const std::vector<Vec3d>& Directions()
{
    static const std::vector<Vec3d> directions = EvenDirections(kDirections);
    return directions;
}
} // namespace

void AcousticSurvey::Step(const AcousticZones& zones)
{
    assert(!IsDone());
    const std::uint32_t firstDirection = StepsTaken * kDirectionsPerStep;
    if (firstDirection < kDirections)
        LookRound(zones, firstDirection);
    else if (const Look* ahead = LongestToward(Vec3d::Zero()))
        LookForEcho(zones, StepsTaken + 1 == kSteps ? -ahead->Direction : ahead->Direction);
    ++StepsTaken;
}

AcousticSurroundings AcousticSurvey::Surroundings() const
{
    if (FlightsMet == 0)
        return {};
    return { .MetresBetween = MetresFlown / static_cast<float>(FlightsMet),
             .OpenShare = static_cast<float>(FlightsEscaped) / static_cast<float>(FlightsMet + FlightsEscaped),
             .EchoMetres = EchoMetres,
             .EchoSquareMetres = EchoSquareMetres };
}

bool AcousticSurvey::FindSurface(const AcousticZones& zones, const Vec3d& from, const Vec3d& direction, Surface& met)
{
    TriangleBvhHit nearest;
    nearest.T = kMostMetres;
    bool isMet = false;
    for (const auto& [id, loaded] : zones.All())
        isMet |= loaded.Zone.Surfaces.FirstHit(from, direction, nearest.T, nearest);
    if (isMet)
        met = { .Position = from + direction * static_cast<float>(nearest.T),
                .Normal = nearest.Backface ? -nearest.Normal : nearest.Normal,
                .Metres = static_cast<float>(nearest.T) };
    return isMet;
}

void AcousticSurvey::LookRound(const AcousticZones& zones, std::uint32_t firstDirection)
{
    for (std::uint32_t i = firstDirection; i < firstDirection + kDirectionsPerStep; ++i)
        if (Surface met; FindSurface(zones, Position, Directions()[i], met))
        {
            Looks.push_back({ Directions()[i], met });
            FollowFlights(zones, met, i);
        }
}

// How far the listener is from the surface is not counted: next to a wall it would make the room look small.
void AcousticSurvey::FollowFlights(const AcousticZones& zones, Surface surface, std::uint32_t direction)
{
    for (std::uint32_t bounce = 1; bounce <= kBounces; ++bounce)
    {
        // A surface scatters sound by the cosine, as its normal plus an even direction does.
        constexpr std::uint32_t kDirectionsApart = 19;
        const Vec3d& scatter = Directions()[(direction + bounce * kDirectionsApart) % kDirections];
        const Vec3d onward = (surface.Normal * 1.001f + scatter).Normalized();
        if (!FindSurface(zones, surface.Position + surface.Normal * kOffSurface, onward, surface))
        {
            ++FlightsEscaped;
            return;
        }
        ++FlightsMet;
        MetresFlown += surface.Metres;
    }
}

void AcousticSurvey::LookForEcho(const AcousticZones& zones, const Vec3d& toward)
{
    const Look* start = LongestToward(toward);
    if (start == nullptr)
        return;
    const Look farthest = LookFarther(zones, *start);
    if (farthest.Met.Metres < kLeastEchoMetres || farthest.Met.Normal.Dot(-farthest.Direction) < kFacesBack)
        return;
    const float squareMetres = AcrossTheWay(zones, farthest);
    // Of two, the one whose sound spreads less for how far it goes.
    if (farthest.Met.Metres * EchoSquareMetres > EchoMetres * squareMetres || EchoMetres == 0.0f)
    {
        EchoMetres = farthest.Met.Metres;
        EchoSquareMetres = squareMetres;
    }
}

// The end wall of a corridor is too small to be met by chance. Looking a little to each side of the longest look
// again and again finds the way along it. In a shut room it finds a corner, which sends nothing straight back.
AcousticSurvey::Look AcousticSurvey::LookFarther(const AcousticZones& zones, Look longest) const
{
    constexpr int kLooksRound = 8;
    for (const float aside : { 0.3f, 0.15f, 0.07f, 0.035f, 0.015f })
    {
        const auto [across, up] = OrthonormalBasisOf(longest.Direction);
        for (int i = 0; i < kLooksRound; ++i)
        {
            const float angle = 2.0f * std::numbers::pi_v<float> * static_cast<float>(i) / kLooksRound;
            const Vec3d toward = (longest.Direction + (across * std::cos(angle) + up * std::sin(angle)) * aside).Normalized();
            Surface met;
            if (FindSurface(zones, Position, toward, met) && met.Metres > longest.Met.Metres)
                longest = { toward, met };
        }
    }
    return longest;
}

// The middle one of three places, so that a side door at one of them does not make a corridor a hall.
float AcousticSurvey::AcrossTheWay(const AcousticZones& zones, const Look& look) const
{
    const auto [across, up] = OrthonormalBasisOf(look.Direction);
    const auto squareMetresAt = [&](float share)
    {
        const Vec3d place = Position + look.Direction * (look.Met.Metres * share);
        const auto metresBothWays = [&](const Vec3d& side)
        {
            float metres = 0.0f;
            for (const Vec3d& toward : { side, -side })
            {
                Surface met{ .Position = {}, .Normal = {}, .Metres = kMostMetres };
                (void)FindSurface(zones, place, toward, met);
                metres += met.Metres;
            }
            return metres;
        };
        return metresBothWays(across) * metresBothWays(up);
    };
    std::array<float, 3> found{ squareMetresAt(0.25f), squareMetresAt(0.5f), squareMetresAt(0.75f) };
    std::ranges::nth_element(found, found.begin() + 1);
    return found[1];
}

const AcousticSurvey::Look* AcousticSurvey::LongestToward(const Vec3d& toward) const
{
    const Look* longest = nullptr;
    for (const Look& look : Looks)
        if (look.Direction.Dot(toward) >= 0.0f && (longest == nullptr || look.Met.Metres > longest->Met.Metres))
            longest = &look;
    return longest;
}
