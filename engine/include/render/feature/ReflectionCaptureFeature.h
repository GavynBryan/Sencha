#pragma once

#include <core/logging/RepeatedFailureLog.h>
#include <graphics/FrameScratchRing.h>
#include <graphics/RenderFeature.h>
#include <graphics/vulkan/ReflectionCaptureRecorder.h>
#include <render/ReflectionCaptureFrame.h>
#include <render/SceneViewContent.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

class GpuFrameScratch;
class LightBindings;
class Logger;
struct RenderFrameHealth;

// Does the frame's job for a room's picture, before the scene: draws faces of it, or puts it in its slot. Runs
// after the shadows it reads, and draws faces only when that leaves the views after it their scratch.
// docs/renderer/reflections.md.
class ReflectionCaptureFeature final : public IRenderFeature
{
public:
    // What the frame's views still to be drawn take of its scratch.
    using ScratchKeptFree = std::function<ScratchNeed(std::uint64_t uniformAlignment)>;

    ReflectionCaptureFeature(ReflectionCaptureFrame& captures, ScratchKeptFree keptFree,
                             std::shared_ptr<LightBindings> bindings);

    // What a picture is made of, in the order a view draws it.
    void SetContent(std::vector<ISceneViewContent*> content) { Content = std::move(content); }

    [[nodiscard]] RenderPhase GetPhase() const override { return RenderPhase::Offscreen; }
    [[nodiscard]] bool Setup(const RenderFeatureServices& services) override;
    void OnDraw(const RenderFrame& frame) override;
    void Teardown() override;

private:
    enum class ImageState : std::uint8_t
    {
        NotMade,
        Ready,
        Failed,
    };

    void MakeImages();
    // Whether this frame can draw its faces whole and its views after them.
    [[nodiscard]] bool CanDrawFaces() const;
    void RecordFaces(const RenderFrame& frame, std::uint32_t firstFace);
    void RecordContent(const RenderFrame& frame, const RenderViewFrame& face);
    void Publish(std::uint32_t drawn, std::uint32_t putOff);
    void LogWaiting(std::uint32_t putOff);
    void LogVolumesWithoutCube(std::uint32_t volumes);

    ReflectionCaptureFrame& Captures;
    ScratchKeptFree KeptFree;
    std::shared_ptr<LightBindings> Bindings;
    std::vector<ISceneViewContent*> Content;
    ReflectionCaptureRecorder Recorder;
    ImageState Images = ImageState::NotMade;
    const GpuFrameScratch* Scratch = nullptr;
    const RenderInstrumentation* Instrumentation = nullptr;
    const RenderFrameHealth* Health = nullptr;
    Logger* Log = nullptr;
    RepeatedFailureLog PutOffLog;
    RepeatedFailureLog VolumesWithoutCubeLog;
};
