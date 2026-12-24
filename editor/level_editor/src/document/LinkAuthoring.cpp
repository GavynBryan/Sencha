#include "LinkAuthoring.h"

#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/WorldDockAuthoring.h"
#include "document/WorldDocument.h"
#include "editmodes/AffordanceHandleMath.h"
#include "meshedit/MeshElements.h"
#include "viewport/GridFrame.h"

#include <core/metadata/RuntimeSchema.h>
#include <math/geometry/3d/Plane.h>
#include <zone/WorldLinkValidation.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <limits>
#include <span>
#include <utility>

namespace
{
bool NamesApertures(const WorldLink& link)
{
    return link.EndpointA.Target.IsValid() || link.EndpointB.Target.IsValid();
}

constexpr float kAlongNormalSine = 0.005f;
constexpr float kEdgeTie = 1.0e-5f;

Vec3d NormalOf(const FaceElement& face, FaceTilt tilt)
{
    const Vec3d& normal = face.Normal;
    return tilt == FaceTilt::Upright ? Vec3d{ normal.X, 0.0f, normal.Z }.Normalized() : normal;
}

// `direction` laid into the face, or nothing when it points along the normal.
std::optional<Vec3d> DirectionInFace(const Vec3d& direction, const Vec3d& normal)
{
    const Vec3d inFace = ProjectOntoPlane(direction, normal);
    if (inFace.SqrMagnitude() <= kAlongNormalSine * kAlongNormalSine * direction.SqrMagnitude())
        return std::nullopt;
    return inFace.Normalized();
}

// Along the edge, laid in the face and pointing the way of `along`, that runs nearest to it.
std::optional<Vec3d> EdgeNearestTo(const FaceElement& face, const Vec3d& normal, const Vec3d& along)
{
    const auto alignment = [&](const Vec3d& edge) {
        const std::optional<Vec3d> inFace = DirectionInFace(edge, normal);
        return inFace ? std::abs(inFace->Dot(along)) : 0.0f;
    };
    const Vec3d nearest = GridFrame::BestScoringEdge(face.Corners, alignment, kEdgeTie);
    const std::optional<Vec3d> edge = DirectionInFace(nearest, normal);
    if (!edge)
        return std::nullopt;
    return edge->Dot(along) > 0.0f ? *edge : -*edge;
}

std::optional<Vec3d> TopOfFloorOrCeiling(const FaceElement& face, const Vec3d& normal,
                                         const std::optional<Vec3d>& hint)
{
    const std::optional<Vec3d> hinted = hint ? DirectionInFace(*hint, normal) : std::nullopt;
    const std::optional<Vec3d> along =
        hinted ? hinted : DirectionInFace(GridFrame::LongestEdgeDirection(face.Corners, kEdgeTie), normal);
    return along ? EdgeNearestTo(face, normal, *along) : std::nullopt;
}

std::optional<Vec3d> TopOf(const FaceElement& face, FaceTilt tilt, const Vec3d& normal,
                           const std::optional<Vec3d>& hint)
{
    return tilt == FaceTilt::FloorOrCeiling ? TopOfFloorOrCeiling(face, normal, hint)
                                            : DirectionInFace(Vec3d::Up(), normal);
}

// The aperture's front looks into the air, or the link is entered from behind and carries no one.
Vec3d AwayFromAirOf(const EditorScene& scene, EntityId entity, const Vec3d& normal)
{
    return scene.RoleOf(entity) == BrushRole::Volume ? normal : -normal;
}

struct FaceBasis
{
    Vec3d Right;
    Vec3d Top;
    Vec3d AwayFromAir;
};

FaceBasis RightHandedFaceBasis(const Vec3d& top, const Vec3d& awayFromAir)
{
    return { top.Cross(awayFromAir), top, awayFromAir };
}

LinkFace ExtentInBasis(std::span<const Vec3d> corners, const FaceBasis& basis)
{
    float minRight = std::numeric_limits<float>::max(), maxRight = std::numeric_limits<float>::lowest();
    float minUp = std::numeric_limits<float>::max(), maxUp = std::numeric_limits<float>::lowest();
    float depth = 0.0f;
    for (const Vec3d& corner : corners)
    {
        minRight = std::min(minRight, corner.Dot(basis.Right));
        maxRight = std::max(maxRight, corner.Dot(basis.Right));
        minUp = std::min(minUp, corner.Dot(basis.Top));
        maxUp = std::max(maxUp, corner.Dot(basis.Top));
        depth += corner.Dot(basis.AwayFromAir);
    }
    depth /= static_cast<float>(corners.size());

    LinkFace extent;
    extent.Frame = Transform3f::Identity();
    extent.Frame.Rotation = Quatf::FromBasis(basis.Right, basis.Top, basis.AwayFromAir);
    extent.Frame.Position = basis.Right * (0.5f * (minRight + maxRight)) + basis.Top * minUp
                          + basis.AwayFromAir * depth;
    extent.Width = maxRight - minRight;
    extent.Height = maxUp - minUp;
    return extent;
}
} // namespace

char LetterOfLinkEnd(DockSide end)
{
    return end == DockSide::A ? 'A' : 'B';
}

const RuntimeField& WorldLinkField(std::string_view name)
{
    const std::vector<RuntimeField>& fields = RuntimeFieldsOf<WorldLink>();
    const auto field = std::ranges::find(fields, name, &RuntimeField::Name);
    assert(field != fields.end());
    return *field;
}

void SwapWorldLinkEnds(WorldLink& link)
{
    std::swap(link.EndpointA, link.EndpointB);
    std::swap(link.ZoneA, link.ZoneB);
    link.Directions = ReversedDirections(link.Directions);
}

