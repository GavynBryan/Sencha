#include <ecs/ResourceStore.h>

#include <gtest/gtest.h>

#include <string>
#include <utility>
#include <vector>

namespace
{
struct PlainResource
{
    explicit PlainResource(int value)
        : Value(value)
    {
    }

    int Value = 0;
};

struct OtherResource
{
    int Value = 7;
};

struct OrderedResource
{
    OrderedResource(std::vector<std::string>* log, std::string name)
        : Log(log)
        , Name(std::move(name))
    {
    }

    ~OrderedResource() { Log->push_back(Name); }

    std::vector<std::string>* Log;
    std::string Name;
};

struct FirstOrdered : OrderedResource
{
    explicit FirstOrdered(std::vector<std::string>* log) : OrderedResource(log, "first") {}
};

struct SecondOrdered : OrderedResource
{
    explicit SecondOrdered(std::vector<std::string>* log) : OrderedResource(log, "second") {}
};

struct ThirdOrdered : OrderedResource
{
    explicit ThirdOrdered(std::vector<std::string>* log) : OrderedResource(log, "third") {}
};
}

TEST(ResourceStore, AddReturnsTheStoredResource)
{
    ResourceStore store;
    PlainResource& resource = store.Add<PlainResource>(42);

    EXPECT_EQ(&store.Get<PlainResource>(), &resource);
    EXPECT_EQ(store.Get<PlainResource>().Value, 42);
}

TEST(ResourceStore, ConstGetAndTryGetSeeTheSameResource)
{
    ResourceStore store;
    PlainResource& resource = store.Add<PlainResource>(5);
    const ResourceStore& view = store;

    EXPECT_EQ(&view.Get<PlainResource>(), &resource);
    EXPECT_EQ(view.TryGet<PlainResource>(), &resource);
    EXPECT_EQ(view.TryGet<OtherResource>(), nullptr);
}

TEST(ResourceStore, HasReportsAddedResources)
{
    ResourceStore store;
    store.Add<OtherResource>();

    EXPECT_TRUE(store.Has<OtherResource>());
    EXPECT_FALSE(store.Has<PlainResource>());
}

TEST(ResourceStore, SetAddsThenOverwritesInPlace)
{
    ResourceStore store;
    PlainResource& added = store.Set(PlainResource{ 1 });
    PlainResource& overwritten = store.Set(PlainResource{ 2 });

    EXPECT_EQ(&added, &overwritten);
    EXPECT_EQ(store.Get<PlainResource>().Value, 2);
}

TEST(ResourceStore, EnsureKeepsTheExistingResource)
{
    ResourceStore store;
    PlainResource& first = store.Ensure<PlainResource>(3);
    PlainResource& second = store.Ensure<PlainResource>(9);

    EXPECT_EQ(&first, &second);
    EXPECT_EQ(second.Value, 3);
}

TEST(ResourceStore, AddDuplicateAsserts)
{
    ResourceStore store;
    store.Add<OtherResource>();

    EXPECT_DEATH(store.Add<OtherResource>(), "already registered");
}

TEST(ResourceStore, MoveConstructionTransfersResourcesWithoutDestroyingThem)
{
    std::vector<std::string> log;
    ResourceStore source;
    FirstOrdered& first = source.Add<FirstOrdered>(&log);

    ResourceStore destination(std::move(source));

    EXPECT_TRUE(log.empty());
    EXPECT_EQ(destination.TryGet<FirstOrdered>(), &first);
    EXPECT_FALSE(source.Has<FirstOrdered>());
}

TEST(ResourceStore, MoveAssignmentClearsTheTargetFirst)
{
    std::vector<std::string> log;
    ResourceStore target;
    target.Add<FirstOrdered>(&log);
    ResourceStore source;
    source.Add<SecondOrdered>(&log);

    target = std::move(source);

    EXPECT_EQ(log, (std::vector<std::string>{ "first" }));
    EXPECT_FALSE(target.Has<FirstOrdered>());
    EXPECT_TRUE(target.Has<SecondOrdered>());
}

TEST(ResourceStore, ClearDestroysInReverseInsertionOrder)
{
    std::vector<std::string> log;
    ResourceStore store;
    store.Add<FirstOrdered>(&log);
    store.Add<SecondOrdered>(&log);
    store.Add<ThirdOrdered>(&log);

    store.Clear();

    EXPECT_EQ(log, (std::vector<std::string>{ "third", "second", "first" }));
    EXPECT_FALSE(store.Has<FirstOrdered>());
}

TEST(ResourceStore, DestructionRunsInReverseInsertionOrder)
{
    std::vector<std::string> log;
    {
        ResourceStore store;
        store.Add<FirstOrdered>(&log);
        store.Add<SecondOrdered>(&log);
    }

    EXPECT_EQ(log, (std::vector<std::string>{ "second", "first" }));
}
