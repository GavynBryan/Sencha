#include <prediction/PawnStateReplay.h>

#include "GroundReplay.h"

#include <controller/Aim.h>
#include <controller/LookOrientation.h>
#include <ecs/World.h>
#include <ecs/WorldComponentSchema.h>
#include <movement/CharacterTickStep.h>
#include <movement/HeldMotionHistory.h>
#include <movement/LinkCrossingLog.h>
#include <movement/MovementIntent.h>
#include <movement/components/LinkCrossing.h>
#include <time/ActorTimeSystem.h>
#include <net/ClientPrediction.h>
#include <net/ReplicationLayout.h>
#include <physics/CharacterMoverPool.h>
#include <world/relocation/Relocation.h>
#include <world/relocation/RelocationSerial.h>
#include <world/relocation/RelocationTurns.h>
#include <world/transform/DerivedTransform.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>
#include <zone/CrossingAdmission.h>
#include <zone/RecentLinkExits.h>
#include <zone/ResolvedLinks.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

static_assert(kHeldMotionHistoryTicks >= PawnCommandRing::kDepth,
              "every command replay can run has what held the pawn on its tick");

namespace
{
    constexpr float kSameTurnRadians = 1.0e-5f;

    // What the live ticks left that a replay must not repeat.
    struct LiveState
    {
        std::uint32_t Serial = 0;
        std::optional<RelocationTurns> Turns;
        std::optional<LookOrientation> Look;
        std::optional<WorldTransformHistory> History;
        std::size_t Relocations = 0;
        // What holds the pawn's motion now, which a replayed tick swaps for its own.
        std::vector<std::byte> Holds;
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
        LiveState live{ .Serial = RelocationSerialOf(world, pawn),
                        .Turns = CopyOf<RelocationTurns>(world, pawn),
                        .Look = CopyOf<LookOrientation>(world, pawn),
                        .History = CopyOf<WorldTransformHistory>(world, pawn),
                        .Relocations = relocations != nullptr ? relocations->All().size() : 0,
                        .Holds = {} };
        CopyHeldMotion(world, pawn, live.Holds);
        return live;
    }

    // What held the pawn on `tick` live, or with no record of it, what holds it now.
    // A hold the progress being replayed does not know runs on from the client's
    // own; after the first tick that is only one the authority named otherwise.
    void HoldAsOn(World& world, EntityId pawn, const LiveState& live, std::uint64_t tick)
    {
        const HeldMotionHistory* history = world.TryGetResource<HeldMotionHistory>();
        if (history == nullptr || !history->Restore(world, pawn, tick))
            PutBackHeldMotion(world, pawn, live.Holds);
        else
            history->KeepOwnProgress(world, pawn, tick);
    }

    struct TurnEntry
    {
        std::uint32_t Serial = 0;
        Quatf AimTurnInFrame = Quatf::Identity();
    };

    bool SameTurn(const Quatf& a, const Quatf& b)
    {
        const Quatf between = a.Conjugate() * b;
        return 2.0f * Vec3d(between.X, between.Y, between.Z).Magnitude() <= kSameTurnRadians;
    }

    std::vector<TurnEntry> EntriesAfter(const RelocationTurns& turns, std::uint32_t floor, std::uint32_t through)
    {
        std::vector<TurnEntry> entries;
        for (std::uint32_t index = 0; index < std::min<std::uint32_t>(turns.Count, kRelocationTurnDepth); ++index)
        {
            const std::uint32_t serial = turns.Serials.Values[index];
            if (SerialBefore(floor, serial) && !SerialBefore(through, serial))
                entries.push_back(TurnEntry{ serial, turns.AimTurnsInFrame.Values[index] });
        }
        return entries;
    }

    // The serial of the entry at `index` in whichever list has one; the earlier of the two when both do.
    std::uint32_t EarlierSerialAt(const std::vector<TurnEntry>& a, const std::vector<TurnEntry>& b, std::size_t index)
    {
        if (index >= a.size())
            return b[index].Serial;
        if (index >= b.size())
            return a[index].Serial;
        return SerialBefore(a[index].Serial, b[index].Serial) ? a[index].Serial : b[index].Serial;
    }

