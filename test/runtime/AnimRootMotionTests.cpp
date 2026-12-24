// A request-driven clip carries a character through the movement pipeline and
// mover, which a wall can stop. A machine that never poses is carried the same,
// and a replayed tick is carried as the authority carried it.

#include "AnimRigFixture.h"
#include "../support/TurnedUps.h"

#include <abilities/AbilityKit.h>
#include <anim/AnimPoseSystem.h>
#include <world/SimulationTimeline.h>
#include <world/SimulationAuthority.h>
#include <anim/AnimationRegistration.h>
#include <anim/AnimRequestJournal.h>
#include <anim/AnimRootMotionSource.h>
#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <core/config/EngineConfig.h>
#include <ecs/StoragePartitionSet.h>
#include <movement/CharacterTickStep.h>
#include <movement/LocomotionSystem.h>
#include <movement/JumpExecutionSystem.h>
#include <movement/LocomotionMode.h>
#include <movement/MotionComposition.h>
#include <movement/MovementIntent.h>
#include <movement/MovementRegistration.h>
#include <movement/RootMotionSource.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/CharacterMovement.h>
#include <physics/CharacterMoverPool.h>
#include <physics/PhysicsWorld.h>
#include <physics/components/CharacterController.h>
#include <runtime/RuntimeFrameLoop.h>
#include <time/ActorTimeLeases.h>
#include <time/ActorTimeSystem.h>
#include <world/GravityFrame.h>
#include <world/RuntimeComponentSchema.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

#include <memory>

namespace
{
    constexpr const char* kSkeleton = "asset://anim/runner.sskel";

    const StoragePartitionSet& Partitions()
    {
        static const StoragePartitionSet partitions = [] {
            StoragePartitionSet value;
            value.Add(StoragePartitionId::Default());
            return value;
        }();
        return partitions;
    }

    // A character on a floor, whose dash request plays a one-second clip that
    // carries it 3 m forward (-Z) while its root joint stays where it stood.
    // With a wall, the wall's face is 1.5 m ahead.
    struct RootMotionFixture : AnimRigFixture
    {
        PhysicsWorld Physics;
        CharacterMoverPool Movers{ Physics };
        LocomotionSystem Locomotion;
        JumpExecutionSystem Jump;
        RootMotionSystem Root;
        MotionCompositionSystem Composition;
        std::unique_ptr<AnimPoseSystem> Poser;
        DataAssetHandle Rig;
        EntityId Character;

        // 3 m forward over a second, unless the test says otherwise.
        static AnimationRootCurve Straight()
        {
            return AnimationRootCurve{ .TimesSeconds = { 0.0f, 1.0f },
                                       .Values = { 0.0f, 0.0f, 0.0f, 0.0f, -3.0f, 0.0f } };
        }

