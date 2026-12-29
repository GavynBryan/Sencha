#include "presenters/VerbChoiceRows.h"

#include <gtest/gtest.h>

#include <string>
#include <utility>
#include <vector>

namespace
{
using Strings = std::vector<std::string>;

Strings KeysFor(const PropertyVerb& verb, std::string_view typed)
{
    Strings keys;
    for (const UiRow& row : VerbChoiceRows(verb, typed))
        keys.push_back(row.Key);
    return keys;
}
}

TEST(VerbChoiceRows, TypingNarrowsTheChoicesAndEachIsChosenByItsOwnKey)
{
    const PropertyVerb verb{ .Id = "add", .Label = "Add", .Choices = { "Nav Agent", "Nav Link", "Note" },
                             .ChoiceKeys = { "nav.agent", "nav.link", "note" } };
    EXPECT_EQ(KeysFor(verb, ""), (Strings{ "nav.agent", "nav.link", "note" }));
    EXPECT_EQ(KeysFor(verb, "nav"), (Strings{ "nav.agent", "nav.link" }));
    EXPECT_TRUE(KeysFor(verb, "squad").empty()) << "only a verb that takes a new name offers what was typed";
    EXPECT_FALSE(IsTypedInto(verb));
}

TEST(VerbChoiceRows, WhatIsTypedIsOfferedLastUntilAChoiceIsExactlyThat)
{
    PropertyVerb verb{ .Id = "name", .Label = "Name", .Choices = { "squad.red", "squad.redder" }, .TakesNewName = true };
    EXPECT_EQ(KeysFor(verb, ""), (Strings{ "squad.red", "squad.redder" }));
    EXPECT_EQ(KeysFor(verb, "squad.re"), (Strings{ "squad.red", "squad.redder", "squad.re" }));
    EXPECT_EQ(KeysFor(verb, "squad.red"), (Strings{ "squad.red", "squad.redder" }));
    EXPECT_EQ(KeysFor(verb, "Squad.Red"), (Strings{ "squad.red", "squad.redder" })) << "a second one by case alone";
    EXPECT_TRUE(IsTypedInto(verb));
    verb.Choices.clear();
    EXPECT_TRUE(verb.AsksForChoice()) << "with nothing to choose from there is still a name to type";
}
