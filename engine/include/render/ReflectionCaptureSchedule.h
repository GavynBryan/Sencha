#pragma once

#include <math/geometry/3d/Aabb3d.h>
#include <render/LightGpuTypes.h>
#include <render/RenderEntityKey.h>

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

struct PlacedReflectionVolume
{
    RenderEntityKey Key{};
    Aabb3d Box{};
    Vec3d CapturePoint{};
    // HashReflectedContent of this volume.
    std::uint64_t Content = 0;
};

// What a frame does for one volume's picture: draws some of its faces or, once all six are drawn, puts it in Slot.
struct ReflectionCaptureJob
{
    // As it was when its first face was drawn.
    PlacedReflectionVolume Volume{};
    std::uint32_t FirstFace = 0;
    std::uint32_t FaceCount = 0;
    std::uint32_t Slot = 0;

    [[nodiscard]] bool FillsSlot() const { return FirstFace == kReflectionCubeFaces; }
};

// A picture that surfaces in the volume can show.
struct ReflectionCube
{
    std::uint32_t Slot = 0;
    Vec3d CapturePoint{};
    // From 0 as it first appears to 1.
    float Weight = 0.0f;
};

// Views through links are drawn before the frame's job, and see the slot it fills as it was. The main view is drawn
// after it, and a job that fills a slot is never put off.
enum class ViewDrawn : std::uint8_t
{
    BeforeTheJob,
    AfterTheJob,
};

// Which volumes hold a cube slot, whose picture is taken next, and what a frame does for it.
// docs/renderer/reflections.md.
class ReflectionCaptureSchedule
{
public:
    // A holder is ranked by this much of its distance, so that two as far away do not trade a slot.
    static constexpr float kHolderDistanceScale = 0.75f;
    static constexpr float kFadeInSeconds = 0.25f;

    struct Frame
    {
        // Each once.
        std::span<const PlacedReflectionVolume> Volumes{};
        Vec3d Eye{};
        std::uint32_t FaceBudget = 1;
        float Seconds = 0.0f;
    };

    void Update(const Frame& frame);

    // Comes again next frame unless ConfirmJobDone is called.
    [[nodiscard]] const std::optional<ReflectionCaptureJob>& Job() const { return FrameJob; }
    void ConfirmJobDone();
    // For a frame that may not come to Update.
    void DropJob() { FrameJob.reset(); }

    // As a view of this frame sees it. None until the volume's first picture is confirmed to be in its slot.
    [[nodiscard]] std::optional<ReflectionCube> CubeOf(RenderEntityKey volume, ViewDrawn view) const;
    [[nodiscard]] std::uint32_t VolumesWithoutSlot() const { return WithoutSlot; }

    // Every picture is taken again, and shown until then.
    void InvalidateAll();

private:
    enum class SlotState : std::uint8_t
    {
        Free,
        AwaitingFirstPicture,
        Shown,
        ShownOutOfDate,
    };

    struct Slot
    {
        SlotState State = SlotState::Free;
        PlacedReflectionVolume Volume{};
        float Distance = 0.0f;
        // The volume as it was pictured.
        PlacedReflectionVolume Pictured{};
        // When its picture was finished, counted in pictures. 0 before the first.
        std::uint64_t PicturedAt = 0;
        float ShownSeconds = 0.0f;
    };

    enum class CaptureState : std::uint8_t
    {
        Idle,
        Drawing,
        // Something changed since its first face. It is finished, and taken again in its turn.
        DrawingOutOfDate,
    };

    struct Capture
    {
        CaptureState State = CaptureState::Idle;
        std::uint32_t Slot = 0;
        PlacedReflectionVolume Volume{};
        std::uint32_t FacesDrawn = 0;
    };

    struct Ranked
    {
        const PlacedReflectionVolume* Volume = nullptr;
        float Distance = 0.0f;
        bool HoldsSlot = false;
    };

    void RankVolumes(const Frame& frame);
    void AssignSlots();
    void MarkWhatChanged();
    void BeginNextCapture();
    void ChooseJob(std::uint32_t faceBudget);

    void Release(std::uint32_t slot);
    [[nodiscard]] static bool IsShown(const Slot& slot);
    [[nodiscard]] bool IsFilledThisFrame(std::uint32_t slot) const;
    [[nodiscard]] std::optional<std::uint32_t> SlotHeldBy(RenderEntityKey volume) const;
    [[nodiscard]] std::uint32_t FirstFreeSlot() const;

    std::array<Slot, kMaxReflectionCubes> Slots;
    Capture Current;
    std::optional<ReflectionCaptureJob> FrameJob;
    std::vector<Ranked> Ranking;
    std::uint64_t PicturesFinished = 0;
    std::uint32_t WithoutSlot = 0;
};
