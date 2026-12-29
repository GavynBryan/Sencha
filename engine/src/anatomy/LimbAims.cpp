#include <anatomy/LimbAims.h>

#include <anatomy/AnatomyBinding.h>
#include <anatomy/PosedLimbs.h>
#include <anim/AnimPredicateReading.h>
#include <anim/AnimRig.h>
#include <anim/AnimSelectorState.h>
#include <anim/AnimationClipSampling.h>
#include <anim/LimbGoals.h>
#include <controller/Aim.h>
#include <core/hash/Fnv1a.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <math/Angle.h>
#include <math/geometry/3d/RigidMapping.h>
#include <movement/components/CharacterFacts.h>
#include <physics/CharacterMoverPool.h>
#include <physics/PhysicsQueries.h>
#include <physics/components/CharacterController.h>
#include <physics/components/CharacterMoverSuspended.h>
#include <world/GravityFrame.h>
#include <world/SimulationTimeline.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>
#include <zone/LinkedAppearance.h>
#include <zone/OwnedRay.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <span>

namespace
{
// A character whose ground this machine is not told of stands while its feet have some within this share of a leg.
constexpr float kStandsWithin = 0.12f;

Transform3f WithoutScale(const Transform3f& place)
{
    return { place.Position, place.Rotation, Vec3d::One() };
}

struct LimbAimer
{
    const LimbAimSources& From;
    EntityId Rigged;
    EntityId Character;
    const PosedAnatomy& Posed;
    LimbPoseInput& Input;
    Transform3f At; // the rig's, in the world
    const CharacterController* Capsule = nullptr;
    const SupportState* Support = nullptr;

    void Place()
    {
        const Vec3d up = UpOf(From.Entities, Character);
        Input.Up = At.Rotation.Conjugate().RotateVector(up);
        const WorldTransform* standing = From.Entities.TryGet<WorldTransform>(Character);
        if (Capsule != nullptr && standing != nullptr)
            Input.Floor =
                At.InverseTransformPoint(standing->Value.Position - up * CapsuleHalfHeight(*Capsule)).Dot(Input.Up);
        if (standing != nullptr)
            Input.FromLastTick = FromLastTick(standing->Value);
    }

    [[nodiscard]] Transform3f FromLastTick(const Transform3f& standing) const
    {
        const auto* history = From.Entities.TryGetIfRegistered<WorldTransformHistory>(Character);
        if (history == nullptr || SnapsAtNextCapture(From.Entities, Character))
            return Transform3f::Identity();
        Transform3f stood = WithoutScale(history->Current);
        if (history->State == HistoryState::Carrying)
            stood = CrossingMappingOf(*history) * stood;
        if (Support != nullptr)
            stood.Position += Support->SurfaceVelocity * static_cast<float>(From.TickSeconds);
        const Transform3f rig = WithoutScale(At);
        Transform3f moved = InverseRigidMapping(rig) * stood * InverseRigidMapping(WithoutScale(standing)) * rig;
        moved.Position = Transform3f{ Vec3d::Zero(), Quatf::Identity(), At.Scale }.InverseTransformVector(moved.Position);
        return moved;
    }

    [[nodiscard]] AnimPredicateInputs WhatConditionsRead() const
    {
        const World& world = From.Entities;
        AnimPredicateInputs read = AnimPredicateInputsOf(world, Rigged, AnimFactsOf(world, Rigged, *Posed.Rig),
                                                         From.Clock.For(Rigged), From.TickSeconds);
        if (const auto* selection = world.TryGetIfRegistered<AnimSelectorState>(Rigged))
            read.BehaviorStartTick = selection->Layers[0].WinnerStartTick;
        return read;
    }

