#include "SoundTestContent.h"

#include <gtest/gtest.h>

#include <audio/AudioCaptionComponent.h>
#include <audio/AudioSourceComponent.h>
#include <audio/AudioSystem.h>
#include <audio/CaptionRuntime.h>
#include <audio/CaptionSystem.h>
#include <camera/PresentedFrame.h>
#include <core/config/CaptionConfig.h>
#include <core/json/JsonParser.h>
#include <core/logging/LoggingProvider.h>
#include <core/serialization/JsonArchive.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <world/registry/Registry.h>
#include <world/serialization/SceneFieldCodec.h>
#include <world/serialization/SceneSerializer.h>
#include <world/transform/TransformComponents.h>

#include <memory>
#include <string_view>
#include <vector>

// Stage 3 + 4 of docs/audio/captions-and-dialogue.md: scene composition
// (AudioCaptionComponent beside AudioSourceComponent, driven by
// CaptionSystem after AudioSystem) and the presenter-proof gate.

namespace
{
    EngineCaptionConfig GateChannels()
    {
        EngineCaptionConfig config;
        config.Channels.push_back({ .Name = "World", .MaxVisibleLines = 3 });
        config.Channels.push_back({ .Name = "Radio", .MaxVisibleLines = 2 });
        config.Channels.push_back({ .Name = "DialogueMenu", .GateOnSettings = false,
                                    .MaxVisibleLines = 0 });
        return config;
    }

    CaptionSettings Everything()
    {
        CaptionSettings settings;
        settings.SubtitlesEnabled = true;
        settings.ClosedCaptionsEnabled = true;
        return settings;
    }

    StoragePartitionSet ActivePartitions()
    {
        StoragePartitionSet partitions;
        partitions.Add(StoragePartitionId::Default());
        return partitions;
    }

    void SetupWorld(World& world, SoundTestContent& content, CaptionRuntime& captions)
    {
        content.Publish(world, &captions);
        world.RegisterComponent<AudioSourceComponent>();
        world.RegisterComponent<AudioCaptionComponent>();
    }

    AudioCaptionComponent WorldCC(std::string_view text)
    {
        return AudioCaptionComponent{
            .Kind = CaptionKind::ClosedCaption,
            .Channel = "World",
            .Text = CaptionTextKey(text),
        };
    }
}

// -- Composition: source + caption together --------------------------------------

TEST(CaptionSystemScene, ActiveZoneStartsSourceAndCaptionTogether)
{
    SoundTestContent content;
    AudioService& audio = content.Audio;
    if (!audio.IsValid())
        GTEST_SKIP() << "no audio backend";

    CaptionRuntime captions(content.Logging, GateChannels());
    captions.SetSettings(Everything());
    const DataAssetHandle sound = content.AddTone("hum");

    World world;
    SetupWorld(world, content, captions);

    EntityId entity = world.CreateEntity();
    world.AddComponent(entity, AudioSourceComponent{
        .Sound = sound, .Looping = true });
    world.AddComponent(entity, WorldCC("cc.hum"));

    AudioSystem audioSystem;
    CaptionSystem captionSystem;
    const StoragePartitionSet active = ActivePartitions();

    audioSystem.Update(&audio, world, active);
    captionSystem.Update(&captions, &audio, world, active, 0.016f);

    const auto* source = world.TryGet<AudioSourceComponent>(entity);
    const auto* caption = world.TryGet<AudioCaptionComponent>(entity);
    ASSERT_TRUE(source->Voice.IsValid());
    ASSERT_TRUE(caption->Caption.IsValid());
    EXPECT_EQ(caption->CaptionedVoice, source->Voice);

    auto visible = captions.Visible("World");
    ASSERT_EQ(visible.size(), 1u);
    EXPECT_EQ(visible[0].Payload.Text.View(), "cc.hum");
    EXPECT_EQ(visible[0].Voice, source->Voice);
    EXPECT_EQ(visible[0].Source.Entity, entity);

    // A raw source without a caption component never captions — the second
    // invariant, by construction.
    EXPECT_EQ(captions.ActiveCount(), 1u);
}