        explicit RootMotionFixture(bool wall, bool presentsPose = false, AnimationRootCurve dash = Straight())
            : AnimRigFixture({ "Anim.Idle", "anim.intent.dash" })
        {
            ComponentRegistrar registrar(Entities);
            RegisterEngineComponents(registrar);
            RegisterMovement(Entities);
            if (presentsPose)
                Poser = std::make_unique<AnimPoseSystem>(nullptr);

            BodyDesc floor;
            floor.Shape = CollisionShape::MakeBox(Vec3d(50.0f, 0.5f, 50.0f));
            floor.Motion = BodyMotion::Static;
            floor.Layer = CollisionLayer::Static;
            (void)Physics.AddBody(floor);
            if (wall)
            {
                BodyDesc face;
                face.Shape = CollisionShape::MakeBox(Vec3d(12.0f, 4.0f, 0.5f));
                face.Motion = BodyMotion::Static;
                face.Layer = CollisionLayer::Static;
                face.Position = Vec3d(0.0f, 2.0f, -2.0f);
                (void)Physics.AddBody(face);
            }

            SkeletonData skeleton;
            SkeletonJoint root;
            root.Name = "root";
            root.BindTranslation = Vec3d{ 0.0f, 1.0f, 0.0f };
            skeleton.Joints.push_back(root);
            (void)Skeletons.Register(kSkeleton, std::move(skeleton));
            for (const auto& [path, carries] : { std::pair{ "asset://anim/idle.sanim", false },
                                                 std::pair{ "asset://anim/dash.sanim", true } })
            {
                AnimationClipData clip;
                clip.DurationSeconds = 1.0f;
                clip.SkeletonPath = kSkeleton;
                // What the cook leaves the pose: the root where it stood.
                AnimationJointTrack stand;
                stand.Path = AnimationChannelPath::Translation;
                stand.TimesSeconds = { 0.0f };
                stand.Values = { 0.0f, 1.0f, 0.0f };
                clip.Tracks.push_back(stand);
                if (carries)
                    clip.Root = dash;
                (void)Clips.Register(path, std::move(clip), Skeletons.AcquireOwned(kSkeleton));
            }
            (void)Load("asset://anim/c.requests.sdata", kAnimRequestSchemaType,
                       R"({ "intents": [ { "intent": "anim.intent.dash", "params": [] } ] })");
            (void)Load("asset://anim/c.behaviors.sdata", kAnimBehaviorSetType, R"({ "behaviors": [
                { "tag": "Anim.Idle", "kind": "cyclic" },
                { "tag": "anim.intent.dash", "kind": "one_shot", "root_motion": true } ] })");
            (void)Load("asset://anim/c.slots.sdata", kAnimSlotMapType, R"({ "rows": [
                { "id": "idle", "behavior": "Anim.Idle", "clip": "asset://anim/idle.sanim" },
                { "id": "dash", "behavior": "anim.intent.dash", "clip": "asset://anim/dash.sanim" } ] })");
            Rig = Load("asset://anim/c.rig.sdata", kAnimRigType, R"({
                "skeleton": "asset://anim/runner.sskel", "requests": "asset://anim/c.requests.sdata",
                "behaviors": [ "asset://anim/c.behaviors.sdata" ], "slot_maps": [ "asset://anim/c.slots.sdata" ],
                "layers": [ { "name": "anim.layer.base", "idle": "Anim.Idle" } ] })");
            EXPECT_TRUE(Bound(Rig).Valid) << Describe(Bound(Rig));

            Character = Entities.CreateEntity();
            Entities.AddComponent<LocalTransform>(
                Character, LocalTransform{ Transform3f{ Vec3d(0.0f, 1.5f, 0.0f), Quatf::Identity(), Vec3d::One() } });
            Entities.AddComponent<CharacterController>(Character, CharacterController{});
            Entities.AddComponent<CharacterMovement>(
                Character, CharacterMovement{ .Mode = Entities.GetResource<LocomotionModeRegistry>().FreeMode() });
            Entities.AddComponent(Character, AnimRig{ Rig });
            Entities.AddComponent(Character, AnimDrawnPoseConsumer{});
            Entities.AddComponent(Character, AnimDecisionLog{});
            Movers.Reconcile(Entities, Partitions());
        }

        // Animation decides what plays, then movement moves -- as the
        // schedule orders them.
        void Step()
        {
            const AnimTick tick = Now;
            Tick();
            Locomotion.Step(Entities, static_cast<float>(kTick));
            Jump.Step(Entities, static_cast<float>(kTick));
            Root.Step(Entities, tick, kTick);
            Composition.Step(Entities);
            Movers.Reconcile(Entities, Partitions());
            Movers.Drive(Entities, Partitions(), static_cast<float>(kTick));
            if (Poser != nullptr)
                Poser->Pose(Entities, tick, kTick);
        }

        void StepTo(AnimTick tick)
        {
            while (Now <= tick)
                Step();
        }

        AnimRequestResult Dash(AnimRequestLifetime lifetime = AnimRequestLifetime::Held)
        {
            AnimRequestDesc desc;
            desc.Source = Character;
            desc.Intent = Tag("anim.intent.dash");
            desc.Lifetime = lifetime;
            return IssueAnimRequest(Entities, Character, desc, Now);
        }

        [[nodiscard]] Vec3d Position() const
        {
            const World& reader = Entities;
            return reader.TryGet<LocalTransform>(Character)->Value.Position;
        }

        // What a replay restores and then steps from.
        struct Saved
        {
            LocalTransform Transform;
            KinematicState Kinematics;
            SupportState Support;
        };
        [[nodiscard]] Saved Save() const
        {
            const World& reader = Entities;
            return { *reader.TryGet<LocalTransform>(Character), *reader.TryGet<KinematicState>(Character),
                     *reader.TryGet<SupportState>(Character) };
        }
        void Restore(const Saved& saved)
        {
            *Entities.TryGet<LocalTransform>(Character) = saved.Transform;
            *Entities.TryGet<KinematicState>(Character) = saved.Kinematics;
            *Entities.TryGet<SupportState>(Character) = saved.Support;
            ASSERT_TRUE(Movers.RestorePosition(Entities, Character, saved.Transform.Value.Position));
        }
        // Animation, then the character stepped in its own time, as a dilated one is.
        void StepDilated()
        {
            const AnimTick tick = Now;
            Tick();
            StepScaledCharacterTick(Entities, &Movers, Character, MovementIntent{}, tick, static_cast<float>(kTick),
                                    ActorScaleOnTick(Entities, Character, tick));
        }

        void StepDilatedTo(AnimTick tick)
        {
            while (Now <= tick)
                StepDilated();
        }

        // Held by the character itself from the tick after now.
        void Dilate(double scale)
        {
            if (!Entities.HasComponent<ActorTimeLeases>(Character))
                Entities.AddComponent<ActorTimeLeases>(Character, ActorTimeLeases{});
            ASSERT_TRUE(AcquireActorTimeLease(*Entities.TryGet<ActorTimeLeases>(Character),
                                              LeaseOwner{ .Entity = Character },
                                              std::llround(scale * static_cast<double>(kActorTimeOne)), Now));
        }

        // Ticks `first`..`last` again through the replay kernel.
        void Replay(AnimTick first, AnimTick last)
        {
            for (AnimTick tick = first; tick <= last; ++tick)
                StepCharacterTick(Entities, &Movers, Character, MovementIntent{}, tick, static_cast<float>(kTick));
        }
    };
}

