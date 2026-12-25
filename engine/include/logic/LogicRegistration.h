#pragma once

#include <logic/Counter.h>
#include <logic/decision/DecisionAgent.h>
#include <logic/decision/TargetAim.h>
#include <logic/EffectReactions.h>
#include <logic/Responses.h>
#include <logic/ResponsesSerializer.h>
#include <world/ComponentRegistrar.h>
#include <world/serialization/ComponentSerializer.h>

#include <memory>

// Authored logic and the state it keeps: responses, which answer the
// events they listen for, effect reactions, which answer the
// effects applied to it, and counters, the named numbers level data sets and tests.
using LogicComponents = ComponentSet<Responses, EffectReactions, DecisionAgent, TargetAim, Counter>;

inline void RegisterLogicComponents(ComponentRegistrar& registrar)
{
    // A counter's name is required, so a default counter is not a record of its own.
    registrar.AddSerializer(std::make_unique<ComponentSerializerWithoutDefault<Counter>>());
    registrar.AddAll<LogicComponents>();
    // Responses persist as their authored bindings, kept off the row, so hand-written.
    registrar.AddSerializer(MakeResponsesSerializer());
}

void RegisterLogicRelocation(World& world);
