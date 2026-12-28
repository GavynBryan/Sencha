#include <abilities/ActiveAbilitiesWire.h>

#include <abilities/AbilityActivations.h>
#include <abilities/AbilityRegistry.h>
#include <ecs/World.h>

#include <algorithm>
#include <array>
#include <span>

namespace
{
std::array<ActiveAbilityWireRecord*, kAbilityRecordCapacity> RecordsOf(ActiveAbilitiesWire& wire)
{
    return { &wire.R0, &wire.R1, &wire.R2, &wire.R3, &wire.R4, &wire.R5 };
}

std::array<const ActiveAbilityWireRecord*, kAbilityRecordCapacity> RecordsOf(const ActiveAbilitiesWire& wire)
{
    return { &wire.R0, &wire.R1, &wire.R2, &wire.R3, &wire.R4, &wire.R5 };
}

constexpr std::size_t kPulseCueList = 0;
constexpr std::size_t kPulseHitList = 1;
constexpr std::size_t kFrameList = 2;

// Each names a cue's member by the cue's number.
template <typename Cues>
auto PointsOf(Cues& cues)
{
    return std::array{ &cues.Point0, &cues.Point1, &cues.Point2, &cues.Point3 };
}
template <typename Hits>
auto NormalsOf(Hits& hits)
{
    return std::array{ &hits.Normal0, &hits.Normal1, &hits.Normal2, &hits.Normal3 };
}
template <typename Hits>
auto TargetsOf(Hits& hits)
{
    return std::array{ &hits.Target0, &hits.Target1, &hits.Target2, &hits.Target3 };
}
template <typename Frames>
auto CueFramesOf(Frames& frames)
{
    return std::array{ &frames.Cue0, &frames.Cue1, &frames.Cue2, &frames.Cue3 };
}

std::uint32_t TwoHalves(std::uint16_t low, std::uint16_t high)
{
    return static_cast<std::uint32_t>(low) | static_cast<std::uint32_t>(high) << 16;
}
std::uint16_t LowHalf(std::uint32_t two) { return static_cast<std::uint16_t>(two); }
std::uint16_t HighHalf(std::uint32_t two) { return static_cast<std::uint16_t>(two >> 16); }

void PulseCuesToWire(const ReplicationWireContext& context, const AbilityPulseCues& pulses,
                     ActiveAbilityWirePulseCues& cues, ActiveAbilityWirePulseHits& hits, ActiveAbilityWireFrames& frames)
{
    cues.Given01 = TwoHalves(pulses.Cues[0].Given, pulses.Cues[1].Given);
    cues.Given23 = TwoHalves(pulses.Cues[2].Given, pulses.Cues[3].Given);
    cues.Which = static_cast<std::uint32_t>(pulses.LatestCue) | static_cast<std::uint32_t>(pulses.Phase) << 8
               | static_cast<std::uint32_t>(pulses.PhaseChanges) << 16;
    for (std::size_t cue = 0; cue < kAbilityPulseCueCapacity; ++cue)
    {
        const AbilityCuePlace& place = pulses.Cues[cue].Place;
        *PointsOf(cues)[cue] = place.Point;
        *NormalsOf(hits)[cue] = place.Normal;
        *TargetsOf(hits)[cue] = context.WireEntity(place.Target);
        *CueFramesOf(frames)[cue] = place.GravityFrame;
    }
}

AbilityPulseCues PulseCuesFromWire(const ReplicationWireContext& context, const ActiveAbilityWirePulseCues& cues,
                                   const ActiveAbilityWirePulseHits& hits, const ActiveAbilityWireFrames& frames)
{
    const std::uint16_t given[] = { LowHalf(cues.Given01), HighHalf(cues.Given01), LowHalf(cues.Given23),
                                    HighHalf(cues.Given23) };
    AbilityPulseCues pulses;
    for (std::size_t cue = 0; cue < kAbilityPulseCueCapacity; ++cue)
        pulses.Cues[cue] = { .Place = { .Point = *PointsOf(cues)[cue],
                                        .Normal = *NormalsOf(hits)[cue],
                                        .Target = context.LocalEntity(*TargetsOf(hits)[cue]),
                                        .GravityFrame = *CueFramesOf(frames)[cue] },
                             .Given = given[cue] };
    // An index into Cues, whatever a peer says.
    pulses.LatestCue = static_cast<std::uint8_t>(std::min<std::size_t>(cues.Which & 0xFF, kAbilityPulseCueCapacity - 1));
    pulses.Phase = static_cast<std::uint8_t>(cues.Which >> 8);
    pulses.PhaseChanges = HighHalf(cues.Which);
    return pulses;
}

const AbilityRegistry* AbilitiesOf(const ReplicationWireContext& context)
{
    return context.Entities != nullptr ? context.Entities->TryGetResource<AbilityRegistry>() : nullptr;
}
}

