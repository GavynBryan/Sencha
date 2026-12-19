#pragma once

#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/EntityNameComponent.h"

#include <core/logging/LoggingProvider.h>
#include <physics/components/Collider.h>
#include <physics/components/RigidBody.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

// Link prefabs written as a designer saves them, under a content root of the test's own.
class LinkPrefabs
{
public:
    LinkPrefabs()
        : Root(std::filesystem::temp_directory_path()
               / ("sencha_links_" + std::to_string(reinterpret_cast<std::uintptr_t>(this))))
    {
        std::filesystem::remove_all(Root);
        std::filesystem::create_directories(Root / "props");
    }
    ~LinkPrefabs()
    {
        std::error_code ignored;
        std::filesystem::remove_all(Root, ignored);
    }
    LinkPrefabs(const LinkPrefabs&) = delete;
    LinkPrefabs& operator=(const LinkPrefabs&) = delete;

    static EntityId AddBody(EditorDocument& document, const CollisionShape& shape, std::optional<RigidBody> body,
                            const Transform3f& pose = Transform3f::Identity())
    {
        const EntityId entity = document.GetScene().CreateEntity(pose, "Link");
        World& world = document.GetScene().GetRegistry().Components;
        world.AddComponent(entity, Collider{ shape });
        if (body)
            world.AddComponent(entity, *body);
        return entity;
    }

    std::string Save(EditorDocument& document, const std::string& name)
    {
        EXPECT_TRUE(document.SaveAs((Root / "props" / (name + ".sscene")).generic_string()));
        return "asset://props/" + name + ".sscene";
    }

    std::string Write(const std::string& name, const CollisionShape& shape, std::optional<RigidBody> body = RigidBody{},
                      const Transform3f& pose = Transform3f::Identity())
    {
        EditorDocument document(Logging);
        AddBody(document, shape, body, pose);
        return Save(document, name);
    }

    LoggingProvider Logging;
    std::filesystem::path Root;
};
