// A workspace's explorers as one table: a row is its action, its entry among
// the explorers and where paging and choosing in it go.

#include "actions/ActionCatalog.h"
#include "actions/ActionContext.h"
#include "workspaces/ExplorerTable.h"

#include <SDL3/SDL_keycode.h>

#include <gtest/gtest.h>

#include <string>
#include <vector>

TEST(ExplorerTable, ARowIsItsActionItsEntryAndWherePagingAndChoosingGo)
{
    ActionCatalog catalog;
    ActionContext context;
    ExplorerTable table;
    std::vector<std::string> chosen;
    for (const char* id : { "rigs", "joints" })
        table.Offer(catalog, context,
                    { .Id = id,
                      .Title = std::string(id) + " title",
                      .Chords = { { SDLK_R, {} } },
                      .Explore =
                          [id](const ExplorerQuery&) {
                              ExplorerPage page;
                              page.Empty = id;
                              return page;
                          },
                      .Choose = [&chosen, id](std::string_view key, ExplorerChoice, std::size_t) {
                          chosen.push_back(std::string(id) + ":" + std::string(key));
                      } });

    ASSERT_NE(catalog.Find("explorer.rigs"), nullptr);
    EXPECT_EQ(catalog.Find("explorer.rigs")->Label, "rigs title");
    EXPECT_EQ(catalog.Find("explorer.rigs")->Category, "Explore");
    const std::vector<WorkspaceExplorerInfo> infos = table.Infos();
    ASSERT_EQ(infos.size(), 2u);
    EXPECT_EQ(infos[1].Id, "joints");
    EXPECT_EQ(infos[1].Action, "explorer.joints") << "the entry and its action name each other once";
    EXPECT_EQ(infos[1].Shape, ExplorerShape::Outline);

    EXPECT_EQ(table.Explore({ .Explorer = "joints" }).Empty, "joints");
    EXPECT_TRUE(table.Explore({ .Explorer = "missing" }).Empty.empty());
    table.Choose("rigs", "hero", ExplorerChoice::Pick, 0);
    table.Choose("missing", "hero", ExplorerChoice::Pick, 0);
    EXPECT_EQ(chosen, std::vector<std::string>{ "rigs:hero" });
}

TEST(ExplorerTable, AWorkspaceAsksForOneOnceAndIsToldWhenItIsPutAway)
{
    ActionCatalog catalog;
    ActionContext context;
    ExplorerTable table;
    int closed = 0;
    table.Offer(catalog, context, { .Id = "rigs", .Title = "Rigs", .Closed = [&] { ++closed; } });
    table.Offer(catalog, context, { .Id = "joints", .Title = "Joints" });
    EXPECT_TRUE(table.TakeAsked().empty());
    table.Ask("rigs");
    EXPECT_EQ(table.TakeAsked(), "rigs");
    EXPECT_TRUE(table.TakeAsked().empty());
    table.Closed("joints");
    table.Closed("missing");
    EXPECT_EQ(closed, 0);
    table.Closed("rigs");
    EXPECT_EQ(closed, 1);
}

TEST(ExplorerTable, ADoubleClickWhereChoosingAddsIsOneChoice)
{
    ActionCatalog catalog;
    ActionContext context;
    ExplorerTable table;
    std::vector<std::string> added;
    table.Offer(catalog, context,
                { .Id = "steps",
                  .Title = "Steps",
                  .Choose = [&](std::string_view key, ExplorerChoice, std::size_t) { added.emplace_back(key); },
                  .DoubleClick = ExplorerDoubleClick::PicksOnce });
    const auto doubleClick = [&](std::string_view key) {
        for (const ExplorerChoice choice : { ExplorerChoice::Pick, ExplorerChoice::Commit, ExplorerChoice::Pick })
            table.Choose("steps", key, choice, 0);
    };
    doubleClick("wait");
    EXPECT_EQ(added, std::vector<std::string>{ "wait" });
    table.Choose("steps", "wait", ExplorerChoice::Pick, 0);
    EXPECT_EQ(added.size(), 2u) << "a click after it adds another";
    doubleClick("choose");
    EXPECT_EQ(added.size(), 3u);
}

TEST(ExplorerTable, ADoubleClickThatEndsInItsCommitIsPickedNoMoreAfterIt)
{
    ActionCatalog catalog;
    ActionContext context;
    ExplorerTable table;
    std::vector<ExplorerChoice> heard;
    table.Offer(catalog, context,
                { .Id = "states",
                  .Title = "States",
                  .Choose = [&](std::string_view, ExplorerChoice choice, std::size_t) { heard.push_back(choice); },
                  .DoubleClick = ExplorerDoubleClick::EndsInCommit });
    for (const ExplorerChoice choice : { ExplorerChoice::Pick, ExplorerChoice::Commit, ExplorerChoice::Pick })
        table.Choose("states", "moving", choice, 0);
    EXPECT_EQ(heard, (std::vector<ExplorerChoice>{ ExplorerChoice::Pick, ExplorerChoice::Commit }));
    table.Choose("states", "moving", ExplorerChoice::Pick, 0);
    EXPECT_EQ(heard.size(), 3u) << "a click after it is one of its own";
}
