// A claim admits only as many holders as it has places, a place goes with its
// holder, and content holds one through the claims.hold lease.

#include <authored/AuthoredApi.h>
#include <authored/AuthoredQueryDispatcher.h>
#include "GeneratedVerbCall.h"
#include <authored/WorldVocabulary.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <logic/ClaimVocabulary.h>
#include <logic/Claims.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

#include <span>
#include <vector>

namespace
{
    struct ClaimWorld
    {
        World Entities;
        GameplayTagRegistry* Tags = nullptr;
        GameplayTagId Squad;
        GameplayTagId Flank;

        ClaimWorld()
        {
            Entities.RegisterComponent<GameplayTagContainer>();
            Tags = &Entities.AddResource<GameplayTagRegistry>();
            Squad = *Tags->RegisterTag("squad.red");
            Flank = *Tags->RegisterTag("role.flank");
        }

        EntityId Member()
        {
            const EntityId entity = Entities.CreateEntity();
            GameplayTagContainer tags{};
            EXPECT_EQ(tags.Grant(Squad), GameplayTagWrite::Added);
            Entities.AddComponent<GameplayTagContainer>(entity, tags);
            return entity;
        }
    };
}

TEST(Claims, AHolderMovesToAnotherClaimOrKeepsWhatItHas)
{
    ClaimWorld world;
    const GameplayTagId bait = *world.Tags->RegisterTag("role.bait");
    ClaimBoard board;
    const LeaseOwner mover{ world.Member(), 1 };
    const LeaseOwner other{ world.Member(), 1 };
    ASSERT_TRUE(board.Take(world.Entities, world.Squad, world.Flank, mover, 1));
    ASSERT_TRUE(board.Take(world.Entities, world.Squad, bait, other, 1));

    EXPECT_FALSE(board.CanTake(world.Entities, world.Squad, bait, mover, 1));
    EXPECT_FALSE(board.MoveTo(world.Entities, world.Squad, bait, mover, 1));
    EXPECT_TRUE(board.Holds(world.Entities, world.Squad, world.Flank, mover.Entity)) << "it gave up its place for none";

    EXPECT_TRUE(board.CanTake(world.Entities, world.Squad, bait, mover, 2));
    EXPECT_TRUE(board.MoveTo(world.Entities, world.Squad, bait, mover, 2));
    EXPECT_TRUE(board.Holds(world.Entities, world.Squad, bait, mover.Entity));
    EXPECT_FALSE(board.Holds(world.Entities, world.Squad, world.Flank, mover.Entity));
    EXPECT_TRUE(board.MoveTo(world.Entities, world.Squad, bait, mover, 0)) << "a holder keeps its place";
}

TEST(Claims, AClaimAdmitsAsManyHoldersAsItHasPlaces)
{
    ClaimWorld world;
    ClaimBoard board;
    const EntityId a = world.Member();
    const EntityId b = world.Member();
    const EntityId c = world.Member();
    EXPECT_TRUE(board.Take(world.Entities, world.Squad, world.Flank, { a, 1 }, 2));
    EXPECT_TRUE(board.Take(world.Entities, world.Squad, world.Flank, { a, 1 }, 2)) << "a holder keeps its place";
    EXPECT_TRUE(board.Take(world.Entities, world.Squad, world.Flank, { b, 1 }, 2));
    EXPECT_FALSE(board.Take(world.Entities, world.Squad, world.Flank, { c, 1 }, 2));
    EXPECT_EQ(board.Count(world.Entities, world.Squad, world.Flank), 2u);
    EXPECT_TRUE(board.Holds(world.Entities, world.Squad, world.Flank, b));

    board.Release(world.Squad, world.Flank, { b, 1 });
    EXPECT_TRUE(board.Take(world.Entities, world.Squad, world.Flank, { c, 1 }, 2));
    world.Entities.DestroyEntity(a);
    EXPECT_EQ(board.Count(world.Entities, world.Squad, world.Flank), 1u) << "a removed holder holds nothing";
    EXPECT_TRUE(board.Take(world.Entities, world.Squad, world.Flank, { b, 1 }, 2));
}

TEST(Claims, AShareOfTheGroupScalesWithItsMembers)
{
    ClaimWorld world;
    EXPECT_EQ(ClaimCapacity(1, 0.25f, 3), 1u);
    EXPECT_EQ(ClaimCapacity(1, 0.25f, 9), 2u);
    EXPECT_EQ(ClaimCapacity(0, 0.0f, 9), 0u);
    for (int i = 0; i < 9; ++i)
        (void)world.Member();
    (void)world.Entities.CreateEntity();
    EXPECT_EQ(CountGroupMembers(world.Entities, world.Squad, *world.Tags), 9u);
}

