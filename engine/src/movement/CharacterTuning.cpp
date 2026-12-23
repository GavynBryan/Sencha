#include <movement/CharacterTuning.h>

#include <attributes/AttributeSet.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <movement/MovementDefs.h>
#include <movement/MovementIntent.h>
#include <movement/MovementProfileBindingCache.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/CharacterMovement.h>
#include <movement/components/MovementTuning.h>

namespace
{
    float MoveSpeedOf(const World& world, EntityId entity)
    {
        constexpr float fallback = ResolvedMovementTuning{}.MaxSpeed;
        const AttributeSet* attributes = world.TryGet<AttributeSet>(entity);
        const MovementDefs* defs = world.TryGetResource<MovementDefs>();
        if (attributes == nullptr || defs == nullptr || !defs->MoveSpeed.IsValid())
            return fallback;
        return attributes->GetCurrent(defs->MoveSpeed, fallback);
    }

    MovementResolveContext FactsOf(const World& world, EntityId entity, const MovementIntent* intent)
    {
        MovementResolveContext facts;
        facts.Jump = intent != nullptr && intent->Jump;
        facts.Tags = world.TryGet<GameplayTagContainer>(entity);
        if (const CharacterMovement* movement = world.TryGet<CharacterMovement>(entity))
            facts.Mode = movement->Mode;
        if (const SupportState* support = world.TryGet<SupportState>(entity))
        {
            facts.Support = support->Kind;
            facts.SurfaceFriction = support->SurfaceFriction;
        }
        if (const Immersion* immersion = world.TryGet<Immersion>(entity))
            facts.Immersion = immersion->Fraction;
        return facts;
    }
}

MovementResolveResult ResolveCharacterTuning(const World& world,
                                             EntityId entity,
                                             const MovementIntent* intent,
                                             MovementProfileBindingCache& bindings,
                                             std::string* bindError,
                                             bool collectTrace)
{
    const float moveSpeed = MoveSpeedOf(world, entity);
    const MovementTuningSource* source = world.TryGet<MovementTuningSource>(entity);
    const BoundMovementProfile* profile =
        bindings.Get(source != nullptr ? source->Profile : MovementProfileHandle{}, bindError);
    if (profile == nullptr)
    {
        MovementResolveResult unauthored;
        unauthored.Tuning.MaxSpeed = moveSpeed;
        return unauthored;
    }
    return ResolveMovementTuning(*profile, FactsOf(world, entity, intent), moveSpeed, collectTrace);
}
