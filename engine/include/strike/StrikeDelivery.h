#pragma once

#include <authored/AuthoredQueryId.h>
#include <authored/AuthoredValue.h>
#include <ecs/EntityId.h>
#include <effects/EffectId.h>
#include <effects/EffectSource.h>
#include <gameplay_tags/GameplayTagId.h>
#include <math/Vec.h>
#include <physics/HitRegionResolver.h>
#include <projectile/ProjectileHit.h>

#include <span>

class AuthoredEventDispatcher;
class AuthoredQueryDispatcher;
class World;
struct FixedSimTime;

// One strike: what was struck, the occurrence it is told of, and which way the
// strike went, for whatever reacts to it.
struct Strike
{
    EntityId Target{};
    ProjectileHit Hit{};
    Vec3d Direction = Vec3d::Zero();
};

// An effect a strike applies, and how much of it.
struct StrikeEffect
{
    EffectId Effect{};
    float Scale = 1.0f;
};

// Whether a strike's effects can change `target`: it is there and has attributes.
[[nodiscard]] bool TakesStrikeEffects(const World& world, EntityId target);

// Applies `scale` of `effect` to `target` as from `source`, when the effect is
// valid and the target takes strike effects. False when it does not.
bool ApplyStrikeEffect(World& world, EntityId target, EffectId effect, const FixedSimTime& now, float scale,
                       const EffectSource& source);

//=============================================================================
// StrikeDelivery
//
// What every strike does to what it struck, whatever struck it -- a projectile,
// a contact line, a trace: applies its effects to a target that has attributes,
// as from where it struck and the way it went, then announces projectile.hit at
// the target (docs/gameplay/strikes.md). The cue a strike makes is its source's,
// appended with AppendSourcedCue. The authority's only; owner thread.
//=============================================================================
class StrikeDelivery
{
public:
    // Either may be null: without events nothing is told, and without queries
    // every strike applies as authored.
    StrikeDelivery(AuthoredEventDispatcher* events, const AuthoredQueryDispatcher* queries)
        : Events(events)
        , Queries(queries)
    {
    }

    // Nothing happens to a target that is gone, or that is the instigator.
    void Deliver(World& world, const Strike& strike, std::span<const StrikeEffect> effects, const FixedSimTime& now);

    // What `query` answers for {target, region, kind}: 1 without one, or for an
    // answer that is not a finite number of at least zero.
    [[nodiscard]] float Scale(AuthoredQueryHandle query, EntityId target, GameplayTagId region, GameplayTagId kind);

    // The region struck: the part the hit names, else the HitRegion of `target` a
    // path from `from` along `direction` meets first, looking a body's depth past
    // where it struck, `distance` along. None when neither says.
    [[nodiscard]] GameplayTagId Region(const World& world, EntityId target, GameplayTagId struck, const Vec3d& from,
                                       const Vec3d& direction, float distance);

private:
    AuthoredEventDispatcher* Events;
    const AuthoredQueryDispatcher* Queries;
    HitRegionResolver Regions;
    AuthoredArguments ScaleArguments;
    AuthoredValue ScaleAnswer;
};
