#pragma once

#include <app/Engine.h>
#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <core/config/EngineConfig.h>
#include <jobs/AsyncTaskQueue.h>

// The engine's background tasks, run on the frame that finds them waiting and committed on the next. A level then arrives
// after the same number of frames however busy the machine is, so a run may count on it.
class TasksOnTheFrame
{
public:
    static void Configure(EngineRuntimeConfig& config)
    {
        config.AsyncTaskThreadCount = 0;
        config.AsyncCommitBudgetMs = 0.0; // a budget is wall time, so commits would depend on the machine
    }

    static void Register(Engine& engine) { engine.Schedule().Register<TasksOnTheFrame>().Host = &engine; }

    void FrameUpdate(FrameUpdateContext&) { (void)Host->Tasks().PumpWork(); }

private:
    Engine* Host = nullptr;
};
