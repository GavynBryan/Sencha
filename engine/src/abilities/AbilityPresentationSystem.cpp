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
#include <span>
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
        AbilityPresentationState* state = Entities.TryGet<AbilityPresentationState>(actor);
        const World& reader = Entities;
        const ActiveAbilities* active = reader.TryGet<ActiveAbilities>(actor);
        const AbilityCueLog* log = reader.TryGet<AbilityCueLog>(actor);
        const AbilityPredictedCues* guessed = reader.TryGet<AbilityPredictedCues>(actor);
        const AbilityActivations* activations = reader.TryGetResource<AbilityActivations>();
        if (state == nullptr || active == nullptr || log == nullptr || activations == nullptr)
            return;
        const bool first = state->Follow == AbilityPresentationFollow::Unseen;
        if (guessed != nullptr)
            Discrete(actor, guessed->Log, *state, state->GuessedCueSeen, first, true);
        Discrete(actor, *log, *state, state->CueSeen, first, false);

        // A record is followed by its identity, not its slot: one the wire or a
        // guess moved to another slot keeps what has been shown of it.
        const auto previous = std::to_array(state->Records);
        std::array<bool, kAbilitySlotCapacity> carried{};
        for (std::size_t slot = 0; slot < kAbilitySlotCapacity; ++slot)
        {
            static const AbilityRecord kNone{};
            const AbilityRecord& record = IsAbilityRecordShadowed(*active, *activations, slot) ? kNone : activations->Record(*active, slot);
            state->Records[slot] = {};
            for (std::size_t was = 0; was < kAbilitySlotCapacity && record.State != AbilityRecordState::Free; ++was)
                if (!carried[was] && previous[was].Activation == record.Identity && record.Identity != 0)
                {
                    state->Records[slot] = previous[was];
                    carried[was] = true;
                    break;
                }
            if (state->Records[slot].Activation == 0 && record.State != AbilityRecordState::Free)
                for (AbilityPresentationState::Shown& departed : state->Departed)
                    if (departed.Activation == record.Identity && record.Identity != 0)
                    {
                        state->Records[slot] = departed;
                        state->Records[slot].SustainedPhase = kAbilityNotSustained;
                        departed = {};
                        break;
                    }
            Record(actor, record, state->Records[slot], first);
        }
        for (std::size_t was = 0; was < kAbilitySlotCapacity; ++was)
            if (!carried[was] && previous[was].Activation != 0)
            {
                Gone(actor, previous[was]);
                state->Departed[state->NextDeparted++ % kAbilitySlotCapacity] = previous[was];
            }
        state->Follow = AbilityPresentationFollow::Following;
    }

