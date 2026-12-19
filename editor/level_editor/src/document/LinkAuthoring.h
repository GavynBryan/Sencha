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
#include <string_view>
#include <vector>

struct RuntimeField;

class EditorDocument;
class EditorScene;
class WorldDocument;
struct ApertureClaim;

// Authoring a spatial link between two apertures: the kernels its commands,
// sheets and views share. docs/zone/links.md, "Authoring".

// Which aperture is end A: references, zones and directions turn together.
void SwapWorldLinkEnds(WorldLink& link);

// The schema's field of that name on a link, whose label and tooltip every place that shows it reads.
[[nodiscard]] const RuntimeField& WorldLinkField(std::string_view name);

struct ApertureFit
{
    Transform3f Frame;
    Vec2d HalfExtents;
};

// An aperture `halfExtents` large standing on a face whose frame is `face`
// (origin mid bottom edge, +Z away from the air a traveller stands in): bottom
// edge on the face's, front facing into that air.
[[nodiscard]] ApertureFit FitApertureToFace(const Transform3f& face, Vec2d halfExtents);

// A brush face as a link end stands on it.
struct LinkFace
{
    // Origin at the middle of the bottom edge, +Y world up, +Z made level and
    // pointing away from the open air the face borders, where a traveller
    // stands: the face's outward normal on a volume or a cutter, whose air is
    // inside it, and against the normal on a solid brush (an inner room or
    // passage included), whose air is the side the face is seen from.
    Transform3f Frame;
    float Width = 0.0f;
    float Height = 0.0f;
};

enum class LinkFaceStatus : std::uint8_t
{
    Ok,
    NoFace,
    NotUpright,
};

struct LinkFaceResult
{
    std::optional<LinkFace> Face;
    LinkFaceStatus Status = LinkFaceStatus::Ok;
};

// How far a face's normal may lean up or down, as the sine of the angle to
// level, and still carry a link end.
inline constexpr float kLinkFaceLean = 0.17f;

// Face `face` of `entity`'s brush where its scene places it, or why it cannot
// carry a link end: no such face, or one leaning more than kLinkFaceLean.
[[nodiscard]] LinkFaceResult LinkFaceOf(const EditorScene& scene, EntityId entity, std::uint32_t face);

// The two ends of a link between faces: each stands on its face, as wide and
// as tall as the smaller of the two, since both ends match.
[[nodiscard]] std::array<ApertureFit, 2> FitLinkToFaces(const LinkFace& a, const LinkFace& b);

// An edge edit moved `edited`'s centre by `offset` in its own right/up basis.
// The partner moves by the mirror of that offset, so the mapping between the
// two apertures does not change.
void ShiftLinkedApertures(Transform3f& edited, Transform3f& partner, Vec2d offset);

enum class LinkState : std::uint8_t
{
    DemandOnly,
    Linked,
    Invalid,
};

// What the world's validation records say of `link`.
[[nodiscard]] LinkState StateOfLink(const WorldLink& link, std::span<const ContentRiskRecord> records);

enum class ApertureState : std::uint8_t
{
    Unlinked,
    Linked,
    Invalid,
};

[[nodiscard]] ApertureState StateOfAperture(std::span<const ApertureClaim> claims,
                                            std::span<const ContentRiskRecord> records);

// One end of a link, where the open documents hold it.
struct LinkEnd
{
    ZoneId Zone;
    EditorDocument* Document = nullptr;
    EntityId Entity;

    [[nodiscard]] bool Loaded() const { return Entity.IsValid(); }
};

[[nodiscard]] LinkEnd FindLinkEnd(WorldDocument& world, ZoneId zone, PersistentEntityId aperture);
