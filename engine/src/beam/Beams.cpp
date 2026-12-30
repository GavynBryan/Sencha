#include <beam/Beams.h>

#include <attach/Attachment.h>
#include <attach/LeasedMesh.h>
#include <ecs/World.h>
#include <particles/ParticleRuntime.h>
#include <presentation/EffectResources.h>
#include <presentation/HeldEffects.h>
#include <render/StaticMeshComponent.h>
#include <world/transform/PresentationPose.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>
#include <span>

namespace
{
// Who holds a beam's end effect: its end, which no other beam shares.
LeaseOwner EndEffectHolder(EntityId end)
{
    return LeaseOwner{ .Entity = end };
}

// How far a start that runs to its end over the last `drawIn` seconds has come, from 0 to 1. It sets off slowly.
float ShareDrawnIn(const EffectTiming& timing, float drawIn, double elapsed)
{
    if (drawIn <= 0.0f)
        return 0.0f;
    const double left = timing.ReleaseAt + timing.Envelope.Release - elapsed;
    const float share = static_cast<float>(1.0 - std::clamp(left / drawIn, 0.0, 1.0));
    return share * share;
}

SpanEnd InTheWorld(const Vec3d& point)
{
    return { .Anchor = SpanAnchor::Point, .Offset = point };
}

// Attached where it is not already, or where the socket it was at is lost.
AttachResult AttachAnchor(World& world, EntityId from, std::string_view socket, EntityId anchor,
                          const AttachPlacement& placement)
{
    if (IsAttached(world, anchor) && world.TryGet<Attachment>(anchor)->Binding != AttachmentBinding::Lost)
        return MoveAttachment(world, anchor, from, from, socket, placement);
    return socket.empty() ? AttachToOrigin(world, from, anchor, placement)
                          : AttachToSocket(world, from, socket, anchor, placement);
}

BeamResult ResultOf(LeasedMeshResult leased)
{
    switch (leased)
    {
    case LeasedMeshResult::Leased: return BeamResult::Shown;
    case LeasedMeshResult::Unavailable: return BeamResult::NotPresenting;
    case LeasedMeshResult::Missing: return BeamResult::NoMesh;
    }
    return BeamResult::NoMesh;
}
} // namespace

BeamState::BeamState(World& world)
    : Writer(RegisterPresentationWriter(world, "beams"))
{
}

BeamResult BeamState::Show(World& world, const BeamSpec& spec, const EffectTiming& timing)
{
    if (!AttachmentsInstalled(world))
        return BeamResult::NotPresenting;
    if (!spec.From.IsValid() || !world.IsAlive(spec.From))
        return BeamResult::NoStart;
    const auto held = std::ranges::find_if(Beams, [&](const Shown& shown) {
        return timing.Holder.IsSet() && shown.Timing.Holder == timing.Holder
            && shown.Timing.ReleaseAt == EffectTiming::kHeld;
    });
    if (held != Beams.end())
        return Change(world, *held, spec);
    if (Beams.size() >= kMostBeams)
    {
        ++OverflowCount;
        return BeamResult::Full;
    }
    return Start(world, spec, timing);
}

