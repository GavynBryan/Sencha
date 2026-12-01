#include <net/PawnCommandCapture.h>

#include <controller/LookOrientation.h>
#include <ecs/World.h>
#include <input/InputActionState.h>
#include <movement/MovementIntent.h>
#include <world/relocation/RelocationSerial.h>
#include <world/relocation/RelocationTurns.h>

#include <algorithm>
#include <cstring>

namespace
{
    // Falls back to the sampled frame when the authority has confirmed nothing
    // yet or the turns since are no longer kept; such a command may name a serial
    // the authority has not reached, and it runs there as sampled.
    void FrameInConfirmedSerial(const World& world, ClientPrediction& prediction, EntityId pawn,
                                PawnCommandTick& record)
    {
        record.Serial = RelocationSerialOf(world, pawn);
        record.ConfirmedSerial = record.Serial;
        record.TurnSinceConfirmed = 0.0f;
        const ComponentTypeId serialType = ResolveComponentTypeId<RelocationSerial>();
        const std::span<std::byte> confirmedBytes = prediction.AuthoritativeBytes(serialType);
        const RelocationTurns* turns =
            world.IsRegistered<RelocationTurns>() ? world.TryGet<RelocationTurns>(pawn) : nullptr;
        if (!prediction.HasAuthoritativeState(serialType) || confirmedBytes.size() != sizeof(RelocationSerial)
            || turns == nullptr)
            return;
        RelocationSerial confirmed;
        std::memcpy(&confirmed, confirmedBytes.data(), sizeof(confirmed));
        if (const std::optional<float> turn = TurnBetween(*turns, confirmed.Value, record.Serial))
        {
            record.ConfirmedSerial = confirmed.Value;
            record.TurnSinceConfirmed = *turn;
        }
    }
}

void PawnCommandCaptureSystem::FixedLogic(FixedLogicContext& ctx)
{
    if (Prediction == nullptr || Clock == nullptr)
        return;

    const EntityId pawn = Prediction->Predicted();
    if (!pawn.IsValid() || !ctx.Entities.IsAlive(pawn))
        return;
    // Without a shared clock there is no name to file the tick under that the
    // authority would recognise, and a record it cannot place is a record it
    // cannot acknowledge.
    if (!Clock->HasEstimate())
        return;

    PawnCommandTick record;
    // Far enough ahead that the command lands before the authority reaches the
    // tick it asks for. This is the name both machines use for it.
    record.Tick = Clock->CommandTickAt(ctx.Time.TickIndex);

    // Not every driven thing walks. A fixed gun has an aim and a trigger and no
    // intent to move at all, and a subject without one still has to be heard:
    // the actions are what the authority derives from, and the aim is what its
    // body is turned by. Absent, the record carries the zeroed intent it was
    // built with, which replays as a tick nobody asked to move on.
    if (const MovementIntent* intent = ctx.Entities.TryGet<MovementIntent>(pawn))
        record.Intent = *intent;

    if (const LookOrientation* look = ctx.Entities.TryGet<LookOrientation>(pawn))
    {
        record.Yaw = look->Yaw;
        record.Pitch = look->Pitch;
    }

    FrameInConfirmedSerial(ctx.Entities, *Prediction, pawn, record);

    // The raw actions the authority re-derives its own intent from. What was
    // derived here travels beside them so a replay does not have to redo it,
    // but the authority never trusts the derivation -- only the actions.
    if (const InputActionState* actions =
            ctx.Entities.TryGetResource<InputActionState>();
        actions != nullptr && actions->HistoryCount() > 0)
    {
        const InputActionTickRecord source = actions->History(0);
        record.ActionCount = static_cast<std::uint8_t>(
            std::min<std::size_t>(source.Values.size(), kNetMaxCommandActions));
        for (std::uint8_t index = 0; index < record.ActionCount; ++index)
            record.Actions[index] = source.Values[index];
        // An edge for an action the command cannot carry would name nothing.
        if (source.Edges != nullptr)
            for (const InputActionEdge& edge : source.Edges->View())
                if (edge.Action < record.ActionCount)
                    record.Edges.Append(edge);
    }

    Prediction->Commands().Push(record);
}
