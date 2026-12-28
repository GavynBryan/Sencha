#include "ShippedUiContent.h"
#include "UiPackageDirectory.h"

#include <gtest/gtest.h>

#include <app/BackRouter.h>
#include <app/OptionsModel.h>
#include <app/OptionsScreen.h>
#include <app/PauseMenu.h>
#include <app/PauseState.h>
#include <core/console/ConsoleRegistry.h>
#include <input/InputActionRegistry.h>
#include <input/ShellInputActions.h>
#include <sencha/testing/UiPointerEvents.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// The options screen over real documents: the engine's own, which has tabs, and a test's, which
// is a list of sections that each open in its place. One model and one page serve both.

namespace
{
constexpr std::string_view kStockDocument = "asset://ui/options.rml";
constexpr std::string_view kListDocument = "asset://ui/list.sui";

constexpr std::string_view kListMarkup = R"RML(<rml>
<head><link type="text/rcss" href="list.rcss"/></head>
<body data-model="options">
    <div data-if="active_section == ''">
        <div class="tab" data-for="section : sections" data-event-click="active_section = section.key">{{section.label}}</div>
    </div>
    <div class="setting" data-for="row : rows" data-if="row.group == active_section">{{row.label}}</div>
</body>
</rml>)RML";
constexpr std::string_view kListStyle = R"(
body { display: block; width: 100%; height: 100%; }
div { display: block; }
.tab, .setting { height: 40px; pointer-events: auto; }
)";

class OptionsScreenHost
{
public:
    OptionsScreenHost()
    {
        Packages.Write("list", kListMarkup, kListStyle);
        Content = std::make_unique<ShippedUiContent>(std::vector<std::filesystem::path>{ Packages.PathString() });
        Surface = Ui().CreateSurface("shell", RenderExtent{ 1280, 720 });
        Menu = std::make_unique<PauseMenu>(Ui(), Surface, Pause, Router);

        RegisterSetting("volume", 0.5);
        RegisterSetting("sensitivity", 2.5); // Further along its slider than the volume's goes.
        RegisterSetting("mode", std::string("windowed"));
        RegisterSetting("flashing", false);
        Options.SetCatalog(
            { { { "audio", "Audio", { { .Label = "Volume", .CVar = "volume" } } },
                { "controls", "Controls",
                  { { .Label = "Sensitivity", .CVar = "sensitivity", .Min = 0.25, .Max = 3.0 } } },
                { "display", "Display",
                  { { .Label = "Mode", .CVar = "mode", .Control = OptionControl::Choice,
                      .Choices = { { "Windowed", "windowed" }, { "Fullscreen", "fullscreen" } } },
                    { .Label = "Reduced Flashing", .CVar = "flashing", .Control = OptionControl::Toggle } } } } });
    }

    void RegisterSetting(const char* name, const CVarValue& value)
    {
        EXPECT_TRUE(Registry.RegisterCVar({ .Name = name, .Owner = "test", .Type = TypeOf(value), .DefaultValue = value,
                                            .CurrentValue = value, .Flags = CVarFlags::Archive }));
    }

    template <typename T>
    T Setting(std::string_view name) const
    {
        return std::get<T>(Registry.FindCVar(name)->CurrentValue);
    }

    void Open(std::string_view document, std::string_view openAt = {})
    {
        Menu->Open();
        PauseMenu::Page page = MakeOptionsPage(
            { .Ui = Ui(), .Options = Options, .Registry = Registry, .SaveSettings = [this] { ++Saves; } },
            std::string(document), openAt);
        page.Publish = [this, fill = page.Publish](UiScreenHandle opened) {
            Screen = opened;
            fill(opened);
        };
        Menu->Push(std::move(page));
        Frame();
        Frame();
    }

    void Frame()
    {
        Menu->Update();
        Ui().Update();
    }

    void Press(ShellAction fired)
    {
        std::vector<InputActionValue> values(static_cast<std::size_t>(ShellAction::Count));
        values[static_cast<std::size_t>(fired)].Flags = InputActionFlags::Fired;
        Menu->Navigate(InputActionView{ values });
        Frame();
        Frame();
    }

    // The elements of a class or tag a player can see, in order.
    std::vector<UiElementInfo> Shown(const std::string& name)
    {
        std::vector<UiElementInfo> shown;
        std::optional<std::uint32_t> hiddenDepth;
        for (UiElementInfo& element : Ui().ElementTree(Screen))
        {
            if (hiddenDepth.has_value() && element.Depth > *hiddenDepth)
                continue; // Inside something hidden.
            hiddenDepth.reset();
            if (Ui().ComputedProperty(element.Ref, "display") == "none")
                hiddenDepth = element.Depth;
            else if (element.Tag == name || std::ranges::find(element.Classes, name) != element.Classes.end())
                shown.push_back(std::move(element));
        }
        return shown;
    }

    void PressTab(std::size_t index)
    {
        const std::vector<UiElementInfo> tabs = Shown("tab");
        ASSERT_LT(index, tabs.size());
        const UiElementBox& box = tabs[index].Boxes.Border;
        UiClickAt(Ui(), box.X + box.Width * 0.5f, box.Y + box.Height * 0.5f);
        Frame();
        Frame();
    }

    std::string ActiveSection() { return std::string(Ui().GetValue(Screen, UiPropertyIdAt(2)).AsString()); }

    UiService& Ui() { return Content->Service(); }

    UiPackageDirectory Packages;
    std::unique_ptr<ShippedUiContent> Content;
    UiSurfaceId Surface;
    ConsoleRegistry Registry;
    OptionsModel Options;
    int Saves = 0;
    PauseState Pause;
    BackRouter Router;
    std::unique_ptr<PauseMenu> Menu;
    UiScreenHandle Screen;
};
}

