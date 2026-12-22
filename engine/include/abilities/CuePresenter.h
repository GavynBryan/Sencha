#pragma once

#include <abilities/CueOccurrence.h>
#include <abilities/CuePresentationLibrary.h>
#include <authored/AuthoredValue.h>
#include <authored/VerbInvocation.h>
#include <ecs/EntityId.h>
#include <gameplay_tags/GameplayTagId.h>

#include <cstdint>
#include <span>
#include <vector>

class PhysicsWorld;
class VerbDispatcher;
class World;

// Runs the verbs that content presents a cue with, for whatever made the cue happen: an ability, a
// fluid's surface. Made for one tick and dropped.
class CuePresenter
{
public:
    // `physics` finds the surface of an occurrence that has no SurfaceKind; without it, there is none.
    CuePresenter(const World& world, const CuePresentationLibrary& library, VerbDispatcher& verbs, std::uint64_t tick,
                 const PhysicsWorld* physics = nullptr)
        : Entities(world)
        , Library(library)
        , Verbs(verbs)
        , Tick(tick)
        , Physics(physics)
    {
    }

    // The verbs `cue`'s presentation runs for each occurrence; none when nothing presents it.
    void Once(GameplayTagId cue, const CueOccurrence& occurrence);

    // What `binding` reads from `occurrence`, until the next call.
    [[nodiscard]] std::span<const AuthoredValue> InputsOf(const CompiledVerbBinding& binding,
                                                          const CueOccurrence& occurrence);
    [[nodiscard]] VerbInvocationSource Source(EntityId actor) const;

private:
    void Run(std::span<const CompiledVerbBinding> bindings, const CueOccurrence& occurrence);
    void OnSurface(std::span<const std::vector<CuePresentationLibrary::SurfaceRow>> lists,
                   const CueOccurrence& occurrence);
    [[nodiscard]] GameplayTagId SurfaceAt(const CueOccurrence& occurrence) const;

    const World& Entities;
    const CuePresentationLibrary& Library;
    VerbDispatcher& Verbs;
    std::uint64_t Tick;
    const PhysicsWorld* Physics;
    std::vector<AuthoredValue> Inputs;
};
