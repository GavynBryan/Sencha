#include "ShippedUiContent.h"

#include <gtest/gtest.h>

#include <app/EngineConsoleBuiltins.h>
#include <app/OptionsModel.h>
#include <assets/data/DataAssetLease.h>
#include <audio/AudioService.h>
#include <core/config/AudioConfig.h>
#include <core/console/ConsoleRegistry.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/World.h>

#include <SDL3/SDL.h>

#include <cstdint>
#include <string>
#include <vector>

// Which settings a player is offered, in which section, and what changing one does. The
// catalog says what exists; the cvars this host registered say what is offered.

namespace
{
template <typename T>
void RegisterSetting(ConsoleRegistry& registry, std::string name, T value)
{
    ASSERT_TRUE(registry.RegisterCVar({ .Name = std::move(name),
                                        .Owner = "test",
                                        .Type = TypeOf(CVarValue{ value }),
                                        .DefaultValue = value,
                                        .CurrentValue = value,
                                        .Flags = CVarFlags::Archive }));
}

template <typename T>
T Setting(const ConsoleRegistry& registry, std::string_view name)
{
    return std::get<T>(registry.FindCVar(name)->CurrentValue);
}

OptionRow Toggle(std::string label, std::string cvar)
{
    return { .Label = std::move(label), .CVar = std::move(cvar), .Control = OptionControl::Toggle };
}

OptionRow FrameCap()
{
    return { .Label = "Frame Rate Cap",
             .CVar = "r.target_fps",
             .Control = OptionControl::Choice,
             .Choices = { { "Unlimited", "0" }, { "60", "60" }, { "120", "120" } } };
}

OptionsModel ModelOf(std::vector<OptionSection> sections)
{
    OptionsModel model;
    model.SetCatalog({ std::move(sections) });
    return model;
}

OptionsModel ModelOfOne(OptionRow row) { return ModelOf({ { "section", "Section", { std::move(row) } } }); }

// As "Section: Row, Row" per section, which is what a player sees.
std::vector<std::string> Outline(const OptionsModel& model, const ConsoleRegistry& registry)
{
    std::vector<std::string> outline;
    const PresentedOptions shown = model.Present(registry);
    for (const UiRow& section : shown.Sections)
    {
        std::string line = section.Label + ":";
        for (const UiRow& row : shown.Rows)
        {
            if (row.Group == section.Key)
                line += " " + row.Label + ",";
        }
        line.pop_back();
        outline.push_back(std::move(line));
    }
    return outline;
}

UiValue Label(const char* text) { return UiValue(std::string(text)); }
}

TEST(OptionsModelTest, TheShippedCatalogOffersWhatThisHostRegistered)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    ShippedUiContent content;
    DataAssetLease<OptionsCatalog> lease(kOptionsCatalogAsset, kOptionsCatalogType);
    const OptionsCatalog* catalog = lease.Get(content.Assets().Assets, content.Assets().DataAssets);
    ASSERT_NE(catalog, nullptr) << "the engine's own options.sdata did not load";
    OptionsModel model;
    model.SetCatalog(*catalog);

    ConsoleRegistry registry;
    EXPECT_FALSE(model.OffersAny(registry));

    LoggingProvider logging;
    EngineAudioConfig config;
    config.EnablePlayback = true;
    AudioService audio(logging, config);
    World world;
    EngineConsoleBuiltins::RegisterPlayerSettingCVars(registry, &audio, nullptr, &world);
    EXPECT_TRUE(model.OffersAny(registry));
    EXPECT_EQ(Outline(model, registry),
              (std::vector<std::string>{ "Audio: Master Volume, Mute When Unfocused", "Controls: Look Sensitivity",
                                         "Accessibility: Reduced Flashing" }))
        << "with no window there is nothing under Display, so no such section";

    EXPECT_TRUE(model.Apply(registry, "audio.volume", UiValue(7.0)));
    EXPECT_NEAR(audio.GetMasterVolume(), 0.35f, 1e-5f);

    // What a window would register.
    RegisterSetting(registry, "window.mode", std::string("windowed"));
    RegisterSetting(registry, "r.target_fps", 60.0);
    EXPECT_EQ(Outline(model, registry).at(1), "Display: Display Mode, Frame Rate Cap");
    EXPECT_TRUE(model.Apply(registry, "window.mode", Label("Fullscreen")));
    EXPECT_EQ(Setting<std::string>(registry, "window.mode"), "fullscreen");
    EXPECT_TRUE(model.Apply(registry, "r.target_fps", Label("Unlimited")));
    EXPECT_DOUBLE_EQ(Setting<double>(registry, "r.target_fps"), 0.0);
}

