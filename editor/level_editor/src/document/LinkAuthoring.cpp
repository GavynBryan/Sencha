#include "LinkAuthoring.h"

#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/WorldDockAuthoring.h"
#include "document/WorldDocument.h"
#include "editmodes/AffordanceHandleMath.h"
#include "meshedit/MeshElements.h"
#include "viewport/GridFrame.h"

#include <math/geometry/3d/Plane.h>
#include <zone/WorldLinkValidation.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace
{
bool NamesApertures(const WorldLink& link)
{
    return link.EndpointA.Target.IsValid() || link.EndpointB.Target.IsValid();
}

Vec3d StraightenSmallLean(const Vec3d& normal)
{
    return std::abs(normal.Y) <= kLinkFaceLean ? Vec3d{ normal.X, 0.0f, normal.Z }.Normalized() : normal;
}

// `direction` laid into the face, or nothing when it points straight through it.
std::optional<Vec3d> DirectionInFace(const Vec3d& direction, const Vec3d& normal)
{
    constexpr float kSineOfStraightThrough = 0.005f;
    const Vec3d inFace = ProjectOntoPlane(direction, normal);
    if (inFace.SqrMagnitude() <= kSineOfStraightThrough * kSineOfStraightThrough * direction.SqrMagnitude())
        return std::nullopt;
    return inFace.Normalized();
}

// Along the edge, one way or the other, that runs nearest to `direction`.
Vec3d NearestEdgeDirection(const FaceElement& face, const Vec3d& direction)
{
    Vec3d nearest = direction;
    float nearestDot = 0.0f;
    for (std::size_t i = 0; i < face.Corners.size(); ++i)
    {
        const Vec3d edge = face.Corners[(i + 1) % face.Corners.size()] - face.Corners[i];
        const std::optional<Vec3d> along = DirectionInFace(edge, face.Normal);
        const float dot = along ? along->Dot(direction) : 0.0f;
        if (std::abs(dot) > nearestDot)
        {
            nearestDot = std::abs(dot);
            nearest = dot > 0.0f ? *along : -*along;
        }
    }
    return nearest;
}

Vec3d TopOfLevelFace(const FaceElement& face, const std::optional<Vec3d>& levelFaceTop)
{
    const std::optional<Vec3d> asked = levelFaceTop ? DirectionInFace(*levelFaceTop, face.Normal) : std::nullopt;
    return NearestEdgeDirection(face, asked.value_or(GridFrame::LongestEdgeDirection(face.Corners)));
}
} // namespace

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
    fit.Frame.Position += face.Frame.Up() * (face.Level ? 0.5f * face.Height : halfExtents.Y);
    return fit;
}

std::optional<LinkFace> LinkFaceOf(const EditorScene& scene, EntityId entity, std::uint32_t face,
                                   const std::optional<Vec3d>& levelFaceTop)
{
    const BrushMesh* mesh = entity.IsValid() ? scene.TryGetBrushMesh(entity) : nullptr;
    const Transform3f* world = entity.IsValid() ? scene.TryGetWorldTransform(entity) : nullptr;
    const std::optional<FaceElement> placed =
        mesh != nullptr && world != nullptr ? MeshElements::TryGetFace(*mesh, *world, face) : std::nullopt;
    if (!placed || placed->Corners.size() < 3 || placed->Normal.SqrMagnitude() <= 0.0f)
        return std::nullopt;

    const Vec3d normal = StraightenSmallLean(placed->Normal);
    const std::optional<Vec3d> uphill = DirectionInFace(Vec3d::Up(), normal);
    const Vec3d up = uphill ? *uphill : TopOfLevelFace(*placed, levelFaceTop);
    // The aperture's front must look into the air the traveller comes from, or
    // the link is entered from behind and never carries anyone.
    const Vec3d out = scene.RoleOf(entity) == BrushRole::Volume ? normal : -normal;
    const Vec3d right = up.Cross(out);
    float minRight = std::numeric_limits<float>::max(), maxRight = std::numeric_limits<float>::lowest();
    float minUp = std::numeric_limits<float>::max(), maxUp = std::numeric_limits<float>::lowest();
    float depth = 0.0f;
    for (const Vec3d& corner : placed->Corners)
    {
        minRight = std::min(minRight, corner.Dot(right));
        maxRight = std::max(maxRight, corner.Dot(right));
        minUp = std::min(minUp, corner.Dot(up));
        maxUp = std::max(maxUp, corner.Dot(up));
        depth += corner.Dot(out);
    }
    depth /= static_cast<float>(placed->Corners.size());

    LinkFace linked;
    linked.Frame = Transform3f::Identity();
    linked.Frame.Rotation = Quatf::FromBasis(right, up, out);
    linked.Frame.Position = right * (0.5f * (minRight + maxRight)) + up * minUp + out * depth;
    linked.Width = maxRight - minRight;
    linked.Height = maxUp - minUp;
    linked.Level = !uphill.has_value();
    return linked;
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
