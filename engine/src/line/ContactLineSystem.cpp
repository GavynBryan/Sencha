#include <line/ContactLineSystem.h>

#include <abilities/AbilityCueLog.h>
#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <attributes/AttributeSet.h>
#include <authored/AuthoredEventDispatcher.h>
#include <authored/AuthoredNameResolver.h>
#include <authored/AuthoredApiDefinition.h>
#include <authored/AuthoredSchema.h>
#include <authored/AuthoredValueTraits.h>
#include <controller/Aim.h>
#include <core/assets/AssetRef.h>
#include <ecs/World.h>
#include <effects/EffectSystem.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <movement/HeldMotionStep.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/FacingRotation.h>
#include <math/geometry/3d/ShortestTurnFromUp.h>
#include <net/NetSpawnPrefab.h>
#include <physics/CollisionShape.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsWorld.h>
#include <physics/components/CharacterMoverLink.h>
#include <projectile/ProjectileHit.h>
#include <projectile/ProjectileSystem.h>
#include <projectile/ProjectileVerbs.h>
#include <world/GravityFrame.h>
#include <world/SimulationAuthority.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/PresentationPose.h>
#include <world/transform/TransformHistory.h>
#include <zone/OwnedRay.h>
#include <zone/ResolvedLinks.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <string>
#include <utility>

namespace
{
// In flight the line stops this far short of its tip, farther than the tip
// travels in a tick: the tip reaches what is ahead of it first, and anything the
// line touches is already behind the tip.
constexpr float kFlightTipGap = 1.0f;
// How far short of its ends the solid test stops, so what the tip is stuck in and
// what stands at the root do not count as across it.
constexpr float kSolidTestInset = 0.25f;
// Ticks in a row something solid may stand across it before it is cut, so a
// corner it only grazes for a moment does not.
constexpr std::uint8_t kBlockedTicksToCut = 2;
constexpr float kShortestLine = 0.05f;
constexpr float kMostRetractSeconds = 3.0f;

// Meant to stay where it lands, with nothing holding it.
bool IsLeftOut(const ContactLineState& state)
{
    return state.Kept && !state.Owner.IsSet() && state.Stage != ContactLineStage::Retracting;
}

bool IsStuck(const ContactLineState& state)
{
    return IsLeftOut(state) && state.Stage == ContactLineStage::Anchored;
}

void BeginRetract(ContactLineState& state)
{
    state.Stage = ContactLineStage::Retracting;
    state.Remaining = kMostRetractSeconds;
}

} // namespace

ContactLineSystem::ContactLineSystem(World& world, const Services& services)
    : Entities(&world)
    , Host(services)
{
    Scratch.reserve(32);
    Overlaps.reserve(16);
}

namespace
{
template <typename Visit>
void ForEachHeldBy(World& world, const LeaseOwner& owner, Visit&& visit)
{
    if (!world.IsRegistered<ContactLineState>())
        return;
    world.ForEachComponent<ContactLineState>([&](EntityId line, ContactLineState& state) {
        if (state.Owner == owner)
            visit(line, state);
    });
}

// The names the prefab authors, and a radius a line can strike with.
bool ResolveLine(const World& world, const ContactLine* authored, ContactLineState& state)
{
    AuthoredNameResolver names(world);
    if (authored == nullptr || !std::isfinite(authored->Radius) || authored->Radius <= 0.0f)
        return false;
    names.Effect(authored->Effect.View(), state.Effect);
    return names.Resolved();
}

// A line runs in the zone its instigator stands in. One whose root is behind an `opening` they are in front of begins
// where it comes back out along the unit `direction`; none when it does not come back.
std::optional<Vec3d> BeginningOfLine(const Vec3d& root, const Vec3d& direction, const ApertureFrame* opening)
{
    if (opening == nullptr)
        return root;
    constexpr float kLeastOutward = 1.0e-4f; // less runs along the plane
    const float behind = -ApertureSignedDistance(*opening, root);
    const float outward = direction.Dot(opening->Normal);
    if (!(outward > kLeastOutward))
        return std::nullopt;
    const Vec3d asFarInFront = root + direction * (2.0f * behind / outward);
    const std::optional<ApertureCrossing> comesOut = CrossAperture(*opening, root, asFarInFront);
    if (!comesOut)
        return std::nullopt;
    return comesOut->Point + opening->Normal * ApertureTolerance::CollisionCut;
}

} // namespace