// Carried 3 m when nothing is in the way, and stopped by a wall when
// something is: root motion goes through the mover, not around it.
TEST(AnimRootMotion, ARequestDrivenMoveCollidesAgainstAWall)
{
    RootMotionFixture open(false);
    RootMotionFixture walled(true);
    for (RootMotionFixture* carried : { &open, &walled })
    {
        carried->StepTo(30);
        ASSERT_TRUE(carried->Dash().Accepted());
        carried->StepTo(120);
    }
    EXPECT_NEAR(open.Position().Z, -3.0f, 0.05f) << "carried as far as the curve goes, once";
    EXPECT_NEAR(open.Position().X, 0.0f, 1e-3f);
    EXPECT_GT(walled.Position().Z, -1.5f) << "not through the wall's face";
    EXPECT_LT(walled.Position().Z, -1.0f) << "and up against it";
}

// A clip that turns a quarter to the left in place and then walks a metre
// ends facing -X a metre along -X: the turn reaches the character, and the
// walk after it is read in the turned frame.
TEST(AnimRootMotion, ATurnTurnsTheCharacterAndWhatFollowsGoesTheNewWay)
{
    constexpr float quarter = 1.5707964f;
    RootMotionFixture carried(false, false,
                              AnimationRootCurve{ .TimesSeconds = { 0.0f, 0.5f, 1.0f },
                                                  .Values = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, quarter, -1.0f, 0.0f, quarter } });
    carried.StepTo(30);
    ASSERT_TRUE(carried.Dash().Accepted());
    carried.StepTo(120);
    EXPECT_NEAR(carried.Position().X, -1.0f, 0.02f);
    EXPECT_NEAR(carried.Position().Z, 0.0f, 0.02f);
    const Vec3d forward = static_cast<const World&>(carried.Entities)
                              .TryGet<LocalTransform>(carried.Character)
                              ->Value.Rotation.RotateVector(Vec3d{ 0.0f, 0.0f, -1.0f });
    EXPECT_NEAR(forward.X, -1.0f, 1e-3f) << "facing -X";
}

