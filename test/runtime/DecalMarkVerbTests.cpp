// decal.place: content leaves a mark on what was struck, and every machine told of it leaves the same one.

#include "DecalMarkScene.h"

#include <app/EngineVocabulary.h>
#include <assets/data/DataAssetCache.h>
#include <authored/AuthoredApi.h>
#include <authored/VerbBinding.h>
#include <authored/VerbDispatcher.h>
#include <authored/WorldVocabulary.h>
#include <net/NetChannel.h>
#include <net/NetCosmeticVerb.h>
#include <render/decal_marks/DecalMarkVerbs.h>

#include <gtest/gtest.h>

#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace
{
constexpr const char* kHole = "asset://marks/hole.sdata";
constexpr float kTicksASecond = 60.0f;

AuthoredValue VectorValue(const Vec3d& value)
{
    return AuthoredValue::Vector({ .Components = { value.X, value.Y, value.Z, 0.0 }, .Length = 3 });
}

struct Strike
{
    std::string Mark = kHole;
    Vec3d Point{};
    Vec3d Normal = Vec3d(0, 0, 1);
    EntityId Target{};
    std::int64_t Seed = 7;
    double Scale = 1.0;
};

// A machine with a wall at z = 0 to leave marks on, the engine's verbs, and decal.place answered if it presents.
struct MarkingMachine
{
    explicit MarkingMachine(bool presents = true)
    {
        InstallAuthoredVocabulary(Scene.Entities);
        EXPECT_TRUE(InstallEngineVocabulary(Scene.Entities));
        Verbs.emplace(*FindVerbRegistry(Scene.Entities));
        AddMark(kHole, "asset://hole.smat");
        AddMark("asset://marks/brick.sdata", "asset://brick.smat");
        (void)Scene.Materials.Register("asset://brick.smat", Material{});
        Verbs->SetDataAssets(&Definitions);
        if (presents)
            Bound.emplace(BindAuthoredApi(&*Verbs, nullptr, Marks));
        Wall = Scene.PlaceWall();
    }

    void AddMark(const char* path, const char* material, float largest = 0.1f)
    {
        DecalMarkDefinition mark;
        mark.Material = material;
        mark.LargestSize = largest;
        (void)Definitions.Register(path, std::string(kDecalMarkType), std::make_shared<const DecalMarkDefinition>(mark));
    }

    [[nodiscard]] const VerbDefinition& Definition() const
    {
        const VerbRegistry& registry = Verbs->Registry();
        return *registry.Get(registry.Find(AuthoredApiDefinition<DecalMarkOperations>::Name_Place));
    }

    [[nodiscard]] static AuthoredArguments ArgumentsOf(const Strike& strike)
    {
        AuthoredArguments arguments(6);
        arguments.Set(0, AuthoredValue::DataAsset({ AssetType::Data, strike.Mark }));
        arguments.Set(1, VectorValue(strike.Point));
        arguments.Set(2, VectorValue(strike.Normal));
        arguments.Set(3, AuthoredValue::Entity(strike.Target));
        arguments.Set(4, AuthoredValue::Int(strike.Seed));
        arguments.Set(5, AuthoredValue::Float(strike.Scale));
        return arguments;
    }

    VerbInvocationResult Place(const Strike& strike)
    {
        const VerbRegistry& registry = Verbs->Registry();
        CompiledVerbBinding binding;
        binding.Catalog = registry.Catalog();
        binding.Verb = registry.Find(Definition().Name);
        binding.Revision = registry.Revision(binding.Verb);
        binding.Constants = ArgumentsOf(strike);
        return Verbs->Invoke(binding, {}, {});
    }

    [[nodiscard]] std::string RefusalOf(const Strike& strike)
    {
        const VerbInvocationResult answer = Place(strike);
        return std::string(VerbRefusalName(Verbs->Registry(), Verbs->Registry().Find(Definition().Name), answer.Detail));
    }

    // A box a metre wide, held a metre and a half off the wall, that physics moves.
    EntityId PlaceCrate(float x, float z = 1.5f)
    {
        const EntityId crate = Scene.Place(Scene.AddMesh(DecalMarkScene::Slab(Vec3d(1, 1, 1))), Vec3d(x, 0, z));
        Scene.MakeMovable(crate);
        return crate;
    }

    DecalMarkScene Scene;
    DataAssetCache Definitions;
    std::optional<VerbDispatcher> Verbs;
    DecalMarkOperations Marks{ Scene.Marks, Scene.Materials, Definitions };
    std::optional<AuthoredApiBindings> Bound;
    EntityId Wall;
};

// Encodes a strike `here` and runs it `there`, with no relay between: what `there` answers. `struckHere` is replicated as `struckThere`; invalid for one that
// never is.
VerbAdmission EncodeAndRun(MarkingMachine& here, const Strike& strike, MarkingMachine& there, EntityId struckHere = {},
                    EntityId struckThere = {})
{
    constexpr NetEntityId kStruck{ 12 };
    const NetWireNames sender{ .IdOf = [&](EntityId entity) {
        return struckHere.IsValid() && entity == struckHere ? kStruck : NetEntityId{};
    } };
    const NetWireNames receiver{ .EntityOf = [&](NetEntityId id) { return id == kStruck ? struckThere : EntityId{}; } };
    std::vector<std::byte> bytes(1024);
    NetWriter writer(bytes);
    EXPECT_EQ(NetEncodeCosmeticVerb(here.Definition(), MarkingMachine::ArgumentsOf(strike), {}, sender, writer),
              NetEncodeResult::Ok);
    NetCosmeticVerb received;
    EXPECT_EQ(NetDecodeCosmeticVerb(writer.Written(), receiver, received), NetDecodeResult::Ok);
    return NetRunCosmeticVerb(received, *there.Verbs);
}
} // namespace

