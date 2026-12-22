#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredValueTraits.h>

#include <string>

struct SENCHA_RECORD BadTiming
{
    SENCHA_FIELD("attack")
    float Attack = 0.0f;
};

struct SENCHA_DATA_TYPE("test.codegen.bad", 1) BadInlineKeyed
{
    SENCHA_FIELD("timing")
    SENCHA_INLINE
    BadTiming Timing;
};