void ReplicationCodec<ActiveAbilities>::ToWire(const ReplicationWireContext& context, const ActiveAbilities& active,
                                               ReplicationImage& image)
{
    const AbilityRegistry* abilities = AbilitiesOf(context);
    const AbilityActivations* activations =
        context.Entities != nullptr ? context.Entities->TryGetResource<AbilityActivations>() : nullptr;
    for (const std::size_t list : { kPulseCueList, kPulseHitList, kFrameList })
        (void)image.ResizeElements(list, kAbilityRecordCapacity);
    // Taken once every list has its length, since making one longer moves the rest.
    const auto cues = image.Resize<ActiveAbilityWirePulseCues>(kPulseCueList, kAbilityRecordCapacity);
    const auto hits = image.Resize<ActiveAbilityWirePulseHits>(kPulseHitList, kAbilityRecordCapacity);
    const auto frames = image.Resize<ActiveAbilityWireFrames>(kFrameList, kAbilityRecordCapacity);
    const auto records = RecordsOf(image.HeadAs<ActiveAbilitiesWire>());
    for (std::size_t i = 0; i < kAbilityRecordCapacity; ++i)
    {
        ActiveAbilityWireRecord& out = *records[i];
        out = ActiveAbilityWireRecord{};
        cues[i] = ActiveAbilityWirePulseCues{};
        hits[i] = ActiveAbilityWirePulseHits{};
        frames[i] = ActiveAbilityWireFrames{};
        if (activations == nullptr)
            continue;
        const AbilityRecord& record = activations->Record(active, i);
        if (record.State == AbilityRecordState::Free)
            continue;
        out.Ticks.Values[0] = record.Key.CommandTick;
        out.Words.Values[0] = abilities != nullptr ? abilities->WireKey(record.Key.Ability) : 0u;
        out.Words.Values[1] = static_cast<std::uint32_t>(record.Key.Origin)
                            | static_cast<std::uint32_t>(record.State) << 8
                            | static_cast<std::uint32_t>(record.Phase) << 16
                            | static_cast<std::uint32_t>(record.EndReason) << 24;
        out.Words.Values[2] = record.EndElement;
        out.Words.Values[3] = record.Grant.Value;
        out.Ticks.Values[1] = record.PhaseStart;
        out.Ticks.Values[2] = record.EndTick;
        frames[i].Phase = record.PhaseGravityFrame;
        PulseCuesToWire(context, record.PulseCues, cues[i], hits[i], frames[i]);
    }
}

void ReplicationCodec<ActiveAbilities>::FromWire(const ReplicationWireContext& context, const ReplicationImage& image,
                                                 ActiveAbilities& active)
{
    const AbilityRegistry* abilities = AbilitiesOf(context);
    AbilityActivations* activations =
        context.Receiving != nullptr ? context.Receiving->TryGetResource<AbilityActivations>() : nullptr;
    if (activations == nullptr)
        return;
    const auto records = RecordsOf(image.HeadAs<ActiveAbilitiesWire>());
    const auto cues = image.List<ActiveAbilityWirePulseCues>(kPulseCueList);
    const auto hits = image.List<ActiveAbilityWirePulseHits>(kPulseHitList);
    const auto frames = image.List<ActiveAbilityWireFrames>(kFrameList);
    // A peer may send a list of any length up to its most.
    const std::size_t told = std::min({ cues.size(), hits.size(), frames.size() });
    for (std::size_t i = 0; i < kAbilityRecordCapacity; ++i)
    {
        const ActiveAbilityWireRecord& in = *records[i];
        const auto state = static_cast<AbilityRecordState>(static_cast<std::uint8_t>(in.Words.Values[1] >> 8));
        if (state == AbilityRecordState::Free)
        {
            activations->Free(active, i);
            continue;
        }
        AbilityRecord& record = activations->Ensure(active, i, context.Entity).Record;
        record = AbilityRecord{};
        record.State = state;
        record.Key.CommandTick = in.Ticks.Values[0];
        record.Key.Ability = abilities != nullptr ? abilities->FindByWireKey(in.Words.Values[0]) : AbilityId{};
        record.Key.Origin = static_cast<std::uint8_t>(in.Words.Values[1]);
        record.Phase = static_cast<std::uint8_t>(in.Words.Values[1] >> 16);
        record.EndReason = static_cast<AbilityEndReason>(static_cast<std::uint8_t>(in.Words.Values[1] >> 24));
        record.EndElement = static_cast<std::uint16_t>(in.Words.Values[2]);
        record.Grant = AbilityGrantId{ in.Words.Values[3] };
        record.PhaseStart = in.Ticks.Values[1];
        record.EndTick = in.Ticks.Values[2];
        record.Identity = AbilityActivationIdentity(record.Key, in.Words.Values[0], record.Grant);
        if (i < told)
        {
            record.PhaseGravityFrame = frames[i].Phase;
            record.PulseCues = PulseCuesFromWire(context, cues[i], hits[i], frames[i]);
        }
    }
}
