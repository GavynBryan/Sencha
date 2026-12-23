// Which way is down for an entity: docs/physics/rigid-bodies.md, "An entity's own gravity".

#include "../support/AngleBetween.h"
#include "GravityFrameChecks.h"

#include <app/GameContexts.h>
#include <core/config/EngineConfig.h>
#include <core/console/ConsoleRegistry.h>
#include <core/json/JsonParser.h>
#include <core/json/JsonStringify.h>
#include <core/logging/LoggingProvider.h>
#include <core/serialization/JsonArchive.h>
#include <debug/DebugLines.h>
#include <debug/GravityFrameLines.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <ecs/WorldComponentSchema.h>
#include <input/InputFrame.h>
#include <math/Angle.h>
#include <movement/LocomotionMode.h>
#include <movement/MovementRegistration.h>
#include <movement/components/CharacterMovement.h>
#include <runtime/RuntimeFrameLoop.h>
#include <world/ComponentRegistrar.h>
#include <world/GravityFrame.h>
#include <world/GravityQueries.h>
#include <world/RuntimeComponentSchema.h>
#include <world/scene/SmapFormat.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/serialization/EntityPatch.h>
#include <world/serialization/SceneSerializationContext.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace
{
Quatf PitchYawRoll(float pitch, float yaw, float roll)
{
    return Quatf::FromPitchYawRollDegrees(Vec3d(pitch, yaw, roll));
}

// One for each way up can lie along a world axis.
struct OntoAxis
{
    Quatf Rotation;
    Vec3d Up;
};
const std::vector<OntoAxis> kOntoAxes{
    { PitchYawRoll(0, 0, 0), Vec3d(0, 1, 0) },  { PitchYawRoll(180, 0, 0), Vec3d(0, -1, 0) }, { PitchYawRoll(90, 0, 0), Vec3d(0, 0, 1) },
    { PitchYawRoll(-90, 0, 0), Vec3d(0, 0, -1) }, { PitchYawRoll(0, 0, 90), Vec3d(-1, 0, 0) }, { PitchYawRoll(0, 0, -90), Vec3d(1, 0, 0) },
};

// Every engine component, its serializers and the World a level loads into.
struct GameWorld
{
    GameWorld()
        : Context(Logging)
    {
        ComponentRegistrar registrar(&Schema, &Serializers, nullptr);
        RegisterEngineComponents(registrar);
        Schema.Seal();
        Schema.Apply(Entities);
        RegisterMovement(Entities);
    }

    EntityId Character()
    {
        const EntityId entity = Entities.CreateEntity();
        Entities.AddComponent<CharacterMovement>(
            entity, CharacterMovement{ .Mode = Entities.GetResource<LocomotionModeRegistry>().FreeMode() });
        return entity;
    }

    [[nodiscard]] Quatf FrameOf(EntityId entity) const { return Entities.TryGet<GravityFrame>(entity)->Rotation; }

    LoggingProvider Logging;
    SceneSerializationContext Context;
    WorldComponentSchema Schema;
    ComponentSerializerRegistry Serializers;
    World Entities;
};

JsonValue Parsed(std::string_view text)
{
    std::optional<JsonValue> parsed = JsonParse(text);
    EXPECT_TRUE(parsed.has_value()) << text;
    return parsed.value_or(JsonValue());
}
}

TEST(CanonicalGravityFrame, ATiltNearAWorldAxisIsPutOnItAndKeepsItsTurn)
{
    for (const OntoAxis& axis : kOntoAxes)
        for (const float yaw : { 0.0f, 17.0f, 90.0f, 133.0f, -60.0f, 180.0f })
            for (const float off : { 0.0f, 0.01f, 0.2f })
            {
                SCOPED_TRACE(testing::Message() << axis.Up << " yaw " << yaw << " off " << off);
                const Quatf meant = axis.Rotation * PitchYawRoll(0.0f, yaw, 0.0f);
                const Quatf frame = StoredFrameOf(PitchYawRoll(off, 0.0f, 0.0f) * meant);
                EXPECT_EQ(UpOfFrame(frame), axis.Up);
                // Only the tilt goes: what is left differs from what was meant by no more than was put on.
                EXPECT_LE(ToDegrees(AngleBetween(frame, meant)), off + 1.0e-3f);
            }
}

