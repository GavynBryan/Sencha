#pragma once

#include "authoring/EditorComponentAdapter.h"
#include "commands/CommandStack.h"
#include "document/EntityByIdentity.h"
#include "document/commands/ValueCommand.h"

#include <concepts>
#include <cstdint>
#include <functional>
#include <memory>
#include <utility>

// A drag of one entity's handles. Each dragged Value makes a State of the entity out of the one the drag began with;
// letting go writes that as one command. Cancelling, or an undo while the drag shows, writes back the first.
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
        , Edited(context.Scene, context.Entity)
        , Write(write)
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
        Show(StateFrom(Before, dragged));
    }

    void Commit(const Value& dragged) override
    {
        if (Now == Phase::Undone)
            return;
        Cancel(); // the command starts from where the drag did
        State after = StateFrom(Before, dragged);
        if (const EntityId entity = Edited.Live(); after != Before && entity.IsValid())
            Commands.Execute(MakeEntityValueCommand(entity, Before, std::move(after), Write, Document));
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

    void Show(const State& state)
    {
        if (const EntityId entity = Edited.Live(); entity.IsValid())
            Write(Scene, entity, state);
    }

    void PutBack(Phase now)
    {
        Show(Before);
        Now = now;
    }

    CommandStack& Commands;
    EditorDocument& Document;
    State Before;
    StateFromFn StateFrom;
    EditorScene& Scene;
    EntityByIdentity Edited;
    WriteFn Write;
    Phase Now = Phase::Unshown;
};