BeamResult BeamState::Start(World& world, const BeamSpec& spec, const EffectTiming& timing)
{
    LeasedMesh leased;
    if (const BeamResult found = ResultOf(LeaseMesh(world, spec.Mesh, std::span(&spec.Material, 1), leased)); found != BeamResult::Shown)
        return found;
    const EntityId anchor = world.CreateEntity(world.GetEntityPartition(spec.From));
    world.AddComponent<LocalTransform>(anchor, LocalTransform{});
    world.AddComponent<WorldTransform>(anchor, WorldTransform{});
    if (const BeamResult anchored = Anchor(world, anchor, spec, timing.Holder); anchored != BeamResult::Shown)
    {
        world.DestroyEntity(anchor);
        return anchored;
    }
    const MeshAttachmentSpec mesh{ .Root = spec.From,
                                   .Socket = {},
                                   .Mount = anchor,
                                   .Placement = { .Offset = Transform3f::Identity(),
                                                  .Owner = { Writer, timing.Holder } },
                                   .Mesh = leased.MeshHandle(),
                                   .Materials = leased.MaterialsHandle(),
                                   .CastShadows = false };
    const EntityId drawn = CreateMeshAttachment(world, mesh);
    if (!drawn.IsValid())
    {
        DestroyAttachment(world, anchor);
        return BeamResult::NoStart;
    }
    world.AddComponent<Span>(drawn, Span{ .MeshLength = 1.0f });
    world.AddComponent<SpanEnds>(
        drawn, SpanEnds{ .From = { .Anchor = SpanAnchor::Entity, .Entity = anchor, .Offset = {} }, .To = spec.To });
    Shown& shown = Beams.emplace_back(Shown{ .From = spec.From,
                                             .Anchor = anchor,
                                             .Mesh = drawn,
                                             .MeshAsked = spec.Mesh,
                                             .MaterialAsked = spec.Material,
                                             .End = {},
                                             .To = spec.To,
                                             .Width = spec.Width,
                                             .DrawIn = spec.DrawIn,
                                             .StartStays = spec.StartStays,
                                             .StayedAt = {},
                                             .EndEffect = {},
                                             .Timing = timing });
    HoldEndEffect(world, shown, spec.EndEffect);
    return BeamResult::Shown;
}

BeamResult BeamState::Change(World& world, Shown& shown, const BeamSpec& spec)
{
    if (const BeamResult changed = ChangeMesh(world, shown, spec); changed != BeamResult::Shown)
        return changed;
    if (const BeamResult anchored = Anchor(world, shown.Anchor, spec, shown.Timing.Holder);
        anchored != BeamResult::Shown)
        return anchored;
    shown.From = spec.From;
    shown.To = spec.To;
    shown.Width = spec.Width;
    shown.DrawIn = spec.DrawIn;
    shown.StartStays = spec.StartStays;
    if (!spec.StartStays)
        shown.StayedAt.reset();
    if (shown.EndEffect != spec.EndEffect)
        HoldEndEffect(world, shown, spec.EndEffect);
    return BeamResult::Shown;
}

BeamResult BeamState::ChangeMesh(World& world, Shown& shown, const BeamSpec& spec)
{
    if (shown.MeshAsked == spec.Mesh && shown.MaterialAsked == spec.Material)
        return BeamResult::Shown;
    LeasedMesh leased;
    if (const BeamResult found = ResultOf(LeaseMesh(world, spec.Mesh, std::span(&spec.Material, 1), leased)); found != BeamResult::Shown)
        return found;
    if (const StaticMeshComponent* mesh = world.TryGet<StaticMeshComponent>(shown.Mesh))
    {
        StaticMeshComponent changed = *mesh;
        changed.Mesh = leased.MeshHandle();
        changed.Materials = leased.MaterialsHandle();
        (void)world.ReplaceComponent<StaticMeshComponent>(shown.Mesh, changed);
    }
    shown.MeshAsked = spec.Mesh;
    shown.MaterialAsked = spec.Material;
    return BeamResult::Shown;
}

BeamResult BeamState::Anchor(World& world, EntityId anchor, const BeamSpec& spec, const LeaseOwner& holder) const
{
    AttachPlacement placement{ .Offset = Transform3f(spec.Offset, Quatf::Identity(), Vec3d::One()),
                               .Owner = { Writer, holder } };
    AttachResult result = AttachAnchor(world, spec.From, spec.Socket, anchor, placement);
    if (spec.WithoutSocket && (result == AttachResult::RootUnposable || result == AttachResult::SocketUnknown))
    {
        placement.Offset.Position = *spec.WithoutSocket;
        result = AttachAnchor(world, spec.From, {}, anchor, placement);
    }
    return result == AttachResult::Attached || result == AttachResult::Updated ? BeamResult::Shown
                                                                               : BeamResult::NoStart;
}

