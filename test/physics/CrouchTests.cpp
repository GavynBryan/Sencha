#include "CarryScene.h"

#include <movement/CrouchStep.h>
#include <movement/MovementIntent.h>
#include <movement/components/CharacterCrouch.h>
#include <world/SimulationAuthority.h>

#include <gtest/gtest.h>

namespace
{
// Characters that crouch before they are walked, as a game's do.
class CrouchScene : public CarryScene
{
public:
    static constexpr int kDown = 12; // ticks, more than a whole crouch takes

    CrouchScene()
        : Crouches(&Step)
    {
    }

    EntityId Croucher(const Vec3d& feet)
    {
        const EntityId character = Character(feet);
        MakeCrouch(character);
        return character;
    }

    void MakeCrouch(EntityId character)
    {
        Entities().AddComponent<CharacterCrouch>(character, CharacterCrouch{});
        Entities().AddComponent<MovementIntent>(character, MovementIntent{});
        Crouching = character;
    }

    const CharacterCrouch& Crouch() { return *Reader().TryGet<CharacterCrouch>(Crouching); }
    float Height() { return Reader().TryGet<CharacterController>(Crouching)->Height; }
    float Middle() { return Reader().TryGet<LocalTransform>(Crouching)->Value.Position.Y; }
    float Soles() { return Middle() - 0.5f * Height(); }
    float Eye() { return AimOf(Reader(), Crouching).Origin.Y; }
    bool Stands() { return Reader().TryGet<SupportState>(Crouching)->Kind == SupportKind::Stable; }
    // A slab whose underside is this high.
    EntityId Ceiling(float underside)
    {
        return Solid(At(Vec3d(0.0f, underside + 0.25f, 0.0f)), Vec3d(1.0f, 0.25f, 1.0f), std::nullopt);
    }

    EntityId Crouching;
    bool Down = false;
    CharacterCrouchSystem Crouches;

protected:
    void BeforeStep(PhysicsContext& context) override
    {
        if (Entities().IsAlive(Crouching))
            Entities().TryGet<MovementIntent>(Crouching)->Crouch = Down;
        Crouches.Step(Entities(), context.Partitions, kDt);
        CarryScene::BeforeStep(context);
    }
};
} // namespace

TEST(Crouch, TheBodyShortensWithItsFeetWhereTheyAre)
{
    CrouchScene scene;
    (void)scene.Croucher(Vec3d::Zero());
    scene.Tick(10);
    const float soles = scene.Soles();
    const float eye = scene.Eye();
    for (const bool down : { true, false })
    {
        scene.Down = down;
        for (int tick = 0; tick < CrouchScene::kDown; ++tick)
        {
            scene.Tick();
            ASSERT_NEAR(scene.Soles(), soles, 0.002f) << down << tick;
            ASSERT_TRUE(scene.Stands()) << down << tick;
            ASSERT_NEAR(scene.Eye(), scene.Soles() + scene.Height() - 0.2f, 0.001f);
        }
        EXPECT_FLOAT_EQ(scene.Height(), down ? 1.2f : 1.8f);
        EXPECT_NEAR(scene.Eye(), eye - (down ? 0.6f : 0.0f), 0.002f);
    }
}

TEST(Crouch, TheEyeIsDrawnBetweenTheSteps)
{
    CrouchScene scene;
    (void)scene.Croucher(Vec3d::Zero());
    scene.Tick(10);
    scene.Down = true;
    float lastEnd = DrawnEyeOffset(scene.Crouch(), 1.0);
    for (int tick = 0; tick < CrouchScene::kDown; ++tick)
    {
        scene.Tick();
        const float begin = DrawnEyeOffset(scene.Crouch(), 0.0);
        const float end = DrawnEyeOffset(scene.Crouch(), 1.0);
        ASSERT_NEAR(begin, lastEnd, 1.0e-5f) << tick;
        ASSERT_NEAR(DrawnEyeOffset(scene.Crouch(), 0.5), 0.5f * (begin + end), 1.0e-5f);
        ASSERT_NEAR(end, scene.Eye() - scene.Middle(), 1.0e-5f);
        lastEnd = end;
    }
}

