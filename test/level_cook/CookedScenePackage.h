#pragma once

#include "../support/ReadBytes.h"

#include <world/ComponentRegistrar.h>
#include <world/RuntimeComponentSchema.h>
#include <world/build/EntityBuildPackage.h>
#include <world/scene/SmapFormat.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <vector>

// A cooked scene's authored entities as the runtime packages them for import.
// The cell meshes the cook generated are left out: they need an asset system to decode.
struct CookedScenePackage
{
    explicit CookedScenePackage(const std::filesystem::path& cookedScene)
    {
        ComponentRegistrar registrar(nullptr, &Serializers, nullptr);
        RegisterEngineComponents(registrar);
        SmapContents contents;
        SmapError error;
        EXPECT_TRUE(ReadSmap(ReadBytes(cookedScene), Serializers, contents, &error)) << error.Message;
        std::erase_if(contents.Entities, [](const SmapEntityRecord& record) { return !record.Persistent.IsValid(); });
        for (const SmapEntityRecord& record : contents.Entities)
            EXPECT_EQ(record.Parent, UINT32_MAX);
        EXPECT_TRUE(BuildEntityPackageFromSmap(contents, Serializers, Package, &error)) << error.Message;
    }

    ComponentSerializerRegistry Serializers;
    EntityBuildPackage Package;
};
