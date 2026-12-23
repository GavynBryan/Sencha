#pragma once

#include <abilities/AbilityId.h>
#include <abilities/AbilityTrace.h>
#include <ecs/EntityId.h>

#include <vector>

struct AbilityRequestRefusal
{
    EntityId Actor;
    AbilityId Ability;
    AbilityRefusal Reason = AbilityRefusal::None;
};

// A World resource: the starts asked for through AbilityRequestQueue that the last
// ability pass turned away, in the order asked. Each pass begins it again.
struct AbilityRequestRefusals
{
    std::vector<AbilityRequestRefusal> LastPass;
};
