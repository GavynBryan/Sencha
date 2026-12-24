#pragma once

#include "authoring/EditorComponentAdapter.h"
#include "commands/CommandStack.h"
#include "document/EditorScene.h"
#include "document/commands/ValueCommand.h"

#include <concepts>
#include <cstdint>
#include <functional>
#include <memory>
#include <utility>

// A drag of one entity's handles. Each dragged Value makes a State of the entity out of the one the drag began with;
// letting go writes that as one command. Cancelling, or an undo while the drag shows, writes back the first.
// The entity is found by its identity, which a redo of its placement keeps and its EntityId does not.
template <typename Value, std::equality_comparable State>
class EntityValueTransaction final : public IValueEditTransaction<Value>
{
public:
    using StateFromFn = std::function<State(const State& before, const Value& dragged)>;
    using WriteFn = void (*)(EditorScene& scene, EntityId entity, const State& state);

    EntityValueTransaction(const EditorComponentContext& context, State before, StateFromFn stateFrom, WriteFn write)
        : Commands(context.Commands)
        , Document(context.Document)
        , Before(std::move(before))
        , StateFrom(std::move(stateFrom))
        , Scene(context.Scene)
        , Edited(context.Scene.PersistentIdOf(context.Entity))
        , Write([&scene = context.Scene, id = Edited, write](const State& state) {
            if (const EntityId entity = scene.EntityWithPersistentId(id); entity.IsValid())
                write(scene, entity, state);
        })
    {
    }
    ~EntityValueTransaction() override { Cancel(); }
    EntityValueTransaction(const EntityValueTransaction&) = delete;
    EntityValueTransaction& operator=(const EntityValueTransaction&) = delete;

    void Preview(const Value& dragged) override
    {
        if (Now == Phase::Undone)
            return;
        if (Now == Phase::Unshown)
            Commands.OpenPendingEdit([this] { PutBack(Phase::Undone); });
        Now = Phase::Shown;
        Write(StateFrom(Before, dragged));
    }

    void Commit(const Value& dragged) override
    {
        if (Now == Phase::Undone)
            return;
        Cancel(); // the command starts from where the drag did
        State after = StateFrom(Before, dragged);
        if (after != Before && Scene.EntityWithPersistentId(Edited).IsValid())
            Commands.Execute(std::make_unique<ValueCommand<State>>(Before, std::move(after), Write, Document));
    }

    void Cancel() override
    {
        if (Now != Phase::Shown)
            return;
        Commands.ClosePendingEdit();
        PutBack(Phase::Unshown);
    }

private:
    enum class Phase : std::uint8_t
    {
        Unshown,
        Shown,
        Undone,
    };

    void PutBack(Phase now)
    {
        Write(Before);
        Now = now;
    }

    CommandStack& Commands;
    EditorDocument& Document;
    State Before;
    StateFromFn StateFrom;
    EditorScene& Scene;
    PersistentEntityId Edited;
    std::function<void(const State&)> Write;
    Phase Now = Phase::Unshown;
};
