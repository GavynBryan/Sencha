#pragma once

#include "handles/ValueHandles.h"

#include <ecs/EntityId.h>
#include <math/geometry/3d/Transform3d.h>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

class ComponentPropertySource;
class EditorWorkspace;
struct IComponentSerializer;
struct RuntimeField;

// Which component field has a handle, by the schema's component and field
// names, and what puts it in the world: a new handle is a row.
struct PropertyHandleRule
{
    struct Reading
    {
        float Value = 0.0f;
        // The `Reach` field's value; zero without one.
        float Reach = 0.0f;
        float Side = 1.0f;
    };

    std::string_view Component;
    std::string_view Field;
    HandleShape (*Place)(const Transform3f& object, const Reading& reading);
    // Which side of zero a limit is on, or which edge of an angle has the
    // knob, so that two of one object keep theirs apart.
    float Side = 1.0f;
    // A field of the same component an angle's edges reach as far as.
    std::string_view Reach = {};
};

// The one selected object's handles: a component field that has a rule, edited
// as its sheet's row is, and what the components' adapters offer.
class PropertyHandles
{
public:
    PropertyHandles(EditorWorkspace& workspace, ComponentPropertySource& components);

    // Once a frame: the marks the handles show now.
    void Publish();
    InputConsumed OnInput(const InputEvent& event, PointerCapture& capture) { return Dragged.OnInput(event, capture); }

private:
    // A rule found in the schema: the field it reads and the key it edits.
    struct ResolvedRule
    {
        const PropertyHandleRule* Rule = nullptr;
        const IComponentSerializer* Serializer = nullptr;
        const RuntimeField* Field = nullptr;
        const RuntimeField* Reach = nullptr;
        std::string Key;
        std::string Label;
    };

    [[nodiscard]] std::vector<HandleView> Views() const;
    [[nodiscard]] std::vector<ValueHandle> Offered() const;
    void AppendFieldHandles(EntityId entity, const Transform3f& object, std::vector<ValueHandle>& handles) const;
    void AppendAdapterHandles(EntityId entity, const Transform3f& object, std::vector<ValueHandle>& handles) const;

    EditorWorkspace& Workspace;
    ComponentPropertySource& Components;
    std::vector<ResolvedRule> Rules;
    ValueHandles Dragged;
    // Last: the workspace stops resolving this edit before anything it touches goes.
    std::shared_ptr<const void> Pending;
};
