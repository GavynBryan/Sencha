#include <anatomy/PosedHitBodySystem.h>

#include <anatomy/AnatomyBinding.h>
#include <anatomy/CharacterPartsBodies.h>
#include <anatomy/PosedAnatomy.h>
#include <anatomy/PosedAnatomyShapes.h>
#include <anim/AnimPoseSystem.h>
#include <anim/AnimRigBinding.h>
#include <anim/AnimRigCompositionSystem.h>
#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <core/logging/ReachedLimits.h>
#include <ecs/World.h>
#include <physics/CharacterControllerSystem.h>
#include <physics/PhysicsStepSystem.h>
#include <physics/PhysicsWorld.h>
#include <world/relocation/RelocationRules.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>
#include <utility>

namespace
{
bool HasTheComponents(const World& world)
{
    return world.IsRegistered<PosedHitBody>() && world.IsRegistered<AnimRig>();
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

    Struck.Settle(world, ctx.Partitions, *rigs, [](const AnimBoundRig& rig) { return rig.Anatomy.IsValid(); });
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
    std::optional<PosedAnatomies> posed = PosedAnatomies::In(world);
    if (!posed || !HasTheComponents(world))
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
            Update(world, entity, PartsOf(*posed, entity, rigs[i]), hits[i]);
        }
    });
    const ReachedLimit bodies{ .Times = RefusedThisTick, .Limit = "The physics world's room for bodies",
                               .What = "rigs whose parts are not struck" };
    LogReachedLimits({ &bodies, 1 }, { &Refusals, 1 }, Uses.Log);
}

std::optional<PosedAnatomy> PosedHitBodySystem::PartsOf(PosedAnatomies& posed, EntityId entity, const AnimRig& rig)
{
    std::optional<PosedAnatomy> parts = posed.Of(entity, rig.Rig);
    if (parts && Uses.Log != nullptr)
        Diagnostics.Report(*Uses.Log, parts->Anatomy->Generation, parts->Anatomy->Diagnostics);
    return parts && !parts->Anatomy->Shapes.empty() ? parts : std::nullopt;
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

    PlaceAnatomyShapes(*parts->Anatomy, *parts->Skeleton, parts->Slot->Simulated.Current, at->Value.Scale, Joints, Places);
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
    std::optional<PosedAnatomies> posed = PosedAnatomies::In(world);
    PosedHitBody* hit = world.TryGet<PosedHitBody>(entity);
    const AnimRig* rig = reader.TryGet<AnimRig>(entity);
    if (!posed || hit == nullptr || rig == nullptr || !hit->Body.IsValid())
        return;
    Update(reader, entity, PartsOf(*posed, entity, *rig), *hit);
}
