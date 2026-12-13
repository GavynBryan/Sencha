#pragma once

#include <type_traits>

// Query accessor vocabulary: Read<T>, Write<T>, With<T>, Without<T>, Changed<T>.
// Changed<T> visits chunks whose T column was written strictly after referenceFrame.
template <typename T> struct Read    { using Component = T; };
template <typename T> struct Write   { using Component = T; };
template <typename T> struct With    { using Component = T; };
template <typename T> struct Without { using Component = T; };
template <typename T> struct Changed { using Component = T; };

template <typename>   struct IsRead    : std::false_type {};
template <typename T> struct IsRead<Read<T>>    : std::true_type {};

template <typename>   struct IsWrite   : std::false_type {};
template <typename T> struct IsWrite<Write<T>>  : std::true_type {};

template <typename>   struct IsWith    : std::false_type {};
template <typename T> struct IsWith<With<T>>    : std::true_type {};

template <typename>   struct IsWithout : std::false_type {};
template <typename T> struct IsWithout<Without<T>> : std::true_type {};

template <typename>   struct IsChanged : std::false_type {};
template <typename T> struct IsChanged<Changed<T>> : std::true_type {};

template <typename A>
constexpr bool IsQueryAccessor =
    IsRead<A>::value || IsWrite<A>::value || IsWith<A>::value
    || IsWithout<A>::value || IsChanged<A>::value;

template <typename A>
constexpr bool AccessorHasColumn = IsRead<A>::value || IsWrite<A>::value;
