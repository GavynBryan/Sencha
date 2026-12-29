// A gameplay tag nothing declares is said beside what names it, with the button that declares it, and a scene keeps it.

#include "../support/LooseContent.h"
#include "ProjectTagsFixture.h"
#include "WorkspaceFixture.h"

#include "authoring/ComponentPropertySource.h"
#include "data/DataDocumentSet.h"
#include "data/DataDocumentSheet.h"
#include "data/DataDocumentStore.h"
#include "documents/DocumentSourceSet.h"
#include "workspace/UnchosenEntityTags.h"
#include "workspace/UndeclaredEntityTags.h"

#include <assets/runtime/RuntimeAssets.h>
#include <core/json/JsonParser.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagDeclarations.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <navigation/NavTraversal.h>
#include <perception/ObservationSharing.h>
#include <spatial/sight/SightComponents.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace
{
constexpr std::string_view kTags = "asset://data/first.sdata";
constexpr std::string_view kWish = "asset://data/wish.sdata";
using Strings = std::vector<std::string>;

// A project of loose data files, as the session holds one.
class TaggedProject
{
protected:
    TaggedProject()
    {
        RegisterDocumentSerializers();
        DataSchema wishes;
        wishes.TypeName = "test.wish";
        wishes.Root = MakeDataField(DataFieldKind::Record, "", "Wish");
        wishes.Root.Children.push_back(MakeOptionalDataField(DataFieldKind::GameplayTag, "wants", "Wants"));
        DataFieldSchema arguments = MakeOptionalDataField(DataFieldKind::Record, "arguments", "Arguments");
        arguments.OpenMembers = true;
        wishes.Root.Children.push_back(std::move(arguments));
        EXPECT_TRUE(Assets.DataSchemas.Register(std::move(wishes)));
        EXPECT_TRUE(Assets.DataTypes.Register(
            { .Name = "test.wish",
              .Compile = [](const JsonValue&) { return DataAssetCompileResult{ std::make_shared<int>(0), {}, {} }; } }));
    }
    ~TaggedProject()
    {
        Journal.DiscardAll();
        std::error_code ec;
        std::filesystem::remove_all(Root, ec);
    }

    void Write(const std::string& name, std::string_view text) const
    {
        std::filesystem::create_directories(Root / "data");
        std::ofstream(Root / "data" / name, std::ios::trunc) << text;
    }
    void WriteTags(const std::string& name = "first.sdata") const
    {
        Write(name, R"({ "type": "gameplay.tag_declarations", "version": 1, "data": { "tags": [ "test.known" ] } })");
    }
    std::string Read(const std::string& name) const
    {
        std::ifstream in(Root / "data" / name);
        return std::string(std::istreambuf_iterator<char>(in), {});
    }
    void Scan()
    {
        (void)ScanAssetsDirectory(Root.generic_string(), Assets.Registry, Assets.Assets.Kinds());
        Project.Vocabulary.Forget();
    }
    std::string Declare(const std::string& tag, std::string_view file = kTags)
    {
        return Tags.Declare(std::span(&tag, 1), file);
    }

    std::filesystem::path Root =
        std::filesystem::temp_directory_path() / ("sencha_tag_declarations_" + std::to_string(std::random_device{}()));
    LoggingProvider ProjectLogging;
    RuntimeAssets Assets{ ProjectLogging, EditorSceneSerializers() };
    DocumentSourceSet Journal;
    DataDocumentStore Data{ Assets, Journal };
    ProjectTags Project{ Assets, ProjectLogging, Journal, Data, Root };
    TagDeclarations& Tags = Project.Declarations;
};

class TagDeclarationsTest : protected TaggedProject, public ::testing::Test
{
};

class UndeclaredDataTagsTest : public TagDeclarationsTest
{
protected:
    void SetUp() override
    {
        WriteTags();
        Write("wish.sdata", R"({ "type": "test.wish", "version": 1, "data": { "wants": "test.unknown", "arguments": {
            "group": { "tag": "test.group" }, "again": [ { "tag": "test.unknown" }, { "tag": "test.known" } ],
            "of": { "none": [ "test.shunned" ], "match": "exact" }, "note": "test.not_a_tag" } } })");
        Scan();
        Set = std::make_unique<DataDocumentSet>(Data, DataDocumentSetConfig{ .ContentRoot = Root, .Subtypes = {} });
        Sheet = std::make_unique<DataDocumentSheet>(*Set, Prompts, DataSubtypeAuthoringSetup{}, &Project.Steps);
        ASSERT_TRUE(Sheet->Open(kWish));
    }
    void TearDown() override
    {
        Journal.DiscardAll();
        Sheet.reset();
        Set.reset();
    }

    IPropertySource* Section()
    {
        for (const PropertySection& section : Sheet->Sections())
            if (section.Heading == UndeclaredTagRows::kHeading)
                return section.Source;
        return nullptr;
    }
    Strings Named()
    {
        Strings names;
        if (IPropertySource* section = Section())
            for (const PropertyNode& row : section->Nodes())
                names.push_back(row.Key);
        return names;
    }

    PromptQueue Prompts;
    std::unique_ptr<DataDocumentSet> Set;
    std::unique_ptr<DataDocumentSheet> Sheet;
};

