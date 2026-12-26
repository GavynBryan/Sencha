// What the animation console reports: a rig's content risk, and which entities' decisions are kept for a recording.

#include "AnimRigFixture.h"

#include <anim/AnimDecisionLog.h>
#include <anim/AnimRigRisk.h>
#include <anim/AnimDecisionRecording.h>
#include <core/console/ConsoleService.h>
#include <recording/PlayRecordingReader.h>
#include <recording/PlayRecordingWriter.h>

#include <algorithm>
#include <format>

namespace
{
    struct TraceFixture
    {
        AnimRigFixture Fx;
        DataAssetHandle Rig;

        TraceFixture()
        {
            AnimCharacterRig::RegisterTags(Fx);
            Rig = AnimCharacterRig::Load(Fx);
        }

        static std::string Id(EntityId entity) { return std::format("{}:{}", entity.Index, entity.Generation); }
    };

    bool HasRule(const AnimRigRisk& risk, std::string_view rule)
    {
        return std::ranges::any_of(risk.Findings, [&](const AnimRigRiskFinding& f) { return f.Rule == rule; });
    }

    std::string Joined(const ConsoleResult& result)
    {
        std::string text;
        for (const ConsoleOutputEntry& entry : result.Output)
            text += entry.Text + "\n";
        return text;
    }
}

TEST(AnimRigRisk, TheCharacterRigCountsItsRulesAndRaisesNothing)
{
    TraceFixture fixture;
    const AnimRigRisk risk = MeasureAnimRigRisk(fixture.Fx.Bound(fixture.Rig), &fixture.Fx.Tags());
    EXPECT_EQ(risk.SelectorRules, 6u);
    EXPECT_EQ(risk.DeepestSelector, 6u);
    EXPECT_EQ(risk.BlendOverrides, 0u);
    EXPECT_EQ(risk.LongFlows, 0u);
    EXPECT_TRUE(risk.Findings.empty()) << risk.Findings.front().Message;
}

// An intent the schema declares but no rule reads and no request-keyed layer
// plays: a request for it would be accepted and do nothing.
TEST(AnimRigRisk, AnIntentNothingPlaysIsReported)
{
    TraceFixture fixture;
    fixture.Fx.Reload("asset://anim/character.requests.sdata", kAnimRequestSchemaType, R"({ "intents": [
        { "intent": "anim.intent.reload", "params": [ { "name": "rate", "kind": "float" } ] },
        { "intent": "anim.intent.door_open", "params": [] } ] })");
    const AnimRigRisk risk = MeasureAnimRigRisk(fixture.Fx.Bound(fixture.Rig), &fixture.Fx.Tags());
    ASSERT_TRUE(HasRule(risk, "anim.risk.unclaimed_intent"));
    EXPECT_NE(risk.Findings.front().Message.find("anim.intent.door_open"), std::string::npos);
}

TEST(AnimRigRisk, ABehaviorAFactAndARequestBothSelectIsReported)
{
    TraceFixture fixture;
    fixture.Fx.Reload("asset://anim/character.selector.sdata", kAnimSelectorType, R"({ "rules": [
        { "name": "idle", "priority": 0, "enter": [], "behavior": "Anim.Locomotion.Idle" },
        { "name": "reload", "priority": 50, "enter": [ { "request": "anim.intent.reload" } ],
          "behavior": "Anim.Action.Reload" },
        { "name": "crouch_reload", "priority": 40, "enter": [ { "fact": "Crouched" } ],
          "behavior": "Anim.Action.Reload" } ] })");
    const AnimRigRisk risk = MeasureAnimRigRisk(fixture.Fx.Bound(fixture.Rig), &fixture.Fx.Tags());
    EXPECT_TRUE(HasRule(risk, "anim.risk.fact_and_request"));
}

namespace
{
    PlayRecordingReader Recorded(PlayRecordingWriter& writer)
    {
        PlayRecordingReader reader;
        reader.Read(writer.Take());
        return reader;
    }

    std::string TextOf(const PlayRecord& record, std::string_view member)
    {
        return std::string(JsonValue(record.More).TextOr(member));
    }

    bool HasOne(const PlayRecordingReader& recording, std::string_view member, std::string_view text)
    {
        return std::ranges::any_of(recording.Records(),
                                   [&](const PlayRecord& record) { return TextOf(record, member) == text; });
    }
}

TEST(AnimDecisionRecording, AnEntityWithoutALogIsNotInIt)
{
    TraceFixture fixture;
    const EntityId bare = fixture.Fx.Entities.CreateEntity();
    fixture.Fx.Entities.AddComponent(bare, AnimRig{ fixture.Rig });
    PlayRecordingWriter writer(1.0 / 60.0);
    WriteAnimDecisions(fixture.Fx.Entities, writer);
    EXPECT_TRUE(Recorded(writer).Lanes().empty());
}

// Names, not ids: the tags and content a decision names mean nothing on another machine as numbers.
TEST(AnimDecisionRecording, DecisionsCarryResolvedNames)
{
    TraceFixture fixture;
    const EntityId walker = fixture.Fx.Character(fixture.Rig, { .Speed = 1.0f });
    fixture.Fx.Tick(3);
    PlayRecordingWriter writer(1.0 / 60.0);
    WriteAnimDecisions(fixture.Fx.Entities, writer);
    const PlayRecordingReader recording = Recorded(writer);
    ASSERT_EQ(recording.Lanes().size(), 1u);
    EXPECT_EQ(recording.Lanes()[0].Kind, kAnimRigLane);
    EXPECT_EQ(recording.Lanes()[0].Entity, TraceFixture::Id(walker));
    EXPECT_EQ(recording.Lanes()[0].Asset, "asset://anim/character.rig.sdata");
    EXPECT_EQ(recording.Records().size(), fixture.Fx.Log(walker).Size());

    const auto entered = std::ranges::find_if(recording.Records(), [](const PlayRecord& record) {
        return TextOf(record, "behavior") == "Anim.Locomotion.Walk";
    });
    ASSERT_NE(entered, recording.Records().end());
    EXPECT_EQ(TextOf(*entered, "layer_name"), "anim.layer.base");
    EXPECT_TRUE(HasOne(recording, "content", "asset://anim/walk.sanim"));
}

