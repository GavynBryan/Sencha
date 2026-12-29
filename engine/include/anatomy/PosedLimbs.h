#pragma once

#include <anatomy/AnatomyData.h>
#include <ecs/ComponentAnnotations.h>
#include <math/Vec.h>

#include <cstdint>

// How far one limb has come from the clip toward its goal. Every place and turn is in the rig's own space, so a
// crossing or a teleport leaves it right.
struct LimbEase
{
    float Share = 0.0f;     // of the way from the clip's pose to the goal's
    std::uint32_t Goal = 0; // whose goal it follows; zero while it follows none
    Vec3d At{};     // a foot's ground, or the point a hand goes to
    Vec3d Normal{}; // of that ground
    Vec3d Lag{};    // what is still to be made up of a jump in where that is
    Vec3d Turn{};   // axis times radians: a foot's tilt from level, or a head's turn from where the clip faces
};

// On every entity whose rig names an anatomy with limbs. PoseGoalSystem alone writes it (docs/gameplay/anatomy.md).
struct SENCHA_COMPONENT("sencha.posed_limbs") PosedLimbs
{
    // Of the AnatomyBinding the limbs are of, one for each in its order.
    std::uint64_t BindingGeneration = 0;
    LimbEase Limbs[kMostAnatomyLimbs] = {};
};

#if !defined(SENCHA_CODEGEN)
#  include <anatomy/PosedLimbs.sencha.h>
#endif
