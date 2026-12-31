#pragma once

#include <assets/data/DataAssetHandle.h>
#include <core/assets/AssetRef.h>
#include <ecs/EntityId.h>
#include <ecs/LeaseOwner.h>
#include <math/Vec.h>
#include <presentation/EffectTiming.h>
#include <presentation/PresentationOwner.h>
#include <span/Span.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

class FixedSimulationLoop;
class World;

// See docs/gameplay/beams.md.

// The most beams one machine shows at once; past it a new one is refused, and counted.
inline constexpr std::size_t kMostBeams = 32;
// The straight pieces a bent beam is drawn in, each a mesh of its own.
inline constexpr std::size_t kBentBeamPieces = 8;

struct BeamSpec
{
    // It starts at this entity's socket, or its origin.
    EntityId From{};
    std::string_view Socket{};
    // Metres from the socket, in its space.
    Vec3d Offset = Vec3d::Zero();
    // Metres from the origin of a start that has no such socket; none, and it shows nothing there.
    std::optional<Vec3d> WithoutSocket{};
    SpanEnd To{};
    AssetRef Mesh{};
    AssetRef Material{};
    // Metres across, for a mesh one metre across and one long.
    float Width = 0.0625f;
    // How far along the aim of `From` it goes before it turns to its end, from 0, straight, to 1.
    float Bend = 0.0f;
    // A particle effect held where it ends, for a held beam; none when invalid.
    DataAssetHandle EndEffect{};
    // Its start stays in the world where it is first drawn, and does not follow the socket.
    bool StartStays = false;
    // Seconds, the last of its time, in which its start runs to its end.
    float DrawIn = 0.0f;
};

enum class BeamResult : std::uint8_t
{
    Shown,
    // Nothing here presents: no attachments or no meshes, so no beams.
    NotPresenting,
    // Its mesh or its material is not loaded.
    NoMesh,
    // Its start or its socket is not there.
    NoStart,
    Full,
};

// A World resource, on a machine that presents: the beams it shows. Each owns
// the entities it draws with and ends them; a beam whose holder or start is
// gone ends with it, and its entities follow its start into another partition.
class BeamState
{
public:
    explicit BeamState(World& world);

    // A beam for `timing`, or for a holder that has one, that beam changed in place.
    BeamResult Show(World& world, const BeamSpec& spec, const EffectTiming& timing);
    void Release(const LeaseOwner& holder, std::uint64_t tick, double tickSeconds);
    // Ends what has run out and places what is left for this frame.
    void Update(World& world, const PresentationClock& now);

    [[nodiscard]] std::size_t Count() const { return Beams.size(); }
    [[nodiscard]] std::uint64_t Overflowed() const { return OverflowCount; }

private:
    struct Shown
    {
        EntityId From{};
        EntityId Anchor{};
        // One piece, or all of them once it has been bent.
        std::array<EntityId, kBentBeamPieces> Pieces{};
        // What Pieces draw, as it was asked for.
        AssetRef MeshAsked{};
        AssetRef MaterialAsked{};
        // Where its end effect is held, mounted on the anchor so it goes where the
        // beam's start goes; none without one. It is the effect's holder too, so
        // ending one beam's effect never ends another's.
        EntityId End{};
        SpanEnd To{};
        float Width = 0.0f;
        float Bend = 0.0f;
        float DrawIn = 0.0f;
        bool StartStays = false;
        // Where a start that stays was first drawn.
        std::optional<Vec3d> StayedAt{};
        DataAssetHandle EndEffect{};
        EffectTiming Timing{};
    };

    BeamResult Start(World& world, const BeamSpec& spec, const EffectTiming& timing);
    BeamResult Change(World& world, Shown& shown, const BeamSpec& spec);
    static BeamResult ChangeMesh(World& world, Shown& shown, const BeamSpec& spec);
    // Makes the pieces it takes to draw `spec` that it does not have.
    BeamResult MountPieces(World& world, Shown& shown, const BeamSpec& spec) const;
    BeamResult Anchor(World& world, EntityId anchor, const BeamSpec& spec, const LeaseOwner& holder) const;
    void HoldEndEffect(World& world, Shown& shown, DataAssetHandle effect) const;
    [[nodiscard]] EntityId MountEnd(World& world, const Shown& shown) const;
    void End(World& world, const Shown& shown) const;
    bool Place(World& world, Shown& shown, const PresentationClock& now) const;
    static void PlaceEnds(World& world, Shown& shown, float drawnIn, double presentationAlpha);

    PresentationWriterId Writer;
    std::vector<Shown> Beams;
    std::uint64_t OverflowCount = 0;
};

// Places the World's beams for this frame: after attachments are placed and before spans are.
void PlaceBeams(World& world, const FixedSimulationLoop& clock, double presentationAlpha);
