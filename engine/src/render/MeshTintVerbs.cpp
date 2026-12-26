#include <render/MeshTintVerbs.h>

#include <presentation/EffectResources.h>
#include <render/HasMesh.h>
#include <render/MeshTints.h>

namespace
{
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
    return admission;
}

VerbAdmission MeshTintOperations::EndHold(const VerbInvocation& invocation)
{
    EndHeldEffects<MeshTints>(*Entities, invocation, *Clock);
    return VerbAdmission::Accepted;
}
