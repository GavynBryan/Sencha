#pragma once

#include <math/Vec.h>
#include <spatial/acoustic/AcousticWay.h>
#include <zone/ZoneId.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

class AcousticZones;
struct LoadedAcousticZone;

// How much quieter something becomes. The highs are what is left sounding dull.
struct AcousticLoss
{
    float Decibels = 0.0f;
    float HighDecibels = 0.0f;

    friend AcousticLoss operator+(const AcousticLoss& a, const AcousticLoss& b)
    {
        return { a.Decibels + b.Decibels, a.HighDecibels + b.HighDecibels };
    }
    friend AcousticLoss operator-(const AcousticLoss& a, const AcousticLoss& b)
    {
        return { a.Decibels - b.Decibels, a.HighDecibels - b.HighDecibels };
    }
};

inline constexpr std::uint32_t kNoAcousticLeg = UINT32_MAX;

// A way sound comes from one position to another, round corners.
struct AcousticRoute
{
    float Metres = 0.0f;
    AcousticLoss Loss;
    Vec3d FirstPoint;  // where it first turns, seen from the walk's position
    Vec3d LastPoint;   // where it last turns, seen from the other end
    std::uint32_t FirstTurn = 0;  // of those AcousticWalk::TurnsOf gives
    std::uint32_t TurnCount = 0;
};

// One turn of a route, at an opening. AcousticQuery can count more against a route than its turns.
struct AcousticTurn
{
    Vec3d Position;
    AcousticLoss Loss;
    float Area = 0.0f;  // square metres open there
};

// A node, counted over every zone attached.
using AcousticPlace = std::uint32_t;

// Where the air within reach of one position leads, so that any number of other positions can be
// asked about. It walks again only when the position has moved far enough to matter or a zone has
// come or gone. One thread at a time.
class AcousticWalk
{
public:
    // How far the openings it goes through may be. What is beyond the last of them may be farther.
    static constexpr float kMostMetres = 150.0f;
    static constexpr std::uint32_t kMostNodes = 1024;
    // Metres the position may move before the walk is made again.
    static constexpr float kStride = 0.5f;
    // Routes that leave the first node by different openings are kept apart, up to this many.
    static constexpr std::size_t kMostRoutes = 3;

    enum class Reach : std::uint8_t
    {
        Everywhere,
        MostMetres,  // some openings are farther than kMostMetres
        MostNodes,   // and some were left when kMostNodes had been reached
    };

    // `zones` is only read, and must outlast every call up to the next StandAt.
    void StandAt(const AcousticZones& zones, const Vec3d& position);
    // Walks again from the same position if a zone has come or gone. After one has, this or StandAt
    // comes before FindPlaces, RoutesTo and TurnsOf.
    void FollowZones();

    [[nodiscard]] const AcousticZones& WalkedZones() const { return *Zones; }
    [[nodiscard]] const Vec3d& Position() const { return Standing; }
    // The nodes the position is in: more than one where zones overlap. Just inside something solid it
    // is the nearest one, and deeper in there is none.
    [[nodiscard]] std::span<const AcousticPlace> Places() const { return Roots; }
    [[nodiscard]] Reach Reached() const { return Stopped; }
    [[nodiscard]] std::size_t LegCount() const { return Legs.size(); }

    // As Places, for any position.
    void FindPlaces(const Vec3d& position, std::vector<AcousticPlace>& places) const;

    // The routes to `position` in `places`, the shortest first; none to a place of the walk's own.
    // Good until the next call.
    [[nodiscard]] std::span<const AcousticRoute> RoutesTo(const Vec3d& position, std::span<const AcousticPlace> places);

    // The turns of a route RoutesTo gave last, from the walk's end to the other.
    [[nodiscard]] std::span<const AcousticTurn> TurnsOf(const AcousticRoute& route) const;

private:
    struct ZoneInWalk
    {
        ZoneId Id;
        const LoadedAcousticZone* Loaded = nullptr;
        AcousticPlace FirstPlace = 0;
        std::uint32_t FirstWay = 0;
    };

    // How sound has come as far as Position.
    struct Passage
    {
        Vec3d Position;
        Vec3d Heading = Vec3d::Zero();  // zero where the walk begins
        float Metres = 0.0f;
        AcousticLoss Loss = {};
    };

    // A stretch of the walk that ends by passing through Way. Where it passes is settled by what
    // comes after, so it holds what is known before that.
    struct Leg
    {
        const AcousticWay* Way = nullptr;
        std::uint32_t WayNumber = 0;
        std::uint32_t Before = kNoAcousticLeg;
        std::uint32_t FirstOpening = 0;  // that the route left the first node by: the number of its first way
        AcousticPlace To = 0;
        std::uint32_t NextTo = kNoAcousticLeg;  // another leg that ends in the same place
        Passage Start;
    };

    enum class Next : std::uint8_t
    {
        Opening,
        End,
    };

    struct Candidate
    {
        float Cost = 0.0f;
        std::uint32_t Leg = 0;
    };

    [[nodiscard]] static bool IsLater(const Candidate& a, const Candidate& b);
    [[nodiscard]] static Passage PassThrough(const AcousticWay& way, const Passage& start, const Vec3d& toward,
                                             Next next);
    [[nodiscard]] bool HasEveryZone() const;
    [[nodiscard]] bool IsStale(const AcousticZones& zones, const Vec3d& position);
    void FindPlaceBeside(const Vec3d& position, std::vector<AcousticPlace>& places) const;
    void NumberPlaces();
    void WalkOut();
    void SetOut(AcousticPlace root);
    void GoOn(std::uint32_t leg);
    void Offer(const Leg& leg);
    // Whether the leg is worth going on from: false when the way has as many as it keeps.
    [[nodiscard]] bool Settle(std::uint32_t leg);
    template <typename Visit>
    void VisitWaysOut(AcousticPlace place, const Visit& visit) const;
    // The shortest route to the position by each opening of the first node, as it was from WalkedFrom.
    void FindNearest(const Vec3d& position, std::span<const AcousticPlace> places);
    // The route a leg ends, exactly as it is from Standing. Adds its turns to Turns.
    [[nodiscard]] AcousticRoute Trace(std::uint32_t lastLeg, const Vec3d& position);

    const AcousticZones* Zones = nullptr;
    std::uint64_t ZonesVersion = 0;
    Vec3d Standing;
    Vec3d WalkedFrom;
    Reach Stopped = Reach::Everywhere;

    std::vector<ZoneInWalk> Slots;  // in order of Id
    std::vector<AcousticPlace> Roots;
    std::vector<Leg> Legs;
    std::vector<Candidate> Queue;
    std::vector<std::uint32_t> LegsTo;  // for each place, the first leg that ends in it
    std::vector<std::array<std::uint32_t, kMostRoutes>> FirstOpeningsBy;  // for each way, those of the legs through it
    std::uint32_t PlacesReached = 0;

    std::vector<AcousticPlace> PlacesNow;
    std::vector<Candidate> Nearest;
    std::vector<std::uint32_t> Chain;  // the legs of the route being traced
    std::vector<AcousticRoute> Routes;
    std::vector<AcousticTurn> Turns;
};
