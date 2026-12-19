#pragma once

#include <authored/AuthoredValue.h>
#include <authored/VerbInvocation.h>
#include <ecs/EntityId.h>
#include <gameplay_tags/GameplayTagId.h>
#include <math/Vec.h>

#include <cstdint>
#include <span>
#include <vector>

class CuePresentationLibrary;
struct CompiledVerbBinding;
class VerbDispatcher;

// One time a cue happened, as the bindings presenting it read it: a member for each of
// kCuePresentationPorts.
struct CueOccurrence
{
    EntityId Actor{};
    EntityId Target{};
    Vec3d Point = Vec3d::Zero();
    Vec3d Normal = Vec3d::Zero();
    std::int64_t Seed = 0;
    std::int64_t Count = 1;
    // How hard, from 0 to 1.
    float Strength = 1.0f;
};

// Runs what a World's content presents its cues with, for whatever makes them, during one tick.
class CuePresenter
{
public:
    CuePresenter(const CuePresentationLibrary& library, VerbDispatcher& verbs, std::uint64_t tick)
        : Library(library)
        , Verbs(verbs)
        , Tick(tick)
    {
    }

    // The verbs `cue`'s presentation runs for each occurrence; none when nothing presents it.
    void Once(GameplayTagId cue, const CueOccurrence& occurrence);

    // What `binding` reads from `occurrence`, until the next call.
    [[nodiscard]] std::span<const AuthoredValue> InputsOf(const CompiledVerbBinding& binding,
                                                          const CueOccurrence& occurrence);
    [[nodiscard]] VerbInvocationSource Source(EntityId actor) const;

private:
    const CuePresentationLibrary& Library;
    VerbDispatcher& Verbs;
    std::uint64_t Tick;
    std::vector<AuthoredValue> Inputs;
};