TEST(CaptionSystemScene, DormancyRetiresCaptionAndLoopReentryRecaptions)
{
    SoundTestContent content;
    AudioService& audio = content.Audio;
    if (!audio.IsValid())
        GTEST_SKIP() << "no audio backend";

    CaptionRuntime captions(content.Logging, GateChannels());
    captions.SetSettings(Everything());
    const DataAssetHandle sound = content.AddTone("amb");

    World world;
    SetupWorld(world, content, captions);

    EntityId loop = world.CreateEntity();
    world.AddComponent(loop, AudioSourceComponent{
        .Sound = sound, .Looping = true });
    world.AddComponent(loop, WorldCC("cc.loop"));

    EntityId oneShot = world.CreateEntity();
    world.AddComponent(oneShot, AudioSourceComponent{
        .Sound = sound, .Looping = false });
    world.AddComponent(oneShot, WorldCC("cc.oneshot"));

    AudioSystem audioSystem;
    CaptionSystem captionSystem;
    const StoragePartitionSet active = ActivePartitions();
    const StoragePartitionSet dormant;

    // Active: both caption.
    audioSystem.Update(&audio, world, active);
    captionSystem.Update(&captions, &audio, world, active, 0.016f);
    EXPECT_EQ(captions.Visible("World").size(), 2u);

    // Dormant: the audio sweep stops the voices; the captions fall out of
    // CaptionRuntime::Tick via voice state — no caption-aware sweep exists.
    audioSystem.Update(&audio, world, dormant);
    captionSystem.Update(&captions, &audio, world, dormant, 0.016f);
    EXPECT_EQ(captions.ActiveCount(), 0u);

    // Reactivate: the loop restarts with a fresh voice and re-captions; the
    // one-shot's Started latch holds and neither sound nor caption replays.
    audioSystem.Update(&audio, world, active);
    captionSystem.Update(&captions, &audio, world, active, 0.016f);

    auto visible = captions.Visible("World");
    ASSERT_EQ(visible.size(), 1u);
    EXPECT_EQ(visible[0].Payload.Text.View(), "cc.loop");
    EXPECT_EQ(visible[0].Voice,
              world.TryGet<AudioSourceComponent>(loop)->Voice);
}

TEST(CaptionSystemScene, ComponentRemovalEndsCaption)
{
    SoundTestContent content;
    AudioService& audio = content.Audio;
    if (!audio.IsValid())
        GTEST_SKIP() << "no audio backend";

    CaptionRuntime captions(content.Logging, GateChannels());
    captions.SetSettings(Everything());
    const DataAssetHandle sound = content.AddTone("door");

    World world;
    SetupWorld(world, content, captions);

    EntityId entity = world.CreateEntity();
    world.AddComponent(entity, AudioSourceComponent{
        .Sound = sound, .Looping = true });
    world.AddComponent(entity, WorldCC("cc.door"));

    AudioSystem audioSystem;
    CaptionSystem captionSystem;
    const StoragePartitionSet active = ActivePartitions();
    audioSystem.Update(&audio, world, active);
    captionSystem.Update(&captions, &audio, world, active, 0.016f);

    CaptionId id = world.TryGet<AudioCaptionComponent>(entity)->Caption;
    ASSERT_TRUE(captions.IsActive(id));

    // OnRemove ends the caption directly — entity destruction and zone
    // detach both fire it, and it does not wait for the next Tick.
    world.RemoveComponent<AudioCaptionComponent>(entity);
    EXPECT_FALSE(captions.IsActive(id));
}

TEST(CaptionSystemScene, OrphanCaptionComponentIsInert)
{
    SoundTestContent content(SoundTestContent::NoDevice());
    CaptionRuntime captions(content.Logging, GateChannels());

    World world;
    SetupWorld(world, content, captions);

    EntityId entity = world.CreateEntity();
    world.AddComponent(entity, WorldCC("cc.orphan"));

    CaptionSystem captionSystem;
    const StoragePartitionSet active = ActivePartitions();
    captionSystem.Update(&captions, nullptr, world, active, 0.016f);
    captionSystem.Update(&captions, nullptr, world, active, 0.016f);

    EXPECT_EQ(captions.ActiveCount(), 0u);
    EXPECT_TRUE(world.TryGet<AudioCaptionComponent>(entity)->WarnedOrphan);
}