VerbAdmission ContactLineSystem::Extend(const VerbInvocation& invocation, EntityId instigator, const AssetRef& line,
                                       const AssetRef& projectile, std::optional<Vec3d> at, std::optional<bool> keep,
                                        std::optional<Vec3d> offset)
{
    return Throw(invocation, instigator, line, projectile, at, keep.value_or(false), offset.value_or(Vec3d::Zero()));
}

VerbAdmission ContactLineSystem::EndExtend(const VerbInvocation& invocation)
{
    LetGo(invocation.Owner, invocation.Tick);
    return VerbAdmission::Accepted;
}

LeaseStanding ContactLineSystem::ExtendStanding(const LeaseOwner& owner) const
{
    const World& world = *Entities;
    bool out = false;
    if (world.IsRegistered<ContactLineState>())
        world.ForEachComponent<ContactLineState>([&](EntityId, const ContactLineState& state) {
            out = out || (state.Owner == owner && state.Stage != ContactLineStage::Retracting);
        });
    return out ? LeaseStanding::Held : LeaseStanding::Completed;
}

void ContactLineSystem::LetGo(const LeaseOwner& owner, std::uint64_t tick)
{
    World& world = *Entities;
    Scratch.clear();
    ForEachHeldBy(world, owner, [&](EntityId line, ContactLineState& state) {
        state.Owner = {};
        if (state.Stage == ContactLineStage::Extending || (state.Kept && state.Stage == ContactLineStage::Anchored))
            return;
        BeginRetract(state);
        const ContactLine* authored = std::as_const(world).TryGet<ContactLine>(line);
        if (authored == nullptr || authored->RetractSpeed <= 0.0f)
            Scratch.push_back(line);
    });
    for (const EntityId line : Scratch)
        Remove(line, tick);
}

VerbAdmission ContactLineSystem::Throw(const VerbInvocation& invocation, EntityId instigator, const AssetRef& line,
                                      const AssetRef& projectile, std::optional<Vec3d> at, bool keep,
                                      const Vec3d& offset)
{
    World& world = *Entities;
    if (Host.Prefabs == nullptr || Host.Projectiles == nullptr)
        return VerbAdmission::Refused;
    const AssetId lineId = Host.Projectiles->PrefabOf(line);
    const AssetId shotId = Host.Projectiles->PrefabOf(projectile);
    if (!lineId.IsValid() || !shotId.IsValid() || Host.Prefabs->Prepare(lineId) != NetPrefabReadiness::Ready)
        return VerbAdmission::UnresolvedReference;

    const EntityId thrown = Host.Prefabs->Instantiate(lineId, world, world.GetEntityPartition(instigator));
    if (!thrown.IsValid())
        return VerbAdmission::UnresolvedReference;
    ContactLineState state;
    state.Owner = invocation.Owner;
    state.Instigator = instigator;
    state.Kept = keep;
    state.Offset = offset;
    const ContactLine* authored = std::as_const(world).TryGet<ContactLine>(thrown);
    const VerbAdmission admission = ResolveLine(world, authored, state)
        ? ThrowTip(thrown, state, *authored, shotId, at, invocation.Tick)
        : VerbAdmission::UnresolvedReference;
    if (!state.Projectile.IsValid())
    {
        Host.Prefabs->Despawn(world, thrown);
        return admission;
    }
    world.AddComponent<ContactLineState>(thrown, state);
    PlaceSpawnedRoot(world, thrown, state.Tip, std::nullopt);
    return VerbAdmission::Accepted;
}

