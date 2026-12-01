#include <prediction/PawnStateReplay.h>

#include <controller/LookOrientation.h>
#include <ecs/World.h>
#include <ecs/WorldComponentSchema.h>
#include <movement/CharacterTickStep.h>
#include <movement/LinkTraversal.h>
#include <movement/MovementIntent.h>
#include <time/ActorTimeSystem.h>
#include <net/ClientPrediction.h>
#include <net/ReplicationLayout.h>
#include <physics/CharacterMoverPool.h>
#include <world/relocation/Relocation.h>
#include <world/relocation/RelocationSerial.h>
#include <world/relocation/RelocationTurns.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>

#include <algorithm>
#include <cmath>
#include <optional>

namespace
{
    // Two machines computing one link's mapping agree to the bit; this only
    // absorbs a turn that crossed the wire.
    constexpr float kSameTurnRadians = 1.0e-5f;

    // What the live ticks left that a replay re-derives and must not repeat:
    // the owner's aim, which no snapshot carries, and the drawn history.
    struct LiveState
    {
        std::uint32_t Serial = 0;
        std::optional<RelocationTurns> Turns;
        std::optional<LookOrientation> Look;
        std::optional<WorldTransformHistory> History;
        std::size_t Relocations = 0;
    };

    template <typename T>
    std::optional<T> CopyOf(const World& world, EntityId entity)
    {
        const T* value = world.IsRegistered<T>() ? world.TryGet<T>(entity) : nullptr;
        return value != nullptr ? std::optional<T>(*value) : std::nullopt;
    }

    LiveState CaptureLive(const World& world, EntityId pawn)
    {
        const FrameRelocations* relocations = world.TryGetResource<FrameRelocations>();
        return LiveState{ .Serial = RelocationSerialOf(world, pawn),
                          .Turns = CopyOf<RelocationTurns>(world, pawn),
                          .Look = CopyOf<LookOrientation>(world, pawn),
                          .History = CopyOf<WorldTransformHistory>(world, pawn),
                          .Relocations = relocations != nullptr ? relocations->All().size() : 0 };
    }

    struct TurnEntry
    {
        std::uint32_t Serial = 0;
        float Yaw = 0.0f;
    };

    std::vector<TurnEntry> EntriesAfter(const RelocationTurns& turns, std::uint32_t floor, std::uint32_t through)
    {
        std::vector<TurnEntry> entries;
        for (std::uint32_t index = 0; index < std::min<std::uint32_t>(turns.Count, kRelocationTurnDepth); ++index)
        {
            const std::uint32_t serial = turns.Serials.Values[index];
            if (SerialBefore(floor, serial) && !SerialBefore(through, serial))
                entries.push_back(TurnEntry{ serial, turns.Yaws.Values[index] });
        }
        return entries;
    }

    // The turn about world up from the frame the live ticks left the owner's aim
    // in to the frame the replay ends in: zero when both histories agree, and
    // the missing mapping's turn when one of them crossed and the other did not.
    std::optional<float> FacingCorrection(const std::optional<RelocationTurns>& live, std::uint32_t liveSerial,
                                          const RelocationTurns* replayed, std::uint32_t replayedSerial)
    {
        if (!live || replayed == nullptr)
            return liveSerial == replayedSerial ? std::optional<float>(0.0f) : std::nullopt;
        const std::uint32_t floor = SerialBefore(live->Floor, replayed->Floor) ? replayed->Floor : live->Floor;
        const std::uint32_t shared = SerialBefore(liveSerial, replayedSerial) ? liveSerial : replayedSerial;
        if (SerialBefore(shared, floor))
            return std::nullopt;
        const std::vector<TurnEntry> a = EntriesAfter(*live, floor, shared);
        const std::vector<TurnEntry> b = EntriesAfter(*replayed, floor, shared);
        std::uint32_t agreedThrough = shared;
        for (std::size_t index = 0; index < std::max(a.size(), b.size()); ++index)
        {
            const bool same = index < a.size() && index < b.size() && a[index].Serial == b[index].Serial
                && std::abs(a[index].Yaw - b[index].Yaw) <= kSameTurnRadians;
            if (same)
                continue;
            const std::uint32_t first = index >= a.size() ? b[index].Serial
                : index >= b.size()                       ? a[index].Serial
                : SerialBefore(a[index].Serial, b[index].Serial) ? a[index].Serial
                                                                 : b[index].Serial;
            agreedThrough = first - 1;
            break;
        }
        const std::optional<float> toReplayed = TurnBetween(*replayed, agreedThrough, replayedSerial);
        const std::optional<float> toLive = TurnBetween(*live, agreedThrough, liveSerial);
        if (!toReplayed || !toLive)
            return std::nullopt;
        return *toReplayed - *toLive;
    }

