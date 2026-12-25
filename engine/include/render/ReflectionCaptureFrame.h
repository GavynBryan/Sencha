#pragma once

#include <render/RenderViewFrame.h>
#include <render/ReflectionCaptureSchedule.h>

#include <cstddef>
#include <span>
#include <vector>

// The pictures of rooms as extraction leaves them for the frame's recording.
class ReflectionCaptureFrame
{
public:
    ReflectionCaptureSchedule Schedule;

    // Drops the last frame's job and faces, in case this one does not come to extracting its own.
    void BeginFrame()
    {
        Schedule.DropJob();
        FaceCount = 0;
    }

    // The next view, emptied; its storage is an earlier frame's.
    [[nodiscard]] RenderViewFrame& AddFace()
    {
        if (FaceCount == FaceViews.size())
            FaceViews.emplace_back();
        RenderViewFrame& face = FaceViews[FaceCount++];
        face.Reset();
        return face;
    }

    // One for each face of Schedule.Job(), from its first.
    [[nodiscard]] std::span<const RenderViewFrame> Faces() const { return std::span(FaceViews).first(FaceCount); }

private:
    // None until a room is pictured.
    std::vector<RenderViewFrame> FaceViews;
    std::size_t FaceCount = 0;
};
