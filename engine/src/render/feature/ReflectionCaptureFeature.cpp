#include <render/feature/ReflectionCaptureFeature.h>

#include <core/logging/LoggingProvider.h>
#include <graphics/GpuFrameScratch.h>
#include <graphics/RenderFrameHealth.h>
#include <profiling/RenderStats.h>
#include <render/ViewScratchNeeds.h>
#include <render/pass/LightBindings.h>

ReflectionCaptureFeature::ReflectionCaptureFeature(ReflectionCaptureFrame& captures, ScratchKeptFree keptFree,
                                                   std::shared_ptr<LightBindings> bindings)
    : Captures(captures)
    , KeptFree(std::move(keptFree))
    , Bindings(std::move(bindings))
{
}

bool ReflectionCaptureFeature::Setup(const RenderFeatureServices& services)
{
    Scratch = services.Scratch;
    Instrumentation = services.Instrumentation;
    Health = services.Backend->Health;
    Log = services.Logging != nullptr ? &services.Logging->GetLogger<ReflectionCaptureFeature>() : nullptr;
    Recorder.Setup(*services.Backend);
    // The bindings' cubes are new and empty. Not on teardown: the pipeline that owns the frame may be gone by then.
    Captures = {};
    return true;
}

void ReflectionCaptureFeature::MakeImages()
{
    if (Images != ImageState::NotMade)
        return;
    const bool made = Bindings->CreateReflectionCubes() && Recorder.CreateImages(Bindings->GetReflectionCubes());
    Images = made ? ImageState::Ready : ImageState::Failed;
    if (Images == ImageState::Failed && Log != nullptr)
        Log->Warn("The images reflections are pictured in could not be made; surfaces reflect no room");
}

bool ReflectionCaptureFeature::CanDrawFaces() const
{
    // The shadows of this frame may not be whole, and a picture of them would stay until something else changed.
    if (Health->ShadowCastersDropped != 0 || Scratch->GetFailedAllocationCount() != 0)
        return false;
    const std::uint64_t alignment = Scratch->GetUniformAlignment();
    return FitsBeside(Scratch->Room(), KeptFree(alignment), Captures.Faces(), alignment);
}

void ReflectionCaptureFeature::OnDraw(const RenderFrame& frame)
{
    if (!Captures.Schedule.Job())
        return Publish(0, 0);
    MakeImages();
    if (Images == ImageState::Failed)
        return Publish(0, 0);

    const ReflectionCaptureJob job = *Captures.Schedule.Job();
    if (!job.FillsSlot() && !CanDrawFaces())
        return Publish(0, job.FaceCount);

    BeginGpuScope(frame, GpuScope::Reflections);
    if (job.FillsSlot())
        Recorder.BlurIntoSlot(frame.Backend->Cmd, job.Slot);
    else
        RecordFaces(frame, job.FirstFace);
    EndGpuScope(frame, GpuScope::Reflections);
    Captures.Schedule.ConfirmJobDone();
    Publish(job.FaceCount, 0);
}

void ReflectionCaptureFeature::RecordFaces(const RenderFrame& frame, std::uint32_t firstFace)
{
    std::uint32_t cubeFace = firstFace;
    for (const RenderViewFrame& face : Captures.Faces())
        Recorder.RecordFace(*frame.Backend, cubeFace++, [&](const FrameContext& context) {
            RenderFrame inner = frame;
            inner.Backend = &context;
            RecordContent(inner, face);
        });
}

void ReflectionCaptureFeature::RecordContent(const RenderFrame& frame, const RenderViewFrame& face)
{
    SceneViewDraws draws;
    for (ISceneViewContent* content : Content)
        content->RecordView(frame, kNoRenderRecord, face, draws);
}

void ReflectionCaptureFeature::Publish(std::uint32_t drawn, std::uint32_t putOff)
{
    const std::uint32_t volumesWithoutCube = Captures.Schedule.VolumesWithoutSlot();
    LogWaiting(putOff);
    LogVolumesWithoutCube(volumesWithoutCube);
    if (Instrumentation == nullptr || Instrumentation->Stats == nullptr)
        return;
    Instrumentation->Stats->ReflectionFacesDrawn = drawn;
    Instrumentation->Stats->ReflectionFacesPutOff = putOff;
    Instrumentation->Stats->ReflectionVolumesWithoutCube = volumesWithoutCube;
}

void ReflectionCaptureFeature::LogWaiting(std::uint32_t putOff)
{
    const RepeatedFailureLog::Report report = PutOffLog.EndPeriod(putOff);
    if (Log == nullptr)
        return;
    if (report.Started)
        Log->Warn("Reflections wait: the frame has no scratch left over for their pictures, or dropped shadows "
                  "they would show; counting until they are drawn");
    if (report.Ended.has_value())
        Log->Info("Reflections are drawn again after {} frames of waiting", report.Ended->Periods);
}

void ReflectionCaptureFeature::LogVolumesWithoutCube(std::uint32_t volumes)
{
    const RepeatedFailureLog::Report report = VolumesWithoutCubeLog.EndPeriod(volumes);
    if (Log == nullptr)
        return;
    if (report.Started)
        Log->Warn("Reflection volumes without a picture: {} past the {} nearest the camera; counting until none are",
                  volumes, kMaxReflectionCubes);
    if (report.Ended.has_value())
        Log->Info("Every reflection volume has a picture again after {} frames", report.Ended->Periods);
}

void ReflectionCaptureFeature::Teardown()
{
    Recorder.Teardown();
    Images = ImageState::NotMade;
}
