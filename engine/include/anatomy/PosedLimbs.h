#pragma once

#include <anatomy/AnatomyData.h>
#include <ecs/ComponentAnnotations.h>
#include <ecs/ComponentTraits.h>
#include <anim/AnimRigComposition.h>
#include <math/Vec.h>

#include <cstdint>
#include <tuple>

// How far one limb has come from the clip toward its goal. Every place and turn is in the rig's own space, so a
// crossing or a teleport leaves it right.
struct LimbEase
{
    float Share = 0.0f;     // of the way from the clip's pose to the goal's
    std::uint32_t Goal = 0; // whose goal it follows; zero while it follows none
    Vec3d At{};     // a foot's ground, or the point a hand goes to
    Vec3d Normal{}; // of that ground
    Vec3d Lag{};    // what is still to be made up of a jump in where that is
    Vec3d Turn{};   // a foot's tilt from level as axis times radians; a head's (yaw, pitch) from where the clip faces
    float Ground = 0.0f; // how high over the clips' ground a foot's was last shown
};

// On every entity whose rig names an anatomy with limbs. PoseGoalSystem alone writes it (docs/gameplay/anatomy.md).
struct SENCHA_COMPONENT("sencha.posed_limbs") PosedLimbs
{
    // Of the AnatomyBinding the limbs are of, one for each in its order.
    std::uint64_t BindingGeneration = 0;
    Vec3d Up{}; // the one the feet's ground is kept against
    LimbEase Limbs[kMostAnatomyLimbs] = {};
};

#if !defined(SENCHA_CODEGEN)
#  include <anatomy/PosedLimbs.sencha.h>
#endif

// A limb is posed on the simulation's pose, so whoever has limbs needs one.
template <>
struct ComponentTraits<PosedLimbs>
{
    using DerivedComponents = std::tuple<AnimSimulatedPoseConsumer>;
};
