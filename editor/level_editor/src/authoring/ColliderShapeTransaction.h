#pragma once

#include "authoring/EditorComponentAdapter.h"
#include "commands/CommandStack.h"
#include "document/EditorScene.h"
#include "document/commands/ValueCommand.h"

#include <physics/components/Collider.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <utility>

// A collider's shape changed by a handle whose value is a `Value`: every
// preview is worked out from the shape as it was, and an undo while one shows
// puts that back and ends the edit.
template <typename Value>
class ColliderShapeTransaction final : public IValueEditTransaction<Value>
{
public:
    using Reshape = std::function<CollisionShape(const CollisionShape& before, const Value& value)>;

    ColliderShapeTransaction(const EditorComponentContext& context, const Collider& before, Reshape reshape)
        : Context(context), Before(before), Reshaped(std::move(reshape)) {}
    ~ColliderShapeTransaction() override { Cancel(); }

    void Preview(const Value& value) override
    {
        if (Now == Phase::Undone)
            return;
        if (Now == Phase::Unshown)
            Context.Commands.OpenPendingEdit([this] { PutBack(Phase::Undone); });
        Now = Phase::Shown;
        Context.Scene.SetComponent(Context.Entity, After(value));
    }

    void Commit(const Value& value) override
    {
        const bool undone = Now == Phase::Undone;
        Cancel();
        const Collider after = After(value);
        if (undone || after.Shape == Before.Shape)
            return;
        Context.Commands.Execute(std::make_unique<ValueCommand<Collider>>(
            Before, after,
            [&scene = Context.Scene, entity = Context.Entity](const Collider& set) { scene.SetComponent(entity, set); },
            Context.Document));
    }

    void Cancel() override
    {
        if (Now != Phase::Shown)
            return;
        Context.Commands.ClosePendingEdit();
        PutBack(Phase::Unshown);
    }

private:
    enum class Phase : std::uint8_t
    {
        Unshown,
        Shown,
        Undone,
    };

    [[nodiscard]] Collider After(const Value& value) const
    {
        Collider after = Before;
        after.Shape = Reshaped(Before.Shape, value);
        return after;
    }

    void PutBack(Phase now)
    {
        Context.Scene.SetComponent(Context.Entity, Before);
        Now = now;
    }

    EditorComponentContext Context;
    Collider Before;
    Reshape Reshaped;
    Phase Now = Phase::Unshown;
};
