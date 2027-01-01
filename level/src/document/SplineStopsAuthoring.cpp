#include "document/SplineStopsAuthoring.h"

#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/WorldDocument.h"

#include <ecs/World.h>
#include <spline/Spline.h>
#include <zone/ContentRiskRecord.h>

#include <algorithm>
#include <cstddef>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace
{
struct Problem
{
    std::string_view Rule;
    std::string Message;
};

std::optional<Problem> ProblemOf(const World& components, EntityId entity)
{
    constexpr double kOnePlace = 1e-3; // metres, as SplineRoute takes two places for one
    const CubicSpline* curve = SplineCurveOf(components, entity);
    if (curve == nullptr)
        return Problem{ "spline_stops.no_spline",
                        "It has stops but no spline for them to be on. Stops go on the spline's own entity." };
    std::vector<std::pair<double, std::string_view>> places;
    for (const SplineStop& stop : SplineStopsOf(components, entity))
        places.emplace_back(curve->DistanceNearest(stop.Position), stop.Key);
    std::ranges::sort(places);
    for (std::size_t i = 1; i < places.size(); ++i)
        if (places[i].first - places[i - 1].first <= kOnePlace)
            return Problem{ "spline_stops.one_place",
                            std::format("The stops {} and {} are at one place, and a follower waits there for only one of them.",
                                        places[i - 1].second, places[i].second) };
    return std::nullopt;
}
} // namespace

SplineStopList SplineStopListOf(const World& world, EntityId spline)
{
    const std::span<const SplineStop> stops = SplineStopsOf(world, spline);
    return { stops.begin(), stops.end() };
}

void WriteSplineStops(EditorScene& scene, EntityId spline, const SplineStopList& stops)
{
    SetSplineStops(scene.GetRegistry().Components, spline, stops);
}

void ReportSplineStopProblems(WorldDocument& world, std::vector<ContentRiskRecord>& records)
{
    for (const EditorDocument* document : world.OpenDocuments())
    {
        const World& components = document->GetRegistry().Components;
        if (!components.IsRegistered<SplineStops>())
            continue;
        components.ForEachComponent<SplineStops>([&](EntityId entity, const SplineStops&) {
            if (const std::optional<Problem> problem = ProblemOf(components, entity))
                records.push_back({ .Severity = ContentRiskSeverity::Warning,
                                    .Kind = ContentRiskSourceKind::Entity,
                                    .SourceId = document->GetScene().PersistentIdOf(entity).Value,
                                    .RuleId = std::string(problem->Rule),
                                    .Message = problem->Message });
        });
    }
}
