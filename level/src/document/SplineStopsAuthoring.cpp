#include "document/SplineStopsAuthoring.h"

#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/WorldDocument.h"

#include <ecs/World.h>
#include <spline/Spline.h>
#include <zone/ContentRiskRecord.h>

#include <span>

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
            if (SplineCurveOf(components, entity) == nullptr)
                records.push_back({ .Severity = ContentRiskSeverity::Warning,
                                    .Kind = ContentRiskSourceKind::Entity,
                                    .SourceId = document->GetScene().PersistentIdOf(entity).Value,
                                    .RuleId = "spline_stops.no_spline",
                                    .Message = "It has stops but no spline for them to be on. Stops go on the spline's own entity." });
        });
    }
}
