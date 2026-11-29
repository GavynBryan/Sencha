#include "LinkAuthoring.h"

#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/EntityBranches.h"
#include "document/WorldDockAuthoring.h"
#include "document/WorldDocument.h"
#include "editmodes/AffordanceHandleMath.h"

#include <algorithm>
#include <utility>

namespace
{
constexpr std::string_view kNotUprightRule = "partition.link.not_upright";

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
        tipsOver = tipsOver || record.RuleId == kNotUprightRule;
    }
    if (!NamesApertures(link))
        return LinkState::DemandOnly;
    return tipsOver ? LinkState::NotUpright : LinkState::Linked;
}

std::vector<ApertureClaim> ClaimsOn(WorldDocument& world, PersistentEntityId aperture)
{
    std::vector<ApertureClaim> claims;
    if (!world.IsWorld() || !aperture.IsValid())
        return claims;
    const EditorScene& scene = world.WorldSceneDocument().GetScene();
    const World& components = scene.GetRegistry().Components;
    for (const EntityId entity : scene.GetAllEntities())
    {
        const WorldLink* link = components.TryGet<WorldLink>(entity);
        if (link == nullptr)
            continue;
        if (link->EndpointA.Target == aperture)
            claims.push_back({ .Link = entity, .Value = *link, .IsEndB = false });
        else if (link->EndpointB.Target == aperture)
            claims.push_back({ .Link = entity, .Value = *link, .IsEndB = true });
    }
    return claims;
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

bool IsApertureClaimed(const EditorScene& worldScene, PersistentEntityId aperture)
{
    const World& components = worldScene.GetRegistry().Components;
    return std::ranges::any_of(worldScene.GetAllEntities(), [&](EntityId entity) {
        const WorldLink* link = components.TryGet<WorldLink>(entity);
        return link != nullptr && (link->EndpointA.Target == aperture || link->EndpointB.Target == aperture);
    });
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

ZoneId ZoneHolding(WorldDocument& world, const EditorDocument& document)
{
    ZoneId holding;
    world.VisitOpenZones([&](ZoneId zone, EditorDocument& open, const ZoneViewState&) {
        if (&open == &document)
            holding = zone;
    });
    return holding;
}

bool CopiesClaimApertures(const EditorScene& scene, std::span<const EntityId> sources)
{
    const World& components = scene.GetRegistry().Components;
    return std::ranges::any_of(CollectBranches(scene, sources), [&](EntityId entity) {
        const WorldLink* link = components.TryGet<WorldLink>(entity);
        return link != nullptr && NamesApertures(*link);
    });
}
