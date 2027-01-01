#pragma once

// The plainly built man's rig open in an animation workspace, and a body being given to him: the pointer and keys as
// the stage hands them over, and his card.

#include "AnimationTestProject.h"
#include "../support/EditorDocumentsFixture.h"
#include "PlainBody.h"

#include "authoring/AnatomyAuthoring.h"
#include "authoring/AnatomyBodyProperties.h"
#include "authoring/AnatomyChanges.h"
#include "authoring/AnatomyFileProperties.h"
#include "authoring/AnatomyHandles.h"
#include "authoring/AnatomyHitProperties.h"
#include "authoring/AnatomyJointProperties.h"
#include "authoring/AnatomyPartProperties.h"
#include "authoring/AnatomyProblemProperties.h"
#include "authoring/AnatomyRoom.h"
#include "authoring/AnatomyShapeProperties.h"
#include "authoring/AnatomyStageTool.h"
#include "authoring/AnimationPreviewWorkspace.h"
#include "authoring/AnimationStageMarks.h"
#include "project/ProjectFileSteps.h"
#include "viewport/OrbitCamera.h"

#include <assets/data/DataDefinitionStaging.h>
#include <core/json/JsonFormat.h>
#include <core/json/JsonParser.h>
#include <math/Angle.h>
#include <render/extract/Camera.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <variant>

struct AnatomyStudio
{
    static constexpr const char* kSkeleton = "asset://man.sskel";
    static constexpr const char* kRig = "asset://animation/man/man.rig.sdata";
    static constexpr const char* kAnatomy = "asset://animation/man/man.anatomy.sdata";

    // What the lens's cards are made of.
    struct Cards
    {
        explicit Cards(AnatomyAuthoring& body)
            : Whole(body), Problems(body), File(body), Part(body), Shape(body), Joint(body), Hits(body)
        {
        }

        AnatomyBodyProperties Whole;
        AnatomyProblemProperties Problems;
        AnatomyFileProperties File;
        AnatomyPartProperties Part;
        AnatomyShapeProperties Shape;
        AnatomyJointProperties Joint;
        AnatomyHitProperties Hits;
    };

    explicit AnatomyStudio(std::string_view name)
        : Project(name)
        , Documents(*Project.Assets)
        , Files({ Project.Root }, Documents.Sources, { .IsAsset = [](const ProjectFile&) { return true; } })
    {
        Register(AssetType::Skeleton, kSkeleton);
        (void)Project.Assets->Skeletons.Register(kSkeleton, PlainBody::Skeleton());
        Project.Leases.push_back(Project.Assets->Assets.TryAcquireLease(kSkeleton, AssetType::Skeleton));
        AddClip("asset://kneel.sanim", PlainBody::Bending("shin_l", Vec3d::Right(), ToRadians(60.0f)));
        Project.MountEngineAssets();

        Workspace = std::make_unique<AnimationPreviewWorkspace>(*Project.Assets, Documents.Sources, Documents.Store,
                                                                std::function<void(World&)>{}, Project.Root);
        std::string error;
        EXPECT_TRUE(Workspace->CreateRig({ .Name = "man", .Clips = { "asset://kneel.sanim" },
                                           .Preset = AnimationRigPreset::Prop, .UpperBodyJoint = {} }, error))
            << error;
        EXPECT_TRUE(Workspace->Audition.SelectSkeleton(kSkeleton));
        Workspace->Viewport.Source = AnimationViewportSource::Audition;
        Workspace->ExtractViewport();
        Begin();
        Camera.Frame({ 0.0f, 0.9f, 0.0f }, 1.0f);
        Router.AddHandler([this](const InputEvent& event, PointerCapture& capture) {
            return Tool->OnInput(event, capture);
        });
        Show();
    }

    ~AnatomyStudio() { Documents.Sources.DiscardAll(); }

    // The body worked on, begun afresh: nothing picked, and the character read again.
    void Begin()
    {
        Tool.reset();
        On.reset();
        Body = std::make_unique<AnatomyAuthoring>(*Workspace, [](const std::string& skeleton, const std::string&) {
            return skeleton == kSkeleton ? SkeletonMesh{ .Path = {}, .Flesh = FleshOf(PlainBody::Mesh(kSkeleton)) }
                                         : SkeletonMesh{};
        }, &Files);
        On = std::make_unique<Cards>(*Body);
        Tool = std::make_unique<AnatomyStageTool>(*Body);
    }