TEST(CanonicalGravityFrame, ATiltAPersonCanSeeIsKept)
{
    for (const OntoAxis& axis : kOntoAxes)
    {
        const Quatf leaned = axis.Rotation * PitchYawRoll(0.5f, 20.0f, 0.0f);
        EXPECT_LT(ToDegrees(AngleBetween(StoredFrameOf(leaned), leaned)), 1.0e-3f);
        EXPECT_NE(UpOfFrame(StoredFrameOf(leaned)), axis.Up);
        EXPECT_NEAR(UpOfFrame(StoredFrameOf(leaned)).Magnitude(), 1.0f, 1.0e-6f);
    }
}

TEST(CanonicalGravityFrame, ATurnAHundredthOfADegreeOffAMultipleOf45IsKept)
{
    for (const OntoAxis& axis : kOntoAxes)
        for (int eighth = 0; eighth < 8; ++eighth)
            for (const float off : { -0.01f, 0.01f })
            {
                SCOPED_TRACE(testing::Message() << axis.Up << " eighth " << eighth << " off " << off);
                const Quatf multiple = axis.Rotation * PitchYawRoll(0.0f, 45.0f * static_cast<float>(eighth), 0.0f);
                const Quatf frame = StoredFrameOf(multiple * PitchYawRoll(0.0f, off, 0.0f));
                EXPECT_NEAR(ToDegrees(AngleBetween(frame, StoredFrameOf(multiple))), 0.01f, 1.0e-4f);
                EXPECT_EQ(UpOfFrame(frame), axis.Up);
            }
}

TEST(CanonicalGravityFrame, HalfTurnsAreEqualBytesWhicheverWayRoundAndHoweverSmallTheirRounding)
{
    const float half = ToRadians(180.0f);
    for (const Vec3d& axis : { Vec3d(1, 0, 0), Vec3d(0, 1, 0), Vec3d(0, 0, 1), Vec3d(1, 0, 1), Vec3d(1, 1, 0) })
    {
        SCOPED_TRACE(axis);
        const Quatf there = StoredFrameOf(Quatf::FromAxisAngle(axis, half));
        EXPECT_TRUE(BytesEqual(there, StoredFrameOf(Quatf::FromAxisAngle(axis, -half)))) << there;
        EXPECT_TRUE(BytesEqual(there, StoredFrameOf(Quatf::FromAxisAngle(axis, half + 1.0e-6f)))) << there;
        EXPECT_TRUE(BytesEqual(there, StoredFrameOf(Quatf::FromAxisAngle(axis, half - 1.0e-6f)))) << there;
    }
}

TEST(CanonicalGravityFrame, ARotationAndItsNegativeAreTheSameBytesAnyLengthIsReadAndACanonicalFrameStays)
{
    for (int pitch = -180; pitch <= 180; pitch += 15)
        for (int yaw = -180; yaw <= 180; yaw += 20)
            for (int roll = -180; roll <= 180; roll += 30)
            {
                const Quatf rotation = PitchYawRoll(static_cast<float>(pitch), static_cast<float>(yaw), static_cast<float>(roll));
                const Quatf frame = StoredFrameOf(rotation);
                ASSERT_TRUE(BytesEqual(frame, StoredFrameOf(-rotation))) << rotation;
                ASSERT_TRUE(BytesEqual(frame, StoredFrameOf(frame))) << rotation;
                ASSERT_LT(AngleBetween(frame, StoredFrameOf(rotation * 4.0f)), 1.0e-6f) << rotation;
                ASSERT_NEAR(frame.Length(), 1.0f, 1.0e-6f);
                ASSERT_GE(frame.W, 0.0f);
            }
}