    // A command sampled under another relocation serial than the pawn is now at
    // is carried through the turns between, from the confirmed frame it names.
    std::optional<MovementIntent> IntentAt(const World& world, EntityId pawn, const PawnCommandTick& command)
    {
        const std::uint32_t serial = RelocationSerialOf(world, pawn);
        if (serial == command.Serial)
            return command.Intent;
        const RelocationTurns* turns =
            world.IsRegistered<RelocationTurns>() ? world.TryGet<RelocationTurns>(pawn) : nullptr;
        const std::optional<float> since =
            turns != nullptr ? TurnBetween(*turns, command.ConfirmedSerial, serial) : std::nullopt;
        if (!since)
            return std::nullopt;
        MovementIntent carried = command.Intent;
        carried.WishDir =
            Quatf::FromAxisAngle(Vec3d::Up(), *since - command.TurnSinceConfirmed).RotateVector(carried.WishDir);
        return carried;
    }

    void PutBackLive(World& world, EntityId pawn, const LiveState& live, bool snapped,
                     std::uint32_t& uncarried)
    {
        if (FrameRelocations* relocations = world.TryGetResource<FrameRelocations>())
            relocations->DropAfter(live.Relocations);

        const std::uint32_t serial = RelocationSerialOf(world, pawn);
        if (live.Look)
        {
            LookOrientation& look = *world.TryGet<LookOrientation>(pawn);
            const std::optional<float> correction = FacingCorrection(
                live.Turns, live.Serial,
                world.IsRegistered<RelocationTurns>() ? world.TryGet<RelocationTurns>(pawn) : nullptr, serial);
            if (!correction)
                ++uncarried;
            look = *live.Look;
            look.Yaw += correction.value_or(0.0f);
        }

        if (serial != live.Serial)
        {
            if (!snapped)
                RequestTransformHistorySnap(world, pawn);
            EnsureLinkCrossings(world).Events.push_back(LinkCrossingEvent{
                .Kind = LinkCrossingEventKind::Reconciled, .Entity = pawn, .Origin = LinkCrossingOrigin::Replayed });
        }
        else if (!snapped && live.History)
            *world.TryGet<WorldTransformHistory>(pawn) = *live.History;
    }
}

void CollectUnresumedPredictedComponents(const ReplicationLayout& layout,
                                         std::vector<std::string_view>& out)
{
    out.clear();
    for (const ReplicatedComponent& component : layout.Components())
    {
        if (component.Predicted && !CharacterTickResumes(component.Type))
            out.push_back(component.Name);
    }
}

