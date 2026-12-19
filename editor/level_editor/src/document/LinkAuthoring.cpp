#include "LinkAuthoring.h"

#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/WorldDockAuthoring.h"
#include "document/WorldDocument.h"
#include "editmodes/AffordanceHandleMath.h"
#include "meshedit/MeshElements.h"

#include <core/metadata/RuntimeSchema.h>
#include <zone/WorldLinkValidation.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>
#include <utility>

namespace
{
bool NamesApertures(const WorldLink& link)
{
    return link.EndpointA.Target.IsValid() || link.EndpointB.Target.IsValid();
}
} // namespace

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

ApertureFit FitApertureToFace(const Transform3f& face, Vec2d halfExtents)
{
    ApertureFit fit{ .Frame = face, .HalfExtents = halfExtents };
    fit.Frame.Scale = Vec3d(1.0f, 1.0f, 1.0f);
    fit.Frame.Position += face.Up() * halfExtents.Y;
    return fit;
}

LinkFaceResult LinkFaceOf(const EditorScene& scene, EntityId entity, std::uint32_t face)
{
    const BrushMesh* mesh = entity.IsValid() ? scene.TryGetBrushMesh(entity) : nullptr;
    const Transform3f* world = entity.IsValid() ? scene.TryGetWorldTransform(entity) : nullptr;
    const std::optional<FaceElement> placed =
        mesh != nullptr && world != nullptr ? MeshElements::TryGetFace(*mesh, *world, face) : std::nullopt;
    if (!placed || placed->Corners.size() < 3 || placed->Normal.SqrMagnitude() <= 0.0f)
        return { std::nullopt, LinkFaceStatus::NoFace };
    if (std::abs(placed->Normal.Y) > kLinkFaceLean)
        return { std::nullopt, LinkFaceStatus::NotUpright };

    // Level, so the frame is exactly upright and the link's mapping keeps up pointing up.
    const Vec3d up{ 0.0f, 1.0f, 0.0f };
    const Vec3d level = Vec3d{ placed->Normal.X, 0.0f, placed->Normal.Z }.Normalized();
    // The aperture's front must look into the air the traveller comes from, or
    // the link is entered from behind and never carries anyone.
    const Vec3d out = scene.RoleOf(entity) == BrushRole::Volume ? level : -level;
    const Vec3d right = up.Cross(out);
    float minRight = std::numeric_limits<float>::max(), maxRight = std::numeric_limits<float>::lowest();
    float minUp = std::numeric_limits<float>::max(), maxUp = std::numeric_limits<float>::lowest();
    float depth = 0.0f;
    for (const Vec3d& corner : placed->Corners)
    {
        minRight = std::min(minRight, corner.Dot(right));
        maxRight = std::max(maxRight, corner.Dot(right));
        minUp = std::min(minUp, corner.Y);
        maxUp = std::max(maxUp, corner.Y);
        depth += corner.Dot(out);
    }
    depth /= static_cast<float>(placed->Corners.size());

    LinkFace linked;
    linked.Frame = Transform3f::Identity();
    linked.Frame.Rotation = Quatf::FromBasis(right, up, out);
    linked.Frame.Position = right * (0.5f * (minRight + maxRight)) + up * minUp + out * depth;
    linked.Width = maxRight - minRight;
    linked.Height = maxUp - minUp;
    return { linked, LinkFaceStatus::Ok };
}

std::array<ApertureFit, 2> FitLinkToFaces(const LinkFace& a, const LinkFace& b)
{
    const Vec2d halfExtents{ 0.5f * std::min(a.Width, b.Width), 0.5f * std::min(a.Height, b.Height) };
    return { FitApertureToFace(a.Frame, halfExtents), FitApertureToFace(b.Frame, halfExtents) };
}

void ShiftLinkedApertures(Transform3f& edited, Transform3f& partner, Vec2d offset)
{
    AffordanceHandleMath::ShiftRectangleCentre(edited, offset);
    AffordanceHandleMath::ShiftRectangleCentre(partner, Vec2d{ -offset.X, offset.Y });
}

LinkState StateOfLink(const WorldLink& link, std::span<const ContentRiskRecord> records)
{
    for (const ContentRiskRecord& record : records)
        if (record.Kind == ContentRiskSourceKind::Link && record.SourceId == link.Id.Value
            && record.Severity == ContentRiskSeverity::Error)
            return LinkState::Invalid;
    return NamesApertures(link) ? LinkState::Linked : LinkState::DemandOnly;
}

ApertureState StateOfAperture(std::span<const ApertureClaim> claims, std::span<const ContentRiskRecord> records)
{
    if (claims.empty())
        return ApertureState::Unlinked;
    if (claims.size() > 1)
        return ApertureState::Invalid;
    switch (StateOfLink(claims.front().Value, records))
    {
    case LinkState::Linked: return ApertureState::Linked;
    case LinkState::DemandOnly:
    case LinkState::Invalid: return ApertureState::Invalid;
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