class UndeclaredEntityTagsTest : protected TaggedProject, public WorkspaceTest
{
protected:
    void SetUp() override
    {
        WriteTags();
        Write("wish.sdata", R"({ "type": "test.wish", "version": 1, "data": {} })");
        Scan();
        WorkspaceTest::SetUp();
        Workspace.World.SetContentRoots({ Root });
        Workspace.World.SetAssetEnvironment(Assets);
        Carrier = Scene().CreateEntity(Vec3d::Zero());
        SelectEntity(Carrier);
        for (const ComponentTypeId type : { ResolveComponentTypeId<GameplayTagContainer>(), ResolveComponentTypeId<SightSensor>() })
            ASSERT_EQ(Rows.Act("components", "add", EditorSceneSerializers().FindByType(type)->JsonKey()),
                      PropertyEditResult::Applied);
    }

    PropertyEditResult TypeTag(std::string_view tag)
    {
        return Rows.Act(Rows.AdapterKeyOf(ResolveComponentTypeId<GameplayTagContainer>(), "tags"), "grant", tag);
    }
    // As a scene that already names it reads it.
    void LookFor(std::string_view tag)
    {
        ::World& entities = Scene().GetRegistry().Components;
        entities.TryGet<SightSensor>(Carrier)->LooksFor = entities.GetResource<GameplayTagRegistry>().ResolveRead(tag);
        Workspace.ActiveDocument().MarkDirty();
    }
    Strings Named()
    {
        Strings names;
        for (const PropertyNode& row : Undeclared.Rows().Nodes())
            names.push_back(row.Key);
        return names;
    }

    ComponentPropertySource Rows{ Workspace.World, Workspace.Selection, Commands, Workspace.Affordances->Registry() };
    std::string Refusal;
    UndeclaredEntityTags Undeclared{ Workspace, Rows, Tags, [this](std::string refusal) { Refusal = std::move(refusal); } };
    EntityId Carrier;
};
} // namespace

TEST(AddTagDeclarations, AddsOnlyWhatIsNotListed)
{
    const Strings both{ "Anim.Idle", "Anim.Walk" };
    JsonValue root = *JsonParse(R"({ "type": "gameplay.tag_declarations", "version": 1, "data": { "tags": [ "Anim.Idle" ] } })");
    EXPECT_TRUE(AddTagDeclarations(root, both));
    EXPECT_FALSE(AddTagDeclarations(root, both));
    const JsonValue::Array& tags = root.Find("data")->Find("tags")->AsArray();
    ASSERT_EQ(tags.size(), 2u);
    EXPECT_EQ(tags[1].AsString(), "Anim.Walk");

    JsonValue empty = *JsonParse(R"({ "type": "gameplay.tag_declarations", "version": 1, "data": {} })");
    EXPECT_TRUE(AddTagDeclarations(empty, both));
    EXPECT_EQ(empty.Find("data")->Find("tags")->AsArray().size(), 2u);
}