TEST(OptionsScreen, TheStockDocumentOpensOnTheFirstTabAndShowsOnlyItsSettings)
{
    OptionsScreenHost host;
    host.Open(kStockDocument);
    EXPECT_EQ(host.Shown("tab").size(), 3u);
    EXPECT_EQ(host.Shown("active").size(), 1u);
    EXPECT_EQ(host.Shown("setting").size(), 1u);
    ExpectEveryExpressionResolved(host.Ui());
}

TEST(OptionsScreen, OpeningItChangesNoSetting)
{
    OptionsScreenHost host;
    const std::uint64_t before = host.Registry.ArchiveRevision();
    host.Open(kStockDocument);
    EXPECT_EQ(host.Registry.ArchiveRevision(), before);
    EXPECT_DOUBLE_EQ(host.Setting<double>("sensitivity"), 2.5);
}

TEST(OptionsScreen, AChoiceAndAToggleAreDropDownsThatWriteWhatIsPicked)
{
    OptionsScreenHost host;
    host.Open(kStockDocument, "display");
    EXPECT_TRUE(host.Shown("slider").empty());
    ASSERT_EQ(host.Shown("select").size(), 2u);

    // To the tabs, to the first of them, then open it and take its second entry.
    for (const ShellAction press : { ShellAction::Down, ShellAction::Down, ShellAction::Accept, ShellAction::Down,
                                     ShellAction::Accept })
        host.Press(press);
    EXPECT_EQ(host.Setting<std::string>("mode"), "fullscreen");
    EXPECT_FALSE(host.Setting<bool>("flashing"));

    host.Press(ShellAction::Down);
    host.Press(ShellAction::Accept);
    host.Press(ShellAction::Down);
    host.Press(ShellAction::Accept);
    EXPECT_TRUE(host.Setting<bool>("flashing"));
}

TEST(OptionsScreen, ARowThatGoesWhileItIsOpenChangesNoOtherSetting)
{
    OptionsScreenHost host;
    host.RegisterSetting("wide", 45.0);
    host.Options.SetCatalog({});
    host.Options.RegisterRows("game", "first", { { .Label = "Wide", .CVar = "wide", .Max = 55.0, .Step = 1.0 } });
    host.Options.RegisterRows("engine", "last", { { .Label = "Volume", .CVar = "volume" } });
    host.Open(kStockDocument);

    host.Options.UnregisterOwner("game");
    host.Menu->MarkModelChanged();
    for (int frame = 0; frame < 4; ++frame)
        host.Frame();
    EXPECT_EQ(host.Shown("setting").size(), 1u);
    EXPECT_DOUBLE_EQ(host.Setting<double>("volume"), 0.5);
}

TEST(OptionsScreen, ATabShowsItsSectionAndChangingTabsChangesNoSetting)
{
    OptionsScreenHost host;
    host.Open(kStockDocument);
    const std::uint64_t before = host.Registry.ArchiveRevision();

    for (const std::size_t tab : { 1u, 0u, 1u })
    {
        host.PressTab(tab);
        EXPECT_EQ(host.ActiveSection(), tab == 0 ? "audio" : "controls");
        EXPECT_EQ(host.Shown("setting").size(), 1u);
    }
    EXPECT_EQ(host.Registry.ArchiveRevision(), before) << "a slider wrote as its tab was shown";
}

TEST(OptionsScreen, AControllerReachesTheTabsAndTheSettingsUnderThem)
{
    OptionsScreenHost host;
    host.Open(kStockDocument);
    host.Press(ShellAction::Down);
    host.Press(ShellAction::Right);
    host.Press(ShellAction::Accept);
    ASSERT_EQ(host.ActiveSection(), "controls");

    host.Press(ShellAction::Down);
    host.Press(ShellAction::Right);
    EXPECT_NEAR(host.Setting<double>("sensitivity"), 2.55, 1e-9) << "Down from a tab did not land on its first setting";
    EXPECT_DOUBLE_EQ(host.Setting<double>("volume"), 0.5);
}

TEST(OptionsScreen, AGameCanOpenItAtASection)
{
    OptionsScreenHost host;
    host.Open(kStockDocument, "controls");
    EXPECT_EQ(host.ActiveSection(), "controls");
    EXPECT_EQ(host.Shown("setting").size(), 1u);
}

TEST(OptionsScreen, AnotherDocumentCanMakeEachSectionAPage)
{
    OptionsScreenHost host;
    host.Open(kListDocument);
    EXPECT_EQ(host.Shown("tab").size(), 3u);
    EXPECT_TRUE(host.Shown("setting").empty()) << "a list opened on a section nobody picked";

    host.PressTab(1);
    EXPECT_TRUE(host.Shown("tab").empty());
    EXPECT_EQ(host.Shown("setting").size(), 1u);
    ExpectEveryExpressionResolved(host.Ui());
}

TEST(OptionsScreen, ASectionThatGoesWhileShownIsNoLongerTheActiveOne)
{
    OptionsScreenHost host;
    host.RegisterSetting("compass", 0.5);
    host.Options.RegisterRows("game", "hud", { { .Label = "Compass", .CVar = "compass" } });
    host.Open(kStockDocument, "hud");
    ASSERT_EQ(host.ActiveSection(), "hud");

    host.Options.UnregisterOwner("game");
    host.Menu->MarkModelChanged();
    host.Frame();
    EXPECT_EQ(host.ActiveSection(), "");
}

TEST(OptionsScreen, ItSavesOnceAsItCloses)
{
    OptionsScreenHost host;
    host.Open(kStockDocument);
    EXPECT_EQ(host.Saves, 0);
    host.Menu->Back();
    EXPECT_EQ(host.Saves, 1);
}
