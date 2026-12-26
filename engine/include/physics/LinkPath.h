#pragma once

#include <physics/LocalCollisionSets.h>

#include <array>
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
    // As many as may lie between somebody and what they hold (kMostOpeningsToAHeldPoint), and one for a ray from there.
    static constexpr std::size_t MaxHops = 5;

    // False, with nothing added, when it is full.
    [[nodiscard]] bool Append(const std::optional<LocalCollisionKey>& entered)
    {
        if (!entered)
            return true;
        if (Count > 0 && Entered[Count - 1] == OtherEnd(*entered))
        {
            --Count;
            return true;
        }
        if (Count == MaxHops)
            return false;
        Entered[Count++] = *entered;
        return true;
    }
    [[nodiscard]] std::span<const LocalCollisionKey> Hops() const { return std::span(Entered).first(Count); }
    // Whether it passes that aperture and no other.
    [[nodiscard]] bool IsOnly(const LocalCollisionKey& entered) const { return Count == 1 && Entered[0] == entered; }

private:
    std::array<LocalCollisionKey, MaxHops> Entered{};
    std::size_t Count = 0;
};
