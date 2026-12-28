#include "StillShot.h"

#include <app/Engine.h>
#include <app/GameContexts.h>
#include <app/LoadedLevel.h>
#include <graphics/vulkan/GraphicsServices.h>
#include <graphics/vulkan/Renderer.h>

#include <utility>

namespace
{
constexpr std::uint64_t kPictureFrame = 150;
// Later than the picture by enough that the renderer has drawn and written it.
constexpr std::uint64_t kExitFrame = 300;
} // namespace

StillShotSystem::StillShotSystem(Engine& engine, StillShot& shot, std::function<bool()> figuresHaveArrived)
    : EnginePtr(&engine)
    , Shot(shot)
    , FiguresHaveArrived(std::move(figuresHaveArrived))
{
}

void StillShotSystem::FrameUpdate(FrameUpdateContext&)
{
    const LevelResidency level = EnginePtr->Level().Residency();
    if (level == LevelResidency::Failed && !Shot.Path.empty())
        EnginePtr->RequestExit();
    if (level != LevelResidency::Resident || !FiguresHaveArrived())
        return;

    ++Shot.FramesSinceArrival;
    if (Shot.Path.empty())
        return;
    if (Shot.FramesSinceArrival == kPictureFrame)
        TakePicture();
    if (Shot.FramesSinceArrival == kExitFrame)
        EnginePtr->RequestExit();
}

void StillShotSystem::TakePicture()
{
    constexpr std::uint64_t kNextDrawnFrame = 0;
    if (!EnginePtr->Graphics().MainRenderer.CaptureFrame(Shot.Path, kNextDrawnFrame))
        EnginePtr->Logging().GetLogger<StillShotSystem>().Error("render_host.still: this surface cannot be read back");
}
