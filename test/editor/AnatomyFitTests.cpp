// The parts a mesh suggests: what a plainly built man comes out as, how finely, what holds what, and that the scale an
// exporter left on his skeleton changes none of it.

#include "PlainBody.h"

#include "authoring/AnatomyFit.h"
#include "authoring/AnatomyNames.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <string>

namespace
{
const AnatomyFitSettings kUsual{};
const AnatomyFitSettings kFinest{ .SmallestPart = 0.02f };

// Named as in the editor: by the usual and the finest fit, whatever this one is.
AnatomyFit NamedFit(const SkeletonData& skeleton, const AnatomyFitSettings& settings)
{
    const BoundFlesh flesh = FleshOf(PlainBody::Mesh());
    AnatomyFit fit = FitAnatomy(flesh, skeleton, settings);
    NameGuesses(fit, PartNamesOf(FitAnatomy(flesh, skeleton, kUsual), FitAnatomy(flesh, skeleton, kFinest), flesh,
                                 skeleton, BoundJoints(skeleton)));
    return fit;
}

AnatomyFit FitOf(const AnatomyFitSettings& settings = kUsual, float exported = 1.0f)
{
    return NamedFit(PlainBody::Skeleton(exported), settings);
}

const AnatomyGuess* On(const AnatomyFit& fit, std::string_view bone)
{
    const std::optional<std::size_t> part = fit.PartOn(PlainBody::IndexOf(bone));
    return part ? &fit.Parts[*part] : nullptr;
}

std::string HeldBy(const AnatomyFit& fit, std::string_view bone)
{
    const AnatomyGuess* part = On(fit, bone);
    if (part == nullptr)
        return "(no part)";
    return part->HangsFrom == kHangsFromNothing ? "" : fit.Parts[static_cast<std::size_t>(part->HangsFrom)].Name;
}
} // namespace

TEST(AnatomyFit, EveryLimbOfAPlainBodyIsAPartThatCoversIt)
{
    const AnatomyFit fit = FitOf();
    std::vector<std::string> names;
    for (const AnatomyGuess& part : fit.Parts)
    {
        names.push_back(part.Name);
        EXPECT_GE(part.Covered, 0.85f) << part.Name;
        EXPECT_FALSE(part.BetterInTwo) << part.Name;
    }
    std::ranges::sort(names);
    EXPECT_EQ(names, (std::vector<std::string>{ "chest", "foot_l", "foot_r", "forearm_l", "forearm_r", "head", "pelvis",
                                                "shin_l", "shin_r", "thigh_l", "thigh_r", "upper_arm_l", "upper_arm_r" }));
}

TEST(AnatomyFit, AShapeLiesAlongItsLimbAndIsAsWide)
{
    const AnatomyGuess shin = *On(FitOf(), "shin_l");
    EXPECT_EQ(shin.Shape.Type, CollisionShapeType::Capsule);
    EXPECT_NEAR(shin.Shape.Radius, 0.06f, 0.005f);
    EXPECT_NEAR(2.0f * (shin.Shape.HalfHeight + shin.Shape.Radius), 0.38f, 0.03f);
    // In its bone, whose own Y runs along it.
    EXPECT_NEAR(std::abs(shin.Shape.Orientation.RotateVector(Vec3d::Up()).Y), 1.0f, 0.001f);
    EXPECT_NEAR(shin.Shape.Center.Y, 0.19f, 0.01f);
}

TEST(AnatomyFit, ALimbWithABendInItIsSaidToBeBetterInTwo)
{
    const std::vector<PlainBody::Bone> bones{ { "blade", "", { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.6f, 0.0f }, 0.04f } };
    const PlainBody::Bone onward{ "blade", "", { 0.0f, 0.6f, 0.0f }, { 0.6f, 0.6f, 0.0f }, 0.04f };
    SkinnedMeshData mesh = PlainBody::MeshOf(bones);
    ASSERT_FALSE(FitAnatomy(FleshOf(mesh), PlainBody::SkeletonOf(bones), kUsual).Parts.front().BetterInTwo);
    PlainBody::AppendTube(mesh, onward, 0);
    const AnatomyFit fit = FitAnatomy(FleshOf(mesh), PlainBody::SkeletonOf(bones), kUsual);
    ASSERT_EQ(fit.Parts.size(), 1u);
    EXPECT_TRUE(fit.Parts.front().BetterInTwo) << fit.Parts.front().Covered;
}

