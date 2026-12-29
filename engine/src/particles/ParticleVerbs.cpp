#include <particles/ParticleVerbs.h>

#include <assets/data/DataAssetCache.h>
#include <attach/Attachment.h>
#include <authored/VerbDispatcher.h>
#include <core/assets/AssetRef.h>
#include <core/assets/AssetStoreTable.h>
#include <ecs/World.h>
#include <math/IsFinite.h>
#include <particles/ParticleRuntime.h>
#include <world/GravityFrame.h>

namespace
{
// Who asks may end, and its own hold with it, before the next frame starts the effect.
AssetLease HoldEffect(const World& world, const AssetRef& effect)
{
    const AssetStoreTable* stores = world.TryGetResource<AssetStoreTable>();
    IAssetStore* effects = stores != nullptr ? stores->Find(AssetType::Data, AssetArity::Single) : nullptr;
    return effects != nullptr ? effects->TryAcquireLease(effect.Path) : AssetLease{};
}

bool FiniteAnchor(std::optional<Vec3d> position, std::optional<Vec3d> rotation, std::optional<Vec3d> withoutSocket)
{
    const auto finite = [](const std::optional<Vec3d>& value) { return !value.has_value() || IsFinite(*value); };
    return finite(position) && finite(rotation) && finite(withoutSocket);
}

ParticleAnchor AnchorOf(EntityId target, std::optional<std::string_view> socket, std::optional<Vec3d> position,
                        std::optional<Vec3d> rotation, std::optional<Vec3d> withoutSocket)
{
    return { .Entity = target,
             .Socket = std::string(socket.value_or("")),
             .Offset = Transform3f(position.value_or(Vec3d::Zero()),
                                   Quatf::FromPitchYawRollDegrees(rotation.value_or(Vec3d::Zero())), Vec3d::One()),
             .WithoutSocket = withoutSocket };
}
} // namespace

VerbAdmission ParticleOperations::Emit(const VerbInvocation& invocation, AuthoredDataRef effect, Vec3d point,
                                       std::optional<Vec3d> normal, std::int64_t seed, float scale,
                                       std::optional<Vec3d> color)
{
    ParticleRuntime* runtime = Entities->TryGetResource<ParticleRuntime>();
    const DataAssetCache* effects = Verbs->GetDataAssets();
    if (runtime == nullptr || effects == nullptr)
        return VerbAdmission::Unavailable;
    if (!IsFinite(point) || (normal.has_value() && !IsFinite(*normal)))
        return VerbAdmission::InvalidArguments;
    const DataAssetHandle handle = effects->Find(effect.Reference->Path);
    const ParticleEffect* played = effects->TryGet<ParticleEffect>(handle, kParticleEffectType);
    if (played == nullptr || played->Endless)
        return VerbAdmission::Refused;
    const ParticleSpawnRequest request{ .Effect = handle,
                                        .Point = point,
                                        .Normal = normal.value_or(Vec3d::Zero()),
                                        .Seed = static_cast<std::uint64_t>(seed),
                                        .Scale = scale,
                                        .Color = color.value_or(Vec3d::One()),
                                        .GravityFrame = invocation.GravityFrame != nullptr ? *invocation.GravityFrame
                                                                                    : GravityFrame{} };
    return runtime->Enqueue(request, HoldEffect(*Entities, *effect.Reference)) ? VerbAdmission::Accepted
                                                                              : VerbAdmission::QueueFull;
}

VerbAdmission ParticleOperations::EmitOn(const VerbInvocation&, AuthoredDataRef effect, EntityId target,
                                         std::optional<std::string_view> socket, std::optional<Vec3d> position,
                                         std::optional<Vec3d> rotation, std::optional<Vec3d> withoutSocket,
                                         ParticleSimulationSpace space, std::int64_t seed, float scale,
                                         std::optional<Vec3d> color)
{
    ParticleRuntime* runtime = Entities->TryGetResource<ParticleRuntime>();
    if (runtime == nullptr)
        return VerbAdmission::Unavailable;
    if (!FiniteAnchor(position, rotation, withoutSocket))
        return VerbAdmission::InvalidArguments;
    ParticleSpawnRequest request{ .Effect = {},
                                  .Seed = static_cast<std::uint64_t>(seed),
                                  .Scale = scale,
                                  .Color = color.value_or(Vec3d::One()),
                                  .Kind = ParticleInstanceKind::Transient,
                                  .Space = space,
                                  .Anchor = AnchorOf(target, socket, position, rotation, withoutSocket) };
    const ParticleEffect* played = nullptr;
    if (const VerbAdmission followable = Followable(effect, request, played); followable != VerbAdmission::Accepted)
        return followable;
    if (played->Endless)
        return VerbAdmission::Refused;
    return runtime->Enqueue(request, HoldEffect(*Entities, *effect.Reference)) ? VerbAdmission::Accepted
                                                                              : VerbAdmission::QueueFull;
}

