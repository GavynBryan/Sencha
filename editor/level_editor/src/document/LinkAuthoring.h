#pragma once

#include <core/identity/Id.h>
#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <math/geometry/3d/ApertureFrame.h>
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

// 'A' or 'B', as sheets and messages name an end.
[[nodiscard]] char LetterOfLinkEnd(DockSide end);

// The schema's field of that name on a link, whose label and tooltip every place that shows it reads.
[[nodiscard]] const RuntimeField& WorldLinkField(std::string_view name);

struct ApertureFit
{
    Transform3f Frame;
    Vec2d HalfExtents;
};

// A brush face as a link end lies on it, at any angle.
struct LinkFace
{
    // Right-handed: +Y is the top of the face, +Z points away from the air the
    // face borders, +X is Y x Z. The origin is the middle of the bottom of the
    // box around the face in this frame.
    Transform3f Frame;
    float Width = 0.0f;
    float Height = 0.0f;
    bool FloorOrCeiling = false;
};

// How far a face may lean from vertical, or from horizontal, as a sine, and
// still count as upright, or as a floor or ceiling. An upright face's frame is
// stood exactly upright; every other face's lies in the face.
inline constexpr float kLinkFaceLean = 0.17f;

enum class FaceTilt : std::uint8_t
{
    Upright,
    Sloped,
    FloorOrCeiling,
};

// How the face whose unit normal is `normal` lies.
[[nodiscard]] FaceTilt TiltOf(const Vec3d& normal);

// Face `face` of `entity`'s brush where its scene places it, or nothing when
// there is no such face. On a floor or ceiling the top is the edge nearest to
// `topHint` laid in the face, or the longest edge without one; no other face
// reads the hint.
[[nodiscard]] std::optional<LinkFace> LinkFaceOf(const EditorScene& scene, EntityId entity, std::uint32_t face,
                                                 const std::optional<Vec3d>& topHint);

// Whether `topHint` chose the top of `face`, which it does only on a floor or
// ceiling and only when it does not point straight through it.
[[nodiscard]] bool TopFollowsHint(const LinkFace& face, const Vec3d& topHint);

// An aperture `halfExtents` large on `face`, its front looking into the air the
// face borders: on the bottom edge, or in the middle of a floor or ceiling.
[[nodiscard]] ApertureFit FitApertureToFace(const LinkFace& face, Vec2d halfExtents);

// The two ends of a link between faces, each fitted to its face, as wide and
// as tall as the smaller of the two, since both ends match.
[[nodiscard]] std::array<ApertureFit, 2> FitLinkToFaces(const LinkFace& a, const LinkFace& b);

// An edge edit moved `edited`'s centre by `offset` in its own right/up basis.
// The partner moves by the mirror of that offset, so the mapping between the
// two apertures does not change.
void ShiftLinkedApertures(Transform3f& edited, Transform3f& partner, Vec2d offset);

enum class AuthoredLinkState : std::uint8_t
{
    DemandOnly,
    Linked,
    Invalid,
};

// What the world's validation records say of `link`.
[[nodiscard]] AuthoredLinkState StateOfLink(const WorldLink& link, std::span<const ContentRiskRecord> records);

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

struct ApertureValue
{
    Transform3f Frame;
    Vec2d HalfExtents;
};

// The aperture as it stands in the scene, a drag's preview included. None where there is no aperture.
[[nodiscard]] std::optional<ApertureValue> ApertureValueOf(const EditorScene& scene, EntityId entity);
[[nodiscard]] std::optional<ApertureValue> ApertureValueOf(const LinkEnd& end);
// The same as the game places it. None also for one CheckApertureFrame refuses.
[[nodiscard]] std::optional<ApertureFrame> ApertureFrameOf(const LinkEnd& end);
