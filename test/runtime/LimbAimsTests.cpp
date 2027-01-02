// What the limbs of a character find and face through an opening (docs/gameplay/anatomy.md, "Limbs").

#include "LimbFigures.h"
#include "OpeningsInWalls.h"

#include <anatomy/LimbAims.h>
#include <anim/LimbGoals.h>

#include <gtest/gtest.h>

#include <optional>
#include <vector>

using namespace openings_in_walls;

namespace
{
// A walker posed in its own world, whose limbs are aimed as if it were somebody in a world with an opening.
struct AimedIn
{
    LimbFigures::Walkers Figure;
    EntityId Posed = Figure.Walker();
    std::optional<PosedAnatomies> Anatomies = AfterTwoTicks();
    std::optional<PosedAnatomy> Body = Anatomies->Of(Posed, Figure.Rig);
    LimbConditions Conditions;
    PosedLimbs State{};
    LimbPoseInput Input{};

    std::optional<PosedAnatomies> AfterTwoTicks()
    {
        Figure.RunTicks(2);
        return PosedAnatomies::In(Figure.Entities);
    }

    void Aim(OpeningsInWalls& scene)
    {
        Input = { .Anatomy = Body->Anatomy, .Skeleton = Body->Skeleton, .Pose = Body->Slot->Simulated.Current, .State = &State };
        AimLimbs({ .Entities = scene.Entities(), .Posed = *Anatomies, .Conditions = Conditions, .Physics = &scene.Physics,
                   .Openings = &scene.Sets, .Log = nullptr, .Clock = AnimClock::Uniform(1), .TickSeconds = kDt },
                 scene.Shooter, *Body, Input);
    }

    std::vector<LimbAim> AimsOf(AnatomyLimbUse use) const
    {
        std::vector<LimbAim> aims;
        for (std::size_t limb = 0; limb < Body->Anatomy->Limbs.size(); ++limb)
            if (Body->Anatomy->Limbs[limb].Does == use)
                aims.push_back(Input.Aims[limb]);
        return aims;
    }
};
} // namespace

TEST(LimbAims, AFootFindsTheGroundOnTheOtherSideOfAnOpening)
{
    constexpr float kOverTheOpening = 0.05f;
    constexpr float kBelowIt = 0.2f;
    OpeningsInWalls scene({ "floor to ceiling", Turned(90.0f, 0.0f), Turned(-90.0f, 0.0f) });
    (void)scene.Box(scene.HallDoor.Position - Vec3d(0.0f, kBelowIt + 0.1f, 0.0f), Vec3d(1.0f, 0.1f, 1.0f), Quatf::Identity());
    scene.BuildSets();
    scene.PlaceEntity(scene.Shooter,
                { scene.RoomDoor.Position + Vec3d(0.0f, kOverTheOpening, 0.0f), Quatf::Identity(), Vec3d::One() });
    AimedIn walker;
    ASSERT_TRUE(walker.Body);
    walker.Aim(scene);
    const std::vector<LimbAim> feet = walker.AimsOf(AnatomyLimbUse::Plants);
    ASSERT_EQ(feet.size(), 2u);
    for (const LimbAim& foot : feet)
    {
        EXPECT_EQ(foot.Goal, 1u);
        EXPECT_NEAR(foot.Point.Y - walker.Input.Floor, -(kOverTheOpening + kBelowIt), 2.0e-3f);
        EXPECT_GT(foot.Normal.Y, 0.999f);
    }
}

TEST(LimbAims, AHeadFacesWhatIsBeyondAnOpeningWhereItIsSeen)
{
    OpeningsInWalls scene;
    AimedIn walker;
    ASSERT_TRUE(walker.Body);
    LimbGoals goals;
    ASSERT_TRUE(HoldLimbGoal(goals, { .Point = scene.HallDoor.TransformPoint(Vec3d(0.3f, 0.2f, -2.0f)) }));
    scene.Entities().AddComponent(scene.Shooter, goals);
    walker.Aim(scene);
    const std::vector<LimbAim> heads = walker.AimsOf(AnatomyLimbUse::Looks);
    ASSERT_EQ(heads.size(), 1u);
    // An opening shows what is in front of the other one as behind itself, turned half round.
    const Vec3d seen = scene.RoomDoor.TransformPoint(Vec3d(-0.3f, 0.2f, 2.0f));
    const Transform3f at = std::as_const(scene.Entities()).TryGet<WorldTransform>(scene.Shooter)->Value;
    EXPECT_LT((at.TransformPoint(heads[0].Point) - seen).Magnitude(), 2.0e-3f);
}