TEST(DecalMarkVerb, AStrikeLeavesAMarkOnWhatWasStruck)
{
    MarkingMachine machine;
    EXPECT_TRUE(machine.Place({ .Point = Vec3d(1, 1, 0) }).Accepted());
    machine.Scene.Frame();
    ASSERT_EQ(machine.Scene.Marks.On(machine.Wall).size(), 1u);
    const Vec3d center = machine.Scene.Marks.On(machine.Wall)[0].Bounds.Center();
    EXPECT_NEAR(center.X, 1.0f, 1.0e-3f);
    EXPECT_NEAR(center.Y, 1.0f, 1.0e-3f);
}

TEST(DecalMarkVerb, WithNoSeedThePointPicksTheMarkAlikeOnEveryMachine)
{
    const auto sizeAt = [](const Vec3d& point) {
        MarkingMachine machine;
        machine.AddMark("asset://marks/any_size.sdata", "asset://hole.smat", 0.4f);
        EXPECT_TRUE(machine.Place({ .Mark = "asset://marks/any_size.sdata", .Point = point, .Seed = 0 }).Accepted());
        machine.Scene.Frame();
        return machine.Scene.Drawn().at(0).Bounds.Size();
    };
    EXPECT_EQ(sizeAt(Vec3d(1, 1, 0)), sizeAt(Vec3d(1, 1, 0)));
    EXPECT_NE(sizeAt(Vec3d(1, 1, 0)), sizeAt(Vec3d(1, 2, 0)));
}

TEST(DecalMarkVerb, WhatCannotBeLeftIsRefusedAndSaysWhy)
{
    MarkingMachine machine;
    EXPECT_EQ(machine.RefusalOf({ .Mark = "asset://marks/none.sdata" }), "not_a_mark");
    EXPECT_EQ(machine.RefusalOf({ .Mark = "asset://marks/brick.sdata" }), "not_a_decal_material");
    for (std::size_t left = 0; left < kMostWaitingMarks; ++left)
        ASSERT_TRUE(machine.Place({}).Accepted());
    EXPECT_EQ(machine.RefusalOf({}), "too_many_waiting");
}

