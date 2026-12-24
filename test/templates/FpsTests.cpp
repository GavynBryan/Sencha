#include "TemplateModuleRun.h"

#include <anim/AnimContentSystem.h>
#include <app/LevelChange.h>
#include <save/SavedGames.h>
#include <anim/AnimFactProviders.h>
#include <camera/CameraExclusion.h>
#include <components/ActiveCameraService.h>
#include <components/CameraComponent.h>
#include <core/console/ConsoleRegistry.h>
#include <core/console/ConsoleService.h>
#include <controller/LocalLookFollowSystem.h>
#include <controller/LookOrientation.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <logic/CounterVocabulary.h>
#include <movement/LocomotionSystem.h>
#include <logic/Responses.h>
#include <logic/ResponsesSystem.h>
#include <movement/components/CharacterFacts.h>
#include <physics/components/Collider.h>
#include <net/NetOwnership.h>
#include <net/NetReplicationComponents.h>
#include <net/ReplicationChangeStore.h>
#include <net/ReplicationSnapshot.h>
#include <participant/LocalControl.h>
#include <participant/ParticipantControl.h>
#include <pawn/FirstPersonCameraSystem.h>
#include <pawn/PawnKit.h>
#include <pawn/PawnSteeringSystem.h>
#include <pawn/PawnStreamingSystem.h>
#include <world/GravityFrame.h>
#include <world/RuntimeWorld.h>
#include <world/identity/PersistentEntityIndex.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/relocation/Relocation.h>
#include <world/transform/TransformComponents.h>

#include <filesystem>
#include <optional>
#include <string_view>
#include <typeinfo>
#include <vector>

//=============================================================================
// The FPS template's composition, observed from inside a headless run: one
// participant with a body from the prefab, that body aimed and looked through
// from its camera child, and none of it replicated because nobody is hosting.
//=============================================================================
#if !defined(TEST_FPS_MODULE_PATH)
TEST(FpsTemplate, RequiresTheFpsModule)
{
    GTEST_SKIP() << "fps is not in SENCHA_BUILD_TEMPLATES";
}
#else
namespace
{
    struct FpsProbe
    {
        Engine* Host = nullptr;
        // The engine registers animation for every host, whatever it loads, and binds
        // the character facts movement provides.
        bool AnimationRegistered = false;
        bool MovementFactsBound = false;
        int Frames = 0;
        int Participants = 0;
        bool BodyAssigned = false;
        bool BodyAims = false;
        bool BodyReplicated = true;
        bool ParticipantReplicated = true;
        bool BodyTakesLocalLook = false;
        bool CameraIsBodysChild = false;
        bool CameraExcludesBody = false;
        bool Subject = false;
        bool LevelCollides = false;
        bool CrtSettings = true;

        void FrameUpdate(FrameUpdateContext& ctx)
        {
            AnimationRegistered = Host->Schedule().Has<AnimContentSystem>();
            const World& world = ctx.Entities;
            CrtSettings = Host->Console().Registry().FindCVar("render.crt.curvature") != nullptr;
            if (world.IsRegistered<Collider>())
                world.ForEachComponent<Collider>([&](EntityId, const Collider& collider) {
                    LevelCollides = LevelCollides || collider.Mesh.IsValid();
                });
            const AnimFactProviders* facts = world.TryGetResource<AnimFactProviders>();
            MovementFactsBound = facts != nullptr && facts->IndexOf("Speed") >= 0 && facts->IndexOf("Grounded") >= 0
                && facts->IndexOf("VerticalSpeed") >= 0;
            ++Frames;
            Participants = 0;
            EntityId participant;
            EntityId body;
            if (world.IsRegistered<ParticipantControl>())
            {
                world.ForEachComponent<ParticipantControl>(
                    [&](EntityId entity, const ParticipantControl& control) {
                        ++Participants;
                        participant = entity;
                        body = control.Body;
                    });
            }
            BodyAssigned = body.IsValid() && world.IsAlive(body);
            if (!BodyAssigned)
                return;

            BodyAims = world.HasComponent<LookOrientation>(body);
            BodyReplicated = world.HasComponent<NetReplicated>(body);
            ParticipantReplicated = world.HasComponent<NetReplicated>(participant);
            BodyTakesLocalLook = world.HasComponent<LocalLookControl>(body);
            Subject = LocalControlSubjectOf(world) == body;

            const ActiveCameraService* active = world.TryGetResource<ActiveCameraService>();
            const EntityId camera = active != nullptr ? active->GetActive() : EntityId{};
            if (!camera.IsValid() || !world.IsAlive(camera))
                return;
            const Parent* parent = world.TryGet<Parent>(camera);
            CameraIsBodysChild = parent != nullptr && parent->Entity == body
                              && world.HasComponent<CameraComponent>(camera);
            const CameraExclusion* exclusion = world.TryGet<CameraExclusion>(camera);
            CameraExcludesBody = exclusion != nullptr && exclusion->Excluded == body;
        }
    };
}