TEST(AnatomyFit, AShapeFollowsTheSkinHoweverItsVerticesAreCrowded)
{
    const std::vector<PlainBody::Bone> bones{ { "limb", "", { 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, 0.06f } };
    SkinnedMeshData mesh = PlainBody::MeshOf(bones);
    const std::size_t plain = mesh.Geometry.Vertices.size();
    // Barbs a millimetre wide at the top, with far more vertices than the limb and next to none of its skin.
    for (int barb = 0; barb < 3000; ++barb)
    {
        const Vec3d from{ 0.06f + 0.0001f * static_cast<float>(barb), 0.95f, 0.0f };
        for (const Vec3d& corner : { Vec3d::Zero(), Vec3d(0.001f, 0.0f, 0.0f), Vec3d(0.0f, 0.001f, 0.0f) })
        {
            StaticMeshVertex vertex{};
            vertex.Position = from + corner;
            mesh.Geometry.Indices.push_back(static_cast<std::uint32_t>(mesh.Geometry.Vertices.size()));
            mesh.Geometry.Vertices.push_back(vertex);
            mesh.Skinning.Influences.push_back(mesh.Skinning.Influences.front());
        }
    }
    ASSERT_GT(mesh.Geometry.Vertices.size(), 5 * plain);
    const AnatomyFit fit = FitAnatomy(FleshOf(mesh), PlainBody::SkeletonOf(bones), kUsual);
    ASSERT_EQ(fit.Parts.size(), 1u);
    const AnatomyGuess& limb = fit.Parts.front();
    EXPECT_NEAR(limb.Shape.Radius, 0.06f, 0.006f);
    EXPECT_NEAR(limb.Shape.Center.Y, 0.5f, 0.02f);
    EXPECT_NEAR(2.0f * (limb.Shape.HalfHeight + limb.Shape.Radius), 1.0f, 0.05f);
    EXPECT_GT(limb.Covered, 0.95f) << "of the skin, not of the vertices";
}

TEST(AnatomyFit, TheFirstBonesOfASpineAndTwoLegsAreThePelvisOfTheBoneThatCarriesThem)
{
    // His pelvis has a bone at the front with next to no flesh, and three that stand together behind it.
    std::vector<PlainBody::Bone> bones = PlainBody::Bones();
    const Vec3d hips{ 0.0f, 0.95f, 0.0f };
    const auto pelvis = std::ranges::find(bones, "pelvis", &PlainBody::Bone::Name);
    *pelvis = { "pelvis", "root", { 0.0f, 0.95f, -0.12f }, { 0.0f, 1.0f, -0.12f }, 0.01f };
    const auto at = pelvis - bones.begin() + 1;
    bones.insert(bones.begin() + at, { { "spine", "pelvis", hips, { 0.0f, 1.12f, 0.0f }, 0.15f },
                                       { "hip_l", "pelvis", hips, { -0.12f, 0.9f, 0.0f }, 0.1f },
                                       { "hip_r", "pelvis", hips, { 0.12f, 0.9f, 0.0f }, 0.1f } });
    for (PlainBody::Bone& bone : bones)
        if (bone.Name == "chest")
            bone.Parent = "spine";
        else if (bone.Name.starts_with("thigh"))
            bone.Parent = "hip" + bone.Name.substr(5);
    const auto named = [&](std::string_view name) {
        return static_cast<std::uint16_t>(std::ranges::find(bones, name, &PlainBody::Bone::Name) - bones.begin());
    };
    for (const float smallest : { 0.17f, 0.02f })
    {
        const AnatomyFit fit = FitAnatomy(FleshOf(PlainBody::MeshOf(bones)), PlainBody::SkeletonOf(bones),
                                          { .SmallestPart = smallest });
        const std::optional<std::size_t> hub = fit.PartOn(named("pelvis"));
        ASSERT_TRUE(hub);
        for (const char* held : { "chest", "thigh_l", "thigh_r" })
        {
            const std::optional<std::size_t> part = fit.PartOn(named(held));
            ASSERT_TRUE(part) << held;
            EXPECT_EQ(fit.Parts[*part].HangsFrom, static_cast<std::int16_t>(*hub)) << held;
        }
        for (const char* folded : { "spine", "hip_l", "hip_r" })
            EXPECT_FALSE(fit.PartOn(named(folded))) << folded;
    }
}

TEST(AnatomyFit, CollarbonesThatStandWhereTheChestDoesAreTheChests)
{
    std::vector<PlainBody::Bone> bones = PlainBody::Bones();
    const Vec3d chest{ 0.0f, 1.15f, 0.0f };
    const auto arm = std::ranges::find(bones, "upper_arm_l", &PlainBody::Bone::Name);
    bones.insert(arm, { { "collar_l", "pelvis", chest, { -0.18f, 1.4f, 0.0f }, 0.05f },
                        { "collar_r", "pelvis", chest, { 0.18f, 1.4f, 0.0f }, 0.05f } });
    for (PlainBody::Bone& bone : bones)
        if (bone.Name.starts_with("upper_arm"))
            bone.Parent = "collar" + bone.Name.substr(9);
    const AnatomyFit fit = FitAnatomy(FleshOf(PlainBody::MeshOf(bones)), PlainBody::SkeletonOf(bones), kUsual);
    const auto part = [&](std::string_view name) {
        return fit.PartOn(static_cast<std::uint16_t>(std::ranges::find(bones, name, &PlainBody::Bone::Name) - bones.begin()));
    };
    ASSERT_TRUE(part("pelvis") && part("chest") && part("upper_arm_l"));
    EXPECT_FALSE(part("collar_l"));
    EXPECT_EQ(fit.Parts[*part("upper_arm_l")].HangsFrom, static_cast<std::int16_t>(*part("chest")));
}

TEST(AnatomyFit, FewerPartsTakeTheirFleshIntoWhatTheyComeFrom)
{
    const AnatomyFit few = FitOf({ .SmallestPart = 0.3f });
    const AnatomyFit many = FitOf({ .SmallestPart = 0.02f });
    EXPECT_LT(few.Parts.size(), FitOf().Parts.size());
    EXPECT_EQ(HeldBy(few, "chest"), "") << "a small pelvis goes into the chest and not into one leg";
    EXPECT_NE(On(many, "finger_l"), nullptr);
    EXPECT_EQ(On(FitOf(), "finger_l"), nullptr);
    EXPECT_GT(On(FitOf(), "forearm_l")->Points.size(), On(many, "forearm_l")->Points.size());

    std::size_t flesh = 0;
    for (const AnatomyGuess& part : few.Parts)
    {
        flesh += part.Points.size();
        EXPECT_GE(part.Covered, 0.85f) << part.Name;
    }
    EXPECT_EQ(flesh, FleshOf(PlainBody::Mesh()).Positions.size()) << "every point is in one part or another";
}

TEST(AnatomyFit, ABoneAskedForIsAPartHoweverSmall)
{
    EXPECT_NE(On(FitOf({ .Apart = { PlainBody::IndexOf("finger_l") } }), "finger_l"), nullptr);
}

TEST(AnatomyFit, PartsHangAsTheSkeletonSaysAndTheRestFromWhatTheyTouch)
{
    const AnatomyFit fit = FitOf();
    EXPECT_EQ(HeldBy(fit, "pelvis"), "");
    EXPECT_EQ(HeldBy(fit, "chest"), "pelvis");
    EXPECT_EQ(HeldBy(fit, "forearm_l"), "upper_arm_l");
    EXPECT_EQ(HeldBy(fit, "shin_r"), "thigh_r");
    EXPECT_FALSE(On(fit, "shin_r")->AgainstSkeleton);
    // Its bone comes from one on the ground, and its flesh meets the shin's.
    EXPECT_EQ(HeldBy(fit, "foot_l"), "shin_l");
    EXPECT_EQ(HeldBy(fit, "foot_r"), "shin_r");
    EXPECT_TRUE(On(fit, "foot_l")->AgainstSkeleton);
}

TEST(AnatomyFit, TheScaleAnExporterLeftChangesNothing)
{
    const AnatomyFit plain = FitOf();
    const AnatomyFit scaled = FitOf(kUsual, 0.01f);
    ASSERT_EQ(scaled.Parts.size(), plain.Parts.size());
    for (std::size_t part = 0; part < plain.Parts.size(); ++part)
    {
        EXPECT_EQ(scaled.Parts[part].HangsFrom, plain.Parts[part].HangsFrom);
        EXPECT_NEAR(scaled.Parts[part].Shape.Radius, plain.Parts[part].Shape.Radius, 0.001f);
        EXPECT_NEAR((scaled.Parts[part].Shape.Center - plain.Parts[part].Shape.Center).Magnitude(), 0.0f, 0.001f);
    }
}

TEST(AnatomyFit, NeverMorePartsThanABodyCanHold)
{
    SkeletonData skeleton;
    BoundFlesh flesh;
    for (std::uint16_t bone = 0; bone < 60; ++bone)
    {
        // All from the first, in eight rows.
        const Vec3d from{ 0.1f * static_cast<float>(bone / 8), 0.1f * static_cast<float>(bone % 8), 0.0f };
        SkeletonJoint joint{ .Name = "Bone." + std::to_string(bone), .ParentIndex = bone == 0 ? -1 : 0 };
        joint.BindTranslation = from;
        joint.InverseBind = Mat4::MakeTranslation(-from.X, -from.Y, 0.0f);
        skeleton.Joints.push_back(joint);
        for (int step = 0; step < 10; ++step)
        {
            flesh.Positions.push_back(from + Vec3d(step % 2 == 0 ? 0.02f : -0.02f, 0.008f * static_cast<float>(step), 0.0f));
            flesh.Joints.push_back(bone);
        }
    }
    const AnatomyFit fit = FitAnatomy(flesh, skeleton, { .SmallestPart = 0.0f });
    EXPECT_EQ(fit.Parts.size(), kMostAnatomyParts);
}

TEST(AnatomyFit, AMeshWithoutFleshSuggestsNothing)
{
    EXPECT_TRUE(FitAnatomy({}, PlainBody::Skeleton(), kUsual).Parts.empty());
}

TEST(AnatomyFit, BonesWhoseNamesSayNothingAreNamedByTheirPlaceHoweverFineTheParts)
{
    SkeletonData skeleton = PlainBody::Skeleton();
    for (std::size_t joint = 0; joint < skeleton.Joints.size(); ++joint)
        skeleton.Joints[joint].Name = "Bone." + std::to_string(joint);
    const AnatomyFit named = NamedFit(skeleton, kFinest);
    for (const char* bone : { "pelvis", "chest", "head", "upper_arm_l", "forearm_r", "thigh_r", "shin_l", "foot_l", "foot_r" })
        EXPECT_EQ(On(named, bone)->Name, bone);
    EXPECT_EQ(On(named, "finger_l")->Name, "hand_l") << "the third along an arm";
    EXPECT_EQ(On(NamedFit(skeleton, kUsual), "shin_l")->Name, "shin_l");
}

TEST(AnatomyFit, LeftIsTheLeftOfOneWhoFacesTheEnginesForward)
{
    // Who faces forward has this to the right.
    const Vec3d right = Vec3d::Forward().Cross(Vec3d::Up());
    std::vector<PlainBody::Bone> bones = PlainBody::Bones();
    const auto foot = std::ranges::find(bones, "foot_l", &PlainBody::Bone::Name);
    ASSERT_GT((foot->To - foot->From).Dot(Vec3d::Forward()), 0.2f) << "his toes point forward";
    for (PlainBody::Bone& bone : bones)
        for (std::string* name : { &bone.Name, &bone.Parent })
            if (name->ends_with("_l") || name->ends_with("_r"))
                *name = (name->ends_with("_l") ? "Left " : "Right ") + name->substr(0, name->size() - 2);
    const BoundFlesh flesh = FleshOf(PlainBody::MeshOf(bones));
    SkeletonData skeleton = PlainBody::SkeletonOf(bones);
    const AnatomyFit fit = FitAnatomy(flesh, skeleton, kUsual);
    const std::vector<Transform3f> bound = BoundJoints(skeleton);
    const std::vector<std::string> byName = PartNamesOf(fit, fit, flesh, skeleton, bound);
    for (std::size_t joint = 0; joint < skeleton.Joints.size(); ++joint)
        skeleton.Joints[joint].Name = "Bone." + std::to_string(joint);
    const std::vector<std::string> byPlace = PartNamesOf(fit, fit, flesh, skeleton, bound);

    int sided = 0;
    for (const AnatomyGuess& part : fit.Parts)
    {
        const std::string& bone = bones[part.Bone].Name;
        if (!bone.starts_with("Left") && !bone.starts_with("Right"))
            continue;
        ++sided;
        const std::string side = bone.starts_with("Left") ? "_l" : "_r";
        EXPECT_EQ(bones[part.Bone].From.Dot(right) < 0.0f, side == "_l") << bone;
        EXPECT_TRUE(byName[part.Bone].ends_with(side)) << bone << " is called " << byName[part.Bone];
        EXPECT_TRUE(byPlace[part.Bone].ends_with(side)) << bone << " is called " << byPlace[part.Bone];
    }
    EXPECT_EQ(sided, 10);
}

TEST(AnatomyFit, OneOnFourLegsHasFrontAndBackOnesAndATail)
{
    std::vector<PlainBody::Bone> bones{
        { "Bone.0", "", { 0.0f, 0.8f, 0.4f }, { 0.0f, 0.8f, 0.05f }, 0.15f },
        { "Bone.1", "Bone.0", { 0.0f, 0.8f, 0.0f }, { 0.0f, 0.8f, -0.4f }, 0.16f },
        { "Bone.2", "Bone.1", { 0.0f, 0.9f, -0.45f }, { 0.0f, 1.1f, -0.7f }, 0.09f },
        { "Bone.3", "Bone.0", { 0.0f, 0.9f, 0.45f }, { 0.0f, 1.2f, 0.7f }, 0.03f },
    };
    for (const float x : { -0.12f, 0.12f })
        for (const float z : { -0.35f, 0.35f })
        {
            const std::string upper = "Bone." + std::to_string(bones.size());
            bones.push_back({ upper, z < 0.0f ? "Bone.1" : "Bone.0", { x, 0.7f, z }, { x, 0.4f, z }, 0.05f });
            bones.push_back({ upper + "1", upper, { x, 0.38f, z }, { x, 0.02f, z }, 0.04f });
        }
    const SkeletonData skeleton = PlainBody::SkeletonOf(bones);
    const BoundFlesh flesh = FleshOf(PlainBody::MeshOf(bones));
    const AnatomyFit fit = FitAnatomy(flesh, skeleton, kUsual);
    std::vector<std::string> names = PartNamesOf(fit, fit, flesh, skeleton, BoundJoints(skeleton));
    std::ranges::sort(names);
    EXPECT_EQ(names, (std::vector<std::string>{ "back_shin_l", "back_shin_r", "back_thigh_l", "back_thigh_r", "chest",
                                                "front_shin_l", "front_shin_r", "front_thigh_l", "front_thigh_r",
                                                "head", "pelvis", "tail" }));
}

TEST(AnatomyFit, APartsNameIsSpokenWithItsSideFirst)
{
    EXPECT_EQ(SpokenPartName("shin_l"), "left shin");
    EXPECT_EQ(SpokenPartName("upper_arm_r"), "right upper arm");
    EXPECT_EQ(SpokenPartName("pelvis"), "pelvis");
    const auto together = [](std::vector<std::string> names) { return SpokenPartNames(names); };
    EXPECT_EQ(together({ "shin_l", "shin_r" }), "left and right shin");
    EXPECT_EQ(together({ "shin_l", "head", "chest" }), "left shin, head and chest");
    EXPECT_EQ(together({ "head" }), "head");
}
