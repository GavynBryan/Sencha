#include <anatomy/PosedHitBodySystem.h>

#include <anatomy/AnatomyBinding.h>
#include <anatomy/CharacterPartsBodies.h>
#include <anatomy/PosedAnatomyShapes.h>
#include <anim/AnimPosePool.h>
#include <anim/AnimPoseSystem.h>
#include <anim/AnimRigBinding.h>
#include <anim/AnimRigCompositionSystem.h>
#include <anim/SkeletonCache.h>
#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <core/logging/ReachedLimits.h>
#include <ecs/CommandBuffer.h>
#include <ecs/World.h>
#include <physics/CharacterControllerSystem.h>
#include <physics/PhysicsStepSystem.h>
#include <physics/PhysicsWorld.h>
#include <physics/components/CharacterController.h>
#include <world/relocation/RelocationRules.h>
#include <world/transform/NearestAbove.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>
#include <utility>

struct PosedHitBodySystem::Sources
{
    AnimRigRunCache Rigs;
    const SkeletonCache* Skeletons;
    AnatomyBindings& Anatomies;
    const AnimPosePool& Poses;

    [[nodiscard]] static std::optional<Sources> Of(World& world)
    {
        AnimRigBindings* rigs = world.TryGetResource<AnimRigBindings>();
        AnatomyBindings* anatomies = world.TryGetResource<AnatomyBindings>();
        const AnimPosePool* poses = world.TryGetResource<AnimPosePool>();
        if (rigs == nullptr || anatomies == nullptr || poses == nullptr)
            return std::nullopt;
        return Sources{ AnimRigRunCache(*rigs, world), rigs->SkeletonSource(), *anatomies, *poses };
    }
};

namespace
{
bool HasTheComponents(const World& world)
{
    return world.IsRegistered<PosedHitBody>() && world.IsRegistered<AnimRig>();
}

bool NamesAnatomy(const AnimBoundRig& rig)
{
    return rig.Anatomy.IsValid();
}

// The rig may be on a child of the character, as a mesh is.
EntityId CharacterOf(const World& world, EntityId rigged)
{
    const EntityId character = NearestAtOrAbove(world, rigged, [&](EntityId at) {
        return world.TryGetIfRegistered<CharacterController>(at) != nullptr;
    });
    return character.IsValid() ? character : rigged;
}
} // namespace

PosedHitBodySystem::PosedHitBodySystem(World& world, const Services& services)
    : Uses(services)
    , Installed(&world)
    , PartsBodies(world.SetResource(CharacterPartsBodies(Uses.Physics, Uses.Movers)))
{
    if (!world.IsRegistered<PosedHitBody>())
        return;
    SetRelocationRule<PosedHitBody>(
        world, RelocationRuleKind::Mirrors,
        [](void* system, World& at, EntityId entity, const RelocationFrame&) {
            static_cast<PosedHitBodySystem*>(system)->Relocate(at, entity);
        },
        this);
}

PosedHitBodySystem::~PosedHitBodySystem()
{
    // The bodies and the capsules go with the physics world. Entities that outlive this must not reach into it.
    PartsBodies = {};
}

void PosedHitBodySystem::Order(SystemOrder& order)
{
    order.Before<AnimRigCompositionSystem>();
    order.After<AnimPoseSystem, PhysicsStepSystem>();
    order.AfterIfPresent<CharacterControllerSystem>();
}

void PosedHitBodySystem::FixedLogic(FixedLogicContext& ctx)
{
    World& world = ctx.Entities;
    AnimRigBindings* rigs = world.TryGetResource<AnimRigBindings>();
    if (rigs == nullptr || !HasTheComponents(world))
        return;

    CommandBuffer commands(world);
    AnimRigRunCache bound(*rigs, world);
    // A rig that is still loading, or is broken for now, says nothing about what it needs.
    const auto forEachBound = [&](auto& query, const auto& visit) {
        query.In(world).ForEachChunkIn(ctx.Partitions, [&](auto& view) {
            const auto handles = view.template Read<AnimRig>();
            for (std::uint32_t i = 0; i < view.Count(); ++i)
                if (const AnimBoundRig* rig = bound.Resolve(handles[i].Rig); rig != nullptr && rig->Valid)
                    visit(view.Entity(i), *rig);
        });
    };
    forEachBound(Rigged, [&](EntityId entity, const AnimBoundRig& rig) {
        if (NamesAnatomy(rig))
            commands.AddComponent(entity, PosedHitBody{});
    });
    forEachBound(RiggedAndStruck, [&](EntityId entity, const AnimBoundRig& rig) {
        if (!NamesAnatomy(rig))
            commands.RemoveComponent<PosedHitBody>(entity);
    });
    // In every zone: one with no logic still has its bodies.
    Orphans.In(world).ForEachChunk([&](auto& view) {
        for (std::uint32_t i = 0; i < view.Count(); ++i)
            commands.RemoveComponent<PosedHitBody>(view.Entity(i));
    });
    commands.Flush();
}

void PosedHitBodySystem::ZoneResidency(ZoneResidencyContext& ctx)
{
    if (!HasTheComponents(ctx.Entities))
        return;
    for (const ZoneResidencyChange& change : ctx.Changes)
    {
        if (!change.LeavesPhysics())
            continue;
        StoragePartitionSet leaving;
        leaving.Add(change.Partition);
        EveryHitBody.In(ctx.Entities).ForEachChunkIn(leaving, [&](auto& view) {
            for (PosedHitBody& hit : view.template Write<PosedHitBody>())
                Release(hit);
        });
    }
}

