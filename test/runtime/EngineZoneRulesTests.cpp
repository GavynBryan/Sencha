#include <ecs/World.h>
#include <navigation/NavAgent.h>
#include <physics/components/CharacterController.h>
#include <zone/ZoneRules.h>
#include <zone_rules/EngineZoneRules.h>

#include <gtest/gtest.h>

TEST(EngineZoneRules, AHunterTravelsOnItsOwnNavigationProfileStandingOnItsCapsule)
{
    World world;
    world.RegisterComponent<NavAgent>();
    world.RegisterComponent<CharacterController>();
    RegisterEngineZoneRules(world);
    const EntityId hunter = world.CreateEntity();
    NavAgent agent;
    agent.Profile = NavProfileName("navigation.profile.large");
    world.AddComponent<NavAgent>(hunter, agent);
    CharacterController capsule;
    capsule.Radius = 0.5f;
    capsule.Height = 3.0f;
    world.AddComponent<CharacterController>(hunter, capsule);

    const std::optional<ZoneHunterTraits> traits = world.GetResource<ZoneRules>().HunterTraits.FirstAnswer(world, hunter);

    ASSERT_TRUE(traits.has_value());
    EXPECT_EQ(traits->Profile, "navigation.profile.large") << "a hunter lands on another profile's floor";
    EXPECT_FLOAT_EQ(traits->Lift, 1.5f);
}
