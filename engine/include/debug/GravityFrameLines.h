#pragma once

class ConsoleRegistry;
struct FrameUpdateContext;

// Draws which way is up for each entity whose gravity is not the world's, under `gravity.debug.draw`.
class GravityFrameLinesSystem
{
public:
    explicit GravityFrameLinesSystem(ConsoleRegistry& console);

    void FrameUpdate(FrameUpdateContext& ctx);

private:
    ConsoleRegistry& Console;
    bool Drawing = false;
};
