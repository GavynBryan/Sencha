#include <beam/BeamVerbs.h>

#include <assets/data/DataAssetCache.h>
#include <attach/LeasedMesh.h>
#include <authored/VerbDispatcher.h>
#include <beam/Beams.h>
#include <ecs/World.h>
#include <math/IsFinite.h>
#include <presentation/EffectResources.h>
#include <time/SimClock.h>

namespace
{
VerbAdmission AdmissionOf(BeamResult result)
{
    switch (result)
    {
    case BeamResult::Shown: return VerbAdmission::Accepted;
    case BeamResult::NotPresenting: return VerbAdmission::Unavailable;
    case BeamResult::NoStart: return VerbAdmission::Refused;
    case BeamResult::Full: return VerbAdmission::QueueFull;
    }
    return VerbAdmission::Refused;
}

std::optional<SpanEnd> EndOf(EntityId from, BeamEndFollows follows, std::optional<Vec3d> point,
                             std::optional<EntityId> target, float range)
{
    switch (follows)
    {
    case BeamEndFollows::Point:
        if (!point || !IsFinite(*point))
            return std::nullopt;
        return SpanEnd{ .Anchor = SpanAnchor::Point, .Offset = *point };
    case BeamEndFollows::Target:
        if (!target)
            return std::nullopt;
        return SpanEnd{ .Anchor = SpanAnchor::Entity, .Entity = *target };
    case BeamEndFollows::Aim:
        return SpanEnd{ .Anchor = SpanAnchor::Aim, .Entity = from, .Offset = Vec3d(0.0f, 0.0f, range) };
    }
    return std::nullopt;
}
} // namespace

BeamOperations::BeamOperations(World& world, const FixedSimulationLoop& clock, const VerbDispatcher& verbs)
    : Entities(&world)
    , Clock(&clock)
    , Verbs(&verbs)
{
}

VerbAdmission BeamOperations::Drawn(const AssetRef& mesh, const AssetRef& material, BeamSpec spec,
                                    const EffectTiming& timing)
{
    BeamState* beams = Entities->TryGetResource<BeamState>();
    if (beams == nullptr)
        return VerbAdmission::Unavailable;
    LeasedMesh drawn;
    if (const LeasedMeshResult leased = LeaseMesh(*Entities, mesh, material, drawn); leased != LeasedMeshResult::Leased)
        return leased == LeasedMeshResult::Unavailable ? VerbAdmission::Unavailable : VerbAdmission::Refused;
    spec.Mesh = drawn.MeshHandle();
    spec.Materials = drawn.MaterialsHandle();
    return AdmissionOf(beams->Show(*Entities, spec, timing));
}

VerbAdmission BeamOperations::Beam(const VerbInvocation& invocation, EntityId from, Vec3d point, const AssetRef& mesh,
                                   const AssetRef& material, std::optional<std::string_view> socket,
                                   std::optional<Vec3d> offset, std::optional<Vec3d> withoutSocket, float width,
                                   float seconds, float fade, bool startStays, float drawIn)
{
    if (!IsFinite(point) || fade > seconds || drawIn > seconds)
        return VerbAdmission::InvalidArguments;
    const BeamSpec spec{ .From = from,
                         .Socket = socket.value_or(""),
                         .Offset = offset.value_or(Vec3d::Zero()),
                         .WithoutSocket = withoutSocket,
                         .To = { .Anchor = SpanAnchor::Point, .Offset = point },
                         .Width = width,
                         .StartStays = startStays,
                         .DrawIn = drawIn };
    const EffectEnvelope shown{ .Hold = seconds - fade, .Release = fade };
    return Drawn(mesh, material, spec,
                 EffectTiming::Once(shown, EffectTickOf(invocation, *Clock)));
}

VerbAdmission BeamOperations::Hold(const VerbInvocation& invocation, EntityId from, const AssetRef& mesh,
                                   const AssetRef& material, BeamEndFollows endFollows, std::optional<Vec3d> point,
                                   std::optional<EntityId> endTarget, float range,
                                   std::optional<std::string_view> socket, std::optional<Vec3d> offset,
                                   std::optional<Vec3d> withoutSocket, float width,
                                   std::optional<AuthoredDataRef> endEffect, float attack, float release)
{
    const std::optional<SpanEnd> end = EndOf(from, endFollows, point, endTarget, range);
    if (!end)
        return VerbAdmission::InvalidArguments;
    const DataAssetCache* effects = Verbs->GetDataAssets();
    const DataAssetHandle effect =
        endEffect && effects != nullptr ? effects->Find((*endEffect).Reference->Path) : DataAssetHandle{};
    const BeamSpec spec{ .From = from,
                         .Socket = socket.value_or(""),
                         .Offset = offset.value_or(Vec3d::Zero()),
                         .WithoutSocket = withoutSocket,
                         .To = *end,
                         .Width = width,
                         .EndEffect = effect };
    const EffectEnvelope held{ .Attack = attack, .Release = release };
    return Drawn(mesh, material, spec,
                 EffectTiming::Held(held, EffectTickOf(invocation, *Clock), invocation.Owner));
}

VerbAdmission BeamOperations::EndHold(const VerbInvocation& invocation)
{
    if (Entities->TryGetResource<BeamState>() == nullptr)
        return VerbAdmission::Unavailable;
    EndHeldEffects<BeamState>(*Entities, invocation, *Clock);
    return VerbAdmission::Accepted;
}
