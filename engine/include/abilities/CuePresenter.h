#pragma once

#include <abilities/CueOccurrence.h>
#include <authored/AuthoredValue.h>
#include <authored/VerbInvocation.h>
#include <ecs/EntityId.h>
#include <gameplay_tags/GameplayTagId.h>

#include <cstdint>
#include <span>
#include <vector>

class CuePresentationLibrary;
struct CompiledVerbBinding;
class VerbDispatcher;

// Runs the verbs that content presents a cue with, for whatever made the cue happen: an ability, a
// fluid's surface. Made for one tick and dropped.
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