TEST(FpsTemplate, OnePlayerOneBodyLookedThroughFromInside)
{
    // Long enough for the prefab spawn to stage and land: it goes through the
    // async lane and settles a frame or two after the level attaches.
    TemplateModuleRun<FpsProbe> run(
        TEST_FPS_MODULE_PATH, SENCHA_REPO_ROOT "/templates/fps/assets",
        "levels/room_2", 240);
    ASSERT_TRUE(run.Loaded());
    ASSERT_EQ(run.Exit(), 0);

    const FpsProbe& seen = run.Seen();
    EXPECT_TRUE(seen.AnimationRegistered) << "every host animates whatever names a rig";
    EXPECT_TRUE(seen.MovementFactsBound) << "a rig reading the engine's facts reads movement";
    EXPECT_EQ(seen.Participants, 1) << "the player at this machine, and nobody else";
    ASSERT_TRUE(seen.BodyAssigned) << "the prefab pawn never landed";
    EXPECT_TRUE(seen.BodyAims) << "an FPS body carries the aim it is steered along";
    EXPECT_FALSE(seen.BodyReplicated) << "singleplayer: nothing is in the replicated table";
    EXPECT_FALSE(seen.ParticipantReplicated);
    EXPECT_TRUE(seen.Subject) << "this machine drives the body it was given";
    EXPECT_TRUE(seen.BodyTakesLocalLook) << "the driven body takes this machine's look input";
    EXPECT_TRUE(seen.CameraIsBodysChild) << "the view is the pawn prefab's camera child";
    EXPECT_TRUE(seen.CameraExcludesBody) << "looking out from inside the body excludes it";
    EXPECT_TRUE(seen.LevelCollides) << "the engine connects the level's collision; the game makes no call";
    EXPECT_FALSE(seen.CrtSettings) << "the CRT settings exist only in a game that asks for them";
}

// The kits the template composes, in the order a frame runs them: measured off
// the schedule's own timing, which lists each phase's systems as they ran.
namespace
{
    struct OrderProbe
    {
        Engine* Host = nullptr;
        int Frames = 0;
        std::vector<ScheduleSystemTiming> Ran;

        void FrameUpdate(FrameUpdateContext&)
        {
            ++Frames;
            if (Frames == 60)
                Host->Schedule().SetTimingEnabled(true);
            if (Frames == 200)
            {
                Ran = Host->Schedule().CollectTimings();
                Host->Schedule().SetTimingEnabled(false);
            }
        }

        template <typename T>
        [[nodiscard]] int PlaceOf(std::string_view phase) const
        {
            int place = 0;
            for (const ScheduleSystemTiming& timing : Ran)
            {
                if (timing.Phase == nullptr || phase != timing.Phase)
                    continue;
                if (std::string_view(timing.System) == typeid(T).name())
                    return place;
                ++place;
            }
            return -1;
        }
    };
}

