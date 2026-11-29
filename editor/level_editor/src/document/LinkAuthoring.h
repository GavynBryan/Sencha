#pragma once

#include <core/identity/Id.h>
#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <math/geometry/3d/Transform3d.h>
#include <zone/ContentRiskRecord.h>
#include <zone/WorldConnectionComponents.h>
#include <zone/ZoneId.h>

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

class EditorDocument;
class EditorScene;
class WorldDocument;

// Authoring a spatial link between two apertures: the kernels its commands,
// sheets and views share. docs/zone/links.md, "Authoring".

// Which aperture is end A: references, zones and directions turn together.
void SwapWorldLinkEnds(WorldLink& link);

struct ApertureFit
{
    Transform3f Frame;
    Vec2d HalfExtents;
};

// An aperture `halfExtents` large standing in an opening whose frame is
// `opening` (origin mid-sill, +Z out of its space): bottom edge on the sill,
// front facing into the opening's space.
[[nodiscard]] ApertureFit FitApertureToOpening(const Transform3f& opening, Vec2d halfExtents);

struct OpeningShape
{
    Transform3f Frame;
    float Width = 0.0f;
    float Height = 0.0f;
};

// The two ends of a link between openings: each stands in its opening, as wide
// and as tall as the smaller of the two, since both ends match.
[[nodiscard]] std::array<ApertureFit, 2> FitLinkToOpenings(const OpeningShape& a, const OpeningShape& b);

// An edge edit moved `edited`'s centre by `offset` in its own right/up basis.
// The partner moves by the mirror of that offset, so the mapping between the
// two apertures does not change.
void ShiftLinkedApertures(Transform3f& edited, Transform3f& partner, Vec2d offset);

enum class LinkState : std::uint8_t
{
    DemandOnly,
    Linked,
    NotUpright,
    Invalid,
};

// What the world's validation records say of `link`.
[[nodiscard]] LinkState StateOfLink(const WorldLink& link, std::span<const ContentRiskRecord> records);

enum class ApertureState : std::uint8_t
{
    Unlinked,
    Linked,
    NotUpright,
    Invalid,
};

// A link in the world scene that names an aperture.
struct ApertureClaim
{
    EntityId Link;
    WorldLink Value;
    bool IsEndB = false;

    [[nodiscard]] ZoneId PartnerZone() const { return IsEndB ? Value.ZoneA : Value.ZoneB; }
    [[nodiscard]] PersistentEntityId Partner() const
    {
        return IsEndB ? Value.EndpointA.Target : Value.EndpointB.Target;
    }
};

// The links naming `aperture`, in the world scene's order; none outside a world.
[[nodiscard]] std::vector<ApertureClaim> ClaimsOn(WorldDocument& world, PersistentEntityId aperture);
[[nodiscard]] ApertureState StateOfAperture(std::span<const ApertureClaim> claims,
                                            std::span<const ContentRiskRecord> records);

// Whether any link in the world scene names `aperture`.
[[nodiscard]] bool IsApertureClaimed(const EditorScene& worldScene, PersistentEntityId aperture);

// One end of a link, where the open documents hold it.
struct LinkEnd
{
    ZoneId Zone;
    EditorDocument* Document = nullptr;
    EntityId Entity;

    [[nodiscard]] bool Loaded() const { return Entity.IsValid(); }
};

[[nodiscard]] LinkEnd FindLinkEnd(WorldDocument& world, ZoneId zone, PersistentEntityId aperture);

// The zone whose open document `document` is; none for the world scene.
[[nodiscard]] ZoneId ZoneHolding(WorldDocument& world, const EditorDocument& document);

// Whether copying `sources` with their branches would copy a link that names
// apertures: the copy would claim them a second time.
[[nodiscard]] bool CopiesClaimApertures(const EditorScene& scene, std::span<const EntityId> sources);
