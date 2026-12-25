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
#include <cassert>
#include <array>
#include <vector>

namespace
{
class Presenter
{
public:
    Presenter(World& world, VerbDispatcher& verbs, const CuePresentationLibrary& library,
              const AbilityRegistry& abilities, std::uint64_t tick, const PhysicsWorld* physics)
        : Entities(world)
        , Verbs(verbs)
        , Library(library)
        , Abilities(abilities)
        , Cues(world, library, verbs, tick, physics)
        , Tick(tick)
    {
    }

    void Actor(EntityId actor)
    {
        const World& reader = Entities;
        const AbilityPresentationState* before = reader.TryGet<AbilityPresentationState>(actor);
        const ActiveAbilities* running = reader.TryGet<ActiveAbilities>(actor);
        const AbilityCueLog* log = reader.TryGet<AbilityCueLog>(actor);
        const AbilityPredictedCues* guessed = reader.TryGet<AbilityPredictedCues>(actor);
        const AbilityActivations* activations = reader.TryGetResource<AbilityActivations>();
        if (before == nullptr || running == nullptr || log == nullptr || activations == nullptr)
            return;
        if (!HasSomethingToShowOrFollow(*before, *running, *activations, *log, guessed))
            return;
        // Copied, as the due cues are: a verb may move the actor in memory, as attaching a mesh to it does.
        AbilityPresentationState state = *before;
        const ActiveAbilities active = *running;
        const bool first = state.Follow == AbilityPresentationFollow::Unseen;
        Due.clear();
        if (guessed != nullptr)
            CollectDue(guessed->Log, state, state.GuessedCueSeen, first, true);
        CollectDue(*log, state, state.CueSeen, first, false);
        for (const AbilityCueEntry& cue : Due)
            Cues.Once(cue.Cue, { .Actor = actor, .Target = cue.Target, .Point = cue.Point, .Normal = cue.Normal,
                                 .Seed = cue.Seq, .Count = 1, .GravityFrame = &cue.GravityFrame });
        Records(actor, active, *activations, state, first);
        state.Follow = AbilityPresentationFollow::Following;
        if (AbilityPresentationState* kept = Entities.TryGet<AbilityPresentationState>(actor))
            *kept = state;
    }

private:
    // False for an actor that does nothing now and of whose last activation all has been shown and let go.
    static bool HasSomethingToShowOrFollow(const AbilityPresentationState& state, const ActiveAbilities& running,
                                           const AbilityActivations& activations, const AbilityCueLog& log,
                                           const AbilityPredictedCues* guessed)
    {
        if (state.Follow == AbilityPresentationFollow::Unseen || AbilityCueAfter(NewestAbilityCue(log), state.CueSeen)
            || (guessed != nullptr && AbilityCueAfter(NewestAbilityCue(guessed->Log), state.GuessedCueSeen)))
            return true;
        for (std::size_t slot = 0; slot < kAbilitySlotCapacity; ++slot)
            if (state.Records[slot].Activation != 0
                || activations.Record(running, slot).State != AbilityRecordState::Free)
                return true;
        return false;
    }

    static void TakeBackDeparted(AbilityPresentationState& state, std::uint64_t activation,
                                 AbilityPresentationState::Shown& shown)
    {
        const auto departed = std::ranges::find(state.Departed, activation, &AbilityPresentationState::Shown::Activation);
        if (departed == std::end(state.Departed))
            return;
        shown = *departed;
        shown.SustainedPhase = kAbilityNotSustained;
        *departed = {};
    }

    void Records(EntityId actor, const ActiveAbilities& active, const AbilityActivations& activations,
                 AbilityPresentationState& state, bool first)
    {
        // A record is followed by its identity, not its slot: one the wire or a
        // guess moved to another slot keeps what has been shown of it.
        const auto previous = std::to_array(state.Records);
        std::array<bool, kAbilitySlotCapacity> carried{};
        for (std::size_t slot = 0; slot < kAbilitySlotCapacity; ++slot)
        {
            static const AbilityRecord kNone{};
            const AbilityRecord& record = IsAbilityRecordShadowed(active, activations, slot) ? kNone : activations.Record(active, slot);
            state.Records[slot] = {};
            for (std::size_t was = 0; was < kAbilitySlotCapacity && record.State != AbilityRecordState::Free; ++was)
                if (!carried[was] && previous[was].Activation == record.Identity && record.Identity != 0)
                {
                    state.Records[slot] = previous[was];
                    carried[was] = true;
                    break;
                }
            if (state.Records[slot].Activation == 0 && record.State != AbilityRecordState::Free && record.Identity != 0)
                TakeBackDeparted(state, record.Identity, state.Records[slot]);
            Record(actor, record, state.Records[slot], first);
        }
        for (std::size_t was = 0; was < kAbilitySlotCapacity; ++was)
            if (!carried[was] && previous[was].Activation != 0)
            {
                StopSustaining(actor, previous[was]);
                state.Departed[state.NextDeparted++ % kAbilitySlotCapacity] = previous[was];
            }
    }