TEST(DecalMarkVerb, ANormalOrScaleNothingCanBeLaidWithIsInvalid)
{
    constexpr float kNotANumber = std::numeric_limits<float>::quiet_NaN();
    MarkingMachine machine;
    for (const Vec3d& normal : { Vec3d::Zero(), Vec3d(0, 0, kNotANumber) })
        EXPECT_EQ(machine.Place({ .Normal = normal }).Status, VerbAdmission::InvalidArguments);
    EXPECT_EQ(machine.Place({ .Point = Vec3d(kNotANumber, 0, 0) }).Status, VerbAdmission::InvalidArguments);
    for (const double scale : { 0.0, -1.0, std::numeric_limits<double>::infinity() })
        EXPECT_EQ(machine.Place({ .Scale = scale }).Status, VerbAdmission::InvalidArguments);
    EXPECT_TRUE(machine.Place({ .Normal = Vec3d(0, 0, 30) }).Accepted()) << "its length does not matter";
}

TEST(DecalMarkVerb, AMachineThatPresentsNothingAnswersUnavailableAndAnotherCanLeaveWhatItSends)
{
    MarkingMachine server(false);
    MarkingMachine player;
    const Strike strike{ .Point = Vec3d(1, 1, 0) };
    EXPECT_EQ(server.Place(strike).Status, VerbAdmission::Unavailable);
    EXPECT_EQ(EncodeAndRun(server, strike, player), VerbAdmission::Accepted);
    player.Scene.Frame();
    EXPECT_EQ(player.Scene.Marks.On(player.Wall).size(), 1u);
}

TEST(DecalMarkVerb, AHitOnTheLevelMarksTheWallOnAnotherMachineThatIsToldOfNoTarget)
{
    MarkingMachine shooter;
    MarkingMachine other;
    const Strike strike{ .Point = Vec3d(2, 1, 0), .Target = shooter.Wall };
    EXPECT_TRUE(shooter.Place(strike).Accepted());
    EXPECT_EQ(EncodeAndRun(shooter, strike, other), VerbAdmission::Accepted);
    shooter.Scene.Frame();
    other.Scene.Frame();
    ASSERT_EQ(shooter.Scene.Marks.On(shooter.Wall).size(), 1u);
    ASSERT_EQ(other.Scene.Marks.On(other.Wall).size(), 1u);
    EXPECT_EQ(shooter.Scene.Marks.On(shooter.Wall)[0].Bounds.Center(), other.Scene.Marks.On(other.Wall)[0].Bounds.Center());
}

TEST(DecalMarkVerb, ACrateMovingAtFiveMetresASecondIsMarkedOnBothMachinesAndTheWallBehindIsNot)
{
    constexpr float kSecondsBehind = 6.0f / kTicksASecond;
    MarkingMachine shooter;
    MarkingMachine other;
    const EntityId crate = shooter.PlaceCrate(2.0f, 0.52f);
    const EntityId crateSeenLate = other.PlaceCrate(2.0f - 5.0f * kSecondsBehind, 0.52f);
    const Strike strike{ .Point = Vec3d(2.3f, 0.2f, 1.02f), .Target = crate };
    EXPECT_TRUE(shooter.Place(strike).Accepted());
    EXPECT_EQ(EncodeAndRun(shooter, strike, other, crate, crateSeenLate), VerbAdmission::Accepted);
    shooter.Scene.Frame();
    other.Scene.Frame();
    EXPECT_EQ(shooter.Scene.Marks.On(crate).size(), 1u);
    EXPECT_EQ(other.Scene.Marks.On(crateSeenLate).size(), 1u);
    EXPECT_TRUE(shooter.Scene.Marks.On(shooter.Wall).empty());
    EXPECT_TRUE(other.Scene.Marks.On(other.Wall).empty());
}

TEST(DecalMarkVerb, ACrateOnlyTheShooterHasLeavesTheOtherMachinesWallClean)
{
    MarkingMachine shooter;
    MarkingMachine other;
    const EntityId crate = shooter.PlaceCrate(2.0f);
    const Strike strike{ .Point = Vec3d(2, 0, 2), .Target = crate };
    EXPECT_TRUE(shooter.Place(strike).Accepted());
    EXPECT_EQ(EncodeAndRun(shooter, strike, other), VerbAdmission::Accepted);
    shooter.Scene.Frame();
    other.Scene.Frame();
    EXPECT_EQ(shooter.Scene.Marks.On(crate).size(), 1u);
    EXPECT_TRUE(other.Scene.Drawn().empty());
}
