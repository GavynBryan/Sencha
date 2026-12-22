#pragma once

#include <movement/FootfallLog.h>
#include <movement/components/Footfalls.h>

#include <cstdint>

class VerbDispatcher;
class World;
struct PostFixedContext;

// The cue a footfall is presented with, and how hard it was from 0 to 1. No cue when none is authored.
struct FootfallCue
{
    GameplayTagId Cue{};
    float Strength = 0.0f;
};
[[nodiscard]] FootfallCue CueOf(const Footfalls& authored, const Footfall& footfall);

// Presents the tick's footfalls as their characters' cues. Only a machine that presents runs it, for the
// characters it simulates.
class FootfallCueSystem
{
public:
    explicit FootfallCueSystem(VerbDispatcher& verbs)
        : Verbs(&verbs)
    {
    }

    void PostFixed(PostFixedContext& ctx);
    // One tick's presentation outside a schedule, for tests.
    void Present(const World& world, std::uint64_t tick);

private:
    VerbDispatcher* Verbs;
};
