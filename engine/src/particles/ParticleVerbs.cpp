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

VerbAdmission ParticleOperations::Attach(const VerbInvocation& invocation, AuthoredDataRef effect, EntityId target,
                                         std::optional<std::string_view> socket, std::optional<Vec3d> position,
                                         std::optional<Vec3d> rotation, ParticleSimulationSpace space,
                                         ParticleEndPolicy onRelease, ParticleEndPolicy onTargetLost,
                                         std::int64_t seed, std::optional<Vec3d> color)
{
    ParticleRuntime* runtime = Entities->TryGetResource<ParticleRuntime>();
    const VerbAdmission admission = Hold(runtime, invocation.Owner, effect, target, socket.value_or(""),
                                         position.value_or(Vec3d::Zero()), rotation.value_or(Vec3d::Zero()), space,
                                         onRelease, onTargetLost, seed, color.value_or(Vec3d::One()));
    // A refused acquire holds nothing, including what this holder held before.
    if (admission != VerbAdmission::Accepted && runtime != nullptr)
        (void)runtime->Release(invocation.Owner, *Entities);
    return admission;
}

VerbAdmission ParticleOperations::Hold(ParticleRuntime* runtime, const LeaseOwner& holder, AuthoredDataRef effect,
                                       EntityId target, std::string_view socket, Vec3d position, Vec3d rotation,
                                       ParticleSimulationSpace space, ParticleEndPolicy onRelease,
                                       ParticleEndPolicy onTargetLost, std::int64_t seed, Vec3d color)
{
    const DataAssetCache* effects = Verbs->GetDataAssets();
    if (runtime == nullptr || effects == nullptr)
        return VerbAdmission::Unavailable;
    if (!IsFinite(position) || !IsFinite(rotation))
        return VerbAdmission::InvalidArguments;
    const DataAssetHandle handle = effects->Find(effect.Reference->Path);
    const ParticleEffect* played = effects->TryGet<ParticleEffect>(handle, kParticleEffectType);
    if (played == nullptr || !Entities->IsAlive(target))
        return VerbAdmission::Refused;
    // Collision needs world space.
    if (played->Collides && space == ParticleSimulationSpace::Local)
        return VerbAdmission::Refused;
    if (!socket.empty() && !PresentedSocketPose(*Entities, target, socket, 0.0).has_value())
        return VerbAdmission::Refused;
    const ParticleSpawnRequest request{
        .Effect = handle,
        .Seed = static_cast<std::uint64_t>(seed),
        .Color = color,
        .Kind = ParticleInstanceKind::Held,
        .Space = space,
        .OnRelease = onRelease,
        .OnLost = onTargetLost,
        .Holder = holder,
        .Anchor = { .Entity = target,
                    .Socket = std::string(socket),
                    .Offset = Transform3f(position, Quatf::FromPitchYawRollDegrees(rotation), Vec3d::One()) },
    };
    // Acquired again with the same arguments, as a late joiner's first sight is, it keeps playing.
    if (runtime->Holds(holder, request))
        return VerbAdmission::Accepted;
    (void)runtime->Release(holder, *Entities);
    return runtime->Enqueue(request, HoldEffect(*Entities, *effect.Reference)) ? VerbAdmission::Accepted
                                                                              : VerbAdmission::QueueFull;
}

VerbAdmission ParticleOperations::EndAttach(const VerbInvocation& invocation)
{
    ParticleRuntime* runtime = Entities->TryGetResource<ParticleRuntime>();
    if (runtime == nullptr)
        return VerbAdmission::Unavailable;
    (void)runtime->Release(invocation.Owner, *Entities);
    return VerbAdmission::Accepted;
}