// Asking what carries the character moves nothing; only a tick through the
// mover does.
TEST(AnimRootMotion, SamplingNeverMovesACapsule)
{
    RootMotionFixture carried(false);
    carried.StepTo(30);
    ASSERT_TRUE(carried.Dash().Accepted());
    carried.StepTo(40);
    const Vec3d before = carried.Position();
    RootMotionSample sample;
    for (int i = 0; i < 10; ++i)
        ASSERT_TRUE(SampleAnimRootMotion(carried.Entities, carried.Character, 45, AnimRigFixture::kTick, sample));
    EXPECT_LT(sample.PlanarVelocity.Z, -1.0f) << "it is being carried";
    EXPECT_EQ(carried.Position(), before);
}

// The travel the pose gave up is the capsule's alone: the posed root stays
// where it stood while the character crosses 3 m, so what is drawn moves
// once, not twice.
TEST(AnimRootMotion, AStrippedPoseDoesNotDoubleApply)
{
    RootMotionFixture carried(false, true);
    carried.StepTo(30);
    ASSERT_TRUE(carried.Dash().Accepted());
    for (AnimTick tick : { 45u, 60u, 90u })
    {
        carried.StepTo(tick);
        const AnimPosePool::Slot* pose = carried.Entities.GetResource<AnimPosePool>().Find(
            carried.Entities.TryGet<AnimPoseState>(carried.Character)->Slot, carried.Character);
        ASSERT_NE(pose, nullptr);
        ASSERT_TRUE(pose->Simulated.HasCurrent);
        EXPECT_NEAR(pose->Simulated.Current[0].Position.Z, 0.0f, 1e-5f) << "tick " << tick;
    }
    EXPECT_NEAR(carried.Position().Z, -3.0f, 0.05f);
}

// A machine that never poses -- an authority at the timing tier -- is
// carried tick for tick as one that does.
TEST(AnimRootMotion, TimingAndFullAgreeOnDisplacement)
{
    RootMotionFixture timing(true, false);
    RootMotionFixture full(true, true);
    for (RootMotionFixture* carried : { &timing, &full })
    {
        carried->StepTo(30);
        ASSERT_TRUE(carried->Dash().Accepted());
    }
    for (AnimTick tick = 31; tick <= 120; ++tick)
    {
        timing.StepTo(tick);
        full.StepTo(tick);
        ASSERT_EQ(timing.Position(), full.Position()) << "tick " << tick;
    }
}

// Replaying ticks after the authority cancelled the move carries the
// character as the authority did: up to the cancel and no further.
TEST(AnimRootMotion, AReplayIsCarriedThroughACancel)
{
    // The authority's run: dash on 30, cancelled on 50.
    RootMotionFixture authority(false);
    authority.StepTo(29);
    const AnimRequestResult dash = authority.Dash();
    ASSERT_TRUE(dash.Accepted());
    authority.StepTo(49);
    ASSERT_TRUE(CancelAnimRequest(authority.Entities, authority.Character, dash.Id, AnimCancelReason::Released,
                                  authority.Now));
    authority.StepTo(80);

    // A client that did not hear of the cancel in time: carried to 80.
    RootMotionFixture client(false);
    client.StepTo(29);
    ASSERT_TRUE(client.Dash().Accepted());
    client.StepTo(39);
    const RootMotionFixture::Saved at39 = client.Save();
    client.StepTo(80);
    ASSERT_LT(client.Position().Z, authority.Position().Z - 0.5f) << "the client went further";

    // The correction: the authority's request set, and a replay from 40.
    *client.Entities.TryGet<AnimRequestSet>(client.Character) =
        *static_cast<const World&>(authority.Entities).TryGet<AnimRequestSet>(authority.Character);
    client.Restore(at39);
    client.Replay(40, 80);
    EXPECT_NEAR(client.Position().Z, authority.Position().Z, 1e-4f);
}