    // From the live ticks' frame to the replay's: identity when both histories agree.
    std::optional<Quatf> FacingCorrection(const std::optional<RelocationTurns>& live, std::uint32_t liveSerial,
                                          const RelocationTurns* replayed, std::uint32_t replayedSerial)
    {
        if (!live || replayed == nullptr)
            return liveSerial == replayedSerial ? std::optional(Quatf::Identity()) : std::nullopt;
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
                && SameTurn(a[index].AimTurnInFrame, b[index].AimTurnInFrame);
            if (same)
                continue;
            agreedThrough = EarlierSerialAt(a, b, index) - 1;
            break;
        }
        const std::optional<Quatf> toReplayed = AimTurnBetween(*replayed, agreedThrough, replayedSerial);
        const std::optional<Quatf> toLive = AimTurnBetween(*live, agreedThrough, liveSerial);
        if (!toReplayed || !toLive)
            return std::nullopt;
        return *toReplayed * toLive->Conjugate();
    }

    std::optional<MovementIntent> IntentAt(const World& world, EntityId pawn, const PawnCommandTick& command)
    {
        const std::uint32_t serial = RelocationSerialOf(world, pawn);
        if (serial == command.Serial)
            return command.Intent;
        const RelocationTurns* turns =
            world.IsRegistered<RelocationTurns>() ? world.TryGet<RelocationTurns>(pawn) : nullptr;
        const std::optional<Quatf> since =
            turns != nullptr ? AimTurnBetween(*turns, command.ConfirmedSerial, serial) : std::nullopt;
        if (!since)
            return std::nullopt;
        MovementIntent carried = command.Intent;
        LookOrientation sampled = LookOf(world, pawn);
        sampled.Yaw = command.Yaw;
        sampled.Pitch = command.Pitch;
        const float turn = TurnedLook(sampled, *since * command.AimTurnSinceConfirmed.Conjugate()).YawChange;
        carried.WishDir = Quatf::FromAxisAngle(Vec3d::Up(), turn).RotateVector(carried.WishDir);
        return carried;
    }

    // Which exit the pawn came out of, as the crossing just restored has it: docs/zone/links.md, "Recent exits".
    void RestoreLinkExit(World& world, EntityId pawn, std::uint32_t liveSerial)
    {
        const World& reader = world;
        const ResolvedLinks* links = reader.TryGetResource<ResolvedLinks>();
        const LinkCrossing* restored = reader.TryGetIfRegistered<LinkCrossing>(pawn);
        const bool isComingOut = restored != nullptr && restored->Phase == CrossingPhase::Committed;
        const ResolvedLink* cameThrough = isComingOut && links != nullptr ? links->Find(restored->Link) : nullptr;
        if (cameThrough != nullptr)
            RecordLinkExit(world, pawn, CrossingEndOf(EndOf(*cameThrough, restored->Entered)));
        else if (RelocationSerialOf(reader, pawn) != liveSerial)
            ForgetLinkExit(world, pawn);
    }

    // Through the mover, or the restore is a copy the next sweep discards.
    void PutMoverBack(World& world, CharacterMoverPool& movers, EntityId pawn)
    {
        if (const LocalTransform* restored = std::as_const(world).TryGet<LocalTransform>(pawn))
        {
            (void)movers.RestorePosition(world, pawn, restored->Value.Position);
            // On its ground of that tick, before the next one moves it.
            movers.FindContacts(world, pawn);
        }
    }

    void PutBackLive(World& world, EntityId pawn, const LiveState& live, bool snapped,
                     std::uint32_t& uncarried)
    {
        if (FrameRelocations* relocations = world.TryGetResource<FrameRelocations>())
            relocations->DropAfter(live.Relocations);
        PutBackHeldMotion(world, pawn, live.Holds);

        const std::uint32_t serial = RelocationSerialOf(world, pawn);
        if (live.Look)
        {
            LookOrientation& look = *world.TryGet<LookOrientation>(pawn);
            const std::optional<Quatf> correction = FacingCorrection(
                live.Turns, live.Serial,
                world.IsRegistered<RelocationTurns>() ? world.TryGet<RelocationTurns>(pawn) : nullptr, serial);
            if (!correction)
                ++uncarried;
            const AimAngles aim = TurnedLook(*live.Look, correction.value_or(Quatf::Identity())).Aim;
            look = *live.Look;
            ApplyLook(look, aim.Yaw, aim.Pitch);
        }

        if (serial != live.Serial)
        {
            // What reads its place before the next propagation would find it on the other side of the link.
            if (world.IsRegistered<WorldTransform>() && world.HasComponent<WorldTransform>(pawn))
                world.TryGet<WorldTransform>(pawn)->Value = ComposeWorldTransform(world, pawn);
            RequestTransformHistorySnapForSerial(world, pawn);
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
    RestoreLinkExit(world, pawn, live.Serial);

    GroundReplay ground(world, request.Ground, pawn);
    if (request.Replay && CharacterTickModeSupported(world, pawn))
        ground.ReturnTo(request.AckTick);
    if (request.Movers != nullptr)
        PutMoverBack(world, *request.Movers, pawn);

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
                    HoldAsOn(world, pawn, live, command.Tick);
                    ground.StandAsOn(command.Tick);
                    StepScaledCharacterTick(world, request.Movers, pawn, carried.value_or(command.Intent),
                                            command.Tick, request.FixedDeltaSeconds,
                                            ActorScaleOnTick(world, pawn, command.Tick));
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
