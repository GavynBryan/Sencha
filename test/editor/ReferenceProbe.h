#pragma once

#include "document/DocumentSerialization.h"

#include <core/metadata/Field.h>
#include <core/metadata/TypeSchema.h>
#include <core/serialization/FourCC.h>
#include <world/identity/PersistableRef.h>
#include <world/serialization/ComponentSerializer.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <memory>
#include <string_view>
#include <tuple>

// A component with a plain field naming another entity, and no adapter of its own.
struct ReferenceProbe
{
    PersistableRef Target;
    float Reach = 1.0f;
};

template <>
struct TypeSchema<ReferenceProbe>
{
    static constexpr std::string_view Name = "ReferenceProbe";
    static constexpr std::uint32_t SceneChunkId = MakeFourCC('R', 'F', 'P', 'B');
    static auto Fields()
    {
        return std::tuple{ MakeField("target", &ReferenceProbe::Target).Label("Target"),
                           MakeField("reach", &ReferenceProbe::Reach).Default(1.0f) };
    }
};

inline void RegisterReferenceProbe()
{
    if (EditorSceneSerializers().FindByType(ResolveComponentTypeId<ReferenceProbe>()) == nullptr)
        (void)EditorSceneSerializers().Register(std::make_unique<ComponentSerializer<ReferenceProbe>>());
}