    void Register(AssetType type, const char* path)
    {
        EXPECT_TRUE(Project.Assets->Registry.RegisterOrUpdate(
            AssetRecord{ .Type = type, .SourceKind = AssetSourceKind::Procedural, .Path = path }));
    }

    void AddClip(const char* path, AnimationClipData clip)
    {
        Register(AssetType::AnimationClip, path);
        clip.SkeletonPath = kSkeleton;
        (void)Project.Assets->AnimationClips.Register(path, std::move(clip),
                                                      Project.Assets->Skeletons.AcquireOwned(kSkeleton));
        Project.Leases.push_back(Project.Assets->Assets.TryAcquireLease(path, AssetType::AnimationClip));
    }

    [[nodiscard]] PixelProjection View() const
    {
        return { Camera.BuildRenderData(1.0f), Rect2d(0.0f, 0.0f, 1000.0f, 1000.0f) };
    }

    // One frame of the stage.
    AnimationStageMarks Show()
    {
        AnimationStageMarks marks;
        Tool->Show(View(), marks);
        return marks;
    }

    const AnatomyData& Parts()
    {
        Body->Subject.Refresh();
        return Body->Reading().Body;
    }

    const AnatomyPart& Part(std::string_view name)
    {
        const std::optional<std::size_t> part = PartNamed(Parts(), name);
        EXPECT_TRUE(part) << name;
        return Parts().Parts[part.value_or(0)];
    }

    std::string HeldBy(std::string_view name)
    {
        const std::int16_t held = Part(name).HangsFrom;
        return held == kHangsFromNothing ? "" : Parts().Parts[static_cast<std::size_t>(held)].Name;
    }

    void Pick(std::string_view name) { Body->Pick(PartNamed(Parts(), name)); }

    void KeepAll()
    {
        Body->Subject.Refresh();
        EXPECT_EQ(On->Whole.Act("ghosts", "keep", {}), PropertyEditResult::Applied) << Body->Editing.Error();
        Show();
    }

    // Everything the anatomy says; empty while there is none.
    std::string Written()
    {
        Body->Subject.Refresh();
        const DataDocument* document = Body->Subject.Document();
        return document != nullptr ? JsonFormat(document->Root()) : std::string{};
    }

    // The anatomy's data as somebody editing its file would leave it.
    void WriteByHand(const std::function<void(JsonValue& data)>& change)
    {
        Body->Subject.Refresh();
        DataDocument& document = *Body->Subject.Document();
        JsonValue root = document.CopyRoot();
        change(*root.Find("data"));
        Workspace->Documents.ApplyEdit(document, std::move(root), DataEdit::Step);
        Show();
    }
    JsonValue& WrittenPart(JsonValue& data, std::string_view name)
    {
        JsonValue::Array& parts = data.Find("parts")->AsArray();
        const auto found = std::ranges::find_if(parts, [&](JsonValue& part) { return part.TextOr("name") == name; });
        EXPECT_NE(found, parts.end()) << name;
        return *found;
    }

    // What the game's own loader has against the anatomy as its file would say it; empty where it loads.
    std::string LoaderRefuses()
    {
        const std::optional<JsonValue> root = JsonParse(Written());
        if (!root)
            return "nothing is written";
        const AssetCatalog noAssets;
        const DataDefinitionStaging staged = StageDataDefinition(
            *root, { .Types = Project.Assets->DataTypes, .Schemas = &Project.Assets->DataSchemas, .Catalog = noAssets,
                     .Read = [](std::string_view) -> DataSourceRead { return { nullptr, "does not exist" }; },
                     .Asset = kAnatomy });
        return staged.Ok() ? std::string{} : staged.Errors.front().Path + " " + staged.Errors.front().Message;
    }