TEST_F(TagDeclarationsTest, DeclaringIsAnUnsavedEditOfTheTagFile)
{
    WriteTags();
    Scan();
    ASSERT_EQ(Tags.Files(), Strings{ std::string(kTags) });
    EXPECT_TRUE(Tags.IsDeclared("test.known"));
    EXPECT_FALSE(Tags.IsDeclared("test.new"));
    const std::string onDisk = Read("first.sdata");
    const std::uint64_t revision = Tags.Revision();

    ASSERT_EQ(Declare("test.new"), "");
    EXPECT_TRUE(Tags.IsDeclared("test.new"));
    EXPECT_TRUE(Tags.IsDeclared("test.known"));
    EXPECT_NE(Tags.Revision(), revision);
    EXPECT_EQ(Read("first.sdata"), onDisk);
    Journal.Undo();
    EXPECT_FALSE(Tags.IsDeclared("test.new"));
    EXPECT_FALSE(Journal.CanUndo());

    Journal.Redo();
    ASSERT_TRUE(Tags.IsDeclared("test.new"));
    (void)Journal.SaveAll();
    EXPECT_NE(Read("first.sdata").find("test.new"), std::string::npos);
    EXPECT_TRUE(Tags.IsDeclared("test.new"));
}

TEST_F(TagDeclarationsTest, UndoLeavesWhatElseATagFileSaidWhenItWasClosed)
{
    WriteTags();
    Scan();
    ASSERT_EQ(Declare("test.new"), "");
    std::string error;
    DataDocument* file = Data.Open(kTags, error);
    ASSERT_NE(file, nullptr) << error;
    Data.Hold(*file);
    JsonValue root = file->CopyRoot();
    ASSERT_TRUE(AddTagDeclarations(root, Strings{ "test.other" }));
    file->BeginEdit();
    file->PreviewRoot(std::move(root));
    Data.CommitEdit(*file);
    (void)Journal.SaveAll();

    ASSERT_TRUE(Data.Release(*file, DirtyDisposition::Refuse, error)) << error;

    Journal.Undo();
    EXPECT_TRUE(Tags.IsDeclared("test.other"));
    EXPECT_NE(Read("first.sdata").find("test.other"), std::string::npos);
}

TEST_F(TagDeclarationsTest, AnEditThrownAwayTakesItsNamesWithIt)
{
    WriteTags();
    Scan();
    ASSERT_EQ(Declare("test.new"), "");
    Journal.DiscardAll();
    EXPECT_FALSE(Tags.IsDeclared("test.new"));
    EXPECT_TRUE(Tags.IsDeclared("test.known"));
}

TEST_F(TagDeclarationsTest, AProjectWithoutATagFileIsGivenOne)
{
    constexpr std::string_view made = "asset://data/tags.sdata";
    ASSERT_EQ(Tags.Files(), Strings{ std::string(made) });
    ASSERT_EQ(Declare("test.new", made), "");
    EXPECT_TRUE(Tags.IsDeclared("test.new"));
    EXPECT_EQ(Tags.Files(), Strings{ std::string(made) });
    Journal.Undo();
    EXPECT_FALSE(Tags.IsDeclared("test.new"));
    EXPECT_FALSE(std::filesystem::exists(Root / "data/tags.sdata"));
    Journal.Redo();
    EXPECT_TRUE(Tags.IsDeclared("test.new"));
}

TEST_F(TagDeclarationsTest, ATagFileInTheTrashIsNotOffered)
{
    WriteTags();
    WriteTags("second.sdata");
    Scan();
    ASSERT_EQ(Tags.Files().size(), 2u);
    ASSERT_EQ(Project.Steps.Trash(kTags), "");
    EXPECT_EQ(Tags.Files(), Strings{ "asset://data/second.sdata" });
}

