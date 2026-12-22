#pragma once

#include <physics/LocalCollisionSets.h>

#include <array>
#include <cassert>
#include <cstddef>
#include <optional>
#include <span>

[[nodiscard]] constexpr LocalCollisionKey OtherEnd(const LocalCollisionKey& aperture)
{
    return LocalCollisionKey{ aperture.Link, OtherSide(aperture.Side) };
}
[[nodiscard]] constexpr std::optional<LocalCollisionKey> OtherEnd(const std::optional<LocalCollisionKey>& aperture)
{
    return aperture ? std::optional(OtherEnd(*aperture)) : std::nullopt;
}

// The links passed on the way from one place to another, each as the aperture entered. Going straight back
// through a link takes its hop off again.
class LinkPath
{
public:
    static constexpr std::size_t MaxHops = 4;

    void Append(const std::optional<LocalCollisionKey>& entered)
    {
        if (!entered)
            return;
        if (Count > 0 && Entered[Count - 1] == OtherEnd(*entered))
        {
            --Count;
            return;
        }
        assert(Count < MaxHops);
        Entered[Count++] = *entered;
    }
    [[nodiscard]] std::span<const LocalCollisionKey> Hops() const { return std::span(Entered).first(Count); }

private:
    std::array<LocalCollisionKey, MaxHops> Entered{};
    std::size_t Count = 0;
};
