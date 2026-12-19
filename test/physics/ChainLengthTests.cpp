// How long a chain of joined bodies can be and still hold a heavy one, at one collision step and
// 60 Hz. docs/physics/rigid-bodies.md, "Chains and ropes", quotes the sweep.

#include "ContactScene.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include <fstream>
#include <numbers>
#include <string_view>
#include <vector>

namespace
{
using namespace ContactScene;

constexpr float kSpacing = 0.2f;
constexpr Vec3d kAnchor(0.0f, 20.0f, 0.0f);
constexpr float kWeightHalf = 0.25f;

enum class SolveOrder
{
    FromAnchor,
    FromWeight,
    Mixed, // as joints with ids of no order come
};

struct ChainSpec
{
    int Links = 10;
    float WeightToLink = 10.0f;
    bool Tie = true;
    SolveOrder Order = SolveOrder::Mixed;
    float StartLean = 0.0f; // radians from straight down, let go at rest
    float LinkMass = 1.0f;

    [[nodiscard]] float Length() const { return static_cast<float>(Links) * kSpacing; }
};

class HungChain
{
public:
    explicit HungChain(const ChainSpec& spec)
        : Spec(spec)
    {
        const Vec3d down(std::sin(spec.StartLean), -std::cos(spec.StartLean), 0.0f);
        const Quatf turn = Quatf::FromAxisAngle(Vec3d(0.0f, 0.0f, 1.0f), spec.StartLean);
        BodyDesc link = Solid({}, BodyMotion::Dynamic, CollisionShape::MakeCapsule(0.03f, kSpacing * 0.5f), {});
        link.Mass = spec.LinkMass;
        link.Rotation = turn;
        link.LinearDamping = link.AngularDamping = BodyDesc{}.LinearDamping;
        for (int at = 0; at < spec.Links; ++at)
        {
            link.Position = kAnchor + down * ((static_cast<float>(at) + 0.5f) * kSpacing);
            link.UserData = PackEntity(EntityId{ static_cast<std::uint32_t>(at + 10), 1 });
            Links.push_back(World.AddBody(link));
        }
        BodyDesc weight = Crate(kAnchor + down * (spec.Length() + kWeightHalf));
        weight.ReportsContacts = false;
        weight.Shape = CollisionShape::MakeBox(Vec3d(kWeightHalf, kWeightHalf, kWeightHalf));
        weight.Rotation = turn;
        weight.Mass = spec.WeightToLink * spec.LinkMass;
        weight.LinearDamping = weight.AngularDamping = BodyDesc{}.LinearDamping;
        Weight = World.AddBody(weight);

        std::vector<PhysicsConstraintId> joints;
        for (int at = 0; at <= spec.Links; ++at)
        {
            const bool first = at == 0;
            const bool last = at == spec.Links;
            const JointEnd a = first ? JointEnd::World() : JointEnd(Links[static_cast<std::size_t>(at - 1)]);
            const PhysicsBodyId b = last ? Weight : Links[static_cast<std::size_t>(at)];
            joints.push_back(World.AddBallConstraint({
                .A = a,
                .B = b,
                .AnchorInA = first ? kAnchor : Vec3d(0.0f, -kSpacing * 0.5f, 0.0f),
                .AnchorInB = Vec3d(0.0f, last ? kWeightHalf : kSpacing * 0.5f, 0.0f),
            }));
            if (!first)
                World.ExcludePair(a.Body, b);
        }
        if (spec.Tie)
            joints.push_back(World.AddDistanceConstraint({
                .A = JointEnd::World(),
                .B = Weight,
                .AnchorInA = kAnchor,
                .AnchorInB = Vec3d(0.0f, kWeightHalf, 0.0f),
                .MaxDistance = spec.Length(),
            }));
        Arrange(joints);
        World.OrderConstraints(joints);
    }

    void Step()
    {
        // A sleeping chain has no jitter to see, so it is kept awake.
        World.WakeBody(Weight);
        World.Step(kDt);
    }

    [[nodiscard]] Vec3d PointOn(PhysicsBodyId body, float up) const
    {
        const BodyTransform pose = World.GetBodyTransform(body);
        return pose.Position + pose.Rotation.RotateVector(Vec3d(0.0f, up, 0.0f));
    }
    // From the anchor to where the weight hangs, over the length it was placed at.
    [[nodiscard]] float Stretch() const
    {
        return (PointOn(Weight, kWeightHalf) - kAnchor).Magnitude() / Spec.Length() - 1.0f;
    }
    // The widest any joint stands open.
    [[nodiscard]] float WidestGap() const
    {
        float widest = 0.0f;
        for (std::size_t at = 0; at <= Links.size(); ++at)
        {
            const Vec3d above = at == 0 ? kAnchor : PointOn(Links[at - 1], -kSpacing * 0.5f);
            const Vec3d below = at == Links.size() ? PointOn(Weight, kWeightHalf) : PointOn(Links[at], kSpacing * 0.5f);
            widest = std::max(widest, (above - below).Magnitude());
        }
        return widest;
    }
    [[nodiscard]] std::vector<Vec3d> Places() const
    {
        std::vector<Vec3d> places;
        for (const PhysicsBodyId link : Links)
            places.push_back(World.GetBodyTransform(link).Position);
        places.push_back(World.GetBodyTransform(Weight).Position);
        return places;
    }

private:
    void Arrange(std::vector<PhysicsConstraintId>& joints) const
    {
        if (Spec.Order == SolveOrder::FromWeight)
            std::ranges::reverse(joints);
        if (Spec.Order != SolveOrder::Mixed)
            return;
        std::uint32_t state = 12345;
        for (std::size_t at = joints.size(); at > 1; --at)
        {
            state = state * 1664525u + 1013904223u;
            std::swap(joints[at - 1], joints[(state >> 16) % at]);
        }
    }

