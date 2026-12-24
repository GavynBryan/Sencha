#include <beam/BeamVerbs.h>

#include <assets/data/DataAssetCache.h>
#include <attach/LeasedMesh.h>
#include <authored/VerbDispatcher.h>
#include <beam/Beams.h>
#include <camera/CameraEffectArguments.h>
#include <ecs/World.h>
#include <math/IsFinite.h>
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

VerbAdmission BeamOperations::Show(const BeamSpec& spec, const CameraEffectTiming& timing)
{
    BeamState* beams = Entities->TryGetResource<BeamState>();
    if (beams == nullptr)
        return VerbAdmission::Unavailable;
    return AdmissionOf(beams->Show(*Entities, spec, timing));
}

VerbAdmission BeamOperations::Beam(const VerbInvocation& invocation, EntityId from, Vec3d point, const AssetRef& mesh,
                                   const AssetRef& material, std::optional<std::string_view> socket,
                                   std::optional<Vec3d> offset, float width, float seconds, float fade)
{
    if (!IsFinite(point) || fade > seconds)
        return VerbAdmission::InvalidArguments;
    LeasedMesh drawn;
    if (const LeasedMeshResult leased = LeaseMesh(*Entities, mesh, material, drawn); leased != LeasedMeshResult::Leased)
        return leased == LeasedMeshResult::Unavailable ? VerbAdmission::Unavailable : VerbAdmission::Refused;
    const BeamSpec spec{ .From = from,
                         .Socket = socket.value_or(""),
                         .Offset = offset.value_or(Vec3d::Zero()),
                         .To = { .Anchor = SpanAnchor::Point, .Offset = point },
                         .Mesh = drawn.MeshHandle(),
                         .Materials = drawn.MaterialsHandle(),
                         .Width = width };
    const CameraEnvelope shown{ .Hold = seconds - fade, .Release = fade };
    return Show(spec, CameraEffectTiming::Once(shown, CameraEffectTickOf(invocation, *Clock), EntityId{}));
}

VerbAdmission BeamOperations::Hold(const VerbInvocation& invocation, EntityId from, const AssetRef& mesh,
                                   const AssetRef& material, BeamEndFollows endFollows, std::optional<Vec3d> point,
                                   std::optional<EntityId> endTarget, float range,
                                   std::optional<std::string_view> socket, std::optional<Vec3d> offset, float width,
                                   std::optional<AuthoredDataRef> endEffect, float attack, float release)
{
    const std::optional<SpanEnd> end = EndOf(from, endFollows, point, endTarget, range);
    if (!end)
        return VerbAdmission::InvalidArguments;
    LeasedMesh drawn;
    if (const LeasedMeshResult leased = LeaseMesh(*Entities, mesh, material, drawn); leased != LeasedMeshResult::Leased)
        return leased == LeasedMeshResult::Unavailable ? VerbAdmission::Unavailable : VerbAdmission::Refused;
    const DataAssetCache* effects = Verbs->GetDataAssets();
    const DataAssetHandle effect =
        endEffect && effects != nullptr ? effects->Find((*endEffect).Reference->Path) : DataAssetHandle{};
    const BeamSpec spec{ .From = from,
                         .Socket = socket.value_or(""),
                         .Offset = offset.value_or(Vec3d::Zero()),
                         .To = *end,
                         .Mesh = drawn.MeshHandle(),
                         .Materials = drawn.MaterialsHandle(),
                         .Width = width,
                         .EndEffect = effect };
    const CameraEnvelope held{ .Attack = attack, .Release = release };
    return Show(spec,
                CameraEffectTiming::Held(held, CameraEffectTickOf(invocation, *Clock), EntityId{}, invocation.Owner));
}

VerbAdmission BeamOperations::EndHold(const VerbInvocation& invocation)
{
    BeamState* beams = Entities->TryGetResource<BeamState>();
    if (beams == nullptr)
        return VerbAdmission::Unavailable;
    beams->Release(invocation.Owner, CameraEffectTickOf(invocation, *Clock), Clock->GetFixedDt());
    return VerbAdmission::Accepted;
}
