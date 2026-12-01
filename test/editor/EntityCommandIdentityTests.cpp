// Entity commands find their entities by persistent identity, not by the
// handle they saw when they ran: another command's undo restores an entity
// under a new handle, and the earlier command's undo and redo must still land.

#include <gtest/gtest.h>

#include "commands/CommandStack.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/EntityBranches.h"
#include "document/WorldDocument.h"
#include "document/commands/DeleteEntityCommand.h"
#include "document/commands/DuplicateEntitiesCommand.h"
#include "document/commands/MoveEntitiesToZoneCommand.h"
#include "document/commands/PlaceEntityCommand.h"
#include "selection/SelectionContext.h"
#include "selection/SelectionService.h"

#include <core/logging/LoggingProvider.h>

namespace
{
class EntityCommandIdentityTest : public ::testing::Test
{
protected:
    static void SetUpTestSuite() { RegisterDocumentSerializers(); }

    void SetUp() override
    {
        World.NewWorld("Identity");
        Source = World.Manifest().Zones[0].Id;
        Target = World.AddZone(World.Manifest().Graphs[0].Id, "Target");
        ASSERT_TRUE(World.LoadZone(Target));
    }

    [[nodiscard]] EditorDocument& Focus() { return World.FocusDocument(); }
    [[nodiscard]] EditorDocument& Other() { return *World.ZoneDocument(Target); }

    void Delete(EditorDocument& document, PersistentEntityId id)
    {
        const EntityId entity = document.GetScene().EntityWithPersistentId(id);
        ASSERT_TRUE(entity.IsValid());
        Stack.Execute(MakeDeleteEntitiesCommand(std::span(&entity, 1), document.GetScene(), document, Selection));
    }

    LoggingProvider Logging;
    WorldDocument World{ Logging, WorldDocument::UserState::Ignored };
    SelectionContext Context;
    SelectionService Selection{ Context };
    CommandStack Stack;
    ZoneId Source;
    ZoneId Target;
};

TEST_F(EntityCommandIdentityTest, UndoingAPlacementRemovesTheEntityADeleteUndoRestored)
{
    auto place = std::make_unique<PlaceEntityCommand>("", Transform3f::Identity(), Focus(), Selection);
    PlaceEntityCommand& placed = *place;
    Stack.Execute(std::move(place));
    const PersistentEntityId id = Focus().GetScene().PersistentIdOf(placed.Placed());
    Delete(Focus(), id);

    Stack.Undo();
    ASSERT_TRUE(Focus().GetScene().EntityWithPersistentId(id).IsValid());
    Stack.Undo();
    EXPECT_EQ(Focus().GetScene().GetEntityCount(), 0u) << "the placement's undo finds the restored entity";

    Stack.Redo();
    Stack.Redo();
    EXPECT_EQ(Focus().GetScene().GetEntityCount(), 0u) << "the delete's redo finds the replaced entity";
    Stack.Undo();
    EXPECT_EQ(Focus().GetScene().GetEntityCount(), 1u);
    EXPECT_TRUE(Focus().GetScene().EntityWithPersistentId(id).IsValid());
}

TEST_F(EntityCommandIdentityTest, ADuplicatesCopiesKeepTheirIdentityAcrossRedoAndUndo)
{
    const EntityId source = Focus().GetScene().CreateEntity(Vec3d::Zero());
    const Transform3f at = Transform3f::Identity();
    Stack.Execute(std::make_unique<DuplicateEntitiesCommand>(std::span(&source, 1), std::span(&at, 1),
                                                             Focus().GetScene(), Focus(), Selection,
                                                             DuplicateBranchPolicy::Subtree));
    const PersistentEntityId copy = Focus().GetScene().PersistentIdOf(Selection.GetPrimarySelection().Entity);
    Stack.Undo();
    Stack.Redo();
    EXPECT_TRUE(Focus().GetScene().EntityWithPersistentId(copy).IsValid()) << "a redo restores the same copy";

    Delete(Focus(), copy);
    Stack.Undo();
    Stack.Undo();
    EXPECT_EQ(Focus().GetScene().GetEntityCount(), 1u) << "the duplicate's undo finds the restored copy";
    EXPECT_FALSE(Focus().GetScene().EntityWithPersistentId(copy).IsValid());
}

TEST_F(EntityCommandIdentityTest, AMovesUndoFindsTheEntityADeleteUndoRestoredInTheTarget)
{
    const EntityId entity = Focus().GetScene().CreateEntity(Vec3d::Zero());
    const PersistentEntityId id = Focus().GetScene().PersistentIdOf(entity);
    Stack.Execute(MakeMoveEntitiesToZoneCommand(std::span(&entity, 1), World, Target, Selection));
    Delete(Other(), id);

    Stack.Undo();
    Stack.Undo();
    EXPECT_EQ(Other().GetScene().GetEntityCount(), 0u);
    EXPECT_EQ(Focus().GetScene().GetEntityCount(), 1u);
    EXPECT_TRUE(Focus().GetScene().EntityWithPersistentId(id).IsValid());

    Stack.Redo();
    EXPECT_EQ(Focus().GetScene().GetEntityCount(), 0u) << "the move's redo finds the entity its undo restored";
    EXPECT_TRUE(Other().GetScene().EntityWithPersistentId(id).IsValid());
}
} // namespace
