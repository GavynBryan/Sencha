// A cue presented by what it happened on: which row of `by_surface` runs, and how the surface is found
// when the occurrence does not say it.

#include <gtest/gtest.h>

#include <abilities/CuePresentationData.h>
#include <abilities/CuePresentationLibrary.h>
#include <abilities/CuePresenter.h>
#include <authored/VerbDispatcher.h>
#include <authored/WorldVocabulary.h>
#include <core/json/JsonParser.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <physics/PhysicsWorld.h>
#include <world/GravityFrame.h>

#include <format>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace
{
struct Heard
{
    std::vector<std::string> Sounds;
    std::vector<std::optional<GravityFrame>> GravityFrames;

    VerbAdmission Invoke(const VerbInvocation& invocation)
    {
        std::string_view name;
        EXPECT_TRUE(invocation.Arguments->TryGetString(0, name));
        Sounds.emplace_back(name);
        GravityFrames.push_back(invocation.GravityFrame != nullptr ? std::optional(*invocation.GravityFrame) : std::nullopt);
        return VerbAdmission::Accepted;
    }
};

std::string Say(std::string_view name)
{
    return std::format(R"([ {{ "verb": "test.say", "arguments": {{ "name": {{ "const": "{}" }} }} }} ])", name);
}

std::string Cue(std::string_view members)
{
    return std::format(R"({{ "cues": [ {{ "key": "hit", "cue": "cue.hit", {} }} ] }})", members);
}

class CueBySurface : public ::testing::Test
{
protected:
    CueBySurface()
    {
        InstallAuthoredVocabulary(Entities);
        GameplayTagRegistry& tags = Entities.AddResource<GameplayTagRegistry>();
        Hit = *tags.RegisterTag("cue.hit");
        Metal = *tags.RegisterTag("Surface.Metal");
        Grate = *tags.RegisterTag("Surface.Metal.Grate");
        Wood = *tags.RegisterTag("Surface.Wood");
        VerbRegistrationScope scope(*FindVerbRegistry(Entities), "test");
        VerbDefinition say;
        say.Name = "test.say";
        say.Scope = AuthoredScope::Cosmetic;
        say.Prediction = AuthoredPrediction::Presentation;
        say.Arguments.Children = { MakeDataField(DataFieldKind::String, "name", "Name") };
        EXPECT_TRUE(scope.Declare(std::move(say)));
        EXPECT_TRUE(scope.Commit());
        Verbs = std::make_unique<VerbDispatcher>(*FindVerbRegistry(Entities));
        Bound = Verbs->Bind(Verbs->Registry().Find("test.say"), Voice);
    }

    std::vector<std::string> Declare(const std::string& json, std::string_view path = "asset://hit.sdata")
    {
        CuePresentationDeclaration declaration;
        std::vector<AssetRef> dependencies;
        std::vector<std::string> errors;
        if (CompileCuePresentation(*JsonParse(json), declaration, dependencies, errors))
            Library.Declare(path, declaration, Entities, errors);
        return errors;
    }

    std::vector<std::string> Play(const CueOccurrence& occurrence, const PhysicsWorld* physics = nullptr)
    {
        Voice.Sounds.clear();
        CuePresenter(Entities, Library, *Verbs, 0, physics).Once(Hit, occurrence);
        return Voice.Sounds;
    }

    World Entities;
    CuePresentationLibrary Library;
    std::unique_ptr<VerbDispatcher> Verbs;
    Heard Voice;
    VerbBindingToken Bound;
    GameplayTagId Hit, Metal, Grate, Wood;
};

using Sounds = std::vector<std::string>;
} // namespace

TEST_F(CueBySurface, TheFirstRowThatAnswersRunsBesidesOnce)
{
    ASSERT_TRUE(Declare(Cue(std::format(R"("once": {}, "by_surface": [ {{ "surface": "Surface.Metal.Grate", "once": {} }},
        {{ "surface": "Surface.Metal", "once": {} }}, {{ "once": {} }} ])",
                                        Say("always"), Say("grate"), Say("metal"), Say("other"))))
                    .empty());
    EXPECT_EQ(Play({ .SurfaceKind = Grate }), (Sounds{ "always", "grate" }));
    EXPECT_EQ(Play({ .SurfaceKind = Metal }), (Sounds{ "always", "metal" }));
    EXPECT_EQ(Play({ .SurfaceKind = Wood }), (Sounds{ "always", "other" }));
    EXPECT_EQ(Play({}), (Sounds{ "always", "other" }));
}

TEST_F(CueBySurface, EveryVerbIsToldWhichWayThingsFellWhereItHappened)
{
    ASSERT_TRUE(Declare(Cue(std::format(R"("once": {}, "by_surface": [ {{ "once": {} }} ])", Say("always"), Say("other"))))
                    .empty());
    const GravityFrame wall{ *CanonicalGravityFrame(Quatf::FromPitchYawRollDegrees(Vec3d(0.0f, 0.0f, 90.0f))) };
    const GravityFrame ceiling{ *CanonicalGravityFrame(Quatf::FromPitchYawRollDegrees(Vec3d(180.0f, 0.0f, 0.0f))) };
    Entities.RegisterComponent<GravityFrame>();
    Verbs->SetAuthority(&Entities);
    const EntityId onTheCeiling = Entities.CreateEntity();
    Entities.AddComponent<GravityFrame>(onTheCeiling, ceiling);
    (void)Play({ .Actor = onTheCeiling, .GravityFrame = &wall });
    (void)Play({ .Actor = onTheCeiling });
    ASSERT_EQ(Voice.GravityFrames.size(), 4u);
    for (std::size_t verb = 0; verb < Voice.GravityFrames.size(); ++verb)
    {
        ASSERT_TRUE(Voice.GravityFrames[verb].has_value());
        EXPECT_TRUE(SameFrameBytes(*Voice.GravityFrames[verb], verb < 2 ? wall : ceiling))
            << verb << ": as the occurrence says, and then as its actor falls";
    }
}

