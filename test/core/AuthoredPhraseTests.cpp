#include <authored/AuthoredPhrase.h>
#include <core/metadata/DataSchemaFields.h>

#include <gtest/gtest.h>

#include <map>

// What a phrase says with some of its names given, and what is wrong with one that could not be said.

namespace
{
using Given = std::map<std::string, std::string, std::less<>>;

std::string Say(std::string_view phrase, const Given& given)
{
    return SayAuthoredPhrase(phrase, [&](std::string_view name, AuthoredPhrasePlace) -> std::optional<std::string> {
        const auto found = given.find(name);
        return found != given.end() ? std::optional(found->second) : std::nullopt;
    });
}

std::vector<std::string> WrongWith(std::string_view phrase)
{
    std::vector<std::string> errors;
    ValidateAuthoredPhrase(phrase, { { "target", false }, { "speed", true } }, "crate.push", errors);
    return errors;
}
} // namespace

TEST(AuthoredPhrase, SaysWhatIsInBracketsOnlyWhenEveryNameInItWasGiven)
{
    constexpr std::string_view kPhrase = "Push {target}[ at {speed}][ from {from} to {to}]";
    EXPECT_EQ(Say(kPhrase, { { "target", "crate" } }), "Push crate");
    EXPECT_EQ(Say(kPhrase, { { "target", "crate" }, { "speed", "4 m/s" } }), "Push crate at 4 m/s");
    EXPECT_EQ(Say(kPhrase, { { "target", "crate" }, { "from", "here" } }), "Push crate") << "half of it is not said";
    EXPECT_EQ(Say(kPhrase, { { "speed", "4 m/s" } }), "Push \xE2\x80\xA6 at 4 m/s") << "what is missing shows";
    EXPECT_EQ(Say("Push", {}), "Push");
}

TEST(AuthoredPhrase, AsksForANameKnowingWhetherItMayBeLeftOut)
{
    std::map<std::string, AuthoredPhrasePlace, std::less<>> asked;
    (void)SayAuthoredPhrase("Push {target}[ at {speed}]", [&](std::string_view name, AuthoredPhrasePlace place) {
        asked.emplace(std::string(name), place);
        return std::optional<std::string>("it");
    });
    EXPECT_EQ(asked.at("target"), AuthoredPhrasePlace::Always);
    EXPECT_EQ(asked.at("speed"), AuthoredPhrasePlace::WhenGiven);
}

TEST(AuthoredPhrase, OneThatCouldNotBeSaidIsRefused)
{
    EXPECT_TRUE(WrongWith("Push {target}[ at {speed}]").empty());
    EXPECT_EQ(WrongWith("Push {crate}").size(), 1u) << "no such name";
    EXPECT_EQ(WrongWith("Push {target} at {speed}").size(), 1u) << "speed may be left out";
    EXPECT_EQ(WrongWith("Push {target").size(), 1u);
    EXPECT_EQ(WrongWith("Push {target}[ hard").size(), 1u);
    EXPECT_EQ(WrongWith("Push {target} hard]").size(), 1u);
    EXPECT_EQ(WrongWith("Push {target}} hard").size(), 1u);
    EXPECT_EQ(WrongWith("Push [{target}[ at {speed}]]").size(), 1u) << "brackets do not nest";
}

TEST(AuthoredPhrase, AFieldWithADefaultAlwaysHasSomethingToSay)
{
    DataFieldSchema defaulted = MakeDataField(DataFieldKind::Float, "speed", {});
    defaulted.Required = false;
    defaulted.Default = 4.0;
    DataFieldSchema absent = MakeDataField(DataFieldKind::Float, "seconds", {});
    absent.Required = false;
    const std::vector<AuthoredPhraseName> names = AuthoredPhraseNamesOf(
        DataField::Record("arguments", {}, {}, { MakeDataField(DataFieldKind::Entity, "target", {}), defaulted, absent }));
    ASSERT_EQ(names.size(), 3u);
    EXPECT_FALSE(names[0].MayBeAbsent);
    EXPECT_FALSE(names[1].MayBeAbsent);
    EXPECT_TRUE(names[2].MayBeAbsent);
}
