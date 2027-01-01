#pragma once

#include <vector>

class WorldDocument;
struct ContentRiskRecord;

// Warns of each follower of the open documents that will not move, or not as it is set to. One whose spline is in a zone
// that is not open is not judged.
void ReportSplineFollowerProblems(WorldDocument& world, std::vector<ContentRiskRecord>& records);