TEST(OptionsModelTest, RegisteredRowsGoAfterTheRowTheyNameOrLast)
{
    ConsoleRegistry registry;
    for (const char* cvar : { "volume", "mute", "music", "hints" })
        RegisterSetting(registry, cvar, false);
    OptionsModel model = ModelOf({ { "audio", "Audio", { Toggle("Volume", "volume"), Toggle("Mute", "mute") } } });

    model.RegisterRows("engine", "audio", { Toggle("Music", "music") }, "volume");
    model.RegisterRows("game", "audio", { Toggle("Hints", "hints") });
    EXPECT_EQ(Outline(model, registry), (std::vector<std::string>{ "Audio: Volume, Music, Mute, Hints" }));
}

TEST(OptionsModelTest, ASectionTheCatalogLacksIsAddedAtTheEnd)
{
    ConsoleRegistry registry;
    RegisterSetting(registry, "mute", false);
    RegisterSetting(registry, "compass", false);
    OptionsModel model = ModelOf({ { "audio", "Audio", { Toggle("Mute", "mute") } } });

    model.RegisterRows("game", "HUD", { Toggle("Compass", "compass") });
    EXPECT_EQ(Outline(model, registry), (std::vector<std::string>{ "Audio: Mute", "HUD: Compass" }));
}

TEST(OptionsModelTest, TheCatalogsOwnRowForASettingWins)
{
    ConsoleRegistry registry;
    RegisterSetting(registry, "music", false);
    OptionsModel model = ModelOf({ { "sound", "Sound", { Toggle("Soundtrack", "music") } } });

    model.RegisterRows("engine", "audio", { Toggle("Music", "music") });
    EXPECT_EQ(Outline(model, registry), (std::vector<std::string>{ "Sound: Soundtrack" }));
}

TEST(OptionsModelTest, AnOwnersRowsAreReplacedAndGoWithIt)
{
    ConsoleRegistry registry;
    for (const char* cvar : { "a", "b", "c" })
        RegisterSetting(registry, cvar, false);
    OptionsModel model;
    model.RegisterRows("first", "game", { Toggle("A", "a") });
    model.RegisterRows("second", "game", { Toggle("C", "c") });

    model.RegisterRows("first", "game", { Toggle("B", "b") });
    EXPECT_EQ(Outline(model, registry), (std::vector<std::string>{ "game: B, C" }));
    model.UnregisterOwner("first");
    EXPECT_EQ(Outline(model, registry), (std::vector<std::string>{ "game: C" }));
    model.UnregisterOwner("second");
    EXPECT_FALSE(model.OffersAny(registry));
}

TEST(OptionsModelTest, ASliderCountsStepsFromZeroWhateverItsBounds)
{
    ConsoleRegistry registry;
    RegisterSetting(registry, "sensitivity", 1.02);
    const OptionsModel model = ModelOfOne({ .Label = "Sensitivity", .CVar = "sensitivity", .Min = 0.25, .Max = 3.0 });
    const UiRow row = model.Present(registry).Rows.at(0);
    EXPECT_EQ(row.Key, "sensitivity");
    EXPECT_EQ(row.Control, UiRowControls::Range);
    EXPECT_DOUBLE_EQ(row.Min, 0.0);
    EXPECT_DOUBLE_EQ(row.Max, 55.0);
    EXPECT_DOUBLE_EQ(row.Step, 1.0);
    EXPECT_DOUBLE_EQ(row.Number, 15.0);
    EXPECT_EQ(row.Value, "1");

    EXPECT_TRUE(model.Apply(registry, "sensitivity", UiValue(16.0)));
    EXPECT_NEAR(Setting<double>(registry, "sensitivity"), 1.05, 1e-9);
    EXPECT_TRUE(model.Apply(registry, "sensitivity", UiValue(500.0)));
    EXPECT_DOUBLE_EQ(Setting<double>(registry, "sensitivity"), 3.0);
    EXPECT_TRUE(model.Apply(registry, "sensitivity", UiValue(-1.0)));
    EXPECT_DOUBLE_EQ(Setting<double>(registry, "sensitivity"), 0.25);
}

