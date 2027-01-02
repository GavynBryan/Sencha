#include <anatomy/LimbConditions.h>

#include <anatomy/AnatomyBinding.h>
#include <anim/AnimDiagnosticLog.h>
#include <anim/AnimRigBinding.h>

std::span<const LimbCondition> LimbConditions::Of(const AnatomyBinding& anatomy, const AnimBoundRig& rig,
                                                  const GameplayTagRegistry* tags, Logger* log)
{
    Entry& entry = ByRigPath[rig.RigPath];
    if (entry.AnatomyGeneration == anatomy.Generation && entry.RigGeneration == rig.Generation)
        return entry.Limbs;
    entry = { .AnatomyGeneration = anatomy.Generation, .RigGeneration = rig.Generation, .Limbs = {} };
    for (const AnatomyBoundLimb& limb : anatomy.Limbs)
    {
        std::vector<AnimDiagnostic> wrong;
        AnimProgram program = CompileAnimPredicate(limb.When, rig, tags, anatomy.AnatomyPath, limb.WhenField, wrong);
        entry.Limbs.push_back({ .Program = std::move(program), .Usable = !HasAnimErrors(wrong) });
        if (log != nullptr)
            LogAnimDiagnostics(*log, wrong);
    }
    return entry.Limbs;
}