TEST(CanonicalGravityFrame, RoundingNextToTheIdentityIsTheIdentityAndNeverItsNegative)
{
    for (const float y : { 1.8e-7f, -1.8e-7f })
        for (const float w : { 1.0f, -1.0f })
            EXPECT_TRUE(BytesEqual(StoredFrameOf(Quatf{ -0.0f, y, -0.0f, w }), Quatf::Identity()));
}

namespace
{
// `about` turned by `radians` about its own up, then tilted by `tiltDegrees`, in double until it is stored.
Quatf TurnedAndTilted(const Quatf& about, double radians, double tiltDegrees)
{
    const auto product = [](const Quatd& a, const Quatd& b) { return a * b; };
    const double tilt = tiltDegrees * std::numbers::pi / 180.0;
    const Quatd turn{ 0.0, std::sin(radians / 2.0), 0.0, std::cos(radians / 2.0) };
    const Quatd lean{ std::sin(tilt / 2.0), 0.0, 0.0, std::cos(tilt / 2.0) };
    const Quatd q = product(Quatd{ about.X, about.Y, about.Z, about.W }, product(turn, lean));
    return Quatf{ static_cast<float>(q.X), static_cast<float>(q.Y), static_cast<float>(q.Z), static_cast<float>(q.W) };
}
}

// The two tolerances a stored frame's bytes rest on, whatever a link's become.
TEST(CanonicalGravityFrame, ATiltJustUnderAQuarterOfADegreeIsTakenOffAndOneJustOverIsKept)
{
    for (const OntoAxis& axis : kOntoAxes)
        for (const double yaw : { 0.0, 0.4, 2.1 })
        {
            SCOPED_TRACE(testing::Message() << axis.Up << " yaw " << yaw);
            for (const double under : { 0.1, 0.25, 0.254 })
                EXPECT_EQ(UpOfFrame(StoredFrameOf(TurnedAndTilted(axis.Rotation, yaw, under))), axis.Up) << under;
            for (const double over : { 0.259, 0.27, 0.5 })
                EXPECT_NE(UpOfFrame(StoredFrameOf(TurnedAndTilted(axis.Rotation, yaw, over))), axis.Up) << over;
        }
}

TEST(CanonicalGravityFrame, ATurnJustUnderTenMicroradiansOffAMultipleOf45IsTakenOffAndOneJustOverIsKept)
{
    for (const OntoAxis& axis : kOntoAxes)
        for (int eighth = 0; eighth < 8; ++eighth)
        {
            SCOPED_TRACE(testing::Message() << axis.Up << " eighth " << eighth);
            const double multiple = eighth * std::numbers::pi / 4.0;
            const Quatf onIt = StoredFrameOf(TurnedAndTilted(axis.Rotation, multiple, 0.0));
            for (const double sign : { -1.0, 1.0 })
            {
                EXPECT_TRUE(BytesEqual(StoredFrameOf(TurnedAndTilted(axis.Rotation, multiple + sign * 0.9e-5, 0.0)), onIt));
                EXPECT_FALSE(BytesEqual(StoredFrameOf(TurnedAndTilted(axis.Rotation, multiple + sign * 1.1e-5, 0.0)), onIt));
            }
        }
}

TEST(CanonicalGravityFrame, AFrameStoredAgainIsTheSameBytesOnBothSidesOfBothEdges)
{
    constexpr int kSteps = 400;
    for (const OntoAxis& axis : kOntoAxes)
        for (int eighth = 0; eighth < 8; ++eighth)
            for (int step = 0; step <= kSteps; ++step)
            {
                const double across = static_cast<double>(step) / kSteps;
                const double turn = eighth * std::numbers::pi / 4.0 + (0.9 + 0.2 * across) * 1.0e-5;
                for (const double tilt : { 0.0, 0.2, 0.254 + 0.005 * across })
                {
                    const Quatf once = StoredFrameOf(TurnedAndTilted(axis.Rotation, turn, tilt));
                    ASSERT_TRUE(BytesEqual(StoredFrameOf(once), once))
                        << axis.Up << " eighth " << eighth << " turn " << turn << " tilt " << tilt << ": " << once;
                }
            }
}