VerbAdmission ContactLineSystem::ThrowTip(EntityId line, ContactLineState& state, const ContactLine& authored,
                                          AssetId shot, const std::optional<Vec3d>& at, std::uint64_t tick)
{
    const World& world = *Entities;
    const Vec3d root = ContactLineRoot(world, state);
    const Vec3d direction = at ? *at - root : AimOf(world, state.Instigator).Direction;
    if (!(direction.SqrMagnitude() > 0.0f))
        return VerbAdmission::Refused;
    const ApertureFrame* opening = OpeningBeforeRoot(state, root);
    const std::optional<Vec3d> beginning = BeginningOfLine(root, direction.Normalized(), opening);
    if (!beginning)
    {
        CueAt(state, line, authored.CutCue, NearestPointInAperture(*opening, root), tick);
        return VerbAdmission::Accepted;
    }
    state.Tip = *beginning;
    ProjectileLaunch launch{ .Prefab = shot, .Instigator = state.Instigator, .Origin = *beginning,
                             .Direction = direction, .Tick = tick, .SplashScale = 0.0f };
    launch.MaxDistance = authored.MaxLength;
    launch.Seed = Host.Projectiles->NextSeed(state.Instigator, tick);
    ProjectileLaunchResult result = ProjectileLaunchResult::Refused;
    state.Projectile = Host.Projectiles->Launch(launch, &result);
    return ProjectileLaunchAdmission(result);
}

const ApertureFrame* ContactLineSystem::OpeningBeforeRoot(const ContactLineState& state, const Vec3d& root) const
{
    const World& world = *Entities;
    const HeldPoint held = HeldPointFromOwner(world, state.Instigator, root, Host.LocalCollision);
    const std::span<const LocalCollisionKey> openings = held.Past.Hops();
    if (openings.empty())
        return nullptr;
    return world.GetResource<ResolvedLinks>().FrameOf(openings.front().Link, openings.front().Side);
}

Vec3d ContactLineSystem::BeginningOnceOut(const ContactLineState& state, const Vec3d& root) const
{
    const ApertureFrame* opening = OpeningBeforeRoot(state, root);
    const Vec3d toTip = state.Tip - root;
    if (opening == nullptr || !(toTip.SqrMagnitude() > 0.0f))
        return root;
    // One that does not come back out runs through the wall round the opening, which cuts it as any wall would.
    return BeginningOfLine(root, toTip.Normalized(), opening).value_or(root);
}

VerbAdmission ContactLineSystem::Cut(const VerbInvocation& invocation, EntityId instigator)
{
    World& world = *Entities;
    if (!world.IsRegistered<ContactLineState>())
        return VerbAdmission::Accepted;
    Scratch.clear();
    world.ForEachComponent<ContactLineState>([&](EntityId line, ContactLineState& state) {
        if (state.Instigator == instigator)
            Scratch.push_back(line);
    });
    for (const EntityId line : Scratch)
    {
        const ContactLineState* state = std::as_const(world).TryGet<ContactLineState>(line);
        const ContactLine* authored = std::as_const(world).TryGet<ContactLine>(line);
        if (state != nullptr && authored != nullptr)
            CueAt(*state, line, authored->CutCue, state->Tip, invocation.Tick);
        Remove(line, invocation.Tick);
    }
    return VerbAdmission::Accepted;
}

VerbAdmission ContactLineSystem::Retract(EntityId instigator)
{
    RetractKeptContactLines(*Entities, instigator);
    return VerbAdmission::Accepted;
}

bool ContactLineSystem::Anchored(EntityId instigator) const
{
    return AnchorOf(instigator).has_value();
}

bool ContactLineSystem::AnchoredWithin(EntityId instigator, Vec3d point, float distance) const
{
    const std::optional<Vec3d> anchor = AnchorOf(instigator);
    return anchor.has_value() && (*anchor - point).Magnitude() <= distance;
}

std::optional<Vec3d> ContactLineSystem::AnchorOf(EntityId instigator) const
{
    const World& world = *Entities;
    std::optional<Vec3d> anchor;
    if (!world.IsRegistered<ContactLineState>())
        return anchor;
    world.ForEachComponent<ContactLineState>([&](EntityId, const ContactLineState& state) {
        if (state.Instigator == instigator && state.Stage == ContactLineStage::Anchored && state.Owner.IsSet())
            anchor = state.Tip;
    });
    return anchor;
}