TEST_F(CueBySurface, ARowAnswersToTheKindsUnderItsOwn)
{
    ASSERT_TRUE(Declare(Cue(std::format(R"("by_surface": [ {{ "surface": "Surface.Metal", "once": {} }} ])", Say("metal")))).empty());
    EXPECT_EQ(Play({ .SurfaceKind = Grate }), Sounds{ "metal" });
    EXPECT_EQ(Play({ .SurfaceKind = Wood }), Sounds{}) << "no row answers, and none is for any other surface";
}

TEST_F(CueBySurface, EachAssetPresentingTheCueChoosesItsOwnRow)
{
    ASSERT_TRUE(Declare(Cue(std::format(R"("by_surface": [ {{ "surface": "Surface.Metal", "once": {} }} ])", Say("clang"))), "asset://a.sdata").empty());
    ASSERT_TRUE(Declare(Cue(std::format(R"("by_surface": [ {{ "once": {} }} ])", Say("dust"))), "asset://b.sdata").empty());
    EXPECT_EQ(Play({ .SurfaceKind = Metal }), (Sounds{ "clang", "dust" }));
    Library.Undeclare("asset://a.sdata");
    EXPECT_EQ(Play({ .SurfaceKind = Metal }), Sounds{ "dust" });
}

TEST_F(CueBySurface, ASurfaceNotSaidIsFoundWhereTheCueHappened)
{
    ASSERT_TRUE(Declare(Cue(std::format(R"("by_surface": [ {{ "surface": "Surface.Metal", "once": {} }},
        {{ "surface": "Surface.Wood", "once": {} }}, {{ "once": {} }} ])",
                                        Say("metal"), Say("wood"), Say("other"))))
                    .empty());
    PhysicsWorld physics;
    for (const auto& [x, kind] : { std::pair{ 0.0f, Metal }, std::pair{ 10.0f, Wood }, std::pair{ 20.0f, GameplayTagId{} } })
    {
        BodyDesc block;
        block.Shape = CollisionShape::MakeBox(Vec3d(1.0f, 1.0f, 1.0f));
        block.Position = Vec3d(x, 0.0f, 0.0f);
        block.Motion = BodyMotion::Static;
        block.Layer = CollisionLayer::Static;
        block.SurfaceKind = kind;
        (void)physics.AddBody(block);
    }
    const auto at = [](float x, float y, Vec3d normal = Vec3d::Up()) {
        return CueOccurrence{ .Point = Vec3d(x, y, 0.0f), .Normal = normal };
    };
    EXPECT_EQ(Play(at(0.0f, 1.0f), &physics), Sounds{ "metal" });
    EXPECT_EQ(Play(at(10.0f, 1.03f), &physics), Sounds{ "wood" }) << "a point the wire rounded";
    EXPECT_EQ(Play(at(10.0f, 0.97f), &physics), Sounds{ "wood" }) << "a point the wire rounded";
    BodyDesc water;
    water.Shape = CollisionShape::MakeBox(Vec3d(3.0f, 3.0f, 3.0f));
    water.Motion = BodyMotion::Static;
    water.Layer = CollisionLayer::Trigger;
    water.IsTrigger = true;
    (void)physics.AddBody(water);
    EXPECT_EQ(Play(at(0.0f, 1.0f), &physics), Sounds{ "metal" }) << "a trigger around it is not what was struck";
    EXPECT_EQ(Play(at(20.0f, 1.0f), &physics), Sounds{ "other" }) << "it is made of nothing in particular";
    EXPECT_EQ(Play(at(0.0f, 2.0f), &physics), Sounds{ "other" }) << "what was struck has gone";
    EXPECT_EQ(Play(at(0.0f, 1.0f, Vec3d::Zero()), &physics), Sounds{ "other" }) << "it happened on no surface";
    EXPECT_EQ(Play(at(0.0f, 1.0f)), Sounds{ "other" }) << "nothing to look with";

    CueOccurrence said = at(0.0f, 1.0f);
    said.SurfaceKind = Wood;
    EXPECT_EQ(Play(said, &physics), Sounds{ "wood" }) << "an occurrence that says its surface is believed";
}

TEST_F(CueBySurface, MalformedRowsAreRefused)
{
    for (const char* rows : { R"("by_surface": {})", R"("by_surface": [ 3 ])", R"("by_surface": [ { "surface": 3 } ])",
                              R"("by_surface": [ { "once": 3 } ])", R"("by_surface": [ { "once": [ {} ] } ])",
                              R"("by_surface": [ { "once": [] }, { "surface": "Surface.Metal", "once": [] } ])",
                              R"("by_surface": [ { "surface": "Surface.Metal", "once": [] }, { "surface": "Surface.Metal.Grate", "once": [] } ])" })
        EXPECT_EQ(Declare(Cue(rows)).size(), 1u) << rows;
}

TEST_F(CueBySurface, ARowForATagNobodyDeclaredIsReportedAndLeftOut)
{
    const std::vector<std::string> errors =
        Declare(Cue(std::format(R"("by_surface": [ {{ "surface": "Surface.Metl", "once": {} }}, {{ "once": {} }} ])", Say("metal"), Say("other"))));
    ASSERT_EQ(errors.size(), 1u);
    EXPECT_NE(errors[0].find("Surface.Metl"), std::string::npos) << errors[0];
    EXPECT_EQ(Play({ .SurfaceKind = Metal }), Sounds{ "other" });
}
