#pragma once

#include <logic/Counter.h>
#include <logic/decision/DecisionAgent.h>
#include <logic/decision/TargetAim.h>
#include <logic/EffectReactions.h>
#include <logic/EntitySlots.h>
#include <logic/EntitySlotsSerializer.h>
#include <logic/Responses.h>
#include <logic/ResponsesSerializer.h>
#include <logic/graph/LogicGraph.h>
#include <logic/graph/LogicGraphSerializer.h>
#include <world/ComponentRegistrar.h>
#include <world/serialization/ComponentSerializer.h>

#include <memory>

// Authored logic and the state it keeps: the slots an entity's logic reads other
// entities by; graphs, which run over time; responses, which answer events; effect
// reactions, which answer the effects applied to it; and counters, the named numbers
// level data sets and tests.
using LogicComponents = ComponentSet<EntitySlots, LogicGraph, Responses, EffectReactions, DecisionAgent, TargetAim, Counter>;

inline void RegisterLogicComponents(ComponentRegistrar& registrar)
{
    // A counter's name is required, so a default counter is not a record of its own.
    registrar.AddSerializer(std::make_unique<ComponentSerializerWithoutDefault<Counter>>());
    registrar.AddSerializer(MakeLogicGraphSerializer());
    registrar.AddAll<LogicComponents>();
    // Each persists what it keeps off its row, so hand-written.
    registrar.AddSerializer(MakeResponsesSerializer());
    registrar.AddSerializer(MakeEntitySlotsSerializer());
}

void RegisterLogicRelocation(World& world);