void ContactLineSystem::FixedLogic(FixedLogicContext& ctx)
{
    World& world = *Entities;
    if (!world.IsRegistered<ContactLineState>() || !IsSimulationAuthority(world) || Host.Physics == nullptr)
        return;
    if (!Lines)
        Lines.emplace(world);
    Scratch.clear();
    Lines->ForEachChunkIn(ctx.Partitions, [&](auto& view) {
        for (std::uint32_t i = 0; i < view.Count(); ++i)
            Scratch.push_back(view.Entity(i));
    });
    // In identity order: a strike applies effects, and two lines may strike one target.
    std::vector<EntityId> lines(Scratch);
    std::sort(lines.begin(), lines.end());
    for (const EntityId line : lines)
        if (world.IsAlive(line))
        {
            Step(line, ctx.Time);
            Leash(line);
        }
}

namespace
{
bool HoldsLeash(const ContactLineState& state, const ContactLine& authored)
{
    return IsStuck(state) && authored.LeashSlack > 0.0f;
}

// False once the tip is home, or has taken too long getting there.
bool DrawIn(ContactLineState& state, const ContactLine& authored, const Vec3d& root, float dt)
{
    state.Remaining -= dt;
    const Vec3d home = root - state.Tip;
    const float distance = home.Magnitude();
    const float step = authored.RetractSpeed * dt;
    if (distance <= step || state.Remaining <= 0.0f)
        return false;
    state.Tip += home * (step / distance);
    return true;
}

// Struck before: only again after staying off it, and touching it restarts that.
bool TakeStrike(ContactLineState& state, const ContactLine& authored, EntityId target)
{
    const auto struck = std::find(state.Hits.begin(), state.Hits.begin() + state.HitCount, target);
    if (struck != state.Hits.begin() + state.HitCount)
    {
        float& off = state.OffSeconds[static_cast<std::size_t>(struck - state.Hits.begin())];
        const bool again = authored.RehitSeconds > 0.0f && off >= authored.RehitSeconds;
        off = 0.0f;
        return again;
    }
    if (state.HitCount >= kContactLineMaxHits)
        return false;
    state.OffSeconds[state.HitCount] = 0.0f;
    state.Hits[state.HitCount++] = target;
    return true;
}

const WorldTransform* StrikablePose(const World& world, const ContactLine& authored, EntityId target)
{
    if (!world.IsAlive(target) || !world.HasComponent<CharacterMoverLink>(target))
        return nullptr;
    if (authored.Ignores.IsValid())
        if (const GameplayTagContainer* tags = world.TryGet<GameplayTagContainer>(target);
            tags != nullptr && tags->HasExact(authored.Ignores))
            return nullptr;
    return world.TryGet<WorldTransform>(target);
}
} // namespace

void ContactLineSystem::Leash(EntityId line)
{
    World& world = *Entities;
    const ContactLineState* state = std::as_const(world).TryGet<ContactLineState>(line);
    const ContactLine* authored = std::as_const(world).TryGet<ContactLine>(line);
    if (state == nullptr || authored == nullptr)
        return;
    const LeaseOwner holder{ line };
    if (HoldsLeash(*state, *authored))
        (void)HoldLeash(world, state->Instigator, Tether{ .Owner = holder, .Point = state->Tip,
                                                          .Length = state->Length + authored->LeashSlack,
                                                          .Speed = authored->LeashSpeed });
    else
        ReleaseLeash(world, state->Instigator, holder);
}

void ContactLineSystem::Step(EntityId line, const FixedSimTime& now)
{
    World& world = *Entities;
    const ContactLineState* current = std::as_const(world).TryGet<ContactLineState>(line);
    const ContactLine* found = std::as_const(world).TryGet<ContactLine>(line);
    if (current == nullptr || found == nullptr || !world.IsAlive(current->Instigator))
    {
        Remove(line, now.TickIndex);
        return;
    }
    // Copied out of the World: a strike applies effects, and what they do to the
    // World is theirs to decide.
    const ContactLine authored = *found;
    ContactLineState state = *current;
    const float dt = static_cast<float>(now.DeltaSeconds);
    const Vec3d root = ContactLineRoot(world, state);

    switch (state.Stage)
    {
    case ContactLineStage::Extending:
        FollowTip(line, state, authored, now.TickIndex);
        break;
    case ContactLineStage::Anchored:
        state.Remaining -= dt;
        if (state.Remaining <= 0.0f)
            BeginRetract(state);
        break;
    case ContactLineStage::Retracting:
        // Drawn home in flight, it takes its tip along: one nobody can see must not go on striking.
        RecallTip(state, now.TickIndex);
        if (!DrawIn(state, authored, root, dt))
        {
            Remove(line, now.TickIndex);
            return;
        }
        break;
    }

    if (state.Stage != ContactLineStage::Retracting
        && !StrikeAlong(line, state, authored, BeginningOnceOut(state, root), now))
    {
        CueAt(state, line, authored.CutCue, state.Tip, now.TickIndex);
        Remove(line, now.TickIndex);
        return;
    }
    WriteBack(line, state, root);
}

