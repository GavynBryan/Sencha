#include "StillShot.h"

#include <app/Engine.h>
#include <app/GameContexts.h>
#include <app/LevelChange.h>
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

StillShotSystem::StillShotSystem(Engine& engine, StillShot& shot, std::function<bool()> additionsHaveArrived)
    : EnginePtr(&engine)
    , Shot(shot)
    , AdditionsHaveArrived(std::move(additionsHaveArrived))
{
}

void StillShotSystem::FrameUpdate(FrameUpdateContext&)
{
    if (!Shot.Path.empty() && LevelIsNotComing())
        EnginePtr->RequestExit();
    if (EnginePtr->Level().Residency() != LevelResidency::Resident || !AdditionsHaveArrived())
        return;

    ++Shot.FramesSinceArrival;
    if (Shot.Path.empty())
        return;
    if (Shot.FramesSinceArrival == kPictureFrame)
        TakePicture();
    if (Shot.FramesSinceArrival == kExitFrame)
        EnginePtr->RequestExit();
}

bool StillShotSystem::LevelIsNotComing() const
{
    const LevelResidency level = EnginePtr->Level().Residency();
    return level == LevelResidency::Failed
        || (level == LevelResidency::Unloaded && !EnginePtr->LevelChanges().UnderWay());
}

void StillShotSystem::TakePicture()
{
    constexpr std::uint64_t kNextDrawnFrame = 0;
    if (!EnginePtr->Graphics().MainRenderer.CaptureFrame(Shot.Path, kNextDrawnFrame))
        EnginePtr->Logging().GetLogger<StillShotSystem>().Error("render_host.still: this surface cannot be read back");
}
