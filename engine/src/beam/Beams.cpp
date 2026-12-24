#include <beam/Beams.h>

#include <attach/Attachment.h>
#include <ecs/World.h>
#include <particles/ParticleRuntime.h>
#include <presentation/HeldEffects.h>
#include <render/StaticMeshComponent.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>

BeamState::BeamState(World& world)
    : Writer(RegisterPresentationWriter(world, "beams"))
{
}

BeamResult BeamState::Show(World& world, const BeamSpec& spec, const CameraEffectTiming& timing)
{
    if (!AttachmentsInstalled(world))
        return BeamResult::NotPresenting;
    const auto held = std::ranges::find_if(Beams, [&](const Shown& shown) {
        return timing.Holder.IsSet() && shown.Timing.Holder == timing.Holder
            && shown.Timing.ReleaseAt == CameraEffectTiming::kHeld;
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

BeamResult BeamState::Start(World& world, const BeamSpec& spec, const CameraEffectTiming& timing)
{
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
                                   .Mesh = spec.Mesh,
                                   .Materials = spec.Materials,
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
                                             .End = {},
                                             .Width = spec.Width,
                                             .EndEffect = {},
                                             .Timing = timing });
    HoldEndEffect(world, shown, spec.EndEffect);
    return BeamResult::Shown;
}

BeamResult BeamState::Change(World& world, Shown& shown, const BeamSpec& spec)
{
    if (const BeamResult anchored = Anchor(world, shown.Anchor, spec, shown.Timing.Holder);
        anchored != BeamResult::Shown)
        return anchored;
    if (StaticMeshComponent* mesh = world.TryGet<StaticMeshComponent>(shown.Mesh);
        mesh != nullptr && (mesh->Mesh != spec.Mesh || mesh->Materials != spec.Materials))
    {
        StaticMeshComponent changed = *mesh;
        changed.Mesh = spec.Mesh;
        changed.Materials = spec.Materials;
        (void)world.ReplaceComponent<StaticMeshComponent>(shown.Mesh, changed);
    }
    if (SpanEnds* ends = world.TryGet<SpanEnds>(shown.Mesh))
        ends->To = spec.To;
    shown.Width = spec.Width;
    if (shown.EndEffect != spec.EndEffect)
        HoldEndEffect(world, shown, spec.EndEffect);
    return BeamResult::Shown;
}

BeamResult BeamState::Anchor(World& world, EntityId anchor, const BeamSpec& spec, const LeaseOwner& holder) const
{
    const AttachPlacement placement{ .Offset = Transform3f(spec.Offset, Quatf::Identity(), Vec3d::One()),
                                     .Owner = { Writer, holder } };
    const AttachResult result = spec.Socket.empty() ? AttachToOrigin(world, spec.From, anchor, placement)
                                                    : AttachToSocket(world, spec.From, spec.Socket, anchor, placement);
    return result == AttachResult::Attached || result == AttachResult::Updated ? BeamResult::Shown
                                                                               : BeamResult::NoStart;
}

void BeamState::HoldEndEffect(World& world, Shown& shown, DataAssetHandle effect) const
{
    ParticleRuntime* particles = world.TryGetResource<ParticleRuntime>();
    if (particles != nullptr && shown.EndEffect.IsValid())
        (void)particles->Release(shown.Timing.Holder);
    shown.EndEffect = effect;
    if (particles == nullptr || !effect.IsValid() || !shown.Timing.Holder.IsSet())
        return;
    if (!shown.End.IsValid())
    {
        shown.End = world.CreateEntity(world.GetEntityPartition(shown.Anchor));
        world.AddComponent<LocalTransform>(shown.End, LocalTransform{});
        world.AddComponent<WorldTransform>(shown.End, WorldTransform{});
    }
    (void)particles->Enqueue(ParticleSpawnRequest{ .Effect = effect,
                                                   .Kind = ParticleInstanceKind::Held,
                                                   .Holder = shown.Timing.Holder,
                                                   .Anchor = { .Entity = shown.End } });
}

void BeamState::Release(const LeaseOwner& holder, std::uint64_t tick, double tickSeconds)
{
    ReleaseHeldEffects(Beams, holder, tick, tickSeconds);
}

void BeamState::End(World& world, const Shown& shown) const
{
    ParticleRuntime* particles = world.TryGetResource<ParticleRuntime>();
    if (particles != nullptr && shown.EndEffect.IsValid())
        (void)particles->Release(shown.Timing.Holder);
    if (world.IsAlive(shown.Anchor))
        DestroyAttachment(world, shown.Anchor);
    if (shown.End.IsValid() && world.IsAlive(shown.End))
        world.DestroyEntity(shown.End);
}

bool BeamState::Place(World& world, Shown& shown, const CameraEffectClock& now, double presentationAlpha) const
{
    LocalTransform* local = world.IsAlive(shown.Mesh) ? world.TryGet<LocalTransform>(shown.Mesh) : nullptr;
    const double elapsed = shown.Timing.Elapsed(now);
    if (local == nullptr || !world.IsAlive(shown.Anchor) || !world.IsAlive(shown.From) || shown.Timing.Expired(elapsed))
        return false;
    const float across = shown.Width * shown.Timing.Level(elapsed);
    local->Value.Scale.X = across;
    local->Value.Scale.Y = across;
    const SpanEnds* ends = world.TryGet<SpanEnds>(shown.Mesh);
    if (shown.End.IsValid() && ends != nullptr)
        if (const std::optional<Vec3d> end = DrawnSpanEnd(world, ends->To, presentationAlpha))
            world.TryGet<LocalTransform>(shown.End)->Value.Position = *end;
    return true;
}

void BeamState::Update(World& world, const CameraEffectClock& now, double presentationAlpha)
{
    for (Shown& shown : Beams)
        if (shown.Timing.Holder.IsSet() && !world.IsAlive(shown.Timing.Holder.Entity))
            shown.Timing.ReleaseAfter(now.Tick == 0 ? 0 : now.Tick - 1, now.TickSeconds);
    std::erase_if(Beams, [&](Shown& shown) {
        if (Place(world, shown, now, presentationAlpha))
            return false;
        End(world, shown);
        return true;
    });
}

void PlaceBeams(World& world, const FixedSimulationLoop& clock, double presentationAlpha)
{
    if (BeamState* beams = world.TryGetResource<BeamState>())
        beams->Update(world, CameraEffectClock::At(clock, presentationAlpha), presentationAlpha);
}