    // The actor holds each sustained presentation under the present entry and the lease it is.
    static LeaseKeys KeysOf(EntityId actor, std::uint64_t activation)
    {
        return { actor, "ability presentation", activation };
    }

    static std::uint16_t NumberOf(std::size_t present, std::size_t binding)
    {
        assert(present < kAbilityMaxPhasePresents && binding < kAbilityMaxSustainedPresentations);
        return static_cast<std::uint16_t>((present << 8) | binding);
    }

    // Past the count a lease key can name, two bindings would hold one lease;
    // the library reports such a cue when it is declared.
    static std::size_t SustainedCount(const CuePresentationLibrary::Presentation& presentation)
    {
        return std::min(presentation.Sustain.size(), kAbilityMaxSustainedPresentations);
    }

    void Sustain(EntityId actor, std::uint64_t activation, const AbilityPhase& phase, const CueOccurrence& occurrence)
    {
        for (std::size_t present = 0; present < phase.Present.size(); ++present)
        {
            Cues.Once(phase.Present[present], occurrence);
            if (const CuePresentationLibrary::Presentation* presentation = Library.Find(phase.Present[present]))
                for (std::size_t binding = 0; binding < SustainedCount(*presentation); ++binding)
                {
                    const CompiledVerbBinding& held = presentation->Sustain[binding];
                    (void)Verbs.AcquireLease(held, Cues.InputsOf(held, occurrence),
                                             KeysOf(actor, activation).Owner(NumberOf(present, binding)),
                                             Cues.Source(actor));
                }
        }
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

    void StopSustaining(EntityId actor, const AbilityPresentationState::Shown& shown)
    {
        if (shown.SustainedPhase != kAbilityNotSustained)
            Verbs.ReleaseLeases(KeysOf(actor, shown.Activation), Cues.Source(actor));
    }

    void Record(EntityId actor, const AbilityRecord& record, AbilityPresentationState::Shown& shown, bool first)
    {
        if (record.State == AbilityRecordState::Free)
            return;
        if (shown.Activation != record.Identity)
        {
            shown = {};
            shown.Activation = record.Identity;
            shown.Pulses = first ? record.Pulse : 0;
        }
        const AbilityDefinition* definition = Abilities.Get(record.Key.Ability);
        const bool known = definition != nullptr && record.Phase < definition->Phases.size();
        CueOccurrence occurrence{ .Actor = actor, .Target = record.LastTarget, .Point = record.LastPoint,
                                  .Normal = record.LastNormal, .Seed = record.Pulse, .Count = 1 };
        if (record.Pulse > shown.Pulses && known)
        {
            CueOccurrence pulsed = occurrence;
            pulsed.Count = std::min(record.Pulse - shown.Pulses, kAbilityPulsesPerOccurrence);
            pulsed.GravityFrame = &record.LastGravityFrame;
            for (const std::uint16_t op : definition->Phases[record.Phase].PulseOps)
                if (definition->Ops[op].Kind == AbilityOpKind::Cue)
                    Cues.Once(definition->Ops[op].Cue, pulsed);
        }
        shown.Pulses = record.Pulse;

        const bool presents = record.State == AbilityRecordState::Live && known
                           && !definition->Phases[record.Phase].Present.empty();
        const std::uint8_t wanted = presents ? record.Phase : kAbilityNotSustained;
        if (shown.SustainedPhase == wanted)
            return;
        StopSustaining(actor, shown);
        if (presents)
        {
            occurrence.GravityFrame = &record.PhaseGravityFrame;
            Sustain(actor, shown.Activation, definition->Phases[record.Phase], occurrence);
        }
        shown.SustainedPhase = wanted;
    }

    World& Entities;
    VerbDispatcher& Verbs;
    const CuePresentationLibrary& Library;
    const AbilityRegistry& Abilities;
    CuePresenter Cues;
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
    Presenter presenter(world, *Verbs, *library, *abilities, tick, Physics);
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
    for (const EntityId actor : Visited)
        presenter.Actor(actor);
}
