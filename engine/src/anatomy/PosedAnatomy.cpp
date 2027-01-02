#include <anatomy/PosedAnatomy.h>

#include <anatomy/AnatomyBinding.h>
#include <anim/AnimPoseState.h>
#include <anim/SkeletonCache.h>
#include <ecs/World.h>
#include <physics/components/CharacterController.h>
#include <world/transform/NearestAbove.h>

PosedAnatomies::PosedAnatomies(World& world, AnimRigBindings& rigs, AnatomyBindings& anatomies, AnimPosePool& poses)
    : Reader(&world)
    , Rigs(rigs, world)
    , Skeletons(rigs.SkeletonSource())
    , Anatomies(&anatomies)
    , Poses(&poses)
{
}

std::optional<PosedAnatomies> PosedAnatomies::In(World& world)
{
    AnimRigBindings* rigs = world.TryGetResource<AnimRigBindings>();
    AnatomyBindings* anatomies = world.TryGetResource<AnatomyBindings>();
    AnimPosePool* poses = world.TryGetResource<AnimPosePool>();
    if (rigs == nullptr || anatomies == nullptr || poses == nullptr)
        return std::nullopt;
    return PosedAnatomies(world, *rigs, *anatomies, *poses);
}

std::optional<PosedRig> PosedAnatomies::RigOf(EntityId entity, DataAssetHandle rig)
{
    const AnimPoseState* pose = Reader->TryGetIfRegistered<AnimPoseState>(entity);
    const AnimBoundRig* bound = Rigs.Resolve(rig);
    AnimPosePool::Slot* slot = pose != nullptr ? Poses->Find(pose->Slot, entity) : nullptr;
    if (bound == nullptr || !bound->Valid || slot == nullptr || !slot->Simulated.HasCurrent)
        return std::nullopt;
    const SkeletonData* skeleton = Skeletons != nullptr ? Skeletons->Get(slot->Skeleton) : nullptr;
    if (skeleton == nullptr || skeleton->Joints.size() != slot->Simulated.Current.size())
        return std::nullopt;
    return PosedRig{ .Rig = bound, .Skeleton = skeleton, .Slot = slot };
}

std::optional<PosedAnatomy> PosedAnatomies::Of(EntityId entity, DataAssetHandle rig)
{
    const std::optional<PosedRig> posed = RigOf(entity, rig);
    if (!posed)
        return std::nullopt;
    const AnatomyBinding* anatomy = Anatomies->Resolve(posed->Rig->Anatomy, posed->Slot->Skeleton, *Reader);
    if (anatomy == nullptr)
        return std::nullopt;
    return PosedAnatomy{ .Rig = posed->Rig, .Anatomy = anatomy, .Skeleton = posed->Skeleton, .Slot = posed->Slot };
}

EntityId CharacterOf(const World& world, EntityId rigged)
{
    const EntityId character = NearestAtOrAbove(world, rigged, [&](EntityId at) {
        return world.TryGetIfRegistered<CharacterController>(at) != nullptr;
    });
    return character.IsValid() ? character : rigged;
}