TEST(FpsTemplate, AFrameRunsTheKitsInOrder)
{
    TemplateModuleRun<OrderProbe> run(
        TEST_FPS_MODULE_PATH, SENCHA_REPO_ROOT "/templates/fps/assets",
        "levels/room_2", 240);
    ASSERT_TRUE(run.Loaded());
    ASSERT_EQ(run.Exit(), 0);
    const OrderProbe& seen = run.Seen();

    const int streaming = seen.PlaceOf<PawnStreamingSystem>("FixedLogic");
    const int steering = seen.PlaceOf<PawnSteeringSystem>("FixedLogic");
    const int locomotion = seen.PlaceOf<LocomotionSystem>("FixedLogic");
    ASSERT_GE(streaming, 0);
    ASSERT_GE(steering, 0);
    ASSERT_GE(locomotion, 0);
    EXPECT_LT(streaming, locomotion) << "a held-back pawn is placed before it moves";
    EXPECT_LT(steering, locomotion) << "movement runs on this tick's steering";

    const int settlement = seen.PlaceOf<PawnSettlementSystem>("FrameUpdate");
    const int follow = seen.PlaceOf<LocalLookFollowSystem>("FrameUpdate");
    const int camera = seen.PlaceOf<FirstPersonCameraSystem>("FrameUpdate");
    ASSERT_GE(settlement, 0);
    ASSERT_GE(follow, 0);
    ASSERT_GE(camera, 0);
    EXPECT_LT(settlement, follow) << "a body that landed takes look input in the frame it lands";
    EXPECT_LT(follow, camera) << "the camera presents the body that takes the look";
}

// What it costs to tell a peer that the template's own character is there, as a host would.
namespace
{
    struct IntroductionCostProbe
    {
        Engine* Host = nullptr;
        int Frames = 0;
        std::size_t OwnerBits = 0;
        std::size_t ObserverBits = 0;
        std::size_t ObserverBitsOnAWall = 0;

        void FrameUpdate(FrameUpdateContext& ctx)
        {
            if (++Frames != 200)
                return;
            World& world = ctx.Entities;
            const EntityId body = LocalControlSubjectOf(world);
            ASSERT_TRUE(world.IsAlive(body));
            constexpr std::uint32_t kOwner = 5;
            NetSetOwner(world, body, PeerId{ kOwner });
            if (!world.HasComponent<NetReplicated>(body))
                world.AddComponent<NetReplicated>(body, NetReplicated{});
            OwnerBits = IntroductionBits(world, kOwner);
            ObserverBits = IntroductionBits(world, kOwner + 1);
            ASSERT_TRUE(SetGravityFrame(world, body, Quatf::FromPitchYawRollDegrees(Vec3d(90.0f, 21.0f, 0.0f)), { "test" }));
            ObserverBitsOnAWall = IntroductionBits(world, kOwner + 1);
        }

        [[nodiscard]] std::size_t IntroductionBits(World& world, std::uint32_t viewer) const
        {
            ReplicationAuthorityIdentity identity;
            ReplicationChangeStore changes;
            changes.Update(world, Host->ReplicatedComponents(), identity, 1);
            ReplicationPeerState peer;
            std::vector<std::byte> bytes(64 * 1024);
            SnapshotWriteRequest write;
            write.Changes = &changes;
            write.Layout = &Host->ReplicatedComponents();
            write.Peer = &peer;
            write.OwnerPeer = viewer;
            write.Tick = 1;
            write.Sequence = peer.NextSnapshotSequence();
            const SnapshotWriteResult written = ReplicationWriteSnapshot(write, bytes);
            EXPECT_TRUE(written.Ok);
            EXPECT_EQ(written.EntitiesWritten, 1u);
            return written.SeedingBits;
        }
    };
}

