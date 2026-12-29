#include <anim/LimbGoals.h>

#include <algorithm>
#include <span>

namespace
{
LimbGoal* HeldBy(LimbGoals& goals, const LeaseOwner& owner, LimbGoalKind kind)
{
    const std::span<LimbGoal> held(goals.Held, goals.Count);
    const auto found =
        std::ranges::find_if(held, [&](const LimbGoal& goal) { return goal.Owner == owner && goal.Kind == kind; });
    return found != held.end() ? &*found : nullptr;
}
} // namespace

bool HoldLimbGoal(LimbGoals& goals, LimbGoal goal)
{
    LimbGoal* place = HeldBy(goals, goal.Owner, goal.Kind);
    if (place == nullptr)
    {
        if (goals.Count == kMostLimbGoals)
            return false;
        place = &goals.Held[goals.Count++];
    }
    goal.Sequence = ++goals.LastSequence;
    *place = goal;
    return true;
}

bool MoveLimbGoal(LimbGoals& goals, LimbGoal goal)
{
    LimbGoal* held = HeldBy(goals, goal.Owner, goal.Kind);
    if (held == nullptr)
        return false;
    goal.Sequence = held->Sequence;
    *held = goal;
    return true;
}

void LetGoOfLimbGoal(LimbGoals& goals, const LeaseOwner& owner, LimbGoalKind kind)
{
    if (LimbGoal* held = HeldBy(goals, owner, kind))
    {
        *held = goals.Held[--goals.Count];
        goals.Held[goals.Count] = {};
    }
}
