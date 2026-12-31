// A view model: the item a first-person holder wears, shown before the eye as their
// body's stand-in, placed as the player's setting says, and taken away when it is
// no longer worn, seen from inside, or held while seated.

#include "AttachmentFixture.h"

#include <app/GameContexts.h>
#include <assets/data/DataType.h>
#include <camera/CameraExclusion.h>
#include <camera/CameraSubject.h>
#include <components/ActiveCameraService.h>
#include <core/config/EngineConfig.h>
#include <core/console/ConsoleRegistry.h>
#include <core/hash/Fnv1a.h>
#include <ecs/StoragePartitionSet.h>
#include <equipment/EquipmentComponents.h>
#include <input/InputFrame.h>
#include <inventory/ItemDefinitionData.h>
#include <presentation/BodyStandIn.h>
#include <render/skinned_mesh/SkinnedMeshComponent.h>
#include <runtime/RuntimeFrameLoop.h>
#include <seat/Seat.h>
#include <view_model/ViewModelDefinition.h>
#include <view_model/ViewModelSystem.h>
#include <world/transform/PresentationOffset.h>

#include <gtest/gtest.h>

#include <format>
#include <string>

namespace
{
    constexpr const char* kModel = "asset://view_models/rifle.sdata";
    constexpr const char* kItem = "asset://items/rifle.sdata";

    std::string ModelJson(std::string_view rightHandOffset = "[0.2, -0.2, -0.3]", bool shownSeated = false)
    {
        return std::format(R"({{ "mesh": "asset://meshes/rifle.skmesh", "materials": [ "asset://materials/prop.smat" ],
            "rig": "{}", "shown_seated": {},
            "placements": [ {{ "name": "centered", "offset": [0, -0.2, -0.3] }},
                            {{ "name": "right_hand", "offset": {}, "rotation": [0, 180, 0], "scale": 0.5 }} ] }})",
                           attach_test::kRig, shownSeated ? "true" : "false", rightHandOffset);
    }

    struct ViewModelFixture : attach_test::AttachFixture
    {
        CountedPathStore SkinnedMeshes{ AssetType::SkinnedMesh };
        ConsoleRegistry Console;
        EngineConfig Config;
        RuntimeFrameLoop Runtime;
        InputFrame Input;
        std::optional<ViewModelSystem> System;
        std::uint64_t Mesh = 0;
        EntityId Camera;
        ItemId Rifle;

        static void RegisterViewing(World& world)
        {
            world.RegisterComponent<SkinnedMeshComponent>();
            world.RegisterComponent<CameraSubject>();
            world.RegisterComponent<CameraExclusion>();
            world.RegisterComponent<EquipmentState>();
            world.RegisterComponent<SeatOccupancy>();
        }

        ViewModelFixture()
            : AttachFixture(true, &RegisterViewing)
        {
            (void)RegisterDataType<ViewModelDefinition>(Types, Schemas);
            Entities.GetResource<AssetStoreTable>().Add(AssetType::SkinnedMesh, AssetArity::Single, SkinnedMeshes);
            Entities.AddResource<ActiveCameraService>();
            Entities.AddResource<ItemRegistry>();
            Mesh = SkinnedMeshes.Add("asset://meshes/rifle.skmesh");
            (void)Load(kModel, kViewModelType, ModelJson());
            Rifle = Entities.GetResource<ItemRegistry>().Define(kItem, ItemDefinition{ .ViewModel = kModel });

            Camera = Entities.CreateEntity(attach_test::kZone);
            (void)ComponentStorageTraits<LocalTransform>::Add(Entities, Camera, LocalTransform{});
            Entities.AddComponent<Parent>(Camera, Parent{ Body });
            Entities.AddComponent<CameraSubject>(Camera, CameraSubject{ Body });
            Entities.AddComponent<CameraExclusion>(Camera, CameraExclusion{ Body });
            Entities.GetResource<ActiveCameraService>().SetActive(Camera);

            RegisterViewModelSettings(Console);
            System.emplace(Data, Materials, Sets, &Console);
        }

        void Wear(std::vector<ItemId> items, std::uint32_t mode = 0)
        {
            EquipmentRecordList worn{ .Layout = {}, .NextKey = 1, .Records = {} };
            for (const ItemId item : items)
            {
                EquipmentRecord record;
                record.Key = worn.NextKey++;
                record.Definition = item;
                record.Mode = mode;
                worn.Records.push_back(record);
            }
            SetEquipment(Entities, Body, worn);
        }

        // The colour its first material slot is drawn with now.
        [[nodiscard]] Vec4 Drawn() const
        {
            const World& reader = Entities;
            const MaterialSetHandle set = reader.TryGet<SkinnedMeshComponent>(Shown())->Materials;
            return Materials.Get(Sets.Get(set)->front())->BaseColor;
        }

        void Frame()
        {
            const StoragePartitionSet partitions;
            FrameUpdateContext ctx{ .Config = Config, .Runtime = Runtime, .Input = Input, .WallDeltaSeconds = 0.016,
                                    .Presentation = {}, .Entities = Entities, .Partitions = partitions };
            System->FrameUpdate(ctx);
        }

        void Choose(std::string placement)
        {
            ASSERT_TRUE(Console.SetCVar(kViewModelPlacementCVar, placement, {}, ConsolePhase::EngineReady).Succeeded());
        }

        [[nodiscard]] EntityId Shown() const { return ViewModelShown(Entities).Entity; }

        [[nodiscard]] EntityId StandIn() const
        {
            const World& reader = Entities;
            const BodyStandIn* standIn = reader.TryGet<BodyStandIn>(Body);
            return standIn != nullptr ? standIn->Entity : EntityId{};
        }
    };
}