// What a hostile authority can put there: the decoder refuses only what is not finite.
TEST(EntityGravity, AnyFiniteFrameAnswersAnUpOfLengthOne)
{
    for (const float size : { 1.0e-45f, 1.0e-30f, 1.0f, 1.0e30f, 3.0e38f })
        for (const Quatf& frame : { Quatf(size, 0, 0, 0), Quatf(size, 0, 0, size), Quatf(size, size, -size, size) })
            EXPECT_NEAR(UpOfFrame(frame).Magnitude(), 1.0f, 1.0e-6f) << frame;
    EXPECT_EQ(UpOfFrame(Quatf(0, 0, 0, 0)), Vec3d::Up());
}

TEST(CanonicalGravityFrame, AZeroANonFiniteOrAnUnmeasurableRotationIsNone)
{
    constexpr float kInfinity = std::numeric_limits<float>::infinity();
    constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
    for (const Quatf& none : { Quatf(0, 0, 0, 0), Quatf(kNaN, 0, 0, 1), Quatf(0, kInfinity, 0, 1),
                               Quatf(0, 0, -kInfinity, 1), Quatf(0, 0, 0, kNaN), Quatf(1.0e-20f, 0, 0, 1.0e-20f),
                               Quatf(1.0e20f, 0, 0, 1.0e20f) })
        EXPECT_FALSE(CanonicalGravityFrame(none).has_value()) << none;
}

TEST(EntityGravity, WithoutAFrameOrWithOneThatKeepsWorldUpItIsTheWorldsBitForBit)
{
    World bare;
    const EntityId alone = bare.CreateEntity();
    EXPECT_TRUE(BytesEqual(GravityOf(bare, alone), WorldGravityOf(bare)));

    GameWorld world;
    world.Entities.SetResource(WorldGravity{ .Strength = 3.7f });
    const Gravity worlds = WorldGravityOf(world.Entities);
    EXPECT_TRUE(BytesEqual(GravityOf(world.Entities, world.Entities.CreateEntity()), worlds));
    const EntityId character = world.Character();
    EXPECT_TRUE(BytesEqual(world.FrameOf(character), Quatf::Identity())) << "every character owes a frame";
    EXPECT_TRUE(BytesEqual(GravityOf(world.Entities, character), worlds));
    for (const float yaw : { 37.0f, -90.0f, 180.0f, 271.0f })
    {
        ASSERT_TRUE(SetGravityFrame(world.Entities, character, PitchYawRoll(0.0f, yaw, 0.0f), { "test" }));
        EXPECT_NE(world.FrameOf(character), Quatf::Identity());
        EXPECT_TRUE(BytesEqual(GravityOf(world.Entities, character), worlds)) << "turned about up by " << yaw;
    }
}

TEST(EntityGravity, OnAWallOrACeilingItPullsAlongThatAxisAtTheWorldsStrength)
{
    GameWorld world;
    const EntityId character = world.Character();
    const EntityId other = world.Character();
    for (const OntoAxis& axis : kOntoAxes)
    {
        ASSERT_TRUE(SetGravityFrame(world.Entities, character, axis.Rotation, { "test" }));
        const Gravity gravity = GravityOf(world.Entities, character);
        EXPECT_EQ(gravity.Up, axis.Up);
        EXPECT_EQ(gravity.Strength, WorldGravity{}.Strength);
    }
    EXPECT_EQ(GravityOf(world.Entities, other).Up, Vec3d::Up()) << "only the entity asked about";
}