void BeamState::HoldEndEffect(World& world, Shown& shown, DataAssetHandle effect) const
{
    ParticleRuntime* particles = world.TryGetResource<ParticleRuntime>();
    if (particles != nullptr && shown.End.IsValid())
        (void)particles->Release(EndEffectHolder(shown.End), world);
    shown.EndEffect = effect;
    if (particles == nullptr || !effect.IsValid())
        return;
    if (!shown.End.IsValid())
        shown.End = MountEnd(world, shown);
    if (shown.End.IsValid())
        (void)particles->Enqueue(ParticleSpawnRequest{ .Effect = effect,
                                                       .Kind = ParticleInstanceKind::Held,
                                                       .Holder = EndEffectHolder(shown.End),
                                                       .Anchor = { .Entity = shown.End } });
}

// An empty attachment on the anchor, which a frame places at the beam's end.
EntityId BeamState::MountEnd(World& world, const Shown& shown) const
{
    const EntityId end = world.CreateEntity(world.GetEntityPartition(shown.Anchor));
    const AttachPlacement placement{ .Offset = Transform3f::Identity(), .Owner = { Writer, shown.Timing.Holder } };
    if (AttachToOrigin(world, shown.Anchor, end, placement) == AttachResult::Attached)
        return end;
    world.DestroyEntity(end);
    return {};
}

void BeamState::Release(const LeaseOwner& holder, std::uint64_t tick, double tickSeconds)
{
    ReleaseHeldEffects(Beams, holder, tick, tickSeconds);
}

void BeamState::End(World& world, const Shown& shown) const
{
    ParticleRuntime* particles = world.TryGetResource<ParticleRuntime>();
    if (particles != nullptr && shown.End.IsValid())
        (void)particles->Release(EndEffectHolder(shown.End), world);
    // The mesh and the end are mounted on the anchor and go with it.
    if (world.IsAlive(shown.Anchor))
        DestroyAttachment(world, shown.Anchor);
}

bool BeamState::Place(World& world, Shown& shown, const PresentationClock& now) const
{
    LocalTransform* local = world.IsAlive(shown.Mesh) ? world.TryGet<LocalTransform>(shown.Mesh) : nullptr;
    const double elapsed = shown.Timing.Elapsed(now);
    if (local == nullptr || !world.IsAlive(shown.Anchor) || !world.IsAlive(shown.From) || shown.Timing.Expired(elapsed))
        return false;
    const float across = shown.Width * shown.Timing.Level(elapsed);
    local->Value.Scale.X = across;
    local->Value.Scale.Y = across;
    PlaceEnds(world, shown, ShareDrawnIn(shown.Timing, shown.DrawIn, elapsed), now.Alpha);
    return true;
}

// The span and the end effect, where this frame draws the ends.
void BeamState::PlaceEnds(World& world, Shown& shown, float drawnIn, double presentationAlpha)
{
    SpanEnds* ends = world.TryGet<SpanEnds>(shown.Mesh);
    if (ends == nullptr)
        return;
    const std::optional<Vec3d> to = DrawnSpanEnd(world, shown.To, presentationAlpha);
    if (!to)
    {
        ends->To = {};
        return;
    }
    const Transform3f anchor = PresentationPoseOf(world, shown.Anchor, presentationAlpha);
    const Vec3d from = shown.StayedAt.value_or(anchor.Position);
    if (shown.StartStays)
        shown.StayedAt = from;
    const Vec3d reached = SpanReachBeforeLinks(world, from, *to);
    ends->From = InTheWorld(from + (reached - from) * drawnIn);
    ends->To = InTheWorld(reached);
    if (LocalTransform* end = world.IsAlive(shown.End) ? world.TryGet<LocalTransform>(shown.End) : nullptr)
        end->Value.Position = anchor.InverseTransformPoint(reached);
}

void BeamState::Update(World& world, const PresentationClock& now)
{
    std::erase_if(Beams, [&](Shown& shown) {
        if (Place(world, shown, now))
            return false;
        End(world, shown);
        return true;
    });
}

void PlaceBeams(World& world, const FixedSimulationLoop& clock, double presentationAlpha)
{
    PresentEffects<BeamState>(world, PresentationClock::At(clock, presentationAlpha));
}