// A request whose start the authority corrected carries a replay from the
// corrected start.
TEST(AnimRootMotion, AReplayIsCarriedFromACorrectedStart)
{
    RootMotionFixture authority(false);
    authority.StepTo(34);
    ASSERT_TRUE(authority.Dash().Accepted());
    authority.StepTo(60);

    RootMotionFixture client(false);
    client.StepTo(29);
    ASSERT_TRUE(client.Dash().Accepted()) << "guessed five ticks early";
    const RootMotionFixture::Saved at29 = client.Save();
    client.StepTo(60);

    AnimRequestSet& requests = *client.Entities.TryGet<AnimRequestSet>(client.Character);
    requests.Records[0].StartTick = 35;
    client.Restore(at29);
    client.Replay(30, 60);
    EXPECT_NEAR(client.Position().Z, authority.Position().Z, 1e-4f);
}

// Through the schedule a game composes -- abilities, movement, then
// animation -- a dash reaches the motion request the mover reads.
// A machine presenting no pose still runs every stage root motion needs, and skips a
// cosmetic rig beside it.
TEST(AnimRootMotion, TheScheduledPipelineCarriesTheCharacter)
{
    RootMotionFixture carried(false);
    (void)carried.Load("asset://anim/prop.behaviors.sdata", kAnimBehaviorSetType,
                       R"({ "behaviors": [ { "tag": "Anim.Idle", "kind": "cyclic" } ] })");
    (void)carried.Load("asset://anim/prop.slots.sdata", kAnimSlotMapType,
                       R"({ "rows": [ { "id": "idle", "behavior": "Anim.Idle", "clip": "asset://anim/idle.sanim" } ] })");
    const DataAssetHandle propRig = carried.Load("asset://anim/prop.rig.sdata", kAnimRigType, R"({
        "behaviors": [ "asset://anim/prop.behaviors.sdata" ], "slot_maps": [ "asset://anim/prop.slots.sdata" ],
        "layers": [ { "name": "anim.layer.base", "idle": "Anim.Idle" } ] })");
    ASSERT_FALSE(carried.Bound(propRig).DrivesGameplay);
    ASSERT_TRUE(carried.Bound(carried.Rig).DrivesGameplay);
    const EntityId prop = carried.Entities.CreateEntity();
    carried.Entities.AddComponent(prop, AnimRig{ propRig });
    EngineConfig config;
    RuntimeFrameLoop runtime;
    DataAssetCache assets;
    EngineSchedule schedule;
    RegisterAbilityKitSystems(schedule);
    RegisterMovementSystems(schedule, assets);
    RegisterAnimationSystems(schedule, nullptr, AnimationHost{ .PresentsPose = false });
    schedule.Init();

    const auto run = [&](AnimTick tick) {
        FixedLogicContext context{
            .Config = config,
            .Runtime = runtime,
            .Time = FixedSimTime{ .DeltaSeconds = AnimRigFixture::kTick, .TickIndex = tick },
            .Entities = carried.Entities,
            .Partitions = Partitions(),
        };
        schedule.RunFixedLogic(context);
    };
    for (AnimTick tick = 0; tick < 5; ++tick)
        run(tick);
    AnimRequestDesc desc;
    desc.Source = carried.Character;
    desc.Intent = carried.Tag("anim.intent.dash");
    ASSERT_TRUE(IssueAnimRequest(carried.Entities, carried.Character, desc, 5).Accepted());
    run(5);
    run(6);
    const MotionRequest* request = static_cast<const World&>(carried.Entities).TryGet<MotionRequest>(carried.Character);
    ASSERT_NE(request, nullptr);
    EXPECT_NEAR(request->Velocity.Z, -3.0f, 1e-3f) << "3 m over a second, at the tick's rate";
    EXPECT_FALSE(carried.Playing(prop).Behavior.IsValid()) << "the cosmetic prop was never resolved";
}

