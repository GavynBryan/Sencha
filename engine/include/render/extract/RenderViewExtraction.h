#pragma once

#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <graphics/RenderExtent.h>
#include <render/LinkedViewFrame.h>
#include <render/LinkedViewSelection.h>
#include <render/RenderViewFrame.h>
#include <render/extract/LightExtractionSystem.h>
#include <render/extract/ParticleExtraction.h>
#include <render/extract/RenderExtractionSystem.h>
#include <zone/ResolvedLinks.h>

#include <array>
#include <cstddef>
#include <span>

class JobSystem;
class Logger;
class PhysicsQueries;
struct OutlineFrame;
class ParticleRuntime;
class ProbeVolumeSet;
class TextureCache;

// What one frame's linked views are chosen and extracted from.
struct LinkedViewExtractInputs
{
    const World& Entities;
    std::span<const ResolvedLink> Active{};
    std::span<const WaitingLinkEnd> Waiting{};
    RenderExtractCaches Caches;
    double InterpolationAlpha = 1.0;
    RenderExtent Extent{};
    LinkedViewSettings Settings{};
    float Scale = 1.0f;
    const ParticleRuntime* Particles = nullptr;
    ParticleBudgets ParticleBudget{};
    const ParticleMeshSource* ParticleMeshes = nullptr;
    JobSystem* Jobs = nullptr;
    ProbeVolumeSet* Probes = nullptr;
    // The level's collision and the partitions the frame draws; with both, a request
    // the main view cannot see ranks last.
    const PhysicsQueries* Physics = nullptr;
    const StoragePartitionSet* Visible = nullptr;
};

// Fills a frame's view records from the World, one record per camera: the main
// view's queue, lights and particles, and each linked view the frame chooses.
// Needs no device. docs/renderer/linked-views.md, "Extracting a view".
class RenderViewExtraction
{
public:
    explicit RenderViewExtraction(Logger* log = nullptr);

    void ExtractQueue(const World& world, const StoragePartitionSet& partitions, const RenderExtractCaches& caches,
                      double interpolationAlpha, RenderViewFrame& view, SkinnedPoseFrameData* poses,
                      OutlineFrame* outlines);
    // The view's lights and probe volumes into a light set whose tunables are already set.
    void ExtractLights(const World& world, const StoragePartitionSet& partitions, RenderViewFrame& view,
                       ProbeVolumeSet* probes);
    void ExtractParticles(const ParticleRuntime& runtime, RenderViewFrame& view, std::uint32_t budget,
                          const TextureCache* textures, const ParticleMeshSource& meshes, JobSystem* jobs);

    // Chooses the frame's linked views against the main record (`views[0]`),
    // extracts each into the next record, and fills `state`. Returns how many
    // records are in use: one when no view is drawn.
    [[nodiscard]] std::size_t ExtractLinkedViews(const LinkedViewExtractInputs& inputs, std::span<RenderViewFrame> views,
                                                 LinkedViewFrame& state, SkinnedPoseFrameData* poses);

    // The frame of a world that resolves no links: only the main view, no inputs read.
    [[nodiscard]] static std::size_t EndWithoutLinkedViews(LinkedViewFrame& state);

    // The partitions the last call extracted linked view `slot` from.
    [[nodiscard]] const StoragePartitionSet& PartitionsOf(std::size_t slot) const { return Partitions[slot]; }

private:
    RenderExtractionSystem Meshes;
    LightExtractionSystem Lights;
    ParticleExtractor Particles;
    LinkedViewSelection Selection;
    std::array<StoragePartitionSet, kMaxLinkedViews> Partitions;
};