void ContactLineSystem::FollowTip(EntityId line, ContactLineState& state, const ContactLine& authored,
                                  std::uint64_t tick)
{
    const World& world = *Entities;
    const ProjectileStops* stops = world.TryGetResource<ProjectileStops>();
    if (const ProjectileStop* stop = stops != nullptr ? stops->Find(state.Projectile) : nullptr)
    {
        state.Tip = stop->Point;
        // Let go in flight and not meant to stay: nothing is holding it now.
        if (stop->Kind != ProjectileStopKind::Level || (!state.Kept && !state.Owner.IsSet()))
        {
            BeginRetract(state);
            return;
        }
        state.Stage = ContactLineStage::Anchored;
        state.Remaining = authored.AnchorSeconds;
        if (const LocalTransform* body = world.TryGet<LocalTransform>(state.Instigator))
            state.Length = (state.Tip - body->Value.Position).Magnitude();
        CueAt(state, line, authored.AnchorCue, state.Tip, tick);
        return;
    }
    const LocalTransform* tip = world.IsAlive(state.Projectile) ? world.TryGet<LocalTransform>(state.Projectile) : nullptr;
    if (tip != nullptr)
        state.Tip = tip->Value.Position;
    else
        BeginRetract(state);
}

void ContactLineSystem::WriteBack(EntityId line, const ContactLineState& state, const Vec3d& root)
{
    World& world = *Entities;
    if (!world.IsAlive(line))
        return;
    ContactLineState* written = world.TryGet<ContactLineState>(line);
    LocalTransform* local = world.TryGet<LocalTransform>(line);
    if (written == nullptr || local == nullptr)
        return;
    // Letting go lands on the record during a strike's effects; never take it back.
    if (written->Stage != ContactLineStage::Retracting || state.Stage == ContactLineStage::Retracting)
        *written = state;
    local->Value.Position = written->Tip;
    const Vec3d along = written->Tip - root;
    if (along.SqrMagnitude() > 1.0e-6f)
        local->Value.Rotation = FacingRotation(along.Normalized());
}

bool ContactLineSystem::StrikeAlong(EntityId line, ContactLineState& state, const ContactLine& authored,
                                    const Vec3d& root, const FixedSimTime& now)
{
    const Vec3d delta = state.Tip - root;
    const float length = delta.Magnitude();
    if (length < kShortestLine)
        return true;
    const Vec3d direction = delta / length;
    // Across a wall it reaches no one, however briefly.
    if (CrossesSolid(state, root, direction, length))
        return ++state.BlockedTicks < kBlockedTicksToCut;
    state.BlockedTicks = 0;

    const float reach = state.Stage == ContactLineStage::Extending ? length - kFlightTipGap : length;
    if (reach <= kShortestLine)
        return true;
    for (std::uint8_t i = 0; i < state.HitCount; ++i)
        state.OffSeconds[i] += static_cast<float>(now.DeltaSeconds);
    if (!Entities->IsRegistered<CharacterMoverLink>())
        return true;

    const Vec3d up = UpOf(*Entities, state.Instigator);
    const std::array<EntityId, 1> ignored{ state.Instigator };
    const PhysicsQueryFilter touching{ .IncludeTriggers = false, .IgnoreEntities = ignored, .IncludeCharacters = true };
    PhysicsQueries(*Host.Physics)
        .OverlapShape(CollisionShape::MakeCapsule(authored.Radius, std::max(reach * 0.5f, 0.001f)),
                      root + direction * (reach * 0.5f), ShortestTurnFromUp(direction), Overlaps, touching);
    for (const EntityId target : Overlaps)
    {
        const WorldTransform* pose = StrikablePose(*Entities, authored, target);
        if (pose == nullptr || !TakeStrike(state, authored, target))
            continue;
        const float along = std::clamp((pose->Value.Position - root).Dot(direction), 0.0f, reach);
        const Vec3d point = root + direction * along;
        const Vec3d away = pose->Value.Position - point;
        Strike(line, state, authored.Kind, target, point,
               away.SqrMagnitude() > 1.0e-6f ? away.Normalized() : direction.Cross(up).Normalized(), now);
    }
    return true;
}

