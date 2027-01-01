#pragma once

#include <ecs/EntityId.h>
#include <spline/SplineStops.h>

#include <vector>

class EditorScene;
class World;
class WorldDocument;
struct ContentRiskRecord;

using SplineStopList = std::vector<SplineStop>;

[[nodiscard]] SplineStopList SplineStopListOf(const World& world, EntityId spline);
void WriteSplineStops(EditorScene& scene, EntityId spline, const SplineStopList& stops);

// Warns of stops in the open documents that are on no spline.
void ReportSplineStopProblems(WorldDocument& world, std::vector<ContentRiskRecord>& records);
