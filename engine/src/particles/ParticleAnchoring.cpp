#include <particles/ParticleAnchoring.h>

#include <attach/Attachment.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <world/relocation/Relocation.h>
#include <world/transform/TransformHistory.h>

#include <algorithm>

namespace
{
// Local-space particles were hidden with their anchor, so an anchor lost while
// hidden takes them with it rather than showing them again where it was.
ParticleEndPolicy LossPolicyOf(const ParticleRuntime& runtime, const ParticleEffectInstance& instance)
{
    const bool hidden = !runtime.WasPresented(instance);
    return instance.Space == ParticleSimulationSpace::Local && hidden ? ParticleEndPolicy::Destroy : instance.OnLost;
}
} // namespace

void ParticleAnchoring::Place(World& world, const StoragePartitionSet& visible, double alpha,
                              ParticleRuntime& runtime, DataAssetCache& effects)
{
    NoteRelocations(world, runtime);
    SweepPlaced(world, visible, alpha, runtime, effects);

    Endings.clear();
    Following.clear();
    const bool placedRegistered = world.IsRegistered<ParticleEmitterComponent>();
    runtime.ForEachAnchored([&](ParticleEffectHandle handle, const ParticleEffectInstance& instance) {
        const EntityId entity = instance.Anchor.Entity;
        if (instance.Kind == ParticleInstanceKind::Placed)
        {
            if (runtime.IsPresented(instance))
                return;
            const bool placedStill = world.IsAlive(entity) && placedRegistered
                                  && world.HasComponent<ParticleEmitterComponent>(entity);
            if (!placedStill)
                Endings.push_back({ handle, LossPolicyOf(runtime, instance) });
            return;
        }
        if (instance.Holder.IsSet() && !world.IsAlive(instance.Holder.Entity))
            Endings.push_back({ handle, instance.OnRelease });
        else if (!world.IsAlive(entity))
            Endings.push_back({ handle, LossPolicyOf(runtime, instance) });
        else if (visible.Contains(world.GetEntityPartition(entity)))
            Following.push_back(handle);
    });
    for (const ParticleEffectHandle handle : Following)
        PlaceAtAnchor(world, alpha, runtime, handle);
    for (const Ending& ending : Endings)
        runtime.End(ending.Effect, ending.Policy);
}

void ParticleAnchoring::NoteRelocations(const World& world, ParticleRuntime& runtime)
{
    const FrameRelocations* relocations = world.TryGetResource<FrameRelocations>();
    if (relocations == nullptr || relocations->All().empty())
        return;
    Following.clear();
    runtime.ForEachAnchored([&](ParticleEffectHandle handle, const ParticleEffectInstance&) { Following.push_back(handle); });
    for (const ParticleEffectHandle handle : Following)
    {
        const EntityId anchor = runtime.Find(handle)->Anchor.Entity;
        if (!world.IsAlive(anchor))
            continue;
        // A relocation moves a root, and its pose is what the anchor is drawn after.
        const EntityId root = PresentationRootOf(world, anchor);
        const std::span<const FrameRelocation> all = relocations->All();
        const auto latest = std::find_if(all.rbegin(), all.rend(),
                                         [&](const FrameRelocation& relocation) { return relocation.Entity == root; });
        if (latest != all.rend())
            runtime.NoteRelocation(handle, latest->Serial, latest->Mapping);
    }
}

void ParticleAnchoring::SweepPlaced(World& world, const StoragePartitionSet& visible, double alpha,
                                    ParticleRuntime& runtime, DataAssetCache& effects)
{
    if (!world.IsRegistered<ParticleEmitterComponent>())
        return;
    if (!PlacedEmitters)
        PlacedEmitters.emplace(world);
    PlacedEmitters->ForEachChunkIn(visible, [&](auto& view) {
        const auto emitters = view.template Read<ParticleEmitterComponent>();
        for (std::uint32_t row = 0; row < view.Count(); ++row)
        {
            const ParticleEmitterComponent& emitter = emitters[row];
            const EntityId entity = view.Entity(row);
            ParticleEffectHandle handle = runtime.PlacedBy(entity);
            // An edit to what it plays, or how, starts it again.
            if (const ParticleEffectInstance* playing = runtime.Find(handle);
                playing != nullptr && (runtime.EffectOf(*playing) != emitter.Effect || playing->Space != emitter.Space))
            {
                (void)runtime.Destroy(handle);
                handle = {};
            }
            if (!runtime.Contains(handle))
            {
                if (!emitter.Active || !emitter.Effect.IsValid())
                    continue;
                handle = runtime.Start(effects, ParticleSpawnRequest{ .Effect = emitter.Effect,
                                                                      .Seed = emitter.Seed,
                                                                      .Kind = ParticleInstanceKind::Placed,
                                                                      .Space = emitter.Space,
                                                                      .OnLost = emitter.WhenDestroyed,
                                                                      .Anchor = { .Entity = entity } });
                if (!handle.IsValid())
                    continue;
            }
            runtime.SetSuspended(handle, !emitter.Active);
            PlaceAtAnchor(world, alpha, runtime, handle);
        }
    });
}

void ParticleAnchoring::PlaceAtAnchor(World& world, double alpha, ParticleRuntime& runtime,
                                      ParticleEffectHandle effect)
{
    const ParticleEffectInstance* instance = runtime.Find(effect);
    if (instance == nullptr)
        return;
    const ParticleAnchor& anchor = instance->Anchor;
    const PresentationSample sample = PresentationSampleOf(world, anchor.Entity, alpha);
    Transform3f pose = sample.Pose;
    if (!anchor.Socket.empty())
    {
        // A socket its rig no longer has hides the effect rather than moving it to the origin.
        const std::optional<Transform3f> socket = PresentedSocketPose(world, anchor.Entity, anchor.Socket, alpha);
        if (!socket.has_value())
            return;
        pose = *socket;
    }
    ParticleEmitterFrame frame;
    frame.Origin = pose.TransformPoint(anchor.Offset.Position);
    frame.Rotation = (pose.Rotation * anchor.Offset.Rotation).Normalized();
    frame.Axis = frame.Rotation.RotateVector(Vec3d::Up());
    runtime.Place(effect, frame, sample.Serial);
}
