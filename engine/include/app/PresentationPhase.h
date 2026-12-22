#pragma once

class EngineSchedule;
class RuntimeFrameLoop;
class StoragePartitionSet;
class World;
struct EngineConfig;
struct PresentedFrame;
struct RenderExtent;
struct RenderExtractContext;

const PresentedFrame& RunPresentationPhase(EngineSchedule& schedule,
                                           EngineConfig& config,
                                           RuntimeFrameLoop& runtime,
                                           World& world,
                                           const StoragePartitionSet& visible,
                                           RenderExtent extent);

// Draws `extract.Partitions` as they are presented: propagates them, runs the extraction systems, then takes the
// leans off what hangs below a leaning body, so that no tick reads one.
void RunExtractionPhase(EngineSchedule& schedule, RenderExtractContext& extract);
