#include "decision/DecisionLab.h"

#include "data/DataDocument.h"
#include "data/DataDocumentStore.h"
#include "decision/DecisionProfileData.h"

#include <utility>

namespace
{
// The exit of the profile that an agent in `state` met as its `met`th: those every state has come first, but for
// those MakeDecisionStateGraph leaves out of this one.
DecisionPart ExitMet(const DecisionProfile& profile, std::size_t state, std::size_t met)
{
    const DecisionState& in = profile.States[state];
    for (std::size_t index = 0; index < profile.FromAnyState.size(); ++index)
    {
        const DecisionExit& exit = profile.FromAnyState[index];
        if (exit.To == in.Name || (!exit.Tactic.empty() && !in.Lists(exit.Tactic)))
            continue;
        if (met-- == 0)
            return { .State = std::nullopt, .Exit = index };
    }
    return { .State = state, .Exit = met };
}
} // namespace

bool DecisionLab::ReadAgain(const DataDocument* profile, const DataDocumentStore& documents)
{
    const std::string path = profile != nullptr ? profile->VirtualPath() : std::string();
    const std::uint64_t revision = documents.Revision();
    if (Path == path && ReadAt == revision)
        return false;
    if (Path != path)
        Situation = {};
    Path = path;
    ReadAt = revision;
    Profile = profile != nullptr ? ReadDecisionProfile(documents, Path) : std::nullopt;
    return true;
}

void DecisionLab::Update(const DataDocument* profile, const DataDocumentStore& documents, bool isSeen)
{
    if (!ReadAgain(profile, documents) && !isSeen)
        return;
    if (Profile)
        Trial.Update(*Profile);
    else
        Trial.Clear();
    Steps = Trial.IsBound() ? Trial.Decide(Situation) : std::vector<TrialStep>{};
    if (std::optional<DecisionMoment> came = WhatCame(); came != Came)
    {
        Came = std::move(came);
        ++Moments;
    }
}

void DecisionLab::PutIn(std::string state)
{
    Situation.State = std::move(state);
}

std::vector<PropertySection> DecisionLab::Sections()
{
    if (!Profile)
        return {};
    return { { .Heading = "What it does", .Source = &Verdict },
             { .Heading = "What if", .Source = &Controls },
             { .Heading = "Why", .Source = &Reasons } };
}

std::optional<DecisionMoment> DecisionLab::WhatCame() const
{
    if (!Profile || Profile->States.empty() || Steps.empty())
        return std::nullopt;
    const TrialStep& last = Steps.back();
    DecisionMoment came{ .From = Steps.front().From, .To = last.State };
    for (const TrialStep& step : Steps)
        if (step.Outcome.Exit)
            came.Taken.push_back(ExitMet(*Profile, step.From, *step.Outcome.Exit));
    if (last.Does)
        came.Does = Trial.Graph().Tactics[*last.Does].Name;
    return came;
}