    ChainSpec Spec;
    PhysicsWorld World;
    std::vector<PhysicsBodyId> Links;
    PhysicsBodyId Weight{};
};

struct ChainReading
{
    float Stretch = 0.0f;  // the most, as a share of the length
    float Gap = 0.0f;      // the most, in metres
    float Movement = 0.0f; // the most any part moved between two ticks, in metres
    float Shake = 0.0f;    // the most the chain's length changed between two ticks, in metres
};

ChainReading Read(const ChainSpec& spec, int settle, int watch)
{
    HungChain chain(spec);
    for (int tick = 0; tick < settle; ++tick)
        chain.Step();
    ChainReading reading;
    std::vector<Vec3d> before = chain.Places();
    float stretch = chain.Stretch();
    for (int tick = 0; tick < watch; ++tick)
    {
        chain.Step();
        const std::vector<Vec3d> now = chain.Places();
        for (std::size_t at = 0; at < now.size(); ++at)
            reading.Movement = std::max(reading.Movement, (now[at] - before[at]).Magnitude());
        before = now;
        reading.Shake = std::max(reading.Shake, std::abs(chain.Stretch() - stretch) * spec.Length());
        stretch = chain.Stretch();
        reading.Stretch = std::max(reading.Stretch, stretch);
        reading.Gap = std::max(reading.Gap, chain.WidestGap());
    }
    return reading;
}

ChainReading HangingStill(const ChainSpec& spec)
{
    return Read(spec, 300, 120);
}

ChainReading Swinging(ChainSpec spec)
{
    spec.StartLean = std::numbers::pi_v<float> / 3.0f;
    return Read(spec, 0, 600);
}
} // namespace

// The chain the docs recommend: twenty links with the tie, holding a hundred times a link's mass.
// Stretch is under 1%, a joint opens under a tenth of a link, and what hangs still moves under
// half a millimetre a tick. Measured: 0.00%, 0.4 mm and 0.01 mm still; 0.07% and 17 mm swinging.
TEST(ChainLength, TwentyTiedLinksHoldAHeavyWeightStillAndSwinging)
{
    const ChainSpec recommended{ .Links = 20, .WeightToLink = 100.0f };
    const ChainReading still = HangingStill(recommended);
    EXPECT_LT(still.Stretch, 0.01f);
    EXPECT_LT(still.Gap, 0.002f);
    EXPECT_LT(still.Movement, 0.0005f);

    const ChainReading swinging = Swinging(recommended);
    EXPECT_LT(swinging.Stretch, 0.01f);
    EXPECT_LT(swinging.Gap, 0.1f * kSpacing);
    EXPECT_LT(swinging.Shake, 0.003f);
}

TEST(ChainLength, TheTieIsWhatHoldsIt)
{
    EXPECT_GT(HangingStill({ .Links = 20, .WeightToLink = 100.0f, .Tie = false }).Stretch, 0.1f);
}

// The table in the docs. Skipped unless SENCHA_CHAIN_SWEEP_OUT names the file to write.
TEST(ChainLengthSweep, Generate)
{
    const char* out = std::getenv("SENCHA_CHAIN_SWEEP_OUT");
    if (out == nullptr)
        GTEST_SKIP() << "set SENCHA_CHAIN_SWEEP_OUT to write the chain length sweep";
    std::ofstream file(out);
    file << "motion,order,tie,links,weight_to_link,stretch_percent,gap_mm,movement_mm,shake_mm\n";
    constexpr std::string_view kOrders[] = { "anchor", "weight", "mixed" };
    for (const bool swinging : { false, true })
        for (const SolveOrder order : { SolveOrder::FromAnchor, SolveOrder::FromWeight, SolveOrder::Mixed })
            for (const bool tie : { false, true })
                for (const int links : { 5, 10, 15, 20, 25, 30, 40, 60 })
                    for (const float ratio : { 1.0f, 10.0f, 50.0f, 100.0f, 500.0f })
                    {
                        const ChainSpec spec{ .Links = links, .WeightToLink = ratio, .Tie = tie, .Order = order };
                        const ChainReading read = swinging ? Swinging(spec) : HangingStill(spec);
                        file << std::format("{},{},{},{},{},{:.3f},{:.2f},{:.3f},{:.3f}\n",
                                            swinging ? "swinging" : "still", kOrders[static_cast<int>(order)],
                                            tie ? "yes" : "no", links, ratio, read.Stretch * 100.0f, read.Gap * 1000.0f,
                                            read.Movement * 1000.0f, read.Shake * 1000.0f);
                    }
    EXPECT_TRUE(file.good());
}