TEST(FpsTemplate, IntroducingACharacterCarriesItsGravityOnlyWhenThatIsNotTheWorlds)
{
    TemplateModuleRun<IntroductionCostProbe> run(
        TEST_FPS_MODULE_PATH, SENCHA_REPO_ROOT "/templates/fps/assets",
        "levels/room_2", 240);
    ASSERT_TRUE(run.Loaded());
    ASSERT_EQ(run.Exit(), 0);
    const IntroductionCostProbe& seen = run.Seen();
    RecordProperty("owner_bits", static_cast<int>(seen.OwnerBits));
    RecordProperty("observer_bits", static_cast<int>(seen.ObserverBits));
    ASSERT_GT(seen.ObserverBits, 0u);
    EXPECT_EQ(seen.ObserverBitsOnAWall - seen.ObserverBits, 8 * sizeof(GravityFrame));
}

// A bumper authored in Kyusu and cooked like any level: an invisible trigger
// volume under the player start whose sequence launches whoever lands on it.
// Nothing in the template or the engine names bumpers.
namespace
{
    struct BumperProbe
    {
        Engine* Host = nullptr;
        bool SensorCooked = false;
        float HighestRise = 0.0f;
        std::uint64_t Activations = 0;

        void FrameUpdate(FrameUpdateContext& ctx)
        {
            const World& world = ctx.Entities;
            if (world.IsRegistered<Responses>() && world.IsRegistered<Collider>())
                world.ForEachComponent<Responses>([&](EntityId entity, const Responses&) {
                    const Collider* collider = world.TryGet<Collider>(entity);
                    SensorCooked = SensorCooked || (collider != nullptr && collider->IsTrigger);
                });
            if (world.IsRegistered<ParticipantControl>() && world.IsRegistered<KinematicState>())
                world.ForEachComponent<ParticipantControl>([&](EntityId, const ParticipantControl& control) {
                    if (const KinematicState* motion = world.IsAlive(control.Body)
                            ? world.TryGet<KinematicState>(control.Body)
                            : nullptr)
                        HighestRise = std::max(HighestRise, motion->Velocity.Y);
                });
            if (const ResponsesSystem* triggers = Host->Schedule().Get<ResponsesSystem>())
                Activations = triggers->Stats().Activations;
        }
    };
}

TEST(FpsTemplate, ABumperAuthoredAsATriggerVolumeLaunchesThePawnThatLandsOnIt)
{
    TemplateModuleRun<BumperProbe> run(
        TEST_FPS_MODULE_PATH, SENCHA_REPO_ROOT "/templates/fps/assets",
        "levels/bumper", 240);
    ASSERT_TRUE(run.Loaded());
    ASSERT_EQ(run.Exit(), 0);

    const BumperProbe& seen = run.Seen();
    EXPECT_TRUE(seen.SensorCooked) << "the trigger volume did not cook to a sensor";
    EXPECT_GE(seen.Activations, 1u) << "the pawn landed on the bumper and nothing activated";
    EXPECT_GT(seen.HighestRise, 6.0f) << "the pawn was never launched";
}

// The same level loaded again through the engine's level change: the player
// keeps their participant and is given a new body, and what the level lost
// before the change is authored again after it.
namespace
{
    struct LevelChangeProbe
    {
        Engine* Host = nullptr;
        int Frames = 0;
        EntityId Participant;
        EntityId BodyBefore;
        EntityId BodyAfter;
        std::size_t AuthoredBefore = 0;
        std::size_t AuthoredAfter = 0;
        LevelChangeAdmission Admission = LevelChangeAdmission::Busy;
        LevelChangeStatus StatusOnRequest = LevelChangeStatus::Idle;
        std::vector<LevelChangeStatus> Seen;

        static std::size_t Authored(const World& world)
        {
            std::size_t count = 0;
            if (world.IsRegistered<PersistentIdComponent>())
                world.ForEachComponent<PersistentIdComponent>([&](EntityId, const PersistentIdComponent&) { ++count; });
            return count;
        }