TEST(Crouch, ItGoesUnderWhatItCouldNotStandUnderAndStaysDownThere)
{
    CrouchScene scene;
    const EntityId character = scene.Croucher(Vec3d(0.0f, 0.0f, 3.0f));
    (void)scene.Ceiling(1.4f);
    scene.Tick(10);
    scene.Walk(character, Vec3d(0.0f, 0.0f, -3.0f));
    scene.Tick(60);
    EXPECT_GT(scene.Reader().TryGet<LocalTransform>(character)->Value.Position.Z, 1.0f) << "standing, it is stopped";

    scene.Down = true;
    scene.Tick(30);
    scene.Walk(character, Vec3d::Zero());
    scene.Tick(2);
    ASSERT_LT(std::abs(scene.Reader().TryGet<LocalTransform>(character)->Value.Position.Z), 1.0f);

    // Up as far as there is room, and no further for being asked every tick.
    scene.Down = false;
    for (int tick = 0; tick < 60; ++tick)
    {
        scene.Tick();
        ASSERT_LT(scene.Soles() + scene.Height(), 1.4f) << tick;
        ASSERT_TRUE(scene.Stands()) << tick;
    }
    scene.Walk(character, Vec3d(0.0f, 0.0f, -3.0f));
    scene.Tick(60);
    EXPECT_FLOAT_EQ(scene.Height(), 1.8f) << "out from under it, it stands";
}

// Every height between crouched and standing: its rise goes by steps, and any of them may be the last that fits.
TEST(Crouch, HoweverLowTheCeilingItRisesUnderItCanWalkOutAgain)
{
    constexpr float lowest = 1.25f;
    constexpr float between = 0.005f;
    for (int each = 0; lowest + between * static_cast<float>(each) < 1.9f; ++each)
    {
        const float underside = lowest + between * static_cast<float>(each);
        CrouchScene scene;
        const EntityId character = scene.Croucher(Vec3d::Zero());
        scene.Tick(10);
        scene.Down = true;
        scene.Tick(CrouchScene::kDown);
        (void)scene.Ceiling(underside);
        scene.Tick(1);

        scene.Down = false;
        scene.Tick(30);
        EXPECT_LT(scene.Soles() + scene.Height(), underside);
        scene.Walk(character, Vec3d(0.0f, 0.0f, -3.0f));
        scene.Tick(60);
        EXPECT_LT(scene.Reader().TryGet<LocalTransform>(character)->Value.Position.Z, -1.3f)
            << "wedged under a ceiling at " << underside << ", " << scene.Height() << " tall";
        EXPECT_FLOAT_EQ(scene.Height(), 1.8f) << "under a ceiling at " << underside;
    }
}

// Only a sweep takes a middle in the air across a link, so a crouch leaves it where it is.
TEST(Crouch, InTheAirItDrawsUpBothEndsAndStretchesThemOutWhereThereIsRoom)
{
    CrouchScene scene;
    const EntityId character = scene.Croucher(Vec3d(0.0f, 2.0f, 0.0f));
    scene.Tick(1);
    ASSERT_FALSE(scene.Stands());
    const auto before = [&] { return scene.Middle(); };
    scene.Down = true;
    for (int tick = 0; tick < 9; ++tick)
    {
        const float middle = before();
        const float falling = scene.Reader().TryGet<KinematicState>(character)->Velocity.Y * CrouchScene::kDt;
        scene.Tick();
        ASSERT_NEAR(scene.Middle() - middle, falling, 0.01f) << tick;
    }
    EXPECT_FLOAT_EQ(scene.Height(), 1.2f);
    ASSERT_FALSE(scene.Stands());

    scene.Down = false;
    for (int tick = 0; tick < 90; ++tick)
    {
        scene.Tick();
        ASSERT_GT(scene.Soles(), -0.005f) << tick;
    }
    EXPECT_FLOAT_EQ(scene.Height(), 1.8f);
    EXPECT_TRUE(scene.Stands());
}

