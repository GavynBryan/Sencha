#pragma once

#include <core/logging/RepeatedFailureLog.h>
#include <ecs/StoragePartitionId.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/Transform3d.h>
#include <render/LightGpuTypes.h>
#include <render/LightImageShadow.h>
#include <render/LinkedViewSelection.h>
#include <render/RenderEntityKey.h>
#include <render/RenderLight.h>
#include <render/ShadowResidencyTypes.h>
#include <zone/WorldPartitionIds.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

class StoragePartitionSet;
struct CameraRenderData;

// Lights carried through active links, and which of them each view draws.
// docs/renderer/linked-lights.md.

// One way light passes a link: in at the front of Near, out at the front of Far.
struct LightImageWay
{
    LinkId Link{};
    DockSide Source = DockSide::A;
    ApertureFrame Near{};
    ApertureFrame Far{};
    Transform3f Mapping{};
    StoragePartitionId SourcePartition{};
    StoragePartitionId FarPartition{};
    // The cook baked this link's Direct lights, so their images stay flagged baked.
    bool Authored = false;
};

struct LightImageKey
{
    LinkId Link{};
    DockSide Source = DockSide::A;
    RenderEntityKey Light;
    GpuLightType Type = GpuLightType::Point;

    [[nodiscard]] bool operator<(const LightImageKey& other) const;
    friend bool operator==(const LightImageKey&, const LightImageKey&) = default;
};

// What the image's shadow slot is held by: the light, and in the scope the link and the side it comes in by.
[[nodiscard]] RenderEntityKey ShadowSlotKeyOf(const LightImageKey& image);

struct LightImageCandidate
{
    LightImageKey Key;
    StoragePartitionId FarPartition{};
    ApertureFrame Far{};
    GpuLightImage Image;
    // Holds every point the image can light.
    Aabb3d Reach;
    // Set when the light casts live shadows.
    std::optional<SpotShadowRequest> Shadow = std::nullopt;
};

// `light` carried through `way`; none when its range or cone does not reach the near aperture. With `shadow`, the
// image asks for a shadow and leaves out light too steep for one.
[[nodiscard]] std::optional<LightImageCandidate> CarryLightThroughLink(
    RenderEntityKey key, const GpuLight& light, const LightImageWay& way,
    const std::optional<LightShadowSettings>& shadow = std::nullopt);

// Summed over the frame's views: one image in two views counts twice.
struct LightImageCounts
{
    std::uint32_t Candidates = 0;
    std::uint32_t Packed = 0;

    [[nodiscard]] std::uint32_t Dropped() const { return Candidates - Packed; }
};

struct LightImageReport
{
    LightImageCounts Counts;
    // The frame opens a run of frames that dropped some, or is the first after one.
    bool Started = false;
    std::optional<RepeatedFailureLog::Episode> Ended;
};

// Picks each view's images from the frame's one list of candidates. Retains storage.
class LightImageSelection
{
public:
    // Replaces the view's images with the best `budget`, at most kMaxLightImages, of the
    // candidates that can light something in it. `view` is its path, empty for the main view.
    // Appends to `shadowRequests` what those images ask, each LightIndex the image's place in `lights` and each
    // Score what its shadow is worth to this view.
    void Select(std::span<const LightImageCandidate> candidates, const StoragePartitionSet& partitions,
                const CameraRenderData& camera, LinkedViewPath view, std::uint32_t budget, RenderLightSet& lights,
                std::vector<SpotShadowRequest>* shadowRequests = nullptr);

    // After every view: remembers what each drew, for next frame's rank.
    [[nodiscard]] LightImageReport FinishFrame();

private:
    struct Ranked
    {
        std::size_t Candidate = 0;
        bool ApertureOnScreen = false;
        float LitArea = 0.0f;
        float Contribution = 0.0f;
        bool HeldLastFrame = false;

        // How much of the view a missing shadow could spoil: the light's weight times the screen it lights.
        [[nodiscard]] float ShadowScore() const { return LitArea * Contribution; }
    };
    struct Held
    {
        LinkedViewPath View{};
        LightImageKey Key;

        friend bool operator==(const Held&, const Held&) = default;
    };

    std::vector<Ranked> Ranking;
    std::vector<Held> HeldLastFrame;
    std::vector<Held> HeldThisFrame;
    LightImageCounts Counts;
    RepeatedFailureLog Drops;
};