        void FrameUpdate(FrameUpdateContext& ctx)
        {
            World& world = ctx.Entities;
            ++Frames;
            const LevelChangeStatus status = Host->LevelChanges().Status();

            EntityId participant;
            EntityId body;
            world.ForEachComponent<ParticipantControl>([&](EntityId entity, const ParticipantControl& control) {
                participant = entity;
                body = control.Body;
            });

            if (Frames == 120)
            {
                Participant = participant;
                BodyBefore = body;
                AuthoredBefore = Authored(world);
                EntityId lost;
                world.ForEachComponent<PersistentIdComponent>([&](EntityId entity, const PersistentIdComponent&) {
                    if (!lost.IsValid() && entity != body)
                        lost = entity;
                });
                if (lost.IsValid())
                    world.DestroyEntity(lost);
                Admission = Host->LevelChanges().Request(
                    LevelChangeRequest::Travel({ .Kind = LevelKind::Scene, .Name = "levels/room_2" }, LevelMemory::Authored));
                StatusOnRequest = Host->LevelChanges().Status();
            }
            if (Frames > 120 && (Seen.empty() || Seen.back() != status))
                Seen.push_back(status);
            if (Frames > 120 && status == LevelChangeStatus::BodiesRestored && !BodyAfter.IsValid())
            {
                BodyAfter = body;
                AuthoredAfter = Authored(world);
            }
        }
    };
}

TEST(FpsTemplate, AChangeToTheSameLevelGivesThePlayerAFreshBodyAndAuthoredContentBack)
{
    TemplateModuleRun<LevelChangeProbe> run(
        TEST_FPS_MODULE_PATH, SENCHA_REPO_ROOT "/templates/fps/assets",
        "levels/room_2", 480);
    ASSERT_TRUE(run.Loaded());
    ASSERT_EQ(run.Exit(), 0);

    const LevelChangeProbe& seen = run.Seen();
    ASSERT_EQ(seen.Admission, LevelChangeAdmission::Accepted);
    ASSERT_TRUE(seen.BodyBefore.IsValid()) << "no body to let go of by frame 120";
    EXPECT_EQ(seen.StatusOnRequest, LevelChangeStatus::Pending) << "carried out before the phase it waits for";
    const std::vector<LevelChangeStatus> expected{ LevelChangeStatus::Loading, LevelChangeStatus::Resident,
                                                   LevelChangeStatus::BodiesRestored };
    EXPECT_EQ(seen.Seen, expected);
    EXPECT_TRUE(seen.BodyAfter.IsValid());
    EXPECT_NE(seen.BodyAfter, seen.BodyBefore) << "the old body was kept";
    EXPECT_EQ(seen.AuthoredAfter, seen.AuthoredBefore) << "what the level lost stayed lost";
}

// A save written in one run is restored in the next, as after the process was
// killed: what the level lost before the save stays lost, and what it lost
// after comes back.
namespace
{
    const std::filesystem::path kSavesRoot = std::filesystem::temp_directory_path() / "sencha_fps_saves";
    // The first run's loss, read by the second run's probe.
    PersistentEntityId LostBeforeTheSave;

    EntityId AuthoredOtherThan(World& world, EntityId body, PersistentEntityId skip = {})
    {
        EntityId found;
        world.ForEachComponent<PersistentIdComponent>([&](EntityId entity, const PersistentIdComponent& id) {
            if (!found.IsValid() && entity != body && id.Id != skip)
                found = entity;
        });
        return found;
    }

    struct SaveProbe
    {
        Engine* Host = nullptr;
        int Frames = 0;
        PersistentEntityId Lost;
        SaveAdmission Admission = SaveAdmission::Busy;
        SaveStatus Status = SaveStatus::Idle;

        void FrameUpdate(FrameUpdateContext& ctx)
        {
            World& world = ctx.Entities;
            if (++Frames == 120)
            {
                const EntityId lost = AuthoredOtherThan(world, LocalControlSubjectOf(world));
                Lost = world.TryGet<PersistentIdComponent>(lost)->Id;
                world.DestroyEntity(lost);
                Admission = Host->Saves().RequestWrite();
            }
            Status = Host->Saves().WriteStatus();
        }
    };