TEST(Crouch, ABodyNoTallerThanItIsWideStillMoves)
{
    CrouchScene scene;
    const EntityId character = scene.Croucher(Vec3d::Zero());
    scene.Entities().TryGet<CharacterCrouch>(character)->CrouchedHeight = 0.0f;
    scene.Down = true;
    scene.Tick(CrouchScene::kDown);
    EXPECT_FLOAT_EQ(scene.Height(), 0.6f);
    scene.Walk(character, Vec3d(2.0f, 0.0f, 0.0f));
    scene.Tick(30);
    EXPECT_TRUE(scene.Stands());
    EXPECT_GT(scene.Reader().TryGet<LocalTransform>(character)->Value.Position.X, 0.8f);
    scene.Down = false;
    scene.Tick(CrouchScene::kDown);
    EXPECT_FLOAT_EQ(scene.Height(), 1.8f);
}

TEST(Crouch, WhatItCarriesComesDownWithIt)
{
    CrouchScene scene;
    scene.Carried(10.0f);
    scene.MakeCrouch(scene.Carrier);
    scene.Tick(30);
    const float held = scene.PoseOf(scene.Body).Position.Y;
    scene.Down = true;
    scene.Tick(40);
    ASSERT_TRUE(scene.IsHeld(scene.Carrier));
    EXPECT_NEAR(scene.PoseOf(scene.Body).Position.Y, held - 0.6f, 0.03f);
    scene.Down = false;
    scene.Tick(40);
    EXPECT_NEAR(scene.PoseOf(scene.Body).Position.Y, held, 0.03f);
}

TEST(Crouch, ALoadTakesItUpWhereTheSaveLeftIt)
{
    CrouchScene scene;
    const PersistentEntityId character = scene.Ref(scene.Croucher(Vec3d::Zero())).Target;
    (void)scene.Ceiling(1.4f);
    scene.Entities().TryGet<CharacterCrouch>(scene.Crouching)->Lowered = 0.6f;
    scene.Entities().TryGet<LocalTransform>(scene.Crouching)->Value.Position.Y = 0.62f;
    scene.Down = true;
    scene.Tick(10);
    ASSERT_FLOAT_EQ(scene.Height(), 1.2f);
    const float soles = scene.Soles();
    const std::vector<JsonValue> saved = scene.Save(CrouchScene::kHere);
    scene.Unload(CrouchScene::kHere);
    scene.Tick();

    scene.Wake(CrouchScene::kHere);
    scene.Load(saved, CrouchScene::kHere);
    scene.Crouching = scene.Find(character);
    scene.Walks[scene.Crouching] = Vec3d::Zero();
    scene.Entities().AddComponent<MotionRequest>(scene.Crouching, MotionRequest{});
    scene.Entities().AddComponent<SupportState>(scene.Crouching, SupportState{});
    scene.Entities().AddComponent<MovementIntent>(scene.Crouching, MovementIntent{});
    for (int tick = 0; tick < 10; ++tick)
    {
        scene.Tick();
        ASSERT_FLOAT_EQ(scene.Height(), 1.2f) << tick;
        ASSERT_NEAR(scene.Soles(), soles, 0.005f) << tick;
    }
}

// Another machine steps it: here it is as tall as it was last said to be, and the keys of this one are nothing to it.
TEST(Crouch, ACharacterShownHereIsAsTallAsItWasSaidToBe)
{
    CrouchScene scene;
    (void)scene.Croucher(Vec3d::Zero());
    scene.Tick(10);
    scene.Entities().SetResource(SimulationAuthority{ .Authoritative = false });
    scene.Entities().TryGet<CharacterCrouch>(scene.Crouching)->Lowered = 0.6f;
    scene.Tick(10);
    EXPECT_FLOAT_EQ(scene.Height(), 1.2f);
    EXPECT_FLOAT_EQ(scene.Crouch().Lowered, 0.6f);
}