TEST(OptionsModelTest, ASliderReachesItsRightEndWhenTheStepsDoNotLandOnIt)
{
    ConsoleRegistry registry;
    RegisterSetting(registry, "scale", 0.0);
    const OptionsModel model = ModelOfOne({ .Label = "Scale", .CVar = "scale", .Min = 0.0, .Max = 1.0, .Step = 0.3 });
    EXPECT_TRUE(model.Apply(registry, "scale", UiValue(model.Present(registry).Rows.at(0).Max)));
    EXPECT_DOUBLE_EQ(Setting<double>(registry, "scale"), 1.0);
}

TEST(OptionsModelTest, ASliderOverAWholeNumberWritesOne)
{
    ConsoleRegistry registry;
    RegisterSetting(registry, "lives", std::int64_t{ 3 });
    const OptionsModel model = ModelOfOne({ .Label = "Lives", .CVar = "lives", .Min = 1, .Max = 9, .Step = 1 });
    EXPECT_TRUE(model.Apply(registry, "lives", UiValue(4.0)));
    EXPECT_EQ(Setting<std::int64_t>(registry, "lives"), 5);
}

TEST(OptionsModelTest, ASettingIsTheSameOneHoweverItsNameIsCased)
{
    ConsoleRegistry registry;
    RegisterSetting(registry, "volume", false);
    RegisterSetting(registry, "music", false);
    OptionsModel model;
    model.RegisterRows("engine", "audio", { Toggle("Volume", "Volume") });
    model.RegisterRows("game", "audio", { Toggle("Music", "MUSIC"), Toggle("Volume again", "volume") }, "VOLUME");
    EXPECT_EQ(Outline(model, registry), (std::vector<std::string>{ "audio: Volume, Music" }));
}

TEST(OptionsModelTest, AChoiceShowsLabelsAndWritesTheValueBehindOne)
{
    ConsoleRegistry registry;
    RegisterSetting(registry, "r.target_fps", 0.0);
    const OptionsModel model = ModelOfOne(FrameCap());
    EXPECT_EQ(model.Present(registry).Rows.at(0).Value, "Unlimited");
    EXPECT_EQ(model.Present(registry).Rows.at(0).Choices, (std::vector<std::string>{ "Unlimited", "60", "120" }));

    EXPECT_TRUE(model.Apply(registry, "r.target_fps", Label("120")));
    EXPECT_DOUBLE_EQ(Setting<double>(registry, "r.target_fps"), 120.0);
    EXPECT_FALSE(model.Apply(registry, "r.target_fps", Label("0"))) << "a value is not a label";
}

TEST(OptionsModelTest, AToggleReadsOffAndOn)
{
    ConsoleRegistry registry;
    RegisterSetting(registry, "mute", false);
    const OptionsModel model = ModelOfOne(Toggle("Mute", "mute"));
    const UiRow row = model.Present(registry).Rows.at(0);
    EXPECT_EQ(row.Control, UiRowControls::Toggle);
    EXPECT_EQ(row.Choices, (std::vector<std::string>{ "Off", "On" }));
    EXPECT_EQ(row.Value, "Off");

    EXPECT_TRUE(model.Apply(registry, "mute", Label("On")));
    EXPECT_TRUE(Setting<bool>(registry, "mute"));
    EXPECT_EQ(model.Present(registry).Rows.at(0).Value, "On");
}

TEST(OptionsModelTest, AControlReportingWhatItWasGivenWritesNothing)
{
    // The document engine raises a change for every control as it is filled in, including the
    // hidden ones, whose values are of another control's kind.
    ConsoleRegistry registry;
    RegisterSetting(registry, "volume", 0.9999999999999999); // Off the slider's step, as an old file can hold.
    RegisterSetting(registry, "r.target_fps", 165.0);        // No choice stands for it.
    RegisterSetting(registry, "mute", false);
    const OptionsModel model =
        ModelOf({ { "all", "All", { { .Label = "Volume", .CVar = "volume" }, FrameCap(), Toggle("Mute", "mute") } } });
    const std::uint64_t before = registry.ArchiveRevision();

    const std::vector<UiRow> rows = model.Present(registry).Rows;
    for (const UiRow& row : rows)
    {
        EXPECT_FALSE(model.Apply(registry, row.Key, UiValue(row.Value))) << row.Label;
        if (row.Control == UiRowControls::Range)
            EXPECT_FALSE(model.Apply(registry, row.Key, UiValue(row.Number))) << row.Label;
        else
            EXPECT_FALSE(model.Apply(registry, row.Key, UiValue(0.0))) << row.Label;
    }
    EXPECT_EQ(registry.ArchiveRevision(), before);
}

