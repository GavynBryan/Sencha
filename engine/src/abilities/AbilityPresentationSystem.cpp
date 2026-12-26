#include <abilities/AbilityPresentationSystem.h>

#include <abilities/AbilityActivations.h>
#include <abilities/AbilityCapacity.h>
#include <abilities/AbilityDefinition.h>
#include <abilities/AbilityRegistry.h>
#include <abilities/CuePresentationLibrary.h>
#include <abilities/CuePresenter.h>
#include <authored/VerbDispatcher.h>
#include <ecs/World.h>

#include <algorithm>
#include <array>
#include <utility>
#include <vector>

namespace
{
const AbilityRecord kNoRecord{};

// The records an actor's abilities show, with those the wire or a guess has superseded left out.
class ShownRecords
{
public:
    ShownRecords(const ActiveAbilities& active, const AbilityActivations& activations)
        : Active(active)
        , Activations(activations)
    {
    }

    [[nodiscard]] const AbilityRecord& At(std::size_t slot) const
    {
        return IsAbilityRecordShadowed(Active, Activations, slot) ? kNoRecord : Activations.Record(Active, slot);
    }

private:
    const ActiveAbilities& Active;
    const AbilityActivations& Activations;
};

class Presenter
{
public:
    Presenter(World& world, VerbDispatcher& verbs, const CuePresentationLibrary& library,
              const AbilityRegistry& abilities, std::uint64_t tick, const PhysicsWorld* physics, PresentedHolds& holds)
        : Entities(world)
        , Verbs(verbs)
        , Library(library)
        , Abilities(abilities)
        , Cues(world, library, verbs, tick, physics)
        , Holds(holds)
        , Tick(tick)
    {
    }

    void Actor(EntityId actor)
    {
        const World& reader = Entities;
        const AbilityPresentationState* before = reader.TryGet<AbilityPresentationState>(actor);
        const ActiveAbilities* running = reader.TryGet<ActiveAbilities>(actor);
        const AbilityActivations* activations = reader.TryGetResource<AbilityActivations>();
        if (before == nullptr || running == nullptr || activations == nullptr)
            return;
        if (!HasCueToShow(actor, *before) && !HasRecordToFollow(*before, *running, *activations))
            return;
        // Copied, as the due cues are: a verb may move the actor in memory, as attaching a mesh to it does.
        AbilityPresentationState state = *before;
        const ActiveAbilities active = *running;
        const bool first = state.Follow == AbilityPresentationFollow::Unseen;
        Logs(actor, state, first);
        const ShownRecords records(active, *activations);
        FollowRecords(records, state, first);
        for (std::size_t slot = 0; slot < kAbilitySlotCapacity; ++slot)
            if (const AbilityRecord& record = records.At(slot); record.State != AbilityRecordState::Free)
                Record(actor, record, state.Records[slot]);
        state.Follow = AbilityPresentationFollow::Following;
        if (AbilityPresentationState* kept = Entities.TryGet<AbilityPresentationState>(actor))
            *kept = state;
    }

private:
    [[nodiscard]] bool HasCueToShow(EntityId actor, const AbilityPresentationState& state) const
    {
        const World& reader = Entities;
        const AbilityCueLog* log = reader.TryGet<AbilityCueLog>(actor);
        const AbilityPredictedCues* guessed = reader.TryGet<AbilityPredictedCues>(actor);
        return state.Follow == AbilityPresentationFollow::Unseen
            || (log != nullptr && AbilityCueAfter(NewestAbilityCue(*log), state.CueSeen))
            || (guessed != nullptr && AbilityCueAfter(NewestAbilityCue(guessed->Log), state.GuessedCueSeen));
    }

    // One in any slot, or shown last time: what a live one holds is let go unless it is named in each pass.
    [[nodiscard]] static bool HasRecordToFollow(const AbilityPresentationState& state, const ActiveAbilities& running,
                                                const AbilityActivations& activations)
    {
        for (std::size_t slot = 0; slot < kAbilitySlotCapacity; ++slot)
            if (state.Records[slot].Activation != 0
                || activations.Record(running, slot).State != AbilityRecordState::Free)
                return true;
        return false;
    }