    struct RestoreProbe
    {
        Engine* Host = nullptr;
        int Frames = 0;
        PersistentEntityId LostAfterSave;
        SaveAdmission Admission = SaveAdmission::Busy;
        bool Restored = false;
        bool LostStaysLost = false;
        bool LostAfterSaveIsBack = false;

        void FrameUpdate(FrameUpdateContext& ctx)
        {
            World& world = ctx.Entities;
            const PersistentEntityIndex& index = world.GetResource<PersistentEntityIndex>();
            if (++Frames == 120)
            {
                const EntityId later = AuthoredOtherThan(world, LocalControlSubjectOf(world), LostBeforeTheSave);
                LostAfterSave = world.TryGet<PersistentIdComponent>(later)->Id;
                world.DestroyEntity(later);
                Admission = Host->Saves().RequestRestore();
            }
            if (!Restored && Frames > 120 && Host->Saves().RestoreStatus() == RestoreProgress::BodiesRestored)
            {
                Restored = true;
                LostStaysLost = !index.TryResolve(LostBeforeTheSave).IsValid();
                LostAfterSaveIsBack = index.TryResolve(LostAfterSave).IsValid();
            }
        }
    };
}

TEST(FpsTemplate, ASaveWrittenInOneRunIsRestoredInTheNext)
{
    std::filesystem::remove_all(kSavesRoot);
    const auto savesHere = [](EngineConfig& config) { config.Runtime.SavesRoot = kSavesRoot.string(); };

    {
        TemplateModuleRun<SaveProbe> run(TEST_FPS_MODULE_PATH, SENCHA_REPO_ROOT "/templates/fps/assets",
                                         "levels/bumper", 240, savesHere);
        ASSERT_TRUE(run.Loaded());
        ASSERT_EQ(run.Exit(), 0);
        ASSERT_EQ(run.Seen().Admission, SaveAdmission::Accepted);
        ASSERT_EQ(run.Seen().Status, SaveStatus::Done) << "the save never reached the disk";
        LostBeforeTheSave = run.Seen().Lost;
    }

    TemplateModuleRun<RestoreProbe> run(TEST_FPS_MODULE_PATH, SENCHA_REPO_ROOT "/templates/fps/assets",
                                        "levels/bumper", 480, savesHere);
    ASSERT_TRUE(run.Loaded());
    ASSERT_EQ(run.Exit(), 0);
    const RestoreProbe& seen = run.Seen();
    ASSERT_EQ(seen.Admission, SaveAdmission::Accepted);
    ASSERT_TRUE(seen.Restored) << "the restore's level change never gave the player a body";
    EXPECT_TRUE(seen.LostStaysLost) << "what was lost before the save came back";
    EXPECT_TRUE(seen.LostAfterSaveIsBack) << "what was lost after the save stayed lost";
    std::filesystem::remove_all(kSavesRoot);
}

// The player's body comes back from a save in a fresh run: where it stood, the
// tag it was given, the counter it holds, and the persistent id that counter
// gave it by naming it as its holder.
namespace
{
    const std::filesystem::path kBodySavesRoot = std::filesystem::temp_directory_path() / "sencha_fps_body_saves";
    constexpr Vec3d kMovedTo{ 3.0, 1.0, 2.0 };
    PersistentEntityId GivenBodyId;
    PersistentEntityId SavedBodyId;
    Vec3d SavedBodyAt = Vec3d::Zero();

    struct BodySaveProbe
    {
        Engine* Host = nullptr;
        int Frames = 0;
        SaveStatus Status = SaveStatus::Idle;
        bool Captured = false;

