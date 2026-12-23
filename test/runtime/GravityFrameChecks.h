#pragma once

#include <world/GravityFrame.h>

#include <gtest/gtest.h>

#include <cstring>
#include <optional>

template <typename T>
[[nodiscard]] bool SameBytes(const T& a, const T& b)
{
    return std::memcmp(&a, &b, sizeof(T)) == 0;
}

[[nodiscard]] inline Quatf Canonical(const Quatf& rotation)
{
    const std::optional<Quatf> canonical = CanonicalGravityFrame(rotation);
    EXPECT_TRUE(canonical.has_value()) << rotation;
    return canonical.value_or(Quatf{ 0.0f, 0.0f, 0.0f, 0.0f });
}

[[nodiscard]] inline Vec3d UpIn(const Quatf& frame)
{
    return GravityIn(Gravity{}, GravityFrame{ frame }).Up;
}