TEST(ViewModel, TheWornItemsModelIsShownBeforeTheEyeAsTheHoldersStandIn)
{
    ViewModelFixture fx;
    fx.Frame();
    EXPECT_FALSE(fx.Shown().IsValid()) << "nothing is worn";

    fx.Wear({ fx.Rifle });
    fx.Frame();
    const ShownViewModel shown = ViewModelShown(fx.Entities);
    ASSERT_TRUE(shown.Entity.IsValid());
    EXPECT_EQ(shown.Holder, fx.Body);
    EXPECT_EQ(shown.Camera, fx.Camera);
    EXPECT_EQ(shown.Item, fx.Rifle);
    EXPECT_EQ(fx.StandIn(), shown.Entity) << "its rig answers for the holder's sockets";

    const World& reader = fx.Entities;
    EXPECT_EQ(reader.TryGet<Parent>(shown.Entity)->Entity, fx.Camera);
    EXPECT_EQ(reader.GetEntityPartition(shown.Entity), attach_test::kZone);
    EXPECT_TRUE(reader.HasComponent<InheritsPresentationOffset>(shown.Entity))
        << "a camera kick moves it with the view";
    const SkinnedMeshComponent* mesh = reader.TryGet<SkinnedMeshComponent>(shown.Entity);
    ASSERT_NE(mesh, nullptr);
    EXPECT_EQ(mesh->Mesh.ToToken(), fx.Mesh);
    EXPECT_TRUE(mesh->Materials.IsValid());
    EXPECT_EQ(fx.SkinnedMeshes.Count(fx.Mesh), 1)
        << "the component holds the mesh, and nothing else is left holding it";
    EXPECT_EQ(reader.TryGet<AnimRig>(shown.Entity)->Rig, fx.RigHandle);
    EXPECT_EQ(reader.TryGet<AnimFactSubject>(shown.Entity)->Subject, fx.Body) << "its rig reads the holder's facts";
    EXPECT_EQ(fx.Local(shown.Entity).Position, Vec3d(0.0f, -0.2f, -0.3f)) << "held the first way";

    fx.Frame();
    EXPECT_EQ(fx.Shown(), shown.Entity) << "a model still wanted is kept";
}

TEST(ViewModel, ThePlacementSettingPicksAPlacementByNameAndAnUnknownNameTheFirst)
{
    ViewModelFixture fx;
    fx.Wear({ fx.Rifle });
    fx.Choose("right_hand");
    fx.Frame();
    const Transform3f& held = fx.Local(fx.Shown());
    EXPECT_EQ(held.Position, Vec3d(0.2f, -0.2f, -0.3f));
    EXPECT_NEAR(held.Rotation.RotateVector(Vec3d::Forward()).Z, -Vec3d::Forward().Z, 1e-5f) << "turned about";
    EXPECT_FLOAT_EQ(held.Scale.X, 0.5f);

    fx.Choose("left_hand");
    fx.Frame();
    EXPECT_EQ(fx.Local(fx.Shown()).Position, Vec3d(0.0f, -0.2f, -0.3f))
        << "a name the model lacks holds it the first way";
}

TEST(ViewModel, TakingTheItemOffTakesTheModelAndTheStandInAway)
{
    ViewModelFixture fx;
    const ItemId plain = fx.Entities.GetResource<ItemRegistry>().Define("asset://items/ring.sdata", ItemDefinition{});
    fx.Wear({ plain, fx.Rifle });
    fx.Frame();
    const EntityId model = fx.Shown();
    ASSERT_TRUE(model.IsValid()) << "the first worn item with a view model is shown";

    fx.Wear({ plain });
    fx.Frame();
    EXPECT_FALSE(fx.Entities.IsAlive(model));
    EXPECT_FALSE(fx.Shown().IsValid());
    EXPECT_FALSE(fx.Entities.HasComponent<BodyStandIn>(fx.Body)) << "the body answers for its sockets again";
}

