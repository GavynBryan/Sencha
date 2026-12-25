#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredValueTraits.h>
#include <authored/VerbInvocation.h>
#include <ecs/EntityId.h>

#include <optional>

class BadHalo
{
public:
    SENCHA_LEASE("test.bad.halo")
    SENCHA_COSMETIC
    VerbAdmission Show(const VerbInvocation& invocation, SENCHA_ARG("target") std::optional<EntityId> target);
    SENCHA_LEASE_RELEASE("test.bad.halo")
    VerbAdmission EndShow(const VerbInvocation& invocation);
};
