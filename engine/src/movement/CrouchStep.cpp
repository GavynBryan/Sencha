#include <movement/CrouchStep.h>

#include <app/GameContexts.h>
#include <controller/AimOrigin.h>
#include <ecs/Query.h>
#include <ecs/World.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <movement/CharacterRoom.h>
#include <movement/MovementIntent.h>
#include <movement/components/CharacterCrouch.h>
#include <movement/components/CharacterFacts.h>
#include <physics/CharacterMoverPool.h>
#include <physics/PhysicsStepSystem.h>
#include <physics/components/CharacterController.h>
#include <physics/components/CharacterMoverSuspended.h>
#include <time/ActorTime.h>
#include <world/GravityFrame.h>
#include <world/SimulationTimeline.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>
#include <cstdint>
#include <utility>

namespace
{
float HeightOf(const CharacterCrouch& crouch, float lowered)
{
    return crouch.StandingHeight - lowered;
}

float EyeOffset(const CharacterCrouch& crouch, float lowered)
{
    return 0.5f * HeightOf(crouch, lowered) - crouch.EyeBelowTop;
}

// Makes the body as tall as its crouch says, about its centre.
void Fit(World& world, CharacterMoverPool* movers, EntityId entity)
{
    const World& reader = world;
    const CharacterCrouch& crouch = *reader.TryGet<CharacterCrouch>(entity);
    const float height = HeightOf(crouch, crouch.Lowered);
    const float eye = EyeOffset(crouch, crouch.Lowered);
    if (const AimOrigin* aim = reader.TryGetIfRegistered<AimOrigin>(entity); aim != nullptr && aim->Offset.Y != eye)
        world.TryGet<AimOrigin>(entity)->Offset.Y = eye;
    if (reader.TryGet<CharacterController>(entity)->Height == height)
        return;
    world.TryGet<CharacterController>(entity)->Height = height;
    if (movers != nullptr)
        movers->SetHeight(world, entity, height);
}

// Which point of the body stays where it is as its height changes: the feet of one that stands on something,
// and the middle of one in the air, so that only its sweep takes its middle anywhere near a link.
enum class Held : std::uint8_t
{
    Feet,
    Middle,
};

Held HeldPointOf(const World& world, EntityId entity)
{
    const SupportState* support = world.TryGetIfRegistered<SupportState>(entity);
    return support == nullptr || support->Kind == SupportKind::Stable ? Held::Feet : Held::Middle;
}

// Whether the body may be `taller` metres taller, `held` staying where it is.
bool HasRoomToRise(const World& world, CharacterMoverPool* movers, EntityId entity, const Vec3d& centre, float taller,
                   Held held)
{
    if (movers == nullptr)
        return true;
    CharacterController risen = *world.TryGet<CharacterController>(entity);
    // To walk, the mover needs its skin clear at both ends. The feet stay down, so there both are looked for overhead.
    const float skin = std::max(0.0f, risen.SkinWidth);
    // CharacterHasRoomAt leaves this much out of each end of the capsule.
    const float untested = ApertureTolerance::CapsuleRoom;
    const float rise = held == Held::Feet ? taller + 2.0f * skin + untested : 0.5f * taller + skin + untested;
    risen.Height += held == Held::Feet ? rise : 2.0f * rise;
    const Vec3d up = GravityOf(world, entity).Up;
    const Vec3d middle = held == Held::Feet ? centre + up * (0.5f * rise) : centre;
    return CharacterHasRoomAt(movers->Physics(), entity, risen, up, middle,
                              movers->StaticCollisionOf(world, entity, up * rise));
}

bool HasCrouch(const World& world, EntityId entity)
{
    return world.TryGetIfRegistered<CharacterCrouch>(entity) != nullptr
        && world.TryGetIfRegistered<CharacterController>(entity) != nullptr
        && world.TryGetIfRegistered<LocalTransform>(entity) != nullptr;
}
} // namespace

void StepCrouch(World& world, CharacterMoverPool* movers, EntityId entity, bool wants, float dt)
{
    const World& reader = world;
    if (!HasCrouch(reader, entity))
        return;
    // A load or a correction brought a crouch, with a place that is right for it.
    Fit(world, movers, entity);
    // One that sits does so upright, and what it sits in is no ceiling.
    const bool sits = reader.HasComponent<CharacterMoverSuspended>(entity);
    wants = wants && !sits;

    const CharacterCrouch& crouch = *reader.TryGet<CharacterCrouch>(entity);
    const Vec3d centre = reader.TryGet<LocalTransform>(entity)->Value.Position;
    const float radius = reader.TryGet<CharacterController>(entity)->Radius;
    const float before = crouch.Lowered;
    const float most = std::max(0.0f, crouch.StandingHeight - std::max(crouch.CrouchedHeight, 2.0f * radius));
    const float change = crouch.Seconds > 0.0f ? most * dt / crouch.Seconds : most;
    float next = wants ? std::min(before + change, most) : std::max(before - change, 0.0f);
    const Held held = HeldPointOf(reader, entity);
    if (next < before && !sits && !HasRoomToRise(reader, movers, entity, centre, before - next, held))
        next = before;
    if (next == before && crouch.LoweredBefore == before)
        return;

    CharacterCrouch& stepped = *world.TryGet<CharacterCrouch>(entity);
    stepped.LoweredBefore = before;
    stepped.Lowered = next;
    if (next == before)
        return;
    Fit(world, movers, entity);
    if (held == Held::Feet)
        PlaceCharacterCentre(world, movers, entity, centre + GravityOf(reader, entity).Up * (0.5f * (before - next)),
                             CharacterPlacement::Continuous);
}

float DrawnEyeOffset(const CharacterCrouch& crouch, double alpha)
{
    const float along = static_cast<float>(std::clamp(alpha, 0.0, 1.0));
    return EyeOffset(crouch, crouch.LoweredBefore + (crouch.Lowered - crouch.LoweredBefore) * along);
}

void CharacterCrouchSystem::FixedLogic(FixedLogicContext& ctx)
{
    Step(ctx.Entities, ctx.Partitions, static_cast<float>(ctx.Time.DeltaSeconds));
}

void CharacterCrouchSystem::Step(World& world, const StoragePartitionSet& partitions, float dt)
{
    if (!world.IsRegistered<CharacterCrouch>() || !world.IsRegistered<MovementIntent>()
        || !world.IsRegistered<ActorTimeDilated>())
        return;
    const World& reader = world;
    Crouching.clear();
    reader.ForEachComponent<CharacterCrouch>([&](EntityId entity, const CharacterCrouch&) {
        if (partitions.Contains(reader.GetEntityPartition(entity)))
            Crouching.push_back(entity);
    });
    CharacterMoverPool* movers = Physics != nullptr ? &Physics->GetCharacterMovers() : nullptr;
    for (const EntityId entity : Crouching)
    {
        if (!IsSimulatedHere(reader, entity))
        {
            if (HasCrouch(reader, entity))
                Fit(world, movers, entity);
            continue;
        }
        const MovementIntent* intent = reader.TryGet<MovementIntent>(entity);
        if (intent != nullptr && !reader.HasComponent<ActorTimeDilated>(entity))
            StepCrouch(world, movers, entity, intent->Crouch, dt);
    }
}