        void FrameUpdate(FrameUpdateContext& ctx)
        {
            World& world = ctx.Entities;
            const EntityId body = LocalControlSubjectOf(world);
            if (++Frames == 120)
            {
                GameplayTagRegistry& tags = world.GetResource<GameplayTagRegistry>();
                world.TryGet<GameplayTagContainer>(body)->GrantBaseline(*tags.RegisterTag("test.saved"));
                (void)PlaceEntity(world, body, kMovedTo);
                (void)WriteCounter(world, *tags.RegisterTag("test.held"), body, 2);
                if (const PersistentIdComponent* id = world.TryGet<PersistentIdComponent>(body))
                    GivenBodyId = id->Id;
                (void)Host->Saves().RequestWrite();
            }
            Status = Host->Saves().WriteStatus();
            if (!Captured && Frames > 120 && Status != SaveStatus::Pending)
            {
                Captured = true;
                SavedBodyAt = world.TryGet<LocalTransform>(body)->Value.Position;
                if (const PersistentIdComponent* id = world.TryGet<PersistentIdComponent>(body))
                    SavedBodyId = id->Id;
            }
        }
    };

    struct BodyRestoreProbe
    {
        Engine* Host = nullptr;
        int Frames = 0;
        bool Restored = false;
        bool Tagged = false;
        std::optional<std::int32_t> Held;
        PersistentEntityId Id;
        Vec3d At = Vec3d::Zero();

        void FrameUpdate(FrameUpdateContext& ctx)
        {
            World& world = ctx.Entities;
            if (++Frames == 1)
            {
                (void)world.GetResource<GameplayTagRegistry>().RegisterTag("test.saved");
                (void)world.GetResource<GameplayTagRegistry>().RegisterTag("test.held");
            }
            if (Frames == 60)
                (void)Host->Saves().RequestRestore();
            if (Restored || Frames <= 60 || Host->Saves().RestoreStatus() != RestoreProgress::BodiesRestored)
                return;
            Restored = true;
            const EntityId body = LocalControlSubjectOf(world);
            const auto tag = world.GetResource<GameplayTagRegistry>().FindTag("test.saved");
            const GameplayTagContainer* tags = world.TryGet<GameplayTagContainer>(body);
            Tagged = tag.IsValid() && tags != nullptr && tags->BaselineCount(tag) > 0;
            Held = CounterValue(world, world.GetResource<GameplayTagRegistry>().FindTag("test.held"), body);
            if (const PersistentIdComponent* id = world.TryGet<PersistentIdComponent>(body))
                Id = id->Id;
            At = world.TryGet<LocalTransform>(body)->Value.Position;
        }
    };
}

TEST(FpsTemplate, ThePlayersBodyComesBackFromASaveInTheNextRun)
{
    std::filesystem::remove_all(kBodySavesRoot);
    const auto savesHere = [](EngineConfig& config) { config.Runtime.SavesRoot = kBodySavesRoot.string(); };
    {
        TemplateModuleRun<BodySaveProbe> run(TEST_FPS_MODULE_PATH, SENCHA_REPO_ROOT "/templates/fps/assets",
                                             "levels/room_2", 240, savesHere);
        ASSERT_TRUE(run.Loaded());
        ASSERT_EQ(run.Exit(), 0);
        ASSERT_EQ(run.Seen().Status, SaveStatus::Done);
        ASSERT_TRUE(GivenBodyId.IsValid()) << "holding a counter gave the body no persistent id";
        ASSERT_EQ(SavedBodyId, GivenBodyId) << "saving changed the id the body was given";
    }
    TemplateModuleRun<BodyRestoreProbe> run(TEST_FPS_MODULE_PATH, SENCHA_REPO_ROOT "/templates/fps/assets",
                                            "levels/room_2", 360, savesHere);
    ASSERT_TRUE(run.Loaded());
    ASSERT_EQ(run.Exit(), 0);
    const BodyRestoreProbe& seen = run.Seen();
    ASSERT_TRUE(seen.Restored);
    EXPECT_TRUE(seen.Tagged) << "the baseline tag given before the save was lost";
    EXPECT_EQ(seen.Id, GivenBodyId) << "the body came back under another identity";
    EXPECT_EQ(seen.Held, 2) << "the counter the body held did not come back to it";
    EXPECT_NEAR(seen.At.X, SavedBodyAt.X, 0.5);
    EXPECT_NEAR(seen.At.Z, SavedBodyAt.Z, 0.5);
    std::filesystem::remove_all(kBodySavesRoot);
}
#endif