TEST(EntityGravity, TheWriterRefusesWhatIsNoRotationAndWhatCarriesNoFrame)
{
    GameWorld world;
    const EntityId character = world.Character();
    ASSERT_TRUE(SetGravityFrame(world.Entities, character, PitchYawRoll(90.0f, 0.0f, 0.0f), { "test" }));
    const Quatf before = world.FrameOf(character);
    EXPECT_FALSE(SetGravityFrame(world.Entities, character, Quatf(0, 0, 0, 0), { "test" }));
    EXPECT_FALSE(SetGravityFrame(world.Entities, character, Quatf(std::numeric_limits<float>::quiet_NaN(), 0, 0, 1), { "test" }));
    EXPECT_TRUE(BytesEqual(world.FrameOf(character), before));

    const EntityId without = world.Entities.CreateEntity();
    EXPECT_FALSE(SetGravityFrame(world.Entities, without, PitchYawRoll(90.0f, 0.0f, 0.0f), { "test" }));
    EXPECT_FALSE(world.Entities.HasComponent<GravityFrame>(without));
}

TEST(EntityGravity, TheQueryAnswersTheDirectionAndWhetherItIsTheWorlds)
{
    GameWorld world;
    const EntityId character = world.Character();
    const GravityQueries queries(world.Entities);
    std::optional<EntityGravityAnswer> answer = queries.OfEntity(character);
    ASSERT_TRUE(answer.has_value());
    EXPECT_EQ(answer->Down, Vec3d(0, -1, 0));
    EXPECT_EQ(answer->Strength, WorldGravity{}.Strength);
    EXPECT_TRUE(answer->IsTheWorlds);

    ASSERT_TRUE(SetGravityFrame(world.Entities, character, PitchYawRoll(90.0f, 0.0f, 0.0f), { "test" }));
    answer = queries.OfEntity(character);
    ASSERT_TRUE(answer.has_value());
    EXPECT_EQ(answer->Down, Vec3d(0, 0, -1));
    EXPECT_FALSE(answer->IsTheWorlds);

    world.Entities.DestroyEntity(character);
    EXPECT_FALSE(queries.OfEntity(character).has_value());
}

TEST(GravityFrameChanges, TheLastCauseIsKeptForWhoeverWasTurnedAndDroppedWithThem)
{
    GameWorld world;
    const EntityId first = world.Character();
    const EntityId second = world.Character();
    EXPECT_EQ(LastGravityFrameChange(world.Entities, first), nullptr);
    ASSERT_TRUE(SetGravityFrame(world.Entities, first, Quatf::Identity(), { .What = "nothing" }));
    EXPECT_FALSE(world.Entities.HasResource<GravityFrameChanges>()) << "a turn that changes nothing has no cause";

    ASSERT_TRUE(SetGravityFrame(world.Entities, second, PitchYawRoll(0, 0, -90), { .What = "a link", .Source = first, .Tick = 40 }));
    ASSERT_TRUE(SetGravityFrame(world.Entities, first, PitchYawRoll(90, 0, 0), { .What = "a verb", .Tick = 41 }));
    ASSERT_TRUE(SetGravityFrame(world.Entities, second, PitchYawRoll(180, 0, 0), { .What = "another", .Tick = 42 }));
    const GravityFrameChange* last = LastGravityFrameChange(world.Entities, second);
    ASSERT_NE(last, nullptr);
    EXPECT_EQ(last->What, "another");
    EXPECT_FALSE(last->Source.IsValid());
    EXPECT_EQ(last->Tick, 42u);
    EXPECT_EQ(last->UpBefore, Vec3d(1.0f, 0.0f, 0.0f));
    ASSERT_NE(LastGravityFrameChange(world.Entities, first), nullptr);
    EXPECT_EQ(LastGravityFrameChange(world.Entities, first)->What, "a verb");

    world.Entities.DestroyEntity(second);
    const EntityId third = world.Character();
    ASSERT_TRUE(SetGravityFrame(world.Entities, third, PitchYawRoll(90, 0, 0), { .What = "a verb" }));
    EXPECT_EQ(std::as_const(world.Entities).GetResource<GravityFrameChanges>().ByEntity.size(), 2u);
}

