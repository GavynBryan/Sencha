// The rigs in a recording of play, as the animation editor shows them.

#include "authoring/AnimationRecordingProperties.h"

#include "properties/PropertyTree.h"

#include <anim/AnimDecisionRecording.h>
#include <recording/PlayRecordingWriter.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <format>
#include <fstream>
#include <random>

namespace
{
class AnimationRecordingPropertiesTest : public ::testing::Test
{
protected:
    ~AnimationRecordingPropertiesTest() override
    {
        std::error_code ignored;
        std::filesystem::remove(File, ignored);
    }

    void Write(PlayRecordingWriter& writer) const { std::ofstream(File, std::ios::binary) << writer.Take(); }

    static std::uint32_t RigLane(PlayRecordingWriter& writer, const std::string& entity)
    {
        return writer.Lane(entity, [&] {
            return PlayLane{ .Kind = std::string(kAnimRigLane), .Entity = entity, .Asset = "asset://anim/hero.rig.sdata" };
        });
    }

    std::size_t RowCount() const { return FindProperty(Sheet.Nodes(), "rows")->Children.size(); }

    const std::filesystem::path File =
        std::filesystem::temp_directory_path() / std::format("sencha_rigs_{}.playrec", std::random_device{}());
    std::string Opened;
    AnimationRecordingProperties Sheet{ [this](const std::string& rig) { Opened = rig; } };
};
} // namespace

TEST_F(AnimationRecordingPropertiesTest, ShowsTheDecisionsOfOneRigAtATime)
{
    PlayRecordingWriter writer(1.0 / 60.0);
    const std::uint32_t graph = writer.Lane("g", [] { return PlayLane{ .Kind = "logic.graph", .Entity = "9:0", .Asset = {} }; });
    writer.Add({ .Tick = 1, .Lane = graph, .Did = "started" });
    for (std::uint64_t tick = 0; tick < 5; ++tick)
        writer.Add({ .Tick = tick, .Lane = RigLane(writer, "3:1"),
                     .Did = tick % 2 == 0 ? "request_added" : "behavior_entered",
                     .More = { { "layer", JsonValue(0.0) } } });
    writer.Add({ .Tick = 6, .Lane = RigLane(writer, "4:1"), .Did = "request_added" });
    writer.AddLost(kAnimRigLane, 7);
    Write(writer);

    EXPECT_EQ(Sheet.CommitEdit("file", File.string()), PropertyEditResult::Applied);
    EXPECT_EQ(Sheet.Act("file", "read", ""), PropertyEditResult::Applied);
    EXPECT_EQ(RowCount(), 5u);
    EXPECT_NE(FindProperty(Sheet.Nodes(), "lost"), nullptr);
    EXPECT_EQ(Sheet.CommitEdit("filter", "entered"), PropertyEditResult::Applied);
    EXPECT_EQ(RowCount(), 2u);
    EXPECT_EQ(Sheet.CommitEdit("filter", ""), PropertyEditResult::Applied);
    EXPECT_EQ(Sheet.CommitEdit("rig", "4:1, asset://anim/hero.rig.sdata"), PropertyEditResult::Applied);
    EXPECT_EQ(RowCount(), 1u);
    EXPECT_EQ(Sheet.Act("rig", "open", ""), PropertyEditResult::Applied);
    EXPECT_EQ(Opened, "asset://anim/hero.rig.sdata");
}

TEST_F(AnimationRecordingPropertiesTest, RigsOfTheSameNameAreToldApart)
{
    PlayRecordingWriter writer(1.0 / 60.0);
    for (const char* key : { "before it left", "after it came back" })
        writer.Add({ .Tick = 1,
                     .Lane = writer.Lane(key, [] {
                         return PlayLane{ .Kind = std::string(kAnimRigLane), .Entity = "Guard", .Asset = "asset://a" };
                     }),
                     .Did = "request_added" });
    writer.Add({ .Tick = 2, .Lane = 1, .Did = "request_added" });
    writer.CutShort("it was long");
    Write(writer);
    EXPECT_EQ(Sheet.CommitEdit("file", File.string()), PropertyEditResult::Applied);
    EXPECT_EQ(Sheet.Act("file", "read", ""), PropertyEditResult::Applied);
    EXPECT_EQ(RowCount(), 1u);
    EXPECT_NE(FindProperty(Sheet.Nodes(), "cut_short"), nullptr);
    EXPECT_EQ(Sheet.CommitEdit("rig", "Guard, asset://a (2)"), PropertyEditResult::Applied);
    EXPECT_EQ(RowCount(), 2u);
    EXPECT_EQ(FindProperty(Sheet.Nodes(), "rig")->Value, "Guard, asset://a (2)");
}

TEST_F(AnimationRecordingPropertiesTest, SaysWhyThereIsNothingToShow)
{
    EXPECT_EQ(Sheet.CommitEdit("file", (File / "missing").string()), PropertyEditResult::Applied);
    EXPECT_EQ(Sheet.Act("file", "read", ""), PropertyEditResult::Refused);
    EXPECT_NE(FindProperty(Sheet.Nodes(), "error"), nullptr);

    PlayRecordingWriter writer(1.0 / 60.0);
    Write(writer);
    EXPECT_EQ(Sheet.CommitEdit("file", File.string()), PropertyEditResult::Applied);
    EXPECT_EQ(Sheet.Act("file", "read", ""), PropertyEditResult::Refused) << "it holds no rig";
    EXPECT_NE(FindProperty(Sheet.Nodes(), "error"), nullptr);
    EXPECT_EQ(FindProperty(Sheet.Nodes(), "rows"), nullptr);
}