TEST_F(TagDeclarationsTest, ASavedTagFileNothingShowsCanBeTrashed)
{
    WriteTags();
    Scan();
    ASSERT_EQ(Declare("test.new"), "");
    EXPECT_NE(Project.Steps.Trash(kTags), "") << "its new tag is not saved yet";
    (void)Journal.SaveAll();
    EXPECT_EQ(Project.Steps.Trash(kTags), "");
    EXPECT_FALSE(Tags.IsDeclared("test.known"));
    Journal.Undo();
    EXPECT_TRUE(Tags.IsDeclared("test.new"));
}

TEST_F(TagDeclarationsTest, AFileMadeForOneTagAndGivenAnotherIsUndoneToNothing)
{
    constexpr std::string_view made = "asset://data/tags.sdata";
    ASSERT_EQ(Declare("test.new", made), "");
    ASSERT_EQ(Declare("test.other", made), "");
    Journal.Undo();
    EXPECT_FALSE(Tags.IsDeclared("test.other"));
    EXPECT_TRUE(Tags.IsDeclared("test.new"));
    Journal.Undo();
    EXPECT_FALSE(Tags.IsDeclared("test.new"));
    EXPECT_FALSE(std::filesystem::exists(Root / "data/tags.sdata"));
    Journal.Redo();
    Journal.Redo();
    EXPECT_TRUE(Tags.IsDeclared("test.new"));
    EXPECT_TRUE(Tags.IsDeclared("test.other"));
}

TEST_F(TagDeclarationsTest, ANameThatIsNoTagAndAFileThatListsNoneAreRefused)
{
    WriteTags();
    Write("wish.sdata", R"({ "type": "test.wish", "version": 1, "data": {} })");
    Scan();
    EXPECT_NE(Declare("test..new"), "");
    EXPECT_NE(Declare("test.new", kWish), "");
    EXPECT_FALSE(Journal.CanUndo());
}

TEST_F(TagDeclarationsTest, WhatTheEngineRegistersIsDeclared)
{
    EXPECT_TRUE(Tags.IsDeclared(kNavWorldLinkTraversal));
}

TEST_F(UndeclaredDataTagsTest, ASheetSaysEachOnceAndDeclaresItThere)
{
    EXPECT_EQ(Named(), (Strings{ "test.unknown", "test.group", "test.shunned" }));
    ASSERT_NE(Section(), nullptr);
    const PropertyVerb declare = Section()->Nodes().front().Descriptor.Verbs.front();
    EXPECT_EQ(declare.Choices, Strings{ "first.sdata" });

    ASSERT_EQ(Section()->Act("test.unknown", declare.Id, declare.ChoiceKeys.front()), PropertyEditResult::Applied);
    EXPECT_EQ(Named(), (Strings{ "test.group", "test.shunned" }));
    Journal.Undo();
    EXPECT_EQ(Named().size(), 3u);
    for (const char* tag : { "test.unknown", "test.group", "test.shunned" })
        ASSERT_EQ(Section()->Act(tag, declare.Id, kTags), PropertyEditResult::Applied) << tag;
    EXPECT_EQ(Section(), nullptr) << "nothing is left to say";
}

TEST_F(UndeclaredDataTagsTest, EachUseIsAProblemAtItsOwnPlace)
{
    Strings places;
    for (const Problem& problem : Sheet->Problems())
        places.push_back(problem.Location);
    EXPECT_EQ(places, (Strings{ "$.data.wants", "$.data.arguments.group.tag", "$.data.arguments.again[0].tag",
                                "$.data.arguments.of.none[0]" }));
}

TEST_F(UndeclaredEntityTagsTest, ATagTypedOnAnEntityIsKeptSaidAndDeclaredThere)
{
    ASSERT_EQ(TypeTag("test.known"), PropertyEditResult::Applied);
    EXPECT_TRUE(Named().empty());
    ASSERT_EQ(TypeTag("test.new"), PropertyEditResult::Applied);
    EXPECT_EQ(Named(), Strings{ "test.new" });
    ASSERT_EQ(Undeclared.Problems({}).size(), 1u);

    ASSERT_EQ(Undeclared.Rows().Act("test.new", "declare", kTags), PropertyEditResult::Applied) << Refusal;
    EXPECT_TRUE(Named().empty());
    EXPECT_TRUE(Undeclared.Problems({}).empty());
    EXPECT_NE(Undeclared.Rows().Act("test.other", "declare", kWish), PropertyEditResult::Applied);
    EXPECT_FALSE(Refusal.empty());
}