private:
    // A sustained presentation is held by the actor, keyed by the activation, the
    // present entry and the lease, so letting go names exactly what was taken.
    static LeaseOwner OwnerOf(EntityId actor, std::uint64_t activation, std::size_t present, std::size_t binding)
    {
        assert(present < kAbilityMaxPhasePresents && binding < kAbilityMaxSustainedPresentations);
        return { .Entity = actor,
                 .Key = (activation & ~std::uint64_t{ 0xFFFF }) | (static_cast<std::uint64_t>(present) << 8) | binding };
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
                                             OwnerOf(actor, activation, present, binding), Cues.Source(actor));
                }
        }
    }

    void Unsustain(EntityId actor, std::uint64_t activation, const AbilityPhase& phase)
    {
        for (std::size_t present = 0; present < phase.Present.size(); ++present)
            if (const CuePresentationLibrary::Presentation* presentation = Library.Find(phase.Present[present]))
                for (std::size_t binding = 0; binding < SustainedCount(*presentation); ++binding)
                    (void)Verbs.ReleaseLease(presentation->Sustain[binding].Verb,
                                             OwnerOf(actor, activation, present, binding), Cues.Source(actor));
    }

    // A log's entries since `seen`; a guessed log's are remembered.
    void Discrete(EntityId actor, const AbilityCueLog& log, AbilityPresentationState& state, std::uint16_t& seen,
                  bool first, bool guessing)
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
            // Copied: a verb may move the log it is in.
            const std::optional<GravityFrame> gravityFrame = entry.GravityFrame;
            Cues.Once(entry.Cue, { .Actor = actor, .Target = entry.Target, .Point = entry.Point, .Normal = entry.Normal,
                              .Seed = entry.Seq, .Count = 1, .GravityFrame = gravityFrame ? &*gravityFrame : nullptr });
        }
        // First sight takes the log as it stands, so serials far along compare from there.
        if (first)
            seen = static_cast<std::uint16_t>(log.NextSeq - 1);
    }

    void Gone(EntityId actor, const AbilityPresentationState::Shown& shown)
    {
        if (shown.SustainedPhase == kAbilityNotSustained)
            return;
        if (const AbilityDefinition* gone = Abilities.Get(shown.Ability);
            gone != nullptr && shown.SustainedPhase < gone->Phases.size())
            Unsustain(actor, shown.Activation, gone->Phases[shown.SustainedPhase]);
    }

    void Record(EntityId actor, const AbilityRecord& record, AbilityPresentationState::Shown& shown, bool first)
    {
        if (record.State == AbilityRecordState::Free)
            return;
        if (shown.Activation != record.Identity)
        {
            shown = {};
            shown.Activation = record.Identity;
            shown.Ability = record.Key.Ability;
            shown.Pulses = first ? record.Pulse : 0;
        }
        const AbilityDefinition* definition = Abilities.Get(record.Key.Ability);
        const bool known = definition != nullptr && record.Phase < definition->Phases.size();
        const CueOccurrence occurrence{ .Actor = actor, .Target = record.LastTarget, .Point = record.LastPoint,
                                     .Normal = record.LastNormal, .Seed = record.Pulse, .Count = 1 };
        if (record.Pulse > shown.Pulses && known)
        {
            CueOccurrence pulsed = occurrence;
            pulsed.Count = std::min(record.Pulse - shown.Pulses, kAbilityPulsesPerOccurrence);
            for (const std::uint16_t op : definition->Phases[record.Phase].PulseOps)
                if (definition->Ops[op].Kind == AbilityOpKind::Cue)
                    Cues.Once(definition->Ops[op].Cue, pulsed);
        }
        shown.Pulses = record.Pulse;

        const bool presents = record.State == AbilityRecordState::Live && known
                           && !definition->Phases[record.Phase].Present.empty();
        const std::uint8_t wanted = presents ? record.Phase : kAbilityNotSustained;
        if (shown.SustainedPhase == wanted)
        {
            Update(actor, shown, definition, wanted, occurrence);
            return;
        }
        if (shown.SustainedPhase != kAbilityNotSustained && definition != nullptr
            && shown.SustainedPhase < definition->Phases.size())
            Unsustain(actor, shown.Activation, definition->Phases[shown.SustainedPhase]);
        if (presents)
            Sustain(actor, shown.Activation, definition->Phases[record.Phase], occurrence);
        shown.SustainedPhase = wanted;
        Hold(shown, occurrence);
    }

    static bool Holds(const AbilityPresentationState::Shown& shown, const CueOccurrence& occurrence)
    {
        return shown.HeldTarget == occurrence.Target && shown.HeldPoint == occurrence.Point
            && shown.HeldNormal == occurrence.Normal && shown.HeldSeed == occurrence.Seed;
    }

    static void Hold(AbilityPresentationState::Shown& shown, const CueOccurrence& occurrence)
    {
        shown.HeldTarget = occurrence.Target;
        shown.HeldPoint = occurrence.Point;
        shown.HeldNormal = occurrence.Normal;
        shown.HeldSeed = occurrence.Seed;
    }

    // Gives each lease held for the `sustained` phase that updates the arguments it now reads, where they differ
    // from those it last had.
    void Update(EntityId actor, AbilityPresentationState::Shown& shown, const AbilityDefinition* definition,
                std::uint8_t sustained, const CueOccurrence& occurrence)
    {
        if (sustained == kAbilityNotSustained || Holds(shown, occurrence))
            return;
        const AbilityPhase& phase = definition->Phases[sustained];
        const CueOccurrence held{ .Actor = actor, .Target = shown.HeldTarget, .Point = shown.HeldPoint,
                                  .Normal = shown.HeldNormal, .Seed = shown.HeldSeed, .Count = 1 };
        for (std::size_t present = 0; present < phase.Present.size(); ++present)
            if (const CuePresentationLibrary::Presentation* presentation = Library.Find(phase.Present[present]))
                for (std::size_t binding = 0; binding < SustainedCount(*presentation); ++binding)
                {
                    const CompiledVerbBinding& bound = presentation->Sustain[binding];
                    const VerbDefinition* lease = Verbs.Registry().Get(bound.Verb);
                    if (lease == nullptr || !lease->Updates)
                        continue;
                    const std::span<const AuthoredValue> before = Cues.InputsOf(bound, held);
                    Before.assign(before.begin(), before.end());
                    const std::span<const AuthoredValue> now = Cues.InputsOf(bound, occurrence);
                    if (!std::ranges::equal(Before, now))
                        (void)Verbs.UpdateLease(bound, now, OwnerOf(actor, shown.Activation, present, binding),
                                                Cues.Source(actor));
                }
        Hold(shown, occurrence);
    }

    World& Entities;
    VerbDispatcher& Verbs;
    const CuePresentationLibrary& Library;
    const AbilityRegistry& Abilities;
    CuePresenter Cues;
    std::uint64_t Tick;
    std::vector<AuthoredValue> Before;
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
