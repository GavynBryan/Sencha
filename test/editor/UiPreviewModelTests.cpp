#include <gtest/gtest.h>

#include "ShippedUiContent.h"
#include "authoring/UiPreviewModel.h"
#include "authoring/UiPreviewSession.h"
#include "presenters/RowControls.h"
#include "resources/EditorResources.h"

#include <app/OptionsScreen.h>
#include <app/PauseMenuModel.h>
#include <core/json/JsonParser.h>
#include <core/json/JsonStringify.h>
#include <ui/UiService.h>

#include <filesystem>
#include <random>
#include <string>

//=============================================================================
// The sidecar: what a document is previewed against, and the contract that it
// is also what the document's real host declares. A shipped document whose
// sidecar and host disagree is a document the previewer lies about.
//=============================================================================

namespace
{
UiPreviewModel Sample()
{
    UiPreviewModel m;
    m.ModelName = "sample";
    m.Modal = true;
    m.Properties = {
        UiModelProperty{ "title", UiValue(std::string("Hello")), false },
        UiModelProperty{ "count", UiValue(std::int64_t{ 3 }), false },
        UiModelProperty{ "ratio", UiValue(0.25), true },
        UiModelProperty{ "open", UiValue(true), false },
    };
    m.Arrays = { { "entries", { "a", "b" } } };
    UiRow range{ "Volume", "0.5", "", true };
    range.Control = RowControls::Range;
    range.Number = 0.5;
    range.Min = 0.0;
    range.Max = 1.0;
    range.Step = 0.1;
    UiRow choice{ "Mode", "Windowed", "", true };
    choice.Control = RowControls::Choice;
    choice.Choices = { "Windowed", "Fullscreen" };
    choice.Key = "window.mode";
    choice.Group = "display";
    UiRow text{ "Name", "crate", "asset", false };
    m.Rows = { { "rows", { range, choice, text } } };
    m.Actions = { "activate", "close" };
    return m;
}

std::string Canonical(const UiPreviewModel& m) { return JsonStringify(m.ToJson(), true); }
} // namespace

TEST(UiPreviewModel, RoundTripsThroughJsonWithEveryValueKind)
{
    const UiPreviewModel original = Sample();
    std::string error;
    const std::optional<UiPreviewModel> back = UiPreviewModel::Parse(original.ToJson(), &error);
    ASSERT_TRUE(back.has_value()) << error;
    EXPECT_EQ(Canonical(*back), Canonical(original));

    // Kinds survive: 3 is an int, 0.25 a float, "Hello" a string, true a bool.
    EXPECT_EQ(back->Properties[1].Initial.Kind(), UiValueKind::Int);
    EXPECT_EQ(back->Properties[2].Initial.Kind(), UiValueKind::Float);
    EXPECT_TRUE(back->Properties[2].Editable);
    EXPECT_EQ(back->Rows[0].Items[0].Control, RowControls::Range);
    EXPECT_DOUBLE_EQ(back->Rows[0].Items[0].Step, 0.1);
    EXPECT_EQ(back->Rows[0].Items[1].Choices.size(), 2u);
    EXPECT_EQ(back->Rows[0].Items[2].Control, RowControls::Text);
}

