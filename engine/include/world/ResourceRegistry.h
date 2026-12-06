#pragma once

#include <ecs/ResourceStore.h>

#include <cassert>
#include <utility>

// Thin zone/registry resource facade backed by ecs::ResourceStore.
class ResourceRegistry
{
public:
    template <typename T, typename... Args>
    T& Register(Args&&... args)
    {
        assert(!Store.Has<T>() && "ResourceRegistry: duplicate resource registration");
        return Store.Add<T>(std::forward<Args>(args)...);
    }

    template <typename T, typename... Args>
    T& Ensure(Args&&... args)
    {
        return Store.Ensure<T>(std::forward<Args>(args)...);
    }

    template <typename T>
    T& Get() const
    {
        return const_cast<ResourceStore&>(Store).Get<T>();
    }

    template <typename T>
    T* TryGet() const
    {
        return const_cast<ResourceStore&>(Store).TryGet<T>();
    }

    template <typename T>
    bool Has() const
    {
        return Store.Has<T>();
    }

private:
    ResourceStore Store;
};
