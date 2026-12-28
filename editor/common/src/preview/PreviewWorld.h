#pragma once

#include "preview/PreviewSchedule.h"

#include <authored/AuthoredQueryDispatcher.h>
#include <authored/VerbDispatcher.h>
#include <ecs/World.h>
#include <time/SimClock.h>

#include <cstdint>
#include <functional>
#include <memory>

class EngineVocabularyBindings;
struct RuntimeAssets;

// A private World that knows every component and every name the project's content may use, with nothing in it
// and nobody behind its verbs and queries yet. See docs/editor/fixed-tick-preview.md.
class PreviewWorld
{
public:
    // `vocabulary` as GameVocabularyOf gives it; it may be empty.
    PreviewWorld(RuntimeAssets& assets, const std::function<void(World&)>& vocabulary, double tickRate);
    ~PreviewWorld();

    PreviewWorld(const PreviewWorld&) = delete;
    PreviewWorld& operator=(const PreviewWorld&) = delete;

    [[nodiscard]] World& Entities() { return Simulated; }
    [[nodiscard]] const World& Entities() const { return Simulated; }
    [[nodiscard]] const FixedSimulationLoop& Clock() const { return Ticks; }
    [[nodiscard]] VerbDispatcher& Verbs() { return *Operations; }
    [[nodiscard]] AuthoredQueryDispatcher& Queries() { return *Questions; }
    // Whoever registers systems starts them with Init.
    [[nodiscard]] EngineSchedule& Systems() { return Schedule.Systems; }

    // Puts the engine's own operations behind the verbs they need nothing else for.
    EngineVocabularyBindings& BindEngineOperations();

    // The clock at `tick`, which is not before the last: for what is done in it before its logic runs.
    void AdvanceTo(std::uint64_t tick);
    // The logic of `tick`, where AdvanceTo goes first; then RunPhysics is of that same tick.
    void RunLogic(std::uint64_t tick);
    void RunPhysics();

private:
    // Members go from the last to the first: the bindings go before the physics the schedule owns, the schedule before
    // the dispatchers it holds, and all of them before the World.
    World Simulated;
    FixedSimulationLoop Ticks;
    std::unique_ptr<VerbDispatcher> Operations;
    std::unique_ptr<AuthoredQueryDispatcher> Questions;
    PreviewSchedule Schedule;
    std::unique_ptr<EngineVocabularyBindings> Bindings;
};
