#pragma once

#include <anatomy/LimbConditions.h>
#include <anatomy/LimbPosing.h>
#include <anatomy/PosedAnatomy.h>
#include <anim/AnimClock.h>
#include <ecs/EntityId.h>

class LocalCollisionSets;
class Logger;
class PhysicsWorld;
class World;

// What the aims of one tick are found from.
struct LimbAimSources
{
    const World& Entities;
    PosedAnatomies& Posed;
    LimbConditions& Conditions;
    const PhysicsWorld* Physics = nullptr; // without it no foot finds ground
    const LocalCollisionSets* Openings = nullptr;
    Logger* Log = nullptr;
    AnimClock Clock{};
    double TickSeconds = 0.0;
};

// Fills in where the figure stands and what each of its limbs is to do. Owner thread: it casts rays, and reads the
// poses other characters have before their own limbs are moved.
void AimLimbs(const LimbAimSources& sources, EntityId rigged, const PosedAnatomy& posed, LimbPoseInput& input);
