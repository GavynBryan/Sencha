#include <abilities/AbilityPredictionJournal.h>

#include <abilities/AbilityActivations.h>
#include <abilities/AbilityLeases.h>
#include <abilities/AbilityWrappingCount.h>
#include <ecs/World.h>

#include <algorithm>

namespace
{
// The slot holding `identity`: the authority's record of it, or this machine's guess.
int SlotOf(const ActiveAbilities& active, const AbilityActivations& activations, std::uint64_t identity, bool guessed)
{
    const std::size_t first = guessed ? kAbilityRecordCapacity : 0;
    const std::size_t end = guessed ? kAbilitySlotCapacity : kAbilityRecordCapacity;
    for (std::size_t i = first; i < end; ++i)
    {
        const AbilityRecord& record = activations.Record(active, i);
        if (record.State != AbilityRecordState::Free && record.Identity == identity && record.Predicted == guessed)
            return static_cast<int>(i);
    }
    return -1;
}

int FreeGuessSlot(const ActiveAbilities& active, const AbilityActivations& activations)
{
    for (std::size_t i = kAbilityRecordCapacity; i < kAbilitySlotCapacity; ++i)
        if (activations.Record(active, i).State == AbilityRecordState::Free)
            return static_cast<int>(i);
    return -1;
}

// Back in its own slot, beside the authority's copy rather than over it, so the
// image the next snapshot lands on stays the authority's.
void Place(ActiveAbilities& active, AbilityActivations& activations, EntityId actor, const AbilityRecord& guess,
           const AbilityRecordLocals& values)
{
    const int own = SlotOf(active, activations, guess.Identity, true);
    const int slot = own >= 0 ? own : FreeGuessSlot(active, activations);
    if (slot < 0)
        return;
    AbilityActivation& activation = activations.Ensure(active, static_cast<std::size_t>(slot), actor);
    activation.Record = guess;
    activation.Locals = values;
}

// Takes into a guess what the authority's pulses gave beyond it, which is shown late and never taken back. A guess that
// goes on comes to a later phase by itself.
void TakePulseCuesBeyond(AbilityPulseCues& guess, const AbilityPulseCues& word, bool guessGoesOn)
{
    if (!guessGoesOn && AbilityCountAfter(word.PhaseChanges, guess.PhaseChanges))
        guess = word;
    if (word.PhaseChanges != guess.PhaseChanges || word.Phase != guess.Phase)
        return;
    for (std::size_t cue = 0; cue < kAbilityPulseCueCapacity; ++cue)
        if (AbilityCountAfter(word.Cues[cue].Given, guess.Cues[cue].Given))
            guess.Cues[cue] = word.Cues[cue];
}

void Forget(ActiveAbilities& active, AbilityActivations& activations, std::uint64_t identity)
{
    if (const int own = SlotOf(active, activations, identity, true); own >= 0)
        activations.Free(active, static_cast<std::size_t>(own));
}
}

bool AbilityPredictionJournal::Track(EntityId actor, const AbilityRecord& record, const AbilityRecordLocals& locals,
                                     std::uint64_t lastStart)
{
    return Guesses.Add(Guess{ actor, record, locals, lastStart }, record.Key.CommandTick);
}

void AbilityPredictionJournal::Note(World& world, EntityId actor)
{
    const ActiveAbilities* active = static_cast<const World&>(world).TryGet<ActiveAbilities>(actor);
    const AbilityActivations* activations = world.TryGetResource<AbilityActivations>();
    if (active == nullptr || activations == nullptr)
        return;
    for (std::size_t slot = kAbilityRecordCapacity; slot < kAbilitySlotCapacity; ++slot)
    {
        const AbilityRecord& record = activations->Record(*active, slot);
        if (!record.Predicted || record.State == AbilityRecordState::Free)
            continue;
        // A guess the journal has decided is not tracked again while it lingers.
        if (Guess* known = Guesses.Find([&](const Guess& guess) {
                return guess.Actor == actor && guess.Record.Identity == record.Identity;
            }))
        {
            known->Record = record;
            known->Locals = activations->Locals(*active, slot);
        }
    }
}

void AbilityPredictionJournal::Reconcile(World& world, std::uint64_t acknowledgedCommand, VerbDispatcher* verbs)
{
    AbilityActivations& activations = world.GetResource<AbilityActivations>();
    const auto activeOf = [&](const Guess& guess) -> ActiveAbilities* {
        return world.IsAlive(guess.Actor) ? world.TryGet<ActiveAbilities>(guess.Actor) : nullptr;
    };
    Guesses.Reconcile(
        acknowledgedCommand,
        [&](Guess& guess) {
            ActiveAbilities* active = activeOf(guess);
            if (active == nullptr)
                return false;
            const int slot = SlotOf(*active, activations, guess.Record.Identity, false);
            const bool live = guess.Record.State == AbilityRecordState::Live;
            if (slot < 0 && acknowledgedCommand < guess.LastStart)
            {
                Place(*active, activations, guess.Actor, guess.Record, guess.Locals);
                return true;
            }
            if (slot < 0)
            {
                // The authority ran the last command it could start on and started nothing: a guess it refused.
                if (live)
                    ReleaseAbilityLeases(verbs, guess.Actor, guess.Record, acknowledgedCommand);
                Forget(*active, activations, guess.Record.Identity);
                return false;
            }
            const AbilityRecord& word = activations.Record(*active, static_cast<std::size_t>(slot));
            TakePulseCuesBeyond(guess.Record.PulseCues, word.PulseCues, live && word.State == AbilityRecordState::Live);
            if (live && word.State == AbilityRecordState::Lingering)
            {
                // The authority ended it: so does this machine, with the authority's reason.
                ReleaseAbilityLeases(verbs, guess.Actor, guess.Record, acknowledgedCommand);
                guess.Record.State = AbilityRecordState::Lingering;
                guess.Record.EndReason = word.EndReason;
                guess.Record.EndElement = word.EndElement;
                guess.Record.EndTick = word.EndTick;
                Place(*active, activations, guess.Actor, guess.Record, guess.Locals);
                return false;
            }
            Place(*active, activations, guess.Actor, guess.Record, guess.Locals);
            // A guess that ended here is kept while the authority's copy still runs.
            return live || word.State == AbilityRecordState::Live;
        },
        [&](Guess& guess) {
            if (ActiveAbilities* active = activeOf(guess))
                Place(*active, activations, guess.Actor, guess.Record, guess.Locals);
        });
}