TEST(CaptionSystemScene, ASoundIsCaptionedWhileItIsInReach)
{
    SoundTestContent content;
    AudioService& audio = content.Audio;
    if (!audio.IsValid())
        GTEST_SKIP() << "no audio backend";

    CaptionRuntime captions(content.Logging, GateChannels());
    captions.SetSettings(Everything());
    const DataAssetHandle sound = content.AddTone("drip", R"(, "falloff": { "inner": 1, "outer": 10 })");

    World world;
    SetupWorld(world, content, captions);
    world.RegisterComponent<WorldTransform>();
    EntityId entity = world.CreateEntity();
    world.AddComponent(entity, WorldTransform{ .Value = Transform3f::Identity() });
    world.AddComponent(entity, AudioSourceComponent{ .Sound = sound, .Looping = true });
    world.AddComponent(entity, WorldCC("cc.drip"));
    const EntityId turnedOff = world.CreateEntity();
    world.AddComponent(turnedOff, WorldTransform{ .Value = Transform3f::Identity() });
    world.AddComponent(turnedOff, AudioSourceComponent{ .Sound = sound, .Looping = true });
    AudioCaptionComponent spoken = WorldCC("sub.radio");
    spoken.Kind = CaptionKind::Subtitle; // the kind that is shown even when its sound is not played
    world.AddComponent(turnedOff, spoken);

    AudioSystem audioSystem;
    CaptionSystem captionSystem;
    const StoragePartitionSet active = ActivePartitions();
    const auto listenFrom = [&](float metres) {
        PresentedFrame frame;
        frame.Valid = true;
        frame.View.Pose.Position = Vec3d(metres, 0.0f, 0.0f);
        world.SetResource(frame);
        audioSystem.Update(&audio, world, active);
        captionSystem.Update(&captions, &audio, world, active, 0.016f);
    };

    listenFrom(100.0f);
    EXPECT_EQ(captions.ActiveCount(), 0u);
    audio.SetMasterVolume(0.0f);
    world.TryGet<AudioSourceComponent>(turnedOff)->PlayOnActive = false;
    listenFrom(5.0f);
    EXPECT_EQ(captions.ActiveCount(), 1u) << "turned right down it is still captioned, and one turned off is not";
    listenFrom(100.0f);
    EXPECT_EQ(captions.ActiveCount(), 0u) << "walked away from";
    listenFrom(5.0f);
    EXPECT_EQ(captions.ActiveCount(), 1u) << "and back";
}

TEST(CaptionSystemScene, ASharedCaptionLastsWhileEitherSourceIsInReach)
{
    SoundTestContent content;
    if (!content.Audio.IsValid())
        GTEST_SKIP() << "no audio backend";
    CaptionRuntime captions(content.Logging, GateChannels());

    World world;
    SetupWorld(world, content, captions);
    world.RegisterComponent<WorldTransform>();
    const DataAssetHandle sound = content.AddTone("torch", R"(, "falloff": { "inner": 1, "outer": 10 })");
    const auto placeTorch = [&](float metres) {
        Transform3f pose = Transform3f::Identity();
        pose.Position = Vec3d(metres, 0.0f, 0.0f);
        const EntityId torch = world.CreateEntity();
        world.AddComponent(torch, WorldTransform{ .Value = pose });
        world.AddComponent(torch, AudioSourceComponent{ .Sound = sound, .Looping = true });
        world.AddComponent(torch, WorldCC("cc.torch"));
        return torch;
    };
    const EntityId left = placeTorch(0.0f);
    const EntityId right = placeTorch(15.0f);

    AudioSystem audioSystem;
    CaptionSystem captionSystem;
    const auto linesFrom = [&](float metres) {
        PresentedFrame frame;
        frame.Valid = true;
        frame.View.Pose.Position = Vec3d(metres, 0.0f, 0.0f);
        world.SetResource(frame);
        audioSystem.Update(&content.Audio, world, ActivePartitions());
        captionSystem.Update(&captions, &content.Audio, world, ActivePartitions(), 0.016f);
        return captions.ActiveCount();
    };
    EXPECT_EQ(linesFrom(7.5f), 1u) << "both, merged";
    EXPECT_EQ(linesFrom(14.0f), 1u) << "the right one alone";
    EXPECT_EQ(linesFrom(7.5f), 1u);
    EXPECT_EQ(linesFrom(1.0f), 1u) << "the left one alone";
    EXPECT_EQ(captions.Active()[0].Source.Entity, left);
    EXPECT_EQ(linesFrom(7.5f), 1u);
    world.DestroyEntity(right);
    EXPECT_EQ(linesFrom(7.5f), 1u) << "one put out, the other still burns";
    EXPECT_EQ(linesFrom(100.0f), 0u);
}