TEST(Claims, GroupMembersWithinARadiusComeInIdentityOrder)
{
    ClaimWorld world;
    world.Entities.RegisterComponent<WorldTransform>();
    const auto at = [&](EntityId entity, float x) {
        Transform3f pose = Transform3f::Identity();
        pose.Position = Vec3d(x, 0.0f, 0.0f);
        world.Entities.AddComponent<WorldTransform>(entity, WorldTransform{ pose });
        return entity;
    };
    const EntityId first = at(world.Member(), 3.0f);
    const EntityId far = at(world.Member(), 30.0f);
    const EntityId second = at(world.Member(), -2.0f);
    const EntityId outsider = at(world.Entities.CreateEntity(), 1.0f);
    std::vector<EntityId> members;
    CollectGroupMembersWithin(world.Entities, world.Squad, *world.Tags, Vec3d::Zero(), 5.0f, members);
    EXPECT_EQ(members, (std::vector<EntityId>{ first, second }));
    (void)far;
    (void)outsider;
}

TEST(Claims, ContentHoldsAPlaceThroughTheLeaseAndLetsGo)
{
    ClaimWorld world;
    InstallAuthoredVocabulary(world.Entities);
    ASSERT_TRUE(InstallClaimVocabulary(world.Entities));
    AuthoredQueryDispatcher queries(*FindAuthoredQueryRegistry(world.Entities));
    ClaimOperations claims(world.Entities);
    const AuthoredApiBindings answers = BindAuthoredApi(nullptr, &queries, claims);
    const EntityId a = world.Member();
    const EntityId b = world.Member();

    AuthoredArguments arguments(4);
    arguments.Set(0, AuthoredValue::Tag(world.Squad));
    arguments.Set(1, AuthoredValue::Tag(world.Flank));
    arguments.Set(2, AuthoredValue::Int(1));
    arguments.Set(3, AuthoredValue::Float(0.0));
    const auto invoke = [&](EntityId owner, LeaseStep step) {
        VerbInvocation call;
        call.Arguments = step == LeaseStep::Release ? nullptr : &arguments;
        call.Owner = { owner, 7 };
        call.Step = step;
        return CallGeneratedVerb(claims, AuthoredApiDefinition<ClaimOperations>::Name_Hold, call).Status;
    };
    EXPECT_EQ(invoke(a, LeaseStep::Acquire), VerbAdmission::Accepted);
    EXPECT_EQ(invoke(b, LeaseStep::Acquire), VerbAdmission::Refused) << "one place, taken";

    AuthoredValue answer;
    const std::vector<AuthoredValue> asked{ AuthoredValue::Tag(world.Squad), AuthoredValue::Tag(world.Flank) };
    ASSERT_EQ(queries.Evaluate(queries.Registry().Resolve(AuthoredApiDefinition<ClaimOperations>::Name_Count), asked, answer), AuthoredQueryStatus::Value);
    std::int64_t held = 0;
    ASSERT_TRUE(answer.TryGetInt(held));
    EXPECT_EQ(held, 1);

    EXPECT_EQ(invoke(a, LeaseStep::Release), VerbAdmission::Accepted);
    EXPECT_EQ(invoke(b, LeaseStep::Acquire), VerbAdmission::Accepted);
    const std::vector<AuthoredValue> holder{ AuthoredValue::Entity(b), AuthoredValue::Tag(world.Squad),
                                             AuthoredValue::Tag(world.Flank) };
    ASSERT_EQ(queries.Evaluate(queries.Registry().Resolve(AuthoredApiDefinition<ClaimOperations>::Name_Held), holder, answer), AuthoredQueryStatus::Value);
    bool holds = false;
    ASSERT_TRUE(answer.TryGetBool(holds));
    EXPECT_TRUE(holds);
}

TEST(Claims, ARosterWalksTheWorldOnceForAGroupUntilCleared)
{
    ClaimWorld world;
    world.Entities.RegisterComponent<WorldTransform>();
    const auto at = [&](EntityId entity, float x) {
        Transform3f pose = Transform3f::Identity();
        pose.Position = Vec3d(x, 0.0f, 0.0f);
        world.Entities.AddComponent<WorldTransform>(entity, WorldTransform{ pose });
        return entity;
    };
    const EntityId near = at(world.Member(), 3.0f);
    (void)at(world.Member(), 30.0f);
    (void)at(world.Entities.CreateEntity(), 1.0f);

    GroupRoster roster;
    const std::span<const EntityId> members = roster.Members(world.Entities, world.Squad, *world.Tags);
    EXPECT_EQ(members.size(), CountGroupMembers(world.Entities, world.Squad, *world.Tags));
    (void)roster.Members(world.Entities, world.Squad, *world.Tags);
    EXPECT_EQ(roster.Walks(), 1u);

    std::vector<EntityId> fromList;
    std::vector<EntityId> fromWorld;
    CollectGroupMembersWithin(world.Entities, members, Vec3d::Zero(), 5.0f, fromList);
    CollectGroupMembersWithin(world.Entities, world.Squad, *world.Tags, Vec3d::Zero(), 5.0f, fromWorld);
    EXPECT_EQ(fromList, (std::vector<EntityId>{ near }));
    EXPECT_EQ(fromList, fromWorld);

    const EntityId joined = at(world.Member(), 1.0f);
    roster.Clear();
    CollectGroupMembersWithin(world.Entities, roster.Members(world.Entities, world.Squad, *world.Tags), Vec3d::Zero(),
                              5.0f, fromList);
    EXPECT_EQ(fromList, (std::vector<EntityId>{ near, joined }));
    EXPECT_EQ(roster.Walks(), 2u);
}