TEST(GravityFrameLines, OnlyWhoeverFallsAnotherWayIsDrawnAndOnlyWhileAsked)
{
    GameWorld world;
    ConsoleRegistry console;
    GravityFrameLinesSystem lines(console);
    for (const Quatf& frame : { Quatf::Identity(), PitchYawRoll(0, 0, -90) })
    {
        const EntityId character = world.Character();
        world.Entities.AddComponent<WorldTransform>(
            character, WorldTransform{ Transform3f{ Vec3d(2.0f, 1.0f, 0.0f), Quatf::Identity(), Vec3d::One() } });
        ASSERT_TRUE(SetGravityFrame(world.Entities, character, frame, { "test" }));
    }
    EngineConfig config;
    RuntimeFrameLoop loop;
    InputFrame input;
    const StoragePartitionSet partitions;
    FrameUpdateContext frame{ .Config = config, .Runtime = loop, .Input = input, .Presentation = {}, .Entities = world.Entities,
                              .Partitions = partitions };
    lines.FrameUpdate(frame);
    EXPECT_FALSE(world.Entities.HasResource<DebugLineChannels>());

    console.FindCVar("gravity.debug.draw")->CurrentValue = true;
    lines.FrameUpdate(frame);
    DebugLineChannels& channels = world.Entities.GetResource<DebugLineChannels>();
    const DebugLineList& drawn = channels.Lines(channels.Channel("gravity"));
    ASSERT_EQ(drawn.OnTop().size(), 4u) << "one line up and the three strokes of its cross";
    EXPECT_EQ(drawn.OnTop()[0].From, Vec3d(2.0f, 1.0f, 0.0f));
    EXPECT_EQ(drawn.OnTop()[0].To, Vec3d(3.5f, 1.0f, 0.0f));

    console.FindCVar("gravity.debug.draw")->CurrentValue = false;
    lines.FrameUpdate(frame);
    EXPECT_TRUE(drawn.Empty());
}

TEST(GravityFrameSaves, ACharacterStandingAsTheWorldDoesAddsNothingAndAFrameComesBackAsItsBytes)
{
    GameWorld saved;
    const EntityId character = saved.Character();
    constexpr ComponentPersistenceSet kSaved{ .Saved = true };
    const JsonValue asItWas = CaptureEntityPatch(saved.Entities, character, {}, kSaved, saved.Serializers, saved.Context);
    EXPECT_EQ(asItWas.Find("GravityFrame"), nullptr) << JsonStringify(asItWas);

    for (const Quatf& turn : { PitchYawRoll(90.0f, 0.0f, 0.0f), PitchYawRoll(33.0f, 71.0f, -12.0f), PitchYawRoll(0.0f, 37.0f, 0.0f) })
    {
        ASSERT_TRUE(SetGravityFrame(saved.Entities, character, turn, { "test" }));
        const JsonValue patch =
            CaptureEntityPatch(saved.Entities, character, {}, kSaved, saved.Serializers, saved.Context);
        ASSERT_NE(patch.Find("GravityFrame"), nullptr) << JsonStringify(patch);
        // Through the text a save file holds.
        const JsonValue read = Parsed(JsonStringify(patch));
        GameWorld restored;
        const EntityId again = restored.Character();
        ASSERT_TRUE(ReadEntityRecord(restored.Entities, again, read, restored.Serializers, restored.Context));
        EXPECT_TRUE(BytesEqual(restored.FrameOf(again), saved.FrameOf(character))) << JsonStringify(patch);
    }

    GameWorld old;
    const EntityId again = old.Character();
    ASSERT_TRUE(ReadEntityRecord(old.Entities, again, asItWas, old.Serializers, old.Context));
    EXPECT_TRUE(BytesEqual(old.FrameOf(again), Quatf::Identity())) << "a save from before the frame";
}