TEST(ViewModel, OnlyACameraLookingOutFromInsideItsSubjectShowsOne)
{
    ViewModelFixture fx;
    fx.Wear({ fx.Rifle });
    fx.Frame();
    ASSERT_TRUE(fx.Shown().IsValid());

    fx.Entities.RemoveComponent<CameraExclusion>(fx.Camera);
    fx.Frame();
    EXPECT_FALSE(fx.Shown().IsValid()) << "a camera that draws its subject, as an orbit camera does, shows the body";
    EXPECT_FALSE(fx.Entities.HasComponent<BodyStandIn>(fx.Body));

    fx.Entities.AddComponent<CameraExclusion>(fx.Camera, CameraExclusion{ fx.Body });
    fx.Frame();
    EXPECT_TRUE(fx.Shown().IsValid());
    fx.Entities.GetResource<ActiveCameraService>().SetActive({});
    fx.Frame();
    EXPECT_FALSE(fx.Shown().IsValid()) << "no camera, no view";
}

TEST(ViewModel, ASeatedHolderShowsNoneUnlessTheModelIsShownSeated)
{
    ViewModelFixture fx;
    fx.Wear({ fx.Rifle });
    const EntityId seat = fx.Entities.CreateEntity(attach_test::kZone);
    fx.Entities.AddComponent<SeatOccupancy>(fx.Body, SeatOccupancy{ .Seat = { .Entity = seat, .Target = {} } });
    fx.Frame();
    EXPECT_FALSE(fx.Shown().IsValid()) << "a driver's hands are on the wheel";

    fx.Reload(kModel, kViewModelType, ModelJson("[0.2, -0.2, -0.3]", true));
    fx.Frame();
    EXPECT_TRUE(fx.Shown().IsValid()) << "a gunner keeps their weapon";
}

TEST(ViewModel, AReloadedModelIsShownAnew)
{
    ViewModelFixture fx;
    fx.Wear({ fx.Rifle });
    fx.Choose("right_hand");
    fx.Frame();
    const EntityId before = fx.Shown();

    fx.Reload(kModel, kViewModelType, ModelJson("[0.3, -0.1, -0.4]"));
    fx.Frame();
    EXPECT_FALSE(fx.Entities.IsAlive(before));
    ASSERT_TRUE(fx.Shown().IsValid());
    EXPECT_EQ(fx.Local(fx.Shown()).Position, Vec3d(0.3f, -0.1f, -0.4f));
    EXPECT_EQ(fx.StandIn(), fx.Shown());
}

TEST(ViewModel, NothingIsShownUntilTheMeshIsResident)
{
    ViewModelFixture fx;
    fx.Reload(kModel, kViewModelType,
              R"({ "mesh": "asset://meshes/later.skmesh", "materials": [ "asset://materials/prop.smat" ],
                   "placements": [ { "name": "centered" } ] })");
    fx.Wear({ fx.Rifle });
    fx.Frame();
    EXPECT_FALSE(fx.Shown().IsValid());
    EXPECT_FALSE(fx.Entities.HasComponent<BodyStandIn>(fx.Body));

    (void)fx.SkinnedMeshes.Add("asset://meshes/later.skmesh");
    fx.Frame();
    ASSERT_TRUE(fx.Shown().IsValid());
    EXPECT_FALSE(fx.Entities.HasComponent<AnimRig>(fx.Shown())) << "a model with no rig is drawn as it was modelled";
}

TEST(ViewModel, AModelIsHeldAtLeastOneWayAndEachWayHasItsOwnName)
{
    ViewModelFixture fx;
    EXPECT_NE(fx.CompileError(kViewModelType, R"({ "mesh": "asset://meshes/rifle.skmesh", "materials": [],
                                                   "placements": [] })")
                  .find("placement"),
              std::string::npos);
    EXPECT_NE(fx.CompileError(kViewModelType, R"({ "mesh": "asset://meshes/rifle.skmesh", "materials": [],
                                                   "placements": [ { "name": "a" }, { "name": "a" } ] })")
                  .find("two placements are named 'a'"),
              std::string::npos);
}

