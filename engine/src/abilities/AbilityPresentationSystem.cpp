#include <abilities/AbilityPresentationSystem.h>

#include <abilities/AbilityActivations.h>
#include <abilities/AbilityCapacity.h>
#include <abilities/AbilityDefinition.h>
#include <abilities/AbilityRegistry.h>
#include <abilities/AbilityWrappingCount.h>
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

using PulseCueCounts = std::array<std::uint16_t, kAbilityPulseCueCapacity>;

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
            || (log != nullptr && AbilityCountAfter(NewestAbilityCue(*log), state.CueSeen))
            || (guessed != nullptr && AbilityCountAfter(NewestAbilityCue(guessed->Log), guessed->Seen));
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
        AbilityPredictedCues* const guessed = Entities.TryGet<AbilityPredictedCues>(actor);
        if (guessed != nullptr)
            CollectDue(guessed->Log, guessed->Seen, first, [&](std::uint64_t occurrence) {
                guessed->Shown[guessed->NextShown++ % kAbilityGuessedCueMemory] = occurrence;
                return true;
            });
        if (const AbilityCueLog* log = reader.TryGet<AbilityCueLog>(actor))
            CollectDue(*log, state.CueSeen, first, [&](std::uint64_t occurrence) {
                return guessed == nullptr || std::ranges::find(guessed->Shown, occurrence) == std::end(guessed->Shown);
            });
        for (const AbilityCueEntry& cue : Due)
            Cues.Once(cue.Cue, { .Actor = actor, .Target = cue.Target, .Point = cue.Point, .Normal = cue.Normal,
                                 .Seed = cue.Seq, .Count = 1, .GravityFrame = &cue.GravityFrame });
    }

    // A record an actor already had when it was first seen has nothing to show of the pulses before.
    [[nodiscard]] static AbilityPresentationState::Shown StartToFollow(const AbilityRecord& record, bool first)
    {
        AbilityPresentationState::Shown shown{ .Activation = record.Identity,
                                               .PulsePhaseChanges = record.PulseCues.PhaseChanges };
        if (first)
            std::ranges::transform(record.PulseCues.Cues, shown.PulseCuesGiven, &AbilityPulseCue::Given);
        return shown;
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
                state.Records[slot] = StartToFollow(record, first);
        }
        std::copy(known.begin() + kAbilitySlotCapacity, known.end(), std::begin(state.Departed));
        for (std::size_t was = 0; was < kAbilitySlotCapacity; ++was)
            if (known[was].Activation != 0)
                state.Departed[state.NextDeparted++ % kAbilitySlotCapacity] = known[was];
    }

    // Adds to Due a log's entries since `seen` whose occurrence `isToShow` accepts, oldest first.
    template <typename IsToShow>
    void CollectDue(const AbilityCueLog& log, std::uint16_t& seen, bool first, IsToShow&& isToShow)
    {
        std::array<const AbilityCueEntry*, kAbilityCueLogCapacity> pending{};
        std::size_t count = 0;
        for (const AbilityCueEntry& entry : log.Entries)
            if (entry.Seq != 0 && (first || AbilityCountAfter(entry.Seq, seen)))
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
            if (isToShow(AbilityCueOccurrence(entry)))
                Due.push_back(entry);
        }
        // First sight takes the log as it stands, so serials far along compare from there.
        if (first)
            seen = NewestAbilityCue(log);
    }

    void Record(EntityId actor, const AbilityRecord& record, AbilityPresentationState::Shown& shown)
    {
        const PulseCueCounts given = TakeGivenSinceShown(record.PulseCues, shown);
        const AbilityDefinition* definition = Abilities.Get(record.Key.Ability);
        if (definition == nullptr)
            return;
        if (record.PulseCues.Phase < definition->Phases.size())
            Pulses(actor, *definition, record.PulseCues, given);
        if (record.State == AbilityRecordState::Live && record.Phase < definition->Phases.size())
            PhasePresents(actor, definition->Phases[record.Phase], record, shown);
    }

    // How often each was given since it was last shown, all of it taken as shown now. None of what has gone back, as an
    // older snapshot does and the authority's word behind a guess.
    [[nodiscard]] static PulseCueCounts TakeGivenSinceShown(const AbilityPulseCues& pulses,
                                                            AbilityPresentationState::Shown& shown)
    {
        PulseCueCounts given{};
        if (AbilityCountAfter(pulses.PhaseChanges, shown.PulsePhaseChanges))
        {
            shown.PulsePhaseChanges = pulses.PhaseChanges;
            std::ranges::fill(shown.PulseCuesGiven, std::uint16_t{ 0 });
        }
        if (pulses.PhaseChanges != shown.PulsePhaseChanges)
            return given;
        for (std::size_t cue = 0; cue < kAbilityPulseCueCapacity; ++cue)
        {
            const std::uint16_t now = pulses.Cues[cue].Given;
            if (!AbilityCountAfter(now, shown.PulseCuesGiven[cue]))
                continue;
            given[cue] = static_cast<std::uint16_t>(now - shown.PulseCuesGiven[cue]);
            shown.PulseCuesGiven[cue] = now;
        }
        return given;
    }

    void Pulses(EntityId actor, const AbilityDefinition& definition, const AbilityPulseCues& pulses,
                const PulseCueCounts& given)
    {
        for (const std::uint16_t index : definition.Phases[pulses.Phase].PulseOps)
        {
            const AbilityOp& op = definition.Ops[index];
            if (op.PulseCue == kAbilityNoPulseCue || given[op.PulseCue] == 0)
                continue;
            const AbilityPulseCue& cue = pulses.Cues[op.PulseCue];
            CueOccurrence occurrence = OccurrenceOf(actor, cue);
            occurrence.GravityFrame = &cue.Place.GravityFrame;
            occurrence.Count = std::min<std::uint32_t>(given[op.PulseCue], kAbilityPulsesPerOccurrence);
            Cues.Once(op.Cue, occurrence);
        }
    }

    [[nodiscard]] static CueOccurrence OccurrenceOf(EntityId actor, const AbilityPulseCue& cue)
    {
        return { .Actor = actor, .Target = cue.Place.Target, .Point = cue.Place.Point, .Normal = cue.Place.Normal,
                 .Seed = cue.Given };
    }

    void PhasePresents(EntityId actor, const AbilityPhase& phase, const AbilityRecord& record,
                       AbilityPresentationState::Shown& shown)
    {
        const bool entered = shown.PresentedPhase != record.Phase;
        shown.PresentedPhase = record.Phase;
        // What is held falls as what it is on does.
        const CueOccurrence held = OccurrenceOf(actor, record.PulseCues.Cues[record.PulseCues.LatestCue]);
        CueOccurrence once = held;
        once.GravityFrame = &record.PhaseGravityFrame;
        for (std::size_t present = 0; present < phase.Present.size(); ++present)
        {
            if (entered)
                Cues.Once(phase.Present[present], once);
            if (const CuePresentationLibrary::Presentation* shows = Library.Find(phase.Present[present]))
                Sustain(*shows, record, (std::uint64_t{ record.Phase } << 32) | (std::uint64_t{ present } << 16), held);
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
            else
                Holds.Follow(Verbs, name, binding, Cues.InputsOf(binding, occurrence), Cues.Source(occurrence.Actor));
        }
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
