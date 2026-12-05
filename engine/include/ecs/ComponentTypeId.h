#pragma once

#include <core/identity/StrongId.h>
#include <core/metadata/TypeSchema.h>

#include <cstdint>
#include <string_view>

// Stable 64-bit component contract identity derived from a component's declared name.
using ComponentTypeId = StrongId<struct ComponentTypeIdTag, std::uint64_t>;

constexpr ComponentTypeId MakeComponentTypeId(std::string_view name)
{
    std::uint64_t h = 14695981039346656037ull;
    for (char c : name)
    {
        h ^= static_cast<std::uint8_t>(c);
        h *= 1099511628211ull;
    }
    if (h == 0)
        h = 1; // Reserve 0 as StrongId's invalid sentinel.
    return ComponentTypeId{ h };
}

template <typename T> struct ComponentTypeKey;

template <typename T>
    requires HasComponentDefinition<T>
struct ComponentTypeKey<T>
{
    static constexpr std::string_view Name = ComponentDefinition<T>::Identity;
    static constexpr ComponentTypeId  Id   = MakeComponentTypeId(Name);
};

template <typename T>
concept HasComponentTypeKey = requires { ComponentTypeKey<T>::Id; };

template <typename T>
concept HasComponentName = requires { TypeSchema<T>::Name; };

template <typename T> requires HasComponentName<T>
constexpr ComponentTypeId ComponentTypeIdOf()
{
    return MakeComponentTypeId(TypeSchema<T>::Name);
}

template <typename>
inline constexpr bool ComponentTypeIdAlwaysFalse = false;

template <typename T>
constexpr ComponentTypeId ResolveComponentTypeId()
{
    if constexpr (HasComponentTypeKey<T>)
        return ComponentTypeKey<T>::Id;
    else if constexpr (HasComponentName<T>)
        return ComponentTypeIdOf<T>();
    else
        static_assert(ComponentTypeIdAlwaysFalse<T>,
                      "Component type has no stable identity: declare a "
                      "TypeSchema<T>::Name or SENCHA_DECLARE_COMPONENT_TYPE(T, \"vendor.name\").");
}

template <typename T>
constexpr std::string_view ResolveComponentName()
{
    if constexpr (requires { ComponentTypeKey<T>::Name; })
        return ComponentTypeKey<T>::Name;
    else if constexpr (HasComponentName<T>)
        return TypeSchema<T>::Name;
    else
        return std::string_view{};
}

#define SENCHA_DECLARE_COMPONENT_TYPE(Type, StableName)                            \
    template <>                                                                    \
    struct ComponentTypeKey<Type>                                                  \
    {                                                                              \
        static constexpr std::string_view  Name = StableName;                      \
        static constexpr ComponentTypeId   Id   = MakeComponentTypeId(StableName); \
    }