// On a client the character it predicts is named on the command timeline: what the
// schedule plays and carries it by on a tick is the command of that name, while an
// entity it does not predict stays on the authority's estimated present.
TEST(AnimRootMotion, APredictedCharacterIsAnimatedAndCarriedOnItsCommandTimeline)
{
    constexpr std::int64_t kOffset = 100;
    constexpr std::int64_t kLead = 3;
    RootMotionFixture client(false);
    client.Entities.SetResource(SimulationAuthority{ .Authoritative = false, .TickOffset = kOffset });
    client.Entities.SetResource(
        PredictedSimulation{ .Entity = client.Character, .CommandTickOffset = kOffset + kLead });

    EngineConfig config;
    RuntimeFrameLoop runtime;
    DataAssetCache assets;
    EngineSchedule schedule;
    RegisterAbilityKitSystems(schedule);
    RegisterMovementSystems(schedule, assets);
    RegisterAnimationSystems(schedule, nullptr, AnimationHost{ .PresentsPose = false });
    schedule.Init();
    const auto run = [&](std::uint64_t local) {
        FixedLogicContext context{
            .Config = config,
            .Runtime = runtime,
            .Time = FixedSimTime{ .DeltaSeconds = AnimRigFixture::kTick, .TickIndex = local },
            .Entities = client.Entities,
            .Partitions = Partitions(),
        };
        schedule.RunFixedLogic(context);
    };
    for (std::uint64_t local = 0; local < 5; ++local)
        run(local);

    AnimRequestDesc desc;
    desc.Source = client.Character;
    desc.Intent = client.Tag("anim.intent.dash");
    const AnimRequestResult dash = RequestAnimation(client.Entities, client.Character, desc, 5);
    ASSERT_TRUE(dash.Accepted());
    run(5);

    const AnimTick command = 5 + kOffset + kLead;
    EXPECT_EQ(client.Playing(client.Character).StartTick, command);
    const MotionRequest* request = static_cast<const World&>(client.Entities).TryGet<MotionRequest>(client.Character);
    ASSERT_NE(request, nullptr);
    run(6);
    EXPECT_NEAR(request->Velocity.Z, -3.0f, 1e-3f) << "carried on the command's own tick";
    EXPECT_EQ(SimulationTickOf(client.Entities, client.Entities.CreateEntity(), 6), 6u + kOffset)
        << "anything else is on the authority's estimated present";
}

// A client runs its character on the command timeline, hears late that the
// authority cancelled the move, and replays its commands by their ticks: it ends
// where the authority's character is.
TEST(AnimRootMotion, APredictedReplayOnTheCommandTimelineEndsWhereTheAuthorityIs)
{
    constexpr AnimTick kCommand = 30;
    RootMotionFixture authority(false);
    authority.StepTo(kCommand - 1);
    const AnimRequestResult dash = authority.Dash();
    ASSERT_TRUE(dash.Accepted());
    authority.StepTo(kCommand + 19);
    ASSERT_TRUE(CancelAnimRequest(authority.Entities, authority.Character, dash.Id, AnimCancelReason::Released,
                                  authority.Now));
    authority.StepTo(kCommand + 60);

    // The client names its character's ticks as its commands: the dash it predicts
    // for command 30 starts on its tick 30, however far ahead of the authority it runs.
    RootMotionFixture client(false);
    client.Entities.SetResource(SimulationAuthority{ .Authoritative = false, .TickOffset = -3 });
    client.Entities.SetResource(PredictedSimulation{ .Entity = client.Character, .CommandTickOffset = 0 });
    client.StepTo(kCommand - 1);
    AnimRequestDesc desc;
    desc.Source = client.Character;
    desc.Intent = client.Tag("anim.intent.dash");
    ASSERT_TRUE(RequestAnimation(client.Entities, client.Character, desc, client.Now).Accepted());
    client.StepTo(kCommand + 9);
    const RootMotionFixture::Saved acknowledged = client.Save();
    client.StepTo(kCommand + 60);
    ASSERT_LT(client.Position().Z, authority.Position().Z - 0.5f) << "still carried past the cancel";

    // The authority's set arrives, and the unanswered commands replay by their ticks.
    *client.Entities.TryGet<AnimRequestSet>(client.Character) =
        *static_cast<const World&>(authority.Entities).TryGet<AnimRequestSet>(authority.Character);
    client.Restore(acknowledged);
    client.Replay(kCommand + 10, kCommand + 60);
    EXPECT_NEAR(client.Position().Z, authority.Position().Z, 1e-4f);
}

