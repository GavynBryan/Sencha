#pragma once

#include <core/json/JsonValue.h>

#include <csignal>
#include <optional>
#include <string>
#include <vector>

struct EngineRuntimeConfig
{
    double FixedTickRate = 60.0;
    double TargetFps = 0.0;
    double ResizeSettleSeconds = 0.10;

    // Catch-up bounds for the fixed-tick accumulator. A frame that spans a long
    // stall (breakpoint, window drag, disk hitch) would otherwise owe more
    // simulation than it can afford, and running it all makes the next frame
    // later still. MaxFixedTicksPerFrame caps the ticks one frame may run and
    // MaxFrameWallDeltaSeconds caps the elapsed time it may claim; the excess
    // is dropped, so simulated time falls behind wall time instead of
    // spiralling. Dropped ticks are reported per frame.
    int MaxFixedTicksPerFrame = 4;
    double MaxFrameWallDeltaSeconds = 0.25;

    // Wall-time budget for async-task commits per frame (the
    // FramePhase::DrainAsyncTasks drain). 0.0 = unbudgeted, matching the
    // TargetFps convention. The first ready commit always runs regardless,
    // so completions can never starve — see AsyncDrainBudget.
    double AsyncCommitBudgetMs = 2.0;

    // Frame-lane job pool size. -1 = auto (hardware_concurrency - 2, the
    // JobSystem default). 0 = single-threaded: every job runs on
    // the calling thread in index order — the engine-wide switch for
    // bisecting threading bugs and for deterministic runs. Positive values
    // pin an explicit worker count.
    int JobWorkerCount = -1;

    // Async-lane task threads (IO, decode, detached zone builds). The default
    // serves room-scale streaming (one room in flight at a time); open-world
    // streaming with several chunks in flight raises it. Must be >= 1: the
    // engine never pumps work inline, so zero threads would strand every load.
    int AsyncTaskThreadCount = 1;

    // World partition streaming policy (WorldPartitionRuntime). HopCount is the
    // neighbor graph distance kept resident around the focus zone; LingerSeconds is
    // how long an undemanded zone stays attached before DestroyZone; ResidentZoneCap
    // bounds the demand set (focus and pins may exceed it; see the policy spec).
    int    StreamingHopCount = 1;
    double StreamingLingerSeconds = 3.0;
    int    StreamingResidentZoneCap = 8;
    // Preloaded (non-focus) zones render and carry static collision so a
    // doorway reads as real space and the threshold crossing lands on resident
    // colliders. Those within NeighborLogicHops of the focus also think (0 =
    // only the focus); audio stays off until entry. Radius adds
    // proximity-based demand from the focus position (0 = graph hops only).
    bool   StreamingNeighborVisible = true;
    bool   StreamingNeighborPhysics = true;
    int    StreamingNeighborLogicHops = 1;
    double StreamingRadius = 0.0;

    // Rebuild the transform propagation order every sweep instead of only when
    // the hierarchy changes. Off by default and never a fast path: it exists so a
    // suspected stale-transform bug can be tested against scoped invalidation in
    // one step, since under-invalidation shows up as a wrong transform rather
    // than a crash.
    bool TransformForceFullPropagation = false;

    // Whether somebody is playing in this process, as opposed to whether this
    // process can draw. A dedicated host answers no: the authority simulates
    // every pawn, but none of them is a player sitting at this machine, so
    // nothing here should provision one, possess it, or point a camera at it.
    //
    // Deliberately its own fact rather than read off the graphics services. The
    // two coincide for a dedicated host and for a windowed client, and they
    // come apart in configurations that already exist -- a scripted client
    // drives a player with nothing on screen, and an observer process could
    // draw a world it has no player in. A launch configuration is free to set
    // both; neither is allowed to mean the other.
    bool HasLocalPlayer = true;

    // Whether this process is an application a player sits in front of: it
    // composes the pause shell and reads the shell's Back action. An editor, a
    // tool, a test host or a headless server is not one, and says so. Console
    // tunables and player-setting cvars exist regardless -- they are the
    // console's, not the shell's -- and so does the engine's built-in content.
    bool ApplicationShell = true;

    // The content roots this process mounts, resolved against the working
    // directory. Each root's `.cooked` sibling is its cook cache; a root names
    // the authored directory and the pair is mounted together.
    //
    // Ordered: a path registered by an earlier root is not replaced by a later
    // one, so the first root that claims a virtual path owns it.
    std::vector<std::string> ContentRoots{ "assets" };

    // Empty keeps saves in memory for the session: docs/gameplay/saves.md, "The file".
    std::string SavesRoot;

    // A flag the process host raises when it is told to stop -- a signal it
    // caught, most often. Null when nothing outside the engine can ask.
    //
    // Signals are process-wide and an engine is not a process: several engines
    // can run in one, and installing handlers from any of their lifetimes would
    // leave whichever exits last restoring state it does not own. So the host
    // catches and the engine reads, which is also why this is a plain flag and
    // not a callback: it is written from a signal handler.
    const volatile std::sig_atomic_t* HostExitFlag = nullptr;
};

struct RuntimeConfigError
{
    std::string Message;
};

std::optional<EngineRuntimeConfig> DeserializeRuntimeConfig(
    const JsonValue& root,
    RuntimeConfigError* error = nullptr);