// In flight the tip has just come that way; only a line that is out can have
// something come between.
bool ContactLineSystem::CrossesSolid(const ContactLineState& state, const Vec3d& root, const Vec3d& direction,
                                     float length) const
{
    const float clear = length - kSolidTestInset;
    if (state.Stage == ContactLineStage::Extending || clear <= kSolidTestInset)
        return false;
    const std::array<EntityId, 1> ignored{ state.Instigator };
    const PhysicsQueryFilter solid{ .IncludeTriggers = false, .IgnoreEntities = ignored, .IncludeCharacters = false };
    return PhysicsQueries(*Host.Physics).Raycast(root, direction, clear, solid).Hit;
}

void ContactLineSystem::Strike(EntityId line, const ContactLineState& state, GameplayTagId kind, EntityId target,
                               const Vec3d& point, const Vec3d& away, const FixedSimTime& now)
{
    World& world = *Entities;
    const EffectSource source{ .Instigator = state.Instigator, .Point = point, .Direction = away,
                               .HasPoint = true, .HasDirection = true };
    if (state.Effect.IsValid() && world.HasComponent<AttributeSet>(target))
        (void)ApplyEffect(world, target, state.Effect, now, LeaseOwner{}, 1.0f, source);
    if (Host.Events != nullptr)
        (void)Host.Events->Announce(target, ProjectileHit{ .Instigator = state.Instigator,
                                                           .Projectile = line,
                                                           .Kind = kind,
                                                           .Point = point,
                                                           .Normal = away });
}

void ContactLineSystem::CueAt(const ContactLineState& state, EntityId line, GameplayTagId cue, const Vec3d& point,
                              std::uint64_t tick)
{
    constexpr std::uint16_t kLineCues = 0x434C;
    AppendSourcedCue(*Entities, state.Instigator, kLineCues, line, GravityFrameOfRoot(*Entities, state.Instigator),
                     AbilityCueEntry{ .Cue = cue, .Tick = tick, .Point = point, .Normal = Vec3d::Zero(), .Target = {} });
}

void ContactLineSystem::RecallTip(const ContactLineState& state, std::uint64_t tick)
{
    if (Host.Projectiles != nullptr)
        Host.Projectiles->Recall(state.Projectile, tick);
}

void ContactLineSystem::Remove(EntityId line, std::uint64_t tick)
{
    World& world = *Entities;
    if (!world.IsAlive(line))
        return;
    if (const ContactLineState* state = std::as_const(world).TryGet<ContactLineState>(line))
        RecallTip(*state, tick);
    Host.Prefabs != nullptr ? Host.Prefabs->Despawn(world, line) : world.DestroyEntity(line);
}

Vec3d ContactLineRoot(const World& world, const ContactLineState& state)
{
    const Aim aim = AimOf(world, state.Instigator);
    const Vec3d level = aim.Direction.Cross(UpOf(world, state.Instigator));
    if (state.Offset == Vec3d::Zero() || level.SqrMagnitude() < 1.0e-6f)
        return aim.Origin;
    const Vec3d right = level.Normalized();
    return aim.Origin + right * state.Offset.X + right.Cross(aim.Direction) * state.Offset.Y
        + aim.Direction * state.Offset.Z;
}