namespace
{
AnimDecisionRecord RequestAddedAt(AnimTick tick)
{
    AnimDecisionRecord record;
    record.Tick = tick;
    record.Cause = AnimDecisionCause::RequestAdded;
    return record;
}
} // namespace

TEST(AnimDecisionRecording, WhatTheRingDroppedIsCountedAndTheRestIsWrittenOnce)
{
    TraceFixture fixture;
    const EntityId walker = fixture.Fx.Character(fixture.Rig, { .Speed = 1.0f });
    AnimDecisionLog& log = *fixture.Fx.Entities.TryGet<AnimDecisionLog>(walker);
    const std::uint64_t before = log.Written;
    for (std::uint64_t tick = before; tick < kAnimDecisionLogCapacity + 6; ++tick)
        log.Append(RequestAddedAt(tick));
    PlayRecordingWriter writer(1.0 / 60.0);
    WriteAnimDecisions(fixture.Fx.Entities, writer);
    const PlayRecordingReader recording = Recorded(writer);
    EXPECT_EQ(recording.Records().size(), kAnimDecisionLogCapacity);
    EXPECT_EQ(recording.Lost(), 6u);

    WriteAnimDecisions(fixture.Fx.Entities, writer);
    EXPECT_TRUE(writer.Take().empty());
    log.Append(RequestAddedAt(200));
    WriteAnimDecisions(fixture.Fx.Entities, writer);
    EXPECT_NE(writer.Take().find("\"tick\":200"), std::string::npos);

    // Told to follow it anew.
    fixture.Fx.Entities.RemoveComponent<AnimDecisionLog>(walker);
    fixture.Fx.Entities.AddComponent(walker, AnimDecisionLog{});
    fixture.Fx.Entities.TryGet<AnimDecisionLog>(walker)->Append(RequestAddedAt(300));
    WriteAnimDecisions(fixture.Fx.Entities, writer);
    const std::string anew = writer.Take();
    EXPECT_NE(anew.find("\"tick\":300"), std::string::npos);
    EXPECT_EQ(anew.find("lost"), std::string::npos) << anew;
}

TEST(AnimConsole, TraceStartsFollowingAnEntity)
{
    TraceFixture fixture;
    ConsoleService console;
    RegisterAnimationConsole(console.Registry(), fixture.Fx.Entities);
    const EntityId walker = fixture.Fx.Entities.CreateEntity();
    fixture.Fx.Entities.AddComponent(walker, AnimRig{ fixture.Rig });
    fixture.Fx.Entities.AddComponent(walker, AnimFacts{});
    fixture.Fx.Entities.AddComponent(walker, AnimTestMotion{ .Speed = 1.0f });
    const std::string id = TraceFixture::Id(walker);
    fixture.Fx.Tick();

    ConsoleResult listed = console.ExecuteLine("anim.trace");
    ASSERT_TRUE(listed.Succeeded()) << Joined(listed);
    EXPECT_NE(Joined(listed).find(id + " asset://anim/character.rig.sdata\n"), std::string::npos) << Joined(listed);

    ASSERT_TRUE(console.ExecuteLine("anim.trace " + id).Succeeded());
    EXPECT_NE(Joined(console.ExecuteLine("anim.trace")).find("(recording)"), std::string::npos);
    fixture.Fx.Motion(walker).Speed = 3.0f;
    fixture.Fx.Tick(3);
    PlayRecordingWriter writer(1.0 / 60.0);
    WriteAnimDecisions(fixture.Fx.Entities, writer);
    EXPECT_FALSE(Recorded(writer).Records().empty());
}

TEST(AnimConsole, AnEntityThatIsNotAnimatedIsRefused)
{
    TraceFixture fixture;
    ConsoleService console;
    RegisterAnimationConsole(console.Registry(), fixture.Fx.Entities);
    const EntityId plain = fixture.Fx.Entities.CreateEntity();
    EXPECT_EQ(console.ExecuteLine("anim.trace " + TraceFixture::Id(plain)).Status, ConsoleStatus::InvalidArguments);
    EXPECT_EQ(console.ExecuteLine("anim.trace 12").Status, ConsoleStatus::InvalidArguments);
    EXPECT_EQ(console.ExecuteLine("anim.trace 4000:0").Status, ConsoleStatus::InvalidArguments);
}

TEST(AnimConsole, RiskReportsEveryBoundRig)
{
    TraceFixture fixture;
    ConsoleService console;
    RegisterAnimationConsole(console.Registry(), fixture.Fx.Entities);
    (void)fixture.Fx.Bound(fixture.Rig);
    const ConsoleResult report = console.ExecuteLine("anim.risk");
    ASSERT_TRUE(report.Succeeded());
    EXPECT_NE(Joined(report).find("asset://anim/character.rig.sdata: 0 overrides, 6 rules (deepest 6), 0 long flows"),
              std::string::npos)
        << Joined(report);
}
