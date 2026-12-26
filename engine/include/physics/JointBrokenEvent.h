#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <ecs/EntityId.h>

// Delivered to the joint.
struct SENCHA_EVENT("joint.broken")
       SENCHA_LABEL("Broken")
       SENCHA_PHRASE("{source} breaks")
       SENCHA_CATEGORY("Physics")
       SENCHA_DESCRIPTION("This joint carried more than it can and let go, or a portal parted its ends.")
JointBroken
{
    SENCHA_FIELD("a")
    SENCHA_LABEL("End A")
    SENCHA_TOOLTIP("What it held; none for the world.")
    EntityId A{};

    SENCHA_FIELD("b")
    SENCHA_LABEL("End B")
    SENCHA_TOOLTIP("What it held; none for the world.")
    EntityId B{};
};

#if !defined(SENCHA_CODEGEN)
#  include <physics/JointBrokenEvent.sencha.h>
#endif