TEST(CaptionSystemDegrade, ARefusedSoundTooFarAwayIsNotSubtitled)
{
    SoundTestContent content(SoundTestContent::Bus("Sfx", 1));
    if (!content.Audio.IsValid())
        GTEST_SKIP() << "no audio backend";
    CaptionRuntime captions(content.Logging, GateChannels());

    World world;
    SetupWorld(world, content, captions);
    world.RegisterComponent<WorldTransform>();
    ASSERT_TRUE(content.Sounds.Play(world, content.AddTone("occupant"), { .Looping = true }).IsValid());
    const DataAssetHandle line = content.AddTone("line", R"(, "falloff": { "inner": 1, "outer": 10 })");
    for (const float metres : { 5.0f, 100.0f })
    {
        Transform3f pose = Transform3f::Identity();
        pose.Position = Vec3d(metres, 0.0f, 0.0f);
        const EntityId speaker = world.CreateEntity();
        world.AddComponent(speaker, WorldTransform{ .Value = pose });
        world.AddComponent(speaker, AudioSourceComponent{ .Sound = line });
        world.AddComponent(speaker, AudioCaptionComponent{ .Kind = CaptionKind::Subtitle,
                                                           .Channel = "World",
                                                           .Text = metres < 10.0f ? "line.near" : "line.far" });
    }

    PresentedFrame frame;
    frame.Valid = true;
    world.SetResource(frame);
    AudioSystem audioSystem;
    CaptionSystem captionSystem;
    audioSystem.Update(&content.Audio, world, ActivePartitions());
    captionSystem.Update(&captions, &content.Audio, world, ActivePartitions(), 0.016f);
    const auto visible = captions.Visible("World");
    ASSERT_EQ(visible.size(), 1u);
    EXPECT_EQ(visible[0].Payload.Text.View(), "line.near");
}

// -- Decision C on the scene path -------------------------------------------------

TEST(CaptionSystemDegrade, RejectedSceneSubtitleDegradesToTimedAndCCDrops)
{
    SoundTestContent content(SoundTestContent::Bus("Sfx", 1));
    AudioService& audio = content.Audio;
    if (!audio.IsValid())
        GTEST_SKIP() << "no audio backend";

    CaptionRuntime captions(content.Logging, GateChannels());
    captions.SetSettings(Everything());
    const DataAssetHandle sound = content.AddTone("line");

    // Saturate the single Reject voice before the scene sources try.
    const auto occupantClip = std::make_shared<const AudioClip>(SoundTestContent::MakeClip());
    PlayParams params;
    params.Bus = "Sfx";
    params.Looping = true;
    VoiceId occupant = audio.Play(AudioClipKey{ 99 }, occupantClip, params);
    ASSERT_TRUE(occupant.IsValid());

    World world;
    SetupWorld(world, content, captions);

    EntityId speech = world.CreateEntity();
    world.AddComponent(speech, AudioSourceComponent{
        .Sound = sound, .Looping = false });
    world.AddComponent(speech, AudioCaptionComponent{
        .Kind = CaptionKind::Subtitle,
        .Channel = "World",
        .Priority = CaptionPriority::Narrative,
        .Text = "line.rejected",
    });

    EntityId slam = world.CreateEntity();
    world.AddComponent(slam, AudioSourceComponent{
        .Sound = sound, .Looping = false });
    world.AddComponent(slam, WorldCC("cc.rejected"));

    AudioSystem audioSystem;
    CaptionSystem captionSystem;
    const StoragePartitionSet active = ActivePartitions();
    audioSystem.Update(&audio, world, active);
    captionSystem.Update(&captions, &audio, world, active, 0.016f);

    // Both sources attempted and were rejected. The subtitle survived as a
    // timed caption; the closed caption stayed silent (no sound happened).
    auto visible = captions.Visible("World");
    ASSERT_EQ(visible.size(), 1u);
    EXPECT_EQ(visible[0].Payload.Text.View(), "line.rejected");
    EXPECT_FALSE(visible[0].Voice.IsValid());
    EXPECT_GT(visible[0].DurationSeconds, 0.0f);

    // The degrade fires once per component lifetime, not per frame.
    captionSystem.Update(&captions, &audio, world, active, 0.016f);
    EXPECT_EQ(captions.ActiveCount(), 1u);
}

