#pragma once

#include <anim/AnimPredicate.h>

#include <cstdint>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <vector>

class GameplayTagRegistry;
class Logger;
struct AnatomyBinding;
struct AnimBoundRig;

struct LimbCondition
{
    AnimProgram Program{};
    bool Usable = true; // where it is not, the limb does nothing
};

// What each limb of an anatomy waits for, compiled for each rig that names it.
class LimbConditions
{
public:
    // One for each of the anatomy's limbs. Compiled again once either changed, and then what is wrong with them is logged.
    [[nodiscard]] std::span<const LimbCondition> Of(const AnatomyBinding& anatomy, const AnimBoundRig& rig,
                                                    const GameplayTagRegistry* tags, Logger* log);

private:
    struct Entry
    {
        std::uint64_t AnatomyGeneration = 0;
        std::uint64_t RigGeneration = 0;
        std::vector<LimbCondition> Limbs;
    };

    std::map<std::string, Entry, std::less<>> ByRigPath;
};
