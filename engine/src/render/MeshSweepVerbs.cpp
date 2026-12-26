#include <render/MeshSweepVerbs.h>

#include <presentation/EffectResources.h>
#include <render/HasMesh.h>
#include <render/MeshSweeps.h>
#include <world/transform/TransformComponents.h>

VerbAdmission MeshSweepOperations::Hold(const VerbInvocation& invocation, EntityId target, Vec3d point, float amount,
                                        float seconds)
{
    MeshSweeps* sweeps = Entities->TryGetResource<MeshSweeps>();
    if (sweeps == nullptr)
        return VerbAdmission::Unavailable;
    if (!IsValidEffectEnvelope({ .Attack = seconds }))
        return VerbAdmission::InvalidArguments;
    const WorldTransform* placed = Entities->TryGetIfRegistered<WorldTransform>(target);
    if (placed == nullptr || !HasMesh(*Entities, target))
        return VerbAdmission::Refused;
    sweeps->Hold({ .Entity = target,
                   .Sweep = { .From = placed->Value.InverseTransformPoint(point), .Amount = amount },
                   .Seconds = seconds },
                 EffectTickOf(invocation, *Clock), Clock->GetFixedDt(), invocation.Owner);
    return VerbAdmission::Accepted;
}

VerbAdmission MeshSweepOperations::EndHold(const VerbInvocation& invocation)
{
    EndHeldEffects<MeshSweeps>(*Entities, invocation, *Clock);
    return VerbAdmission::Accepted;
}
