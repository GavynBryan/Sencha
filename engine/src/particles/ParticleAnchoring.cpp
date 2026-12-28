#include <particles/ParticleAnchoring.h>

#include <attach/Attachment.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <math/geometry/3d/ShortestTurnFromUp.h>
#include <world/GravityFrame.h>
#include <world/relocation/Relocation.h>
#include <world/transform/PresentationPose.h>

#include <algorithm>

namespace
{
// Asked once a frame, so that where nobody's gravity is turned no emitter has its root looked up.
bool AnyGravityIsTurned(const World& world)
{
    bool turned = false;
    if (world.IsRegistered<GravityFrame>())
        world.ForEachComponent<GravityFrame>(
            [&](EntityId, const GravityFrame& frame) { turned = turned || !FallsAsTheWorldDoes(frame); });
    return turned;
}

// The one `root` had before the relocation that `anchor`, which hangs from it, is still drawn from before. A snap
// keeps no up from before it, so there it is the root's own now.
GravityFrame GravityFrameBeforeRelocation(const World& world, EntityId anchor, EntityId root)
{
    const std::optional<Vec3d> upBefore = RootUpBeforeCrossing(world, anchor);
    return upBefore ? CarriedGravityFrame(GravityFrame{}, ShortestTurnFromUp(*upBefore)) : GravityFrameOf(world, root);
}

// Which way what `anchor` emits falls: as the root it hangs from does on the side of a link it is `drawn` on. The
// root's own frame is the far side's from the tick it crosses in.
GravityFrame DrawnGravityFrameOf(const World& world, EntityId anchor, const PresentationSample& drawn,
                                 const ParticleEffectInstance& instance)
{
    const EntityId root = PresentationRootOf(world, anchor);
    if (!drawn.BeforeLatestJump)
        return GravityFrameOf(world, root);
    const bool drawnWhereLastPlaced = instance.PlacedIn != 0 && instance.AnchorSerial == drawn.Serial;
    return drawnWhereLastPlaced ? instance.Frame.GravityFrame : GravityFrameBeforeRelocation(world, anchor, root);
}
} // namespace

void ParticleAnchoring::Place(World& world, const StoragePartitionSet& visible, double alpha,
                              ParticleRuntime& runtime, DataAssetCache& effects)
{
    SomeGravityIsTurned = AnyGravityIsTurned(world);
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
                Endings.push_back({ handle, runtime.LossPolicyOf(instance) });
            return;
        }
        if (!world.IsAlive(entity))
            Endings.push_back({ handle, runtime.LossPolicyOf(instance) });
        else if (visible.Contains(world.GetEntityPartition(entity)))
            Following.push_back(handle);
        else if (instance.Kind == ParticleInstanceKind::Transient)
            Endings.push_back({ handle, ParticleEndPolicy::Expire });
    });
    for (const ParticleEffectHandle handle : Following)
    {
        PlaceAtAnchor(world, alpha, runtime, handle);
        // Nothing ends a one-shot but its own emission, which holds still while it is hidden.
        const ParticleEffectInstance& placed = *runtime.Find(handle);
        if (placed.Kind == ParticleInstanceKind::Transient && !runtime.IsPresented(placed))
            Endings.push_back({ handle, ParticleEndPolicy::Expire });
    }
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
                                                                      .Color = emitter.Color,
                                                                      .Kind = ParticleInstanceKind::Placed,
                                                                      .Space = emitter.Space,
                                                                      .OnLost = emitter.WhenDestroyed,
                                                                      .Anchor = { .Entity = entity } });
                if (!handle.IsValid())
                    continue;
            }
            runtime.SetSuspended(handle, !emitter.Active);
            runtime.SetColor(handle, emitter.Color);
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
    Vec3d offset = anchor.Offset.Position;
    if (!anchor.Socket.empty())
    {
        // A socket its rig lacks hides the effect rather than moving it to the origin, unless the
        // anchor says where to play without it.
        const std::optional<Transform3f> socket = PresentedSocketPose(world, anchor.Entity, anchor.Socket, alpha);
        if (socket.has_value())
            pose = *socket;
        else if (anchor.WithoutSocket.has_value())
            offset = *anchor.WithoutSocket;
        else
            return;
    }
    ParticleEmitterFrame frame;
    frame.Origin = pose.TransformPoint(offset);
    frame.Rotation = (pose.Rotation * anchor.Offset.Rotation).Normalized();
    frame.Axis = frame.Rotation.RotateVector(Vec3d::Up());
    if (SomeGravityIsTurned || sample.BeforeLatestJump || !FallsAsTheWorldDoes(instance->Frame.GravityFrame))
        frame.GravityFrame = DrawnGravityFrameOf(world, anchor.Entity, sample, *instance);
    runtime.Place(effect, frame, sample.Serial);
}
