#include <abilities/CuePresenter.h>

#include <abilities/CuePresentationLibrary.h>
#include <authored/VerbDispatcher.h>

void CuePresenter::Once(GameplayTagId cue, const CueOccurrence& occurrence)
{
    if (const CuePresentationLibrary::Presentation* presentation = Library.Find(cue))
        for (const CompiledVerbBinding& binding : presentation->Once)
            (void)Verbs.Invoke(binding, InputsOf(binding, occurrence), Source(occurrence.Actor));
}

std::span<const AuthoredValue> CuePresenter::InputsOf(const CompiledVerbBinding& binding,
                                                      const CueOccurrence& occurrence)
{
    Inputs.clear();
    // Compiling the binding refused an input that names no port.
    for (const VerbCompiledInput& input : binding.Inputs)
        Inputs.push_back(FindCuePort(input.Name)->Read(occurrence));
    return Inputs;
}

VerbInvocationSource CuePresenter::Source(EntityId actor) const
{
    return { .Producer = actor, .Tick = Tick, .Scope = AuthoredScope::Cosmetic };
}