    [[nodiscard]] LimbAim GroundUnder(const AnatomyBoundLimb& limb) const
    {
        const Vec3d middle = PosedModelTransform(*Input.Skeleton, Input.Pose, limb.Tip).TransformPoint(limb.TipMiddle);
        const float within = kFootFindsGroundWithin * limb.Length;
        const float height = middle.Dot(Input.Up) - Input.Floor;
        const Vec3d from = At.TransformPoint(middle + Input.Up * (within - height));
        const Vec3d ray = At.TransformPoint(middle - Input.Up * (within + height)) - from;
        const float length = ray.Magnitude();
        if (!(length > 0.0f))
            return {};
        const EntityId self[] = { Character, Rigged };
        const PhysicsQueryFilter filter{ .IgnoreEntities = self, .IncludeCharacters = false, .Collision = Collision() };
        const LinkedRaycastHit hit = RaycastFromOwner(From.Entities, Character, PhysicsQueries(*From.Physics),
                                                      From.Openings, from, ray / length, length, filter).Ray;
        // One that starts inside something is over nothing it could stand on.
        if (!hit.Hit.Hit || hit.Hit.Distance <= 0.0f)
            return {};
        const Vec3d normal =
            hit.Through ? hit.Through->Mapping.Rotation.Conjugate().RotateVector(hit.Hit.Normal) : hit.Hit.Normal;
        const Vec3d against = At.Rotation.Conjugate().RotateVector(normal).ScaledBy(At.Scale).Normalized();
        return { .Goal = 1,
                 .Point = At.InverseTransformPoint(from + ray * (hit.Hit.Distance / length)),
                 .Normal = IsWalkable(against) ? against : Input.Up };
    }

    [[nodiscard]] CollisionFilter Collision() const
    {
        return Capsule != nullptr ? CharacterCollision(From.Entities, *Capsule) : kAnyQuery;
    }

    [[nodiscard]] bool IsWalkable(const Vec3d& normal) const
    {
        const float steepest = Capsule != nullptr ? Capsule->SlopeLimitDegrees : CharacterController{}.SlopeLimitDegrees;
        return normal.Dot(Input.Up) >= std::cos(ToRadians(steepest));
    }

    // Whoever was carried elsewhere this tick is told only by the next what they stand on.
    [[nodiscard]] bool StoodBeforeItWasCarried(std::size_t foot) const
    {
        const auto* history = From.Entities.TryGetIfRegistered<WorldTransformHistory>(Character);
        return history != nullptr && history->State == HistoryState::Carrying && Input.State->Limbs[foot].Goal != 0;
    }

    // Whether a foot has anything to do: none has in the air, or on somebody else's word of where it sits.
    [[nodiscard]] bool MayStand(std::size_t foot) const
    {
        if (From.Physics == nullptr || From.Entities.HasComponent<CharacterMoverSuspended>(Character))
            return false;
        return Support == nullptr || Support->Kind != SupportKind::None || !IsSimulatedHere(From.Entities, Character)
            || StoodBeforeItWasCarried(foot);
    }

    // The authority tells only a character's own machine what it stands on, so the others go by what its feet find.
    void LetGoInTheAir(std::span<const AnatomyBoundLimb> limbs)
    {
        if (Support == nullptr || IsSimulatedHere(From.Entities, Character))
            return;
        bool stands = false;
        for (std::size_t at = 0; at < limbs.size(); ++at)
            stands = stands || (limbs[at].Does == AnatomyLimbUse::Plants && Input.Aims[at].Goal != 0
                                && Input.Aims[at].Point.Dot(Input.Up) - Input.Floor >= -kStandsWithin * limbs[at].Length);
        for (std::size_t at = 0; at < limbs.size() && !stands; ++at)
            if (limbs[at].Does == AnatomyLimbUse::Plants)
                Input.Aims[at] = {};
    }

    [[nodiscard]] std::optional<Vec3d> SocketOf(EntityId target, std::uint32_t socket) const
    {
        const AnimRig* rig = From.Entities.TryGet<AnimRig>(target);
        const WorldTransform* place = From.Entities.TryGet<WorldTransform>(target);
        const std::optional<PosedAnatomy> posed = rig != nullptr ? From.Posed.Of(target, rig->Rig) : std::nullopt;
        if (!posed || place == nullptr)
            return std::nullopt;
        const auto named = [&](const AnimBoundSocket& bound) { return NameWireKey(bound.Name) == socket; };
        const auto found = std::ranges::find_if(posed->Rig->Sockets, named);
        if (found == posed->Rig->Sockets.end())
            return std::nullopt;
        const Mat4 joint = PosedModelTransform(*posed->Skeleton, posed->Slot->Simulated.Current, found->Joint);
        return place->Value.TransformPoint(joint.TransformPoint(found->Offset.Position));
    }