TEST(ViewModel, AnItemNamesItsViewModelWhereItSaysHowItIsWorn)
{
    DataAssetTypeRegistry types;
    DataSchemaRegistry schemas;
    RegisterItemDefinitionData(types, schemas);
    const DataAssetCompileResult compiled = types.Find(kItemDefinitionType)->Compile(*JsonParse(std::format(
        R"({{ "equip": {{ "occupies": [ "hand" ], "view_model": {{ "data": "{}" }} }} }})", kModel)));
    ASSERT_TRUE(compiled.IsValid()) << compiled.Error;
    EXPECT_EQ(static_cast<const ItemDeclaration*>(compiled.Value.get())->ViewModel, kModel);
    EXPECT_NE(std::find(compiled.Dependencies.begin(), compiled.Dependencies.end(),
                        AssetRef{ .Type = AssetType::Data, .Path = kModel }),
              compiled.Dependencies.end())
        << "it loads with the item";

    const DataAssetCompileResult refused = types.Find(kItemDefinitionType)->Compile(
        *JsonParse(R"({ "equip": { "occupies": [ "hand" ], "view_model": "asset://view_models/rifle.sdata" } })"));
    EXPECT_NE(refused.Error.find("view_model"), std::string::npos);
}

TEST(ViewModel, AModeIsDressedAtOnceWhenRaisedAndFadedToInPlace)
{
    ViewModelFixture fx;
    Material ice;
    ice.BaseColor = Vec4(0.0f, 0.5f, 1.0f, 1.0f);
    (void)fx.Materials.Register("asset://materials/ice.smat", ice);
    fx.Reload(kModel, kViewModelType,
              R"({ "mesh": "asset://meshes/rifle.skmesh", "materials": [ "asset://materials/prop.smat" ],
                   "modes": [ { "mode": "ice", "materials": [ "asset://materials/ice.smat" ] } ], "mode_fade": 0.4,
                   "placements": [ { "name": "centered" } ] })");
    const ItemId rifle = fx.Entities.GetResource<ItemRegistry>().Define(
        kItem, ItemDefinition{ .ViewModel = kModel,
                               .Modes = { ItemMode{ .Key = "plain", .WireKey = NameWireKey("plain") },
                                          ItemMode{ .Key = "ice", .WireKey = NameWireKey("ice") } } });

    fx.Wear({ rifle }, NameWireKey("ice"));
    fx.Frame();
    const EntityId model = fx.Shown();
    ASSERT_TRUE(model.IsValid());
    EXPECT_EQ(fx.Drawn(), ice.BaseColor) << "raised already in its mode, with no fade";
    EXPECT_EQ(ViewModelShown(fx.Entities).ModeShare, 1.0f);
    EXPECT_EQ(ViewModelShown(fx.Entities).Mode, "ice");
    const MaterialSetHandle set = fx.Entities.TryGet<SkinnedMeshComponent>(model)->Materials;

    fx.Wear({ rifle }, NameWireKey("plain"));
    fx.Frame();
    EXPECT_EQ(fx.Shown(), model) << "a mode is changed in place, so what else the entity holds stays";
    EXPECT_EQ(fx.Entities.TryGet<SkinnedMeshComponent>(model)->Materials, set);
    const float share = ViewModelShown(fx.Entities).ModeShare;
    EXPECT_EQ(ViewModelShown(fx.Entities).Mode, "plain") << "named as its fade starts";
    EXPECT_GT(share, 0.0f);
    EXPECT_LT(share, 1.0f);
    EXPECT_GT(fx.Drawn().X, 0.0f) << "on its way to the model's own";
    EXPECT_LT(fx.Drawn().X, 1.0f);

    for (int frame = 0; frame < 30; ++frame)
        fx.Frame();
    EXPECT_EQ(ViewModelShown(fx.Entities).ModeShare, 1.0f);
    EXPECT_EQ(fx.Drawn(), Material{}.BaseColor) << "a mode with no materials of its own is drawn with the model's";
}

TEST(ViewModel, AModesMaterialsAreOnePerSlotAndGivenOnce)
{
    ViewModelFixture fx;
    EXPECT_NE(fx.CompileError(kViewModelType, R"({ "mesh": "asset://meshes/rifle.skmesh", "materials": [ "asset://materials/a.smat" ],
                                                   "modes": [ { "mode": "ice", "materials": [] } ],
                                                   "placements": [ { "name": "a" } ] })")
                  .find("mode 'ice' gives 0 materials, and the model is drawn with 1"),
              std::string::npos);
    EXPECT_NE(fx.CompileError(kViewModelType, R"({ "mesh": "asset://meshes/rifle.skmesh", "materials": [],
                                                   "modes": [ { "mode": "ice", "materials": [] },
                                                              { "mode": "ice", "materials": [] } ],
                                                   "placements": [ { "name": "a" } ] })")
                  .find("mode 'ice' is given materials twice"),
              std::string::npos);
}

TEST(ViewModel, ClosingItLetsGoOfTheMaterialsOfAModelStillInHand)
{
    ViewModelFixture fx;
    fx.Wear({ fx.Rifle });
    fx.Frame();
    ASSERT_TRUE(fx.Shown().IsValid());

    fx.System->Close();
    fx.Entities.DestroyEntity(fx.Shown());
    fx.Materials.Release(fx.PropMaterial);
    EXPECT_FALSE(fx.Materials.IsResident("asset://materials/prop.smat"))
        << "the caches go before the systems, so nothing may be left holding them";
}