void CollectContactLines(const World& world, std::vector<ContactLineSegment>& out)
{
    out.clear();
    if (!world.IsRegistered<ContactLineState>())
        return;
    world.ForEachComponent<ContactLineState>([&](EntityId line, const ContactLineState& state) {
        if (state.Stage != ContactLineStage::Retracting && world.IsAlive(state.Instigator))
        {
            const ContactLine* authored = world.TryGet<ContactLine>(line);
            const bool anchored = state.Stage == ContactLineStage::Anchored;
            out.push_back(ContactLineSegment{ line, state.Instigator, ContactLineRoot(world, state), state.Tip,
                                              state.Offset, state.Kept, anchored,
                                              anchored && authored != nullptr ? authored->AnchorSeconds - state.Remaining : 0.0f,
                                              state.Owner.IsSet() });
        }
    });
}

void RetractContactLine(World& world, EntityId line)
{
    ContactLineState* state =
        world.IsRegistered<ContactLineState>() ? world.TryGet<ContactLineState>(line) : nullptr;
    if (state != nullptr && state->Stage != ContactLineStage::Retracting)
        BeginRetract(*state);
}

void RetractKeptContactLines(World& world, EntityId instigator)
{
    if (!world.IsRegistered<ContactLineState>())
        return;
    world.ForEachComponent<ContactLineState>([&](EntityId, ContactLineState& state) {
        if (state.Instigator == instigator && IsLeftOut(state))
            BeginRetract(state);
    });
}

void RetractContactLinesOf(World& world, std::span<const EntityId> entities)
{
    if (!world.IsRegistered<ContactLineState>())
        return;
    const auto among = [&](EntityId entity) { return std::ranges::find(entities, entity) != entities.end(); };
    world.ForEachComponent<ContactLineState>([&](EntityId line, ContactLineState& state) {
        const bool thrown = state.Stage == ContactLineStage::Extending && among(state.Projectile);
        if (state.Stage != ContactLineStage::Retracting && (among(line) || among(state.Instigator) || thrown))
            BeginRetract(state);
    });
}

ContactLineSystem& RegisterContactLineSystem(EngineSchedule& schedule, World& world,
                                             const ContactLineSystem::Services& services)
{
    return schedule.Register<ContactLineSystem>(world, services);
}

namespace
{
// The turn that takes `body` as it is placed to `body` as it is drawn, in world space.
Quatf TurnFromPlacedToDrawn(const World& world, EntityId body, double presentationAlpha)
{
    if (!IsDrawnLeaning(world, body))
        return Quatf::Identity();
    const Quatf placed = PlacedPoseOf(world, body, presentationAlpha).Rotation;
    const Quatf drawn = PresentationPoseOf(world, body, presentationAlpha).Rotation;
    return drawn * placed.Conjugate();
}
} // namespace

void PlaceContactLines(World& world, double presentationAlpha)
{
    if (!world.IsRegistered<ContactLineSpan>())
        return;
    const World& reader = world;
    reader.ForEachComponent<ContactLineSpan>([&](EntityId entity, const ContactLineSpan& span) {
        const Parent* parent = reader.TryGet<Parent>(entity);
        const ContactLineState* state = parent != nullptr ? reader.TryGet<ContactLineState>(parent->Entity) : nullptr;
        LocalTransform* local = const_cast<World&>(reader).TryGet<LocalTransform>(entity);
        if (state == nullptr || local == nullptr || !reader.IsAlive(state->Instigator))
            return;
        const Transform3f tip = PresentationPoseOf(reader, parent->Entity, presentationAlpha);
        const WorldTransform* simulated = reader.TryGet<WorldTransform>(state->Instigator);
        const Transform3f drawnInstigator = PresentationPoseOf(reader, state->Instigator, presentationAlpha);
        const Vec3d rootOnPlacedInstigator =
            simulated != nullptr ? ContactLineRoot(reader, *state) - simulated->Value.Position : Vec3d::Zero();
        const Vec3d root = drawnInstigator.Position
            + TurnFromPlacedToDrawn(reader, state->Instigator, presentationAlpha).RotateVector(rootOnPlacedInstigator);
        const Vec3d back = tip.Rotation.Inverse().RotateVector(root - tip.Position);
        const float length = back.Magnitude();
        if (length < kShortestLine || span.MeshLength <= 0.0f)
        {
            local->Value.Scale.Z = 0.0f;
            return;
        }
        local->Value.Position = back * 0.5f;
        local->Value.Rotation = FacingRotation(back / length);
        local->Value.Scale.Z = length / span.MeshLength;
    });
}
