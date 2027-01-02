#pragma once

#include <anim/AnimPosePool.h>
#include <anim/AnimRigBinding.h>
#include <assets/data/DataAssetHandle.h>
#include <ecs/EntityId.h>

#include <optional>

class AnatomyBindings;
class SkeletonCache;
class World;
struct AnatomyBinding;
struct SkeletonData;

struct PosedRig
{
    const AnimBoundRig* Rig = nullptr;
    const SkeletonData* Skeleton = nullptr;
    AnimPosePool::Slot* Slot = nullptr; // its Simulated has a current pose of this skeleton's joints
};

struct PosedAnatomy
{
    const AnimBoundRig* Rig = nullptr;
    const AnatomyBinding* Anatomy = nullptr;
    const SkeletonData* Skeleton = nullptr;
    AnimPosePool::Slot* Slot = nullptr; // its Simulated has a current pose of this skeleton's joints
};

// Finds what animated entities are made of and how they are posed. For one pass over a World, which it does not outlast.
class PosedAnatomies
{
public:
    [[nodiscard]] static std::optional<PosedAnatomies> In(World& world);

    [[nodiscard]] std::optional<PosedRig> RigOf(EntityId entity, DataAssetHandle rig);
    [[nodiscard]] std::optional<PosedAnatomy> Of(EntityId entity, DataAssetHandle rig);

private:
    PosedAnatomies(World& world, AnimRigBindings& rigs, AnatomyBindings& anatomies, AnimPosePool& poses);

    const World* Reader;
    AnimRigRunCache Rigs;
    const SkeletonCache* Skeletons;
    AnatomyBindings* Anatomies;
    AnimPosePool* Poses;
};

// The rig may be on a child of the character, as a mesh is. The rigged entity itself where there is no character.
[[nodiscard]] EntityId CharacterOf(const World& world, EntityId rigged);
