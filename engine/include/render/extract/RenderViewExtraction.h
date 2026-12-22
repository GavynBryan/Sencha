#pragma once

#include <core/logging/RepeatedFailureLog.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <graphics/RenderExtent.h>
#include <render/LinkedViewFrame.h>
#include <render/LinkedViewSelection.h>
#include <render/RenderViewFrame.h>
#include <render/RenderViewRecords.h>
#include <render/extract/LightExtractionSystem.h>
#include <render/extract/LightImageExtraction.h>
#include <render/extract/ParticleExtraction.h>
#include <render/extract/RenderExtractionSystem.h>
#include <zone/ResolvedLinks.h>

#include <array>
#include <cstddef>
#include <span>
#include <vector>

class JobSystem;
class Logger;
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
    const StraddlingMeshTable* Straddling = nullptr;
    // The frame's visible partitions, whose lights links carry; without them none is carried.
    const StoragePartitionSet* Visible = nullptr;
    std::uint32_t MaxLightImages = kMaxLightImages;
    // Zero asks for no shadow, as if no light carried through a link cast one.
    std::uint32_t MaxShadowedLightImages = kDefaultShadowedLightImages;
    // The main view's outlines, cut at the openings its meshes are cut at.
    OutlineFrame* Outlines = nullptr;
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
                      OutlineFrame* outlines, const StraddlingMeshTable* straddling);
    // The view's lights and probe volumes into a light set whose tunables are already set.
    void ExtractLights(const World& world, const StoragePartitionSet& partitions, RenderViewFrame& view,
                       ProbeVolumeSet* probes);
    void ExtractParticles(const ParticleRuntime& runtime, RenderViewFrame& view, std::uint32_t budget,
                          const TextureCache* textures, const ParticleMeshSource& meshes, JobSystem* jobs);

    // Chooses the frame's linked views against the main record, extracts each into
    // the next record of `views`, and fills `state`. Gives every view, the main one
    // included, the lights carried through links into it.
    void ExtractLinkedViews(const LinkedViewExtractInputs& inputs, RenderViewRecords& views, LinkedViewFrame& state,
                            SkinnedPoseFrameData* poses);

    // The frame of a world that resolves no links: only the main view, no inputs read.
    void EndWithoutLinkedViews(RenderViewRecords& views, LinkedViewFrame& state);

    // The light images of the last ExtractLinkedViews, over every view.
    [[nodiscard]] const LightImageCounts& LightImagesExtracted() const { return ImageCounts; }

    // Openings the last ExtractLinkedViews left closed for want of a cut, over every view.
    [[nodiscard]] std::uint32_t OpeningsClosed() const { return ClosedCount; }

    // The partitions the last call extracted linked view `slot` from.
    [[nodiscard]] const StoragePartitionSet& PartitionsOf(std::size_t slot) const { return Partitions[slot]; }

private:
    // The lights the frame's links carry. Empty, and nothing walked, when no link is set to carry them.
    [[nodiscard]] std::span<const LightImageCandidate> GatherLightImages(const LinkedViewExtractInputs& inputs,
                                                                         float shadowSoftness);
    void FinishLightImages();
    // Cuts each opening out of the meshes it touches in the view that draws the opening's
    // surface, so no view has a hole without a surface over it. Returns how many flat openings
    // are closed: past kMaxOpeningCuts, their surface is not drawn and their wall stays whole.
    [[nodiscard]] std::uint32_t CutOpenings(RenderViewRecords& views, const LinkedViewFrame& state,
                                            OutlineFrame* outlines);
    void CutOpeningsWithViews(RenderViewRecords& views, const LinkedViewFrame& state);
    [[nodiscard]] std::uint32_t CutFlatOpenings(RenderViewRecords& views);
    void CutOutlines(const RenderViewFrame& main, const LinkedViewFrame& state, OutlineFrame& outlines);
    // Closes the period of the light image and closed opening reports, as a frame with no links does.
    void EndFailureReports();
    void ReportClosedOpenings(std::uint32_t closed);

    Logger* Log = nullptr;
    RenderExtractionSystem Meshes;
    LightExtractionSystem Lights;
    ParticleExtractor Particles;
    LinkedViewSelection Selection;
    LightImageExtraction LinkedLights;
    LightImageSelection LightImages;
    LightImageCounts ImageCounts;
    std::uint32_t ClosedCount = 0;
    RepeatedFailureLog ClosedOpenings;
    // Reused by CutOutlines: the openings cut out of the main view's meshes.
    std::vector<ApertureFrame> MainOpenings;
    // Set by a frame with links, so the first without any ends the reports it left open.
    bool FailureEpisodesMayBeOpen = false;
    std::array<StoragePartitionSet, kMaxLinkedViews> Partitions;
};
