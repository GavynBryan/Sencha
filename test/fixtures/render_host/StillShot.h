#pragma once

#include <cstdint>
#include <functional>
#include <string>

class Engine;
struct FrameUpdateContext;

// A picture of the scene, taken a fixed number of frames after all of it has arrived and followed by the
// run's exit, so a slow disk delays the picture instead of changing it.
struct StillShot
{
    // Where the PNG goes. Empty takes none and leaves the run going.
    std::string Path;
    // Frames since the level and everything the host adds to it arrived.
    std::uint64_t FramesSinceArrival = 0;
};

struct StillShotSystem
{
    StillShotSystem(Engine& engine, StillShot& shot, std::function<bool()> additionsHaveArrived);

    void FrameUpdate(FrameUpdateContext& ctx);

private:
    [[nodiscard]] bool LevelIsNotComing() const;
    void TakePicture();

    Engine* EnginePtr;
    StillShot& Shot;
    std::function<bool()> AdditionsHaveArrived;
};