    // None once what it was given has gone.
    [[nodiscard]] std::optional<Vec3d> PlaceOf(const LimbGoal& goal) const
    {
        if (!goal.AtTarget)
            return goal.Point;
        const WorldTransform* target =
            From.Entities.IsAlive(goal.Target) ? From.Entities.TryGet<WorldTransform>(goal.Target) : nullptr;
        if (target == nullptr)
            return std::nullopt;
        if (goal.Socket != kNoSocket)
            return SocketOf(goal.Target, goal.Socket);
        return goal.Kind == LimbGoalKind::Look ? AimOf(From.Entities, goal.Target).Origin : target->Value.Position;
    }

    // From its middle, since that is what goes through an opening.
    [[nodiscard]] Vec3d FromHere(const Vec3d& place) const
    {
        const WorldTransform* middle = From.Entities.TryGet<WorldTransform>(Character);
        return middle != nullptr ? WherePlaceAppears(ActiveLinksOf(From.Entities), middle->Value.Position, place) : place;
    }

    [[nodiscard]] LimbAim LatestGoalOf(const AnatomyBoundLimb& limb, const LimbGoals& goals) const
    {
        const LimbGoalKind kind = limb.Does == AnatomyLimbUse::Looks ? LimbGoalKind::Look : LimbGoalKind::Reach;
        LimbAim latest;
        for (const LimbGoal& goal : std::span(goals.Held, goals.Count))
        {
            const bool wants = goal.Kind == kind && (goal.Limb == limb.Key || goal.Limb == kEveryLimb);
            if (!wants || goal.Sequence <= latest.Goal)
                continue;
            if (const std::optional<Vec3d> place = PlaceOf(goal))
                latest = { .Goal = goal.Sequence, .Point = At.InverseTransformPoint(FromHere(*place)) };
        }
        return latest;
    }

    void Aim()
    {
        const std::span<const AnatomyBoundLimb> limbs = Input.Anatomy->Limbs;
        const bool waits = std::ranges::any_of(limbs, [](const AnatomyBoundLimb& limb) { return !limb.When.Rows.empty(); });
        const auto conditions =
            waits ? From.Conditions.Of(*Input.Anatomy, *Posed.Rig, From.Entities.TryGetResource<GameplayTagRegistry>(), From.Log)
                  : std::span<const LimbCondition>{};
        const AnimPredicateInputs read = waits ? WhatConditionsRead() : AnimPredicateInputs{};
        const LimbGoals* goals = From.Entities.TryGetIfRegistered<LimbGoals>(Rigged);
        for (std::size_t at = 0; at < limbs.size(); ++at)
        {
            if (waits && !(conditions[at].Usable && EvaluateAnimProgram(conditions[at].Program, read).Passed))
                continue;
            if (limbs[at].Does == AnatomyLimbUse::Plants)
                Input.Aims[at] = MayStand(at) ? GroundUnder(limbs[at]) : LimbAim{};
            else if (goals != nullptr)
                Input.Aims[at] = LatestGoalOf(limbs[at], *goals);
        }
        LetGoInTheAir(limbs);
    }
};
} // namespace

void AimLimbs(const LimbAimSources& sources, EntityId rigged, const PosedAnatomy& posed, LimbPoseInput& input)
{
    const World& world = sources.Entities;
    const WorldTransform* at = world.TryGet<WorldTransform>(rigged);
    if (at == nullptr)
        return;
    const EntityId character = CharacterOf(world, rigged);
    LimbAimer aimer{ .From = sources, .Rigged = rigged, .Character = character, .Posed = posed, .Input = input,
                     .At = at->Value, .Capsule = world.TryGetIfRegistered<CharacterController>(character),
                     .Support = world.TryGetIfRegistered<SupportState>(character) };
    aimer.Place();
    aimer.Aim();
}