VerbAdmission ParticleOperations::Attach(const VerbInvocation& invocation, AuthoredDataRef effect, EntityId target,
                                         std::optional<std::string_view> socket, std::optional<Vec3d> position,
                                         std::optional<Vec3d> rotation, std::optional<Vec3d> withoutSocket,
                                         ParticleSimulationSpace space, ParticleEndPolicy onRelease,
                                         ParticleEndPolicy onTargetLost, std::int64_t seed,
                                         std::optional<Vec3d> color)
{
    ParticleRuntime* runtime = Entities->TryGetResource<ParticleRuntime>();
    if (runtime == nullptr)
        return VerbAdmission::Unavailable;
    const ParticleSpawnRequest request{ .Effect = {},
                                        .Seed = static_cast<std::uint64_t>(seed),
                                        .Color = color.value_or(Vec3d::One()),
                                        .Kind = ParticleInstanceKind::Held,
                                        .Space = space,
                                        .OnRelease = onRelease,
                                        .OnLost = onTargetLost,
                                        .Holder = invocation.Owner,
                                        .Anchor = AnchorOf(target, socket, position, rotation, withoutSocket) };
    const VerbAdmission admission = FiniteAnchor(position, rotation, withoutSocket)
                                        ? Hold(*runtime, effect, request)
                                        : VerbAdmission::InvalidArguments;
    // A refused acquire holds nothing, including what this holder held before.
    if (admission != VerbAdmission::Accepted)
        (void)runtime->Release(invocation.Owner, *Entities);
    return admission;
}

VerbAdmission ParticleOperations::Hold(ParticleRuntime& runtime, AuthoredDataRef effect, ParticleSpawnRequest request)
{
    const ParticleEffect* played = nullptr;
    if (const VerbAdmission followable = Followable(effect, request, played); followable != VerbAdmission::Accepted)
        return followable;
    // Acquired again with the same arguments, as a late joiner's first sight is, it keeps playing.
    if (runtime.Holds(request.Holder, request))
        return VerbAdmission::Accepted;
    (void)runtime.Release(request.Holder, *Entities);
    return runtime.Enqueue(request, HoldEffect(*Entities, *effect.Reference)) ? VerbAdmission::Accepted
                                                                             : VerbAdmission::QueueFull;
}

VerbAdmission ParticleOperations::Followable(AuthoredDataRef effect, ParticleSpawnRequest& request,
                                             const ParticleEffect*& played) const
{
    const DataAssetCache* effects = Verbs->GetDataAssets();
    if (effects == nullptr)
        return VerbAdmission::Unavailable;
    request.Effect = effects->Find(effect.Reference->Path);
    played = effects->TryGet<ParticleEffect>(request.Effect, kParticleEffectType);
    const ParticleAnchor& anchor = request.Anchor;
    if (played == nullptr || !Entities->IsAlive(anchor.Entity))
        return VerbAdmission::Refused;
    // Collision needs world space.
    if (played->Collides && request.Space == ParticleSimulationSpace::Local)
        return VerbAdmission::Refused;
    if (!anchor.Socket.empty() && !anchor.WithoutSocket.has_value()
        && !PresentedSocketPose(*Entities, anchor.Entity, anchor.Socket, 0.0).has_value())
        return VerbAdmission::Refused;
    return VerbAdmission::Accepted;
}

VerbAdmission ParticleOperations::EndAttach(const VerbInvocation& invocation)
{
    ParticleRuntime* runtime = Entities->TryGetResource<ParticleRuntime>();
    if (runtime == nullptr)
        return VerbAdmission::Unavailable;
    (void)runtime->Release(invocation.Owner, *Entities);
    return VerbAdmission::Accepted;
}