TEST_F(UndeclaredEntityTagsTest, AComponentsOwnTagFieldIsLookedAtToo)
{
    LookFor("test.prey");
    EXPECT_EQ(Named(), Strings{ "test.prey" });
}

TEST_F(UndeclaredEntityTagsTest, ASensingGroupIsSavedByNameAndReopensWithNoneChosen)
{
    const ComponentTypeId sharing = ResolveComponentTypeId<ObservationSharing>();
    ASSERT_EQ(Rows.Act("components", "add", EditorSceneSerializers().FindByType(sharing)->JsonKey()),
              PropertyEditResult::Applied);
    const std::string unchosen = Workspace.ActiveDocument().ToSceneText();
    EXPECT_TRUE(EditorDocument(ProjectLogging).LoadFromSceneText(unchosen)) << unchosen;

    ASSERT_EQ(Rows.Act(Rows.KeyOf(sharing, "group"), "name", "test.squad"), PropertyEditResult::Applied);
    EXPECT_EQ(Named(), Strings{ "test.squad" });
    const std::string chosen = Workspace.ActiveDocument().ToSceneText();
    EXPECT_NE(chosen.find(R"(group: "test.squad")"), std::string::npos) << chosen;
}

TEST_F(UndeclaredEntityTagsTest, ATagThatHasToBeChosenIsAProblemUntilItIs)
{
    UnchosenEntityTags unchosen;
    EditorDocument& scene = Workspace.ActiveDocument();
    EXPECT_TRUE(unchosen.Problems(scene, {}).empty()) << "what a sensor looks for may be left out";
    const ComponentTypeId sharing = ResolveComponentTypeId<ObservationSharing>();
    ASSERT_EQ(Rows.Act("components", "add", EditorSceneSerializers().FindByType(sharing)->JsonKey()),
              PropertyEditResult::Applied);
    const std::vector<Problem> problems = unchosen.Problems(scene, {});
    ASSERT_EQ(problems.size(), 1u);
    EXPECT_NE(problems[0].Message.find("Group"), std::string::npos) << problems[0].Message;

    SceneEnvelope envelope = scene.GetEnvelope();
    envelope.Abstract = true;
    scene.SetEnvelope(envelope);
    EXPECT_TRUE(unchosen.Problems(scene, {}).empty()) << "what is made from an abstract prefab chooses it";
    envelope.Abstract = false;
    scene.SetEnvelope(envelope);

    ASSERT_EQ(Rows.Act(Rows.KeyOf(sharing, "group"), "name", "test.squad"), PropertyEditResult::Applied);
    EXPECT_TRUE(unchosen.Problems(scene, {}).empty());
}

TEST_F(UndeclaredEntityTagsTest, WhatIsDeclaredElsewhereIsOfferedInAnOpenScene)
{
    GameplayTagRegistry& offered = Scene().GetRegistry().Components.GetResource<GameplayTagRegistry>();
    ASSERT_EQ(Declare("test.elsewhere"), "");
    EXPECT_FALSE(offered.FindTag("test.elsewhere").IsValid());
    Undeclared.Update();
    EXPECT_TRUE(offered.IsDeclared(offered.FindTag("test.elsewhere")));
}

TEST_F(UndeclaredEntityTagsTest, ASceneSavesTheUndeclaredTagsItWasLoadedWith)
{
    ASSERT_EQ(TypeTag("test.new"), PropertyEditResult::Applied);
    LookFor("test.prey");
    const std::string saved = Workspace.ActiveDocument().ToSceneText();

    EditorDocument loaded(ProjectLogging);
    loaded.SetAssetEnvironment(Assets);
    ASSERT_TRUE(loaded.LoadFromSceneText(saved));
    const std::string again = loaded.ToSceneText();
    EXPECT_NE(again.find("test.new"), std::string::npos) << again;
    EXPECT_NE(again.find("test.prey"), std::string::npos) << again;
}
