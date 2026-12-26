#include <render/MeshTintVerbs.h>

#include <ecs/World.h>
#include <render/MeshTints.h>
#include <render/StaticMeshComponent.h>
#include <render/skinned_mesh/SkinnedMeshComponent.h>
#include <time/SimClock.h>

namespace
{
bool HasMesh(const World& world, EntityId entity)
{
    return world.TryGetIfRegistered<StaticMeshComponent>(entity) != nullptr
        || world.TryGetIfRegistered<SkinnedMeshComponent>(entity) != nullptr;
}

VerbAdmission AdmitTint(const World& world, const MeshTints* tints, const MeshTintSpec& spec)
{
    if (tints == nullptr)
        return VerbAdmission::Unavailable;
    if (!IsValidEffectEnvelope(spec.Envelope))
        return VerbAdmission::InvalidArguments;
    return HasMesh(world, spec.Entity) ? VerbAdmission::Accepted : VerbAdmission::Refused;
}
} // namespace

VerbAdmission MeshTintOperations::Flash(const VerbInvocation& invocation, EntityId target, Vec3d color, float amount,
                                        float glow, float attack, float hold, float release)
{
    MeshTints* tints = Entities->TryGetResource<MeshTints>();
    const MeshTintSpec spec{ .Entity = target,
                             .Tint = MeshTint::Of(color, amount, glow),
                             .Envelope = { .Attack = attack, .Hold = hold, .Release = release } };
    const VerbAdmission admission = AdmitTint(*Entities, tints, spec);
    if (admission == VerbAdmission::Accepted)
        tints->Flash(spec, EffectTickOf(invocation, *Clock), Clock->GetFixedDt());
    return admission;
}

VerbAdmission MeshTintOperations::Hold(const VerbInvocation& invocation, EntityId target, Vec3d color, float amount,
                                       float glow, float attack, float release)
{
    MeshTints* tints = Entities->TryGetResource<MeshTints>();
    const MeshTintSpec spec{ .Entity = target,
                             .Tint = MeshTint::Of(color, amount, glow),
                             .Envelope = { .Attack = attack, .Hold = 0.0f, .Release = release } };
    const VerbAdmission admission = AdmitTint(*Entities, tints, spec);
    if (admission == VerbAdmission::Accepted)
        tints->Hold(spec, EffectTickOf(invocation, *Clock), Clock->GetFixedDt(), invocation.Owner);
    else
        Release(invocation);
    return admission;
}

VerbAdmission MeshTintOperations::EndHold(const VerbInvocation& invocation)
{
    Release(invocation);
    return VerbAdmission::Accepted;
}

void MeshTintOperations::Release(const VerbInvocation& invocation)
{
    if (MeshTints* tints = Entities->TryGetResource<MeshTints>())
        tints->Release(invocation.Owner, EffectTickOf(invocation, *Clock), Clock->GetFixedDt());
}