TEST(GravityFrameScenes, ACookedSceneWithoutTheFrameLoadsAsTheIdentityAndOneWithItRoundTrips)
{
    GameWorld world;
    const Quatf onAWall = StoredFrameOf(PitchYawRoll(90.0f, 20.0f, 0.0f));
    const auto loadedFrom = [&](std::optional<Quatf> frame) {
        SmapContents contents;
        SmapEntityRecord& record = contents.Entities.emplace_back();
        record.Components.emplace_back(ResolveComponentTypeId<CharacterMovement>(),
                                       Parsed(R"({"mode":"movement.mode.free"})"));
        if (frame)
        {
            const EntityId author = world.Character();
            EXPECT_TRUE(SetGravityFrame(world.Entities, author, *frame, { "test" }));
            JsonWriteArchive written;
            EXPECT_TRUE(world.Serializers.FindByJsonKey("GravityFrame")
                            ->Save(written, author, world.Entities, world.Context));
            record.Components.emplace_back(ResolveComponentTypeId<GravityFrame>(), written.TakeValue());
        }
        std::vector<std::byte> bytes;
        SmapError error;
        EXPECT_TRUE(WriteSmap(contents, world.Serializers, bytes, &error)) << error.Message;
        SmapContents read;
        EXPECT_TRUE(ReadSmap(bytes, world.Serializers, read, &error)) << error.Message;
        const EntityId entity = world.Entities.CreateEntity();
        for (const auto& [type, value] : read.Entities.at(0).Components)
        {
            JsonReadArchive archive(value);
            EXPECT_TRUE(world.Serializers.FindByType(type)->LoadIntoWorld(archive, entity, world.Entities, world.Context));
        }
        return world.FrameOf(entity);
    };
    EXPECT_TRUE(BytesEqual(loadedFrom(std::nullopt), Quatf::Identity()));
    EXPECT_TRUE(BytesEqual(loadedFrom(onAWall), onAWall));
}

TEST(GravityFrameScenes, AnAuthoredFrameIsStoredAsTheWriterWouldAndOneThatIsNoRotationFailsTheLoad)
{
    GameWorld world;
    IComponentSerializer& serializer = *world.Serializers.FindByJsonKey("GravityFrame");
    const auto load = [&](std::string_view text, EntityId entity) {
        const JsonValue value = Parsed(text);
        JsonReadArchive archive(value);
        return serializer.LoadIntoWorld(archive, entity, world.Entities, world.Context) && archive.Ok();
    };
    const EntityId wall = world.Character();
    ASSERT_TRUE(load(R"({"rotation":[-2.0,0.0,0.0,-2.0001]})", wall));
    EXPECT_TRUE(BytesEqual(world.FrameOf(wall), StoredFrameOf(PitchYawRoll(90.0f, 0.0f, 0.0f))));

    const EntityId unsaid = world.Character();
    ASSERT_TRUE(load("{}", unsaid));
    EXPECT_TRUE(BytesEqual(world.FrameOf(unsaid), Quatf::Identity()));

    EXPECT_FALSE(load(R"({"rotation":[0.0,0.0,0.0,0.0]})", world.Character()));

    // Equal to the identity, and not its bytes.
    const EntityId negativeZeros = world.Character();
    ASSERT_TRUE(load(R"({"rotation":[-0.0,0.0,-0.0,1.0]})", negativeZeros));
    EXPECT_TRUE(BytesEqual(world.FrameOf(negativeZeros), Quatf::Identity()));
}

TEST(GravityFrameCost, ACharacterGainsSixteenBytesAndNothingElseGainsAny)
{
    static_assert(sizeof(GravityFrame) == 16);
    GameWorld world;
    const EntityId prop = world.Entities.CreateEntity();
    world.Entities.AddComponent<LocalTransform>(prop, LocalTransform{});
    EXPECT_FALSE(world.Entities.HasComponent<GravityFrame>(prop));
    EXPECT_TRUE(world.Entities.HasComponent<GravityFrame>(world.Character()));
}