TEST(CaptionSystemDegrade, NoAudioServiceStillSubtitlesActiveSources)
{
    SoundTestContent content(SoundTestContent::NoDevice());
    CaptionRuntime captions(content.Logging, GateChannels());
    const DataAssetHandle sound = content.AddTone("voice");

    World world;
    SetupWorld(world, content, captions);

    EntityId entity = world.CreateEntity();
    world.AddComponent(entity, AudioSourceComponent{
        .Sound = sound, .Looping = false });
    world.AddComponent(entity, AudioCaptionComponent{
        .Kind = CaptionKind::Subtitle,
        .Channel = "World",
        .Text = "line.no.device",
    });

    // No audio service at all: AudioSystem never runs, but the player still
    // gets the language content — the third invariant.
    AudioSystem audioSystem;
    CaptionSystem captionSystem;
    const StoragePartitionSet active = ActivePartitions();
    audioSystem.Update(nullptr, world, active);
    captionSystem.Update(&captions, nullptr, world, active, 0.016f);

    auto visible = captions.Visible("World");
    ASSERT_EQ(visible.size(), 1u);
    EXPECT_EQ(visible[0].Payload.Text.View(), "line.no.device");
}

// -- Scene serialization -----------------------------------------------------------

TEST(CaptionSceneCodec, ComponentRoundTripsWithReadableEnumStrings)
{
    ComponentSerializerRegistry serializers;
    RegisterComponent<AudioCaptionComponent>(serializers);

    LoggingProvider logging;

    Registry src;
    src.Components.RegisterComponent<AudioCaptionComponent>();
    EntityId entity = src.Components.CreateEntity();
    src.Components.AddComponent(entity, AudioCaptionComponent{
        .Kind = CaptionKind::Subtitle,
        .Channel = "Radio",
        .Priority = CaptionPriority::Narrative,
        .Text = "radio.bridge.open",
        .Speaker = "operator",
        .DurationSeconds = 4.5f,
        .MergeDuplicates = false,
    });

    SceneSerializationContext saveCtx(logging);
    JsonValue json = SaveSceneJson(src, serializers, saveCtx);

    // Author-readable strings in the scene file, never raw integers.
    const JsonValue* components =
        json.Find("entities")->AsArray()[0].Find("components");
    const JsonValue* chunk = components->Find("AudioCaption");
    ASSERT_NE(chunk, nullptr);
    EXPECT_EQ(chunk->Find("kind")->AsString(), "Subtitle");
    EXPECT_EQ(chunk->Find("priority")->AsString(), "Narrative");

    Registry dst;
    dst.Components.RegisterComponent<AudioCaptionComponent>();
    SceneSerializationContext loadCtx(logging);
    ASSERT_TRUE(LoadSceneJson(json, dst, serializers, loadCtx));

    int count = 0;
    dst.Components.ForEachComponent<AudioCaptionComponent>(
        [&](EntityId, AudioCaptionComponent& caption)
    {
        ++count;
        EXPECT_EQ(caption.Kind, CaptionKind::Subtitle);
        EXPECT_EQ(caption.Channel.View(), "Radio");
        EXPECT_EQ(caption.Priority, CaptionPriority::Narrative);
        EXPECT_EQ(caption.Text.View(), "radio.bridge.open");
        EXPECT_EQ(caption.Speaker.View(), "operator");
        EXPECT_FLOAT_EQ(caption.DurationSeconds, 4.5f);
        EXPECT_FALSE(caption.MergeDuplicates);
        // Runtime fields are never serialized: they default on load.
        EXPECT_FALSE(caption.Caption.IsValid());
        EXPECT_FALSE(caption.CaptionedVoice.IsValid());
        EXPECT_FALSE(caption.CaptionAttempted);
    });
    EXPECT_EQ(count, 1);
}

TEST(CaptionSceneCodec, UnknownEnumStringFailsLoad)
{
    LoggingProvider logging;
    SceneSerializationContext context(logging);

    auto parsed = JsonParse(R"("Banana")");
    ASSERT_TRUE(parsed.has_value());

    JsonReadArchive archive(*parsed);
    CaptionKind kind = CaptionKind::None;
    EXPECT_FALSE(SceneFieldCodec<CaptionKind>::Load(archive, "", kind, context));
}

// -- Stage 4 gate -------------------------------------------------------------------