void PosedHitBodySystem::Physics(PhysicsContext& ctx)
{
    Simulated = ctx.Partitions;
    if (!HasTheComponents(ctx.Entities))
        return;
    EveryHitBody.In(ctx.Entities).ForEachChunk([&](auto& view) {
        const bool isHere = Simulated.Contains(view.Partition());
        for (PosedHitBody& hit : view.template Write<PosedHitBody>())
        {
            if (!isHere)
                Release(hit);
            else if (hit.Body.IsValid())
                PartsBodies.Settle(ctx.Entities, hit.Struck, hit.Body);
        }
    });
}

void PosedHitBodySystem::PostFixed(PostFixedContext& ctx)
{
    World& world = ctx.Entities;
    std::optional<Sources> sources = Sources::Of(world);
    if (!sources || !HasTheComponents(world))
        return;

    RefusedThisTick = 0;
    NoRoom = false;
    Posed.In(world).ForEachChunkIn(ctx.Partitions, [&](auto& view) {
        if (!Simulated.Contains(view.Partition()))
            return;
        const auto rigs = view.template Read<AnimRig>();
        auto hits = view.template Write<PosedHitBody>();
        for (std::uint32_t i = 0; i < view.Count(); ++i)
        {
            const EntityId entity = view.Entity(i);
            const AnimPoseState* pose = std::as_const(world).TryGetIfRegistered<AnimPoseState>(entity);
            Update(world, entity, PosedAnatomyOf(*sources, entity, rigs[i], pose), hits[i]);
        }
    });
    const ReachedLimit bodies{ .Times = RefusedThisTick, .Limit = "The physics world's room for bodies",
                               .What = "rigs whose parts are not struck" };
    LogReachedLimits({ &bodies, 1 }, { &Refusals, 1 }, Uses.Log);
}

std::optional<PosedHitBodySystem::PosedAnatomy> PosedHitBodySystem::PosedAnatomyOf(Sources& sources, EntityId entity,
                                                                         const AnimRig& rig, const AnimPoseState* pose)
{
    const AnimBoundRig* bound = sources.Rigs.Resolve(rig.Rig);
    const AnimPosePool::Slot* slot = pose != nullptr ? sources.Poses.Find(pose->Slot, entity) : nullptr;
    if (bound == nullptr || !bound->Valid || slot == nullptr || !slot->Simulated.HasCurrent)
        return std::nullopt;
    const AnatomyBinding* anatomy = sources.Anatomies.Resolve(bound->Anatomy, slot->Skeleton, *Installed);
    if (anatomy == nullptr)
        return std::nullopt;
    if (Uses.Log != nullptr)
        Diagnostics.Report(*Uses.Log, anatomy->Generation, anatomy->Diagnostics);
    const SkeletonData* skeleton = sources.Skeletons->Get(slot->Skeleton);
    if (anatomy->Shapes.empty() || skeleton == nullptr || skeleton->Joints.size() != slot->Simulated.Current.size())
        return std::nullopt;
    return PosedAnatomy{ .Anatomy = anatomy, .Skeleton = skeleton, .Pose = slot->Simulated.Current };
}

void PosedHitBodySystem::Update(const World& world, EntityId entity, const std::optional<PosedAnatomy>& parts,
                                PosedHitBody& hit)
{
    const EntityId struck = CharacterOf(world, entity);
    if (!parts || hit.BindingGeneration != parts->Anatomy->Generation || hit.Struck != struck)
        Release(hit);
    const WorldTransform* at = world.TryGet<WorldTransform>(entity);
    if (!parts || at == nullptr)
        return;
    if (!hit.Body.IsValid() && NoRoom)
    {
        ++RefusedThisTick;
        return;
    }

    PlaceAnatomyShapes(*parts->Anatomy, *parts->Skeleton, parts->Pose, at->Value.Scale, Joints, Places);
    if (hit.Body.IsValid())
    {
        Uses.Physics->PlaceBodyOfParts(hit.Body, at->Value.Position, at->Value.Rotation, Places);
        PartsBodies.Settle(world, struck, hit.Body);
        return;
    }
    const PhysicsBodyId made = MakeBody(world, *parts->Anatomy, at->Value, struck);
    if (made.IsValid())
        hit = { .Body = made, .Struck = struck, .BindingGeneration = parts->Anatomy->Generation };
    else
        ++RefusedThisTick;
    NoRoom = !made.IsValid();
}

PhysicsBodyId PosedHitBodySystem::MakeBody(const World& world, const AnatomyBinding& anatomy, const Transform3f& at,
                                           EntityId struck)
{
    std::vector<BodyPart> made;
    made.reserve(anatomy.Shapes.size());
    for (std::size_t s = 0; s < anatomy.Shapes.size(); ++s)
        made.push_back({ .Shape = anatomy.Shapes[s].Shape, .Place = Places[s], .Region = anatomy.Shapes[s].Region });
    return PartsBodies.Add(world, struck, { .Parts = made, .Position = at.Position, .Rotation = at.Rotation });
}

void PosedHitBodySystem::Release(PosedHitBody& hit)
{
    if (hit.Body.IsValid())
        PartsBodies.Remove(hit.Struck, hit.Body);
    hit = {};
}

void PosedHitBodySystem::Relocate(World& world, EntityId entity)
{
    const World& reader = world;
    std::optional<Sources> sources = Sources::Of(world);
    PosedHitBody* hit = world.TryGet<PosedHitBody>(entity);
    const AnimRig* rig = reader.TryGet<AnimRig>(entity);
    if (sources && hit != nullptr && rig != nullptr && hit->Body.IsValid())
        Update(reader, entity, PosedAnatomyOf(*sources, entity, *rig, reader.TryGetIfRegistered<AnimPoseState>(entity)), *hit);
}