// What carries a character is timing two machines must share: a clip whose root
// curve goes elsewhere, or a behavior that stops carrying, is another identity.
TEST(AnimRootMotion, TheTimingIdentityIncludesWhatCarriesTheCharacter)
{
    RootMotionFixture straight(false);
    const std::uint64_t identity = straight.Bound(straight.Rig).TimingIdentity;

    AnimationRootCurve farther = RootMotionFixture::Straight();
    farther.Values[4] = -6.0f;
    RootMotionFixture longer(false, false, farther);
    EXPECT_NE(longer.Bound(longer.Rig).TimingIdentity, identity) << "the curve differs";

    straight.Reload("asset://anim/c.behaviors.sdata", kAnimBehaviorSetType, R"({ "behaviors": [
        { "tag": "Anim.Idle", "kind": "cyclic" },
        { "tag": "anim.intent.dash", "kind": "one_shot" } ] })");
    EXPECT_NE(straight.Bound(straight.Rig).TimingIdentity, identity) << "the behavior no longer carries";
}

namespace
{
    // The same move, chosen by a selector rule that reads the dash request.
    void SelectTheDash(RootMotionFixture& fx)
    {
        (void)fx.Load("asset://anim/c.selector.sdata", kAnimSelectorType, R"({ "rules": [
            { "name": "idle", "priority": 0, "enter": [], "behavior": "Anim.Idle" },
            { "name": "dash", "priority": 10, "enter": [ { "request": "anim.intent.dash" } ],
              "behavior": "anim.intent.dash" } ] })");
        fx.Reload("asset://anim/c.rig.sdata", kAnimRigType, R"({
            "skeleton": "asset://anim/runner.sskel", "requests": "asset://anim/c.requests.sdata",
            "behaviors": [ "asset://anim/c.behaviors.sdata" ], "slot_maps": [ "asset://anim/c.slots.sdata" ],
            "layers": [ { "name": "anim.layer.base", "selector": "asset://anim/c.selector.sdata",
                          "idle": "Anim.Idle" } ] })");
        ASSERT_TRUE(fx.Bound(fx.Rig).Valid) << AnimRigFixture::Describe(fx.Bound(fx.Rig));
    }
}

// On a selector's base layer, too, what carried the character on a replayed tick
// follows from the requests: a client that heard of a cancel late replays to
// where the authority stopped, not to what it had been playing.
TEST(AnimRootMotion, ASelectorLayersReplayIsCarriedThroughACancel)
{
    RootMotionFixture authority(false);
    SelectTheDash(authority);
    authority.StepTo(29);
    const AnimRequestResult dash = authority.Dash();
    ASSERT_TRUE(dash.Accepted());
    authority.StepTo(49);
    ASSERT_TRUE(CancelAnimRequest(authority.Entities, authority.Character, dash.Id, AnimCancelReason::Released,
                                  authority.Now));
    authority.StepTo(80);

    RootMotionFixture client(false);
    SelectTheDash(client);
    client.StepTo(29);
    ASSERT_TRUE(client.Dash().Accepted());
    client.StepTo(39);
    const RootMotionFixture::Saved at39 = client.Save();
    client.StepTo(80);
    ASSERT_LT(client.Position().Z, authority.Position().Z - 0.5f) << "the client went further";

    *client.Entities.TryGet<AnimRequestSet>(client.Character) =
        *static_cast<const World&>(authority.Entities).TryGet<AnimRequestSet>(authority.Character);
    client.Restore(at39);
    client.Replay(40, 80);
    EXPECT_NEAR(client.Position().Z, authority.Position().Z, 1e-4f);
}

