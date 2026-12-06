#pragma once

#include <ecs/ComponentTypeId.h>
#include <ecs/EntityId.h>

#include <cstddef>
#include <tuple>
#include <utility>
#include <vector>

// Opt-in specialization point for component lifecycle hooks (OnAdd/OnRemove) and
// DerivedComponents; hooks must not perform structural ECS mutations.
class World;

template <typename T>
struct ComponentTraits
{
};

template <typename T>
concept ComponentHasOnAdd =
    requires(T& component, World& world, EntityId entity)
    {
        ComponentTraits<T>::OnAdd(component, world, entity);
    };

template <typename T>
concept ComponentHasOnRemove =
    requires(const T& component, World& world, EntityId entity)
    {
        ComponentTraits<T>::OnRemove(component, world, entity);
    };

template <typename T>
concept ComponentOwesComponents =
    requires { typename ComponentTraits<T>::DerivedComponents; };

namespace ComponentTraitsDetail
{
    template <typename Owed, std::size_t... Index>
    void CollectOwedIds(std::vector<ComponentTypeId>& out, std::index_sequence<Index...>)
    {
        (out.push_back(ResolveComponentTypeId<std::tuple_element_t<Index, Owed>>()), ...);
    }
}

template <typename T>
[[nodiscard]] inline std::vector<ComponentTypeId> DeclaredOwedIds()
{
    std::vector<ComponentTypeId> ids;
    if constexpr (ComponentOwesComponents<T>)
    {
        using Owed = typename ComponentTraits<T>::DerivedComponents;
        ids.reserve(std::tuple_size_v<Owed>);
        ComponentTraitsDetail::CollectOwedIds<Owed>(
            ids, std::make_index_sequence<std::tuple_size_v<Owed>>{});
    }
    return ids;
}
