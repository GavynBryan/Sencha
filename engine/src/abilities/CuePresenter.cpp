#include <abilities/CuePresenter.h>

#include <authored/VerbDispatcher.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <gameplay_tags/TagRows.h>
#include <physics/PhysicsQueries.h>

#include <algorithm>

namespace
{
// Metres either side of an occurrence's point that its surface is looked for: more than the point loses
// on the wire, and less than a wall is thick.
constexpr float kSurfaceReach = 0.1f;
} // namespace

void CuePresenter::Once(GameplayTagId cue, const CueOccurrence& occurrence)
{
    if (const CuePresentationLibrary::Presentation* presentation = Library.Find(cue))
    {
        Run(presentation->Once, occurrence);
        if (!presentation->BySurface.empty())
            OnSurface(presentation->BySurface, occurrence);
    }
}

void CuePresenter::Run(std::span<const CompiledVerbBinding> bindings, const CueOccurrence& occurrence)
{
    VerbInvocationSource source = Source(occurrence.Actor);
    source.GravityFrame = occurrence.GravityFrame;
    for (const CompiledVerbBinding& binding : bindings)
        (void)Verbs.Invoke(binding, InputsOf(binding, occurrence), source);
}

void CuePresenter::OnSurface(std::span<const std::vector<CuePresentationLibrary::SurfaceRow>> lists,
                             const CueOccurrence& occurrence)
{
    // Rows were compiled against the World's tags.
    const GameplayTagRegistry& tags = Entities.GetResource<GameplayTagRegistry>();
    const GameplayTagId kind = SurfaceAt(occurrence);
    for (const std::vector<CuePresentationLibrary::SurfaceRow>& rows : lists)
    {
        const auto row = std::ranges::find_if(rows, [&](const CuePresentationLibrary::SurfaceRow& each) {
            return TagRowAnswers(tags, each.Surface, kind);
        });
        if (row != rows.end())
            Run(row->Once, occurrence);
    }
}

GameplayTagId CuePresenter::SurfaceAt(const CueOccurrence& occurrence) const
{
    if (occurrence.SurfaceKind.IsValid() || Physics == nullptr || occurrence.Normal.SqrMagnitude() < 0.5f)
        return occurrence.SurfaceKind;
    const Vec3d normal = occurrence.Normal.Normalized();
    return PhysicsQueries(*Physics)
        .Raycast(occurrence.Point + normal * kSurfaceReach, normal * -1.0f, 2.0f * kSurfaceReach, PhysicsQueryFilter{})
        .SurfaceKind;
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