    static const PropertyNode* NodeOf(const std::vector<PropertyNode>& nodes, std::string_view key)
    {
        for (const PropertyNode& node : nodes)
            if (node.Key == key)
                return &node;
            else if (const PropertyNode* found = NodeOf(node.Children, key))
                return found;
        return nullptr;
    }
    static std::string TextOf(const IPropertySource& card, std::string_view key)
    {
        const std::vector<PropertyNode> nodes = card.Nodes();
        const PropertyNode* node = NodeOf(nodes, key);
        return node != nullptr ? node->Value : std::string{};
    }
    // Of the one thing that can be done about a row; empty where there is none, or no such row.
    static std::string VerbOf(const IPropertySource& card, std::string_view key)
    {
        const std::vector<PropertyNode> nodes = card.Nodes();
        const PropertyNode* node = NodeOf(nodes, key);
        return node != nullptr && node->Descriptor.Verbs.size() == 1 ? node->Descriptor.Verbs.front().Label
                                                                     : std::string{};
    }
    // Every row of the list of problems: whose it is, and what it says.
    std::vector<std::pair<std::string, std::string>> Listed()
    {
        Body->Subject.Refresh();
        std::vector<std::pair<std::string, std::string>> listed;
        for (const PropertyNode& node : On->Problems.Nodes())
            listed.emplace_back(node.Descriptor.Label, node.Value);
        return listed;
    }
    PropertyEditResult Set(IPropertySource& card, std::string_view key, std::string_view value)
    {
        if (!card.BeginEdit(key))
            return PropertyEditResult::Gone;
        const PropertyEditResult result = card.CommitEdit(key, value);
        Show();
        return result;
    }

    // What is said on the stage with the pointer resting there.
    std::vector<std::string> SaidAt(Vec2d at)
    {
        Router.Route(PointerMoveEvent{ .Position = at, .Delta = {}, .Modifiers = {} });
        Show();
        std::vector<std::string> said;
        for (const PictureLabel& label : Show().Labels)
            said.push_back(label.Text);
        return said;
    }
    bool IsSaidAt(Vec2d at, std::string_view text)
    {
        const std::vector<std::string> said = SaidAt(at);
        return std::ranges::find(said, text) != said.end();
    }

    [[nodiscard]] Vec2d PixelOf(const Vec3d& world) const { return View().WorldToPixel(world)->Pixel; }

    Vec2d MiddleOf(std::string_view name)
    {
        const AnatomyPart& part = Part(name);
        return PixelOf(Body->Posed()->BoneFrame(PlainBody::IndexOf(part.Bone)).TransformPoint(part.Shapes.front().Shape.Center));
    }

    // Where a knob of the picked part is, or would be were its value this much more.
    std::optional<Vec2d> Knob(std::string_view key, float more = 0.0f)
    {
        for (ValueHandle handle : HandlesOfPart(*Body->Posed(), Body->Reading(), *Body->PickedPart(), Body->PickedShape(), View(), {}))
            if (handle.Key == key)
            {
                std::visit([more](auto& shape) { shape.Value += more; }, handle.Shape);
                if (const std::optional<Vec3d> at = HandleKnobPoint(handle.Shape, View()))
                    return PixelOf(*at);
            }
        ADD_FAILURE() << "no knob " << key;
        return std::nullopt;
    }

    void Press(Vec2d at)
    {
        Router.Route(PointerMoveEvent{ .Position = at, .Delta = {}, .Modifiers = {} });
        Router.Route(PointerDownEvent{ .Position = at, .Button = MouseButton::Left, .Modifiers = {} });
    }
    void MoveTo(Vec2d at)
    {
        Router.Route(PointerMoveEvent{ .Position = at, .Delta = {}, .Modifiers = {} });
        Show();
    }
    void LetGo(Vec2d at) { Router.Route(PointerUpEvent{ .Position = at, .Button = MouseButton::Left, .Modifiers = {} }); }
    void Drag(Vec2d from, Vec2d to)
    {
        Press(from);
        MoveTo(to);
        LetGo(to);
        Show();
    }

    void Undo()
    {
        Documents.Sources.Undo();
        Show();
    }

    AnimationTestProject Project;
    EditorDocuments Documents;
    ProjectFileSteps Files;
    std::unique_ptr<AnimationPreviewWorkspace> Workspace;
    std::unique_ptr<AnatomyAuthoring> Body;
    std::unique_ptr<Cards> On;
    std::unique_ptr<AnatomyStageTool> Tool;
    InputRouter Router;
    OrbitCamera Camera;
};