PawnReplayResult ReplayPawnState(const PawnReplayRequest& request)
{
    PawnReplayResult result;
    if (request.Entities == nullptr || request.Schema == nullptr
        || request.Prediction == nullptr)
    {
        return result;
    }

    World& world = *request.Entities;
    ClientPrediction& prediction = *request.Prediction;
    const EntityId pawn = prediction.Predicted();
    if (!pawn.IsValid() || !world.IsAlive(pawn))
        return result;

    const LocalTransform* before = world.TryGet<LocalTransform>(pawn);
    const Vec3d start = before == nullptr ? Vec3d::Zero() : before->Value.Position;
    const LiveState live = CaptureLive(world, pawn);
    const LinkCrossingReplay replaying(world);

    // Everything the authority has said about this pawn, back onto the pawn.
    // Not the position alone: the velocity it was carrying and what it was
    // standing on are what the ticks after this one are derived from.
    if (!prediction.RestoreTo(world, *request.Schema, pawn))
        return result;
    result.Ran = true;

    if (request.Movers != nullptr)
    {
        // Through the mover, or the restore is a copy the next sweep discards.
        const LocalTransform* restored = world.TryGet<LocalTransform>(pawn);
        if (restored != nullptr)
        {
            (void)request.Movers->RestorePosition(world, pawn,
                                                  restored->Value.Position);
        }
    }

    // Ticks at or below the acknowledgement are accounted for by the state just
    // restored, so re-running them would apply the same input twice.
    prediction.Commands().DropThrough(request.AckTick);

    const auto snapTo = [&](const Vec3d& position) {
        result.Snapped = true;
        prediction.Commands().Clear();
        if (request.Movers != nullptr)
            (void)request.Movers->SetPosition(world, pawn, position);
        else
            RequestTransformHistorySnap(world, pawn);
    };

    // A driven subject a character tick was never going to move -- a fixed gun,
    // or anything else with an aim and a trigger and no way to walk -- has not
    // diverged from the authority, so the restore above is the whole answer.
    //
    // Deliberately not snapped. A snap discards every unanswered command, and
    // for a subject whose input is entirely actions those records are the only
    // copy of a trigger pull: the window that exists to survive a lost datagram
    // would be emptied on every snapshot instead.
    if (request.Replay && CharacterTickSubject(world, pawn))
    {
        // Rules this machine does not implement. Replaying under the wrong ones
        // would be a quiet disagreement; moving the pawn is a visible one.
        // Asked before the loop rather than inside it, because a pawn under
        // rules this cannot re-run has to be snapped even when there is no
        // unanswered tick to run.
        if (!CharacterTickModeSupported(world, pawn))
        {
            const LocalTransform* pose = world.TryGet<LocalTransform>(pawn);
            snapTo(pose == nullptr ? start : pose->Value.Position);
        }
        else
        {
            std::uint32_t replayed = 0;
            const bool complete = prediction.Commands().ForEachAfter(
                request.AckTick, [&](const PawnCommandTick& command) {
                    // The predicted pawn lives on the command timeline, so a command's
                    // tick is the tick its animation and root motion ran on live.
                    const std::optional<MovementIntent> carried = IntentAt(world, pawn, command);
                    if (!carried)
                        ++result.CommandsRunAsSampled;
                    StepScaledCharacterTick(world, request.Movers, pawn, carried.value_or(command.Intent),
                                            command.Tick, request.FixedDeltaSeconds,
                                            ActorScaleOnTick(world, pawn, command.Tick), request.Gravity,
                                            request.UpAxis);
                    ++replayed;
                });

            if (!complete)
            {
                // A stall longer than the window this machine keeps. Some tick
                // the authority has not answered has already been forgotten, so
                // replaying what is left would skip input it is about to apply.
                const LocalTransform* pose = world.TryGet<LocalTransform>(pawn);
                snapTo(pose == nullptr ? start : pose->Value.Position);
            }
            else
            {
                result.TicksReplayed = replayed;
            }
        }
    }

    PutBackLive(world, pawn, live, result.Snapped, result.FacingsUncorrected);

    if (const LocalTransform* after = world.TryGet<LocalTransform>(pawn))
        result.ResetMeters = (after->Value.Position - start).Magnitude();
    prediction.NoteReconcile(result.TicksReplayed, result.ResetMeters,
                             result.Snapped);
    prediction.NoteUncarried(result.CommandsRunAsSampled + result.FacingsUncorrected);
    return result;
}
