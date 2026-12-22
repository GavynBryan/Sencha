#include <pawn/PawnSteeringSystem.h>

#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <controller/LookIntegrationSystem.h>
#include <ecs/World.h>
#include <input/InputActionResolveSystem.h>
#include <input/InputActionSource.h>
#include <core/logging/Logger.h>
#include <movement/LocomotionMode.h>
#include <movement/MovementRegistration.h>
#include <movement/MovementTags.h>
#include <movement/SteerAlong.h>
#include <movement/components/CharacterMovement.h>
#include <net/PawnCommandCapture.h>
#include <net/PeerCommandRuntime.h>
#include <pawn/MovementInputBinding.h>
#include <pawn/OrbitSteeringSystem.h>

#include <cstdint>

void SteerFromActions(MovementIntent& intent, const AimAngles& aim, const InputActionView& input,
                      const MovementInputBinding& binding, bool swims)
{
    SteerAlong(intent, aim, input.Axis2(binding.Move));
    // Jump on the moment the action set authored: "while held" asks every tick
    // the control is down, so a press just before landing fires on the first
    // grounded tick, and movement's own gate rejects the rest. A swimmer rises
    // for as long as it is held.
    intent.Jump = swims ? input.Held(binding.Jump) : input.Fired(binding.Jump);
    intent.Crouch = input.Held(binding.Crouch);
}

bool IsSwimming(const World& world, EntityId entity)
{
    const LocomotionModeRegistry* modes = world.TryGetResource<LocomotionModeRegistry>();
    const CharacterMovement* movement = world.TryGetIfRegistered<CharacterMovement>(entity);
    return modes != nullptr && movement != nullptr && modes->SwimMode().IsValid()
        && movement->Mode == modes->SwimMode();
}

void UnboundSteeringNotice::Say(std::string_view system)
{
    if (Said || Log == nullptr)
        return;
    Said = true;
    Log->Warn("{}: a body is under control and nothing steers it: the game set no MovementInputBinding", system);
}

void OrderSteeringRule(SystemOrder& order)
{
    order.AfterIfPresent<PawnSteeringSystem, OrbitSteeringSystem>();
    OrderBeforeMovement(order);
    order.BeforeIfPresent<PawnCommandCaptureSystem>();
}

void PawnSteeringSystem::Order(SystemOrder& order)
{
    // On the tick record, along the orientation this frame's aim produced, and
    // before a client captures the command it sends.
    order.After<InputActionResolveSystem, LookIntegrationSystem>();
    OrderBeforeMovement(order);
    order.AfterIfPresent<PeerCommandFeedSystem>();
    order.BeforeIfPresent<PawnCommandCaptureSystem>();
}

void PawnSteeringSystem::FixedLogic(FixedLogicContext& ctx)
{
    World& world = ctx.Entities;
    const MovementTags* tags = world.TryGetResource<MovementTags>();
    const MovementInputBinding* binding = world.TryGetResource<MovementInputBinding>();
    if (tags == nullptr || !world.IsRegistered<MovementIntent>() || !world.IsRegistered<GameplayTagContainer>()
        || !world.IsRegistered<LookOrientation>())
        return;

    // Each body steers from its own source: this machine's devices for the
    // player here, a peer's commands for everyone else.
    const InputActionSources sources(world);
    // Cached across ticks: constructing a query scans the archetypes.
    if (!Steer)
        Steer.emplace(world);
    Steer->ForEachChunkIn(ctx.Partitions, [&](auto& view) {
        auto intents = view.template Write<MovementIntent>();
        const auto entityTags = view.template Read<GameplayTagContainer>();
        const auto orientations = view.template Read<LookOrientation>();
        for (std::uint32_t index = 0; index < view.Count(); ++index)
        {
            if (!entityTags[index].HasExact(tags->Controlled))
                continue;
            if (binding == nullptr)
            {
                Unbound.Say("PawnSteeringSystem");
                return;
            }
            const EntityId steered = view.Entity(index);
            // This tick's actions, not the frame's: a frame that runs several
            // ticks steers each of them, and one that runs none steers nothing.
            const AimAngles aim{ .Yaw = orientations[index].Yaw, .Pitch = orientations[index].Pitch };
            SteerFromActions(intents[index], aim, sources.TickFor(steered), *binding, IsSwimming(world, steered));
        }
    });
}

PawnSteeringSystem& RegisterPawnSteering(EngineSchedule& schedule, Logger& log)
{
    PawnSteeringSystem& steering = schedule.Register<PawnSteeringSystem>();
    steering.Unbound.Log = &log;
    return steering;
}