// A change of the actor's scale carries the clip on from where it stood, at the new
// rate, as the same instance.
TEST(AnimRootMotion, AnimationReanchorsOnScaleChange)
{
    RootMotionFixture actor(false);
    actor.Tick(10);
    const AnimTick start = actor.Playing(actor.Character).Playback.StartTick;
    actor.Dilate(0.5);
    float previous = actor.Playing(actor.Character).TimeSeconds;
    for (AnimTick tick = 10; tick < 30; ++tick)
    {
        actor.Tick();
        const float now = actor.Playing(actor.Character).TimeSeconds;
        const double expected = AnimRigFixture::kTick * (tick == 10 ? 1.0 : 0.5);
        EXPECT_NEAR(now - previous, expected, 1e-6) << "tick " << tick;
        previous = now;
    }
    EXPECT_EQ(actor.Playing(actor.Character).Playback.StartTick, start) << "never a new instance";
}

// Slowed to half, the dash takes twice as long and carries the character as far.
TEST(AnimRootMotion, ASlowedCharacterIsCarriedTheWholeCurveInItsOwnTime)
{
    RootMotionFixture slowed(false);
    slowed.Dilate(0.5);
    slowed.StepDilatedTo(29);
    ASSERT_TRUE(slowed.Dash().Accepted());
    slowed.StepDilatedTo(29 + 60);
    EXPECT_NEAR(slowed.Position().Z, -1.5f, 0.1f) << "half the curve in a second of simulation";
    slowed.StepDilatedTo(29 + 160);
    EXPECT_NEAR(slowed.Position().Z, -3.0f, 0.05f) << "the whole curve, once";
}

// Hastened to double, the substeps share the tick's turn rather than each taking it.
TEST(AnimRootMotion, AHastenedCharacterTurnsAsFarAsTheCurve)
{
    constexpr float quarter = 1.5707964f;
    RootMotionFixture hastened(false, false,
                               AnimationRootCurve{ .TimesSeconds = { 0.0f, 0.5f, 1.0f },
                                                   .Values = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, quarter, -1.0f, 0.0f, quarter } });
    hastened.Dilate(2.0);
    hastened.StepDilatedTo(29);
    ASSERT_TRUE(hastened.Dash().Accepted());
    hastened.StepDilatedTo(29 + 45);
    EXPECT_NEAR(hastened.Position().X, -1.0f, 0.03f);
    EXPECT_NEAR(hastened.Position().Z, 0.0f, 0.03f);
    const Vec3d forward = static_cast<const World&>(hastened.Entities)
                              .TryGet<LocalTransform>(hastened.Character)
                              ->Value.Rotation.RotateVector(Vec3d{ 0.0f, 0.0f, -1.0f });
    EXPECT_NEAR(forward.X, -1.0f, 1e-3f) << "a quarter turn, not two";
}

// The clip's travel lies across the ground of whoever it carries, and its turn is about their up.
TEST(AnimRootMotion, OnAWallTheTravelLiesAlongTheWallAsItDoesAlongTheFloor)
{
    RootMotionFixture carried(false);
    carried.StepTo(30);
    ASSERT_TRUE(carried.Dash().Accepted());
    carried.StepTo(40);
    const auto sampled = [&] {
        RootMotionSample sample;
        EXPECT_TRUE(SampleAnimRootMotion(carried.Entities, carried.Character, 45, AnimRigFixture::kTick, sample));
        return sample;
    };
    const RootMotionSample floor = sampled();
    ASSERT_GT(floor.PlanarVelocity.Magnitude(), 1.0f);
    for (const TurnedUp& turn : TurnsOntoAnything())
    {
        SCOPED_TRACE(turn.Name);
        ASSERT_TRUE(SetGravityAndTurnBody(carried.Entities, carried.Character, turn.Rotation, { "test" }));
        const RootMotionSample wall = sampled();
        const GravityFrame frame = GravityFrameOf(carried.Entities, carried.Character);
        EXPECT_LT((wall.PlanarVelocity - FrameToWorld(frame, floor.PlanarVelocity)).Magnitude(), 1.0e-4f);
        EXPECT_NEAR(wall.PlanarVelocity.Dot(UpOf(frame)), 0.0f, 1.0e-4f);
        EXPECT_EQ(wall.TurnRadians, floor.TurnRadians);
    }
}
