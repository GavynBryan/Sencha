#pragma once

#include <graphics/vulkan/GpuTimestampPool.h>
#include <profiling/RenderCapture.h>

#include <memory>
#include <string>

// What the engine keeps for render profiling (docs/renderer/instrumentation.md).
struct RenderProfilingStores
{
    RenderCapture Capture;
    // Where the capture is written at shutdown, when it is named: render.capture.output.
    std::string CaptureOutputPath;
    // Made with graphics, and destroyed in Shutdown while the device is alive.
    std::unique_ptr<GpuTimestampPool> GpuTimestamps;
};
