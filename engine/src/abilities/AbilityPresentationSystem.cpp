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

namespace
{
const AbilityRecord kNoRecord{};

// The records an actor's abilities show, copied, with those the wire or a guess has superseded left free.
using ShownRecords = std::array<AbilityRecord, kAbilitySlotCapacity>;

[[nodiscard]] bool ReadShown(const World& world, EntityId actor, ShownRecords& records)
{
    const ActiveAbilities* active = world.TryGet<ActiveAbilities>(actor);
    const AbilityActivations* activations = world.TryGetResource<AbilityActivations>();
    if (active == nullptr || activations == nullptr)
        return false;
    for (std::size_t slot = 0; slot < kAbilitySlotCapacity; ++slot)
        records[slot] = IsAbilityRecordShadowed(*active, *activations, slot) ? kNoRecord
                                                                               : activations->Record(*active, slot);
    return true;
}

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
        const AbilityPresentationState* stored = reader.TryGet<AbilityPresentationState>(actor);
        if (stored == nullptr || reader.TryGet<ActiveAbilities>(actor) == nullptr)
            return;
        // Followed in copies, the state written back at the end: a verb a presentation runs may add to the
        // actor and move its rows, so nothing of it is held across one.
        AbilityPresentationState state = *stored;
        const bool first = state.Follow == AbilityPresentationFollow::Unseen;
        Logs(actor, state, first);
        ShownRecords records{};
        if (!ReadShown(Entities, actor, records))
            return;
        FollowRecords(records, state, first);
        for (std::size_t slot = 0; slot < kAbilitySlotCapacity; ++slot)
            if (records[slot].State != AbilityRecordState::Free)
                Record(actor, records[slot], state.Records[slot]);
        state.Follow = AbilityPresentationFollow::Following;
        if (AbilityPresentationState* written = Entities.TryGet<AbilityPresentationState>(actor))
            *written = state;
    }

private:
    void Logs(EntityId actor, AbilityPresentationState& state, bool first)
    {
        const World& reader = Entities;
        if (const AbilityPredictedCues* guessed = reader.TryGet<AbilityPredictedCues>(actor))
            Discrete(actor, guessed->Log, state, state.GuessedCueSeen, first, true);
        if (const AbilityCueLog* log = reader.TryGet<AbilityCueLog>(actor))
            Discrete(actor, *log, state, state.CueSeen, first, false);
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
            const AbilityRecord& record = records[slot];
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

    // A log's entries since `seen`; a guessed log's are remembered.
    void Discrete(EntityId actor, const AbilityCueLog& log, AbilityPresentationState& state, std::uint16_t& seen,
                  bool first, bool guessing)
    {
        // Copied: a verb may move the log they are in.
        std::array<AbilityCueEntry, kAbilityCueLogCapacity> pending{};
        std::size_t count = 0;
        for (const AbilityCueEntry& entry : log.Entries)
            if (entry.Seq != 0 && (first || AbilityCueAfter(entry.Seq, seen)))
                pending[count++] = entry;
        const std::uint16_t from = seen;
        const std::uint16_t newest = static_cast<std::uint16_t>(log.NextSeq - 1);
        std::sort(pending.begin(), pending.begin() + static_cast<std::ptrdiff_t>(count),
                  [from](const AbilityCueEntry& a, const AbilityCueEntry& b) {
                      return static_cast<std::uint16_t>(a.Seq - from) < static_cast<std::uint16_t>(b.Seq - from);
                  });
        for (std::size_t i = 0; i < count; ++i)
        {
            const AbilityCueEntry& entry = pending[i];
            seen = entry.Seq;
            // An actor seen for the first time presents only what is still recent.
            if (first && entry.Tick + kAbilityCueWindowTicks < Tick)
                continue;
            const std::uint64_t occurrence = AbilityCueOccurrence(entry);
            if (guessing)
                state.Guessed[state.NextGuessed++ % kAbilityGuessedCueMemory] = occurrence;
            else if (std::ranges::find(state.Guessed, occurrence) != std::end(state.Guessed))
                continue;
            Cues.Once(entry.Cue, { .Actor = actor, .Target = entry.Target, .Point = entry.Point, .Normal = entry.Normal,
                              .Seed = entry.Seq, .Count = 1,
                              .GravityFrame = entry.GravityFrame ? &*entry.GravityFrame : nullptr });
        }
        // First sight takes the log as it stands, so serials far along compare from there.
        if (first)
            seen = newest;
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
            Pulsed(*definition, phase, occurrence, pulses);
        if (record.State == AbilityRecordState::Live)
            PhasePresents(phase, record, occurrence, shown);
    }

    void Pulsed(const AbilityDefinition& definition, const AbilityPhase& phase, CueOccurrence occurrence,
                std::uint32_t pulses)
    {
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
        for (std::size_t present = 0; present < phase.Present.size(); ++present)
        {
            if (entered)
                Cues.Once(phase.Present[present], occurrence);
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
