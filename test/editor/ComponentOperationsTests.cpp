// component.set: one field of a component, named as entity.describe shows it,
// set as one undo step, with the kind the field already holds.

#include "WorkspaceFixture.h"

#include "operations/EditorOperations.h"
#include "operations/LevelOperations.h"
#include "operations/LevelSubjects.h"
#include "operations/LevelTarget.h"

#include <components/CameraComponent.h>
#include <core/json/JsonParser.h>
#include <core/json/JsonStringify.h>
#include <world/registry/Registry.h>

#include <gtest/gtest.h>

namespace
{
class ComponentOperationsTest : public WorkspaceTest
{
protected:
    void SetUp() override
    {
        WorkspaceTest::SetUp();
        std::vector<std::string> errors;
        ASSERT_TRUE(Operations.Register("level", LevelOperations(Workspace.Level, Operations), errors));
        Ok("brush.box", R"({"name": "Hall", "min": [0, 0, 0], "max": [8, 3, 6]})");
        // A camera on the brush, for a plain float field the document saves.
        Scene().GetRegistry().Components.AddComponent(Hall(), CameraComponent{});
    }

    EntityId Hall() { return ResolveEntitySubject(Workspace.ActiveDocument(), "@Hall").Entities.front(); }

    JsonValue Call(std::string_view name, std::string_view arguments)
    {
        return Operations.Invoke(name, JsonParse(arguments).value_or(JsonValue{}));
    }

    JsonValue Ok(std::string_view name, std::string_view arguments)
    {
        JsonValue answer = Call(name, arguments);
        EXPECT_EQ(answer.Find("status")->AsString(), "ok") << name << ": " << JsonStringify(answer);
        const JsonValue* data = answer.Find("data");
        return data != nullptr ? *data : JsonValue{};
    }

    static std::string Code(const JsonValue& answer)
    {
        const JsonValue* code = answer.Find("code");
        return code != nullptr ? code->AsString() : std::string{};
    }

    float NearPlane() { return Scene().GetRegistry().Components.TryGet<CameraComponent>(Hall())->NearPlane; }

    EditorOperations Operations;
};
}

TEST_F(ComponentOperationsTest, AFieldIsSetAndUndone)
{
    const float before = NearPlane();
    const JsonValue set = Ok("component.set",
                             R"({"subject": "@Hall", "component": "Camera", "field": "near_plane", "value": "0.5"})");
    EXPECT_FLOAT_EQ(NearPlane(), 0.5f);
    EXPECT_EQ(set.Find("stored")->AsString(), "0.5");
    Commands.Undo();
    EXPECT_FLOAT_EQ(NearPlane(), before);
}

TEST_F(ComponentOperationsTest, WhatCannotBeSetRefusesWithWhatCould)
{
    const JsonValue absent = Call("component.set",
                                  R"({"subject": "@Hall", "component": "nope", "field": "x", "value": "1"})");
    EXPECT_EQ(Code(absent), "component.absent");
    EXPECT_NE(JsonStringify(*absent.Find("detail")).find("Camera"), std::string::npos) << "the components it has";

    const JsonValue unknown = Call("component.set",
                                   R"({"subject": "@Hall", "component": "Camera", "field": "depth", "value": "1"})");
    EXPECT_EQ(Code(unknown), "component.field_unknown");
    EXPECT_NE(JsonStringify(*unknown.Find("detail")).find("near_plane"), std::string::npos) << "the fields it has";

    constexpr std::string_view textForANumber =
        R"({"subject": "@Hall", "component": "Camera", "field": "near_plane", "value": "\"loud\""})";
    EXPECT_EQ(Code(Call("component.set", textForANumber)), "component.value_invalid");
}
