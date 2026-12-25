#pragma once

#include <concepts>
#include <cstddef>
#include <format>
#include <string>
#include <string_view>

// `wanted`, or that with the first number that is free: "wait", "wait_2".
template <std::predicate<const std::string&> Taken>
[[nodiscard]] std::string FirstFreeKey(std::string_view wanted, Taken&& taken)
{
    std::string key(wanted);
    for (std::size_t number = 2; taken(key); ++number)
        key = std::format("{}_{}", wanted, number);
    return key;
}