TEST(UiPreviewModel, SavesBesideTheDocumentAndLoadsBack)
{
    std::random_device rd;
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / ("sencha_preview_model_" + std::to_string(rd()));
    std::filesystem::create_directories(dir);
    const std::filesystem::path document = dir / "pause.rml";
    const std::filesystem::path sidecar = UiPreviewModel::SidecarFor(document);
    EXPECT_EQ(sidecar.filename().string(), "pause.preview.json");

    std::string error;
    ASSERT_TRUE(Sample().Save(sidecar, &error)) << error;
    const std::optional<UiPreviewModel> loaded = UiPreviewModel::Load(sidecar, &error);
    ASSERT_TRUE(loaded.has_value()) << error;
    EXPECT_EQ(Canonical(*loaded), Canonical(Sample()));

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

TEST(UiPreviewModel, RefusesWhatItCannotRepresentAndSaysWhy)
{
    std::string error;
    EXPECT_FALSE(UiPreviewModel::Parse(*JsonParse(R"({"properties":[{"kind":"string","value":"x"}]})"), &error));
    EXPECT_NE(error.find("name"), std::string::npos);
    EXPECT_FALSE(UiPreviewModel::Parse(*JsonParse(R"({"properties":[{"name":"a","kind":"int","value":"x"}]})"), &error));
    EXPECT_NE(error.find("kind"), std::string::npos);
    EXPECT_FALSE(UiPreviewModel::Parse(*JsonParse(R"({"rows":[{"name":"r","items":[{"control":""}]}]})"), &error));
    EXPECT_NE(error.find("control"), std::string::npos);
}

TEST(UiPreviewModel, ARowsControlIsWhateverNameItsDocumentUses)
{
    std::string error;
    const std::optional<UiPreviewModel> model =
        UiPreviewModel::Parse(*JsonParse(R"({"rows":[{"name":"r","items":[{"control":"dial"}]}]})"), &error);
    ASSERT_TRUE(model.has_value()) << error;
    ASSERT_FALSE(model->Rows.empty());
    ASSERT_FALSE(model->Rows.front().Items.empty());
    EXPECT_EQ(model->Rows.front().Items.front().Control, "dial") << "a game's own control is passed through as named";
}

TEST(UiPreviewModel, TheShellsSidecarsDeclareWhatTheShellDeclares)
{
    const auto expectSame = [](const char* sidecarPath, const UiScreenDesc& host) {
        SCOPED_TRACE(sidecarPath);
        std::string error;
        const std::optional<UiPreviewModel> sidecar =
            UiPreviewModel::Load(std::filesystem::path(SENCHA_REPO_ROOT) / sidecarPath, &error);
        ASSERT_TRUE(sidecar.has_value()) << error;

        const UiScreenDesc previewed = sidecar->Describe(host.PackagePath);
        EXPECT_EQ(previewed.ModelName, host.ModelName);
        EXPECT_EQ(previewed.Modal, host.Modal);
        EXPECT_EQ(previewed.RowLists, host.RowLists);
        EXPECT_EQ(previewed.Arrays, host.Arrays);
        EXPECT_EQ(previewed.Actions, host.Actions);
        ASSERT_EQ(previewed.Properties.size(), host.Properties.size());
        for (std::size_t i = 0; i < host.Properties.size(); ++i)
        {
            EXPECT_EQ(previewed.Properties[i].Path, host.Properties[i].Path);
            EXPECT_EQ(previewed.Properties[i].Editable, host.Properties[i].Editable);
        }
    };
    expectSame("engine/assets/ui/options.preview.json", DescribeOptionsScreen("asset://ui/options.rml"));
    expectSame("engine/assets/ui/pause.preview.json", PauseMenuModel{}.Describe());
}

TEST(UiPreviewModel, EveryShippedDocumentOpensAgainstItsSidecarWithNothingMissing)
{
    // Every shipped document with a sidecar, zero misses: the previewer shows each one
    // the way its host would, and the sidecar is a complete declaration.
    ShippedUiContent content({ EditorUiDirectory().string() });
    ASSERT_TRUE(content.Service().IsReady());

    struct Shipped { const char* Source; const char* Package; };
    const Shipped shipped[] = {
        { "/engine/assets/ui/pause.rml", "asset://ui/pause.rml" },
        { "/engine/assets/ui/options.rml", "asset://ui/options.rml" },
    };
    const Shipped editorShipped[] = {
        { "/cook_profiles.rml", "asset://cook_profiles.rml" },
    };

    UiPreviewSession session(content.Service());
    const auto check = [&](const std::filesystem::path& source, const char* package) {
        std::string error;
        const std::optional<UiPreviewModel> model =
            UiPreviewModel::Load(UiPreviewModel::SidecarFor(source), &error);
        ASSERT_TRUE(model.has_value()) << source << ": " << error;
        ASSERT_TRUE(session.Open(package, *model)) << package << " did not open";
        content.Service().Update();
        content.Service().Update();
        session.Poll();
        for (const UiDiagnostic& d : session.Diagnostics())
        {
            EXPECT_NE(d.Kind, UiDiagnosticKind::BindingMissing)
                << package << " reads '" << d.Variable.value_or("?") << "', which its sidecar lacks";
            EXPECT_NE(d.Kind, UiDiagnosticKind::MemberMissing)
                << package << " reads member '" << d.Variable.value_or("?") << "', which its rows lack";
            EXPECT_NE(d.Kind, UiDiagnosticKind::EventCallbackMissing)
                << package << " raises '" << d.Variable.value_or("?") << "', which its sidecar lacks";
            EXPECT_NE(d.Kind, UiDiagnosticKind::ModelRefused) << d.Message;
        }
        session.ClearDiagnostics();
    };
    for (const Shipped& s : shipped)
        check(std::filesystem::path(SENCHA_REPO_ROOT) / (std::string(".") + s.Source), s.Package);
    for (const Shipped& s : editorShipped)
        check(EditorUiDirectory() / (std::string(".") + s.Source), s.Package);
}