TEST(OptionsModelTest, AValueWithNoLabelIsListedAsItselfUntilAnotherIsPicked)
{
    ConsoleRegistry registry;
    RegisterSetting(registry, "r.target_fps", 165.0);
    const OptionsModel model = ModelOfOne(FrameCap());
    EXPECT_EQ(model.Present(registry).Rows.at(0).Value, "165");
    EXPECT_EQ(model.Present(registry).Rows.at(0).Choices.back(), "165");

    EXPECT_TRUE(model.Apply(registry, "r.target_fps", Label("60")));
    EXPECT_EQ(model.Present(registry).Rows.at(0).Choices.back(), "120");
}

TEST(OptionsModelTest, ARowItsSettingDoesNotSuitIsShownAndCannotBeChanged)
{
    ConsoleRegistry registry;
    RegisterSetting(registry, "text", std::string("on"));
    RegisterSetting(registry, "flag", false);
    RegisterSetting(registry, "still", 0.5);
    const OptionsModel model =
        ModelOf({ { "all", "All", { Toggle("Toggle over text", "text"),
                                      { .Label = "Slider over a flag", .CVar = "flag" },
                                      { .Label = "Slider of no steps", .CVar = "still", .Step = 0.0 } } } });

    const std::vector<UiRow> rows = model.Present(registry).Rows;
    ASSERT_EQ(rows.size(), 3u);
    for (const UiRow& row : rows)
    {
        EXPECT_FALSE(row.Editable) << row.Label;
        EXPECT_EQ(row.Control, UiRowControls::Text) << row.Label;
    }
    EXPECT_FALSE(model.Apply(registry, "text", Label("Off")));
    EXPECT_FALSE(model.Apply(registry, "flag", UiValue(1.0)));
    EXPECT_FALSE(model.Apply(registry, "still", UiValue(1.0)));
}

TEST(OptionsModelTest, ASettingNoRowOffersCannotBeWritten)
{
    ConsoleRegistry registry;
    RegisterSetting(registry, "secret", 0.0);
    const OptionsModel model = ModelOfOne({ .Label = "Gone", .CVar = "gone" });
    EXPECT_FALSE(model.Apply(registry, "secret", UiValue(1.0)));
    EXPECT_FALSE(model.Apply(registry, "gone", UiValue(1.0)));
    EXPECT_DOUBLE_EQ(Setting<double>(registry, "secret"), 0.0);
}

TEST(OptionsCatalogTest, RowsAPlayerCouldNotUseAreRefused)
{
    const auto refused = [](OptionRow row) { return !OptionRow::Finish(row).empty(); };
    EXPECT_FALSE(refused({ .Label = "Volume", .CVar = "volume" }));
    EXPECT_FALSE(refused(FrameCap()));
    EXPECT_TRUE(refused({ .CVar = "volume" }));
    EXPECT_TRUE(refused({ .Label = "Volume" }));
    EXPECT_TRUE(refused({ .Label = "Volume", .CVar = "volume", .Min = 1.0, .Max = 1.0 }));
    EXPECT_TRUE(refused({ .Label = "Volume", .CVar = "volume", .Step = 0.0 }));
    EXPECT_TRUE(refused({ .Label = "Volume", .CVar = "volume", .Step = 3.0 })) << "one step past its right end";
    EXPECT_TRUE(refused({ .Label = "Mode", .CVar = "mode", .Control = OptionControl::Choice }));
    EXPECT_TRUE(refused({ .Label = "Mode", .CVar = "mode", .Control = OptionControl::Choice,
                          .Choices = { { "Same", "a" }, { "Same", "b" } } }));
}

TEST(OptionsCatalogTest, SectionsAreNamedOnceAndASettingIsOfferedOnce)
{
    const auto refused = [](std::vector<OptionSection> sections) {
        OptionsCatalog catalog{ std::move(sections) };
        return !OptionsCatalog::Finish(catalog).empty();
    };
    EXPECT_FALSE(refused({ { "a", "A", { Toggle("X", "x") } }, { "b", "B", { Toggle("Y", "y") } } }));
    EXPECT_TRUE(refused({ { "", "A" } }));
    EXPECT_TRUE(refused({ { "a", "" } }));
    EXPECT_TRUE(refused({ { "a", "A" }, { "a", "B" } }));
    EXPECT_TRUE(refused({ { "a", "A", { Toggle("X", "x") } }, { "b", "B", { Toggle("Again", "x") } } }));
}
