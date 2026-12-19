#include <abilities/CuePresenter.h>

#include <abilities/CuePresentationLibrary.h>
#include <authored/VerbDispatcher.h>

#include <string_view>

namespace
{
AuthoredValue PortValue(std::string_view port, const CueOccurrence& occurrence)
{
    const auto vector = [](Vec3d value) {
        return AuthoredValue::Vector({ .Components = { value.X, value.Y, value.Z, 0.0 }, .Length = 3 });
    };
    if (port == "actor")
        return AuthoredValue::Entity(occurrence.Actor);
    if (port == "target")
        return AuthoredValue::Entity(occurrence.Target);
    if (port == "point")
        return vector(occurrence.Point);
    if (port == "normal")
        return vector(occurrence.Normal);
    if (port == "seed")
        return AuthoredValue::Int(occurrence.Seed);
    if (port == "strength")
        return AuthoredValue::Float(occurrence.Strength);
    return AuthoredValue::Int(occurrence.Count);
}
} // namespace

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
    for (const VerbCompiledInput& input : binding.Inputs)
        Inputs.push_back(PortValue(input.Name, occurrence));
    return Inputs;
}

VerbInvocationSource CuePresenter::Source(EntityId actor) const
{
    return { .Producer = actor, .Tick = Tick, .Scope = AuthoredScope::Cosmetic };
}