    void Logs(EntityId actor, AbilityPresentationState& state, bool first)
    {
        const World& reader = Entities;
        Due.clear();
        if (const AbilityPredictedCues* guessed = reader.TryGet<AbilityPredictedCues>(actor))
            CollectDue(guessed->Log, state, state.GuessedCueSeen, first, true);
        if (const AbilityCueLog* log = reader.TryGet<AbilityCueLog>(actor))
            CollectDue(*log, state, state.CueSeen, first, false);
        for (const AbilityCueEntry& cue : Due)
            Cues.Once(cue.Cue, { .Actor = actor, .Target = cue.Target, .Point = cue.Point, .Normal = cue.Normal,
                                 .Seed = cue.Seq, .Count = 1, .GravityFrame = &cue.GravityFrame });
    }

    // What has been shown of each record, moved to the slot the record is in now: it is followed by its
    // identity, so one the wire or a guess moved, or brought back, is not shown again.
    static void FollowRecords(const ShownRecords& records, AbilityPresentationState& state, bool first)
    {
        // Those shown last time, then those that had gone before.
        std::array<AbilityPresentationState::Shown, 2 * kAbilitySlotCapacity> known{};
        std::ranges::copy(state.Records, known.begin());
        std::ranges::copy(state.Departed, known.begin() + kAbilitySlotCapacity);
        const auto take = [&](std::uint64_t activation) {
            const auto shown = std::ranges::find(known, activation, &AbilityPresentationState::Shown::Activation);
            return shown != known.end() ? std::exchange(*shown, {}) : AbilityPresentationState::Shown{};
        };
        for (std::size_t slot = 0; slot < kAbilitySlotCapacity; ++slot)
        {
            const AbilityRecord& record = records.At(slot);
            state.Records[slot] = {};
            if (record.State == AbilityRecordState::Free)
                continue;
            if (record.Identity != 0)
                state.Records[slot] = take(record.Identity);
            if (state.Records[slot].Activation == 0)
                state.Records[slot] = { .Activation = record.Identity, .Pulses = first ? record.Pulse : 0 };
        }
        std::copy(known.begin() + kAbilitySlotCapacity, known.end(), std::begin(state.Departed));
        for (std::size_t was = 0; was < kAbilitySlotCapacity; ++was)
            if (known[was].Activation != 0)
                state.Departed[state.NextDeparted++ % kAbilitySlotCapacity] = known[was];
    }

    // Adds to Due a log's entries since `seen` that are to be shown, oldest first; a guessed log's are remembered.
    void CollectDue(const AbilityCueLog& log, AbilityPresentationState& state, std::uint16_t& seen, bool first,
                    bool guessing)
    {
        std::array<const AbilityCueEntry*, kAbilityCueLogCapacity> pending{};
        std::size_t count = 0;
        for (const AbilityCueEntry& entry : log.Entries)
            if (entry.Seq != 0 && (first || AbilityCueAfter(entry.Seq, seen)))
                pending[count++] = &entry;
        const std::uint16_t from = seen;
        std::sort(pending.begin(), pending.begin() + static_cast<std::ptrdiff_t>(count),
                  [from](const AbilityCueEntry* a, const AbilityCueEntry* b) {
                      return static_cast<std::uint16_t>(a->Seq - from) < static_cast<std::uint16_t>(b->Seq - from);
                  });
        for (std::size_t i = 0; i < count; ++i)
        {
            const AbilityCueEntry& entry = *pending[i];
            seen = entry.Seq;
            // An actor seen for the first time presents only what is still recent.
            if (first && entry.Tick + kAbilityCueWindowTicks < Tick)
                continue;
            const std::uint64_t occurrence = AbilityCueOccurrence(entry);
            if (guessing)
                state.Guessed[state.NextGuessed++ % kAbilityGuessedCueMemory] = occurrence;
            else if (std::ranges::find(state.Guessed, occurrence) != std::end(state.Guessed))
                continue;
            Due.push_back(entry);
        }
        // First sight takes the log as it stands, so serials far along compare from there.
        if (first)
            seen = NewestAbilityCue(log);
    }

    void Record(EntityId actor, const AbilityRecord& record, AbilityPresentationState::Shown& shown)
    {
        const std::uint32_t pulses = record.Pulse - std::min(shown.Pulses, record.Pulse);
        shown.Pulses = record.Pulse;
        const AbilityDefinition* definition = Abilities.Get(record.Key.Ability);
        if (definition == nullptr || record.Phase >= definition->Phases.size())
            return;
        const AbilityPhase& phase = definition->Phases[record.Phase];
        const CueOccurrence occurrence{ .Actor = actor, .Target = record.LastTarget, .Point = record.LastPoint,
                                        .Normal = record.LastNormal, .Seed = record.Pulse, .Count = 1 };
        if (pulses > 0)
            Pulsed(*definition, phase, record, occurrence, pulses);
        if (record.State == AbilityRecordState::Live)
            PhasePresents(phase, record, occurrence, shown);
    }