ApertureFit FitApertureToFace(const LinkFace& face, Vec2d halfExtents)
{
    ApertureFit fit{ .Frame = face.Frame, .HalfExtents = halfExtents };
    fit.Frame.Scale = Vec3d(1.0f, 1.0f, 1.0f);
    fit.Frame.Position += face.Frame.Up() * (face.FloorOrCeiling ? 0.5f * face.Height : halfExtents.Y);
    return fit;
}

FaceTilt TiltOf(const Vec3d& normal)
{
    if (std::abs(normal.Y) <= kLinkFaceLean)
        return FaceTilt::Upright;
    return std::hypot(normal.X, normal.Z) <= kLinkFaceLean ? FaceTilt::FloorOrCeiling : FaceTilt::Sloped;
}

std::optional<LinkFace> LinkFaceOf(const EditorScene& scene, EntityId entity, std::uint32_t face,
                                   const std::optional<Vec3d>& topHint)
{
    const BrushMesh* mesh = entity.IsValid() ? scene.TryGetBrushMesh(entity) : nullptr;
    const Transform3f* world = entity.IsValid() ? scene.TryGetWorldTransform(entity) : nullptr;
    const std::optional<FaceElement> placed =
        mesh != nullptr && world != nullptr ? MeshElements::TryGetFace(*mesh, *world, face) : std::nullopt;
    if (!placed || placed->Corners.size() < 3 || placed->Normal.SqrMagnitude() <= 0.0f)
        return std::nullopt;

    const FaceTilt tilt = TiltOf(placed->Normal);
    const Vec3d normal = NormalOf(*placed, tilt);
    const std::optional<Vec3d> top = TopOf(*placed, tilt, normal, topHint);
    if (!top)
        return std::nullopt;
    const Vec3d awayFromAir = AwayFromAirOf(scene, entity, normal);
    LinkFace linked = ExtentInBasis(placed->Corners, RightHandedFaceBasis(*top, awayFromAir));
    linked.FloorOrCeiling = tilt == FaceTilt::FloorOrCeiling;
    return linked;
}

bool TopFollowsHint(const LinkFace& face, const Vec3d& topHint)
{
    const Vec3d awayFromAir = face.Frame.Rotation.RotateVector(Vec3d::Backward());
    return face.FloorOrCeiling && DirectionInFace(topHint, awayFromAir).has_value();
}

std::array<ApertureFit, 2> FitLinkToFaces(const LinkFace& a, const LinkFace& b)
{
    const Vec2d halfExtents{ 0.5f * std::min(a.Width, b.Width), 0.5f * std::min(a.Height, b.Height) };
    return { FitApertureToFace(a, halfExtents), FitApertureToFace(b, halfExtents) };
}

void ShiftLinkedApertures(Transform3f& edited, Transform3f& partner, Vec2d offset)
{
    AffordanceHandleMath::ShiftRectangleCentre(edited, offset);
    AffordanceHandleMath::ShiftRectangleCentre(partner, Vec2d{ -offset.X, offset.Y });
}

AuthoredLinkState StateOfLink(const WorldLink& link, std::span<const ContentRiskRecord> records)
{
    for (const ContentRiskRecord& record : records)
        if (record.Kind == ContentRiskSourceKind::Link && record.SourceId == link.Id.Value
            && record.Severity == ContentRiskSeverity::Error)
            return AuthoredLinkState::Invalid;
    return NamesApertures(link) ? AuthoredLinkState::Linked : AuthoredLinkState::DemandOnly;
}

ApertureState StateOfAperture(std::span<const ApertureClaim> claims, std::span<const ContentRiskRecord> records)
{
    if (claims.empty())
        return ApertureState::Unlinked;
    if (claims.size() > 1)
        return ApertureState::Invalid;
    switch (StateOfLink(claims.front().Value, records))
    {
    case AuthoredLinkState::Linked: return ApertureState::Linked;
    case AuthoredLinkState::DemandOnly:
    case AuthoredLinkState::Invalid: return ApertureState::Invalid;
    }
    return ApertureState::Invalid;
}

LinkEnd FindLinkEnd(WorldDocument& world, ZoneId zone, PersistentEntityId aperture)
{
    LinkEnd end{ .Zone = zone, .Document = nullptr, .Entity = {} };
    if (!aperture.IsValid())
        return end;
    end.Document = world.ZoneDocument(zone);
    if (end.Document == nullptr)
        return end;
    const EditorScene& scene = end.Document->GetScene();
    const EntityId entity = scene.EntityWithPersistentId(aperture);
    if (entity.IsValid() && scene.GetRegistry().Components.HasComponent<LinkAperture>(entity))
        end.Entity = entity;
    return end;
}

std::optional<ApertureValue> ApertureValueOf(const EditorScene& scene, EntityId entity)
{
    if (!entity.IsValid())
        return std::nullopt;
    const LinkAperture* aperture = scene.GetRegistry().Components.TryGet<LinkAperture>(entity);
    const Transform3f* frame = scene.TryGetWorldTransform(entity);
    if (aperture == nullptr || frame == nullptr)
        return std::nullopt;
    return ApertureValue{ *frame, aperture->HalfExtents };
}

std::optional<ApertureValue> ApertureValueOf(const LinkEnd& end)
{
    return end.Loaded() ? ApertureValueOf(end.Document->GetScene(), end.Entity) : std::nullopt;
}

std::optional<ApertureFrame> ApertureFrameOf(const LinkEnd& end)
{
    const std::optional<ApertureValue> aperture = ApertureValueOf(end);
    if (!aperture || CheckApertureFrame(aperture->Frame, aperture->HalfExtents) != ApertureFrameFault::None)
        return std::nullopt;
    return MakeApertureFrame(aperture->Frame, aperture->HalfExtents);
}
