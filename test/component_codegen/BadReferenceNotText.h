#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredValueTraits.h>

#include <string>

struct SENCHA_DATA_TYPE("test.codegen.bad", 1) BadReferenceNotText
{
    SENCHA_FIELD("mesh")
    SENCHA_ASSET(StaticMesh)
    float Mesh = 0.0f;
};
