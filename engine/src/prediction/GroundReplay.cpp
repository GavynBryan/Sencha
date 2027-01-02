#include "GroundReplay.h"

#include <ecs/World.h>
#include <movement/CharacterTickStep.h>
#include <movement/components/CharacterFacts.h>
#include <net/PawnCommandRing.h>
#include <net/ReplicationInterpolation.h>
#include <physics/PhysicsWorld.h>
#include <physics/components/CharacterMoverSuspended.h>
#include <physics/components/PhysicsBodyLink.h>
#include <time/ActorTime.h>
#include <time/ActorTimeSystem.h>
#include <world/relocation/RelocationSerial.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>
#include <optional>
#include <utility>

static_assert(GroundHistory::kTicks >= PawnCommandRing::kDepth,
              "every command replay can run has where the ground was on its tick");

namespace
{
// Where the authority last said `entity` is. None for what it does not send, or has put through a link since `serial`.
std::optional<BodyTransform> AuthorityPoseOf(const World& world, const ReplicationInterpolation& poses, EntityId entity,
                                             std::uint32_t serial)
{
    // Without interpolation a snapshot writes the entity itself.
    const bool held = poses.IsEnabled();
    const LocalTransform* local = held ? poses.TryAuthoritative(entity) : world.TryGet<LocalTransform>(entity);
    const PoseCompanions* with = poses.TryAuthoritativeCompanions(entity);
    const std::uint32_t heldSerial = with != nullptr ? with->Serial.Value : 0;
    if (local == nullptr || (held ? heldSerial : RelocationSerialOf(world, entity)) != serial)
        return std::nullopt;
    const Parent* parent = world.TryGetIfRegistered<Parent>(entity);
    const WorldTransform* above = parent != nullptr ? world.TryGetIfRegistered<WorldTransform>(parent->Entity) : nullptr;
    const Transform3f pose = above != nullptr ? above->Value * local->Value : local->Value;
    return BodyTransform{ .Position = pose.Position, .Rotation = pose.Rotation };
}
} // namespace

GroundReplay::GroundReplay(World& world, const ReplayedGround& ground, EntityId pawn)
    : Entities(world), Ground(ground), Pawn(pawn)
{
}

GroundReplay::~GroundReplay()
{
    for (const GroundHistory::Body& body : Now)
        if (const PhysicsBodyLink* link = std::as_const(Entities).TryGet<PhysicsBodyLink>(body.Entity))
            Ground.Physics->StandBodyAt(link->Body, body.Motion);
}

void GroundReplay::ReturnTo(std::uint64_t tick)
{
    if (!CharacterTickModeSupported(Entities, Pawn))
        return;
    CarryPawnOver(tick);
    StandAsOn(tick);
}

void GroundReplay::CarryPawnOver(std::uint64_t tick)
{
    LocalTransform* pose = Entities.TryGet<LocalTransform>(Pawn);
    const SupportState* support = std::as_const(Entities).TryGet<SupportState>(Pawn);
    if (Ground.History == nullptr || pose == nullptr || support == nullptr)
        return;
    const bool isSeated = Entities.IsRegistered<CharacterMoverSuspended>()
        && std::as_const(Entities).HasComponent<CharacterMoverSuspended>(Pawn);
    const GroundHistory::Tick* kept = Ground.History->Find(Pawn, tick);
    if (isSeated || kept == nullptr || kept->CharacterSerial != RelocationSerialOf(Entities, Pawn))
        Ground.History->ForgetLag();
    else if (support->Kind == SupportKind::None || !kept->Stood)
        pose->Value.Position += Ground.History->LagOn(*kept);
    else if (const std::optional<RiddenGround> ridden = RiddenOn(*kept))
    {
        const double timeScale = ActorScaleValue(ActorScaleOnTick(Entities, Pawn, tick));
        const Vec3d lag = CarryPawn(*ridden, kept->RiddenVelocity, static_cast<float>(timeScale));
        Ground.History->KeepLag(lag, *kept);
    }
    else
        Ground.History->ForgetLag();
}

std::optional<GroundReplay::RiddenGround> GroundReplay::RiddenOn(const GroundHistory::Tick& kept) const
{
    const auto here = std::ranges::find(kept.Bodies, kept.Ridden, &GroundHistory::Body::Entity);
    if (!kept.Ridden.IsValid() || here == kept.Bodies.end() || Ground.AuthorityPoses == nullptr)
        return std::nullopt;
    const std::optional<BodyTransform> there =
        AuthorityPoseOf(Entities, *Ground.AuthorityPoses, kept.Ridden, kept.RiddenSerial);
    return there ? std::optional(RiddenGround{ .There = *there, .Here = here->Motion.Pose }) : std::nullopt;
}

Vec3d GroundReplay::CarryPawn(const RiddenGround& ridden, const Vec3d& velocityHere, float timeScale)
{
    const Quatf turn = (ridden.Here.Rotation * ridden.There.Rotation.Conjugate()).Normalized();
    LocalTransform& pose = *Entities.TryGet<LocalTransform>(Pawn);
    const Vec3d from = pose.Value.Position;
    pose.Value.Position = ridden.Here.Position + turn.RotateVector(from - ridden.There.Position);

    SupportState& support = *Entities.TryGet<SupportState>(Pawn);
    // The pawn's velocity is in its own time, and its ground's in the world's.
    if (KinematicState* motion = Entities.TryGet<KinematicState>(Pawn); motion != nullptr && timeScale > 0.0f)
        motion->Velocity = velocityHere / timeScale
            + turn.RotateVector(motion->Velocity - support.SurfaceVelocity / timeScale);
    support.SurfaceVelocity = velocityHere;
    return pose.Value.Position - from;
}

void GroundReplay::StandAsMetOn(std::uint64_t tick)
{
    // One whose time is scaled steps before the tick's physics moves the ground (DilatedCharacterStepSystem).
    const bool stepsFirst = ActorScaleOnTick(Entities, Pawn, tick) != kActorTimeOne;
    StandAsOn(stepsFirst ? tick - 1 : tick);
}

void GroundReplay::StandAsOn(std::uint64_t tick)
{
    const GroundHistory::Tick* kept = Ground.History != nullptr ? Ground.History->Find(Pawn, tick) : nullptr;
    if (kept != nullptr && Ground.Physics != nullptr)
        for (const GroundHistory::Body& body : kept->Bodies)
            Stand(body);
}

void GroundReplay::Stand(const GroundHistory::Body& body)
{
    const World& reader = Entities;
    const PhysicsBodyLink* link = reader.IsAlive(body.Entity) ? reader.TryGet<PhysicsBodyLink>(body.Entity) : nullptr;
    if (link == nullptr)
        return;
    const BodyMotionState now = Ground.Physics->GetBodyMotion(link->Body);
    if (now == body.Motion)
        return;
    if (std::ranges::find(Now, body.Entity, &GroundHistory::Body::Entity) == Now.end())
        Now.push_back({ .Entity = body.Entity, .Motion = now });
    Ground.Physics->StandBodyAt(link->Body, body.Motion);
}
