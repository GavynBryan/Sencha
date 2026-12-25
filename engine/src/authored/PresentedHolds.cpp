#include <authored/PresentedHolds.h>

#include <authored/LeaseKeys.h>
#include <authored/VerbDispatcher.h>

#include <algorithm>
#include <functional>

void PresentedHolds::BeginPass()
{
    for (Hold& hold : Holds)
        hold.Named = hold.Asked = false;
}

bool PresentedHolds::Keep(VerbDispatcher& verbs, const World& world, const PresentedHoldName& name)
{
    const auto hold = std::ranges::lower_bound(Holds, name, {}, &Hold::Name);
    if (hold == Holds.end() || hold->Name != name)
        return false;
    hold->Named = true;
    if (hold->Is == Status::Held && verbs.HasLostTarget(world, hold->Binding.Verb, hold->Owner))
    {
        (void)verbs.ReleaseLease(hold->Binding.Verb, hold->Owner);
        hold->Is = Status::Waiting;
    }
    return hold->Is != Status::Waiting;
}

PresentedHolds::Hold& PresentedHolds::Name(const PresentedHoldName& name)
{
    auto hold = std::ranges::lower_bound(Holds, name, {}, &Hold::Name);
    if (hold == Holds.end() || hold->Name != name)
    {
        const std::uint64_t order = ++LastOrder;
        hold = Holds.insert(hold, { .Name = name, .Owner = LeaseKeys(name.Of, Kind, order).Owner(0), .Order = order });
    }
    hold->Named = true;
    return *hold;
}

void PresentedHolds::Take(const PresentedHoldName& name, const CompiledVerbBinding& binding,
                          std::span<const AuthoredValue> inputs, const VerbInvocationSource& source)
{
    Hold& hold = Name(name);
    hold.Binding = binding;
    hold.Inputs.assign(inputs.begin(), inputs.end());
    hold.Source = source;
    hold.Asked = true;
}

void PresentedHolds::Refuse(VerbDispatcher& verbs, const PresentedHoldName& name)
{
    Hold& hold = Name(name);
    if (hold.Is == Status::Held)
        (void)verbs.ReleaseLease(hold.Binding.Verb, hold.Owner);
    hold.Is = Status::Refused;
}

std::size_t PresentedHolds::CountOf(Status status) const
{
    return static_cast<std::size_t>(std::ranges::count(Holds, status, &Hold::Is));
}

void PresentedHolds::EndPass(VerbDispatcher& verbs, const VerbInvocationSource& source)
{
    LetGo(verbs, source);
    TakeAsked(verbs);
}

void PresentedHolds::LetGo(VerbDispatcher& verbs, const VerbInvocationSource& source)
{
    Turns.clear();
    for (std::size_t i = 0; i < Holds.size(); ++i)
        if (!Holds[i].Named)
            Turns.push_back(i);
    if (Turns.empty())
        return;
    std::ranges::sort(Turns, std::ranges::greater{}, [&](std::size_t i) { return Holds[i].Order; });
    for (const std::size_t i : Turns)
        if (verbs.IsHeld(Holds[i].Binding.Verb, Holds[i].Owner))
            (void)verbs.ReleaseLease(Holds[i].Binding.Verb, Holds[i].Owner, source);
    std::erase_if(Holds, [](const Hold& hold) { return !hold.Named; });
}

void PresentedHolds::TakeAsked(VerbDispatcher& verbs)
{
    Turns.clear();
    for (std::size_t i = 0; i < Holds.size(); ++i)
        if (Holds[i].Asked)
            Turns.push_back(i);
    std::ranges::sort(Turns, {}, [&](std::size_t i) { return Holds[i].Order; });
    for (const std::size_t i : Turns)
    {
        Hold& hold = Holds[i];
        const VerbAdmission answer = verbs.AcquireLease(hold.Binding, hold.Inputs, hold.Owner, hold.Source).Status;
        hold.Is = answer == VerbAdmission::Accepted            ? Status::Held
            : answer == VerbAdmission::UnresolvedReference ? Status::Waiting
                                                           : Status::Refused;
    }
}
