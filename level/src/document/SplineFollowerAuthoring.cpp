#include "document/SplineFollowerAuthoring.h"

#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/EntityReference.h"
#include "document/SplineAuthoring.h"
#include "document/WorldDocument.h"

#include <ecs/World.h>
#include <physics/components/Collider.h>
#include <physics/components/RigidBody.h>
#include <spline/SplineFollower.h>
#include <world/transform/NearestAbove.h>
#include <zone/ContentRiskRecord.h>

#include <optional>
#include <string>
#include <string_view>

namespace
{
struct Problem
{
    std::string_view Rule;
    std::string_view Message;
};

std::optional<Problem> WithItsSpline(WorldDocument& world, const World& components, EntityId entity,
                                     const SplineFollower& follower)
{
    if (!follower.Spline.Target.IsValid())
        return Problem{ "spline_follower.no_spline", "It has no spline to follow, so it stays where it is." };
    const EntityReferenceReading named = ReadEntityReference(world, PersistentEntityIdToString(follower.Spline.Target));
    if (named.State == EntityReferenceState::Missing)
        return Problem{ "spline_follower.no_spline", "The spline it followed is gone, so it stays where it is." };
    if (named.State != EntityReferenceState::Loaded)
        return std::nullopt;
    const World& there = named.Document->GetRegistry().Components;
    const std::optional<SplineForm> spline = SplineFormOf(there, named.Entity);
    if (!spline)
        return Problem{ "spline_follower.no_spline", "What it is to follow has no spline, so it stays where it is." };
    if (&there == &components
        && NearestAtOrAbove(there, named.Entity, [&](EntityId above) { return above == entity; }).IsValid())
        return Problem{ "spline_follower.carries_its_spline",
                        "Its spline is attached to it and would move with it, so it stays where it is." };
    if (follower.Facing == SplineFacing::Along && HasSharpCorner(*spline))
        return Problem{ "spline_follower.sharp_corner",
                        "It faces along a spline with a sharp corner, and turns there all at once. Round the corner with "
                        "the point's handles." };
    return std::nullopt;
}

std::optional<Problem> WithItsBody(const EditorScene& scene, const World& components, EntityId entity)
{
    if (scene.TryGetBrush(entity) != nullptr)
        return Problem{ "spline_follower.brush", "It is a brush, which becomes part of the level and cannot move." };
    if (components.TryGetIfRegistered<Collider>(entity) == nullptr)
        return std::nullopt;
    const RigidBody* body = components.TryGetIfRegistered<RigidBody>(entity);
    if (body != nullptr && body->Motion == BodyMotion::Kinematic)
        return std::nullopt;
    return Problem{ "spline_follower.not_kinematic",
                    "It is solid but not a Kinematic rigid body, so it does not carry or push what it meets." };
}
} // namespace

void ReportSplineFollowerProblems(WorldDocument& world, std::vector<ContentRiskRecord>& records)
{
    for (const EditorDocument* document : world.OpenDocuments())
    {
        const World& components = document->GetRegistry().Components;
        if (!components.IsRegistered<SplineFollower>())
            continue;
        components.ForEachComponent<SplineFollower>([&](EntityId entity, const SplineFollower& follower) {
            for (const std::optional<Problem>& problem :
                 { WithItsSpline(world, components, entity, follower), WithItsBody(document->GetScene(), components, entity) })
                if (problem)
                    records.push_back({ .Severity = ContentRiskSeverity::Warning,
                                        .Kind = ContentRiskSourceKind::Entity,
                                        .SourceId = document->GetScene().PersistentIdOf(entity).Value,
                                        .RuleId = std::string(problem->Rule),
                                        .Message = std::string(problem->Message) });
        });
    }
}