    void Pulsed(const AbilityDefinition& definition, const AbilityPhase& phase, const AbilityRecord& record,
                CueOccurrence occurrence, std::uint32_t pulses)
    {
        occurrence.GravityFrame = &record.LastGravityFrame;
        occurrence.Count = std::min(pulses, kAbilityPulsesPerOccurrence);
        for (const std::uint16_t op : phase.PulseOps)
            if (definition.Ops[op].Kind == AbilityOpKind::Cue)
                Cues.Once(definition.Ops[op].Cue, occurrence);
    }

    void PhasePresents(const AbilityPhase& phase, const AbilityRecord& record, const CueOccurrence& occurrence,
                       AbilityPresentationState::Shown& shown)
    {
        const bool entered = shown.PresentedPhase != record.Phase;
        shown.PresentedPhase = record.Phase;
        CueOccurrence once = occurrence;
        once.GravityFrame = &record.PhaseGravityFrame;
        for (std::size_t present = 0; present < phase.Present.size(); ++present)
        {
            if (entered)
                Cues.Once(phase.Present[present], once);
            if (const CuePresentationLibrary::Presentation* shows = Library.Find(phase.Present[present]))
                Sustain(*shows, record, (std::uint64_t{ record.Phase } << 32) | (std::uint64_t{ present } << 16),
                        occurrence);
        }
    }

    void Sustain(const CuePresentationLibrary::Presentation& shows, const AbilityRecord& record, std::uint64_t part,
                 const CueOccurrence& occurrence)
    {
        for (std::size_t i = 0; i < shows.Sustain.size(); ++i)
        {
            const PresentedHoldName name{ .Of = occurrence.Actor, .What = record.Identity, .Part = part | i };
            const CompiledVerbBinding& binding = shows.Sustain[i];
            if (!Holds.Keep(Verbs, Entities, name))
                Holds.Take(Verbs, name, binding, Cues.InputsOf(binding, occurrence), Cues.Source(occurrence.Actor));
            else if (Updates(binding))
                Holds.Follow(Verbs, name, binding, Cues.InputsOf(binding, occurrence), Cues.Source(occurrence.Actor));
        }
    }

    [[nodiscard]] bool Updates(const CompiledVerbBinding& binding) const
    {
        const VerbDefinition* lease = Verbs.Registry().Get(binding.Verb);
        return lease != nullptr && lease->Updates;
    }

    World& Entities;
    VerbDispatcher& Verbs;
    const CuePresentationLibrary& Library;
    const AbilityRegistry& Abilities;
    CuePresenter Cues;
    PresentedHolds& Holds;
    std::uint64_t Tick;
    // The cues of the actor at hand that are about to be shown.
    std::vector<AbilityCueEntry> Due;
};
} // namespace

void AbilityPresentationSystem::FixedLogic(FixedLogicContext& ctx)
{
    Present(ctx.Entities, ctx.Time.TickIndex);
}

void AbilityPresentationSystem::Present(World& world, std::uint64_t tick)
{
    if (Verbs == nullptr || !world.IsRegistered<AbilityPresentationState>())
        return;
    const CuePresentationLibrary* library = world.TryGetResource<CuePresentationLibrary>();
    const AbilityRegistry* abilities = world.TryGetResource<AbilityRegistry>();
    if (library == nullptr || abilities == nullptr)
        return;
    Presenter presenter(world, *Verbs, *library, *abilities, tick, Physics, Holds);
    if (LastWorld != &world)
    {
        Actors.reset();
        LastWorld = &world;
    }
    if (!Actors)
        Actors.emplace(world);
    // Entities first: presenting runs verbs, which may change the World.
    Visited.clear();
    Actors->ForEachChunk([&](auto& view) {
        for (std::uint32_t row = 0; row < view.Count(); ++row)
            Visited.push_back(view.Entity(row));
    });
    Holds.BeginPass(tick);
    for (const EntityId actor : Visited)
        presenter.Actor(actor);
    Holds.EndPass(*Verbs, { .Tick = tick, .Scope = AuthoredScope::Cosmetic });
}