// The plan's gate: one captioned world SFX, one radio subtitle on a
// game-defined channel, and one ungated dialogue-menu line, each landing
// only in its own channel; the accessibility toggles flip exactly the gated
// ones; visible ordering is deterministic.
TEST(CaptionGate, ThreeContextsRouteFilterAndOrderDeterministically)
{
    SoundTestContent content;
    AudioService& audio = content.Audio;
    if (!audio.IsValid())
        GTEST_SKIP() << "no audio backend";

    CaptionRuntime captions(content.Logging, GateChannels());
    captions.SetSettings(Everything());
    const DataAssetHandle sound = content.AddTone("world");

    // World SFX: scene-authored closed caption in the active audio partition.
    World world;
    SetupWorld(world, content, captions);
    EntityId door = world.CreateEntity();
    world.AddComponent(door, AudioSourceComponent{
        .Sound = sound, .Looping = true });
    world.AddComponent(door, WorldCC("cc.door.slam"));

    AudioSystem audioSystem;
    CaptionSystem captionSystem;
    const StoragePartitionSet active = ActivePartitions();
    audioSystem.Update(&audio, world, active);
    captionSystem.Update(&captions, &audio, world, active, 0.016f);

    // Radio subtitle: imperative voice-bound caption on a game-defined
    // channel — channels-as-config end to end.
    const auto radioClip = std::make_shared<const AudioClip>(SoundTestContent::MakeClip());
    PlayParams params;
    params.Bus = "Sfx";
    params.Looping = true;
    VoiceId radioVoice = audio.Play(AudioClipKey{ 7 }, radioClip, params);
    ASSERT_TRUE(radioVoice.IsValid());

    CaptionPayload radioLine;
    radioLine.Kind = CaptionKind::Subtitle;
    radioLine.Channel = "Radio";
    radioLine.Priority = CaptionPriority::Narrative;
    radioLine.Text = "radio.bridge.open";
    radioLine.Speaker = "operator";
    ASSERT_TRUE(captions.BeginVoiceCaption(radioVoice, radioLine).IsValid());

    // Dialogue-menu line: timed, on the ungated channel.
    CaptionPayload menuLine;
    menuLine.Kind = CaptionKind::Subtitle;
    menuLine.Channel = "DialogueMenu";
    menuLine.Text = "menu.choice.leave";
    ASSERT_TRUE(captions.BeginTimedCaption(menuLine, 30.0f).IsValid());

    // Each caption lands only in its own channel.
    ASSERT_EQ(captions.Visible("World").size(), 1u);
    EXPECT_EQ(captions.Visible("World")[0].Payload.Text.View(), "cc.door.slam");
    ASSERT_EQ(captions.Visible("Radio").size(), 1u);
    EXPECT_EQ(captions.Visible("Radio")[0].Payload.Text.View(), "radio.bridge.open");
    ASSERT_EQ(captions.Visible("DialogueMenu").size(), 1u);
    EXPECT_EQ(captions.Visible("DialogueMenu")[0].Payload.Text.View(), "menu.choice.leave");

    // All settings off: exactly the gated channels empty; the menu keeps its
    // text (it is ordinary UI, not an accessibility overlay).
    CaptionSettings off;
    off.SubtitlesEnabled = false;
    off.ClosedCaptionsEnabled = false;
    captions.SetSettings(off);
    EXPECT_EQ(captions.Visible("World").size(), 0u);
    EXPECT_EQ(captions.Visible("Radio").size(), 0u);
    EXPECT_EQ(captions.Visible("DialogueMenu").size(), 1u);

    // Subtitles only: radio speech returns, the world CC stays hidden.
    CaptionSettings subsOnly;
    subsOnly.SubtitlesEnabled = true;
    subsOnly.ClosedCaptionsEnabled = false;
    captions.SetSettings(subsOnly);
    EXPECT_EQ(captions.Visible("World").size(), 0u);
    EXPECT_EQ(captions.Visible("Radio").size(), 1u);

    // Determinism: the same state reads back in the same order after a
    // forced snapshot rebuild.
    captions.SetSettings(Everything());
    std::vector<uint32_t> firstOrder;
    for (const ActiveCaption& caption : captions.Active())
        firstOrder.push_back(SlotIndex(caption.Id));
    captions.Tick(&audio, 0.0f);
    std::vector<uint32_t> secondOrder;
    for (const ActiveCaption& caption : captions.Active())
        secondOrder.push_back(SlotIndex(caption.Id));
    EXPECT_EQ(firstOrder, secondOrder);
    EXPECT_EQ(captions.ActiveCount(), 3u);
}
