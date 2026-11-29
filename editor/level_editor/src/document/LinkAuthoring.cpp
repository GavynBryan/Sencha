#include "LinkAuthoring.h"

#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/SpaceComponents.h"
#include "document/WorldDockAuthoring.h"
#include "document/WorldDocument.h"
#include "editmodes/AffordanceHandleMath.h"

#include <zone/WorldLinkValidation.h>

#include <algorithm>
#include <utility>

namespace
{
bool NamesApertures(const WorldLink& link)
{
    return link.EndpointA.Target.IsValid() || link.EndpointB.Target.IsValid();
}
} // namespace

void SwapWorldLinkEnds(WorldLink& link)
{
    std::swap(link.EndpointA, link.EndpointB);
    std::swap(link.ZoneA, link.ZoneB);
    link.Directions = ReversedDirections(link.Directions);
}

ApertureFit FitApertureToOpening(const Transform3f& opening, Vec2d halfExtents)
{
    ApertureFit fit{ .Frame = opening, .HalfExtents = halfExtents };
    fit.Frame.Scale = Vec3d(1.0f, 1.0f, 1.0f);
    fit.Frame.Position += opening.Up() * halfExtents.Y;
    return fit;
}

std::optional<OpeningShape> OpeningShapeOf(const EditorScene& scene, EntityId entity)
{
    const Opening* opening = entity.IsValid() ? scene.GetRegistry().Components.TryGet<Opening>(entity) : nullptr;
    const Transform3f* frame = scene.TryGetWorldTransform(entity);
    if (opening == nullptr || frame == nullptr)
        return std::nullopt;
    return OpeningShape{ *frame, opening->Width, opening->Height };
}

std::array<ApertureFit, 2> FitLinkToOpenings(const OpeningShape& a, const OpeningShape& b)
{
    const Vec2d halfExtents{ 0.5f * std::min(a.Width, b.Width), 0.5f * std::min(a.Height, b.Height) };
    return { FitApertureToOpening(a.Frame, halfExtents), FitApertureToOpening(b.Frame, halfExtents) };
}

void ShiftLinkedApertures(Transform3f& edited, Transform3f& partner, Vec2d offset)
{
    AffordanceHandleMath::ShiftRectangleCentre(edited, offset);
    AffordanceHandleMath::ShiftRectangleCentre(partner, Vec2d{ -offset.X, offset.Y });
}

LinkState StateOfLink(const WorldLink& link, std::span<const ContentRiskRecord> records)
{
    bool tipsOver = false;
    for (const ContentRiskRecord& record : records)
    {
        if (record.Kind != ContentRiskSourceKind::Link || record.SourceId != link.Id.Value)
            continue;
        if (record.Severity == ContentRiskSeverity::Error)
            return LinkState::Invalid;
        tipsOver = tipsOver || record.RuleId == LinkRule::NotUpright;
    }
    if (!NamesApertures(link))
        return LinkState::DemandOnly;
    return tipsOver ? LinkState::NotUpright : LinkState::Linked;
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
    case LinkState::NotUpright: return ApertureState::NotUpright;
    case LinkState::DemandOnly:
    case LinkState::Invalid: return ApertureState::Invalid;
    }
    return ApertureState::Invalid;
}

LinkEnd FindLinkEnd(WorldDocument& world, ZoneId zone, PersistentEntityId aperture)
{
    LinkEnd end{ .Zone = zone, .Document = nullptr, .Entity = {} };
    if (!world.IsWorld() || !aperture.IsValid())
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
